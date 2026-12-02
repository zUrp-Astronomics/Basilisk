/* USB serial/JTAG transport: framing, request/response mailboxes and journal output. Only the
 * session task calls the host command interpreter. */
#include "bsk_host.h"

#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "driver/usb_serial_jtag.h"
#include "esp_app_desc.h"
#include "esp_err.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"

#include "bsk_journal.h"
#include "bsk_phy.h"
#include "bsk_sensor.h"
#include "bsk_store.h"

/* USB owns request framing and reply output; SESSION processes one mailbox request between
 * steps. req_ready/rep_ready transfer mailbox ownership and publish its contents. SESSION never
 * waits for USB output.
 * The journal drains independently; out_mutex prevents interleaved output. CAPTURE DUMP is
 * written by the USB task instead of the reply, holding out_mutex to the end: no line is taken
 * meanwhile, and journal lines that cannot get the mutex are counted as lost.
 * These USB tasks are not watchdog subscribers: RX may await a deferred reply from the watched
 * SESSION task, and bounded journal writes expose failure through dropped. */

#define MUST(x) do { if (!(x)) abort(); } while (0)

#define USB_LINE_MAX 256u

/* CAPTURE recording buffer (bsk_journal.h), in static RAM: reserved at link time, so it can neither
 * fail nor fragment the heap at run time. Its size and the heap it leaves: PROTOCOL.md § 3.2, and
 * heap_free/heap_min in DEBUG, which measure it on the board. */
#define CAPTURE_SIZE (112u * 1024u)
/* One dump piece per write, well below the driver's tx_buffer_size, which a larger write could
 * never fit into. */
#define DUMP_PIECE 256u
/* Wait per dump piece; if nothing is accepted by then, it is offered again (bsk_host_dump). */
#define DUMP_WAIT_MS 100u

static SemaphoreHandle_t out_mutex;
static SemaphoreHandle_t req_ready, rep_ready;
static char req[USB_LINE_MAX];
static char rep[BSK_HOST_REPLY_MAX];
static const char *rep_tail;
static bool later;
/* A partial text line still needs its terminator; write_line repairs it under out_mutex before
 * the next text line. */
static bool cut;
static TaskHandle_t rx_handle, journal_handle;
static char capture[CAPTURE_SIZE];

static const char *reset_str(void)
{
    switch (esp_reset_reason()) {
    case ESP_RST_POWERON: return "poweron"; case ESP_RST_SW: return "sw"; case ESP_RST_PANIC: return "panic";
    case ESP_RST_INT_WDT: return "int_wdt"; case ESP_RST_TASK_WDT: return "task_wdt"; case ESP_RST_WDT: return "wdt";
    case ESP_RST_BROWNOUT: return "brownout"; case ESP_RST_USB: return "usb"; case ESP_RST_JTAG: return "jtag";
    default: return "unknown";
    }
}

static uint64_t clock_us(void) { return (uint64_t)esp_timer_get_time(); }

/* Check journal generation under the output mutex also used for LOG OFF replies, so an old line
 * cannot follow the OFF acknowledgement. Stale lines are discarded without counting a loss.
 * A partial text write is a loss. Before another text line, send the missing terminator to
 * prevent concatenation; if that fails, discard the new line too. Moonlite responses have no
 * line ending and neither repair nor clear this pending text terminator. */
static bool write_line(const char *b, size_t n, const char *tail, uint32_t timeout_ms, bool journal, uint32_t gen)
{
    int w, wt = 0;
    size_t nt = strlen(tail);
    if (xSemaphoreTake(out_mutex, pdMS_TO_TICKS(timeout_ms)) != pdTRUE) return false;
    if (journal && bsk_journal_gen() != gen) {
        xSemaphoreGive(out_mutex);
        return true;
    }
    if (nt && cut && usb_serial_jtag_write_bytes("\n", 1, pdMS_TO_TICKS(timeout_ms)) != 1) {
        xSemaphoreGive(out_mutex);
        return false;
    }
    w = usb_serial_jtag_write_bytes(b, n, pdMS_TO_TICKS(timeout_ms));
    if (nt && w == (int)n) wt = usb_serial_jtag_write_bytes(tail, nt, pdMS_TO_TICKS(timeout_ms));
    if (nt) cut = w > 0 && !(w == (int)n && wt == (int)nt);
    xSemaphoreGive(out_mutex);
    return w == (int)n && wt == (int)nt;
}

/* Accept one dump piece within DUMP_WAIT_MS, all or nothing (bsk_host_write_t). */
static size_t dump_write(const char *b, size_t n, void *ctx)
{
    int w;
    (void)ctx;
    if (n > DUMP_PIECE) n = DUMP_PIECE;
    w = usb_serial_jtag_write_bytes(b, n, pdMS_TO_TICKS(DUMP_WAIT_MS));
    return w > 0 ? (size_t)w : 0;
}

/* The dump waits for its reader without limit (bsk_host_dump); the terminator of a line cut
 * before it goes first. */
static void deliver(const char *line, size_t len)
{
    memcpy(req, line, len + 1);
    xSemaphoreGive(req_ready);
    xSemaphoreTake(rep_ready, portMAX_DELAY);
    if (rep_tail == BSK_HOST_DUMP) {
        xSemaphoreTake(out_mutex, portMAX_DELAY);
        bsk_host_dump(cut, rep, dump_write, NULL);
        cut = false;
        xSemaphoreGive(out_mutex);
    } else if (rep_tail && !write_line(rep, strlen(rep), rep_tail, 200, false, 0)) {
        bsk_journal_lost();
    }
}

/* Discard through the terminator on overflow or embedded NUL; never submit a truncated command.
 * Text uses LF, Moonlite uses #. */
static void rx_task(void *arg)
{
    static char line[USB_LINE_MAX];
    size_t len = 0;
    bool discard = false;
    bool moon = false;
    uint8_t c;
    (void)arg;
    for (;;) {
        int n = usb_serial_jtag_read_bytes(&c, 1, pdMS_TO_TICKS(50));
        if (n <= 0) continue;
        if (c == '\r') continue;
        if (len == 0 && !discard) {
            if (c == ' ' || c == '\t' || c == '\n') continue;
            moon = c == ':';
        }
        if ((moon && c == '#') || (!moon && c == '\n')) {
            if (discard) {
                discard = false;
                len = 0;
                continue;
            }
            line[len] = '\0';
            if (len) deliver(line, len);
            len = 0;
            continue;
        }
        /* LF abandons an unterminated Moonlite message and resets framing. */
        if (moon && c == '\n') {
            len = 0;
            discard = false;
            continue;
        }
        if (discard) continue;
        if (c == 0) {
            discard = true;
            len = 0;
            continue;
        }
        if (len < USB_LINE_MAX - 1) line[len++] = (char)c;
        else {
            discard = true;
            len = 0;
        }
    }
}

static void journal_task(void *arg)
{
    static char b[BSK_JOURNAL_LINE];   /* One whole journal line (bsk_journal.h). */
    (void)arg;
    for (;;) {
        uint32_t gen;
        size_t n = bsk_journal_take(b, sizeof b, &gen);
        if (!n) {
            vTaskDelay(pdMS_TO_TICKS(20));
            continue;
        }
        if (!write_line(b, n, "\n", 500, true, gen)) bsk_journal_lost();
    }
}

void bsk_host_usb_init(void)
{
    usb_serial_jtag_driver_config_t cfg = {
        .rx_buffer_size = 1024,
        .tx_buffer_size = 8192,
    };
    MUST((out_mutex = xSemaphoreCreateMutex()) != NULL);
    MUST((req_ready = xSemaphoreCreateBinary()) != NULL);
    MUST((rep_ready = xSemaphoreCreateBinary()) != NULL);
    bsk_journal_init(clock_us);
    bsk_journal_capture_init(capture, sizeof capture);
    bsk_host_init(esp_app_get_description()->version, reset_str(), clock_us);
    ESP_ERROR_CHECK(usb_serial_jtag_driver_install(&cfg));
    MUST(xTaskCreatePinnedToCore(rx_task, "usb_rx", 4096, NULL, 6, &rx_handle, 0) == pdPASS);
    MUST(xTaskCreatePinnedToCore(journal_task, "journal", 3072, NULL, 3, &journal_handle, 0) == pdPASS);
}

/* Called on SESSION, so NULL selects its stack. PHY/STORE handles use the task-name macros their
 * creation uses; a missing task is a bug and stops the board. ESP-IDF reports bytes. The sensor
 * task exists only on a board with the sensor, hence bsk_sensor_stack. */
void bsk_host_stacks(bsk_host_stacks_t *s)
{
    TaskHandle_t phy = xTaskGetHandle(BSK_PHY_TASK), store = xTaskGetHandle(BSK_STORE_TASK);
    MUST(phy != NULL && store != NULL);
    s->session = (uint32_t)uxTaskGetStackHighWaterMark(NULL);
    s->phy = (uint32_t)uxTaskGetStackHighWaterMark(phy);
    s->usb_rx = (uint32_t)uxTaskGetStackHighWaterMark(rx_handle);
    s->store = (uint32_t)uxTaskGetStackHighWaterMark(store);
    s->journal = (uint32_t)uxTaskGetStackHighWaterMark(journal_handle);
    s->sensor = bsk_sensor_stack();
}

void bsk_host_heap(bsk_host_heap_t *m)
{
    m->free_now = (uint32_t)esp_get_free_heap_size();
    m->free_min = (uint32_t)esp_get_minimum_free_heap_size();
}

/* While a reply is BSK_HOST_LATER, poll it each loop after bsk_host_observe; the USB task is
 * still waiting for it, so no other line is taken. */
void bsk_host_usb_service(void)
{
    if (later) {
        rep_tail = bsk_host_later(rep, sizeof rep);
    } else {
        if (xSemaphoreTake(req_ready, 0) != pdTRUE) return;
        rep_tail = bsk_host_line(req, rep, sizeof rep);
    }
    later = rep_tail == BSK_HOST_LATER;
    if (!later) xSemaphoreGive(rep_ready);
}
