/* The host line, as a byte harness for libFuzzer (fuzz.sh libfuzzer). Bytes received over USB go through the board's
 * framing, copied by hand from rx_task (frame_byte, rogue_host.c), and each delivered line goes to the real HOST layer
 * (components/host/host.c), on top of a scripted session whose state and acks the case chooses. Properties P1
 * (sanitizers), P2 (the driver's guard; the bounded deferred reply), P6 mute and P10.
 *
 * Why a scripted session: a case must play in a few microseconds for libFuzzer to learn; driving the real SESSION to
 * READY costs a fuzz_session scenario (a few cases per second, RAPPORT.txt). The
 * scripted session is the one of sim/test/test_host.c, reduced to the contract: it judges nothing and is not judged.
 * What it does not do: move by itself from one state to another according to the lens (its two states alternate at
 * the pace the case chooses), hold `held` after p0 and p1 (the header sets it, in OFF only), publish a mark stored by
 * js or jx (the header sets it).
 *
 * The caller's contract, held:
 *   - framing (rogue_host.h): a delivered line waits for its reply, nothing is framed before (host_usb.c, deliver);
 *   - the main.c loop, one turn per millisecond of virtual time: the (scripted) session step, bsk_host_observe, then at
 *     most one line (bsk_host_usb_service); after BSK_HOST_LATER, bsk_host_later every turn, after bsk_host_observe,
 *     and no other line before its reply (bsk_host.h);
 *   - the session holds bsk_session.h (bsk_session_command): for each command, a first ack within the call,
 *     ACK_REJECTED (final) or ACK_ACCEPTED; ATTACH, DETACH, CLEAR_FAULT and APERTURE_SET finish within the call; STOP,
 *     SET_MARK and CLEAR_MARK within the call or later; GOTO, MOVE and CUSTOM stay in flight at least one turn; during
 *     a flight, every command but STOP gets E_BUSY, and an accepted STOP finishes a GOTO or a MOVE (E_ABORTED); a
 *     pending mark refuses SET_MARK and CLEAR_MARK (E_BUSY); leaving READY finishes the flight (E_ABORTED); each final
 *     ack comes at most 3 turns after the deposit; a reason is a bsk_err.h error, never E_OK;
 *   - the snapshot holds bsk_contract.h (bsk_status_t): position_valid in READY only, limits_valid with an interval and
 *     CAP_LIMITS_REPORTED, the aperture range with CAP_APERTURE, codes in 0x0E00..0x2000 or 0, held in OFF only, mf,
 *     oss and ring within their enumeration, a lens_rx name (0x20..0x7E without `"`, no trailing space, at most 64
 *     bytes);
 *   - the sensor holds bsk_sensor.h: t_c in -4500..13000, rh_c in 0..10000, BSK_SENSOR_NONE only before the first
 *     known measurement; the measurement changes only at the step;
 *   - HOST is built as the suite builds it (sim/test/programs.sh): led.c, -lm, sim/stacks_sim.c, and a sensor, here
 *     the case's (bsk_sensor_read, like test_host and fuzz_climate); the real journal (journal.c), off at start as on
 *     the board.
 *
 * A case: a 32-byte header, the session, then the bytes received over USB, all arrived at instant 0.
 *   [0] state A, [1] state B (modulo 8); [2] the toggle: A and B alternate every [2] turns (0: A only), each state
 *       change logged as the session logs it (bsk_journal_session);
 *   [3] flags: 1 position_valid, 2 limits_valid, 4 moving, 8 held, 16 mark_valid, 32 CAP_APERTURE, 64 unused,
 *       128 CAP_LIMITS_REPORTED;
 *   [4..9] position, min, max (16 bits, little-endian); [10..15] current aperture, min, max (a code: 0, or
 *       0x0E00 + v % 0x1201); [16..17] the mark; [18..19] the model code (0: none);
 *   [20] the name (NAMES, modulo); [21] mf (bits 0-1), oss (2-3), ring (4-5) modulo 3, and 64: one unconfirmed stop
 *       per toggle; [22] last_error (modulo 16);
 *   [23] the sensor: measurement known at turn t if bit t % 8 is set; [24..25] t_c, [26..27] rh_c (modulo their
 *       domain);
 *   [28] DEBUG: 128 counters at 0xFFFFFFFF (else the byte's value), NVS state (byte >> 4) % 3;
 *   [29..31] the acks, byte b = [29 + k % 3] for the k-th deposited command: 128 refused; else accepted, finished
 *       (b >> 4) & 3 turns later (at least one for GOTO, MOVE, CUSTOM; within the call for ATTACH, DETACH,
 *       CLEAR_FAULT, APERTURE_SET, and for STOP outside READY and RESTORING), by ACK_FAILED if bit 64 is set and the
 *       command can fail, ACK_COMPLETED otherwise; the refusal or failure reason, the (b & 15)-th, modulo, of those the
 *       real session gives this command (reasons, below).
 * CUSTOM's 16 bytes are header bytes 0 to 15. Missing header bytes are 0.
 *
 * The oracles, written here by hand from PROTOCOL.md, asking nothing of host.c: a line's family (rhost_family), those
 * whose reply may wait (rhost_deferrable) and the mode a LOG line requests (rhost_log) are those of the rogue host
 * (rogue_host.c, written by hand from PROTOCOL.md § 1 to § 4). Per-command shapes, P4 on the HOST side and B4
 * admission (rhost_judge) are not judged here: they depend on what the real session does with each command, which the
 * scripted session does not imitate; fuzz_host judges them. */
#define _POSIX_C_SOURCE 200809L

#include <string.h>

#include "bsk_bench_core.h"
#include "bsk_contract.h"
#include "bsk_host.h"
#include "bsk_journal.h"
#include "bsk_led.h"
#include "bsk_sensor.h"
#include "bsk_session.h"
#include "fuzz.h"
#include "rogue_host.h"

const char   FZ_TARGET[] = "line";
const size_t FZ_CAP = 8192;

#define HEADER      32u
#define WAIT_MAX 4u      /* bsk_host_later calls that may still return BSK_HOST_LATER: the final ack comes at most 3
                            turns after the deposit, the reply on the turn that reads it */

enum { C_END, C_BUFFER, C_LINE, C_LONG, C_OK, C_MUTE, C_DIFF, C_N };

const fz_check_t FZ_CHECKS[] = {
    [C_END] = {"P10", "end", "PROTOCOL.md § 1 rules 1 and 2, § 4; bsk_host.h (bsk_host_line): `\\n` after a "
                             "Basilisk or Pinefeat line, the reply of a Moonlite read :G…# without line end, nothing to any "
                             "other `:…` line; BSK_HOST_LATER for CUSTOM, q, js and jx only; the deferred reply "
                             "ended by `\\n`"},
    [C_BUFFER] = {"P10", "buffer", "bsk_host.h, BSK_HOST_REPLY_MAX: the reply fits in the buffer"},
    [C_LINE] = {"P10", "one_line", "PROTOCOL.md § 1 rule 1: a reply is one line, without control byte"},
    [C_LONG] = {"P10", "length", "PROTOCOL.md § 1 rule 4: at most 15 characters for f r e a d s c and m<n>"},
    [C_OK] = {"P10", "ok", "PROTOCOL.md § 1 rule 5: never the substring ok in an error (except `i`, which returns a lens "
                           "name)"},
    [C_MUTE] = {"P6", "mute", "CLAUDE.md § Prohibitions; PROTOCOL.md § 1 rule 3, the board never speaks first: "
                              "log off (at boot, after LOG OFF), no `*` line"},
    [C_DIFF] = {"DEFERRED", "bound", "bsk_host.h (bsk_host_later) and bsk_session.h: the wait ends, each accepted "
                                     "command gets its final ack; the scripted session returns the final ack at most 3 turns after the deposit"},
};
const size_t FZ_N_CHECKS = C_N;

int fz_cmd(int argc, char **argv)
{
    (void)argc;
    (void)argv;
    return -1;
}

/* ─────────────────────────── the scripted session ─────────────────────────── */

static const char *const NAMES[] = {
    "", "AF 135mm F1.8 FE", "FE 24-105mm F4 G OSS", "er ok",
    "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-+",   /* 64 bytes */
    "~ !#$%&'()*+,-./:;<=>?@[\\]^_`{|}",
};

typedef struct {
    bool             active;
    bsk_cmd_op_t     op;
    uint32_t         seq;
    bsk_ack_result_t r;
    bsk_err_t        why;
    uint64_t         turn;          /* turn at which the final ack is returned */
} final_t;

static struct {
    uint8_t      h[HEADER];         /* the case header */
    uint64_t     turn;
    uint8_t      state;             /* published state */
    uint16_t     unconfirmed;
    bool         known;             /* a known measurement was returned: BSK_SENSOR_NONE is then impossible */
    bsk_sensor_t meas;
    unsigned     deposits;
    bsk_ack_t    q[16];
    size_t       q_head, q_n;
    final_t      fly;               /* GOTO, MOVE or CUSTOM in flight */
    final_t      mark;              /* SET_MARK or CLEAR_MARK awaiting its write */
    final_t      stop;              /* pending STOP (its 0x1C held back) */
} S;

static uint16_t word(size_t i) { return (uint16_t)(S.h[i] | S.h[i + 1] << 8); }
static uint16_t code_ap(uint16_t v)
{
    return v ? (uint16_t)(BSK_AP_CODE_MIN + v % (BSK_AP_CODE_MAX - BSK_AP_CODE_MIN + 1u)) : 0;
}

void bsk_session_status(bsk_status_t *st)
{
    const uint8_t f = S.h[3], e = S.state;
    memset(st, 0, sizeof *st);
    st->session_state = e;
    st->moving = e == SESSION_READY && (f & 4);
    st->held = e == SESSION_OFF && (f & 8);
    st->position_valid = e == SESSION_READY && (f & 1);
    st->focus_position = word(4);
    st->capabilities = (f & 32 ? CAP_APERTURE : 0u) | (f & 128 ? CAP_LIMITS_REPORTED : 0u);
    if (f & 2) {
        uint16_t a = word(6), b = word(8);
        st->limits_valid = true;
        st->focus_min = a < b ? a : b;
        st->focus_max = a < b ? b : a;
        st->capabilities |= CAP_LIMITS_REPORTED;
    }
    st->aperture_current = code_ap(word(10));
    if (f & 32) {
        uint16_t a = code_ap(word(12)), b = code_ap(word(14));
        if (!a) a = BSK_AP_CODE_MIN;
        if (!b) b = BSK_AP_CODE_MIN;
        st->aperture_min = a < b ? a : b;
        st->aperture_max = a < b ? b : a;
    }
    st->mark_valid = (f & 16) != 0;
    st->mark_position = word(16);
    st->lens_id_product = word(18);
    strcpy(st->lens_name, NAMES[S.h[20] % (sizeof NAMES / sizeof NAMES[0])]);
    st->mf = (uint8_t)((S.h[21] & 3u) % 3u);
    st->oss = (uint8_t)((S.h[21] >> 2 & 3u) % 3u);
    st->ring = (uint8_t)((S.h[21] >> 4 & 3u) % 3u);
    st->last_error = (bsk_err_t)(S.h[22] % 16u);
    st->stop_unconfirmed = S.unconfirmed;
}

static void push(uint32_t seq, bsk_ack_result_t r, bsk_err_t why)
{
    if (S.q_n == sizeof S.q / sizeof S.q[0]) return;   /* never: HOST reads the queue after each deposit and each step */
    S.q[(S.q_head + S.q_n++) % (sizeof S.q / sizeof S.q[0])] = (bsk_ack_t){.seq = seq, .result = r, .reason = why};
}

bool bsk_session_ack(bsk_ack_t *a)
{
    if (!S.q_n) return false;
    *a = S.q[S.q_head];
    S.q_head = (S.q_head + 1) % (sizeof S.q / sizeof S.q[0]);
    S.q_n--;
    return true;
}

static void finish(final_t *f)
{
    if (!f->active) return;
    push(f->seq, f->r, f->why);
    f->active = false;
}

/* The reasons the real session gives, command by command: refusal (the first ack) and failure (the final ack).
 * components/session/cmd.c (bsk_session_command, stop, focus, aperture_cmd, mark_cmd, custom_cmd, cmd_custom_poll,
 * cmd_forget), motion.c (motion_command: E_LIMIT; mv_end, motion_leave), mark.c (mark_set, mark_clear), txn.c
 * (transmission: E_BUS, E_BUS_WRITTEN, E_FORBIDDEN; held-back queue full: E_BUSY; loop stopped: E_ABORTED). HOST
 * deposits GOTO, MOVE, APERTURE_SET, the marks and CUSTOM only in READY: not_ready (cmd.c) never applies. ATTACH,
 * DETACH, CLEAR_FAULT and APERTURE_SET finish within the call, ACK_COMPLETED. */
typedef struct {
    const bsk_err_t *refused_n;
    size_t           nr;
    const bsk_err_t *failures;      /* NULL: never fails */
    size_t           n_fail;
} reasons_t;

static const bsk_err_t R_FOCUS[] = {E_BUSY, E_LIMIT}, E_FOCUS[] = {E_STALL, E_ABORTED, E_LOST};
static const bsk_err_t R_STOP[] = {E_BUSY}, E_STOP[] = {E_BUS, E_BUS_WRITTEN, E_FORBIDDEN, E_BUSY, E_ABORTED};
static const bsk_err_t R_SET[] = {E_BUSY, E_NOCAP, E_LIMIT}, R_CLEAR[] = {E_BUSY, E_NOCAP}, E_MARK[] = {E_STORE};
static const bsk_err_t R_CUSTOM[] = {E_BUSY, E_NOCAP, E_DESYNC, E_FORBIDDEN, E_BUS, E_BUS_WRITTEN};
static const bsk_err_t E_CUSTOM[] = {E_TIMEOUT, E_FRAMING, E_ABORTED, E_BUS, E_BUS_WRITTEN};
static const bsk_err_t R_APERTURE[] = {E_BUSY, E_NOCAP}, R_OTHER[] = {E_BUSY};
#define N_(t) (sizeof t / sizeof t[0])

static reasons_t reasons(bsk_cmd_op_t op)
{
    switch (op) {
    case CMD_FOCUS_GOTO:
    case CMD_FOCUS_MOVE: return (reasons_t){R_FOCUS, N_(R_FOCUS), E_FOCUS, N_(E_FOCUS)};
    case CMD_FOCUS_STOP: return (reasons_t){R_STOP, N_(R_STOP), E_STOP, N_(E_STOP)};
    case CMD_SET_MARK: return (reasons_t){R_SET, N_(R_SET), E_MARK, N_(E_MARK)};
    case CMD_CLEAR_MARK: return (reasons_t){R_CLEAR, N_(R_CLEAR), E_MARK, N_(E_MARK)};
    case CMD_LENS_CUSTOM: return (reasons_t){R_CUSTOM, N_(R_CUSTOM), E_CUSTOM, N_(E_CUSTOM)};
    case CMD_APERTURE_SET: return (reasons_t){R_APERTURE, N_(R_APERTURE), NULL, 0};
    default: return (reasons_t){R_OTHER, N_(R_OTHER), NULL, 0};   /* ATTACH, DETACH, CLEAR_FAULT */
    }
}

void bsk_session_command(const bsk_cmd_t *c)
{
    const uint8_t b = S.h[29 + S.deposits++ % 3];
    const reasons_t w = reasons(c->op);
    const uint64_t d = (b >> 4) & 3u;
    const bool mark = c->op == CMD_SET_MARK || c->op == CMD_CLEAR_MARK, failures = (b & 64) && w.failures;
    final_t f = {.active = true, .op = c->op, .seq = c->seq, .r = failures ? ACK_FAILED : ACK_COMPLETED,
                 .why = failures ? w.failures[(b & 15) % w.n_fail] : E_OK, .turn = S.turn + d};
    if ((S.fly.active && c->op != CMD_FOCUS_STOP) || (mark && S.mark.active)) {
        push(c->seq, ACK_REJECTED, E_BUSY);
        return;
    }
    if (b & 128) {
        push(c->seq, ACK_REJECTED, w.refused_n[(b & 15) % w.nr]);
        return;
    }
    push(c->seq, ACK_ACCEPTED, E_OK);
    switch (c->op) {
    case CMD_FOCUS_GOTO:
    case CMD_FOCUS_MOVE:
    case CMD_LENS_CUSTOM:
        if (!d) f.turn = S.turn + 1;
        S.fly = f;
        break;
    case CMD_FOCUS_STOP:
        if (S.fly.active && S.fly.op != CMD_LENS_CUSTOM) {  /* the stopped motion: its final ack */
            S.fly.r = ACK_FAILED;
            S.fly.why = E_ABORTED;
            finish(&S.fly);
        }
        if (S.state != SESSION_READY && S.state != SESSION_RESTORING) push(c->seq, ACK_COMPLETED, E_OK);   /* nothing transmitted */
        else if (d) S.stop = f;
        else finish(&f);
        break;
    case CMD_SET_MARK:
    case CMD_CLEAR_MARK:
        if (d) S.mark = f;
        else finish(&f);
        break;
    default:                                                /* ATTACH, DETACH, CLEAR_FAULT, APERTURE_SET */
        finish(&f);
        break;
    }
}

void bsk_session_debug(bsk_session_debug_t *d)
{
    const uint8_t b = S.h[28];
    const uint32_t v = b & 128 ? UINT32_MAX : b;
    *d = (bsk_session_debug_t){v, v, v, v, v, v, v, v, v, (bsk_store_nvs_t)((b >> 4) % 3u)};
}

uint32_t bsk_bench_refused(void) { return S.h[28] & 128 ? UINT32_MAX : S.h[28]; }

void bsk_session_custom_data(uint8_t data[BSK_CUSTOM_DATA]) { memcpy(data, S.h, BSK_CUSTOM_DATA); }

void bsk_sensor_read(bsk_sensor_t *v) { *v = S.meas; }

static uint64_t fake_clock(void) { return S.turn * 1000u; }
/* The harness never evaluates the LED; bsk_led_init only resets the ceiling here. */
static bool link_up(void) { return true; }

/* The session step: due final acks, the state toggle, the sensor measurement. */
static void step(void)
{
    const uint8_t k = S.h[2];
    uint8_t e = (uint8_t)((k && (S.turn / k) % 2u ? S.h[1] : S.h[0]) % 8u);
    if (S.fly.active && S.fly.turn <= S.turn) finish(&S.fly);
    if (S.mark.active && S.mark.turn <= S.turn) finish(&S.mark);
    if (S.stop.active && S.stop.turn <= S.turn) finish(&S.stop);
    if (e != S.state) {
        if (S.state == SESSION_READY && S.fly.active) {     /* leaving READY finishes the flight */
            S.fly.r = ACK_FAILED;
            S.fly.why = E_ABORTED;
            finish(&S.fly);
        }
        S.state = e;
        if (S.h[21] & 64) S.unconfirmed++;
        bsk_journal_session(e, e == SESSION_FAULT ? (bsk_err_t)(S.h[22] % 16u) : E_OK);
    }
    if (S.h[23] >> (S.turn % 8u) & 1u) {
        S.meas = (bsk_sensor_t){.st = BSK_SENSOR_OK, .t_c = (int32_t)(word(24) % 17501u) - 4500,
                                .rh_c = (int32_t)(word(26) % 10001u)};
        S.known = true;
    } else {
        S.meas = (bsk_sensor_t){.st = S.known ? (bsk_sensor_st_t)(BSK_SENSOR_NACK + S.turn % 4u) : BSK_SENSOR_NONE};
    }
}

/* ─────────────────────────── USB, served as host_usb.c serves it ─────────────────────────── */

static struct {
    const uint8_t *d;
    size_t         r, n;            /* received bytes; r: next to frame */
    framer_t        framer;
    bool           fly;             /* a delivered line whose reply is not written */
    bool           later;           /* ... deferred */
    unsigned       waits;           /* bsk_host_later calls that returned BSK_HOST_LATER */
    rhost_fam_t     fam;
    char           line[RHOST_LINE_MAX + 1];
    int            journal;         /* mode the LOG lines requested (rhost_log): 0 off */
    unsigned       lines, deferred, stars;
} U;
static char      R[BSK_HOST_REPLY_MAX];   /* host_usb.c's buffer size: ASan sees an overflow */
static fz_ctx_t *C;

static void advance(void)
{
    while (!U.fly && U.r < U.n)
        if (frame_byte(&U.framer, U.d[U.r++], U.line)) U.fly = true;
}

/* Lines f r e a d s c and m<n> (PROTOCOL.md § 1 rule 4). */
static bool frozen(const char *l) { return (l[0] && strchr("freadsc", l[0])) || (l[0] == 'm' && l[1] >= '0' && l[1] <= '9'); }

/* Judges the reply returned with its end (`is_final`: bsk_host_later's, after BSK_HOST_LATER). */
static void judge(const char *end, bool is_final)
{
    const char *l = U.line;
    const bool moon = l[0] == ':', getter = U.fam >= F_ML_GP && U.fam <= F_ML_GH;
    size_t n;
    if (is_final || !moon) {
        if (!end || strcmp(end, "\n")) {
            fz_fail(C, C_END, "'%s'%s: %s, expected a line ended by `\\n`", rhost_vis(l), is_final ? " (deferred)" : "",
                    end ? "another end" : "no reply");
            return;
        }
    } else if (getter && (!end || *end)) {
        fz_fail(C, C_END, "'%s': %s, expected the reply without line end", rhost_vis(l), end ? "an end" : "no reply");
        return;
    } else if (!getter && end) {
        fz_fail(C, C_END, "'%s': a reply, expected none", rhost_vis(l));
        return;
    }
    if (!end) return;
    n = strlen(R);
    if (n >= BSK_HOST_REPLY_MAX - 1) {
        fz_fail(C, C_BUFFER, "'%s': a reply of %zu bytes, the buffer full", rhost_vis(l), n);
        return;
    }
    for (size_t i = 0; i < n; i++)
        if ((unsigned char)R[i] < 0x20 || R[i] == 0x7F) {
            fz_fail(C, C_LINE, "'%s': byte %02X at position %zu of the reply", rhost_vis(l), (unsigned char)R[i], i);
            return;
        }
    if (frozen(l) && n > 15) {
        fz_fail(C, C_LONG, "'%s': %zu characters", rhost_vis(l), n);
        return;
    }
    if (!strncmp(R, "er", 2) && strstr(R, "ok") && U.fam != F_I) fz_fail(C, C_OK, "'%s': '%s'", rhost_vis(l), R);
}

static void tracer(const char *end)
{
    char rv[256];
    if (!C->trace) return;
    snprintf(rv, sizeof rv, "%s", rhost_vis(R));
    fz_tr(C, "turn %llu %s '%s' (%s) -> %s%s%s", (unsigned long long)S.turn, U.later ? "deferred reply of" : "line",
          rhost_vis(U.line), RHOST_FAM[U.fam], end == BSK_HOST_LATER ? "(deferred)" : end ? "'" : "(no reply)",
          end && end != BSK_HOST_LATER ? rv : "", end && end != BSK_HOST_LATER ? (*end ? "' \\n" : "'") : "");
}

static void serve(void)
{
    const char *end;
    if (U.later) {
        R[0] = '\0';
        end = bsk_host_later(R, sizeof R);
        if (end == BSK_HOST_LATER) {
            if (++U.waits > WAIT_MAX)
                fz_fail(C, C_DIFF, "'%s' (%s): still without reply after %u turns", rhost_vis(U.line), RHOST_FAM[U.fam],
                        U.waits);
            return;
        }
        tracer(end);
        judge(end, true);
        U.later = U.fly = false;
        advance();
        return;
    }
    if (!U.fly) return;
    U.fam = rhost_family(U.line);
    U.lines++;
    R[0] = '\0';
    end = bsk_host_line(U.line, R, sizeof R);
    tracer(end);
    if (end == BSK_HOST_LATER) {
        if (!rhost_deferrable(U.fam))
            fz_fail(C, C_END, "'%s' (%s): BSK_HOST_LATER for a line that waits for nothing", rhost_vis(U.line),
                    RHOST_FAM[U.fam]);
        U.later = true;
        U.waits = 0;
        U.deferred++;
        return;
    }
    judge(end, false);
    if (U.fam == F_LOG && rhost_log(U.line) >= 0) U.journal = rhost_log(U.line);
    U.fly = false;
    advance();
}

/* The log, drained as host_usb.c drains it: a line from a past generation (before a LOG OFF) is not written. */
static void drain(void)
{
    static char b[4096];
    uint32_t gen;
    size_t k;
    while ((k = bsk_journal_take(b, sizeof b - 1, &gen)) > 0) {
        b[k < sizeof b - 1 ? k : sizeof b - 1] = '\0';   /* line returned without terminator (bsk_journal.h) */
        if (gen != bsk_journal_gen()) continue;
        U.stars++;
        if (U.journal == 0)
            fz_fail(C, C_MUTE, "turn %llu: log off, '%.60s'", (unsigned long long)S.turn, rhost_vis(b));
    }
}

void fz_run(fz_ctx_t *c, const uint8_t *d, size_t n)
{
    C = c;
    memset(&S, 0, sizeof S);
    memset(&U, 0, sizeof U);
    memcpy(S.h, d, n < HEADER ? n : HEADER);
    S.state = S.h[0] % 8u;
    U.d = d;
    U.r = n < HEADER ? n : HEADER;
    U.n = n;
    bsk_journal_init(fake_clock);
    bsk_journal_set(false, false);                  /* the board starts with the log off */
    drain();
    bsk_led_init(0, link_up);
    bsk_host_init(RHOST_VERSION, "poweron", fake_clock);
    fz_tr(c, "session: A %s, B %s, toggle %u, flags %02X, acks %02X %02X %02X; %zu bytes received",
          bsk_state_name(S.h[0] % 8u), bsk_state_name(S.h[1] % 8u), S.h[2], S.h[3], S.h[29], S.h[30], S.h[31], U.n - U.r);
    advance();
    while (c->check < 0 && (U.fly || U.later)) {
        S.turn++;
        step();
        bsk_host_observe();
        drain();
        serve();
    }
    fz_tr(c, "end: %u lines, %u deferred, %u log lines written, %llu turns", U.lines, U.deferred, U.stars,
          (unsigned long long)S.turn);
}

/* ─────────────────────────── the generator ─────────────────────────── */

static uint16_t edge16(fz_rng_t *r)
{
    static const uint16_t B[] = {0, 1, 2, 9, 10, 99, 100, 13723, 13878, 20000, 30983, 30988, 32767, 32768, 65534, 65535};
    return fz_chance(r, 2, 3) ? B[fz_below(r, sizeof B / sizeof B[0])] : (uint16_t)fz_next(r);
}

size_t fz_gen(fz_rng_t *r, uint8_t *out, size_t cap)
{
    static const uint8_t FLIPS[] = {0, 0, 0, 1, 2, 3, 5, 8, 20, 255};
    size_t n = HEADER;
    uint32_t nl = 1 + fz_below(r, 40);
    for (size_t i = 0; i < HEADER; i++) out[i] = (uint8_t)fz_next(r);
    out[0] = (uint8_t)(fz_chance(r, 1, 2) ? SESSION_READY : fz_below(r, 8));
    out[1] = (uint8_t)(fz_chance(r, 1, 4) ? SESSION_READY : fz_below(r, 8));
    out[2] = FLIPS[fz_below(r, sizeof FLIPS)];
    for (size_t i = 4; i < 20; i += 2) {
        uint16_t v = edge16(r);
        out[i] = (uint8_t)v;
        out[i + 1] = (uint8_t)(v >> 8);
    }
    out[18] = out[19] = fz_chance(r, 1, 3) ? 0 : out[18];
    for (size_t i = 29; i < 32; i++)
        if (fz_chance(r, 2, 3)) out[i] &= 0x7F;             /* accepted two times out of three */
    for (uint32_t k = 0; k < nl && n + 320 <= cap; k++) n += rhost_bytes(r, out + n, cap - n);
    return n;
}
