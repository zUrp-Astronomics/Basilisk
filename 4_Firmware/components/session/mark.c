/* The mark (mark.h), cached over STORE. The cache changes only after storage success. A failed
 * write retains the old mark; a failed read leaves this key unavailable and is not automatically
 * retried. A missing key is distinct from a read error, and a stored value decode rejects is a read
 * error: it is journaled as one, and a later write overwrites it. */
#include "mark.h"

#include <stdio.h>
#include <string.h>

#include "bsk_journal.h"
#include "bsk_store.h"
#include "lens_rx.h"

#define BTN_BIT     0x08u        /* 0x05 data offset 64, button bit 3. */
#define BTN_LONG_US 1000000u     /* Shortest long press. */
/* Very long holds do not overwrite the mark, including a button held through homing. */
#define BTN_HOLD_US 4000000u
/* Longest gap between two 0x05 carrying offset 64 before button observation counts as
 * interrupted: six 0x05 periods. 0x05 comes once per pair every 16.67 ms (60 Hz;
 * 7_Docs/E-Mount/traces/195_samyang.txt, measured by frame sequence numbers: 2525 steps in
 * 42 084 ms, each with its 0x05). This allows at most five consecutive lost 0x05 and bounds
 * press-duration error to 100 ms, a tenth of the long-press threshold. */
#define BTN_GAP_US  100000u
#define DIR_SHIFT   16u          /* Direction field of the stored value (encode). */

/* The read of the current key. MK_NO_KEY is zero: clearing k leaves it. */
typedef enum {
    MK_NO_KEY = 0,
    MK_ASK,                              /* Read not yet submitted because the queue was full. */
    MK_WAIT,                             /* Read submitted, identified by want. */
    MK_VALID,                            /* m is the mark of this key. */
    MK_ABSENT,                           /* The key holds no value. */
    MK_FAILED,                           /* Read error, or a stored value decode rejects. */
} mk_load_t;

static struct {
    char       key[BSK_STORE_KEY_MAX];
    mk_load_t  load;
    uint32_t   want;                     /* Submission ordinal identifying the awaited read. */
    bsk_mark_t m;

    bool       have_pos;
    uint16_t   pos;
    uint8_t    dir;

    bool       pressed;
    uint64_t   t_press;
    uint8_t    press_state;
    bool       lost;                     /* Observation interrupted: ignore until release. */
    bool       seen;                     /* A 0x05 with offset 64 seen this session, last at t_seen. */
    uint64_t   t_seen;
    bool       cut;                      /* A 0x05 without offset 64 decoded since t_seen. */
} k;

/* STORE returns exactly one result per accepted submission in FIFO order. Match reads by
 * ordinal; these counters follow the queue across session forget, not the lens session. */
static uint32_t sent, got;

/* Count committed user writes/deletes across lens sessions; passive reloads must not look like
 * gestures to the LED. */
static uint16_t sets, clears;

/* One pending write makes every write result unambiguous: another gesture is submitted only after
 * cmd.c consumes this result through mark_written, so the requester always receives it. A result
 * collected mid-step (mark_frame polls on key change) is consumed only at the end of the step
 * (cmd_mark_poll), so mark_set also refuses while done is set: a long press handled meanwhile
 * would replace that result, and its requester would never receive it. mark_clear needs no such
 * check: only host lines call it, served after the step once done has been read. Keep the outcome
 * across session forget because STORE still completes it. */
static struct {
    bool           wait;
    bool           done;
    bool           ok;
    bsk_store_op_t op;
    bsk_mark_t     m;
} w;

static bool deposit(bsk_store_op_t op, uint32_t v)
{
    if (!bsk_store_request(op, k.key, v)) return false;
    sent++;
    return true;
}

/* Persistent layout: position in bits 0..15, direction in 16..23; bits 24..31 are reserved.
 * Legacy position-only values mean unknown direction. */
static uint32_t encode(const bsk_mark_t *m) { return (uint32_t)m->position | (uint32_t)m->approach_dir << DIR_SHIFT; }

/* An invalid direction must not discard an otherwise usable position. */
static bool decode(uint32_t v, bsk_mark_t *m)
{
    uint8_t dir = (uint8_t)(v >> DIR_SHIFT);
    if (v >> 24) return false;
    m->position = (int32_t)(v & 0xFFFFu);
    m->approach_dir = dir <= BSK_APPROACH_DECREASING ? dir : BSK_APPROACH_UNKNOWN;
    return true;
}

/* Persistent key format: five identity bytes in lowercase hex, then rounded nominal millimetres
 * masked to 12 bits in three hex digits. Changing this 13-character format hides existing marks.
 * Empty without identity or valid 0x05. */
static void key_of(char *out, size_t cap)
{
    const lens_rx_t *l = lens_rx();
    out[0] = '\0';
    if (!l->have_id || !l->have05) return;
    snprintf(out, cap, "%02x%02x%02x%02x%02x%03x", l->id[0], l->id[1], l->id[2], l->id[3], l->id[4],
             (unsigned)(((l->focal_nominal + 5) / 10) & 0xFFF));
}

static void ask(void)
{
    if (k.load != MK_ASK || !deposit(BSK_STORE_GET, 0)) return;
    k.load = MK_WAIT;
    k.want = sent;
}

static void reload(void)
{
    k.load = k.key[0] != '\0' ? MK_ASK : MK_NO_KEY;
    ask();
}

/* Count/log successful persistence even if the current key changed; publish only for the
 * matching key. FIFO results mean any earlier read has already completed, and a later or
 * not-yet-submitted read is obsolete once this stored value is known. */
static void stored(const char *key)
{
    if (w.op == BSK_STORE_PUT) {
        sets++;
        bsk_journal_mark(BSK_MARK_SET, key, &w.m);
    } else {
        clears++;
        bsk_journal_mark(BSK_MARK_CLEAR, key, NULL);
    }
    if (strcmp(key, k.key)) return;
    k.m = w.m;
    k.load = w.op == BSK_STORE_PUT ? MK_VALID : MK_ABSENT;
}

static void on_result(const bsk_store_res_t *r)
{
    got++;
    if (r->op == BSK_STORE_GET) {
        /* Ignore a read superseded by key change or a committed write. */
        if (k.load != MK_WAIT || got != k.want) return;
        if (r->ok) k.load = decode(r->value, &k.m) ? MK_VALID : MK_FAILED;
        else k.load = r->err ? MK_FAILED : MK_ABSENT;
        if (k.load == MK_FAILED) bsk_journal_mark(BSK_MARK_LOAD_ER, r->key, NULL);
        return;
    }
    w.wait = false;
    w.done = true;
    w.ok = r->ok;
    if (r->ok) stored(r->key);
    else bsk_journal_mark(BSK_MARK_STORE_ER, r->key, NULL);
}

/* Poll after admission because the result may already be available; leave write tracking
 * untouched when submission fails. */
static bool write(bsk_store_op_t op, const bsk_mark_t *m)
{
    if (!deposit(op, encode(m))) return false;
    w.wait = true;
    w.done = false;
    w.op = op;
    w.m = *m;
    mark_poll();
    return true;
}

void mark_poll(void)
{
    bsk_store_res_t r;
    ask();
    while (bsk_store_result(&r)) on_result(&r);
}

void mark_init(void)
{
    bsk_store_res_t r;
    while (bsk_store_result(&r)) {}
    sent = got = 0;
    sets = clears = 0;
    memset(&w, 0, sizeof w);
    memset(&k, 0, sizeof k);
}

void mark_forget(void) { memset(&k, 0, sizeof k); }

void mark_frame(uint8_t type)
{
    const lens_rx_t *l = lens_rx();
    char nk[BSK_STORE_KEY_MAX];
    if (type == 0x06) {
        if (k.have_pos && l->pos != k.pos) k.dir = l->pos > k.pos ? BSK_APPROACH_INCREASING : BSK_APPROACH_DECREASING;
        k.pos = l->pos;
        k.have_pos = true;
    }
    if (type != 0x05) return;
    key_of(nk, sizeof nk);
    if (!strcmp(nk, k.key)) return;
    memcpy(k.key, nk, sizeof nk);
    reload();
    mark_poll();
}

/* Saving an explicit target has no observed approach direction; only BSK_MARK_HERE can preserve
 * it. */
bsk_err_t mark_set(int32_t arg)
{
    const lens_rx_t *l = lens_rx();
    bsk_mark_t m = {.position = arg, .approach_dir = BSK_APPROACH_UNKNOWN};
    if (!k.key[0]) return E_NOCAP;
    if (!l->lim) return E_LIMIT;
    if (arg == BSK_MARK_HERE) {
        m.position = l->pos;
        m.approach_dir = k.dir;
    }
    if (m.position < l->fmin || m.position > l->fmax) return E_LIMIT;
    if (w.wait || w.done || !write(BSK_STORE_PUT, &m)) return E_BUSY;
    return E_OK;
}

bsk_err_t mark_clear(void)
{
    const bsk_mark_t none = {0};
    if (!k.key[0]) return E_NOCAP;
    if (w.wait || !write(BSK_STORE_DEL, &none)) return E_BUSY;
    return E_OK;
}

bool mark_written(bool *ok)
{
    if (!w.done) return false;
    w.done = false;
    *ok = w.ok;
    return true;
}

uint16_t mark_sets(void) { return sets; }
uint16_t mark_clears(void) { return clears; }

bool mark_get(bsk_mark_t *m)
{
    if (k.load != MK_VALID) return false;
    *m = k.m;
    return true;
}

bool mark_loading(void) { return k.load == MK_ASK || k.load == MK_WAIT; }

bool mark_failed(void) { return k.load == MK_FAILED; }

const char *mark_key(void) { return k.key; }

uint8_t mark_dir(void) { return k.dir; }

/* Decided on release: under 1 s short, 1 to 4 s long, 4 s or more nothing. A button already down
 * in the session's first 0x05 carrying offset 64 starts an observed press at that instant.
 * Duration is measured between two observations of the bit, valid only if observation was not
 * interrupted by a 0x05 without offset 64 or by more than BTN_GAP_US between two 0x05 carrying it
 * (0x05 staleness is one case). Measured across a gap it is wrong: a short press can read as a long
 * one and overwrite the mark instead of going to it. A press down before or found down after an
 * interruption is therefore lost until its observed release (*lost): a button still down when
 * observation resumes is not a new press; the first-0x05 rule applies only at session start. */
bool mark_button(uint64_t t, uint8_t state, bsk_btn_t *press, uint8_t *at, bool *lost)
{
    const lens_rx_t *l = lens_rx();
    bool down, cut;
    uint64_t d = t - k.t_press;
    if (!l->have64) {
        k.cut = true;
        return false;
    }
    down = l->o64 & BTN_BIT;
    cut = k.seen && (k.cut || t > k.t_seen + BTN_GAP_US);
    k.cut = false;
    k.seen = true;
    k.t_seen = t;
    if (cut && (k.pressed || down)) k.lost = true;
    if (down == k.pressed) return false;
    k.pressed = down;
    if (down) {
        k.t_press = t;
        k.press_state = state;
        return false;
    }
    *press = d < BTN_LONG_US ? BSK_BTN_SHORT : d < BTN_HOLD_US ? BSK_BTN_LONG : BSK_BTN_HELD;
    *at = k.press_state;
    *lost = k.lost;
    k.lost = false;
    return true;
}
