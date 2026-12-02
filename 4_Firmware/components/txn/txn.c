/* TRANSACTION, the bus scheduler: the periodic 0x03/0x04 pairs and one-shot requests. Every frame
 * passes through bench_core; response-correlation and held-send contracts are in bsk_txn.h. */
#include "bsk_txn.h"

#include <string.h>

#include "bsk_bench_core.h"
#include "bsk_journal.h"

/* Transmission never waits for LENS_CS. SESSION serializes all access; caller contracts are in
 * bsk_txn.h. */

/* Pair phases derived from NEX-7 measurements: 0x03 measured at VD + 8.58 ms, configured as 8.6
 * ms; 0x04 at VD + 10.1 ms. */
#define PAIR03_US 8600u
#define PAIR04_US 10100u
/* A pair that misses its window is skipped, never replayed in a burst: there is no catch-up. This
 * window is measured at step entry, not at UART emission; on_time() must use the real clock reference even during
 * deadline catch-up. */
#define PAIR_WINDOW_US 2000u

static struct {
    bsk_txn_state_t state;
    /* Original request payload retained for reply matching. */
    uint8_t         q[BSK_MSG_MAX];
    uint16_t        q_len;
    uint64_t        deadline;
    bsk_err_t       err;
    bsk_frame_t     reply;
    bool            loop;
    bsk_bench_lens_t lens;
    uint8_t         seq;
    uint8_t         m03[BSK_TXN_LOOP03_LEN];
    uint8_t         m04[BSK_MSG_MAX];          /* Base 0x04 payload followed by the attachment. */
    uint16_t        att_len;
    bool            att_late;
    bool            att_failed;
    bsk_txn_pair_fn observer;
    uint64_t        at03, at04;                /* UINT64_MAX means no scheduled frame. */
    uint32_t        n03;
    struct {
        uint8_t  cls;
        uint16_t len;
        uint32_t timeout_ms;
        uint8_t  msg[BSK_MSG_MAX];
        bsk_err_t out;
    /* Pending sends; class 1 results survive release until the slot is reused. */
    } held[BSK_TXN_HELD_MAX];
    uint8_t         n_held;
    uint8_t         last;
    bool            req_held;
    uint64_t        real;
    bsk_txn_late_t  late;
} x = {.at03 = UINT64_MAX, .at04 = UINT64_MAX, .last = BSK_TXN_SENT,
       .m03 = {
                   0x03, 0xC2, 0x2E, 0x00, 0x00, 0x00, 0x00, 0x00, 0x1C, 0x00, 0x00,
                   0x06, 0x00, 0x00, 0x02, 0x00, 0x02, 0x01, 0x00, 0x00, 0x00},
       .m04 = {0x04, 0x00, 0x00, 0x19, 0x81, 0x00, 0x00, 0x3D, 0x00, 0x00, 0x00, 0x01, 0x00, 0x00}};

static void seq_advance(void) { x.seq = (uint8_t)(x.seq >= 0xEF ? 0 : x.seq + 1); }

static bsk_err_t emit(uint8_t cls, const uint8_t *msg, uint16_t len)
{
    bsk_frame_t f = {.cls = cls, .seq = x.seq, .len = len};
    bsk_err_t e;
    memcpy(f.msg, msg, len);
    e = bsk_bench_send(&f, x.lens);
    if (e == E_OK) bsk_journal_tx(&f);
    else if (e == E_FORBIDDEN) bsk_journal_refused(&f);
    return e;
}

void bsk_txn_samyang(bsk_bench_lens_t lens) { x.lens = lens; }

static void request_out(const uint8_t *msg, uint16_t len, uint32_t timeout_ms, uint64_t now_us)
{
    bsk_err_t e = emit(2, msg, len);
    x.req_held = false;
    if (e != E_OK) {
        x.state = TXN_FAILED;
        x.err = e;
        return;
    }
    seq_advance();
    x.deadline = now_us + (uint64_t)timeout_ms * 1000u;
    x.state = TXN_WAIT;
}

/* at03 is cleared after its slot; at04 stays armed until pair_end. This is the interval in which
 * unrelated sends must wait. */
static bool between(void) { return x.at03 == UINT64_MAX && x.at04 != UINT64_MAX; }

/* Replacing a held class-2 request reuses its slot; it must not consume another queue entry. */
static bool hold(uint8_t cls, const uint8_t *msg, uint16_t len, uint32_t timeout_ms)
{
    uint8_t i = x.n_held;
    if (cls == 2)
        for (uint8_t k = 0; k < x.n_held; k++)
            if (x.held[k].cls == 2) i = k;
    if (i == BSK_TXN_HELD_MAX) return false;
    x.held[i].cls = cls;
    x.held[i].len = len;
    x.held[i].timeout_ms = timeout_ms;
    memcpy(x.held[i].msg, msg, len);
    if (i == x.n_held) x.n_held++;
    return true;
}

static void release(uint64_t now_us)
{
    for (uint8_t k = 0; k < x.n_held; k++) {
        if (x.held[k].cls == 2) {
            request_out(x.held[k].msg, x.held[k].len, x.held[k].timeout_ms, now_us);
            continue;
        }
        x.held[k].out = emit(1, x.held[k].msg, x.held[k].len);
        if (x.held[k].out == E_OK) seq_advance();
    }
    x.n_held = 0;
}

bsk_txn_state_t bsk_txn_request(const uint8_t *msg, uint16_t len, uint32_t timeout_ms, uint64_t now_us)
{
    memcpy(x.q, msg, len);
    x.q_len = len;
    if (between()) {
        if (!hold(2, msg, len, timeout_ms)) {
            x.state = TXN_FAILED;
            x.err = E_BUSY;
            return x.state;
        }
        x.req_held = true;
        x.state = TXN_WAIT;
        return x.state;
    }
    request_out(msg, len, timeout_ms, now_us);
    return x.state;
}

bsk_err_t bsk_txn_send(const uint8_t *msg, uint16_t len)
{
    bsk_err_t e;
    x.last = BSK_TXN_SENT;
    if (between()) {
        if (!hold(1, msg, len, 0)) return E_BUSY;
        x.last = (uint8_t)(x.n_held - 1);
        return E_OK;
    }
    e = emit(1, msg, len);
    if (e == E_OK) seq_advance();
    return e;
}

void bsk_txn_loop03(uint8_t off, uint8_t mask, uint8_t bits)
{
    x.m03[1 + off] = (uint8_t)((x.m03[1 + off] & ~mask) | (bits & mask));
}

void bsk_txn_loop04(uint8_t off, uint8_t mask, uint8_t bits)
{
    x.m04[1 + off] = (uint8_t)((x.m04[1 + off] & ~mask) | (bits & mask));
}

void bsk_txn_attach(const uint8_t *msg, uint16_t len)
{
    if (len) memcpy(x.m04 + BSK_TXN_LOOP04_LEN, msg, len);
    x.att_len = len;
    x.att_failed = false;
    x.att_late = x.n_held > 0;   /* A new goto must not overtake an already queued stop. */
}

bool bsk_txn_attach_failed(void) { return x.att_failed; }

uint8_t bsk_txn_held_place(void) { return x.last; }

/* Released or aborted slots are outside the active queue because n_held resets at pair end. */
bool bsk_txn_held_end(uint8_t place, bsk_err_t *e)
{
    if (place < x.n_held) return false;
    *e = x.held[place].out;
    return true;
}

void bsk_txn_loop_observer(bsk_txn_pair_fn fn) { x.observer = fn; }

void bsk_txn_loop(bool on)
{
    x.loop = on;
    if (on) return;
    x.at03 = x.at04 = UINT64_MAX;
    for (uint8_t k = 0; k < x.n_held; k++) x.held[k].out = E_ABORTED;
    x.n_held = 0;
    x.att_late = false;
    if (x.req_held) {
        x.req_held = false;
        x.state = TXN_FAILED;
        x.err = E_ABORTED;
    }
}

/* Release held sends before the observer: its callback may submit the next target. */
static void pair_end(bool sent, uint64_t now_us)
{
    x.at03 = x.at04 = UINT64_MAX;
    x.att_late = false;
    release(now_us);
    if (sent && x.observer) x.observer();
}

/* SESSION catches up by ticking at historical deadlines; comparing against that tick would make
 * every pair appear on time. */
static bool on_time(uint64_t due)
{
    uint64_t d = x.real > due ? x.real - due : 0;
    if (d <= PAIR_WINDOW_US) return true;
    x.late.n++;
    /* Truncated modulo 2^32 microseconds, about 71 minutes. */
    if (d > x.late.max_us) x.late.max_us = (uint32_t)d;
    return false;
}

/* Keep attachments after failed sends: a failed 0x04 may still have been transmitted (E_BUS_WRITTEN,
 * and conservatively any send failure), so mark possible duplicates for motion's acknowledgement
 * handling. A skipped slot, or a 0x04 never attempted after a failed 0x03, is not an attempt. An
 * attachment held behind a retained send (att_late) is not in this 0x04. */
static void pair_due(uint64_t now_us)
{
    if (x.at03 <= now_us) {
        bool out = on_time(x.at03) && emit(1, x.m03, sizeof x.m03) == E_OK;
        x.n03++;
        x.at03 = UINT64_MAX;
        if (!out) pair_end(false, now_us);
    }
    if (x.at04 <= now_us) {
        uint16_t att = x.att_late ? 0 : x.att_len;
        bool tried = on_time(x.at04);
        bool sent = tried && emit(1, x.m04, (uint16_t)(BSK_TXN_LOOP04_LEN + att)) == E_OK;
        if (sent) {
            seq_advance();
            if (att) x.att_len = 0;
        } else if (tried && att) {
            x.att_failed = true;
        }
        pair_end(sent, now_us);
    }
}
bool bsk_txn_loop_on(void) { return x.loop; }

/* Some lenses reply with sequence zero, so match distinguishing payload instead. Service replies
 * echo MainCmd/subcommand; 0x0B echoes the request; 0x0A may mask unsupported bits
 * (7_Docs/E-Mount/samyang.md § 6.1, tamron.md § 1.2). Identical attempts remain indistinguishable. */
static bool answers(const bsk_frame_t *f)
{
    const uint8_t *r = f->msg;
    if (r[0] != x.q[0]) return false;
    switch (r[0]) {
    case 0x40:
        return f->len >= 3 && r[1] == x.q[1] && r[2] == x.q[2];
    case 0x0B:
        return f->len == x.q_len && !memcmp(r, x.q, x.q_len);
    case 0x0A:
        if (f->len > x.q_len) return false;
        for (uint16_t i = 1; i < f->len; i++)
            if (r[i] & ~x.q[i]) return false;
        return true;
    default:
        return true;
    }
}
uint32_t bsk_txn_n03(void) { return x.n03; }

void bsk_txn_on_event(const bsk_phy_event_t *e)
{
    switch (e->kind) {
    case BSK_PHY_VD:
        if (x.loop) {
            x.at03 = e->t_us + PAIR03_US;
            x.at04 = e->t_us + PAIR04_US;
        }
        break;
    case BSK_PHY_FRAME:
        if (x.state == TXN_WAIT && !x.req_held && answers(&e->u.frame)) {
            x.reply = e->u.frame;
            x.state = TXN_DONE;
        }
        break;
    default:
        break;
    }
}

void bsk_txn_tick(uint64_t now_us)
{
    pair_due(now_us);
    if (x.state == TXN_WAIT && !x.req_held && now_us >= x.deadline) {
        x.err = E_TIMEOUT;
        x.state = TXN_FAILED;
    }
}

uint64_t bsk_txn_deadline(void) { return x.state == TXN_WAIT && !x.req_held ? x.deadline : UINT64_MAX; }

uint64_t bsk_txn_next(void)
{
    uint64_t t = bsk_txn_deadline();
    if (x.at03 < t) t = x.at03;
    return x.at04 < t ? x.at04 : t;
}
bsk_txn_state_t bsk_txn_state(void) { return x.state; }
bsk_err_t bsk_txn_error(void) { return x.err; }
const bsk_frame_t *bsk_txn_reply(void) { return &x.reply; }
void bsk_txn_ack(void) { x.state = TXN_IDLE; }

void bsk_txn_real(uint64_t now_us) { x.real = now_us; }
bsk_txn_late_t bsk_txn_late(void) { return x.late; }
void bsk_txn_late_clear(void) { x.late = (bsk_txn_late_t){0}; }
