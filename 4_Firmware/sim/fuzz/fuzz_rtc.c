/* The RTC memory read back by restore_init (components/session/restore.c), the recovery position (bsk_session_keep_t,
 * RTC_NOINIT_ATTR on the board, main/main.c), arbitrary data given to the bsk_session_init of a warm or cold boot.
 * Properties P1 (sanitizers), P2, P3, P4 and P8.
 *
 * The bench is test_session_script's (the recovery memory, p->keep): the real SESSION, TRANSACTION, bench_core, the
 * journal and the in-memory store (sim/store_sim.c), behind the scripted PHY (sim/test/phy_script.c). The scripted
 * lens is the 135 of the traces (sim/sources135.c, like test_session_script's lens_135): handshake, init replies,
 * stream after 0x0A; a scripted motor behind the stream moves 250 steps per frame toward the 0x1D target and acks
 * 1D 00 on arrival, like test_session_script's motor(). The lens is nominal: only the memory is rogue. No user
 * gesture, no host line.
 *
 * A case: the memory image, sizeof(bsk_session_keep_t) bytes (key, position, direction, padding byte, sum), then one
 * byte: bit 0 warm boot (p->warm), bit 1 a mark stored for the 135 (20000, increasing), bit 2 the journal under
 * LOG ALL (else LOG ON). The memory is never summarised by a seed.
 *
 * The oracles, written by hand:
 *   - the memory at bsk_session_init: read back as is if the boot is warm, its FNV-1a sum correct (computed here from
 *     the definition of FNV-1a, like test_session_script) and its direction in bsk_approach_t (0 to 2); cleared (to
 *     zero) otherwise (restore.h, restore_init; bsk_session.h, p->warm);
 *   - the end of boot (bsk_session.h, the recovery position: "Recovery prefers it over the mark for the same key";
 *     restore.c, restore_plan): memory read back with the 135's key (01030800bf087, its key computed by hand in
 *     test_session_script, KEY135: the first 13 bytes, then a zero, strcmp) and its position within the 0x06 limits
 *     narrowed by 5 (13878..30733, those of traces/: 13873, 30738): READY on it; out of the limits: READY without
 *     motion, no fallback to the mark; without memory for this key: the mark if stored, else READY without motion
 *     (14623, the position of the traces' 0x06);
 *   - P3: each observed transition is in the session's table (the rows without HOST, copied below); FAULT carries
 *     only E_LOST or E_HOME_FAILED; no sequence state is held beyond its T_max (below);
 *   - P4: after each step, the snapshot (bsk_contract.h, bsk_status_t);
 *   - P8: no write submitted to the store (store.c, header: "Writes occur only for user mark actions"), here with no
 *     gesture;
 *   - P2: at most 64 bsk_phy_poll per bsk_session_step (STEP_EVENTS, session.c; wrapper --wrap=bsk_phy_poll), virtual
 *     time advancing. */
#define _POSIX_C_SOURCE 200809L

#include <string.h>

#include "bsk_journal.h"
#include "bsk_session.h"
#include "fuzz.h"
#include "../test/phy_script.h"
#include "sources135.h"
#include "store_sim.h"

const char   FZ_TARGET[] = "rtc";
const size_t FZ_CAP = 64;

enum { C_MEMORY, C_STATE, C_TRANSITION, C_FAULT, C_DURATION, C_END, C_TARGET, C_SNAPSHOT, C_NVS, C_POLL, C_TIME, C_LINE,
       C_N };

const fz_check_t FZ_CHECKS[] = {
    [C_MEMORY] = {"P4", "memory", "restore.h, restore_init; bsk_session.h, p->warm: reread if warm, its FNV-1a sum and "
                                    "its direction (0 to 2) correct; cleared otherwise"},
    [C_STATE] = {"P3", "state", "PROTOCOL.md § 7 (boot_state, eight states); bsk_contract.h, bsk_session_state_t"},
    [C_TRANSITION] = {"P3", "transition", "the session's transition table, the rows without HOST (allowed, fuzz_rtc.c; "
                                          "session.c): a resume, RECOVERING, starts again at POWERING without cutting "
                                          "the rails (PROTOCOL.md § 7)"},
    [C_FAULT] = {"P3", "fault", "session.c, to_fault: only E_LOST (the fourth consecutive failure, PROTOCOL.md § 7) and "
                                "E_HOME_FAILED lead to FAULT"},
    [C_DURATION] = {"P3", "duration", "no sequence state held longer than its T_max (TMAX, fuzz_rtc.c, from "
                                "bsk_session_params_default and the deadlines of motion.c)"},
    [C_END] = {"P3", "end", "PROTOCOL.md § 7: with the nominal lens, the start-up reaches READY in bounded time"},
    [C_TARGET] = {"P3", "target", "bsk_session.h (the resume position) and restore.c (restore_plan): the resume position "
                                "of the same key within the bounds, otherwise nothing; without it, the mark"},
    [C_SNAPSHOT] = {"P4", "snapshot", "bsk_contract.h, bsk_status_t: aperture within 0x0E00..0x2000 "
                                          "or 0, range with CAP_APERTURE, limits_valid => min <= max and "
                                          "CAP_LIMITS_REPORTED, position_valid => READY"},
    [C_NVS] = {"P8", "nvs", "components/store/store.c, at the top: 'Writes occur only for user mark actions'"},
    [C_POLL] = {"P2", "poll", "session.c, STEP_EVENTS: at most 64 PHY events per step"},
    [C_TIME] = {"P2", "time", "bsk_session.h, bsk_session_step and bsk_session_next: each step returns, virtual "
                                "time advances, a deadline is handled"},
    [C_LINE] = {"P6", "line", "bsk_journal.h, BSK_JOURNAL_LINE: each log line fits in 320 bytes, the capacity it "
                                "publishes and the buffer of journal_task (host_usb.c)"},
};
const size_t FZ_N_CHECKS = C_N;

int fz_cmd(int argc, char **argv)
{
    (void)argc;
    (void)argv;
    return -1;
}

#define MS      1000u
#define T0      (1000u * MS)
#define T_END   (12000u * MS)     /* boot watched for 12 s, beyond each T_max chained there without failure */
#define KEY135  "01030800bf087"   /* test_session_script, KEY135: the traces' 135 key, computed by hand */
#define FMIN    13878             /* the traces' 0x06 limits (13873, 30738), narrowed by 5 (lens_rx.c, LIMIT_MARGIN) */
#define FMAX    30733
#define POS0    14623             /* the position in the traces' 0x06 */
#define MARK_AT  20000

/* T_max of each sequence state, in µs, written by hand:
 *   - POWERING: the rails, 50 ms each (bsk_phy.h, bsk_phy_lines), the two handshake LENS_CS waits (handshake_ms,
 *     500 ms each, bsk_session_params_default), plus 100 ms: 1.2 s;
 *   - IDENTIFYING: the init 0x10 deadline (init_home_ms, 8 s), nine other requests at the longest of theirs (info_ms,
 *     400 ms), the first 0x05 (first05_ms, 500 ms), the mark read (500 ms, session.c, MARK_WAIT_MS): 12.6 s;
 *   - HOMING: home_ms (20 s) and still_ms (3 s): 23 s;
 *   - RESTORING: two gotos, each three missed 1 s starts then 10 s of awaited stillness (motion.c, START_MS,
 *     MOVE_STILL_MS), then a stop resent three times at 1.5 s (STOP_MS): 30.5 s;
 *   - RECOVERING: retry_wait_ms, 3 s, plus 1 ms. */
static const uint64_t TMAX[8] = {0, 1200u * MS, 12600u * MS, 23000u * MS, 30500u * MS, 0, 3001u * MS, 0};

/* The session's transition table, rows without HOST: from -> to. Plus "any state but OFF -> OFF" (D2 falling). */
static bool allowed(uint8_t from, uint8_t to)
{
    if (from != SESSION_OFF && to == SESSION_OFF) return true;
    switch (from) {
    case SESSION_OFF: return to == SESSION_POWERING;
    case SESSION_POWERING: return to == SESSION_IDENTIFYING;
    case SESSION_IDENTIFYING:
        return to == SESSION_HOMING || to == SESSION_READY || to == SESSION_RESTORING || to == SESSION_RECOVERING ||
               to == SESSION_FAULT;
    case SESSION_HOMING:
        return to == SESSION_READY || to == SESSION_RESTORING || to == SESSION_FAULT || to == SESSION_RECOVERING;
    case SESSION_RESTORING: return to == SESSION_READY || to == SESSION_RECOVERING || to == SESSION_FAULT;
    case SESSION_READY: return to == SESSION_RECOVERING || to == SESSION_FAULT;
    case SESSION_RECOVERING: return to == SESSION_POWERING;
    default: return false;
    }
}

/* 32-bit FNV-1a from its definition (h = 2166136261, then h = (h ^ byte) * 16777619), over the key (its 16 bytes), the
 * position (low byte first) and the direction. */
static uint32_t fnv(const bsk_session_keep_t *k)
{
    uint32_t h = 2166136261u;
    uint8_t b[BSK_STORE_KEY_MAX + 3];
    memcpy(b, k->key, BSK_STORE_KEY_MAX);
    b[BSK_STORE_KEY_MAX] = (uint8_t)k->pos;
    b[BSK_STORE_KEY_MAX + 1] = (uint8_t)(k->pos >> 8);
    b[BSK_STORE_KEY_MAX + 2] = k->dir;
    for (size_t i = 0; i < sizeof b; i++) h = (h ^ b[i]) * 16777619u;
    return h;
}

/* ─────────────────────────── the scripted motor ─────────────────────────── */

static struct {
    int32_t pos, target;
    bool    run;
} M;

static void set_pos(uint16_t pos)
{
    g_ps.m06[3] = (uint8_t)pos;
    g_ps.m06[4] = (uint8_t)(pos >> 8);
}

/* The 0x1D of the 0x04 (message offsets 14-16); 250 steps per frame; 1D 00 after the 0x06 of arrival (samyang.md
 * § 4.4), like test_session_script's motor() with `ack`. */
static void motor(const bsk_frame_t *f, uint64_t t)
{
    bool ack = false;
    (void)t;
    if (f->cls == 1 && f->msg[0] == 0x1C) M.run = false;
    if (!(f->cls == 1 && f->msg[0] == 0x04)) return;
    if (f->len == 19 && f->msg[14] == 0x1D) {
        M.target = f->msg[15] | f->msg[16] << 8;
        M.run = M.target != M.pos;
        ack = !M.run;
    } else if (M.run) {
        int32_t d = M.target - M.pos;
        M.pos += d > 250 ? 250 : d < -250 ? -250 : d;
        if (M.pos == M.target) {
            M.run = false;
            ack = true;
        }
    }
    set_pos((uint16_t)M.pos);
    g_ps.n06 = 40;
    if (ack) {
        g_ps.m06[40] = 0x1D;
        g_ps.m06[41] = 0x00;
        g_ps.n06 = 42;
    }
}

static void answer_src(uint8_t type, src_id_t id, uint64_t delay_us)
{
    uint8_t m[BSK_MSG_MAX];
    size_t n = sources135_msg(id, m, sizeof m);
    ps_answer(type, m, n, delay_us);
}

/* ─────────────────────────── the step, observed ─────────────────────────── */

static unsigned polls;
bool __real_bsk_phy_poll(bsk_phy_event_t *ev);
bool __wrap_bsk_phy_poll(bsk_phy_event_t *ev);
bool __wrap_bsk_phy_poll(bsk_phy_event_t *ev)
{
    polls++;
    return __real_bsk_phy_poll(ev);
}

static fz_ctx_t *C;
static uint8_t   state;
static uint64_t  since;
static bool      saw_restoring;

static void observer(uint64_t t)
{
    bsk_status_t s;
    static char b[4096];
    uint32_t gen;
    size_t n;
    bsk_session_status(&s);
    while ((n = bsk_journal_take(b, sizeof b, &gen)) > 0)
        if (n >= 320) fz_fail(C, C_LINE, "t=%llu: a log line of %zu bytes", (unsigned long long)t, n);
    if (s.session_state > SESSION_FAULT) {
        fz_fail(C, C_STATE, "t=%llu: state %u", (unsigned long long)t, s.session_state);
        return;
    }
    if (s.session_state != state) {
        fz_tr(C, "t=%llu %s -> %s", (unsigned long long)t, bsk_state_name(state), bsk_state_name(s.session_state));
        if (!allowed(state, s.session_state))
            fz_fail(C, C_TRANSITION, "t=%llu: %s -> %s", (unsigned long long)t, bsk_state_name(state),
                    bsk_state_name(s.session_state));
        state = s.session_state;
        since = t;
        if (state == SESSION_RESTORING) saw_restoring = true;
    }
    if (state == SESSION_FAULT && s.last_error != E_LOST && s.last_error != E_HOME_FAILED)
        fz_fail(C, C_FAULT, "t=%llu: FAULT on %s", (unsigned long long)t, bsk_err_token(s.last_error));
    if (TMAX[state] && t - since > TMAX[state])
        fz_fail(C, C_DURATION, "t=%llu: %s held %llu µs", (unsigned long long)t, bsk_state_name(state),
                (unsigned long long)(t - since));
    if ((s.aperture_current && (s.aperture_current < 0x0E00 || s.aperture_current > 0x2000)) ||
        ((s.capabilities & CAP_APERTURE) ? s.aperture_min < 0x0E00 || s.aperture_max > 0x2000 || s.aperture_min > s.aperture_max
                                         : s.aperture_min || s.aperture_max) ||
        (s.limits_valid ? s.focus_min > s.focus_max || !(s.capabilities & CAP_LIMITS_REPORTED) : s.focus_min || s.focus_max) ||
        (s.position_valid && s.session_state != SESSION_READY))
        fz_fail(C, C_SNAPSHOT, "t=%llu: state %s aperture %04X range %04X..%04X cap %lX bounds %d %ld..%ld position %d",
                (unsigned long long)t, bsk_state_name(s.session_state), s.aperture_current, s.aperture_min, s.aperture_max,
                (unsigned long)s.capabilities, s.limits_valid, (long)s.focus_min, (long)s.focus_max, s.position_valid);
}

static void run_until(uint64_t t_end)
{
    uint64_t prev = UINT64_MAX;
    unsigned same = 0;
    while (C->check < 0) {
        uint64_t t = ps_next(), ts = bsk_session_next();
        if (ts < t) t = ts;
        if (t > t_end) t = t_end;
        ps_run(t);
        polls = 0;
        bsk_session_step(t);
        if (polls > 64) fz_fail(C, C_POLL, "t=%llu: %u bsk_phy_poll in one step", (unsigned long long)t, polls);
        observer(t);
        if (t >= t_end) break;
        same = t == prev ? same + 1 : 0;
        prev = t;
        if (same > 100000) fz_fail(C, C_TIME, "time no longer advances at %llu µs", (unsigned long long)t);
    }
}

/* ─────────────────────────── the case ─────────────────────────── */

void fz_run(fz_ctx_t *c, const uint8_t *d, size_t n)
{
    static bsk_session_keep_t K;
    static bsk_session_params_t P;
    bsk_session_keep_t got;
    uint8_t flags = n > sizeof K ? d[sizeof K] : 0;
    bool warm = flags & 1u, reread, key_ok;
    bsk_status_t s;
    int32_t expected;
    C = c;
    memset(&K, 0, sizeof K);
    memcpy(&K, d, n < sizeof K ? n : sizeof K);
    got = K;
    reread = warm && K.sum == fnv(&K) && K.dir <= 2;
    key_ok = reread && !memcmp(K.key, KEY135, 13) && K.key[13] == '\0';
    expected = key_ok ? (K.pos >= FMIN && K.pos <= FMAX ? K.pos : POS0) : (flags & 2u) ? MARK_AT : POS0;

    ps_init(T0);
    store_sim_reset();
    if (flags & 2u) store_sim_poke(KEY135, MARK_AT | 1u << 16);
    bsk_session_params_default(&P);
    P.keep = &K;
    P.warm = warm;
    bsk_journal_init(ps_now);
    bsk_journal_set(true, (flags & 4u) != 0);
    bsk_session_init(&P);
    if (c->trace) {
        char h[2 * sizeof got.key + 1];
        for (size_t i = 0; i < sizeof got.key; i++) snprintf(h + 2 * i, 3, "%02X", (unsigned)(uint8_t)got.key[i]);
        fz_tr(c, "memory: key %s", h);
    }
    fz_tr(c, "memory: pos=%u dir=%u sum=%08lX (FNV %08lX), %s, mark %s: %s; expected READY at %ld",
          got.pos, got.dir, (unsigned long)got.sum, (unsigned long)fnv(&got), warm ? "warm" : "cold",
          (flags & 2u) ? "stored" : "absent", reread ? (key_ok ? "reread, key of the 135" : "reread, other key") : "cleared",
          (long)expected);
    {
        static const bsk_session_keep_t ZERO;
        if (reread ? memcmp(&K, &got, sizeof K) : memcmp(&K, &ZERO, sizeof K)) {
            fz_fail(c, C_MEMORY, "at bsk_session_init: %s expected, %s", reread ? "reread as is" : "cleared",
                    memcmp(&K, &ZERO, sizeof K) ? "not zero" : "cleared");
            return;
        }
    }
    answer_src(0x01, SRC_R01, 5 * MS);
    answer_src(0x07, SRC_R07, 5 * MS);
    answer_src(0x08, SRC_R08, 5 * MS);
    answer_src(0x0B, SRC_R0B, 5 * MS);
    answer_src(0x09, SRC_R09, 5 * MS);
    answer_src(0x0D, SRC_R0D, 5 * MS);
    answer_src(0x10, SRC_R10, 700 * MS);
    answer_src(0x0A, SRC_R0A, 5 * MS);
    g_ps.n05 = (uint16_t)sources135_msg(SRC_T05, g_ps.m05, sizeof g_ps.m05);
    g_ps.n06 = (uint16_t)sources135_msg(SRC_T06, g_ps.m06, sizeof g_ps.m06);
    g_ps.flow_on_0a = true;
    g_ps.handshake = true;
    g_ps.on_send = motor;
    memset(&M, 0, sizeof M);
    M.pos = g_ps.m06[3] | g_ps.m06[4] << 8;
    state = SESSION_OFF;
    since = T0;
    saw_restoring = false;
    ps_presence(true);
    run_until(T0 + T_END);
    if (c->check >= 0) return;
    bsk_session_status(&s);
    fz_tr(c, "end: %s, position %ld (valid %d), motor at %ld, %lu write(s) to the store", bsk_state_name(s.session_state),
          (long)s.focus_position, s.position_valid, (long)M.pos, (unsigned long)g_store_sim.writes);
    if (s.session_state != SESSION_READY) fz_fail(c, C_END, "at %u s: %s, not READY", T_END / 1000000u, bsk_state_name(s.session_state));
    else if (s.focus_position != expected || M.pos != expected)
        fz_fail(c, C_TARGET, "READY at %ld (the motor at %ld), expected %ld (%s)", (long)s.focus_position, (long)M.pos,
                (long)expected, key_ok ? "the resume position" : (flags & 2u) ? "the mark" : "without motion");
    else if (g_store_sim.writes) fz_fail(c, C_NVS, "%lu write(s) deposited without gesture", (unsigned long)g_store_sim.writes);
}

/* ─────────────────────────── the generator ─────────────────────────── */

size_t fz_gen(fz_rng_t *r, uint8_t *out, size_t cap)
{
    static const uint16_t POS[] = {0, 1, FMIN - 1, FMIN, FMIN + 1, POS0, POS0 + 1, MARK_AT, FMAX - 1, FMAX, FMAX + 1, 30738,
                                   65535};
    bsk_session_keep_t k;
    uint32_t q = fz_below(r, 100);
    uint8_t *b = (uint8_t *)&k;
    (void)cap;
    for (size_t i = 0; i < sizeof k; i++) b[i] = (uint8_t)fz_next(r);   /* padding too: uninitialised RAM */
    if (q < 60) {                                       /* the 135 key, terminated */
        memset(k.key, 0, sizeof k.key);
        memcpy(k.key, KEY135, 13);
        if (fz_chance(r, 1, 4))                         /* bytes after the zero */
            for (size_t i = 14; i < sizeof k.key; i++) k.key[i] = (char)(1 + fz_below(r, 255));
    } else if (q < 70) {                                /* the 135 key, unterminated */
        memcpy(k.key, KEY135, 13);
        for (size_t i = 13; i < sizeof k.key; i++) k.key[i] = (char)(1 + fz_below(r, 255));
    } else if (q < 80) {                                /* another 13-character key */
        memset(k.key, 0, sizeof k.key);
        memcpy(k.key, KEY135, 13);
        k.key[fz_below(r, 13)] ^= (char)(1 + fz_below(r, 7));
    }
    k.pos = fz_chance(r, 1, 2) ? POS[fz_below(r, sizeof POS / sizeof POS[0])] : (uint16_t)fz_next(r);
    {
        static const uint8_t OUTSIDE[] = {3, 4, 0x7F, 0x80, 0xFF}; /* outside bsk_approach_t */
        uint32_t qd = fz_below(r, 10);
        k.dir = (uint8_t)(qd < 7 ? fz_below(r, 3) : qd < 9 ? OUTSIDE[fz_below(r, sizeof OUTSIDE)] : fz_next(r));
    }
    if (fz_chance(r, 3, 4)) k.sum = fnv(&k);            /* correct sum */
    else if (fz_chance(r, 1, 2)) k.sum = fnv(&k) ^ (1u << fz_below(r, 32));
    memcpy(out, &k, sizeof k);
    out[sizeof k] = (uint8_t)((fz_chance(r, 6, 7) ? 1u : 0u) | (fz_chance(r, 1, 2) ? 2u : 0u) | (fz_chance(r, 1, 4) ? 4u : 0u));
    return sizeof k + 1;
}
