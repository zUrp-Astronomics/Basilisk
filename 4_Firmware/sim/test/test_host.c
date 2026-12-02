/* Tests of the HOST layer, the USB line of 7_Docs/PROTOCOL.md (§ 1 the rules, § 2 the letters, § 3 the lab lines,
 * § 4 Moonlite, § 5 `t`): the real translation, components/host/host.c, and the real journal against a scripted
 * session, each line followed through to what it deposits and what it returns, in every state. Run by
 * 4_Firmware/run.sh (CI job `firmware`), with two arguments: the bench page, then the firmware's CMakeLists.txt.
 * The page's patterns (expectFor) and the lines it sends are read from the bench page, not copied: t_page plays those
 * lines and applies the patterns to every reply.
 *
 * This file implements bsk_session_status, bsk_session_command and bsk_session_ack, and what `DEBUG` reads: the
 * bench_core refusal counter (bsk_bench_refused, the value the test sets: REFUSED), the real-time counters
 * (bsk_session_debug, those the test sets: DBG), the task stack margins (bsk_host_stacks, those the test sets: STACKS),
 * the heap (bsk_host_heap, the one the test sets: HEAP) and the board sensor's measurement (bsk_sensor_read, the one
 * the test sets: SENSOR); it gives bsk_host_init the board clock that `x` reads (the one the test sets: CLOCK). The
 * snapshot is the one the test sets (ST); a deposited command is recorded (CMDS) and receives the ack the test planned
 * (RULE, like the session: ACK_ACCEPTED, and ACK_COMPLETED at once for what finishes within the call; UNSERVED: none);
 * the final acks and the state changes of a session that progresses are set by the test (push, ST), then read by
 * bsk_host_observe. */
#define _POSIX_C_SOURCE 200809L   /* setitimer, the duration guard */

#include <ctype.h>
#include <regex.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "bsk_bench_core.h"
#include "bsk_contract.h"
#include "bsk_host.h"
#include "bsk_journal.h"
#include "bsk_led.h"
#include "bsk_sensor.h"
#include "bsk_session.h"
#include "../../components/host/lens_names.h"

static int checks, fails;

#include "duration_guard.h"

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

/* ─────────────────────────── the scripted session ─────────────────────────── */

static bsk_status_t ST;
static bsk_cmd_t CMDS[64];
static size_t n_cmds;
static size_t n_ring_set;   /* every CMD_RING_SET deposited, beyond CMDS too */
static bsk_ack_t Q[32];
static size_t q_head, q_n;

/* What the next command receives: accept (and, for ATTACH, DETACH, STOP, CLEAR_FAULT, ACK_COMPLETED at once, like
 * the session; for SET_MARK and CLEAR_MARK too, like the session when the store returns the write within the call),
 * or the refusal `why`. Reset to "accept" after each deposit. Once accepted, DETACH sets the published hold (held)
 * and ATTACH lifts it, like the session (session_detach, session_attach); the state stays the one the test sets. */
static bsk_err_t RULE;
/* Acks the session adds during a deposit, after the first one (the ack of the goto that q stops). */
static bsk_ack_t EXTRA[4];
static size_t n_extra;
/* The end of the next accepted CMD_FOCUS_STOP: ACK_FAILED with this reason (the 0x1C not sent); E_OK:
 * ACK_COMPLETED. Reset to E_OK after each deposit. */
static bsk_err_t STOP_END;
/* The end of the next accepted CMD_SET_MARK or CMD_CLEAR_MARK: ACK_FAILED with this reason (the failed write);
 * E_OK: ACK_COMPLETED; MARK_HOLD: none within the call (the write returned later, by the test). Reset after each
 * deposit. */
static bsk_err_t MARK_END;
static bool MARK_HOLD;
/* The next command is recorded and receives no ack at all, like an op listed by malformed that the switch of
 * bsk_session_command does not serve (components/session/cmd.c). Reset after each deposit. */
static bool UNSERVED;

static void push(uint32_t seq, bsk_ack_result_t r, bsk_err_t why)
{
    if (q_n < sizeof Q / sizeof Q[0]) Q[(q_head + q_n++) % (sizeof Q / sizeof Q[0])] = (bsk_ack_t){seq, r, why};
}

void bsk_session_status(bsk_status_t *st) { *st = ST; }

static uint32_t REFUSED;
uint32_t bsk_bench_refused(void) { return REFUSED; }

static bsk_session_debug_t DBG;
void bsk_session_debug(bsk_session_debug_t *d) { *d = DBG; }
static bsk_host_stacks_t STACKS;
void bsk_host_stacks(bsk_host_stacks_t *s) { *s = STACKS; }
static bsk_host_heap_t HEAP;
void bsk_host_heap(bsk_host_heap_t *m) { *m = HEAP; }

/* The board clock given to bsk_host_init (the time elapsed since its restart, in µs), the one the test sets:
 * CLOCK; 0 at each fresh. */
static uint64_t CLOCK;
static uint64_t clock_us(void) { return CLOCK; }
/* The USB link given to bsk_led_init: only the LED ceiling is read here, the LED is never evaluated. */
static bool link_up(void) { return true; }

/* The board sensor's measurement, as bsk_sensor_read returns it (bsk_sensor.h); unknown (NONE) at each fresh,
 * as before the first reading. */
static bsk_sensor_t SENSOR;
void bsk_sensor_read(bsk_sensor_t *v) { *v = SENSOR; }

void bsk_session_command(const bsk_cmd_t *c)
{
    if (n_cmds < sizeof CMDS / sizeof CMDS[0]) CMDS[n_cmds] = *c;
    n_cmds++;
    n_ring_set += c->op == CMD_RING_SET;
    if (UNSERVED) {
    } else if (RULE != E_OK) {
        push(c->seq, ACK_REJECTED, RULE);
    } else {
        push(c->seq, ACK_ACCEPTED, E_OK);
        if (c->op == CMD_DETACH) ST.held = true;
        if (c->op == CMD_ATTACH) ST.held = false;
        for (size_t i = 0; i < n_extra; i++) push(EXTRA[i].seq, EXTRA[i].result, EXTRA[i].reason);
        if (c->op == CMD_FOCUS_STOP && STOP_END != E_OK) push(c->seq, ACK_FAILED, STOP_END);
        else if ((c->op == CMD_SET_MARK || c->op == CMD_CLEAR_MARK) && MARK_HOLD) {}
        else if ((c->op == CMD_SET_MARK || c->op == CMD_CLEAR_MARK) && MARK_END != E_OK) push(c->seq, ACK_FAILED, MARK_END);
        else if (c->op == CMD_ATTACH || c->op == CMD_DETACH || c->op == CMD_FOCUS_STOP || c->op == CMD_CLEAR_FAULT ||
                 c->op == CMD_SET_MARK || c->op == CMD_CLEAR_MARK)
            push(c->seq, ACK_COMPLETED, E_OK);
    }
    UNSERVED = false;
    RULE = E_OK;
    STOP_END = E_OK;
    MARK_END = E_OK;
    MARK_HOLD = false;
    n_extra = 0;
}

/* The data of the lens's reply to CMD_LENS_CUSTOM, set by the test. */
static uint8_t CDATA[BSK_CUSTOM_DATA];
void bsk_session_custom_data(uint8_t data[BSK_CUSTOM_DATA]) { memcpy(data, CDATA, sizeof CDATA); }

bool bsk_session_ack(bsk_ack_t *a)
{
    if (!q_n) return false;
    *a = Q[q_head];
    q_head = (q_head + 1) % (sizeof Q / sizeof Q[0]);
    q_n--;
    return true;
}

/* ─────────────────────────── the bench ─────────────────────────── */

static char R[BSK_HOST_REPLY_MAX];
static bool replied;

/* The version the board gives bsk_host_init (PROJECT_VER, via esp_app_get_description), read from
 * CMakeLists.txt (second argument), its only source; `v` returns it. The expected value is written by hand: V. */
static char VERSION[40];
#define V "1.3"

static bool load_version(const char *path)
{
    char buf[400];
    const char *key = "set(PROJECT_VER \"";
    FILE *f = fopen(path, "r");
    if (!f) return false;
    while (fgets(buf, sizeof buf, f)) {
        char *p = strstr(buf, key), *e;
        if (p != buf) continue;
        p += strlen(key);
        e = strchr(p, '"');
        if (e && e - p < (long)sizeof VERSION) snprintf(VERSION, sizeof VERSION, "%.*s", (int)(e - p), p);
    }
    fclose(f);
    return VERSION[0] != 0;
}

/* A line of the letters the serial driver sends, `f r e a d s c` and `m<n>` (PROTOCOL.md § 1, rule 4). */
static bool serial_letter(const char *line)
{
    return (line[0] && strchr("freadsc", line[0])) || (line[0] == 'm' && line[1] >= '0' && line[1] <= '9');
}

/* A received line; its reply in R. Every reply: a single line, which the transport terminates with the `\n` that
 * HOST returns to it; every error: without "ok"; the reply to a serial-driver letter, 15 characters at most
 * (PROTOCOL.md § 1): checked here, on every line the test sends, hence in every state it sets. */
static const char *ask(const char *line)
{
    const char *tail = bsk_host_line(line, R, sizeof R);
    replied = tail != NULL;
    CHECK(tail && !strcmp(tail, "\n"), "'%s': the reply followed by \\n ('%s')", line, tail ? tail : "(nothing)");
    CHECK(!strchr(R, '\n') && !strchr(R, '\r'), "'%s': a single line", line);
    CHECK(strncmp(R, "er", 2) || !strstr(R, "ok"), "'%s' -> '%s': an error without 'ok'", line, R);
    CHECK(!serial_letter(line) || strlen(R) <= 15, "'%s' -> '%s': 15 characters at most (%zu)", line, R, strlen(R));
    return R;
}

static bool is(const char *line, const char *want)
{
    ask(line);
    return replied && !strcmp(R, want);
}

#define ASK(line, want) CHECK(is(line, want), "'%s' -> '%s', expected '%s'", line, R, want)

static void state(uint8_t s) { ST.session_state = s; }

/* The board at startup, then a session in READY: the 135, scripted limits (13808 / 30946), at rest at 20000. */
static void fresh(void)
{
    memset(&ST, 0, sizeof ST);
    n_cmds = 0;
    q_n = 0;
    UNSERVED = false;
    RULE = E_OK;
    STOP_END = E_OK;
    MARK_END = E_OK;
    MARK_HOLD = false;
    n_extra = 0;
    SENSOR = (bsk_sensor_t){.st = BSK_SENSOR_NONE};
    CLOCK = 0;
    bsk_journal_set(false, false);
    bsk_host_init(VERSION, "poweron", clock_us);
}

static void ready135(void)
{
    fresh();
    state(SESSION_READY);
    ST.motion_state = MOTION_IDLE; ST.moving = false;
    ST.position_valid = true;
    ST.limits_valid = true;
    ST.focus_position = 20000;
    ST.focus_min = 13808;
    ST.focus_max = 30946;
    ST.lens_id_product = 8;
    snprintf(ST.lens_name, sizeof ST.lens_name, "SAMYANG AF 135mm F1.8");
    bsk_host_observe();
}

/* The aperture the 135 publishes, in 256(Av+16) codes: its range, reply to 0x08 in the traces, bytes 1-4,
 * BF 11 / 00 19 (sy135-2026-09-20-full.txt:15), f/1.83 and f/22.6, i.e. 1.8-22 at the usual third-stop;
 * read back from 0x05 of the stream, offsets 0-1, B2 11 (dump05:7). */
static void aperture135(void)
{
    ST.aperture_min = 0x11BF;
    ST.aperture_max = 0x1900;
    ST.aperture_current = 0x11B2;
    ST.capabilities = CAP_APERTURE;
}

static const bsk_cmd_t *last_cmd(void) { return n_cmds ? &CMDS[(n_cmds - 1) % (sizeof CMDS / sizeof CMDS[0])] : NULL; }

static bool deposited(size_t n0, bsk_cmd_op_t op, int32_t arg)
{
    const bsk_cmd_t *c = last_cmd();
    return n_cmds == n0 + 1 && c && c->op == op && c->arg == arg;
}

/* The value of a key in the reply to `line` (`t`, `DEBUG`; copied into v), NULL if it is missing. */
static const char *key_of(const char *line, const char *key)
{
    static char v[200];
    char pat[40];
    const char *p, *e;
    ask(line);
    snprintf(pat, sizeof pat, " %s=", key);
    p = !strncmp(R, pat + 1, strlen(pat + 1)) ? R - 1 : strstr(R, pat);
    if (!p) return NULL;
    p += strlen(pat);
    e = *p == '"' ? strchr(p + 1, '"') + 1 : p + strcspn(p, " ");
    snprintf(v, sizeof v, "%.*s", (int)(e - p), p);
    return v;
}

static const char *tkey(const char *key) { return key_of("t", key); }

#define TKEY(key, want) CHECK(tkey(key) && !strcmp(tkey(key), want), "t: %s=%s, expected %s", key, tkey(key) ? tkey(key) : "(absent)", want)
/* A `DEBUG` key. */
#define DKEY(key, want)                                                                                                     \
    CHECK(key_of("DEBUG", key) && !strcmp(key_of("DEBUG", key), want), "DEBUG: %s=%s, expected %s", key,                   \
          key_of("DEBUG", key) ? key_of("DEBUG", key) : "(absent)", want)

/* ─────────────────────────── READY, letter by letter (PROTOCOL.md § 2) ─────────────────────────── */

/* In READY the reads answer from the published snapshot and deposit nothing (PROTOCOL.md § 1 rule 6, poll, no push),
 * each reply as its line of § 2 gives it: `c` is `ok` with nothing sent to the lens, `e` is `y` only while a move is in
 * progress, `r` is `er link limits` without a 0x06 read, `a` and `o` are `er nocap ap` without a range. A letter
 * followed by other text is an unknown line, `er nocap`, as § 2 states for `g`, `j`, `m`, `x` and `z`. */
static void t_ready_reads(void)
{
    printf("READY, the reads: v f r e d a o l i n w j s, and c, without depositing anything\n");
    ready135();
    ASK("v", V);
    ASK("f", "20000");
    ASK("r", "13808-30946");
    ASK("e", "n");
    ASK("d", "-");
    ASK("a", "er nocap ap");
    ASK("a5.6", "er nocap ap");
    ASK("a+1", "er nocap ap");
    ASK("o", "er nocap ap");
    ASK("l", "er nocap focal");
    ASK("i", "SAMYANG AF 135mm F1.8");
    ASK("n", "er nocap");
    ASK("w", "er nocap");
    ASK("j", "-");
    ASK("s3", "ok");
    ASK("p", "er nocap");
    ASK("pl0", "er nocap");
    ASK("pl1", "er nocap");
    ASK("pm0", "er nocap");
    ASK("pm1", "er nocap");
    ASK("x", "poweron 0");                          /* the board's last restart (t_boot) */
    ASK("h", "er nocap");                           /* homing at startup only */
    ASK("c", "ok");                                 /* nothing deposited (the count below), then e and r */
    ASK("e", "n");
    ASK("r", "13808-30946");
    for (const char *const *l = (const char *const[]){"vv", "tx", "ex", "rx", "dx", "cx", "ox", "lx", "ix", "nx", "wx", "hx", "qx",
                                                       "bx", "jz", "j1", "jss", "jgx", NULL};
         *l; l++)
        ASK(*l, "er nocap");                        /* a line is recognized exactly */
    ASK("  v", V);
    CHECK(n_cmds == 0, "no command deposited (%zu)", n_cmds);
    ST.motion_state = MOTION_COMMANDED; ST.moving = true;
    ASK("e", "y");
    ST.motion_state = MOTION_MOVING; ST.moving = true;
    ASK("e", "y");
    ST.motion_state = MOTION_SETTLING; ST.moving = true;
    ASK("e", "y");
    ST.motion_state = MOTION_ARRIVED; ST.moving = false;
    ASK("e", "n");
    ST.motion_state = MOTION_STALLED; ST.moving = false;
    ASK("e", "n");
    ST.motion_state = MOTION_ABORTED; ST.moving = false;
    ASK("e", "n");
    ST.mark_valid = true;
    ST.mark_position = 16340;
    ASK("j", "16340");
    ST.position_valid = false;
    ST.limits_valid = false;
    ASK("r", "er link limits");   /* no 0x06 read: neither position nor limits, PROTOCOL.md § 2 */
}

/* In READY each command deposits one session command with its argument, under a host seq that strictly increases
 * (bsk_contract.h, BSK_SEQ_BOARD); HOST judges the text, the session the measured limits and the mark's identity.
 * `p1` with the supplies established is `ok` without effect; `jg` goes to the stored mark as is, without the approach,
 * `er range nomark` without one; `m<n>` is `f<n>` (PROTOCOL.md § 2, lines `f<n>`, `p0` / `p1`, `j`, `m<n>`; § 7). */
static void t_ready_commands(void)
{
    size_t n0;
    printf("READY, the commands: what is deposited, what is returned\n");
    ready135();
    n0 = n_cmds; ASK("f25000", "ok");
    CHECK(deposited(n0, CMD_FOCUS_GOTO, 25000), "f25000: CMD_FOCUS_GOTO 25000");
    n0 = n_cmds; ASK("f0", "ok");
    CHECK(deposited(n0, CMD_FOCUS_GOTO, 0), "f0: CMD_FOCUS_GOTO 0");
    n0 = n_cmds; ASK("f65535", "ok");
    CHECK(deposited(n0, CMD_FOCUS_GOTO, 65535), "f65535: CMD_FOCUS_GOTO 65535");
    n0 = n_cmds; ASK("f+100", "ok");
    CHECK(deposited(n0, CMD_FOCUS_MOVE, 100), "f+100: CMD_FOCUS_MOVE +100");
    n0 = n_cmds; ASK("f-100", "ok");
    CHECK(deposited(n0, CMD_FOCUS_MOVE, -100), "f-100: CMD_FOCUS_MOVE -100");
    n0 = n_cmds; ASK("f-20000", "ok");
    CHECK(deposited(n0, CMD_FOCUS_MOVE, -20000), "f-20000 from 20000: 0, deposited, the session judges the bounds");
    n0 = n_cmds; ASK("f+45535", "ok");
    CHECK(deposited(n0, CMD_FOCUS_MOVE, 45535), "f+45535 from 20000: 65535, deposited");
    n0 = n_cmds; ASK("q", "ok");
    CHECK(deposited(n0, CMD_FOCUS_STOP, 0), "q: CMD_FOCUS_STOP");
    n0 = n_cmds; ASK("p1", "ok");
    CHECK(n_cmds == n0, "p1 in READY: ok, nothing deposited (the supplies established: no effect, ticket #686)");
    n0 = n_cmds; ASK("b", "ok");
    CHECK(deposited(n0, CMD_ATTACH, 0), "b: CMD_ATTACH");
    n0 = n_cmds; ASK("p0", "ok");
    CHECK(deposited(n0, CMD_DETACH, 0), "p0: CMD_DETACH");
    for (size_t i = 1; i < n_cmds; i++) CHECK(CMDS[i].seq > CMDS[i - 1].seq, "seq strictly increasing (§ 4.1)");
    state(SESSION_READY);
    n0 = n_cmds; ASK("js", "ok");
    CHECK(deposited(n0, CMD_SET_MARK, BSK_MARK_HERE), "js: CMD_SET_MARK BSK_MARK_HERE");
    n0 = n_cmds; ASK("jx", "ok");
    CHECK(deposited(n0, CMD_CLEAR_MARK, 0), "jx: CMD_CLEAR_MARK");
    RULE = E_NOCAP; n0 = n_cmds; ASK("js", "er nocap");
    CHECK(deposited(n0, CMD_SET_MARK, BSK_MARK_HERE), "js, without identity: E_NOCAP -> er nocap (M6)");
    RULE = E_LIMIT; ASK("js", "er range limits");    /* outside the 0x06 limits */
    RULE = E_OK;
    n0 = n_cmds; ASK("jg", "er range nomark");
    CHECK(n_cmds == n0, "jg without a mark: nothing deposited (§ 4.5.1)");
    ST.mark_valid = true;
    ST.mark_position = 16340;
    n0 = n_cmds; ASK("jg", "ok");
    CHECK(deposited(n0, CMD_FOCUS_GOTO, 16340), "jg: CMD_FOCUS_GOTO to the mark, as is, without approach recipe");

    /* m<n>, the ASCOM driver's Move, is f<n>: the same command, the same ok. */
    n0 = n_cmds; ASK("m25000", "ok");
    CHECK(deposited(n0, CMD_FOCUS_GOTO, 25000), "m25000: CMD_FOCUS_GOTO 25000");
    n0 = n_cmds; ASK("m0", "ok");
    CHECK(deposited(n0, CMD_FOCUS_GOTO, 0), "m0: CMD_FOCUS_GOTO 0 (Math.Max(0, Position))");
    n0 = n_cmds; ASK("m65535", "ok");
    CHECK(deposited(n0, CMD_FOCUS_GOTO, 65535), "m65535: CMD_FOCUS_GOTO 65535");
    n0 = n_cmds; ASK("m007", "ok");
    CHECK(deposited(n0, CMD_FOCUS_GOTO, 7), "m007: CMD_FOCUS_GOTO 7, like f007");
    ST.mark_valid = true;
    ST.mark_position = 16340;
    n0 = n_cmds; ASK("m16340", "ok");
    CHECK(deposited(n0, CMD_FOCUS_GOTO, 16340), "m16340: a goto, plus the mark set at 16340 (CMD_SET_MARK)");
}

/* HOST judges the text of `f<n>`, `f±n` and `m<n>` before any deposit: anything but digits after the letter and its
 * sign is `er range num`; a value, or a relative result from the position read, outside 0..65535 is `er range 65535`,
 * read without overflow. The measured limits stay the session's, `er range limits`, a position unknown included
 * (PROTOCOL.md § 2, lines `f<n>`, `f+n` / `f-n`, `m<n>`). */
static void t_text(void)
{
    size_t n0;
    printf("what the HOST layer judges itself: the text (er range num, er range 65535), without depositing anything\n");
    ready135();
    n0 = n_cmds;
    ASK("f12x", "er range num");
    ASK("fx", "er range num");
    ASK("f+", "er range num");
    ASK("f-", "er range num");
    ASK("f+1a", "er range num");
    ASK("f 100", "er range num");
    ASK("f65536", "er range 65535");
    ASK("f99999999999999999999", "er range 65535");
    ASK("f4294967296", "er range 65535");           /* 2^32: read without overflow */
    ASK("f+4294967296", "er range 65535");
    ASK("f+65536", "er range 65535");
    ASK("f-65536", "er range 65535");
    ASK("f+45536", "er range 65535");               /* from 20000: 65536 (PROTOCOL.md § 2) */
    ASK("f-20001", "er range 65535");               /* -1 */
    ASK("f-65535", "er range 65535");
    ASK("m65536", "er range 65535");                 /* m<n> like f<n> */
    ASK("m99999999999999999999", "er range 65535");
    ASK("m12x", "er range num");
    ASK("m1 ", "er range num");
    CHECK(n_cmds == n0, "nothing deposited (%zu)", n_cmds - n0);
    ST.position_valid = false;                       /* no 0x06: position unknown (published 0), the session judges */
    ST.focus_position = 0;
    RULE = E_LIMIT;
    ASK("f-100", "er range limits");
    CHECK(deposited(n0, CMD_FOCUS_MOVE, -100), "without 0x06, f-100: deposited, E_LIMIT from the session");
}

/* Each session refusal reaches the wire as the token of PROTOCOL.md § 1 rule 5 and § 2: E_BUSY `er busy` (`er busy
 * move` for `b`), E_LIMIT `er range limits`, E_NOCAP `er nocap`, E_FORBIDDEN `er refused`, E_TIMEOUT and E_BUS
 * `er link <token>`, never with `ok`; `p1` in READY deposits nothing, so nothing refuses it. `q` is refused only in a
 * homing, `er busy home`, and replies on its 0x1C: `er link bus` when it does not leave (§ 2, line `q`). */
static void t_refusals(void)
{
    size_t n0;
    printf("READY, the contract refusals: E_BUSY, E_LIMIT, E_NOCAP, E_FORBIDDEN, E_TIMEOUT; q in HOMING\n");
    ready135();
    RULE = E_BUSY; ASK("f20000", "er busy");        /* a command in flight until its final ack */
    RULE = E_BUSY; ASK("f+10", "er busy");
    RULE = E_BUSY; ASK("p0", "er busy");
    n0 = n_cmds; RULE = E_BUSY; ASK("p1", "ok");   /* no effect in READY: nothing deposited, nothing to refuse */
    CHECK(n_cmds == n0, "p1 in READY during a motion: ok, nothing deposited");
    RULE = E_BUSY; ASK("js", "er busy");
    RULE = E_BUSY; ASK("m20000", "er busy");       /* like f<n> */
    RULE = E_BUSY; ASK("b", "er busy move");       /* b during a motion */
    RULE = E_LIMIT; ASK("f+40000", "er range limits");  /* outside the 0x06 limits (PROTOCOL.md § 2, line `f<n>`) */
    RULE = E_LIMIT; ASK("f-10000", "er range limits");  /* 10000: within 0..65535, outside the limits */
    RULE = E_LIMIT; ASK("f100", "er range limits");
    RULE = E_LIMIT; ASK("m100", "er range limits");
    RULE = E_NOCAP; ASK("js", "er nocap");
    RULE = E_NOCAP; ASK("m100", "er nocap");
    RULE = E_FORBIDDEN; ASK("f100", "er refused");
    RULE = E_TIMEOUT; ASK("f100", "er link timeout");
    RULE = E_BUS; ASK("f100", "er link bus");
    RULE = E_BUSY; ASK("q", "er busy home");        /* the session refuses q only in a homing, which q does not stop */
    STOP_END = E_BUS; ASK("q", "er link bus");       /* accepted, the 0x1C not sent */
    ASK("q", "ok");                                  /* then sent: ok */
}

/* A command deposited and left without any ack has no server: its line never answers a success, and the session
 * contract (bsk_session.h) makes no line reach this case on the board. The lines that read a refusal through its reason
 * answer `er nocap`, each in its own form: `er nocap custom`, and `er busy boot` for `p0` in a sequence, `er busy home`
 * for `q`, whose refusal only names a homing. Nothing stays pending: the reply is immediate (ask), no move is tracked,
 * and the next acknowledged command is served as usual. */
static void t_unserved(void)
{
    static const struct { const char *line; bsk_cmd_op_t op; int32_t arg; const char *want; } LINES[] = {
        {"a5.6", CMD_APERTURE_SET, 0x14F9, "er nocap"},
        {"f15000", CMD_FOCUS_GOTO, 15000, "er nocap"},
        {"f+10", CMD_FOCUS_MOVE, 10, "er nocap"},
        {"m15000", CMD_FOCUS_GOTO, 15000, "er nocap"},
        {"jg", CMD_FOCUS_GOTO, 16340, "er nocap"},
        {"js", CMD_SET_MARK, BSK_MARK_HERE, "er nocap"},
        {"jx", CMD_CLEAR_MARK, 0, "er nocap"},
        {"b", CMD_ATTACH, 0, "er nocap"},
        {"p0", CMD_DETACH, 0, "er nocap"},
        {"q", CMD_FOCUS_STOP, 0, "er busy home"},
        {"CUSTOM READ", CMD_LENS_CUSTOM, -1, "er nocap custom"},
    };
    size_t n0;
    printf("a command left without any ack is refused on its line, never accepted\n");
    for (size_t i = 0; i < sizeof LINES / sizeof LINES[0]; i++) {
        ready135();
        aperture135();
        ST.mark_valid = true;
        ST.mark_position = 16340;
        n0 = n_cmds;
        UNSERVED = true;
        ASK(LINES[i].line, LINES[i].want);
        CHECK(deposited(n0, LINES[i].op, LINES[i].arg), "'%s': op %d arg %ld deposited", LINES[i].line, (int)LINES[i].op,
              (long)LINES[i].arg);
        ASK("g", "-");
        DKEY("move_rc", "-");                        /* no move tracked */
    }
    ready135();
    UNSERVED = true;
    ASK("f15000", "er nocap");
    ASK("f15000", "ok");                             /* the next command, acknowledged */
    push(last_cmd()->seq, ACK_COMPLETED, E_OK);
    bsk_host_observe();
    ASK("g", "ok");

    fresh();                                         /* b in FAULT clears it; p1 in OFF attaches */
    state(SESSION_FAULT);
    n0 = n_cmds;
    UNSERVED = true;
    ASK("b", "er nocap");
    CHECK(deposited(n0, CMD_CLEAR_FAULT, 0), "b in FAULT: CMD_CLEAR_FAULT deposited");
    fresh();
    n0 = n_cmds;
    UNSERVED = true;
    ASK("p1", "er nocap");
    CHECK(deposited(n0, CMD_ATTACH, 0), "p1 in OFF: CMD_ATTACH deposited");
    fresh();
    state(SESSION_HOMING);
    n0 = n_cmds;
    UNSERVED = true;
    ASK("p0", "er busy boot");
    CHECK(deposited(n0, CMD_DETACH, 0), "p0 in a sequence: CMD_DETACH deposited");
}

/* ─────────────────────────── the aperture ───────────────────────────
 * The expected codes are computed by hand, code = round(256 × (2·log2(N) + 16)): f/5.6 -> 5369 (0x14F9),
 * f/2.8 -> 4857 (0x12F9), f/1.8 -> 4530 (0x11B2), f/22 -> 6379 (0x18EB), f/2.2 -> 4678 (0x1246), f/2 -> 4608
 * (0x1200); f/0.5, the floor of the conversion -> 3584 (0x0E00). And the other way, N = 2^((code/256 - 16)/2),
 * rounded to the usual third-stop if within 0.06 of it in log: 0x11BF -> 1.83 -> 1.8, 0x1900 -> 22.6 -> 22,
 * 0x1405 -> 4.03 -> 4.0 (the Sony FE 24-105 G, capture 7_Docs/E-Mount/traces/emount-bench-2026-09-28T17-45-01-034Z.txt,
 * lines 65-66 and 26-30), 0x1A00 -> 32 -> 32, 0x14F0 -> 5.57 -> 5.6, 0x172C -> 12.01 -> 12.0 (beyond half a third of
 * a usual stop). */

/* The aperture is f/ on the wire and a 256(Av+16) code in the session: `a` the 0x08 range, `o` the read-back clamped
 * to it, `a<f>` and `a±x` (from the read-back) a setpoint code, the range accepted ± 0.05; without CAP_APERTURE no
 * range and no `o`, each `er nocap ap` (PROTOCOL.md § 2, lines `a`, `a5.6`, `o`). In FAULT
 * with an identity, `o` still reads back and `a` is `er fault`. The expected codes: the block above. */
static void t_aperture(void)
{
    size_t n0;
    printf("aperture: a (the range), a<f>, a+x, a-x (the setpoint, a code), o (read back, bounded to the range)\n");
    ready135();
    aperture135();
    ASK("a", "1.8-22");
    ASK("o", "1.8");
    n0 = n_cmds; ASK("a5.6", "ok");
    CHECK(deposited(n0, CMD_APERTURE_SET, 0x14F9), "a5.6: CMD_APERTURE_SET 0x14F9 (%ld)", last_cmd() ? (long)last_cmd()->arg : -1L);
    n0 = n_cmds; ASK("a+1", "ok");
    CHECK(deposited(n0, CMD_APERTURE_SET, 0x12F9), "a+1 from f/1.8 read back: f/2.8, 0x12F9 (%ld)", last_cmd() ? (long)last_cmd()->arg : -1L);
    ST.aperture_current = 0x14F0;
    ASK("o", "5.6");
    n0 = n_cmds; ASK("a-3.4", "ok");
    CHECK(deposited(n0, CMD_APERTURE_SET, 0x1246), "a-3.4 from f/5.6 read back: f/2.2, 0x1246 (%ld)", last_cmd() ? (long)last_cmd()->arg : -1L);
    n0 = n_cmds; ASK("a22", "ok");
    CHECK(deposited(n0, CMD_APERTURE_SET, 0x18EB), "a22: 0x18EB");
    n0 = n_cmds; ASK("a22.04", "ok");                /* the range ± 0.05 */
    CHECK(deposited(n0, CMD_APERTURE_SET, 0x18EB), "a22.04: f/ x10 220, 0x18EB");
    n0 = n_cmds; ASK("a1.76", "ok");
    CHECK(deposited(n0, CMD_APERTURE_SET, 0x11B2), "a1.76: f/ x10 18, 0x11B2; the session bounds it to the range");
    n0 = n_cmds; ASK("a.2e1", "ok");                 /* strtod: 2; a number that starts with a point */
    CHECK(deposited(n0, CMD_APERTURE_SET, 0x1200), "a.2e1: f/2, 0x1200 (%ld)", last_cmd() ? (long)last_cmd()->arg : -1L);
    ST.aperture_current = 0x172C;                    /* f/12.01: 0.08 (in log) from f/11 and from f/13, beyond half
                                                        a third: the exact value */
    ASK("o", "12.0");
    ST.aperture_current = 0x1000;                    /* read back below the range, f/1.0: clamped to the minimum */
    ASK("o", "1.8");
    ST.aperture_current = 0x1A00;                    /* above: to the maximum */
    ASK("o", "22.0");
    ST.aperture_current = 0x1405;
    ST.aperture_min = 0x1405;                        /* the Sony FE 24-105 G: f/4, f/22 */
    ASK("a", "4.0-22");
    ASK("o", "4.0");

    ready135();
    ST.aperture_current = 0x11B2;                    /* without CAP_APERTURE: a read-back, the range zero */
    ASK("a", "er nocap ap");
    ASK("o", "er nocap ap");
    aperture135();
    RULE = E_BUSY; ASK("a5.6", "er busy");          /* a goto in flight */
    RULE = E_NOCAP; ASK("a5.6", "er nocap");
    CHECK(n_cmds == 2, "the contract refusals: deposited (%zu)", n_cmds);

    state(SESSION_FAULT);                            /* FAULT, identity known: o reads back what the lens published */
    ASK("o", "1.8");
    ASK("a", "er fault");
}

/* The code `a<f>` deposits, round(512 x log2(f) + 4096): each power of two exactly, each end of the domain, both sides
 * of the rounding edge, and a last digit that carries into the next power of two. Each one computed by hand from the
 * definition above, in 60-digit arithmetic. */
static void t_aperture_codes(void)
{
    static const struct {
        const char *line;
        int32_t     code;
    } CODES[] = {
        {"a0.5", 0x0E00},    /* 3584, the bottom of the domain */
        {"a0.6", 0x0E87},    /* 3718.674 */
        {"a0.7", 0x0EF9},    /* 3832.539 */
        {"a0.9", 0x0FB2},    /* 4018.174 */
        {"a1", 0x1000},      /* 4096 */
        {"a1.1", 0x1046},    /* 4166.402 */
        {"a1.5", 0x112C},    /* 4395.5008: rounded up, by the smallest margin of the codes rounded up */
        {"a2", 0x1200},      /* 4608 */
        {"a4", 0x1400},      /* 5120 */
        {"a8", 0x1600},      /* 5632 */
        {"a16", 0x1800},     /* 6144 */
        {"a32", 0x1A00},     /* 6656 */
        {"a64", 0x1C00},     /* 7168 */
        {"a84.3", 0x1CCB},   /* 7371.49989: rounded down, by the smallest margin of the domain */
        {"a128", 0x1E00},    /* 7680 */
        {"a255.9", 0x2000},  /* 8191.71: rounded up to the next power of two */
        {"a256", 0x2000},    /* 8192, the top of the domain */
    };
    printf("aperture: the code a<f> deposits, at the powers of two, the rounding edges and the ends of the domain\n");
    ready135();
    aperture135();
    ST.aperture_min = 0x0E00;
    ST.aperture_max = 0x2000;
    for (size_t k = 0; k < sizeof CODES / sizeof CODES[0]; k++) {
        size_t n0 = n_cmds;
        ASK(CODES[k].line, "ok");
        CHECK(deposited(n0, CMD_APERTURE_SET, CODES[k].code), "%s: CMD_APERTURE_SET 0x%04lX (%ld)", CODES[k].line,
              (long)CODES[k].code, last_cmd() ? (long)last_cmd()->arg : -1L);
    }
}

/* The calls to log, log2 and log10, counted: the aperture lines are served on the session task, without one (host.c,
 * fnum_x10_from_ap_code, ap_code_from_fnum_x10). All three, because the libc of the board and that of this host do not
 * split them alike: the board's newlib defines log2(x) as log(x) / ln 2, and here log2 is a symbol of its own. What
 * this proves is about the source of host.c on this host's libc, not the board's binary. Linked with --wrap
 * (sim/test/programs.sh). */
static long n_log;
double __real_log(double x);
double __wrap_log(double x);
double __wrap_log(double x)
{
    n_log++;
    return __real_log(x);
}
double __real_log2(double x);
double __wrap_log2(double x);
double __wrap_log2(double x)
{
    n_log++;
    return __real_log2(x);
}
double __real_log10(double x);
double __wrap_log10(double x);
double __wrap_log10(double x)
{
    n_log++;
    return __real_log10(x);
}

/* The name `o` gives a read-back code: the usual third nearest in ratio when it is within half a third of it,
 * |ln(T / f)| < 0.06, otherwise the exact f/ rounded to the tenth, with f = 2^((code/256 - 16)/2). The scale itself is
 * checked stop by stop in t_thirds of test_session_script; here, the edges where the name changes: the two codes on
 * either side of the crossing between two thirds, of the edge of half a third on each side of a third, of both ends of
 * the scale, and the ends of the domain. The range is the whole domain, so nothing is clamped. Each code computed by
 * hand from the definition above. */
static void t_aperture_names(void)
{
    static const struct {
        uint16_t    code;
        const char *name;
    } NAMES[] = {
        {0x0E00, "0.5"},    /* f/0.5, the bottom of the domain: exact */
        {0x0FD3, "0.9"},    /* f/0.9409, |ln(1.0 / f)| = 0.0609: below the scale, too far from its first third */
        {0x0FD4, "1.0"},    /* f/0.9422, 0.0596 */
        {0x1000, "1.0"},    /* f/1 exactly, on a third */
        {0x1023, "1.0"},    /* f/1.0485: the crossing of f/1.0 and f/1.1, at sqrt(1.0 x 1.1) = 1.0488 */
        {0x1024, "1.1"},    /* f/1.0499 */
        {0x10B2, "1.2"},    /* f/1.2725, |ln(1.2 / f)| = 0.0587: above a third, within half a third */
        {0x10B3, "1.3"},    /* f/1.2742, 0.06001: beyond it, by the smallest margin of the domain */
        {0x1200, "2.0"},    /* f/2 exactly */
        {0x1524, "5.6"},    /* f/5.9394: the crossing of f/5.6 and f/6.3, at 5.9397 */
        {0x1525, "6.3"},    /* f/5.9474 */
        {0x1717, "11.0"},   /* f/11.6715, |ln(11 / f)| = 0.0593 */
        {0x1718, "11.7"},   /* f/11.6873, 0.0606 */
        {0x173A, "12.2"},   /* f/12.2379, |ln(13 / f)| = 0.0604: below a third, too far from it */
        {0x173B, "13.0"},   /* f/12.2545, 0.0591 */
        {0x1AD0, "40.0"},   /* f/42.4076: the crossing of f/40 and f/45, at 42.4264 */
        {0x1AD1, "45.0"},   /* f/42.4650 */
        {0x1B28, "45.0"},   /* f/47.7730, |ln(45 / f)| = 0.0598: above the scale, within half a third of its last third */
        {0x1B29, "47.8"},   /* f/47.8378, 0.0612 */
        {0x2000, "256.0"},  /* f/256, the top of the domain: exact */
    };
    printf("aperture: the name of a read-back code, on either side of each edge where it changes\n");
    ready135();
    aperture135();
    ST.aperture_min = 0x0E00;
    ST.aperture_max = 0x2000;
    for (size_t k = 0; k < sizeof NAMES / sizeof NAMES[0]; k++) {
        ST.aperture_current = NAMES[k].code;
        CHECK(is("o", NAMES[k].name), "o, read back 0x%04X -> '%s', expected '%s'", NAMES[k].code, R, NAMES[k].name);
    }
    ASK("a", "0.5-256");
    n_log = 0;
    ST.aperture_current = 0x1400;
    ASK("o", "4.0");
    ASK("a", "0.5-256");
    ASK("a+1", "ok");
    ASK("a-1", "ok");
    ASK("a5.6", "ok");
    CHECK(n_log == 0, "o, a, a+1, a-1, a5.6: no call to log, log2 or log10 (%ld)", n_log);
}

/* The unknown aperture. The session publishes only codes of the domain the board converts, 0x0E00 (f/0.5, Av -2) to
 * 0x2000 (f/256, Av 16), bounds included, or 0 (bsk_contract.h): a code received outside it is published 0, a 0x08
 * range outside it, or inverted, is published without CAP_APERTURE, and it is the session that judges it (lens_rx.c;
 * its out-of-domain cases, through HOST, in t_aperture_domain and t_aperture_inverted of test_session_script). Here,
 * what HOST does with what it publishes. An aperture read back unknown, 0 (the session without 0x05, its stream
 * stopped, a code outside the domain): `o` returns `er link aperture`, never a value brought back into the range;
 * `a+x` and `a-x`, which start from it, `er nocap ap`, nothing deposited (PROTOCOL.md § 2, lines `o` and `a5.6`);
 * `a` and absolute `a<f>` do not read it. At the bounds of the domain, the conversion, by hand: 0x0E00 -> f/0.5, 5;
 * 0x2000 -> f/256, 2560. */
static void t_aperture_unknown(void)
{
    size_t n0;
    printf("unknown aperture: o -> er link aperture, a±x -> er nocap ap; the bounds of the range converted\n");
    ready135();
    aperture135();
    ST.aperture_current = 0;
    n0 = n_cmds;
    CHECK(is("o", "er link aperture"), "read-back unknown, 0: o -> '%s', expected er link aperture", R);
    CHECK(is("a+1", "er nocap ap"), "read-back unknown: a+1 -> '%s', expected er nocap ap", R);
    CHECK(is("a-0.3", "er nocap ap"), "read-back unknown: a-0.3 -> '%s'", R);
    CHECK(n_cmds == n0, "read-back unknown: nothing deposited");
    ASK("a", "1.8-22");
    n0 = n_cmds; ASK("a5.6", "ok");
    CHECK(deposited(n0, CMD_APERTURE_SET, 0x14F9), "a5.6 absolute: deposited, 0x14F9");
    ASK("a+abc", "er range num");                    /* the text first */
    state(SESSION_FAULT);
    ASK("o", "er link aperture");                    /* FAULT, identity established: the same reading */
    state(SESSION_READY);

    ST.aperture_current = 0x0E00;                    /* the bounds of the domain: known */
    ST.aperture_min = 0x0E00;
    ST.aperture_max = 0x2000;
    ASK("a", "0.5-256");
    n0 = n_cmds;
    ASK("a300", "er range ap");                      /* not the range: "er range 0.5 256" is 16 characters */
    CHECK(n_cmds == n0, "a300 outside the range: nothing deposited");
    ASK("o", "0.5");
    ST.aperture_current = 0x2000;
    ASK("o", "256.0");
}

/* HOST judges the aperture's text, nothing deposited: a finite number read whole, otherwise `er range num` (NaN, inf
 * refused); outside the range of `a` ± 0.05, absolute or relative to the read-back, `er range ap`, a token that keeps
 * this Pinefeat reply within 15 characters (PROTOCOL.md § 1 rule 4; § 2, line `a5.6`). */
static void t_aperture_text(void)
{
    size_t n0;
    printf("aperture: what the HOST layer judges itself (er range num, er range ap), without depositing anything\n");
    ready135();
    aperture135();
    n0 = n_cmds;
    for (const char *const *l = (const char *const[]){"ax", "a 5.6", "a\t5.6", "a5.6x", "a5,6", "a+", "a-", "a.", "anan", "ainf",
                                                       "a+inf", "a-inf", "a+nan", "a1e999", NULL};
         *l; l++)
        ASK(*l, "er range num");
    ASK("a22.06", "er range ap");
    ASK("a1.74", "er range ap");
    ASK("a+20.3", "er range ap");                /* 1.8 + 20.3 = 22.1 */
    ASK("a-0.1", "er range ap");
    ASK("a0", "er range ap");
    ASK("a100", "er range ap");
    CHECK(n_cmds == n0, "nothing deposited (%zu)", n_cmds - n0);
}

/* ─────────────────────────── outside READY (PROTOCOL.md § 1 rule 5, § 2) ─────────────────────────── */

/* Expected reply per state column: OFF, sequence states, FAULT with identity established, FAULT without identity;
 * each as the line of its letter in PROTOCOL.md § 2 states it (`nc` or `er nolens` without a lens, `er busy boot`
 * during a start-up, `er fault`). NULL: the letter is tested elsewhere. */
static const struct {
    const char *line, *off, *seq, *fault_id, *fault_noid;
} COLS[] = {
    {"f", "nc", "er busy boot", "er fault", "er fault"},
    {"f100", "nc", "er busy boot", "er fault", "er fault"},
    {"f+1", "nc", "er busy boot", "er fault", "er fault"},
    {"f-1", "nc", "er busy boot", "er fault", "er fault"},
    {"r", "nc", "er busy boot", "er fault", "er fault"},
    {"d", "nc", "er busy boot", "er fault", "er fault"},
    {"a", "nc", "er busy boot", "er fault", "er fault"},
    {"a5.6", "nc", "er busy boot", "er fault", "er fault"},
    {"c", "nc", "er busy boot", "er fault", "er fault"},   /* like f<n> */
    {"e", "n", "y", "n", "n"},
    {"h", "er nocap", "er nocap", "er nocap", "er nocap"},
    {"m100", "nc", "er busy boot", "er fault", "er fault"},   /* like f100 */
    {"m100x", "nc", "er busy boot", "er fault", "er fault"},
    {"js", "er nolens", "er busy boot", "er fault", "er fault"},
    {"jx", "er nolens", "er busy boot", "er fault", "er fault"},
    {"jg", "er nolens", "er busy boot", "er fault", "er fault"},
    {"o", "er nolens", "er busy boot", "er nocap ap", "er nolens"},
    {"i", "er nolens", "er busy boot", "SAMYANG AF 135mm F1.8", "er nolens"},
    {"j", "er nolens", "er busy boot", "-", "er nolens"},
    {"jz", "er nocap", "er nocap", "er nocap", "er nocap"},
    {"m", "er nocap", "er nocap", "er nocap", "er nocap"},       /* unknown lines */
    {"ms", "er nocap", "er nocap", "er nocap", "er nocap"},
    {"mg", "er nocap", "er nocap", "er nocap", "er nocap"},
    {"mx", "er nocap", "er nocap", "er nocap", "er nocap"},
    {"m+1", "er nocap", "er nocap", "er nocap", "er nocap"},
    {"v", V, V, V, V},
    {"DEBUG", "ok reset=poweron dropped=0 move_rc=- refused=0 evq_drop=0 ev_back=0 ev_back_us=0 "
     "tx_wait_us=0 tx_timeout=0 pair_late=0 pair_late_us=0 stack_session=0 stack_phy=0 stack_usb_rx=0 stack_store=0 "
     "stack_journal=0 fault_motor=0 fault_logic=0 stack_sensor=0 nvs=ok heap_free=0 heap_min=0",
     "ok reset=poweron dropped=0 move_rc=- refused=0 evq_drop=0 ev_back=0 ev_back_us=0 "
     "tx_wait_us=0 tx_timeout=0 pair_late=0 pair_late_us=0 stack_session=0 stack_phy=0 stack_usb_rx=0 stack_store=0 "
     "stack_journal=0 fault_motor=0 fault_logic=0 stack_sensor=0 nvs=ok heap_free=0 heap_min=0",
     "ok reset=poweron dropped=0 move_rc=- refused=0 evq_drop=0 ev_back=0 ev_back_us=0 "
     "tx_wait_us=0 tx_timeout=0 pair_late=0 pair_late_us=0 stack_session=0 stack_phy=0 stack_usb_rx=0 stack_store=0 "
     "stack_journal=0 fault_motor=0 fault_logic=0 stack_sensor=0 nvs=ok heap_free=0 heap_min=0",
     "ok reset=poweron dropped=0 move_rc=- refused=0 evq_drop=0 ev_back=0 ev_back_us=0 "
     "tx_wait_us=0 tx_timeout=0 pair_late=0 pair_late_us=0 stack_session=0 stack_phy=0 stack_usb_rx=0 stack_store=0 "
     "stack_journal=0 fault_motor=0 fault_logic=0 stack_sensor=0 nvs=ok heap_free=0 heap_min=0"},
    {"s3", "ok", "ok", "ok", "ok"},
    {"cm", "er nocap", "er nocap", "er nocap", "er nocap"},
    {"l", "er nocap focal", "er nocap focal", "er nocap focal", "er nocap focal"},
    {"n", "er nocap", "er nocap", "er nocap", "er nocap"},
    {"w", "er nocap", "er nocap", "er nocap", "er nocap"},
    {"u", "er nocap", "er nocap", "er nocap", "er nocap"},
    {"ux", "er nocap", "er nocap", "er nocap", "er nocap"},
    {"uf", "er nocap", "er nocap", "er nocap", "er nocap"},
    {"ua", "er nocap", "er nocap", "er nocap", "er nocap"},
    {"p", "er nocap", "er nocap", "er nocap", "er nocap"},
    {"pm1", "er nocap", "er nocap", "er nocap", "er nocap"},
    {"g", "-", "-", "-", "-"},                       /* a pure read, in every state */
    {"gx", "er nocap", "er nocap", "er nocap", "er nocap"},
    {"z", "-", "-", "-", "-"},                       /* the board sensor, in every state; unknown here */
    {"zx", "er nocap", "er nocap", "er nocap", "er nocap"},
    {"x", "poweron 0", "poweron 0", "poweron 0", "poweron 0"},   /* the board's last restart, in every state */
    {"x0", "er nocap", "er nocap", "er nocap", "er nocap"},
    {"xa", "er nocap", "er nocap", "er nocap", "er nocap"},
};
static const uint8_t SEQ_STATES[] = {SESSION_POWERING, SESSION_IDENTIFYING, SESSION_HOMING, SESSION_RESTORING, SESSION_RECOVERING};

static void column(uint8_t s, bool id, const char *name, size_t k)
{
    for (size_t i = 0; i < sizeof COLS / sizeof COLS[0]; i++) {
        const char *want = k == 0 ? COLS[i].off : k == 1 ? COLS[i].seq : k == 2 ? COLS[i].fault_id : COLS[i].fault_noid;
        size_t n0 = n_cmds;
        fresh();
        state(s);
        ST.last_error = s == SESSION_FAULT ? E_LOST : E_OK;
        if (id) {
            ST.lens_id_product = 8;
            snprintf(ST.lens_name, sizeof ST.lens_name, "SAMYANG AF 135mm F1.8");
        }
        ST.mark_valid = false;
        n0 = n_cmds;
        CHECK(is(COLS[i].line, want), "%s: '%s' -> '%s', expected '%s'", name, COLS[i].line, R, want);
        CHECK(n_cmds == n0, "%s: '%s' deposits nothing", name, COLS[i].line);
    }
}

/* Outside READY a letter that needs the lens answers by state, never with a value and never with a deposit: COLS,
 * from PROTOCOL.md § 1 rule 5, § 2 and § 7 (`er busy boot` from `powering` to `restoring` and in `recovering`, `e`
 * `y` there). The letters served in any state and the unknown lines keep their reply; in FAULT, an identity
 * established by the name or by the LensType2 code alone serves `i`, `j` and `o` as in READY. */
static void t_states(void)
{
    printf("outside READY: each letter in each column of the state table (OFF, sequence, FAULT), nothing deposited\n");
    column(SESSION_OFF, false, "off", 0);
    for (size_t i = 0; i < sizeof SEQ_STATES; i++) column(SEQ_STATES[i], true, bsk_state_name(SEQ_STATES[i]), 1);
    column(SESSION_FAULT, true, "fault (identity established)", 2);
    column(SESSION_FAULT, false, "fault (without identity)", 3);
    fresh();
    state(SESSION_FAULT);
    ST.lens_id_product = 0xC93A;   /* a code without a name: identity established by the code only */
    ASK("o", "er nocap ap");
    ASK("i", "Samyang AF 24mm F1.8");
}

/* q, b, p0, p1 outside READY: they deposit (PROTOCOL.md § 2, lines `q`, `p0` / `p1`, `b`). */
static void t_state_commands(void)
{
    size_t n0;
    printf("outside READY: q, b, p0, p1; the p0 hold, read in the snapshot\n");
    fresh();                                        /* OFF, D2 absent, no hold */
    n0 = n_cmds; ASK("b", "er nolens");
    CHECK(n_cmds == n0, "b in OFF without p0: er nolens, nothing deposited");
    n0 = n_cmds; ASK("q", "ok");
    CHECK(deposited(n0, CMD_FOCUS_STOP, 0), "q in OFF: CMD_FOCUS_STOP, ok (q always passes)");
    n0 = n_cmds; ASK("p1", "ok");
    CHECK(deposited(n0, CMD_ATTACH, 0), "p1 in OFF: CMD_ATTACH, ok (p1 allows the power supply, like the v1)");
    n0 = n_cmds; ASK("p0", "ok");
    CHECK(deposited(n0, CMD_DETACH, 0), "p0 in OFF: CMD_DETACH, ok");
    n0 = n_cmds; ASK("b", "ok");
    CHECK(deposited(n0, CMD_ATTACH, 0), "b in OFF after p0: CMD_ATTACH, ok (b lifts the p0 hold, like the v1)");
    n0 = n_cmds; ASK("b", "er nolens");
    CHECK(n_cmds == n0, "b lifted the hold: er nolens again");
    ASK("p0", "ok");
    ASK("p1", "ok");
    n0 = n_cmds; ASK("b", "er nolens");
    CHECK(n_cmds == n0, "p1 lifted the hold");
    ASK("p0", "ok");
    RULE = E_BUSY;
    ASK("p1", "er busy");
    n0 = n_cmds; ASK("b", "ok");
    CHECK(deposited(n0, CMD_ATTACH, 0), "p1 refused does not lift the hold");

    for (size_t i = 0; i < sizeof SEQ_STATES; i++) {
        fresh();
        state(SEQ_STATES[i]);
        n0 = n_cmds; ASK("b", "ok");
        CHECK(deposited(n0, CMD_ATTACH, 0), "%s: b -> CMD_ATTACH (b restarts from any state)", bsk_state_name(SEQ_STATES[i]));
        RULE = E_BUSY;
        ASK("p0", "er busy boot");
        n0 = n_cmds; ASK("p1", "ok");
        CHECK(n_cmds == n0, "%s: p1 -> ok, nothing deposited (the running sequence continues, ticket #686)", bsk_state_name(SEQ_STATES[i]));
        if (SEQ_STATES[i] != SESSION_HOMING) ASK("q", "ok");
    }
    fresh();
    state(SESSION_HOMING);
    RULE = E_BUSY;
    ASK("q", "er busy home");                       /* q does not stop a homing */
    fresh();
    state(SESSION_IDENTIFYING);
    RULE = E_BUSY;
    ASK("q", "er busy home");                       /* nor the init's 0x10: the session refuses it likewise */

    fresh();
    state(SESSION_FAULT);
    ST.last_error = E_LOST;
    n0 = n_cmds; ASK("b", "ok");
    CHECK(deposited(n0, CMD_CLEAR_FAULT, 0), "b in FAULT: CMD_CLEAR_FAULT");
    n0 = n_cmds; ASK("p0", "ok");
    CHECK(deposited(n0, CMD_DETACH, 0), "p0 in FAULT: CMD_DETACH (p0 accepted in FAULT)");
    state(SESSION_FAULT);
    n0 = n_cmds; ASK("p1", "ok");
    CHECK(deposited(n0, CMD_ATTACH, 0), "p1 in FAULT: CMD_ATTACH");
    state(SESSION_FAULT);
    n0 = n_cmds; ASK("q", "ok");
    CHECK(deposited(n0, CMD_FOCUS_STOP, 0), "q in FAULT: ok");
}

/* ─────────────────────────── last_op and move_rc (PROTOCOL.md § 5, § 2 line `g`) ─────────────────────────── */

static uint32_t seq_of_last(void) { return last_cmd() ? last_cmd()->seq : 0; }

/* `last_op` of `t` is the result of the last start-up, written on arrival only: `-:ok` before the first, `boot:ok` on
 * arrival in READY, `boot:er:"<token>"` on arrival in FAULT; the states between, a homing and a read without a state
 * change write nothing, and a goto is not an operation of it (PROTOCOL.md § 5, `last_op`). */
static void t_last_op(void)
{
    printf("last_op: arrivals of the session (boot:…), the most recent wins; no home:…\n");
    fresh();
    TKEY("last_op", "-:ok");
    DKEY("move_rc", "-");
    state(SESSION_POWERING); bsk_host_observe();
    state(SESSION_HOMING); bsk_host_observe();
    TKEY("last_op", "-:ok");
    state(SESSION_READY); bsk_host_observe();
    TKEY("last_op", "boot:ok");                     /* the arrival of the automatic startup */
    bsk_host_observe();
    TKEY("last_op", "boot:ok");                     /* a read without a state change is not an arrival */

    ASK("b", "ok");                                 /* CMD_ATTACH, then the session restarts */
    state(SESSION_POWERING); bsk_host_observe();
    state(SESSION_RECOVERING); bsk_host_observe();
    state(SESSION_FAULT); ST.last_error = E_LOST; bsk_host_observe();
    TKEY("last_op", "boot:er:\"lost\"");            /* FAULT after the resumption: an arrival */

    ASK("p1", "ok");
    state(SESSION_POWERING); ST.last_error = E_OK; bsk_host_observe();
    TKEY("last_op", "boot:er:\"lost\"");            /* POWERING is not an arrival */
    state(SESSION_READY); bsk_host_observe();
    TKEY("last_op", "boot:ok");                     /* any arrival, p1 included */
    state(SESSION_HOMING); bsk_host_observe();
    TKEY("last_op", "boot:ok");                     /* a homing in progress changes nothing */

    fresh();                                        /* the init's 0x10 reports the failure (10 01) */
    state(SESSION_IDENTIFYING); bsk_host_observe();
    state(SESSION_FAULT); ST.last_error = E_HOME_FAILED; bsk_host_observe();
    TKEY("last_op", "boot:er:\"home_failed\"");
}

/* `move_rc` of `DEBUG` and `g` report the tracked moves only (`f<n>`, `f±n`, `m<n>`, `jg`, the button's goto under
 * BSK_SEQ_BOARD), at their final ack: `ok`, `stall`, `aborted` by `q`, `-` when the move ends outside READY; a refusal
 * and `q`'s own ack write nothing. `g` keeps its result until the next end and turns `unconfirmed` when the session's
 * stop_unconfirmed count changes, `move_rc` unchanged (PROTOCOL.md § 2, line `g`; § 3, `DEBUG`; bsk_contract.h). */
static void t_move_rc(void)
{
    uint32_t g;
    printf("move_rc (DEBUG) and g: the final ack of GOTO and of MOVE; aborted by q; - when the session leaves READY; the button's goto\n");
    ready135();
    DKEY("move_rc", "-");
    ASK("g", "-");
    ASK("f25000", "ok");
    g = seq_of_last();
    ST.motion_state = MOTION_MOVING; ST.moving = true; bsk_host_observe();
    DKEY("move_rc", "-");
    ASK("g", "-");
    push(g, ACK_COMPLETED, E_OK); ST.motion_state = MOTION_ARRIVED; ST.moving = false; bsk_host_observe();
    DKEY("move_rc", "ok");
    ASK("g", "ok");
    TKEY("last_op", "boot:ok");                     /* a goto is not a last_op operation */

    ASK("f+100", "ok");
    g = seq_of_last();
    push(g, ACK_FAILED, E_STALL); bsk_host_observe();
    DKEY("move_rc", "stall");
    ASK("g", "stall");

    ASK("f20000", "ok");
    g = seq_of_last();
    EXTRA[0] = (bsk_ack_t){g, ACK_FAILED, E_ABORTED};   /* the ack of the stopped goto, within q's deposit */
    n_extra = 1;
    ASK("q", "ok");
    DKEY("move_rc", "aborted");
    ASK("g", "aborted");

    ASK("f20000", "ok");
    g = seq_of_last();
    push(g, ACK_FAILED, E_ABORTED);
    state(SESSION_OFF); bsk_host_observe();         /* D2 drops during the goto: the move in flight is forgotten */
    DKEY("move_rc", "-");
    ASK("g", "-");

    ready135();
    ASK("f20000", "ok");
    push(seq_of_last(), ACK_COMPLETED, E_OK); bsk_host_observe();
    DKEY("move_rc", "ok");
    ASK("g", "ok");
    ASK("f21000", "ok");
    push(seq_of_last(), ACK_FAILED, E_LOST);
    state(SESSION_RECOVERING); bsk_host_observe();  /* loss: forgotten too */
    DKEY("move_rc", "-");
    ASK("g", "-");

    ready135();
    ASK("f25000", "ok");
    ASK("q", "ok");                                 /* the scripted session does not stop the goto: q finishes alone */
    bsk_host_observe();
    DKEY("move_rc", "-");
    ASK("g", "-");                           /* q's final ack does not finish the goto */

    ready135();
    ST.mark_valid = true;
    ST.mark_position = 16340;
    ASK("jg", "ok");
    push(seq_of_last(), ACK_COMPLETED, E_OK); bsk_host_observe();
    DKEY("move_rc", "ok");
    ASK("g", "ok");                          /* jg is a goto */
    ASK("m25000", "ok");
    push(seq_of_last(), ACK_FAILED, E_STALL); bsk_host_observe();
    DKEY("move_rc", "stall");
    ASK("g", "stall");                       /* m<n> too */

    ready135();
    RULE = E_BUSY;
    ASK("f100", "er busy");
    push(seq_of_last(), ACK_COMPLETED, E_OK); bsk_host_observe();
    DKEY("move_rc", "-");
    ASK("g", "-");                           /* a refusal is not in flight */

    ready135();                                     /* the barrel button's goto, BSK_SEQ_BOARD */
    push(BSK_SEQ_BOARD, ACK_ACCEPTED, E_OK); bsk_host_observe();
    DKEY("move_rc", "-");
    ASK("g", "-");
    push(BSK_SEQ_BOARD, ACK_FAILED, E_STALL); bsk_host_observe();
    DKEY("move_rc", "stall");
    ASK("g", "stall");
    push(BSK_SEQ_BOARD, ACK_REJECTED, E_LIMIT); bsk_host_observe();
    push(BSK_SEQ_BOARD, ACK_COMPLETED, E_OK); bsk_host_observe();
    DKEY("move_rc", "stall");
    ASK("g", "stall");                       /* refused: not in flight, its final is not read */
    push(BSK_SEQ_BOARD, ACK_ACCEPTED, E_OK); bsk_host_observe();
    push(BSK_SEQ_BOARD, ACK_COMPLETED, E_OK); bsk_host_observe();
    DKEY("move_rc", "ok");
    ASK("g", "ok");

    ready135();                                     /* g: kept until the next one ends, leaving READY included */
    ASK("f20000", "ok");
    push(seq_of_last(), ACK_FAILED, E_STALL); bsk_host_observe();
    ASK("f21000", "ok");
    ST.motion_state = MOTION_MOVING; ST.moving = true; bsk_host_observe();
    ASK("g", "stall");                              /* in flight: the result of the previous one */
    push(seq_of_last(), ACK_COMPLETED, E_OK); ST.motion_state = MOTION_ARRIVED; ST.moving = false; bsk_host_observe();
    state(SESSION_RECOVERING); bsk_host_observe();
    ASK("g", "ok");                                 /* finished in READY, then the loss: kept */
    state(SESSION_READY); bsk_host_observe();
    ASK("g", "ok");
    CHECK(n_cmds == 2, "g deposits nothing (%zu)", n_cmds);

    ready135();                                     /* the unconfirmed stop: the session's counter changes */
    ASK("f20000", "ok");
    EXTRA[0] = (bsk_ack_t){seq_of_last(), ACK_FAILED, E_ABORTED};
    n_extra = 1;
    ASK("q", "ok");
    ASK("g", "aborted");
    ST.stop_unconfirmed = 1; bsk_host_observe();
    ASK("g", "unconfirmed");                        /* aborted -> unconfirmed, the give-up 4.5 s after q */
    DKEY("move_rc", "aborted");                     /* DEBUG does not change */
    bsk_host_observe();
    ASK("g", "unconfirmed");
    ASK("f21000", "ok");
    ST.motion_state = MOTION_MOVING; ST.moving = true; bsk_host_observe();
    ASK("g", "unconfirmed");                        /* in flight: the result of the previous one */
    push(seq_of_last(), ACK_COMPLETED, E_OK); ST.motion_state = MOTION_ARRIVED; ST.moving = false; bsk_host_observe();
    ASK("g", "ok");                                 /* the counter has not changed: the next end wins */
    ASK("f22000", "ok");
    push(seq_of_last(), ACK_FAILED, E_STALL); bsk_host_observe();
    ASK("g", "stall");
    ST.stop_unconfirmed = 2; bsk_host_observe();
    ASK("g", "unconfirmed");                        /* STALLED, then its abandoned 0x1C: the most serious wins */
    DKEY("move_rc", "stall");
    state(SESSION_OFF); bsk_host_observe();
    ASK("g", "unconfirmed");                        /* kept, leaving READY included */
    ST.stop_unconfirmed = 0xFFFF; bsk_host_observe();
    state(SESSION_READY);
    ASK("f20000", "ok");
    push(seq_of_last(), ACK_COMPLETED, E_OK); bsk_host_observe();
    ST.stop_unconfirmed = 0; bsk_host_observe();
    ASK("g", "unconfirmed");                        /* modulo 2^16: 0xFFFF -> 0 is a change */
}

/* ─────────────────────────── t (PROTOCOL.md § 5) ─────────────────────────── */

/* `t` is the state of the board and nothing else: the nine keys of PROTOCOL.md § 5 in their order, `ext=1` first, no
 * key that another letter or `DEBUG` returns; `power_off` is the hold the session publishes, set by `p0`, lifted by
 * `p1` or `b`, not by a refused `p1`. `i`: the lens's own name, else the generated LensType2 table, else `#<code>`,
 * `-` without a 0x07 (§ 2, line `i`). */
static void t_line_t(void)
{
    size_t n0;
    /* The keys `t` does not carry: duplicates of another letter (fw: v; id: i; mark: the mark; min, max: r;
     * module: n), keys with no source in the board (caps, limits_focal, limits_src, home, focal_nom, session,
     * boot_step, boot_reason, power, stored, sw, uptime), DEBUG diagnostics (reset, dropped, move_rc). */
    static const char *const gone[] = {"fw", "reset", "module", "caps", "id", "limits_focal", "limits_src", "mark", "min", "max",
                                       "home", "focal_nom", "session", "boot_step", "boot_reason", "power", "stored", "dropped",
                                       "move_rc", "sw", "uptime"};
    printf("t: the board state alone, ext=1 first, no field removed; i: the name, the fallback table, "
           "#<code>, -\n");
    ready135();
    ASK("t", "ext=1 present=1 boot_state=ready busy=- power_off=0 last_op=boot:ok mf=- oss=- ring=-");
    aperture135();                                   /* everything the snapshot publishes: t says no more */
    ST.mark_valid = true;
    ST.mark_position = 16340;
    ST.ring = RING_APERTURE;
    ST.mf = BSK_NO;
    ST.oss = BSK_YES;
    ASK("t", "ext=1 present=1 boot_state=ready busy=- power_off=0 last_op=boot:ok mf=0 oss=1 ring=ap");
    for (size_t i = 0; i < sizeof gone / sizeof gone[0]; i++) CHECK(!tkey(gone[i]), "key %s removed ('%s')", gone[i], R);
    ST.lens_name[0] = 0;
    ASK("i", "#8");                                  /* the 135's LensType2 is not in the ExifTool table */
    ST.lens_id_product = 13;
    ASK("i", "Samyang AF 35-150mm F2-2.8");          /* no name: the fallback table (lens_names.c, code 13) */
    ST.lens_id_product = 0x7777;
    ASK("i", "#30583");                              /* neither name nor entry: #<code> */
    ST.lens_id_product = 0;
    ASK("i", "-");

    fresh();
    ASK("t", "ext=1 present=0 boot_state=off busy=- power_off=0 last_op=-:ok mf=- oss=- ring=-");
    for (size_t i = 0; i < sizeof SEQ_STATES; i++) {
        state(SEQ_STATES[i]);
        TKEY("present", "1");
        TKEY("busy", "boot");
        TKEY("boot_state", bsk_state_name(SEQ_STATES[i]));
    }
    state(SESSION_FAULT);
    ASK("t", "ext=1 present=1 boot_state=fault busy=- power_off=0 last_op=-:ok mf=- oss=- ring=-");

    printf("  power_off: the p0 hold, lifted by p1 and by b\n");
    fresh();
    ASK("p0", "ok");
    TKEY("power_off", "1");
    ASK("p1", "ok");
    TKEY("power_off", "0");
    ASK("p0", "ok");
    RULE = E_BUSY;
    ASK("p1", "er busy");
    TKEY("power_off", "1");                         /* a refused p1 lifts nothing */
    ASK("b", "ok");
    TKEY("power_off", "0");

    printf("  power_off and b: the hold published by the session, without p0 from HOST\n");
    fresh();
    ST.held = true;
    TKEY("power_off", "1");
    n0 = n_cmds; ASK("b", "ok");
    CHECK(deposited(n0, CMD_ATTACH, 0), "b in OFF, hold published without p0: CMD_ATTACH, ok");
    TKEY("power_off", "0");
    ASK("p0", "ok");
    ST.held = false;                                /* lifted outside HOST */
    TKEY("power_off", "0");
    n0 = n_cmds; ASK("b", "er nolens");
    CHECK(n_cmds == n0, "b in OFF, hold lifted outside HOST: er nolens, nothing deposited");
}

/* The real-time counters of `DEBUG`, all zero (bsk_session_debug), then the stack margins, zero (bsk_host_stacks),
 * then the rail FAULTs, zero (bsk_session_debug), then the sensor stack, zero, then the NVS healthy
 * (bsk_session_debug), then the heap, zero (bsk_host_heap). */
#define ZERO " evq_drop=0 ev_back=0 ev_back_us=0 tx_wait_us=0 tx_timeout=0 pair_late=0 pair_late_us=0" STK0
#define STK0 " stack_session=0 stack_phy=0 stack_usb_rx=0 stack_store=0 stack_journal=0" FLT0
#define FLT0 " fault_motor=0 fault_logic=0" SNS0
#define SNS0 " stack_sensor=0" NVS0
#define NVS0 " nvs=ok" HEAP0
#define HEAP0 " heap_free=0 heap_min=0"

/* `DEBUG`: the diagnostics, outside `t`, one line `ok key=value…`, in every state (t_states), nothing deposited. */
static void t_debug(void)
{
    size_t n0;
    printf("DEBUG: reset, dropped, move_rc, refused, the real-time counters, the stack margins, the FAULTs of the "
           "rails, the sensor stack, the NVS, the heap; v returns the version given to bsk_host_init\n");
    ready135();
    n0 = n_cmds;
    ASK("DEBUG", "ok reset=poweron dropped=0 move_rc=- refused=0" ZERO);
    bsk_journal_lost();
    bsk_journal_lost();
    ASK("DEBUG", "ok reset=poweron dropped=2 move_rc=- refused=0" ZERO);
    REFUSED = 7;                                     /* bench_core's counter, as it returns it */
    ASK("DEBUG", "ok reset=poweron dropped=2 move_rc=- refused=7" ZERO);
    REFUSED = 0;
    /* each bsk_session_debug counter at its key: seven distinct values, one at 2^32 − 1 */
    DBG = (bsk_session_debug_t){.evq_drop = 11, .ev_back = 12, .ev_back_us = 13, .tx_wait_us = 14, .tx_timeout = 15,
                                .pair_late = 16, .pair_late_us = 4294967295u};
    ASK("DEBUG", "ok reset=poweron dropped=2 move_rc=- refused=0 evq_drop=11 ev_back=12 ev_back_us=13 tx_wait_us=14 "
                 "tx_timeout=15 pair_late=16 pair_late_us=4294967295" STK0);
    DBG = (bsk_session_debug_t){0};
    /* each stack margin at its key, after the counters (PROTOCOL.md § 3): five distinct values, one at 2^32 − 1 */
    STACKS = (bsk_host_stacks_t){.session = 2100, .phy = 1300, .usb_rx = 2900, .store = 700, .journal = 4294967295u};
    ASK("DEBUG", "ok reset=poweron dropped=2 move_rc=- refused=0" " evq_drop=0 ev_back=0 ev_back_us=0 tx_wait_us=0 "
                 "tx_timeout=0 pair_late=0 pair_late_us=0 stack_session=2100 stack_phy=1300 stack_usb_rx=2900 stack_store=700 "
                 "stack_journal=4294967295" FLT0);
    STACKS = (bsk_host_stacks_t){0};
    /* the rail FAULTs, at the end of the line, after the margins (PROTOCOL.md § 3), each at its key: two distinct
     * values, one at 2^32 − 1 */
    DBG = (bsk_session_debug_t){.fault_motor = 3, .fault_logic = 4294967295u};
    ASK("DEBUG", "ok reset=poweron dropped=2 move_rc=- refused=0" " evq_drop=0 ev_back=0 ev_back_us=0 tx_wait_us=0 "
                 "tx_timeout=0 pair_late=0 pair_late_us=0 stack_session=0 stack_phy=0 stack_usb_rx=0 stack_store=0 "
                 "stack_journal=0 fault_motor=3 fault_logic=4294967295" SNS0);
    DBG = (bsk_session_debug_t){0};
    /* the sensor's stack margin, at the end of the line, after the FAULTs (PROTOCOL.md § 3) */
    STACKS = (bsk_host_stacks_t){.sensor = 4294967295u};
    ASK("DEBUG", "ok reset=poweron dropped=2 move_rc=- refused=0" " evq_drop=0 ev_back=0 ev_back_us=0 tx_wait_us=0 "
                 "tx_timeout=0 pair_late=0 pair_late_us=0 stack_session=0 stack_phy=0 stack_usb_rx=0 stack_store=0 "
                 "stack_journal=0 fault_motor=0 fault_logic=0 stack_sensor=4294967295" NVS0);
    STACKS = (bsk_host_stacks_t){0};
    /* the NVS state, at the end of the line, after the sensor stack (PROTOCOL.md § 3): each of the three */
    DBG = (bsk_session_debug_t){.nvs = BSK_STORE_NVS_ERASED};
    ASK("DEBUG", "ok reset=poweron dropped=2 move_rc=- refused=0" " evq_drop=0 ev_back=0 ev_back_us=0 tx_wait_us=0 "
                 "tx_timeout=0 pair_late=0 pair_late_us=0 stack_session=0 stack_phy=0 stack_usb_rx=0 stack_store=0 "
                 "stack_journal=0 fault_motor=0 fault_logic=0 stack_sensor=0 nvs=erased" HEAP0);
    DBG = (bsk_session_debug_t){.nvs = BSK_STORE_NVS_BROKEN};
    ASK("DEBUG", "ok reset=poweron dropped=2 move_rc=- refused=0" " evq_drop=0 ev_back=0 ev_back_us=0 tx_wait_us=0 "
                 "tx_timeout=0 pair_late=0 pair_late_us=0 stack_session=0 stack_phy=0 stack_usb_rx=0 stack_store=0 "
                 "stack_journal=0 fault_motor=0 fault_logic=0 stack_sensor=0 nvs=er" HEAP0);
    DBG = (bsk_session_debug_t){.nvs = BSK_STORE_NVS_OK};
    ASK("DEBUG", "ok reset=poweron dropped=2 move_rc=- refused=0" " evq_drop=0 ev_back=0 ev_back_us=0 tx_wait_us=0 "
                 "tx_timeout=0 pair_late=0 pair_late_us=0 stack_session=0 stack_phy=0 stack_usb_rx=0 stack_store=0 "
                 "stack_journal=0 fault_motor=0 fault_logic=0 stack_sensor=0 nvs=ok heap_free=0 heap_min=0");
    DBG = (bsk_session_debug_t){0};
    /* the heap, at the end of the line, after the NVS (PROTOCOL.md § 3): free now, then its low-water mark, two
     * distinct values, one at 2^32 − 1 */
    HEAP = (bsk_host_heap_t){.free_now = 187654, .free_min = 4294967295u};
    ASK("DEBUG", "ok reset=poweron dropped=2 move_rc=- refused=0" " evq_drop=0 ev_back=0 ev_back_us=0 tx_wait_us=0 "
                 "tx_timeout=0 pair_late=0 pair_late_us=0 stack_session=0 stack_phy=0 stack_usb_rx=0 stack_store=0 "
                 "stack_journal=0 fault_motor=0 fault_logic=0 stack_sensor=0 nvs=ok heap_free=187654 heap_min=4294967295");
    HEAP = (bsk_host_heap_t){0};
    ASK("DEBUG ", "er nocap");                       /* a line recognized exactly */
    ASK("DEBUG ALL", "er nocap");
    ASK("DEBUGX", "er nocap");
    ASK("Debug", "er nocap");
    CHECK(n_cmds == n0, "DEBUG: nothing deposited (%zu)", n_cmds - n0);
    bsk_host_init("7.3", "task_wdt", clock_us);      /* another board: v and reset are the ones it is given */
    ASK("v", "7.3");
    ASK("DEBUG", "ok reset=task_wdt dropped=2 move_rc=- refused=0" ZERO);
}

/* ─────────────────────────── `x`, the board's last restart (PROTOCOL.md § 2) ─────────────────────────── */

/* `x`: the cause the board gives bsk_host_init, each of the ten tokens of PROTOCOL.md, then the time elapsed since
 * that restart, in ms, read from the clock given to bsk_host_init at the time of the line; in every state, lens or
 * not (also t_states), nothing deposited. The expected values are written by hand: whole ms, truncated; beyond
 * 2^32 ms (49.7 days), no wrap to 0. `t` and `DEBUG` do not change (t_line_t, t_debug, exact expected values). */
static void t_boot(void)
{
    static const struct {
        const char *reset;
        uint64_t us;
        const char *want;
    } BOOTS[] = {
        {"poweron", 0, "poweron 0"},
        {"sw", 999, "sw 0"},
        {"panic", 1000, "panic 1"},
        {"int_wdt", 1999, "int_wdt 1"},
        {"task_wdt", 73412000, "task_wdt 73412"},
        {"wdt", 4294967295000u, "wdt 4294967295"},
        {"brownout", 4294967296000u, "brownout 4294967296"},
        {"usb", 4320000000000u, "usb 4320000000"},                /* 50 days */
        {"jtag", 18446744073709551615u, "jtag 18446744073709551"},
        {"unknown", 2500, "unknown 2"},
    };
    static const uint8_t STATES[] = {SESSION_OFF, SESSION_POWERING, SESSION_IDENTIFYING, SESSION_HOMING, SESSION_RESTORING,
                                     SESSION_READY, SESSION_RECOVERING, SESSION_FAULT};
    size_t n0;
    printf("x: the cause of the board's last restart and the time elapsed since, in ms, in any state, nothing deposited\n");
    for (size_t i = 0; i < sizeof BOOTS / sizeof BOOTS[0]; i++) {
        for (size_t k = 0; k < sizeof STATES; k++) {
            fresh();
            bsk_host_init(VERSION, BOOTS[i].reset, clock_us);
            state(STATES[k]);
            CLOCK = BOOTS[i].us;
            n0 = n_cmds;
            CHECK(is("x", BOOTS[i].want), "%s: 'x' -> '%s', expected '%s'", bsk_state_name(STATES[k]), R,
                  BOOTS[i].want);
            CHECK(n_cmds == n0, "%s: 'x' deposits nothing", bsk_state_name(STATES[k]));
        }
    }
    /* the time is read on each line, not at init; two restarts with the same cause: the time goes backwards */
    ready135();
    bsk_host_init(VERSION, "task_wdt", clock_us);
    CLOCK = 5000;
    ASK("x", "task_wdt 5");
    CLOCK = 61005000;
    ASK("x", "task_wdt 61005");
    bsk_host_init(VERSION, "task_wdt", clock_us);    /* the board restarts, same cause: its clock starts again from 0 */
    CLOCK = 812000;
    ASK("x", "task_wdt 812");
    ASK("x ", "er nocap");                           /* a line recognized exactly */
    ASK("X", "er nocap");                            /* an upper-case letter: the lab, which does not know it */
}

/* ─────────────────────────── the ring, and the unknown lines `u…`, `cm`, `m…` ─────────────────────────── */

/* The ring's role follows the lens's switch and no line forces it, which would reverse the switch (a design decision,
 * PROTOCOL.md § 2, line `u`): `u`, `ux`, `uf`, `ua` and `cm` are unknown lines, and so are `m`, `ms`, `mg`, `mx`
 * (the mark is on `j`); the role is readable in `t` (`ring`), with `mf` and `oss`. No line of one or two characters,
 * lower case first, deposits CMD_RING_SET, whatever the published role. */
static void t_retired(void)
{
    static const char *const RETIRED[] = {"u", "ux", "uf", "ua", "uA", "uz", "ufx", "u ", "cm", "m", "ms", "mg", "mx", "mz", "m+5",
                                          "m-5", "m 5"};
    static const uint8_t ROLES[] = {RING_UNKNOWN, RING_FOCUS, RING_APERTURE};
    static const char ALPHA[] = "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789+-. ";
    char line[3];
    size_t n0;
    printf("removed lines: u, ux, uf, ua, cm, m, ms, mg, mx -> er nocap, nothing deposited; no line deposits CMD_RING_SET; "
           "ring, mf and oss in t\n");
    for (size_t k = 0; k < sizeof ROLES; k++) {
        ready135();
        ST.ring = ROLES[k];
        ST.mf = ROLES[k] == RING_FOCUS ? BSK_YES : ROLES[k] == RING_APERTURE ? BSK_NO : BSK_UNKNOWN;
        ST.mark_valid = true;
        ST.mark_position = 16340;
        n0 = n_cmds;
        for (size_t i = 0; i < sizeof RETIRED / sizeof RETIRED[0]; i++) ASK(RETIRED[i], "er nocap");
        CHECK(n_cmds == n0, "role %u: nothing deposited (%zu)", ROLES[k], n_cmds - n0);
        n_ring_set = 0;
        for (const char *a = "abcdefghijklmnopqrstuvwxyz"; *a; a++) {
            line[0] = *a;
            line[1] = 0;
            ask(line);
            for (const char *b = ALPHA; *b; b++) {
                line[1] = *b;
                line[2] = 0;
                ready135();                          /* p0, k0…: each line starts from READY */
                ST.ring = ROLES[k];
                ask(line);
            }
        }
        CHECK(n_ring_set == 0, "role %u: %zu CMD_RING_SET deposited by the one- or two-character lines", ROLES[k], n_ring_set);
    }
    bsk_led_init(0, link_up);                        /* `k0` went through: the LED ceiling set back to 100 */

    ready135();
    TKEY("ring", "-");                               /* offset 62 not published */
    TKEY("mf", "-");
    TKEY("oss", "-");
    ST.ring = RING_APERTURE;
    ST.mf = BSK_NO;
    ST.oss = BSK_NO;
    TKEY("ring", "ap");
    TKEY("mf", "0");
    TKEY("oss", "0");
    ST.ring = RING_FOCUS;
    ST.mf = BSK_YES;
    ST.oss = BSK_YES;
    TKEY("ring", "focus");
    TKEY("mf", "1");
    TKEY("oss", "1");
    ST.oss = BSK_NO;
    TKEY("mf", "1");                                /* each its own key */
    TKEY("oss", "0");
    ST.mf = BSK_NO;                                  /* the role published by the session, not recomputed from mf */
    TKEY("ring", "focus");
    for (size_t i = 0; i < sizeof SEQ_STATES; i++) {
        state(SEQ_STATES[i]);
        TKEY("ring", "focus");                       /* in every state */
    }
}

/* ─────────────────────────── Pinefeat's ASCOM driver (PROTOCOL.md § 2.1) ─────────────────────────── */

/* The sequence of Pinefeat's ASCOM driver (github.com/pinefeat/cef135, PinefeatCEF/FocuserDriver/FocuserHardware.cs,
 * read, nothing taken from it) against the 135 in READY: `v` logged; `r` split on `-`, the integer of the last piece;
 * `f` int.Parse; `m` + position, exact `ok` otherwise an exception; `e`: exact `y` = moving; `a` the range; `a` +
 * aperture in the format "0.0####" (22 -> "22.0"), exact `ok`; `c`, exact `ok`. Each reply is written by hand, in
 * full. */
static void t_ascom(void)
{
    size_t n0;
    printf("the Pinefeat ASCOM driver: v, r, f, m<n>, e until n, f, a, a<f>, c; exact replies\n");
    ready135();
    aperture135();
    ASK("v", V);
    ASK("r", "13808-30946");
    ASK("f", "20000");
    n0 = n_cmds; ASK("m25000", "ok");
    CHECK(deposited(n0, CMD_FOCUS_GOTO, 25000), "m25000: CMD_FOCUS_GOTO 25000");
    ST.motion_state = MOTION_MOVING; ST.moving = true;
    ST.focus_position = 21500;
    ASK("e", "y");
    ST.motion_state = MOTION_SETTLING; ST.moving = true;
    ST.focus_position = 25000;
    ASK("e", "y");
    push(seq_of_last(), ACK_COMPLETED, E_OK);
    ST.motion_state = MOTION_ARRIVED; ST.moving = false;
    bsk_host_observe();
    ASK("e", "n");
    ASK("f", "25000");
    ASK("a", "1.8-22");
    n0 = n_cmds; ASK("a2.8", "ok");
    CHECK(deposited(n0, CMD_APERTURE_SET, 0x12F9), "a2.8: CMD_APERTURE_SET 0x12F9");
    n0 = n_cmds; ASK("a22.0", "ok");
    CHECK(deposited(n0, CMD_APERTURE_SET, 0x18EB), "a22.0: CMD_APERTURE_SET 0x18EB");
    n0 = n_cmds; ASK("a1.8", "ok");
    CHECK(deposited(n0, CMD_APERTURE_SET, 0x11B2), "a1.8: CMD_APERTURE_SET 0x11B2");
    n0 = n_cmds; ASK("c", "ok");
    CHECK(n_cmds == n0, "c: nothing deposited");
    ASK("r", "13808-30946");
    ASK("f", "25000");
    DKEY("move_rc", "ok");
    RULE = E_LIMIT;
    ASK("m0", "er range limits");                    /* Math.Max(0, Position) out of limits: not ok, the driver throws */
}

/* ─────────────────────────── `k`, the LED ceiling ─────────────────────────── */

/* `k` returns the ceiling in percent; `k<n>`, n from 0 to 100, sets it and replies ok; out of range or unreadable,
 * `er range 0 100` (15 characters at most); in every state, nothing deposited; 100 at startup, nothing stored. */
static void t_led_ceiling(void)
{
    static const uint8_t STATES[] = {SESSION_OFF, SESSION_POWERING, SESSION_HOMING, SESSION_READY, SESSION_FAULT};
    size_t n0;
    printf("k: the LED cap read and set in any state, er range 0 100, nothing deposited\n");
    fresh();
    bsk_led_init(0, link_up);
    n0 = n_cmds;
    for (size_t i = 0; i < sizeof STATES; i++) {
        state(STATES[i]);
        ASK("k", "100");
    }
    state(SESSION_OFF);
    ASK("k5", "ok");
    CHECK(bsk_led_ceiling() == 5, "k5: the cap at 5 (%u)", bsk_led_ceiling());
    ASK("k", "5");
    ASK("k0", "ok");
    ASK("k", "0");
    ASK("k100", "ok");
    ASK("k", "100");
    state(SESSION_FAULT);
    ASK("k007", "ok");
    ASK("k", "7");
    for (const char *const *l = (const char *const[]){"k101", "k65536", "k-1", "k+5", "kx", "k5x", "k 5", "k5.0", NULL}; *l; l++) {
        ASK(*l, "er range 0 100");
        CHECK(strlen(R) <= 15, "'%s': 15 characters at most (%zu)", *l, strlen(R));
    }
    ASK("k", "7");
    CHECK(n_cmds == n0, "k: nothing deposited (%zu)", n_cmds - n0);
    bsk_led_init(0, link_up);
    ASK("k", "100");
}

/* ─────────────────────────── upper case and Moonlite ─────────────────────────── */

/* A line that starts with a capital is the lab (PROTOCOL.md § 1 rule 2, § 3): `LOG ON|ALL|OFF`, its word
 * case-insensitive, any other argument `er range LOG ON|ALL|OFF` with the log unchanged; any other capital line,
 * those of no served command included, is `er nocap`. */
static void t_upper(void)
{
    printf("LOG ON|ALL|OFF; any other uppercase line: er nocap (no lab mode)\n");
    fresh();
    ASK("LOG ON", "ok log=1 all=0");
    CHECK(bsk_journal_on() && !bsk_journal_all(), "log switched on");
    ASK("LOG ALL", "ok log=1 all=1");
    CHECK(bsk_journal_all(), "LOG ALL");
    ASK("LOG OFF", "ok log=0 all=0");
    CHECK(!bsk_journal_on(), "LOG OFF");
    ASK("LOG  on", "ok log=1 all=0");
    ASK("LOG off", "ok log=0 all=0");
    ASK("LOG", "er range LOG ON|ALL|OFF");
    ASK("LOG MAYBE", "er range LOG ON|ALL|OFF");
    ASK("LOG ON ALL", "er range LOG ON|ALL|OFF");
    CHECK(!bsk_journal_on(), "a refused LOG changes nothing");
    ASK("LOGON", "er nocap");
    ASK("DUMP", "er nocap");
    ASK("DUMP 05", "er nocap");
    ASK("SDRIVE", "er nocap");
    ASK("SNIFF ON", "er nocap");
    ASK("LIMITS", "er nocap");
    ASK("SSVC ON", "er nocap");
}

/* ─────────────────────────── CUSTOM (PROTOCOL.md § 3.1) ─────────────────────────── */

/* A line whose reply waits for the session: BSK_HOST_LATER, nothing written. */
static bool later(const char *line)
{
    R[0] = 'x';
    R[1] = 0;
    return bsk_host_line(line, R, sizeof R) == BSK_HOST_LATER;
}

/* The deferred reply, after a step: bsk_host_later returns `\n` and `want`, or always BSK_HOST_LATER (want NULL). */
static bool later_is(const char *want)
{
    const char *tail;
    bsk_host_observe();
    tail = bsk_host_later(R, sizeof R);
    if (!want) return tail == BSK_HOST_LATER;
    return tail && tail != BSK_HOST_LATER && !strcmp(tail, "\n") && !strcmp(R, want);
}

/* `CUSTOM` writes the 135's flash, so HOST deposits only `READ` or `WRITE` with two digits 0 to 2 (`er range CUSTOM
 * READ|WRITE <0-2><0-2>` otherwise, nothing deposited): no other value can be emitted. The reply waits for that
 * command's own final ack: `ok` and the 16 data bytes in hex, in order, or its error; outside READY, the state table
 * of `j` (PROTOCOL.md § 3.1). */
static void t_custom(void)
{
    static const char *const BAD[] = {"CUSTOM", "CUSTOM ", "CUSTOM READ X", "CUSTOM REA", "CUSTOM WRITE", "CUSTOM WRITE 3",
                                      "CUSTOM WRITE 1", "CUSTOM WRITE 03", "CUSTOM WRITE 30", "CUSTOM WRITE 23", "CUSTOM WRITE 123",
                                      "CUSTOM WRITE 1x", "CUSTOM WRITE 12 1", "CUSTOM WRITE -1", "CUSTOM 12", "CUSTOM READ 12"};
    static const struct { const char *line; int32_t arg; } OK[] = {
        {"CUSTOM READ", -1}, {"CUSTOM read", -1}, {"CUSTOM\tRead  ", -1}, {"CUSTOM WRITE 10", 0x10}, {"CUSTOM WRITE 00", 0x00},
        {"CUSTOM WRITE 22", 0x22}, {"CUSTOM write 02", 0x02}, {"CUSTOM WRITE 21", 0x21}};
    size_t n0;
    uint32_t seq;
    printf("CUSTOM READ|WRITE <h><b>: the text, the state, the refusals, the deferred reply\n");
    ready135();
    n0 = n_cmds;
    for (size_t i = 0; i < sizeof BAD / sizeof BAD[0]; i++) ASK(BAD[i], "er range CUSTOM READ|WRITE <0-2><0-2>");
    ASK("CUSTOMX", "er nocap");
    ASK("CUSTOMREAD", "er nocap");
    CHECK(n_cmds == n0, "refused text: nothing deposited (%zu)", n_cmds - n0);
    for (size_t i = 0; i < sizeof OK / sizeof OK[0]; i++) {
        ready135();
        n0 = n_cmds;
        CHECK(later(OK[i].line) && deposited(n0, CMD_LENS_CUSTOM, OK[i].arg), "'%s': CMD_LENS_CUSTOM %ld deposited, reply "
              "deferred", OK[i].line, (long)OK[i].arg);
    }
    ready135();
    CHECK(later("CUSTOM READ"), "READ: deferred");
    seq = last_cmd()->seq;
    CHECK(later_is(NULL), "without final ack: still deferred");
    push(BSK_SEQ_BOARD, ACK_COMPLETED, E_OK);         /* the ack of another command (the button's goto) */
    push(seq + 1, ACK_FAILED, E_TIMEOUT);
    CHECK(later_is(NULL), "the final ack of another command: still deferred");
    for (uint8_t i = 0; i < BSK_CUSTOM_DATA; i++) CDATA[i] = (uint8_t)(i == 7 ? 0x21 : 0xA0 + i);
    push(seq, ACK_COMPLETED, E_OK);
    CHECK(later_is("ok A0 A1 A2 A3 A4 A5 A6 21 A8 A9 AA AB AC AD AE AF"), "COMPLETED: ok and the 16 bytes, in hexadecimal, "
          "in order ('%s')", R);
    ASK("v", V);
    {
        static const struct { bsk_err_t why; const char *want; } FAILS[] = {
            {E_TIMEOUT, "er link timeout"}, {E_FRAMING, "er link framing"}, {E_ABORTED, "er link aborted"},
            {E_FORBIDDEN, "er refused"}, {E_BUS, "er link bus"}, {E_BUS_WRITTEN, "er link bus"}};
        for (size_t i = 0; i < sizeof FAILS / sizeof FAILS[0]; i++) {
            ready135();
            CHECK(later("CUSTOM WRITE 21"), "WRITE: deferred");
            push(last_cmd()->seq, ACK_FAILED, FAILS[i].why);
            CHECK(later_is(FAILS[i].want), "FAILED %s: '%s' ('%s')", bsk_err_token(FAILS[i].why), FAILS[i].want, R);
        }
    }
    {
        static const struct { bsk_err_t why; const char *want; } REFUSALS[] = {
            {E_NOCAP, "er nocap custom"}, {E_BUSY, "er busy"}, {E_FORBIDDEN, "er refused"}, {E_DESYNC, "er link desync"},
            {E_BUS, "er link bus"}, {E_BUS_WRITTEN, "er link bus"}};
        for (size_t i = 0; i < sizeof REFUSALS / sizeof REFUSALS[0]; i++) {
            ready135();
            RULE = REFUSALS[i].why;
            ASK("CUSTOM READ", REFUSALS[i].want);
        }
    }
    {
        static const struct { uint8_t st; const char *want; } STATES[] = {
            {SESSION_OFF, "er nolens"}, {SESSION_POWERING, "er busy boot"}, {SESSION_HOMING, "er busy boot"},
            {SESSION_RESTORING, "er busy boot"}, {SESSION_FAULT, "er fault"}};
        for (size_t i = 0; i < sizeof STATES / sizeof STATES[0]; i++) {
            ready135();
            state(STATES[i].st);
            n0 = n_cmds;
            ASK("CUSTOM WRITE 21", STATES[i].want);
            CHECK(n_cmds == n0, "%s: nothing deposited", bsk_state_name(STATES[i].st));
        }
    }
}

/* The seq HOST allocates wraps after 2^32 − 1 commands: set just below the wrap (host_seq_set, sim/test/host_seq.c),
 * the next command carries 0xFFFFFFFF, then the next one 1, never 0, BSK_SEQ_BOARD (bsk_contract.h), the seq of the
 * barrel button's goto. A host command under 0 would be taken for it: HOST would not track its ACK_ACCEPTED as
 * its own, and `CUSTOM READ` would return `ok` at once instead of waiting for its final ack (t_custom). */
void host_seq_set(uint32_t seq);
static void t_seq_wrap(void)
{
    printf("the host seq wraps from 0xFFFFFFFF to 1, never 0 (the barrel button): CUSTOM READ still waits for its "
           "final ack\n");
    ready135();
    memset(CDATA, 0, sizeof CDATA);
    host_seq_set(0xFFFFFFFEu);
    CHECK(later("CUSTOM READ") && last_cmd()->seq == 0xFFFFFFFFu, "0xFFFFFFFE set: CUSTOM READ deposited under 0xFFFFFFFF, "
          "deferred (%08lX)", (unsigned long)last_cmd()->seq);
    push(0xFFFFFFFFu, ACK_COMPLETED, E_OK);
    CHECK(later_is("ok 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00"), "its final ack: ok ('%s')", R);
    CHECK(later("CUSTOM READ"), "the next one: deferred");
    CHECK(last_cmd()->seq == 1u, "... deposited under 1, not under 0 (%08lX)", (unsigned long)last_cmd()->seq);
    CHECK(later_is(NULL), "without final ack: still deferred");
    push(last_cmd()->seq, ACK_COMPLETED, E_OK);
    CHECK(later_is("ok 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00"), "its final ack: ok, the command tracked like "
          "the host's ('%s')", R);
}

/* ─────────────────────────── Moonlite (PROTOCOL.md § 4) ─────────────────────────── */

/* What the transport writes for a line (deliver, in host_usb.c): the reply, then what HOST says to write after it;
 * "" when HOST returns nothing to write (NULL). A Moonlite line arrives as the transport frames it: `:` … without
 * `#`. */
static char W[BSK_HOST_REPLY_MAX + 2];
static bool silent;

static const char *wire(const char *line)
{
    const char *tail = bsk_host_line(line, R, sizeof R);
    silent = tail == NULL;
    snprintf(W, sizeof W, "%s%s", tail ? R : "", tail ? tail : "");
    return W;
}

/* The exact bytes on the wire, terminator included; "": no reply, HOST returns nothing to write. */
#define WIRE(line, want)                                                                                                    \
    CHECK(!strcmp(wire(line), want) && silent == !*(want), "'%s' -> '%s'%s, expected '%s'", line, W,                  \
          silent ? " (nothing)" : "", want)

/* The session publishes a new snapshot, which HOST reads after the step (app_main: bsk_host_observe). */
static void step(void) { bsk_host_observe(); }

/* `js`, `jx`: `ok` once the write is stored, its final ack returned during the deposit (the tests' store) or later
 * (the board): the reply waits for it, the final ack of another command does not finish it; the write failed, or
 * not returned by its deadline (E_STORE): `er store` (PROTOCOL.md § 2, line `j`); the next line is served. */
static void t_mark_later(void)
{
    static const struct { const char *line; bsk_cmd_op_t op; int32_t arg; } L[] = {
        {"js", CMD_SET_MARK, BSK_MARK_HERE}, {"jx", CMD_CLEAR_MARK, 0}};
    static const char *const LINES[] = {"js", "jx"};
    uint32_t seq;
    size_t n0;
    printf("js, jx: ok once stored, the reply deferred until the write; er store\n");
    for (size_t i = 0; i < 2; i++) {
        ready135();
        MARK_END = E_STORE;
        n0 = n_cmds;
        ASK(LINES[i], "er store");
        CHECK(deposited(n0, L[i].op, L[i].arg), "'%s': the command deposited", LINES[i]);
        MARK_HOLD = true;
        CHECK(later(LINES[i]), "'%s', the write pending: deferred", LINES[i]);
        seq = last_cmd() ? last_cmd()->seq : 0;
        CHECK(later_is(NULL), "'%s' without final ack: still deferred", LINES[i]);
        push(BSK_SEQ_BOARD, ACK_COMPLETED, E_OK);
        push(seq + 1, ACK_FAILED, E_STORE);
        CHECK(later_is(NULL), "'%s': the final ack of another command, still deferred", LINES[i]);
        push(seq, ACK_COMPLETED, E_OK);
        CHECK(later_is("ok"), "'%s' stored: ok ('%s')", LINES[i], R);
        ASK("v", V);
        MARK_HOLD = true;
        CHECK(later(LINES[i]), "'%s': deferred", LINES[i]);
        push(last_cmd() ? last_cmd()->seq : 0, ACK_FAILED, E_STORE);
        CHECK(later_is("er store"), "'%s' not stored: er store ('%s')", LINES[i], R);
        ASK("j", "-");
    }
}

/* Moonlite is the fallback, read as its driver reads it: exact bytes without line ending, silent, no error form (a
 * refused `:FG#` or `:FQ#` replies nothing); `:GP#` the valid position, else the last one kept, forgotten on removal or
 * when another lens identifies, `0000#` without one; the `:SN` target lives as long as the board; `:GI#` is `e`; a
 * Moonlite reply never changes the next line's (PROTOCOL.md § 1 rules 1 and 2, § 4). */
static void t_moonlite(void)
{
    size_t n0;
    printf("Moonlite: each command, exact bytes without line ending; :GP# outside READY, like the old firmware; :SN, :GN#, :FG#, :FQ#, :GI#\n");
    ready135();
    n0 = n_cmds;
    WIRE(":GV", "10");                              /* 2 digits, without '#' */
    WIRE(":GT", "0000#");
    WIRE(":GC", "00#");
    WIRE(":GD", "02#");
    WIRE(":GH", "00#");
    for (const char *const *m = (const char *const[]){":SD", ":SH", ":SF", ":SC", ":PO", ":C", ":+", ":-", ":SP", ":SP1234", ":XX",
                                                      ":", ":gp", ":GPX", NULL};
         *m; m++)
        WIRE(*m, "");
    CHECK(n_cmds == n0, "the constants and the silent commands: nothing deposited (%zu)", n_cmds - n0);

    printf("  :GP#: focus_position in READY, the last valid position outside READY, forgotten in OFF, 0000# without it\n");
    WIRE(":GP", "4E20#");                           /* 20000 */
    ST.focus_position = 43981;
    WIRE(":GP", "ABCD#");                           /* 4 hex digits, upper case */
    ST.focus_position = 10;
    WIRE(":GP", "000A#");
    ST.focus_position = 20000;
    step();
    state(SESSION_POWERING);                        /* `b`: a session that restarts; nothing published */
    ST.position_valid = false;
    ST.focus_position = 0;
    ST.lens_id_product = 0;
    ST.lens_name[0] = 0;
    step();
    WIRE(":GP", "4E20#");
    state(SESSION_IDENTIFYING);
    ST.lens_id_product = 8;                         /* the 0x07 before the name (0x3F): not an identity change */
    step();
    WIRE(":GP", "4E20#");
    snprintf(ST.lens_name, sizeof ST.lens_name, "SAMYANG AF 135mm F1.8");
    state(SESSION_RESTORING);
    ST.focus_position = 15000;                      /* published, but not valid outside READY */
    step();
    WIRE(":GP", "4E20#");
    state(SESSION_FAULT);
    step();
    WIRE(":GP", "4E20#");
    state(SESSION_OFF);                             /* forgotten in OFF */
    ST.lens_id_product = 0;
    ST.lens_name[0] = 0;
    step();
    WIRE(":GP", "0000#");
    state(SESSION_POWERING);
    step();
    WIRE(":GP", "0000#");
    fresh();
    state(SESSION_HOMING);
    step();
    WIRE(":GP", "0000#");                           /* never a position: 0000# */
    ready135();
    ST.position_valid = false;                      /* READY, no 0x06: as outside READY, the kept position (t_no_position) */
    ST.focus_position = 0;
    WIRE(":GP", "4E20#");

    printf("  :GP#: the position forgotten when the identity changes (the model code, then the name)\n");
    ready135();
    state(SESSION_IDENTIFYING);
    ST.position_valid = false;
    ST.lens_id_product = 0x2061;                    /* another model code, the name not read yet */
    ST.lens_name[0] = 0;
    step();
    WIRE(":GP", "0000#");
    ready135();
    state(SESSION_IDENTIFYING);
    ST.position_valid = false;
    snprintf(ST.lens_name, sizeof ST.lens_name, "SAMYANG AF 24mm F1.8");   /* another name, the same model code */
    step();
    WIRE(":GP", "0000#");
    ready135();
    state(SESSION_IDENTIFYING);
    ST.position_valid = false;
    ST.lens_id_product = 0;                         /* the identity not published yet: not a change */
    ST.lens_name[0] = 0;
    step();
    WIRE(":GP", "4E20#");
    ready135();
    ST.focus_position = 21000;
    step();
    state(SESSION_RECOVERING);                      /* the last position published valid, not the first */
    ST.position_valid = false;
    step();
    WIRE(":GP", "5208#");

    printf("  :SN, :GN#: without :SN, the position (host_moonlite.c:36); the target lives as long as the board\n");
    ready135();
    n0 = n_cmds;
    WIRE(":GN", "4E20#");
    state(SESSION_HOMING);
    ST.position_valid = false;
    step();
    WIRE(":GN", "4E20#");                           /* outside READY: the kept position */
    WIRE(":SN3E80", "");
    WIRE(":GN", "3E80#");
    WIRE(":SN 1a2B", "");                           /* a blank, case-insensitive hexadecimal */
    WIRE(":GN", "1A2B#");
    WIRE(":SNFFFF", "");
    WIRE(":GN", "FFFF#");
    WIRE(":SN0", "");
    WIRE(":GN", "0000#");
    WIRE(":SN4000", "");
    for (const char *const *m = (const char *const[]){":SN", ":SN ", ":SN10000", ":SNxyz", ":SN12 ", ":SN12G", NULL}; *m; m++) {
        WIRE(*m, "");
        WIRE(":GN", "4000#");                       /* unreadable or beyond FFFF: ignored, the target stays */
    }
    state(SESSION_OFF);                             /* the target survives OFF and the identity change */
    ST.lens_id_product = 0x2061;
    step();
    WIRE(":GN", "4000#");
    CHECK(n_cmds == n0, ":SN, :GN#: nothing deposited (%zu)", n_cmds - n0);

    printf("  :FG#: CMD_FOCUS_GOTO to the target, the session's admission; no reply, refused or not\n");
    ready135();
    n0 = n_cmds;
    WIRE(":FG", "");
    CHECK(n_cmds == n0, ":FG# without :SN: nothing deposited (host_moonlite.c:51)");
    WIRE(":SN4000", "");
    n0 = n_cmds;
    WIRE(":FG", "");
    CHECK(deposited(n0, CMD_FOCUS_GOTO, 0x4000), ":FG#: CMD_FOCUS_GOTO 16384");
    RULE = E_BUSY;
    n0 = n_cmds;
    WIRE(":FG", "");
    CHECK(deposited(n0, CMD_FOCUS_GOTO, 0x4000), ":FG# refused (E_BUSY): deposited, no reply");
    RULE = E_LIMIT;
    WIRE(":FG", "");
    state(SESSION_OFF);
    RULE = E_BUSY;                                  /* the session refuses outside READY */
    n0 = n_cmds;
    WIRE(":FG", "");
    CHECK(deposited(n0, CMD_FOCUS_GOTO, 0x4000), ":FG# in OFF: the session judges, no reply");

    printf("  :FQ#: CMD_FOCUS_STOP, like q, without reply; refused during a homing, still without reply\n");
    ready135();
    n0 = n_cmds;
    WIRE(":FQ", "");
    CHECK(deposited(n0, CMD_FOCUS_STOP, 0), ":FQ#: CMD_FOCUS_STOP");
    state(SESSION_HOMING);
    RULE = E_BUSY;
    n0 = n_cmds;
    WIRE(":FQ", "");
    CHECK(deposited(n0, CMD_FOCUS_STOP, 0), ":FQ# during a homing: deposited, refused, no reply");

    printf("  :GI#: like e, 01# / 00#\n");
    ready135();
    WIRE(":GI", "00#");
    ST.motion_state = MOTION_MOVING; ST.moving = true;
    WIRE(":GI", "01#");
    ST.motion_state = MOTION_ARRIVED; ST.moving = false;
    WIRE(":GI", "00#");
    state(SESSION_HOMING);                          /* e: y in the sequence states */
    WIRE(":GI", "01#");
    state(SESSION_FAULT);
    WIRE(":GI", "00#");
    state(SESSION_OFF);
    WIRE(":GI", "00#");

    printf("  a Moonlite line does not change the next one: the letter keeps its \\n\n");
    ready135();
    WIRE(":GP", "4E20#");
    WIRE("v", V "\n");
    WIRE(":SN4000", "");
    WIRE("f", "20000\n");
    WIRE(":GV", "10");
    WIRE("LOG OFF", "ok log=0 all=0\n");
    WIRE("  :GP", "4E20#");                         /* leading blanks skipped, as for a letter */
}

/* READY without a valid position: the session enters it without any 0x06 (the deadline of the mark read), or stays
 * in it when the 0x06 stream stops; it then publishes position_valid false and focus_position 0. `f`, a frozen
 * Pinefeat letter: `er link pos` (11 characters; not `nc`, `er busy boot`, `er fault`, false in READY). `:GP#` and
 * `:GN#` without `:SN`, the frozen Moonlite fallback with no error form: exactly as outside READY, the last kept
 * position (published valid), otherwise `0000#` (PROTOCOL.md § 2, line `f`; § 4). */
static void t_no_position(void)
{
    size_t n0;
    printf("READY without a valid position: f -> er link pos; :GP# and :GN# without :SN, the position kept, otherwise 0000#\n");
    ready135();                                     /* 20000 published valid, kept */
    ST.position_valid = false;
    ST.focus_position = 0;
    step();
    n0 = n_cmds;
    ASK("f", "er link pos");
    WIRE(":GP", "4E20#");
    WIRE(":GN", "4E20#");
    fresh();                                        /* no position kept */
    state(SESSION_READY);
    step();
    ASK("f", "er link pos");
    WIRE(":GP", "0000#");
    WIRE(":GN", "0000#");
    CHECK(n_cmds == n0, "nothing deposited (%zu)", n_cmds - n0);
    ST.position_valid = true;                       /* the 0x06 back */
    ST.focus_position = 16384;
    step();
    ASK("f", "16384");
    WIRE(":GP", "4000#");
}

/* ─────────────────────────── the board sensor: `z`, `:GT#`, `* sht40` ─────────────────────────── */

/* The journal's clock during t_sensor (bsk_journal_init): the instant of the `* sht40` lines. */
static uint64_t NOW_US;
static uint64_t now_clock(void) { return NOW_US; }

/* The next journal line, without its line ending; "" if there are no more. */
static const char *jnext(void)
{
    static char b[640];
    uint32_t g;
    size_t n = bsk_journal_take(b, sizeof b - 1, &g);
    b[n] = 0;
    return b;
}

#define JNEXT(want) do { const char *l_ = jnext(); CHECK(!strcmp(l_, want), "log: '%s', expected '%s'", l_, want); } while (0)

/* PROTOCOL.md § 2 (`z`), § 4 (`:GT#`), § 3 (`* sht40`): an unknown measurement is never a number, except the 0000# of
 * `:GT#`, which Moonlite imposes, having no form for unknown. The half-degrees of `:GT#` are those of libindi's
 * moonlite driver (int16_t read in hexadecimal, divided by 2), rounded to nearest, computed by hand. The
 * condensation threshold of `z` (the dew point, positive or zero, or the frost point, negative; `-` undefined): the
 * expected values are computed separately, without the tested code, from the formulas of the WMO
 * CIMO guide (WMO-No. 8, part I, chapter 4, annex 4.B), L = ln(U/100) + 17.62 t/(243.12 + t),
 * t_d = 243.12 L/(17.62 - L), t_f = 272.62 L/(22.46 - L), rounded to the hundredth; the value before rounding is
 * noted when it decides. */
static void t_sensor(void)
{
    static const bsk_sensor_st_t UNKNOWN[] = {BSK_SENSOR_NONE, BSK_SENSOR_NACK, BSK_SENSOR_CRC, BSK_SENSOR_BUS, BSK_SENSOR_STALE};
    static const uint8_t STATES[] = {SESSION_OFF, SESSION_POWERING, SESSION_RECOVERING, SESSION_FAULT};
    char t_none[BSK_HOST_REPLY_MAX];
    size_t n0;
    printf("the sensor: z (°C %%RH threshold, or -), :GT# (half degrees, 0000# unknown), in any state; * sht40; t unchanged\n");
    ready135();
    n0 = n_cmds;
    ASK("z", "-");                                  /* no reading yet */
    WIRE(":GT", "0000#");
    snprintf(t_none, sizeof t_none, "%s", ask("t"));
    SENSOR = (bsk_sensor_t){BSK_SENSOR_OK, 2137, 4802};
    ASK("z", "21.37 48.02 9.91");                   /* dew: 9.90997, rounded, not truncated */
    WIRE(":GT", "002B#");                           /* 21.37 °C: 42.74 half-degrees -> 43 */
    CHECK(!strcmp(ask("t"), t_none), "t says nothing about the sensor: '%s'", R);
    SENSOR = (bsk_sensor_t){BSK_SENSOR_OK, -2312, 381};
    ASK("z", "-23.12 3.81 -50.60");                /* frost */
    WIRE(":GT", "FFD2#");                           /* -23.12 °C: -46.24 -> -46, 0xFFD2; the driver reads -23.0 */
    SENSOR = (bsk_sensor_t){BSK_SENSOR_OK, -50, 0};
    ASK("z", "-0.50 0.00 -");                      /* U = 0: ln 0, no threshold */
    WIRE(":GT", "FFFF#");                           /* -0.50 °C: -1 */
    SENSOR = (bsk_sensor_t){BSK_SENSOR_OK, 25, 10000};
    ASK("z", "0.25 100.00 0.25");                  /* saturated above 0 °C: t_d = t */
    WIRE(":GT", "0001#");                           /* 0.25 °C: 0.5 -> 1 */
    SENSOR = (bsk_sensor_t){BSK_SENSOR_OK, 24, 1};
    ASK("z", "0.24 0.01 -");                       /* t_f -79.18, below -65 °C: outside the domain of e_i */
    WIRE(":GT", "0000#");                           /* 0.24 °C: 0.48 -> 0, which Moonlite cannot tell from unknown */
    SENSOR = (bsk_sensor_t){BSK_SENSOR_OK, -25, 999};
    ASK("z", "-0.25 9.99 -25.54");
    WIRE(":GT", "FFFF#");                           /* -0.25 °C: -0.5 -> -1 */
    SENSOR = (bsk_sensor_t){BSK_SENSOR_OK, -24, 1000};
    ASK("z", "-0.24 10.00 -25.52");
    WIRE(":GT", "0000#");                           /* -0.24 °C: -0.48 -> 0 */
    SENSOR = (bsk_sensor_t){BSK_SENSOR_OK, 13000, 5000};
    ASK("z", "130.00 50.00 -");                    /* above 60 °C: outside the domain of e_w */
    WIRE(":GT", "0104#");                           /* 130 °C, top of scale (SHT4x datasheet § 4.5): 260 */
    SENSOR = (bsk_sensor_t){BSK_SENSOR_OK, -4500, 5000};
    WIRE(":GT", "FFA6#");                           /* -45 °C, the bottom: -90, 0xFFA6 */
    ASK("z", "-45.00 50.00 -47.14");
    SENSOR = (bsk_sensor_t){BSK_SENSOR_OK, -305, 8750};
    ASK("z", "-3.05 87.50 -4.27");                  /* frost */
    SENSOR = (bsk_sensor_t){BSK_SENSOR_OK, -1000, 10000};
    ASK("z", "-10.00 100.00 -8.88");                /* saturated over water below 0 °C: frost forms above t */
    SENSOR = (bsk_sensor_t){BSK_SENSOR_OK, 1000, 4990};
    ASK("z", "10.00 49.90 0.01");                   /* on either side of 0 °C: dew 0.0133 */
    SENSOR = (bsk_sensor_t){BSK_SENSOR_OK, 1000, 4980};
    ASK("z", "10.00 49.80 -0.01");                  /* frost -0.0127 */
    SENSOR = (bsk_sensor_t){BSK_SENSOR_OK, 6000, 5000};
    ASK("z", "60.00 50.00 45.83");                  /* the top of the domain of e_w, included */
    SENSOR = (bsk_sensor_t){BSK_SENSOR_OK, 6001, 5000};
    ASK("z", "60.01 50.00 -");
    SENSOR = (bsk_sensor_t){BSK_SENSOR_OK, -4000, 284};
    ASK("z", "-40.00 2.84 -65.00");                 /* t_f -64.997: within the domain of e_i, rounded to -65.00 */
    SENSOR = (bsk_sensor_t){BSK_SENSOR_OK, -4000, 283};
    ASK("z", "-40.00 2.83 -");                      /* t_f -65.022: outside the domain, judged before rounding */
    for (size_t i = 0; i < sizeof UNKNOWN / sizeof UNKNOWN[0]; i++) {
        SENSOR = (bsk_sensor_t){UNKNOWN[i], 2137, 4802};   /* numbers the HOST layer must not read */
        ASK("z", "-");
        WIRE(":GT", "0000#");
    }
    for (size_t i = 0; i < sizeof STATES; i++) {
        fresh();
        state(STATES[i]);
        SENSOR = (bsk_sensor_t){BSK_SENSOR_OK, 2137, 4802};
        CHECK(is("z", "21.37 48.02 9.91"), "z in %s: '%s'", bsk_state_name(STATES[i]), R);
        CHECK(!strcmp(wire(":GT"), "002B#"), ":GT# in %s: '%s'", bsk_state_name(STATES[i]), W);
    }
    for (const char *const *l = (const char *const[]){"zz", "z1", "z ", "zx", NULL}; *l; l++) ASK(*l, "er nocap");
    CHECK(n_cmds == n0, "z and :GT#: nothing deposited (%zu)", n_cmds - n0);

    printf("  * sht40: at each change, known or not, with the reason; nothing without a change, nor before a successful read\n");
    bsk_journal_init(now_clock);
    fresh();
    NOW_US = 123456789;
    ASK("LOG ON", "ok log=1 all=0");
    while (*jnext()) {}
    step();
    JNEXT("");                                      /* unknown since startup: not a change */
    SENSOR = (bsk_sensor_t){BSK_SENSOR_OK, 2137, 4802};
    step();
    JNEXT("* sht40 123456 ok");
    step();
    SENSOR.t_c = 2140;                              /* another value, still known */
    step();
    JNEXT("");
    SENSOR = (bsk_sensor_t){BSK_SENSOR_NACK, 0, 0};
    step();
    JNEXT("* sht40 123456 lost why=nack");
    SENSOR.st = BSK_SENSOR_CRC;                     /* still unknown, for another reason */
    step();
    JNEXT("");
    SENSOR = (bsk_sensor_t){BSK_SENSOR_OK, 2137, 4802};
    step();
    SENSOR.st = BSK_SENSOR_CRC;
    step();
    SENSOR.st = BSK_SENSOR_OK;
    step();
    SENSOR.st = BSK_SENSOR_BUS;
    step();
    SENSOR.st = BSK_SENSOR_OK;
    NOW_US = 130000000;
    step();
    SENSOR.st = BSK_SENSOR_STALE;
    step();
    JNEXT("* sht40 123456 ok");
    JNEXT("* sht40 123456 lost why=crc");
    JNEXT("* sht40 123456 ok");
    JNEXT("* sht40 123456 lost why=bus");
    JNEXT("* sht40 130000 ok");
    JNEXT("* sht40 130000 lost why=stale");
    JNEXT("");
    bsk_journal_init(NULL);
}

/* ─────────────────────────── CAPTURE (PROTOCOL.md § 3) ─────────────────────────── */

/* The board's reader, a slow one: a pipe of PIPE bytes between the board and it. At each write the board attempts,
 * it first reads at most PACE bytes from the pipe (less than a line); one time in three, the write takes nothing
 * (its deadline); otherwise it takes what fits in the pipe, part of what it is given if there is not room enough.
 * What it has read, in `got`. */
#define PIPE 48u
#define PACE 7u
typedef struct {
    char     pipe[PIPE];
    size_t   pend;
    char     got[4096];
    size_t   n_got;
    unsigned calls, none, partial;
} reader_t;

static void reader_take(reader_t *r, size_t k)
{
    if (k > r->pend) k = r->pend;
    if (r->n_got + k <= sizeof r->got) memcpy(r->got + r->n_got, r->pipe, k);
    r->n_got += k;
    memmove(r->pipe, r->pipe + k, r->pend - k);
    r->pend -= k;
}

static size_t slow_write(const char *b, size_t n, void *ctx)
{
    reader_t *r = ctx;
    reader_take(r, PACE);
    if (++r->calls % 3 == 0 || r->pend == PIPE) {
        r->none++;
        return 0;
    }
    if (n > PIPE - r->pend) {
        n = PIPE - r->pend;
        r->partial++;
    }
    memcpy(r->pipe + r->pend, b, n);
    r->pend += n;
    return n;
}

/* The dump of the reply `head` to a slow reader, read to the end; true if it read exactly `want`. */
static bool dumped(bool nl, const char *head, const char *want, reader_t *r)
{
    memset(r, 0, sizeof *r);
    bsk_host_dump(nl, head, slow_write, r);
    reader_take(r, PIPE);
    if (r->n_got != strlen(want) || r->n_got > sizeof r->got || memcmp(r->got, want, r->n_got)) {
        printf("    read (%zu bytes): '%.*s'\n", r->n_got, (int)(r->n_got < sizeof r->got ? r->n_got : sizeof r->got), r->got);
        return false;
    }
    return true;
}

/* `CAPTURE DUMP`: BSK_HOST_DUMP and its header line. */
static bool dump_head(const char *want)
{
    const char *tail = bsk_host_line("CAPTURE DUMP", R, sizeof R);
    return tail == BSK_HOST_DUMP && !strcmp(R, want);
}

/* CAPTURE: the replies and the refusals written by hand (PROTOCOL.md § 3), in every state, without depositing
 * anything or turning the journal on; the whole dump, byte for byte, for a slow reader; its start and its end
 * recognizable: the header line, then as many `* ` lines as it announces, then the end line. The `* sht40` lines
 * are the ones HOST writes (bsk_host_observe); `* resend 5000 msg=07 n=2 why=timeout` is 36 characters and, with its
 * line ending, 37 bytes: six fit exactly in 222. */
static void t_capture(void)
{
    static char buf[222];
    static const char want2[] = "ok capture lines=2 bytes=42 full=0\n* sht40 5000 ok\n* sht40 5000 lost why=crc\n"
                                "capture end lines=2\n";
    reader_t rd;
    size_t n0, k = 0, lines = 0;
    uint32_t g;
    char jb[400];
    printf("CAPTURE START|STOP|DUMP: the replies, the refusals, in any state, nothing deposited; the whole dump for a "
           "slow reader\n");
    ready135();
    NOW_US = 5000 * 1000;
    bsk_journal_init(now_clock);
    bsk_journal_capture_init(buf, sizeof buf);
    n0 = n_cmds;
    ASK("CAPTURE DUMP", "er range empty");           /* nothing recorded since the board started */
    ASK("CAPTURE STOP", "er range empty");
    ASK("CAPTURE", "er range CAPTURE START|STOP|DUMP");
    ASK("CAPTURE GO", "er range CAPTURE START|STOP|DUMP");
    ASK("CAPTURE START NOW", "er range CAPTURE START|STOP|DUMP");
    ASK("CAPTUREX", "er nocap");
    ASK("CAPTURE start", "ok size=222");             /* the word case-insensitive; the buffer capacity, in bytes */
    ASK("CAPTURE START", "er busy capture");
    ASK("CAPTURE DUMP", "er busy capture");
    SENSOR = (bsk_sensor_t){BSK_SENSOR_OK, 2137, 4802};
    bsk_host_observe();
    SENSOR = (bsk_sensor_t){.st = BSK_SENSOR_CRC};
    bsk_host_observe();
    ASK("CAPTURE  STOP ", "ok lines=2 bytes=42");
    ASK("CAPTURE STOP", "er range stopped");
    CHECK(!bsk_journal_on() && bsk_journal_take(jb, sizeof jb, &g) == 0, "the log stays off: nothing for the USB");
    CHECK(dump_head("ok capture lines=2 bytes=42 full=0"), "CAPTURE DUMP: BSK_HOST_DUMP, '%s'", R);
    CHECK(dumped(false, R, want2, &rd) && rd.none > 0 && rd.partial > 0,
          "the whole dump, at the pace of a slow reader (%u writes, %u with nothing taken, %u partly)", rd.calls,
          rd.none, rd.partial);
    CHECK(dump_head("ok capture lines=2 bytes=42 full=0") && dumped(true, R, "\n" "ok capture lines=2 bytes=42 full=0\n"
                                                                              "* sht40 5000 ok\n* sht40 5000 lost why=crc\n"
                                                                              "capture end lines=2\n", &rd),
          "dumped again, the line cut before finished first");

    ASK("CAPTURE START", "ok size=222");             /* the previous recording forgotten */
    for (int i = 0; i < 7; i++) bsk_journal_resend(0x07, 2, E_TIMEOUT);
    ASK("CAPTURE STOP", "er range full");            /* the seventh did not fit: stopped by itself */
    CHECK(dump_head("ok capture lines=6 bytes=222 full=1"), "full: '%s'", R);
    {
        static char want6[400];
        snprintf(want6, sizeof want6, "ok capture lines=6 bytes=222 full=1\n%s%s%s%s%s%scapture end lines=6\n",
                 "* resend 5000 msg=07 n=2 why=timeout\n", "* resend 5000 msg=07 n=2 why=timeout\n",
                 "* resend 5000 msg=07 n=2 why=timeout\n", "* resend 5000 msg=07 n=2 why=timeout\n",
                 "* resend 5000 msg=07 n=2 why=timeout\n", "* resend 5000 msg=07 n=2 why=timeout\n");
        CHECK(dumped(false, R, want6, &rd), "the six lines, and the end that restates their count");
    }
    /* the serial stream: the header line, the announced lines, all `* `, the end line */
    for (size_t i = 0, b = 0; i < rd.n_got && i < sizeof rd.got; i++) {
        if (rd.got[i] != '\n') continue;
        if (k == 0) CHECK(!strncmp(rd.got, "ok capture lines=6 ", 19), "the head first");
        else if (k <= 6) lines += !strncmp(rd.got + b, "* ", 2);
        else CHECK(i - b == 19 && !strncmp(rd.got + b, "capture end lines=6", 19), "then the end");
        k++;
        b = i + 1;
    }
    CHECK(k == 8 && lines == 6, "eight lines: the head, six `* ` lines, the end (%zu, %zu)", k, lines);

    state(SESSION_OFF);                              /* without a lens, nor in FAULT: served likewise */
    ASK("CAPTURE START", "ok size=222");
    state(SESSION_FAULT);
    ASK("CAPTURE STOP", "ok lines=0 bytes=0");
    CHECK(dump_head("ok capture lines=0 bytes=0 full=0") && dumped(false, R, "ok capture lines=0 bytes=0 full=0\n"
                                                                             "capture end lines=0\n", &rd),
          "an empty recording: the head and the end");
    CHECK(n_cmds == n0, "CAPTURE: nothing deposited (%zu)", n_cmds - n0);
    CHECK(!bsk_journal_on(), "the log stays off");
    bsk_journal_init(NULL);
}

/* ─────────────────────────── the page (expectFor of the bench page) ─────────────────────────── */

typedef struct { char key[8]; char re[160]; } pat_t;
static pat_t PAT[32];
static size_t n_pat;
static char PAT_UPPER[160], PAT_MULTI[160];

/* The line's JavaScript pattern `/…/`, as a POSIX extended expression: \d -> [0-9], or 0-9 inside a set `[…]`
 * (`[\d.]` of the patterns of `a` and `o`), \/ -> /; \b and the rest are understood by regcomp (glibc). */
static bool js_re(const char *line, char *out, size_t cap)
{
    const char *p = strstr(line, "return /"), *e = p ? strstr(p + 8, "/;") : NULL;
    size_t k = 0;
    bool set = false;                                /* inside a set […] */
    if (!e) return false;
    for (p += 8; p < e && k + 6 < cap; p++) {
        if (p[0] == '\\' && p[1] == 'd') { k += (size_t)snprintf(out + k, cap - k, set ? "0-9" : "[0-9]"); p++; }
        else if (p[0] == '\\' && p[1] == '/') { out[k++] = '/'; p++; }
        else if (p[0] == '\\' && p[1]) { out[k++] = *p++; out[k++] = *p; }
        else {
            if (*p == '[') set = true;
            else if (*p == ']') set = false;
            out[k++] = *p;
        }
    }
    out[k] = 0;
    return p == e;
}

static bool load_page(const char *path)
{
    char buf[4096];
    FILE *f;
    bool in = false, single = false;
    f = fopen(path, "r");
    if (!f) return false;
    while (fgets(buf, sizeof buf, f)) {
        char *s = buf + strspn(buf, " ");
        if (!in) { in = strstr(buf, "function expectFor(cmd){") != NULL; continue; }
        if (!strncmp(buf, "}", 1)) break;
        if (strstr(s, "cmd.length===1")) single = true;
        else if (single && !strncmp(s, "}", 1)) single = false;
        else if (strstr(s, "if(/^[A-Z]/.test(cmd)) return /")) js_re(s, PAT_UPPER, sizeof PAT_UPPER);
        else if (single && !strncmp(s, "if(c==='", 8) && n_pat < sizeof PAT / sizeof PAT[0]) {
            snprintf(PAT[n_pat].key, sizeof PAT[n_pat].key, "%c", s[8]);
            if (js_re(s, PAT[n_pat].re, sizeof PAT[n_pat].re)) n_pat++;
        } else if (!single && !strncmp(s, "return /", 8)) js_re(s, PAT_MULTI, sizeof PAT_MULTI);
    }
    fclose(f);
    return n_pat > 0 && PAT_UPPER[0] && PAT_MULTI[0];
}

/* The pattern the page applies to the reply to `cmd` (expectFor); NULL: anything goes. */
static const char *expect_for(const char *cmd)
{
    if (cmd[0] == ':') return NULL;
    if (cmd[0] >= 'A' && cmd[0] <= 'Z') return PAT_UPPER;
    if (strlen(cmd) == 1) {
        for (size_t i = 0; i < n_pat; i++)
            if (PAT[i].key[0] == cmd[0]) return PAT[i].re;
        return NULL;
    }
    return PAT_MULTI;
}

static bool matches(const char *re, const char *s)
{
    regex_t r;
    int ok;
    if (regcomp(&r, re, REG_EXTENDED | REG_NOSUB)) return false;
    ok = regexec(&r, s, 0, NULL, 0) == 0;
    regfree(&r);
    return ok;
}

/* The whole page, which t_page reads once: what it sends is searched for across lines. */
static char PAGE_TEXT[1 << 18];

static bool read_page(const char *path)
{
    FILE *f = fopen(path, "r");
    size_t n = f ? fread(PAGE_TEXT, 1, sizeof PAGE_TEXT - 1, f) : 0;
    if (f) fclose(f);
    PAGE_TEXT[n] = 0;
    return n > 0 && n < sizeof PAGE_TEXT - 1;
}

/* The lines the page sends, each once, in the order of the page. */
static char SENDS[48][24];
static size_t n_sends;

static void add_send(const char *line)
{
    for (size_t i = 0; i < n_sends; i++)
        if (!strcmp(SENDS[i], line)) return;
    CHECK(n_sends < sizeof SENDS / sizeof SENDS[0], "the page sends more lines than the test holds");
    if (n_sends < sizeof SENDS / sizeof SENDS[0]) snprintf(SENDS[n_sends++], sizeof SENDS[0], "%s", line);
}

/* The string that opens a call to ask, move or send is a line the page sends. `'f'+t` and `'a'+f` end in a value known
 * at run time, which the test gives: `f20000`, `a5.6`; a concatenation it has no value for fails here. Any other
 * argument fails too, or a line written in a form the extraction does not read would go unplayed and the test stay
 * green; the exceptions open no line: the three functions passing on `cmd`, and `ask(c)`, the page's command line,
 * which sends what the user types. */
static void load_sends(void)
{
    static const char *const CALL[] = {"ask(", "move(", "send("};
    static const char *const FORWARD[] = {"cmd,", "cmd)", "job.cmd,", "c)"};
    for (const char *p = PAGE_TEXT; *p; p++) {
        for (size_t c = 0; c < sizeof CALL / sizeof CALL[0]; c++) {
            size_t n = strlen(CALL[c]);
            const char *q = p + n, *e;
            char line[sizeof SENDS[0]];
            bool forward = false;
            if (strncmp(p, CALL[c], n)) continue;
            if (p > PAGE_TEXT && (isalnum((unsigned char)p[-1]) || p[-1] == '_' || p[-1] == '.')) continue;
            if (*q != '\'') {
                for (size_t k = 0; k < sizeof FORWARD / sizeof FORWARD[0]; k++)
                    forward = forward || !strncmp(q, FORWARD[k], strlen(FORWARD[k]));
                CHECK(forward, "the page calls %s%.20s: an argument the test does not read", CALL[c], q);
                continue;
            }
            q++;
            e = strchr(q, '\'');
            if (!e || (size_t)(e - q) >= sizeof line) {
                CHECK(false, "the page sends '%.20s': a line the test does not hold", q);
                continue;
            }
            memcpy(line, q, (size_t)(e - q));
            line[e - q] = 0;
            if (e[1] != '+') add_send(line);
            else if (!strcmp(line, "f")) add_send("f20000");
            else if (!strcmp(line, "a")) add_send("a5.6");
            else CHECK(false, "the page sends '%s' followed by a value the test does not know", line);
        }
    }
}

/* A line of the page. The reply to `CAPTURE DUMP` is the head of the dump, which bsk_host_dump follows instead of `\n`
 * (t_capture); the head is what the page applies its pattern to. */
static void page_ask(const char *line)
{
    if (!strcmp(line, "CAPTURE DUMP")) replied = bsk_host_line(line, R, sizeof R) != NULL;
    else ask(line);
}

static void page_state(const char *name)
{
    for (size_t i = 0; i < n_sends; i++) {
        const char *re = expect_for(SENDS[i]);
        bsk_status_t keep = ST;
        page_ask(SENDS[i]);
        CHECK(replied && (!re || matches(re, R)), "%s: '%s' -> '%s', pattern of the page %s", name, SENDS[i], R, re ? re : "(none)");
        ST = keep;                                   /* a command of the page does not change the scripted state */
    }
}

/* `g`, in one of its replies, satisfies the pattern of the page. */
static void page_g(const char *want)
{
    const char *re = expect_for("g");
    ASK("g", want);
    CHECK(re && matches(re, R), "g: '%s', pattern of the page %s", R, re ? re : "(none)");
}

/* FSTOPS of the page, the stops of its slider, against the name column of SESSION's scale, f/ x10. Both are read: a stop
 * changed in the firmware or in the page alone fails here. t_thirds of test_session_script holds that column against
 * a hand-written list. */
#define STOP_X10(code, fnum) fnum,
static void page_stops(void)
{
    static const uint16_t want[] = {BSK_APERTURE_THIRDS(STOP_X10)};
    const size_t n = sizeof want / sizeof want[0];
    const char *p = strstr(PAGE_TEXT, "const FSTOPS=[");
    size_t k = 0;
    bool same = p != NULL;
    CHECK(p != NULL, "FSTOPS found in the page");
    if (!p) return;
    for (p += strlen("const FSTOPS=["); *p && *p != ']'; k++) {
        char *e;
        double f = strtod(p, &e);
        if (e == p) break;
        same = same && k < n && (uint16_t)(f * 10 + 0.5) == want[k];
        p = *e == ',' ? e + 1 : e;
    }
    CHECK(same && k == n && *p == ']', "FSTOPS: %zu stops read, %zu in BSK_APERTURE_THIRDS, the same, in the same order", k, n);
}

/* LENS_NAMES of the page against T[] of lens_names.c, read through lens_name_lookup: gen_lens_names.py writes both, and
 * an edit or an interrupted generation changes one alone. The page's strings carry the escapes of the generator,
 * \\ and \". Each entry of the page is the firmware's; the count over every code gives the other direction. */
static void page_names(void)
{
    const char *p = strstr(PAGE_TEXT, "const LENS_NAMES={");
    size_t n = 0, known = 0;
    CHECK(p != NULL, "LENS_NAMES found in the page");
    if (!p) return;
    for (p += strlen("const LENS_NAMES={"); *p && *p != '}'; n++) {
        char name[128], *e;
        size_t k = 0;
        unsigned long code = strtoul(p, &e, 10);
        const char *fw;
        if (e == p || e[0] != ':' || e[1] != '"') {
            CHECK(false, "LENS_NAMES unreadable at '%.20s'", p);
            return;
        }
        for (p = e + 2; *p && *p != '"'; p++) {
            if (*p == '\\' && p[1]) p++;
            if (k + 1 < sizeof name) name[k++] = *p;
        }
        name[k] = 0;
        fw = code <= 0xFFFF ? lens_name_lookup((uint16_t)code) : NULL;
        CHECK(fw && !strcmp(fw, name), "LENS_NAMES %lu: page '%s', firmware '%s'", code, name, fw ? fw : "(none)");
        if (*p == '"') p++;
        if (*p == ',') p++;
    }
    for (uint32_t c = 0; c <= 0xFFFF; c++) known += lens_name_lookup((uint16_t)c) != NULL;
    CHECK(n > 0 && n == known, "LENS_NAMES: %zu entries, %zu codes named by the firmware", n, known);
}

/* The bench page takes a reply that fails the pattern of its expectFor for a late one and drops it
 * (5_App/emount-bench.html, expectFor): every reply to a line it sends must match, in every state. The patterns are
 * read from the page, so a format changed on one side only fails here. */
static void t_page(const char *page)
{
    /* One line of each form the page writes (ask, move, send; a whole string, a value added at run time), and the lines
     * that end a move and a recording: an extraction that stops finding them plays nothing and stays green. */
    static const char *const MUST[] = {"v", "DEBUG", "LOG ON", "f+10", "f20000", "a5.6", "g", "CAPTURE START", "CAPTURE STOP",
                                       "CAPTURE DUMP"};
    static char capture_buf[222];
    printf("the page: each reply to the lines it sends satisfies the pattern it applies to it, in each state\n");
    CHECK(load_page(page), "expectFor read in %s (%zu one-letter patterns)", page, n_pat);
    CHECK(read_page(page), "%s read whole", page);
    load_sends();
    page_stops();
    page_names();
    for (size_t k = 0; k < sizeof MUST / sizeof MUST[0]; k++) {
        bool found = false;
        for (size_t i = 0; i < n_sends; i++) found = found || !strcmp(SENDS[i], MUST[k]);
        CHECK(found, "the page sends '%s' (%zu lines read)", MUST[k], n_sends);
    }
    bsk_journal_init(now_clock);
    bsk_journal_capture_init(capture_buf, sizeof capture_buf);
    CHECK(expect_for("v") && matches(expect_for("v"), V) && matches(expect_for("v"), "1.0") && !matches(expect_for("v"), V "b")
              && !matches(expect_for("v"), "1.0.0b"),
          "v: the page pattern accepts " V " and 1.0, refuses " V "b and 1.0.0b");
    CHECK(expect_for("t") && !matches(expect_for("t"), "fw=2.0.0-dev present=1"), "t: the page pattern refuses the old t (fw=)");
    CHECK(expect_for("f") && matches(expect_for("f"), "er busy boot") && !matches(expect_for("f"), "ok"),
          "the pattern of f accepts 'er busy boot' and refuses 'ok': it is indeed applied");
    CHECK(expect_for("a") && matches(expect_for("a"), "1.8-22") && !matches(expect_for("a"), "1.8"),
          "the pattern of a, [\\d.]+-[\\d.]+, accepts '1.8-22' and refuses '1.8': \\d translated into a set");
    CHECK(expect_for("z") && !matches(expect_for("z"), "21.37 48.02"), "z: the page pattern refuses the old z, without threshold");
    {   /* the dew point, the frost point, the undefined threshold, the unknown measurement */
        static const bsk_sensor_t Z[] = {{BSK_SENSOR_OK, 2137, 4802}, {BSK_SENSOR_OK, -2312, 381}, {BSK_SENSOR_OK, -50, 0},
                                         {BSK_SENSOR_NACK, 0, 0}};
        for (size_t i = 0; i < sizeof Z / sizeof Z[0]; i++) {
            SENSOR = Z[i];
            ask("z");
            CHECK(expect_for("z") && matches(expect_for("z"), R), "z: '%s' satisfies the page pattern", R);
        }
    }
    ready135();
    ASK("v", V);
    page_state("ready");
    ready135();
    ST.position_valid = false;
    ST.motion_state = MOTION_MOVING; ST.moving = true;
    page_state("ready, without 0x06, in motion");
    ready135();
    RULE = E_BUSY;
    page_state("ready, a refused command");
    ready135();
    aperture135();
    page_state("ready, the aperture known");
    /* A line the firmware does not know gets `er nocap`, which the pattern of the upper-case lines accepts. */
    for (size_t i = 0; i < n_sends; i++) {
        bsk_status_t keep = ST;
        page_ask(SENDS[i]);
        CHECK(strcmp(R, "er nocap"), "'%s': the page sends a line HOST does not know", SENDS[i]);
        ST = keep;
    }
    fresh();
    page_state("off");
    for (size_t i = 0; i < sizeof SEQ_STATES; i++) {
        fresh();
        state(SEQ_STATES[i]);
        page_state(bsk_state_name(SEQ_STATES[i]));
    }
    fresh();
    state(SESSION_FAULT);
    ST.last_error = E_LOST;
    page_state("fault");
    /* The five replies of `g` (PROTOCOL.md § 2): a pattern that refuses one drops the real reply as a late one. */
    ready135();
    page_g("-");
    ASK("f20000", "ok");
    push(seq_of_last(), ACK_COMPLETED, E_OK); bsk_host_observe();
    page_g("ok");
    ASK("f+100", "ok");
    push(seq_of_last(), ACK_FAILED, E_STALL); bsk_host_observe();
    page_g("stall");
    ASK("f20000", "ok");
    EXTRA[0] = (bsk_ack_t){seq_of_last(), ACK_FAILED, E_ABORTED};
    n_extra = 1;
    ASK("q", "ok");
    page_g("aborted");
    ST.stop_unconfirmed = 1; bsk_host_observe();
    page_g("unconfirmed");
    bsk_journal_init(NULL);
}

int main(int argc, char **argv)
{
    if (argc != 3) {
        fprintf(stderr, "usage: test_host <bench page> <firmware CMakeLists.txt>\n");
        return 2;
    }
    duration_guard_arm();
    CHECK(load_version(argv[2]), "PROJECT_VER read in %s", argv[2]);
    printf("v: the board version, PROJECT_VER ('%s')\n", VERSION);
    t_ready_reads();
    t_ready_commands();
    t_text();
    t_refusals();
    t_unserved();
    t_aperture();
    t_aperture_names();
    t_aperture_codes();
    t_aperture_text();
    t_aperture_unknown();
    t_states();
    t_state_commands();
    t_last_op();
    t_move_rc();
    t_line_t();
    t_debug();
    t_boot();
    t_retired();
    t_ascom();
    t_led_ceiling();
    t_upper();
    t_custom();
    t_seq_wrap();
    t_mark_later();
    t_moonlite();
    t_no_position();
    t_sensor();
    t_capture();
    t_page(argv[1]);
    printf("HOST layer, scripted session: %d checks, %d failure(s)\n", checks, fails);
    return fails ? 1 : 0;
}
