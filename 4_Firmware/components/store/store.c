/* The board's mark store (bsk_store.h): an NVS worker task behind a request queue and a result
 * queue. SESSION submits requests and consumes results; result-queue backpressure stops the worker
 * rather than silently losing a completion. */

/* Keep namespace `mark` and u32 values compatible with existing persisted marks.
 * A worker task does not eliminate flash-cache stalls during programming/erase; SESSION can
 * still pause. Writes occur only for user mark actions. The worker shares app_main's priority
 * and runs when scheduling permits; all tasks use core 0. */
#include "bsk_store.h"

#include <stdlib.h>
#include <string.h>

#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "esp_err.h"
#include "esp_task_wdt.h"
#include "freertos/task.h"
#include "nvs.h"
#include "nvs_flash.h"

#define MUST(x) do { if (!(x)) abort(); } while (0)

#define NS      "mark"
#define DEPTH   8u
#define STACK   3072u
#define PRIO    1u         /* Same priority as app_main. */
/* Bound idle receive waits so the worker can feed its watchdog without requests. */
#define IDLE_MS 1000u

typedef struct {
    bsk_store_op_t op;
    char           key[BSK_STORE_KEY_MAX];
    uint32_t       value;
} req_t;

static QueueHandle_t reqs, results;
static bsk_store_nvs_t state;   /* Initialized before worker creation, then read by SESSION. */

/* Do not validate the value format here; mark.c owns decoding. ESP_ERR_NVS_NOT_FOUND means
 * absence for either an uncreated namespace or a missing key. Every other read failure is an
 * error, including an uninitialized NVS subsystem. */
static void get(const char *key, bsk_store_res_t *r)
{
    nvs_handle_t h;
    esp_err_t e = nvs_open(NS, NVS_READONLY, &h);
    if (e == ESP_OK) {
        e = nvs_get_u32(h, key, &r->value);
        nvs_close(h);
    }
    r->ok = e == ESP_OK;
    r->err = e != ESP_OK && e != ESP_ERR_NVS_NOT_FOUND;
}

static bool put(const char *key, uint32_t v)
{
    nvs_handle_t h;
    esp_err_t e;
    if (nvs_open(NS, NVS_READWRITE, &h) != ESP_OK) return false;
    e = nvs_set_u32(h, key, v);
    if (e == ESP_OK) e = nvs_commit(h);
    nvs_close(h);
    return e == ESP_OK;
}

static bool del(const char *key)
{
    nvs_handle_t h;
    esp_err_t e;
    if (nvs_open(NS, NVS_READWRITE, &h) != ESP_OK) return false;
    e = nvs_erase_key(h, key);
    if (e == ESP_OK) e = nvs_commit(h);
    nvs_close(h);
    return e == ESP_OK || e == ESP_ERR_NVS_NOT_FOUND;
}

/* Watch the worker so a stuck NVS call cannot silently disable persistence. Feed each iteration
 * and bound idle request waits. Result-queue sends may wait indefinitely; normal SESSION polling
 * drains them, and a frozen SESSION is separately watched. No NVS wall-clock latency bound is
 * enforced here. */
static void store_task(void *arg)
{
    (void)arg;
    ESP_ERROR_CHECK(esp_task_wdt_add(NULL));
    for (;;) {
        req_t q;
        bsk_store_res_t r;
        esp_task_wdt_reset();
        if (xQueueReceive(reqs, &q, pdMS_TO_TICKS(IDLE_MS)) != pdTRUE) continue;
        memset(&r, 0, sizeof r);
        r.op = q.op;
        memcpy(r.key, q.key, sizeof r.key);
        if (q.op == BSK_STORE_GET) get(q.key, &r);
        else if (q.op == BSK_STORE_PUT) r.ok = put(q.key, q.value);
        else r.ok = del(q.key);
        (void)xQueueSend(results, &r, portMAX_DELAY);
    }
}

/* NO_FREE_PAGES and NEW_VERSION_FOUND trigger partition erase and loss of marks; expose that
 * outcome through DEBUG's nvs field. Other initialization failures leave the store running but
 * operations failing, without blocking lens startup. */
void bsk_store_init(void)
{
    esp_err_t e = nvs_flash_init();
    state = BSK_STORE_NVS_OK;
    if (e == ESP_ERR_NVS_NO_FREE_PAGES || e == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        e = nvs_flash_erase();
        if (e == ESP_OK) e = nvs_flash_init();
        state = BSK_STORE_NVS_ERASED;
    }
    if (e != ESP_OK) state = BSK_STORE_NVS_BROKEN;
    MUST((reqs = xQueueCreate(DEPTH, sizeof(req_t))) != NULL);
    MUST((results = xQueueCreate(DEPTH, sizeof(bsk_store_res_t))) != NULL);
    MUST(xTaskCreatePinnedToCore(store_task, BSK_STORE_TASK, STACK, NULL, PRIO, NULL, 0) == pdPASS);
}

bool bsk_store_request(bsk_store_op_t op, const char *key, uint32_t value)
{
    req_t q = {.op = op, .value = value};
    if (strlen(key) >= sizeof q.key) return false;
    memcpy(q.key, key, strlen(key) + 1);
    return xQueueSend(reqs, &q, 0) == pdTRUE;
}

bool bsk_store_result(bsk_store_res_t *r) { return xQueueReceive(results, r, 0) == pdTRUE; }

bsk_store_nvs_t bsk_store_nvs(void) { return state; }
