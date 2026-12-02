/* The board PHY, on ESP-IDF: UART, VD, BODY_CS, rails and the XDETECT interlock of the v1.0 board,
 * behind bsk_phy.h. Shared decoding and interlock logic lives in phy_common.c/.h. Rail faults
 * use a separate ISR queue so chatter cannot consume LENS_CS/VD slots. The final event queue is
 * shared: its overflow can still evict any queued event. */
#include "bsk_phy.h"

#include <stdint.h>
#include <stdlib.h>

#include "driver/gpio.h"
#include "driver/ledc.h"
#include "driver/uart.h"
#include "esp_attr.h"
#include "esp_rom_gpio.h"
#include "esp_rom_sys.h"
#include "esp_task_wdt.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"
/* Limit conversion-warning exemptions to this ESP-IDF 5.3.2 header: its inline GPIO helpers and
 * register macros perform implicit conversions. Project callers remain checked. */
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wconversion"
#pragma GCC diagnostic ignored "-Wsign-conversion"
#include "hal/gpio_ll.h"
#pragma GCC diagnostic pop
#include "soc/gpio_pins.h"
#include "soc/io_mux_reg.h"
#include "soc/gpio_sig_map.h"
#include "soc/gpio_struct.h"

#include "phy_common.h"
#include "pins.h"

/* The lens link runs at 750 000 baud, 8N1 (7_Docs/E-Mount/protocol.md § 1.2). CS_GUARD_US is the
 * BODY_CS margin before and after each write. */
#define BAUD         750000
#define CS_GUARD_US  40
#define UART_RX_BUF  4096
#define UART_TX_BUF  1200
#define UART_EV_LEN  32
#define RAW_LEN      64          /* ISR-to-task queue: LENS_CS, VD and D2 bounce records. */
#define FAULT_LEN    16          /* Separate ISR-to-task rail-fault queue. */
#define EV_LEN       32          /* Events waiting for bsk_phy_poll. */
/* Maximum queue-set wait before servicing receive expiry and insertion sampling. */
#define POLL_MS      5

#define VD_TIMER   LEDC_TIMER_0
#define VD_CHANNEL LEDC_CHANNEL_0
#define VD_MODE    LEDC_LOW_SPEED_MODE
/* 1u << VD_RES steps per period: LEDC_TIMER_<n>_BIT equals n (hal/ledc_types.h). */
#define VD_RES     LEDC_TIMER_13_BIT
#define VD_LOW_US  60

/* Every EN write uses these board-polarity levels, never a literal. */
#define EN_ON   (EN_ACTIVE_LOW ? 0u : 1u)
#define EN_OFF  (EN_ACTIVE_LOW ? 1u : 0u)

#define MUST(x) do { if (!(x)) abort(); } while (0)

typedef enum { RAW_LENS_CS, RAW_VD, RAW_BOUNCE } raw_kind_t;

typedef struct {
    raw_kind_t kind;
    bool       level;
    int64_t    t_us;
} raw_t;

/* One rail-fault observation with commanded rail state and capture time. */
typedef struct {
    fault_ev_t k;
    bsk_rail_t rail;
    bool       on;
    int64_t    t_us;
} fault_raw_t;

static QueueHandle_t uart_q, raw_q, fault_q, ev_q;
static QueueSetHandle_t set;
/* ISR loss increments are serialized by raw_mux. The PHY task samples an aligned counter rather
 * than clearing a flag, so a loss concurrent with a sample is still visible on the next
 * iteration. raw_seen belongs only to the task. */
static volatile uint32_t raw_lost;
static portMUX_TYPE raw_mux = portMUX_INITIALIZER_UNLOCKED;

/* Presence/interlock state shared by ISRs, PHY and commands under pres_mux. */
static pres_t pres;
static portMUX_TYPE pres_mux = portMUX_INITIALIZER_UNLOCKED;
static esp_timer_handle_t drop_timer;

/* Fault state and commanded rail levels, indexed by bsk_rail_t and protected by pres_mux so
 * fault_isr captures them together. */
static fault_t fault[2];
static bool    rail_on[2];

/* Odd generation means RX open, even means closed. Change it under pres_mux on each open/close;
 * heard() detects an entire close/reopen cycle even if it missed the closed state. */
static volatile uint32_t rx_gen;

/* Owned exclusively by the PHY task. */
static rx_t    rx;
static uint32_t rx_seen;
static bool    lens_cs;
static uint32_t raw_seen;

/* evq_drop has one PHY-task writer and a session-task reader using aligned word accesses. TX
 * statistics are both written and read by the session task. */
static volatile uint32_t evq_drop;
static uint32_t tx_wait_us, tx_timeout;
/* Session-owned flag: the previous TX completion wait failed. */
static bool     tx_late;

/* pres_mux serializes interlock checks and rail writes, including ISR access. UART/LEDC driver
 * calls cannot stay inside that critical section: check before, then recheck and repeat cut() if
 * removal raced with configuration. */

static void IRAM_ATTR raw_lost_one(void)
{
    portENTER_CRITICAL_ISR(&raw_mux);
    raw_lost = raw_lost + 1;
    portEXIT_CRITICAL_ISR(&raw_mux);
}

static void IRAM_ATTR raw_send(const raw_t *r)
{
    BaseType_t hp = pdFALSE;
    if (xQueueSendFromISR(raw_q, r, &hp) != pdTRUE) raw_lost_one();
    if (hp) portYIELD_FROM_ISR();
}

static void IRAM_ATTR raw_from_isr(raw_kind_t kind, bool level)
{
    raw_t r = {.kind = kind, .level = level, .t_us = esp_timer_get_time()};
    raw_send(&r);
}

static void IRAM_ATTR cs_isr(void *arg)
{
    (void)arg;
    raw_from_isr(RAW_LENS_CS, gpio_ll_get_level(&GPIO, PIN_LENS_CS) != 0);
}

static void IRAM_ATTR vd_isr(void *arg)
{
    (void)arg;
    raw_from_isr(RAW_VD, false);
}

/* Under pres_mux, including from cut() in ISR context. Feed UART idle-high through the matrix,
 * disconnect the physical RX pin and pull it down to avoid biasing an unpowered lens.
 * uart_set_pin enables its pull-up in ESP-IDF 5.3.2.
 * Keep this path in IRAM/ROM: U1RXD_IN_IDX avoids the flash-resident UART signal table; direct
 * IO_MUX access avoids GPIO_PIN_MUX_REG used by gpio_ll_pulldown_en. */
_Static_assert(LENS_UART == UART_NUM_1, "rxd_rest names the receive input of UART1 (U1RXD_IN_IDX)");

static void IRAM_ATTR rxd_rest(void)
{
    esp_rom_gpio_connect_in_signal(GPIO_MATRIX_CONST_ONE_INPUT, U1RXD_IN_IDX, false);
    gpio_ll_pullup_dis(&GPIO, PIN_LENS_RXD);
    REG_SET_BIT(IO_MUX_GPIO0_REG + PIN_LENS_RXD * 4u, FUN_PD);
}

/* Immediate cut under pres_mux, with IRAM/ROM and direct registers only. Disable the VD
 * interrupt before releasing its output so returning to idle is not counted as an edge.
 * ledc_stop is not an IRAM path: detach its output here; SESSION stops the peripheral when it
 * consumes removal. rxd_rest restores the pull-down that UART routing removed. */
static void IRAM_ATTR cut(void)
{
    gpio_ll_set_level(&GPIO, PIN_EN_LOGIC, EN_OFF);
    gpio_ll_set_level(&GPIO, PIN_EN_MOTOR, EN_OFF);
    rail_on[BSK_RAIL_LOGIC] = rail_on[BSK_RAIL_MOTOR] = false;
    gpio_ll_intr_disable(&GPIO, PIN_BODY_VD);
    gpio_ll_output_disable(&GPIO, PIN_LENS_TXD);
    gpio_ll_output_disable(&GPIO, PIN_BODY_CS);
    gpio_ll_output_disable(&GPIO, PIN_BODY_VD);
    if (rx_gen & 1u) rx_gen = rx_gen + 1;
    rxd_rest();
}

/* ESP_TIMER_ISR callbacks must request a task switch through esp_timer_isr_dispatch_need_yield,
 * not portYIELD_FROM_ISR. A confirmed absence cuts immediately; a bounce is queued, with queue
 * loss reported through raw_lost. */
static void IRAM_ATTR drop_expire(void *arg)
{
    uint64_t t = (uint64_t)esp_timer_get_time();
    bool absent = gpio_ll_get_level(&GPIO, PIN_LENS_DETECT) != 0;
    (void)arg;
    portENTER_CRITICAL_ISR(&pres_mux);
    if (pres_expire(&pres, absent, t)) cut();
    portEXIT_CRITICAL_ISR(&pres_mux);
    if (!absent) {
        raw_t r = {.kind = RAW_BOUNCE, .t_us = (int64_t)t};
        BaseType_t hp = pdFALSE;
        if (xQueueSendFromISR(raw_q, &r, &hp) != pdTRUE) raw_lost_one();
        if (hp) esp_timer_isr_dispatch_need_yield();
    }
}

/* XDETECT absence is a rising edge. Arm only the first removal debounce while present; if the
 * timer cannot be armed, expire as absent and cut immediately. */
static void IRAM_ATTR detect_isr(void *arg)
{
    uint64_t t = (uint64_t)esp_timer_get_time();
    (void)arg;
    portENTER_CRITICAL_ISR(&pres_mux);
    switch (pres_edge(&pres, t)) {
    case PRES_CUT:
        cut();
        break;
    case PRES_ARM:
        if (esp_timer_start_once(drop_timer, D2_DROP_US) != ESP_OK && pres_expire(&pres, true, t)) cut();
        break;
    case PRES_WAIT:
        break;
    }
    portEXIT_CRITICAL_ISR(&pres_mux);
}

#define FAULT_PIN(rail) ((uint32_t)((rail) == BSK_RAIL_LOGIC ? PIN_FAULT_LOGIC : PIN_FAULT_MOTOR))

/* IRAM-safe fault_settle accessors: active-low level and consume-on-read interrupt status. */
static bool IRAM_ATTR fault_low(bsk_rail_t rail) { return gpio_ll_get_level(&GPIO, FAULT_PIN(rail)) == 0; }

static bool IRAM_ATTR fault_again(bsk_rail_t rail)
{
    uint32_t st;
    gpio_ll_get_intr_status(&GPIO, 0, &st);
    if (!(st & (1u << FAULT_PIN(rail)))) return false;
    gpio_ll_clear_intr_status(&GPIO, 1u << FAULT_PIN(rail));
    return true;
}

/* Count before enqueueing: a full fault queue loses the report, not the activation count.
 * Capture the commanded rail state under the same lock as fault history. */
static void IRAM_ATTR fault_isr(void *arg)
{
    bsk_rail_t rail = (bsk_rail_t)(uintptr_t)arg;
    fault_raw_t r = {.t_us = esp_timer_get_time(), .rail = rail};
    bool active = fault_settle(fault_low, fault_again, rail);
    BaseType_t hp = pdFALSE;
    portENTER_CRITICAL_ISR(&pres_mux);
    r.k = fault_edge(&fault[rail], active);
    r.on = rail_on[rail];
    portEXIT_CRITICAL_ISR(&pres_mux);
    (void)xQueueSendFromISR(fault_q, &r, &hp);
    if (hp) portYIELD_FROM_ISR();
}

static bool lock_open(void)
{
    bool open;
    portENTER_CRITICAL(&pres_mux);
    open = pres.present;
    portEXIT_CRITICAL(&pres_mux);
    return open;
}

/* Recheck after a driver call; cut again if removal raced with configuration. */
static bool lock_held(void)
{
    bool open;
    portENTER_CRITICAL(&pres_mux);
    open = pres.present;
    if (!open) cut();
    portEXIT_CRITICAL(&pres_mux);
    return open;
}


/* The PHY task is the sole producer after startup; initial fault sampling runs before task
 * creation. Evicting the oldest item therefore reserves a slot without another producer taking
 * it. */
static void push(const bsk_phy_event_t *e)
{
    if (xQueueSend(ev_q, e, 0) != pdTRUE) {
        bsk_phy_event_t old;
        if (xQueueReceive(ev_q, &old, 0) == pdTRUE) evq_drop = evq_drop + 1;
        (void)xQueueSend(ev_q, e, 0);
    }
}

/* A changed RX generation invalidates buffered bytes without reporting errors from a closed
 * window.
 * On this single-core target, the priority-12 PHY task cannot be preempted by priority-1 SESSION
 * during a nonblocking receive judgement. The removal ISR can still cut between the window check
 * and enqueueing; such an event is treated like a pre-cut event already queued. */
static bool heard(void)
{
    uint32_t g = rx_gen;
    if (g != rx_seen) {
        rx_seen = g;
        rx_clear(&rx);
    }
    return (g & 1u) != 0;
}

static void drain(void)
{
    bsk_phy_event_t e = {.kind = BSK_PHY_FRAME};
    if (!heard()) return;
    while (rx_next(&rx, (uint64_t)esp_timer_get_time(), &e)) push(&e);
}

/* UART errors flush undecided bytes into the E_BUS raw report: pending framing junk first, then
 * buffered input. Bytes discarded inside the UART driver are unavailable. A lost GPIO/VD queue
 * record instead reports E_BUS without discarding the receive stream. */
static void bus_error(bool flush)
{
    bsk_phy_event_t e = {.kind = BSK_PHY_ERROR, .t_us = (uint64_t)esp_timer_get_time()};
    e.u.err = E_BUS;
    if (flush) rx_flush(&rx, &e.u.raw);
    push(&e);
}

/* Discard driver input while the receive window is closed: those bytes belong to an invalidated
 * window and must not generate protocol errors. */
static void on_uart(const uart_event_t *u)
{
    if (!heard()) {
        uart_flush_input(LENS_UART);
        return;
    }
    switch (u->type) {
    /* drain() frees space before another read; never overwrite undecided bytes. */
    case UART_DATA: {
        size_t n = u->size;
        while (n) {
            size_t room = RX_CAP - rx.n;
            int k = uart_read_bytes(LENS_UART, rx.b + rx.n, n < room ? n : room, 0);
            if (k <= 0) break;
            rx_got(&rx, (size_t)k, (uint64_t)esp_timer_get_time());
            n -= (size_t)k;
            drain();
        }
        break;
    }
    case UART_FIFO_OVF:
    case UART_BUFFER_FULL:
        uart_flush_input(LENS_UART);
        bus_error(true);
        break;
    case UART_FRAME_ERR:
    case UART_PARITY_ERR:
    case UART_BREAK:
        bus_error(true);
        break;
    default:
        break;
    }
}

static void on_fault(const fault_raw_t *r)
{
    bsk_phy_event_t e[2];
    uint8_t n = fault_events(r->k, r->rail, r->on, (uint64_t)r->t_us, e);
    for (uint8_t i = 0; i < n; i++) push(&e[i]);
}

static void on_raw(const raw_t *r)
{
    bsk_phy_event_t e = {.t_us = (uint64_t)r->t_us};
    if (r->kind == RAW_VD || r->kind == RAW_BOUNCE) {
        e.kind = r->kind == RAW_VD ? BSK_PHY_VD : BSK_PHY_BOUNCE;
        push(&e);
        return;
    }
    if (r->level == lens_cs) return;
    lens_cs = r->level;
    e.kind = BSK_PHY_LENS_CS;
    e.u.level = lens_cs;
    push(&e);
}

/* Watch PHY because a frozen receiver looks like a silent lens to SESSION. The bounded queue
 * wait and nonblocking UART reads let each iteration feed the watchdog; this detects stalls, not
 * excessive traffic latency. */
static void phy_task(void *arg)
{
    (void)arg;
    ESP_ERROR_CHECK(esp_task_wdt_add(NULL));
    for (;;) {
        QueueSetMemberHandle_t q;
        uint32_t lost;
        esp_task_wdt_reset();
        q = xQueueSelectFromSet(set, pdMS_TO_TICKS(POLL_MS));
        if (q == uart_q) {
            uart_event_t u;
            if (xQueueReceive(uart_q, &u, 0) == pdTRUE) on_uart(&u);
        } else if (q == raw_q) {
            raw_t r;
            if (xQueueReceive(raw_q, &r, 0) == pdTRUE) on_raw(&r);
        } else if (q == fault_q) {
            fault_raw_t r;
            if (xQueueReceive(fault_q, &r, 0) == pdTRUE) on_fault(&r);
        }
        lost = raw_lost;
        /* Published LENS_CS may be stale after a lost edge. */
        if (lost != raw_seen) {
            raw_seen = lost;
            bus_error(false);
        }
        /* Check receive expiry even when no new UART data arrives. */
        drain();
        {
            bool present = gpio_get_level(PIN_LENS_DETECT) == 0;
            uint64_t t = (uint64_t)esp_timer_get_time();
            portENTER_CRITICAL(&pres_mux);
            (void)pres_sample(&pres, present, t);
            portEXIT_CRITICAL(&pres_mux);
        }
    }
}


/* SESSION is the sole transmitter, through bench_core. After a failed completion wait, require
 * an idle recheck before writing again so buffered frames cannot accumulate; a frame refused there
 * writes nothing and counts in tx_timeout.
 * The failure says what was written (bsk_phy.h): E_BUS, nothing (the previous frame not yet gone,
 * or uart_write_bytes took nothing); E_BUS_WRITTEN, bytes handed to the driver but the write was
 * partial or its completion wait timed out or failed: the driver ISR still moves them to the FIFO,
 * so the frame may reach the lens. A partly written frame counts as written: its start may have left.
 * The 100 ms argument bounds only uart_wait_tx_done, as measured by tx_wait_us. uart_write_bytes
 * has unbounded internal waits in ESP-IDF 5.3.2; this path relies on disabled flow control, an
 * IRAM ISR and enough ring space for one framed write plus driver metadata. */
bsk_err_t bsk_phy_send(const bsk_frame_t *f)
{
    uint8_t b[BSK_FRAME_MAX];
    size_t n = fr_encode(f->cls, f->seq, f->msg, f->len, b);
    int w;
    esp_err_t e;
    int64_t t0, dt;
    if (tx_late && uart_wait_tx_done(LENS_UART, 0) != ESP_OK) {
        tx_timeout++;
        return E_BUS;
    }
    tx_late = false;
    gpio_set_level(PIN_BODY_CS, 1);
    esp_rom_delay_us(CS_GUARD_US);
    w = uart_write_bytes(LENS_UART, b, n);
    t0 = esp_timer_get_time();
    e = uart_wait_tx_done(LENS_UART, pdMS_TO_TICKS(100));
    dt = esp_timer_get_time() - t0;
    if (dt > (int64_t)tx_wait_us) tx_wait_us = (uint32_t)dt;
    if (e == ESP_ERR_TIMEOUT) tx_timeout++;
    tx_late = e != ESP_OK;
    esp_rom_delay_us(CS_GUARD_US);
    gpio_set_level(PIN_BODY_CS, 0);
    if (w == (int)n && e == ESP_OK) return E_OK;
    return w > 0 ? E_BUS_WRITTEN : E_BUS;
}

void bsk_phy_body_cs(bool high) { gpio_set_level(PIN_BODY_CS, high ? 1 : 0); }

bool bsk_phy_lens_cs(void) { return gpio_get_level(PIN_LENS_CS) != 0; }

/* Apply the pull-down before disabling the output so the line does not float during handoff.
 * Undriven low lines avoid back-powering an unpowered lens through its protection diodes.
 * ESP-IDF's input-direction change disables the peripheral output driver. */
static void rest(gpio_num_t pin)
{
    gpio_set_pull_mode(pin, GPIO_PULLDOWN_ONLY);
    gpio_set_direction(pin, GPIO_MODE_INPUT);
}

/* Disable the interrupt first: returning VD to idle is not a clock edge. */
static void vd_stop(void)
{
    gpio_intr_disable(PIN_BODY_VD);
    ledc_stop(VD_MODE, VD_CHANNEL, 0);
    rest(PIN_BODY_VD);
}

/* SESSION uses VD_HZ or zero. Treat LEDC configuration failure as fatal rather than silently
 * running a session with no VD. A GPIO falling-edge interrupt timestamps the actual output
 * pulse. */
bool bsk_phy_vd(uint16_t hz)
{
    uint32_t period_us, low_ticks;
    ledc_timer_config_t t = {
        .speed_mode = VD_MODE,
        .duty_resolution = VD_RES,
        .timer_num = VD_TIMER,
        .freq_hz = hz,
        .clk_cfg = LEDC_AUTO_CLK,
    };
    ledc_channel_config_t c = {
        .gpio_num = PIN_BODY_VD,
        .speed_mode = VD_MODE,
        .channel = VD_CHANNEL,
        .intr_type = LEDC_INTR_DISABLE,
        .timer_sel = VD_TIMER,
    };
    if (hz == 0) {
        vd_stop();
        return true;
    }
    if (!lock_open()) return false;
    MUST(ledc_timer_config(&t) == ESP_OK);
    period_us = 1000000u / hz;
    low_ticks = (VD_LOW_US * (1u << VD_RES) + period_us / 2) / period_us;   /* 29 steps at 60 Hz (VD_HZ). */
    c.duty = (1u << VD_RES) - low_ticks;
    /* Place the low pulse at the start of the period. */
    c.hpoint = (int)low_ticks;
    MUST(ledc_channel_config(&c) == ESP_OK);
    /* Read back the output for edge timestamps without replacing LEDC routing. */
    gpio_ll_input_enable(&GPIO, PIN_BODY_VD);
    gpio_set_intr_type(PIN_BODY_VD, GPIO_INTR_NEGEDGE);
    gpio_intr_enable(PIN_BODY_VD);
    return lock_held();
}

void bsk_phy_stats(bsk_phy_stats_t *st)
{
    st->evq_drop = evq_drop;
    st->tx_wait_us = tx_wait_us;
    st->tx_timeout = tx_timeout;
    portENTER_CRITICAL(&pres_mux);
    st->fault_motor = fault[BSK_RAIL_MOTOR].n;
    st->fault_logic = fault[BSK_RAIL_LOGIC].n;
    portEXIT_CRITICAL(&pres_mux);
}

static bsk_phy_event_t held;
static bool held_ok;

/* Dequeue before comparing with retained presence: push() can evict a full queue's head between
 * a peek and a later dequeue. held is consumer-owned, so the delivered event is the one
 * compared; earlier presence leaves it for the next call.
 * pres_next runs under pres_mux. On this single-core target, a running ISR finishes before
 * SESSION resumes, so the comparison includes its captured removal. */
bool bsk_phy_poll(bsk_phy_event_t *ev)
{
    bool got;
    if (!held_ok) held_ok = xQueueReceive(ev_q, &held, 0) == pdTRUE;
    portENTER_CRITICAL(&pres_mux);
    got = pres_next(&pres, held_ok ? held.t_us : UINT64_MAX, ev);
    portEXIT_CRITICAL(&pres_mux);
    if (got || !held_ok) return got;
    *ev = held;
    held_ok = false;
    return true;
}

bool bsk_phy_rail(bsk_rail_t rail, bool on)
{
    bool ok;
    portENTER_CRITICAL(&pres_mux);
    ok = !on || pres.present;
    if (ok) {
        gpio_ll_set_level(&GPIO, rail == BSK_RAIL_LOGIC ? PIN_EN_LOGIC : PIN_EN_MOTOR, on ? EN_ON : EN_OFF);
        rail_on[rail] = on;
    }
    portEXIT_CRITICAL(&pres_mux);
    return ok;
}

/* Open RX only after routing succeeds and the interlock is rechecked. Reopening an already open
 * window must preserve its generation during recovery. */
static bool lines_held(void)
{
    bool open;
    portENTER_CRITICAL(&pres_mux);
    open = pres.present;
    if (!open) cut();
    else if (!(rx_gen & 1u)) rx_gen = rx_gen + 1;
    portEXIT_CRITICAL(&pres_mux);
    return open;
}

/* Close RX before releasing outputs; bytes from a disabled window must not reach the next
 * session. VD has its own lifecycle. */
bool bsk_phy_lines(bool drive)
{
    if (!drive) {
        portENTER_CRITICAL(&pres_mux);
        if (rx_gen & 1u) rx_gen = rx_gen + 1;
        rxd_rest();
        portEXIT_CRITICAL(&pres_mux);
        rest(PIN_LENS_TXD);
        rest(PIN_BODY_CS);
        return true;
    }
    if (!lock_open()) return false;
    ESP_ERROR_CHECK(uart_set_pin(LENS_UART, PIN_LENS_TXD, PIN_LENS_RXD, UART_PIN_NO_CHANGE, UART_PIN_NO_CHANGE));
    gpio_set_level(PIN_BODY_CS, 0);
    gpio_set_direction(PIN_BODY_CS, GPIO_MODE_OUTPUT);
    return lines_held();
}

/* Avoid an active-low EN glitch: set off-level pulls with output disabled, preload EN_OFF, then
 * enable output. gpio_config does not preload the level itself. After a chip reset the board's
 * R1/R4 pull-ups hold these rails off. A CPU-only reset (panic, task watchdog) does not touch
 * these pins: their outputs, and so the rails, keep their state until this function runs. No
 * earlier code may repurpose their pins. */
static void en_init(void)
{
    const gpio_config_t en = {
        .pin_bit_mask = (1ULL << PIN_EN_LOGIC) | (1ULL << PIN_EN_MOTOR),
        .mode = GPIO_MODE_DISABLE,
        .pull_up_en = EN_ACTIVE_LOW ? GPIO_PULLUP_ENABLE : GPIO_PULLUP_DISABLE,
        .pull_down_en = EN_ACTIVE_LOW ? GPIO_PULLDOWN_DISABLE : GPIO_PULLDOWN_ENABLE,
    };
    ESP_ERROR_CHECK(gpio_config(&en));
    gpio_set_level(PIN_EN_LOGIC, EN_OFF);
    gpio_set_level(PIN_EN_MOTOR, EN_OFF);
    ESP_ERROR_CHECK(gpio_set_direction(PIN_EN_LOGIC, GPIO_MODE_OUTPUT));
    ESP_ERROR_CHECK(gpio_set_direction(PIN_EN_MOTOR, GPIO_MODE_OUTPUT));
}

/* Read the initial level before arming both edges. An already active fault is counted and
 * published synchronously by on_fault before the PHY task is created, so event production does
 * not race that task.
 * An edge between the initial read and interrupt enable may be missed; the next observation is
 * compared with that initial level. */
static void fault_arm(bsk_rail_t rail, gpio_num_t pin)
{
    if (gpio_get_level(pin) == 0) {
        fault_raw_t r = {.k = fault_edge(&fault[rail], true), .rail = rail, .on = false, .t_us = esp_timer_get_time()};
        on_fault(&r);
    }
    ESP_ERROR_CHECK(gpio_set_intr_type(pin, GPIO_INTR_ANYEDGE));
    ESP_ERROR_CHECK(gpio_isr_handler_add(pin, fault_isr, (void *)(uintptr_t)rail));
    ESP_ERROR_CHECK(gpio_intr_enable(pin));
}

void bsk_phy_init(void)
{
    const gpio_config_t lines = {
        .pin_bit_mask = (1ULL << PIN_LENS_TXD) | (1ULL << PIN_LENS_RXD) | (1ULL << PIN_BODY_CS) | (1ULL << PIN_BODY_VD),
        .mode = GPIO_MODE_INPUT,
        .pull_down_en = GPIO_PULLDOWN_ENABLE,
    };
    const gpio_config_t detect = {
        .pin_bit_mask = 1ULL << PIN_LENS_DETECT,
        .mode = GPIO_MODE_INPUT,
        .pull_up_en = GPIO_PULLUP_ENABLE,
        .intr_type = GPIO_INTR_POSEDGE,
    };
    const gpio_config_t cs = {
        .pin_bit_mask = 1ULL << PIN_LENS_CS,
        .mode = GPIO_MODE_INPUT,
        .pull_down_en = GPIO_PULLDOWN_ENABLE,
        .intr_type = GPIO_INTR_ANYEDGE,
    };
    /* FAULT pins remain inputs with pull-ups, matching R3/R6. In particular GPIO9 is a boot
     * strap and must not be driven low here. fault_arm samples before enabling interrupts. */
    const gpio_config_t faults = {
        .pin_bit_mask = (1ULL << PIN_FAULT_MOTOR) | (1ULL << PIN_FAULT_LOGIC),
        .mode = GPIO_MODE_INPUT,
        .pull_up_en = GPIO_PULLUP_ENABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_DISABLE,
    };
    const uart_config_t ucfg = {
        .baud_rate = BAUD,
        .data_bits = UART_DATA_8_BITS,
        .parity = UART_PARITY_DISABLE,
        .stop_bits = UART_STOP_BITS_1,
        .flow_ctrl = UART_HW_FLOWCTRL_DISABLE,
        .source_clk = UART_SCLK_DEFAULT,
    };

    ESP_ERROR_CHECK(gpio_config(&lines));
    en_init();
    ESP_ERROR_CHECK(gpio_config(&detect));
    ESP_ERROR_CHECK(gpio_config(&cs));
    ESP_ERROR_CHECK(gpio_config(&faults));

    MUST((raw_q = xQueueCreate(RAW_LEN, sizeof(raw_t))) != NULL);
    MUST((fault_q = xQueueCreate(FAULT_LEN, sizeof(fault_raw_t))) != NULL);
    MUST((ev_q = xQueueCreate(EV_LEN, sizeof(bsk_phy_event_t))) != NULL);
    MUST((set = xQueueCreateSet(RAW_LEN + FAULT_LEN + UART_EV_LEN)) != NULL);
    MUST(xQueueAddToSet(raw_q, set) == pdPASS);
    MUST(xQueueAddToSet(fault_q, set) == pdPASS);

    ESP_ERROR_CHECK(uart_param_config(LENS_UART, &ucfg));
    /* Keep the UART ISR in IRAM so RX FIFO servicing continues while NVS writes disable the
     * flash cache; requires CONFIG_UART_ISR_IN_IRAM. */
    ESP_ERROR_CHECK(uart_driver_install(LENS_UART, UART_RX_BUF, UART_TX_BUF, UART_EV_LEN, &uart_q, ESP_INTR_FLAG_IRAM));
    MUST(xQueueAddToSet(uart_q, set) == pdPASS);
    /* Keep RX disconnected until bsk_phy_lines(true); a closed software window alone would not
     * remove the physical UART pull-up. */
    portENTER_CRITICAL(&pres_mux);
    rxd_rest();
    portEXIT_CRITICAL(&pres_mux);
    ESP_ERROR_CHECK(uart_set_rx_full_threshold(LENS_UART, 8));
    ESP_ERROR_CHECK(uart_set_rx_timeout(LENS_UART, 2));

    lens_cs = gpio_get_level(PIN_LENS_CS) != 0;
    /* Create the removal timer before enabling the ISR that arms it. ESP_TIMER_ISR and its SDK
     * configuration keep debounce independent of task scheduling and callable while flash cache
     * is disabled. */
    {
        const esp_timer_create_args_t drop = {
            .callback = drop_expire,
            .dispatch_method = ESP_TIMER_ISR,
            .name = "xdetect",
        };
        ESP_ERROR_CHECK(esp_timer_create(&drop, &drop_timer));
    }
    /* GPIO handlers must remain callable during NVS cache stalls. */
    ESP_ERROR_CHECK(gpio_install_isr_service(ESP_INTR_FLAG_IRAM));
    ESP_ERROR_CHECK(gpio_isr_handler_add(PIN_LENS_CS, cs_isr, NULL));
    ESP_ERROR_CHECK(gpio_isr_handler_add(PIN_BODY_VD, vd_isr, NULL));
    ESP_ERROR_CHECK(gpio_isr_handler_add(PIN_LENS_DETECT, detect_isr, NULL));
    fault_arm(BSK_RAIL_MOTOR, PIN_FAULT_MOTOR);
    fault_arm(BSK_RAIL_LOGIC, PIN_FAULT_LOGIC);

    /* Core 0, like every task of the firmware; the C3 has a single core. */
    MUST(xTaskCreatePinnedToCore(phy_task, BSK_PHY_TASK, 4096, NULL, 12, NULL, 0) == pdPASS);
}
