/* Tests of the board's real store (components/store/store.c), compiled on the host against a simulated ESP-IDF
 * (sim/idf/: the headers store.c reads) and the fake below (the NVS, the queues, the task). Exercised: its decision
 * between an absent key and a read error, its NVS state at init (ok, erased, er), and the result of its writes
 * (bsk_store.h). The error codes are written by hand here, from ESP-IDF v5.3.2
 * (components/nvs_flash/include/nvs.h, components/esp_common/include/esp_err.h), and the simulated ESP-IDF is compared
 * to them: the decision is played against ESP-IDF's codes, not against the simulated ones. The expected values are
 * written by hand from bsk_store.h and ESP-IDF's NVS API ("ESP_ERR_NVS_NOT_FOUND if namespace doesn't exist yet and
 * mode is NVS_READONLY").
 *
 * The store's task runs inside the call to serve(): it serves the submissions, then, its queue empty, its bounded wait
 * (IDLE_MS) hands control back to the test (longjmp) instead of waiting. */
#include <setjmp.h>
#include <stdio.h>
#include <string.h>

#include "bsk_store.h"
#include "esp_err.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include "nvs.h"
#include "nvs_flash.h"

static int checks, fails;

#define CHECK(c, ...)                                                   \
    do {                                                                \
        checks++;                                                       \
        if (!(c)) {                                                     \
            fails++;                                                    \
            printf("  FAILURE %s:%d: ", __FILE__, __LINE__);             \
            printf(__VA_ARGS__);                                        \
            printf("\n");                                               \
        }                                                               \
    } while (0)

/* ESP-IDF v5.3.2's codes, written by hand. */
#define OK               0
#define FAIL             (-1)
#define NOT_INITIALIZED  0x1101
#define NOT_FOUND        0x1102
#define TYPE_MISMATCH    0x1103
#define NOT_ENOUGH_SPACE 0x1105
#define INVALID_HANDLE   0x1107
#define NO_FREE_PAGES    0x110d
#define PART_NOT_FOUND   0x110f
#define NEW_VERSION      0x1110

/* ─────────────────────────── the fake: the NVS ─────────────────────────── */

static struct {
    esp_err_t open_ro, open_rw;   /* what nvs_open returns, by mode */
    esp_err_t get, set, commit, erase_key;
    uint32_t  value;              /* the stored value, returned by nvs_get_u32 when it returns OK */
    esp_err_t init[2];            /* the first nvs_flash_init, then the second (after the erase) */
    unsigned  n_init;
    esp_err_t flash_erase;
    unsigned  n_flash_erase;
    unsigned  n_open, n_close;
    nvs_open_mode_t mode;         /* the mode of the last nvs_open */
    char      ns[16];             /* the namespace of the last nvs_open */
    char      key[16];            /* the key of the last operation */
    uint32_t  set_v;
} N;

esp_err_t nvs_open(const char *ns, nvs_open_mode_t mode, nvs_handle_t *h)
{
    N.n_open++;
    N.mode = mode;
    snprintf(N.ns, sizeof N.ns, "%s", ns);
    *h = 7;
    return mode == NVS_READONLY ? N.open_ro : N.open_rw;
}

void nvs_close(nvs_handle_t h)
{
    (void)h;
    N.n_close++;
}

esp_err_t nvs_get_u32(nvs_handle_t h, const char *key, uint32_t *v)
{
    (void)h;
    snprintf(N.key, sizeof N.key, "%s", key);
    if (N.get == ESP_OK) *v = N.value;
    return N.get;
}

esp_err_t nvs_set_u32(nvs_handle_t h, const char *key, uint32_t v)
{
    (void)h;
    snprintf(N.key, sizeof N.key, "%s", key);
    N.set_v = v;
    return N.set;
}

esp_err_t nvs_erase_key(nvs_handle_t h, const char *key)
{
    (void)h;
    snprintf(N.key, sizeof N.key, "%s", key);
    return N.erase_key;
}

esp_err_t nvs_commit(nvs_handle_t h)
{
    (void)h;
    return N.commit;
}

esp_err_t nvs_flash_init(void) { return N.init[N.n_init++ ? 1 : 0]; }

esp_err_t nvs_flash_erase(void)
{
    N.n_flash_erase++;
    return N.flash_erase;
}

/* ─────────────────────────── the fake: the queues, the task ─────────────────────────── */

struct sim_queue {
    size_t        len, size, head, n;
    unsigned char buf[8 * 64];
};

static struct sim_queue QS[2];
static unsigned n_q;
static TaskFunction_t task;
static jmp_buf idle;

QueueHandle_t xQueueCreate(UBaseType_t len, UBaseType_t size)
{
    struct sim_queue *q;
    if (n_q == 2 || len * size > sizeof QS[0].buf) return NULL;
    q = &QS[n_q++];
    memset(q, 0, sizeof *q);
    q->len = len;
    q->size = size;
    return q;
}

BaseType_t xQueueSend(QueueHandle_t q, const void *item, TickType_t wait)
{
    (void)wait;                                     /* the results queue is never full here: the test empties it */
    if (q->n == q->len) return pdFALSE;
    memcpy(q->buf + (q->head + q->n++) % q->len * q->size, item, q->size);
    return pdTRUE;
}

/* Empty: without a wait, pdFALSE; with one (the store's task, waiting for a submission), control handed back to the
 * test. */
BaseType_t xQueueReceive(QueueHandle_t q, void *item, TickType_t wait)
{
    if (!q->n) {
        if (wait) longjmp(idle, 1);
        return pdFALSE;
    }
    memcpy(item, q->buf + q->head * q->size, q->size);
    q->head = (q->head + 1) % q->len;
    q->n--;
    return pdTRUE;
}

BaseType_t xTaskCreatePinnedToCore(TaskFunction_t fn, const char *name, uint32_t stack, void *arg, UBaseType_t prio,
                                   TaskHandle_t *handle, BaseType_t core)
{
    (void)name, (void)stack, (void)arg, (void)prio, (void)handle, (void)core;
    task = fn;
    return pdPASS;
}

/* The store's task serves what is submitted, until its queue is empty. */
static void serve(void)
{
    if (!setjmp(idle)) task(NULL);
}

/* A healthy NVS, nothing stored; the store initialized on it. */
static void fresh(void)
{
    memset(&N, 0, sizeof N);
    N.get = NOT_FOUND;
    n_q = 0;
    task = NULL;
    bsk_store_init();
}

/* One operation submitted, served, its result collected. */
static bool op(bsk_store_op_t o, const char *key, uint32_t v, bsk_store_res_t *r)
{
    memset(r, 0xA5, sizeof *r);
    if (!bsk_store_request(o, key, v)) return false;
    serve();
    return bsk_store_result(r) && !bsk_store_result(&(bsk_store_res_t){0});
}

/* ─────────────────────────── the tests ─────────────────────────── */

/* store.c tells an absent key from a read error by ESP-IDF's error codes; the simulated headers (sim/idf/esp_err.h,
 * sim/idf/nvs.h) must carry the values of ESP-IDF v5.3.2, written by hand above, or the other cases would play the
 * decision against codes the board never receives. */
static void t_codes(void)
{
    printf("the simulated ESP-IDF: the codes of ESP-IDF v5.3.2\n");
    CHECK(ESP_OK == OK && ESP_FAIL == FAIL, "ESP_OK, ESP_FAIL");
    CHECK(ESP_ERR_NVS_NOT_INITIALIZED == NOT_INITIALIZED && ESP_ERR_NVS_NOT_FOUND == NOT_FOUND &&
              ESP_ERR_NVS_TYPE_MISMATCH == TYPE_MISMATCH && ESP_ERR_NVS_NOT_ENOUGH_SPACE == NOT_ENOUGH_SPACE &&
              ESP_ERR_NVS_INVALID_HANDLE == INVALID_HANDLE && ESP_ERR_NVS_NO_FREE_PAGES == NO_FREE_PAGES &&
              ESP_ERR_NVS_PART_NOT_FOUND == PART_NOT_FOUND && ESP_ERR_NVS_NEW_VERSION_FOUND == NEW_VERSION,
          "the NVS codes");
}

/* The read: a stored value; an absence (the `mark` namespace not yet created, nvs_open read-only; the key absent); an
 * error, everything else, at open or at read. Opened read-only, in the `mark` namespace, and closed again. */
static void t_get(void)
{
    static const struct {
        const char *why;
        esp_err_t   open, get;
        bool        ok, err;
    } C[] = {
        {"stored", OK, OK, true, false},
        {"the namespace absent (nvs_open, read-only)", NOT_FOUND, OK, false, false},
        {"the key absent", OK, NOT_FOUND, false, false},
        {"the NVS faulty (nvs_open)", NOT_INITIALIZED, OK, false, true},
        {"the partition absent (nvs_open)", PART_NOT_FOUND, OK, false, true},
        {"ESP_FAIL (nvs_open)", FAIL, OK, false, true},
        {"another type under the key", OK, TYPE_MISMATCH, false, true},
        {"an invalid handle", OK, INVALID_HANDLE, false, true},
        {"the NVS faulty (nvs_get_u32)", OK, NOT_INITIALIZED, false, true},
        {"ESP_FAIL (nvs_get_u32)", OK, FAIL, false, true},
    };
    bsk_store_res_t r;
    printf("read: stored, absent (the namespace, the key), in error (everything else)\n");
    for (size_t i = 0; i < sizeof C / sizeof C[0]; i++) {
        fresh();
        N.open_ro = C[i].open;
        N.open_rw = FAIL;                           /* a read never opens for writing */
        N.get = C[i].get;
        N.value = 0x14E20;
        CHECK(op(BSK_STORE_GET, "01030800bf087", 0, &r), "%s: a result, only one", C[i].why);
        CHECK(r.op == BSK_STORE_GET && !strcmp(r.key, "01030800bf087") && r.ok == C[i].ok && r.err == C[i].err,
              "%s: ok=%d err=%d (expected %d %d)", C[i].why, r.ok, r.err, C[i].ok, C[i].err);
        CHECK(!C[i].ok || r.value == 0x14E20, "%s: the value 0x14E20 (0x%X)", C[i].why, (unsigned)r.value);
        CHECK(N.n_open == 1 && N.mode == NVS_READONLY && !strcmp(N.ns, "mark"), "%s: opened read-only, the namespace "
              "mark", C[i].why);
        CHECK(N.n_close == (C[i].open == OK), "%s: closed again if opened (%u)", C[i].why, N.n_close);
    }
}

/* The write and the erase: done (stored, ok), or failed; erasing an absent key counts as done (bsk_store.h). */
static void t_put_del(void)
{
    static const struct {
        const char    *why;
        bsk_store_op_t op;
        esp_err_t      open, act, commit;
        bool           ok;
    } C[] = {
        {"PUT stored", BSK_STORE_PUT, OK, OK, OK, true},
        {"PUT, nvs_open failing", BSK_STORE_PUT, NOT_INITIALIZED, OK, OK, false},
        {"PUT, no more space", BSK_STORE_PUT, OK, NOT_ENOUGH_SPACE, OK, false},
        {"PUT, nvs_commit failing", BSK_STORE_PUT, OK, OK, FAIL, false},
        {"DEL done", BSK_STORE_DEL, OK, OK, OK, true},
        {"DEL of an absent key", BSK_STORE_DEL, OK, NOT_FOUND, OK, true},
        {"DEL, nvs_open failing", BSK_STORE_DEL, NOT_INITIALIZED, OK, OK, false},
        {"DEL, an invalid handle", BSK_STORE_DEL, OK, INVALID_HANDLE, OK, false},
        {"DEL, nvs_commit failing", BSK_STORE_DEL, OK, OK, FAIL, false},
    };
    bsk_store_res_t r;
    printf("write, erase: done, failed; an absent key is erased\n");
    for (size_t i = 0; i < sizeof C / sizeof C[0]; i++) {
        fresh();
        N.open_ro = FAIL;                           /* a write never opens read-only */
        N.open_rw = C[i].open;
        N.set = N.erase_key = C[i].act;
        N.commit = C[i].commit;
        CHECK(op(C[i].op, "01030800bf087", 0x14E20, &r), "%s: a result, only one", C[i].why);
        CHECK(r.op == C[i].op && !strcmp(r.key, "01030800bf087") && r.ok == C[i].ok && !r.err, "%s: ok=%d err=%d (expected %d 0)",
              C[i].why, r.ok, r.err, C[i].ok);
        CHECK(N.mode == NVS_READWRITE && !strcmp(N.ns, "mark") && N.n_close == (C[i].open == OK), "%s: opened for writing, "
              "the namespace mark, closed again if opened", C[i].why);
        CHECK(C[i].op != BSK_STORE_PUT || C[i].open != OK || N.set_v == 0x14E20, "%s: 0x14E20 written", C[i].why);
    }
}

/* The NVS state at init (bsk_store_nvs): healthy; erased on NO_FREE_PAGES and NEW_VERSION_FOUND only, then healthy;
 * failed if the init, the erase or the re-init fails. */
static void t_init(void)
{
    static const struct {
        const char     *why;
        esp_err_t       init, erase, reinit;
        bsk_store_nvs_t want;
        unsigned        erased;
    } C[] = {
        {"healthy", OK, OK, OK, BSK_STORE_NVS_OK, 0},
        {"no free page left, erased", NO_FREE_PAGES, OK, OK, BSK_STORE_NVS_ERASED, 1},
        {"another version, erased", NEW_VERSION, OK, OK, BSK_STORE_NVS_ERASED, 1},
        {"no free page left, the erase failing", NO_FREE_PAGES, FAIL, OK, BSK_STORE_NVS_BROKEN, 1},
        {"another version, the reinit failing", NEW_VERSION, OK, PART_NOT_FOUND, BSK_STORE_NVS_BROKEN, 1},
        {"the partition absent", PART_NOT_FOUND, OK, OK, BSK_STORE_NVS_BROKEN, 0},
        {"ESP_FAIL", FAIL, OK, OK, BSK_STORE_NVS_BROKEN, 0},
        {"NOT_FOUND at init", NOT_FOUND, OK, OK, BSK_STORE_NVS_BROKEN, 0},
    };
    printf("init: the NVS healthy, erased (two codes), faulty\n");
    for (size_t i = 0; i < sizeof C / sizeof C[0]; i++) {
        memset(&N, 0, sizeof N);
        N.init[0] = C[i].init;
        N.init[1] = C[i].reinit;
        N.flash_erase = C[i].erase;
        n_q = 0;
        task = NULL;
        bsk_store_init();
        CHECK(bsk_store_nvs() == C[i].want, "%s: state %d (expected %d)", C[i].why, bsk_store_nvs(), C[i].want);
        CHECK(N.n_flash_erase == C[i].erased && N.n_init == 1u + (C[i].erased && C[i].erase == OK ? 1u : 0u), "%s: %u erase(s), %u "
              "init", C[i].why, N.n_flash_erase, N.n_init);
        CHECK(task != NULL && n_q == 2, "%s: the task and its two queues created, the board carries on", C[i].why);
    }
}

/* The operations served in submission order, one result each; a full submission queue refuses, nothing
 * submitted; a key too long for the NVS refused with room in the queue, where only its length can refuse it. */
static void t_order(void)
{
    bsk_store_res_t r;
    unsigned n = 0;
    bool in_order = true;
    printf("the deposits: in order, the full queue refuses, a key too long refused\n");
    fresh();
    CHECK(!bsk_store_request(BSK_STORE_GET, "0123456789abcdef", 0), "a 16-character key, the queue empty: refused");
    for (unsigned i = 0; i < 8; i++) CHECK(bsk_store_request(i & 1 ? BSK_STORE_PUT : BSK_STORE_GET, "k", i), "deposit %u", i);
    CHECK(!bsk_store_request(BSK_STORE_GET, "k", 0), "the ninth, the queue full: refused");
    serve();
    while (bsk_store_result(&r)) in_order = in_order && r.op == (n++ & 1 ? BSK_STORE_PUT : BSK_STORE_GET);
    CHECK(n == 8 && in_order, "eight results, in order (%u)", n);
}

int main(void)
{
    t_codes();
    t_get();
    t_put_del();
    t_init();
    t_order();
    printf("board store: %d checks, %d failure(s)\n", checks, fails);
    return fails ? 1 : 0;
}
