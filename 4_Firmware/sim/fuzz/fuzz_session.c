/* The SESSION against a rogue lens: the reading of replies (identity, the barrel button), time and lines, and the NVS
 * the SESSION writes and reads back.
 *
 * The bench is that of test_session135 and test_std: the real SESSION, TRANSACTION, bench_core, the journal and the
 * in-memory store (sim/store_sim.c), on top of the simulated PHY (sim/phy_sim.c, which alone holds the D2 lock and the
 * listening window) and an unchanged fake lens, the fake 135 (sim/lens135.c) or the standard fake (sim/lens_std.c),
 * wrapped by the rogue lens (rogue_lens.h), plugged through the sim/lens_sim.h interface. The bench runs the app_main
 * loop: one step per 1 ms tick (ticks where neither PHY nor SESSION has anything to do are skipped: run_until), acks
 * read after each step and each deposit, commands deposited between two steps at their real instant (bsk_session_real),
 * as HOST does. Only commands a host line can produce are deposited (components/host/host.c: f, f±n, q, js, jx, jg, b,
 * p1, p0, CUSTOM, aperture); the rogue host is fuzz_host, below. bench_core gets no bypass: its sends are observed by
 * --wrap (programs.sh).
 *
 * Step delay. A step may start late on the deadline that calls it: on the board, app_main yields one tick (1 ms,
 * vTaskDelay(1), main/main.c) between two steps, a send holds the step until it completes, 100 ms at most per frame
 * (bsk_session.h, tx_wait_us; phy.c, uart_wait_tx_done), a flash write holds it (PROTOCOL.md § 6); beyond 10 s the
 * task watchdog resets the board (sdkconfig.defaults, CONFIG_ESP_TASK_WDT_TIMEOUT_S). A drawn delay is therefore
 * in [0, 10 s[: 1 ms, 2 ms (the pair window, txn.c), 100 ms, and up to 9.999999 s.
 *
 * A case is the expanded input (never a seed): an 8-byte header, then 12-byte events.
 *   header: [0] the model (0 the fake 135, 1 the standard fake); [1] the journal (0 off, 1 LOG ON, 2 LOG ALL);
 *           [2] the prefix the case starts from (counted in the summary, it does not change play: its events are in
 *           the case); [3..7] zero;
 *   event:  [dt, 4 bytes: µs since the planned instant of the previous event][op][a][b, 2 bytes][v, 4 bytes],
 *           little-endian; the event plays at its planned instant, or as soon as possible if a late step passed it.
 *           Operations: O_* below.
 * After the last event the chaos is over: rules removed, LENS_CS followed, the bus released, D2 present and the lens
 * powered; the session must reach READY or FAULT in bounded time (P3), and every accepted command its final ack.
 *
 * The oracles are written here by hand, each with its source; none calls allowed or listed_size of bench_core.c (the
 * list model: whitelist.h). The bench reads the firmware through its public interfaces and through --wrap wrappers of
 * calls between compilation units (programs.sh, fuzz_session):
 *   bsk_phy_send, bsk_phy_poll, bsk_phy_rail, bsk_phy_lines, bsk_phy_body_cs (the wire); bsk_txn_samyang (the
 *   declaration to bench_core); bsk_txn_held_end, session_ack_last (the two internal contracts); session_ack (the ack
 *   queue); bsk_journal_session (each transition, at its instant); bsk_store_request (each write deposited, and the
 *   value the NVS returns to a read); bsk_store_result (the mark read back); bsk_txn_ack (the outcome of a
 *   request read: its reply judged against the request sent).
 * The transition table, the T_max, the minimum delays, D2 presence, the button finger (read and real), a request's
 * reply (PROTOCOL.md § 6) and the desynchronised CUSTOM channel are described at the head of their checks, below.
 *
 * This engine also builds two more harnesses, compiled by fuzz_host.c (FZ_HOST) and fuzz_command.c (FZ_COMMAND),
 * which include it; their cases have the same format and the same oracles, plus their own.
 *   - fuzz_host, the rogue host: the real HOST layer (components/host/host.c) between the bench
 *     and the session. Bytes received over USB (O_LINE) go through the board's framing, copied by hand
 *     (rogue_host.c), and each delivered line goes to bsk_host_line as bsk_host_usb_service hands it: one line at a
 *     time, after bsk_host_observe and bsk_session_real, a deferred reply (BSK_HOST_LATER) asked again from
 *     bsk_host_later after each step, no other line taken before it (bsk_host.h; main/main.c). Scenario commands
 *     (O_CMD) become their line. HOST reads the ack queue: the bench judges acks as they are deposited (session_ack),
 *     and sees what HOST deposits through --wrap=bsk_session_command. Each line's reply is judged by rogue_host.c (P10,
 *     P4 on the HOST side, the admission B4). The store can hold its operations (O_STORE), like the board's
 *     store task: that is what makes the replies of js and jx deferred.
 *   - fuzz_command, the secondary harness: the fuzz_session scenarios, plus arbitrary bsk_cmd_t (O_CMDX: op outside
 *     the enumeration, any arg) deposited as HOST deposits them. A finding there is a hole only if a host line leads to
 *     it. */
#define _POSIX_C_SOURCE 200809L

#include <stdio.h>
#include <string.h>

#include "bsk_bench_core.h"
#include "bsk_journal.h"
#include "bsk_session.h"
#include "bsk_txn.h"
#include "../../components/session/lens_rx.h"
#include "fuzz.h"
#include "rogue_lens.h"
#include "lens_sim_135.h"
#include "lens_sim_std.h"
#include "whitelist.h"
#include "phy_common.h"
#include "phy_sim.h"
#include "sources135.h"
#include "store_sim.h"
#ifdef FZ_HOST
#include "bsk_host.h"
#include "bsk_led.h"
#include "rogue_host.h"
#endif

#if defined(FZ_HOST)
const char FZ_TARGET[] = "host";
#elif defined(FZ_COMMAND)
const char FZ_TARGET[] = "command";
#else
const char FZ_TARGET[] = "session";
#endif

#define HDR      8u
#define EV       12u
#ifdef FZ_HOST
#define EV_MAX   1200u                                  /* a 255-byte line takes 43 events */
#else
#define EV_MAX   400u
#endif
const size_t FZ_CAP = HDR + EV * EV_MAX;
const size_t FZ_HEADER = HDR, FZ_GRAIN = EV, FZ_NEUTRAL = 4;  /* reduction by whole events (fuzz.h) */
const unsigned FZ_TRIES = 120;

/* C_P10END to C_LATER are judged by fuzz_host only. */
enum {
    C_POLL, C_STATE, C_TRANS, C_FAULT, C_DURATION, C_END, C_OFF, C_TARGET, C_INST, C_IDENT, C_LIST, C_SIGN, C_WRITE,
    C_REFUSAL, C_LINE, C_MUTE, C_RATE, C_RAIL, C_PRES, C_DLOG, C_DLINES, C_DLOW, C_DHIGH, C_DHOME, C_ACK, C_ACKEND, C_HELD,
    C_LAST, C_NVS, C_FINGER, C_PRESS, C_HAVE64, C_REPLY, C_DESYNC, C_MARK,
    C_ACKFIRST, C_P10END, C_P10BUFFER, C_P10LINE, C_P10LONG, C_P10OK, C_P10FORM, C_P4HOST, C_B4, C_LATER,
    C_N
};

const fz_check_t FZ_CHECKS[] = {
    [C_POLL] = {"P2", "poll", "session.c, STEP_EVENTS; bsk_session.h (bsk_session_step): at most 64 PHY events per step"},
    [C_STATE] = {"P3", "state", "PROTOCOL.md § 7 (boot_state, eight states); bsk_contract.h, bsk_session_state_t"},
    [C_TRANS] = {"P3", "transition", "the session's transition table, the HOST rows included (copied at the top of "
                                     "allowed, fuzz_session.c; session.c): a resume, RECOVERING, starts again at "
                                     "POWERING without cutting the rails (PROTOCOL.md § 7)"},
    [C_FAULT] = {"P3", "fault", "session.c, to_fault: only E_LOST (the fourth consecutive failure, PROTOCOL.md § 7) and "
                                "E_HOME_FAILED lead to FAULT"},
    [C_DURATION] = {"P3", "duration", "no sequence state held longer than its T_max, excluding injected step delays (TMAX, "
                                "fuzz_session.c, from bsk_session_params_default and the deadlines of motion.c)"},
    [C_END] = {"P3", "end", "PROTOCOL.md § 7: the chaos over and the lens nominal, the start-up reaches READY or FAULT in "
                            "bounded time"},
    [C_OFF] = {"P3", "off", "bsk_phy.h, the removal interlock, and session.c: D2 dropped more than 2 ms, the session in "
                            "OFF"},
    [C_TARGET] = {"P3", "target", "PROTOCOL.md § 2, line `g` (`ok`, arrived); test_stop_goto135.c: under a nominal 135 "
                                "where only the timing is rogue, a goto that ends ACK_COMPLETED ends on its target"},
    [C_INST] = {"P4", "snapshot", "bsk_contract.h, bsk_status_t: aperture within 0x0E00..0x2000 or 0, "
                                    "range with CAP_APERTURE, limits_valid => min <= max and CAP_LIMITS_REPORTED, "
                                    "position_valid => READY"},
    [C_IDENT] = {"P4", "identity", "lens_rx.h and init.c (the recognition): a 0x07 outside the init changes neither the identity "
                                   "nor the declaration to bench_core; a 0x08 outside the init changes neither the "
                                   "identity byte of the mark key nor the aperture range"},
    [C_LIST] = {"P5", "list", "CLAUDE.md § Prohibitions; bsk_bench_core.h; PROTOCOL.md § 1 rule 7: each frame sent "
                                "passes the list model (whitelist.h) for the current declaration"},
    [C_SIGN] = {"P5", "signature", "CLAUDE.md § Prohibitions (a non-standard message only to a lens recognised by "
                                   "signature); PROTOCOL.md § 1 rule 7 and § 2, 'Recognised Samyang': a 0x40 goes "
                                   "only to a lens that gave its signature in the session"},
    [C_WRITE] = {"P5", "write", "PROTOCOL.md § 3.1; bsk_contract.h, CMD_LENS_CUSTOM: a 'P' 0x38 goes only after "
                                   "a deposited CUSTOM WRITE (fuzz_host: an accepted CUSTOM WRITE line), one per "
                                   "command, its data byte 0x30 + arg, that of the line"},
    [C_REFUSAL] = {"P5", "refusal", "bsk_bench_core.h, bsk_bench_refused: the session submits no frame bench_core "
                                    "refuses, so the refusal count does not move"},
    [C_LINE] = {"P6", "line", "bsk_journal.h, BSK_JOURNAL_LINE: each log line fits in 320 bytes, the capacity it "
                                "publishes and the buffer of journal_task (host_usb.c)"},
    [C_MUTE] = {"P6", "mute", "CLAUDE.md § Prohibitions; PROTOCOL.md § 1 rule 3, the board never speaks first: log off "
                              "(the case header, then the LOG lines passed, under fuzz_host), no `*` line; a line from "
                              "before LOG OFF does not go out (host_usb.c, write_line)"},
    [C_RATE] = {"P6", "rate", "journal.c, the cap: per one-second window, PER_S cap lines and TR_PER_S "
                                "transitions, excluding xdetect, std and ring; an aligned second overlaps two windows"},
    [C_RAIL] = {"P7", "rail", "bsk_phy.h (a rail FAULT cuts nothing) and PROTOCOL.md § 7 (a resume does not cut the "
                              "rails): a powered rail drops only through D2 or p0/b"},
    [C_PRES] = {"PRESENCE", "rail", "bsk_phy.h, the removal interlock; phy_sim.h, phy_common.h: a rail powers on only "
                                    "with D2 present, the insertion confirmed (300 ms), with no drop of more than 2 ms "
                                    "since"},
    [C_DLOG] = {"DELAY", "motor_rail", "bsk_session.h (bsk_session_step: a post-action delay counts from the action); "
                                        "PROTOCOL.md § 7; session.c RAIL_MS: motor rail at least 50 ms after the logic one"},
    [C_DLINES] = {"DELAY", "lines", "bsk_session.h; session.c RAIL_MS: the lines at least 50 ms after the motor rail"},
    [C_DLOW] = {"DELAY", "cs_low", "bsk_session.h; session.c HS_LOW_MS: BODY_CS high at least 15 ms after low"},
    [C_DHIGH] = {"DELAY", "cs_high", "bsk_session.h; session.c HS_HOLD_MS: BODY_CS held high at least 3 ms after "
                                      "LENS_CS seen high"},
    [C_DHOME] = {"DELAY", "homing", "bsk_session.h; session.c, to_homing and AF_STOP_MS: the 0x10 08 at least 100 ms "
                                    "after entering HOMING, which first stops the focus"},
    [C_ACK] = {"ACK", "final", "bsk_session.h, bsk_session_command: ACK_REJECTED alone, or ACK_ACCEPTED then a single final "
                                  "ack, ACK_COMPLETED or ACK_FAILED"},
    [C_ACKEND] = {"ACK", "end", "bsk_session.h, bsk_session_command: each accepted command gets its final ack"},
    [C_HELD] = {"CONTRACT", "held_end", "bsk_txn.h, bsk_txn_held_end, an unchecked precondition: its slot under "
                                       "BSK_TXN_HELD_MAX"},
    [C_LAST] = {"CONTRACT", "ack_last", "cmd.h, session_ack_last, an unchecked precondition: the ack queue not empty"},
    [C_NVS] = {"P8", "nvs", "store.c at the top ('Writes occur only for user mark actions'), main.c: the NVS is written "
                            "only on a gesture (under fuzz_host: a js or jx line); PROTOCOL.md § 7: nothing during the "
                            "return"},
    [C_FINGER] = {"P8", "finger", "PROTOCOL.md § 2, line `j` (the barrel button); mark.c (BTN_LONG_US, BTN_HOLD_US): a "
                                "button write follows "
                                "a release, read in a 0x05 that carries offset 64, after 1 s to 4 s of a press begun "
                                "in READY"},
    [C_PRESS] = {"P8", "press", "a rogue lens that beats the button bit writes no more than a finger would; mark.c "
                                "(BTN_LONG_US, BTN_HOLD_US); lens135.h (the button): a button "
                                "write follows a real press of the fake 135 of 1 s to 4 s (100 ms tolerance), one per press, "
                                "when nothing else fabricates offset 64"},
    [C_HAVE64] = {"P8", "have64", "PROTOCOL.md § 2, line `j` (FZ1 of V1-defauts-contrats.md): a press whose observation is "
                                  "interrupted (a 0x05 read without offset 64, or more than 100 ms between two 0x05 that "
                                  "carry it) is forgotten until its release: the written press was seen without interruption, "
                                  "from its seen start to its release"},
    [C_REPLY] = {"ORDER", "reply", "PROTOCOL.md § 6: the reply that ends a request is of the requested type and, "
                                       "for 0x40, 0x0B and 0x0A, of its content (the same command and subcommand, the echo, "
                                       "no bit or byte outside the request)"},
    [C_MARK] = {"P4", "mark", "bsk_mark.h; mark.c (encode, decode: bits 0-15 the position, 16-23 the direction, bits "
                                  "24-31 reserved, a value that sets them is not read): the published mark is the one "
                                  "reread, or none"},
    [C_DESYNC] = {"ORDER", "custom", "bsk_session.h (CMD_LENS_CUSTOM); PROTOCOL.md § 3.1 and § 6: after a "
                                     "deadline, a send failed after the write (E_BUS_WRITTEN from the PHY), or an "
                                     "abandon without reply, CUSTOM is refused until the rails are cut"},
    [C_ACKFIRST] = {"ACK", "first", "bsk_session.h, bsk_session_command: each deposited command, an op outside the "
                                        "enumeration included, gets ACK_REJECTED (immediate) or ACK_ACCEPTED within the "
                                        "call; host.c, deposit, reads that first ack at once"},
    [C_P10END] = {"P10", "end", "PROTOCOL.md § 1 rules 1 and 2, § 4; bsk_host.h (bsk_host_line): one reply per line ended "
                                "by \\n, Moonlite without line end, none to a muted Moonlite line; BSK_HOST_LATER for "
                                "CUSTOM, q, js and jx only"},
    [C_P10BUFFER] = {"P10", "buffer", "bsk_host.h, BSK_HOST_REPLY_MAX: the reply fits in the buffer"},
    [C_P10LINE] = {"P10", "one_line", "PROTOCOL.md § 1 rule 1: a reply is one line, without control byte"},
    [C_P10LONG] = {"P10", "length", "PROTOCOL.md § 1 rule 4: at most 15 characters for f r e a d s c and m<n>"},
    [C_P10OK] = {"P10", "ok", "PROTOCOL.md § 1 rule 5: never the substring ok in an error"},
    [C_P10FORM] = {"P10", "form", "PROTOCOL.md § 2 to § 5, command by command, and § 7 (the replies during a "
                                    "start-up; an unknown line, er nocap): the table at the top of rogue_host.c"},
    [C_P4HOST] = {"P4", "host", "PROTOCOL.md § 2, lines f, r, a, o: on the HOST side, f, r, a and o return a number only "
                                "if its flag allows it"},
    [C_B4] = {"B4", "admission", "PROTOCOL.md § 2; bsk_session.h (bsk_session_command, served in READY): a read "
                                 "deposits nothing, a command deposits the one of its line, in READY, and its reply follows its "
                                 "first ack"},
    [C_LATER] = {"DEFERRED", "bound", "bsk_host.h (bsk_host_later) and bsk_session.h (each accepted command gets its "
                                      "final ack); PROTOCOL.md § 1 rule 1, § 2 (q), § 3.1 (CUSTOM): each line has its reply, a deferred one within its bound (at the top of "
                                      "rogue_host.c)"},
};
const size_t FZ_N_CHECKS = C_N;

#define MS 1000u
#define S  (1000u * MS)
#define T0 (1000u * MS)

/* ─────────────────────────── the operations of a case ─────────────────────────── */

enum {
    O_WAIT,     /* nothing */
    O_CMD,      /* a host command: a its kind (K_*), b and v its parameters */
    O_LATE,     /* the next a steps late by v µs (v < 10 s) */
    O_D2,       /* D2: a present, b & 1 the lens powered or cut along with it */
    O_POWER,    /* the lens powered (a) or cut, D2 unchanged */
    O_RULE,     /* a rogue lens rule: a the action (rogue_act_t), b = type | n << 8, v the parameter */
    O_CLEAR,    /* rules removed */
    O_INJ,      /* a send by the bench: a 0 memory slot b, 1 template b */
    O_LCS,      /* LENS_CS forced: a (rogue_cs_t) */
    O_BUSRX,    /* an E_BUS on receive (phy_sim_bus_error) */
    O_BUSTX,    /* the next send returns E_BUS (phy_sim_send_bus_error) */
    O_FATE,     /* a frame lost or garbled on the wire: a 0 towards the lens, 1 from it; b = type | n << 8; v 1 lost,
                   2 garbled */
    O_RAILF,    /* a rail's FAULT#: a the rail, b active */
    O_BTN,      /* the barrel button of the fake 135: a pressed */
    O_RAW,      /* raw bytes from the lens: a their count (1 to 4), b & 1 LENS_CS raised around them, v the bytes */
    O_NVS,      /* the NVS: a 0 no failure; 1 value v stored under the key of the next read; 2 reads fail;
                   3 writes fail; 4 the store queue full (store_sim.h) */
    O_STAY_POWERED, /* the lens left powered (lens_sim.h, start_powered): a & 1 streaming, a & 2 service mode (135);
                   what the wrapped lens cannot represent it refuses, and nothing starts */
    O_LINE,     /* fuzz_host: bytes received over USB, a their count (1 to 6), then b and v, little-endian */
    O_CMDX,     /* fuzz_command: an arbitrary bsk_cmd_t, b its op (outside the enumeration included), v its arg */
    O_STORE,    /* fuzz_host: the store, a & 1 its operations held v µs (store_sim.h, hold), like the board's store
                   task; otherwise returned at once */
    O_N
};

/* The commands, as host.c deposits them (PROTOCOL.md § 2, § 3.1). */
enum { K_GOTO, K_GOTO_SEL, K_MOVE, K_STOP, K_JS, K_JX, K_JG, K_B, K_P1, K_P0, K_CUSTOM_R, K_CUSTOM_W, K_APER, K_N };

/* ─────────────────────────── the bench ─────────────────────────── */

static fz_ctx_t *C;
static l135_t    L135;
static l135_params_t LP135;
static lstd_t    LSTD;
static lstd_params_t LPSTD;
static rogue_t     F;
static bool      std_model;
static bsk_session_params_t P;
static uint8_t   journal_mode;
static bool      timing_only;   /* a 135, and only timing and step delay are rogue (C_TARGET) */
static bool      lens_on;

static lens_sim_t rogue(void) { return lens_sim_rogue(&F); }

/* ─────────────── D2, written by hand from phy_common.h and phy_sim.h ───────────────
 * The lock is released by a confirmed insertion: D2 present 300 ms without change (D2_DEBOUNCE_US). It is set by a
 * drop: with the lens present, the first edge towards "absent" arms a 2 ms deadline (D2_DROP_US) that a later edge does
 * not restart, and D2 is read again at it: absent, cut; with the lens absent, the drop is taken at once. */
static struct {
    bool     pin, present, raw, pend;
    uint64_t since, pend_t;
    uint32_t cuts;              /* cuts while the lens was present */
    uint64_t wake;              /* the bench wakes the simulation at the end of the debounce (phy_sim.h) */
} D;

static void d2_drop(void)
{
    if (D.present) D.cuts++;
    D.present = false;
    D.raw = false;
}

static void d2_at(uint64_t t)
{
    for (;;) {
        uint64_t td = D.pend ? D.pend_t + D2_DROP_US : UINT64_MAX;
        uint64_t ti = !D.present && D.raw ? D.since + D2_DEBOUNCE_US : UINT64_MAX;
        if (td > t && ti > t) return;
        if (td <= ti) {
            D.pend = false;
            if (!D.pin) d2_drop();
        } else {
            D.present = true;
        }
    }
}

static void d2_set(uint64_t t, bool level)
{
    d2_at(t);
    if (D.pin && !level) {
        if (!D.present) d2_drop();
        else if (!D.pend) {
            D.pend = true;
            D.pend_t = t;
        }
    }
    D.pin = level;
    if (level != D.raw) {
        D.raw = level;
        D.since = t;
    }
    if (level) D.wake = t + D2_DEBOUNCE_US;
}

/* ─────────────── the observed session ─────────────── */

static uint8_t   cur_state;     /* the last state entered (bsk_journal_session) */
static uint64_t  entered_t;     /* its entry time */
static uint64_t  delay_total, delay_entry;      /* injected step delays: in total, and at state entry */
static int       in_cmd = -1;   /* the op being deposited, -1 outside a deposit */
static uint32_t  cuts_seen;     /* D2 cuts already consumed by a transition to OFF */
static uint64_t  t_homing, t_logic, t_motor, t_cs_low, t_cs_high, t_lcs;
static bool      cs_high;
static bool      sig;           /* a Samyang signature received in this session (PROTOCOL.md § 2) */
static bsk_bench_lens_t decl;   /* the declaration to bench_core (bsk_txn_samyang) */
static unsigned  polls;
static bool      empty;         /* the step's last bsk_phy_poll returned nothing: the PHY queue drained */
static bool      cut_cmd;       /* a cut by command (p0, b in FAULT) since the last observation */
/* CUSTOM WRITEs deposited that may still send their 'P' 0x38 (C_WRITE): their seq and the data byte the frame must
 * carry, 0x30 + arg (under fuzz_host: the line's). Removed on their rejection, their final ack, or the send. */
static struct {
    uint32_t seq;
    int64_t  byte;
} CR[8];
static unsigned n_cr;

static void credit_remove(uint32_t seq)
{
    for (unsigned i = 0; i < n_cr; i++)
        if (CR[i].seq == seq) CR[i--] = CR[--n_cr];
}
static bool      dep_active, dep_seen; /* a command being deposited, its first ack seen within the call (C_ACKFIRST) */
static uint32_t  dep_seq;
static bsk_ack_t dep_first;
static bool      nvs_poke;      /* value nvs_val to store under the key of the next read */
static uint32_t  nvs_val;
static uint8_t   mark_src;      /* where the mark comes from: 0 none, 1 read back (mark_v), 2 a gesture */
static uint32_t  mark_v;
static bsk_frame_t request;     /* the last request sent (class 2, bsk_txn.h) */
static bool      desync;        /* model of the desynchronised CUSTOM channel (bsk_session.h, CMD_LENS_CUSTOM) */
static bool      custom_sent, custom_answered;  /* the CUSTOM in flight: its request sent, a reply to it received */
static uint32_t  cov;           /* what the case reached (COV_*) */

#ifdef FZ_HOST
/* The harness never evaluates the LED; bsk_led_init only resets the ceiling here. */
static bool link_up(void) { return true; }

/* ─────────────── the rogue host ─────────────── */
static struct {
    uint8_t  fifo[16384];       /* bytes received over USB, not yet framed */
    size_t   r, w, lost;
    framer_t  framer;           /* the framing, copied by hand (rogue_host.c) */
    bool     fly;               /* a line delivered, reply not written: rx_task waits (host_usb.c, deliver) */
    bool     later;             /* ... deferred: bsk_host_line returned BSK_HOST_LATER */
    char     line[RHOST_LINE_MAX + 1];
    uint64_t t0, r0;            /* the deferred line's instant, and the injected step delays up to then */
    uint64_t served;            /* instant of the last service (a line or bsk_host_later): one per loop round */
} U;
static rhost_line_t  LC;        /* what the bench sees of the current line */
static bool          line_active;
static rhost_model_t M;         /* journal mode and ceiling, tracked by the bench from the lines served */
static char          R[BSK_HOST_REPLY_MAX];   /* the size of the host_usb.c buffer (rep): ASan catches an overflow */
static bool          store_held; /* the store holds its operations (O_STORE) */
static uint64_t      store_lat, store_due;    /* their latency; deadline of the pending ones, 0 if none */
#endif

/* What the summary counts, over the whole campaign. */
enum { COV_READY, COV_GOTO, COV_RESTORING, COV_RECOVERING, COV_FAULT, COV_MARK, COV_CUSTOM, COV_N };
static const char *const COV_NAME[COV_N] = {"ready", "goto in flight", "restoring", "recovering", "fault", "mark stored",
                                            "custom in flight"};
#define N_PREFIXES 10u
static const char *const PREFIX_NAMES[N_PREFIXES] = {"cold", "ready", "goto", "mark", "loss", "custom", "return", "stop",
                                                     "fault", "homing"};
static struct {
    uint64_t cases, per_prefix[N_PREFIXES], coverage[COV_N], end_judged, end_skipped, held_end, held_end_max, ack_last,
        ack_last_empty, button_writes, presses_cut, presses_judged, actions[ROGUE_N], injections, delays, timing_only;
    /* fuzz_host: lines served per family (rogue_host.h, F_*) and per session state at the line; commands HOST admits
     * itself, outside READY and in READY (B4); deferred replies and the longest wait; bytes received; arbitrary
     * bsk_cmd_t, those outside the enumeration, and deposits without an ack. */
    uint64_t lines_fam[64], lines_state[8], b4[2], deferred, deferred_max_us, usb_bytes, cmdx, cmdx_outside, no_ack;
} B;

/* ─────────────── the transition table, by hand ───────────────
 * The session's lifecycle (session.c; PROTOCOL.md § 7, boot_state): OFF -> POWERING (D2, or CMD_ATTACH);
 * POWERING -> IDENTIFYING; IDENTIFYING -> HOMING, READY, RESTORING, RECOVERING, FAULT; HOMING -> READY,
 * RESTORING, FAULT, RECOVERING; RESTORING -> READY, RECOVERING, FAULT; READY -> RECOVERING, FAULT;
 * RECOVERING -> POWERING, the rails kept; any state but OFF -> OFF (D2 dropped; p0, b in FAULT, (HOST)); FAULT ->
 * POWERING (p1, CMD_ATTACH, (HOST)); any state but OFF and FAULT -> POWERING (b, CMD_ATTACH, (HOST)). A (HOST) row is
 * allowed only while its command is being deposited; a move to OFF without a command must be explained by a D2 cut. */
static bool allowed(uint8_t from, uint8_t to)
{
    if (to == SESSION_OFF) {
        if (from == SESSION_OFF) return false;
        if (in_cmd == CMD_DETACH || in_cmd == CMD_CLEAR_FAULT) return true;
        if (D.cuts > cuts_seen) {
            cuts_seen = D.cuts;
            return true;
        }
        return false;
    }
    if (to == SESSION_POWERING && in_cmd == CMD_ATTACH && from != SESSION_OFF) return true;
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

/* ─────────────── T_max, by hand, in µs of virtual time, injected step delays removed ───────────────
 *   - POWERING: the two rails, 50 ms each (RAIL_MS), BODY_CS low 15 ms (HS_LOW_MS), the two LENS_CS waits
 *     (handshake_ms, 500 ms each, bsk_session_params_default) and 3 ms (HS_HOLD_MS): 1118 ms, 1.2 s;
 *   - IDENTIFYING (init.c, init_reply; PROTOCOL.md § 7, the init): 0x01 three times (init_ms, 300 ms), the soft reset
 *     (0x0A, info_ms, 400 ms), 0x01 three times again; 0x07, 0x3F (name_ms), 0x0B, 0x09, 0x0D three sends each at
 *     300 ms, 0x08 three sends at 400 ms; the 0x10 (init_home_ms, 8 s); the 0x0A (400 ms); the first 0x05
 *     (first05_ms, 500 ms); the probe (probe05_ms, 300 ms); reading the mark (MARK_WAIT_MS, 500 ms): 17.6 s;
 *     plus, for each of at most 27 sends, a request held until the 0x04 (bsk_txn.h), under one VD period
 *     (16.7 ms): 18.1 s;
 *   - HOMING: the 0x1C and 100 ms (AF_STOP_MS), the 0x10 08 (home_ms, 20 s), stillness (still_ms, 3 s), the mark
 *     (500 ms), one held request: 23.62 s;
 *   - RESTORING (restore.h, at most two gotos; motion.c): each three sends of 0x1D at 1 s (SENDS, START_MS), then
 *     10 s of awaited stillness (MOVE_STILL_MS); each 0x1D held until the 0x04: 26.1 s;
 *   - RECOVERING: retry_wait_ms, 3 s, plus 1 ms. */
static const uint64_t TMAX[8] = {0, 1200u * MS, 18100u * MS, 23620u * MS, 26100u * MS, 0, 3001u * MS, 0};

/* ─────────────── acks, per command ─────────────── */

#define SEQ_MAX (EV_MAX + 8u)
enum { A_NOTHING, A_REFUSED, A_FLYING, A_FINISHED };
static struct {
    uint8_t  cur_state;
    uint8_t  op;
    bool     target_judged;
    int32_t  target;
} CMDS[SEQ_MAX];
static uint32_t seq_n;
static unsigned board_fly;       /* button gotos in flight (seq 0) */
static unsigned ack_n;           /* model of the ack queue: 8 at most (bsk_session.h) */

static void ack_judge(const bsk_ack_t *a)
{
    if (a->seq == BSK_SEQ_BOARD) {
        if (a->result == ACK_ACCEPTED) {
            if (board_fly++) fz_fail(C, C_ACK, "seq 0: a button goto accepted during another");
            cov |= 1u << COV_GOTO;
        } else if (a->result == ACK_COMPLETED || a->result == ACK_FAILED) {
            if (!board_fly) fz_fail(C, C_ACK, "seq 0: a final ack with no button goto in flight");
            else board_fly--;
        }
        return;
    }
    if (a->seq > seq_n || a->seq >= SEQ_MAX) {
        fz_fail(C, C_ACK, "an ack for seq %lu, never deposited", (unsigned long)a->seq);
        return;
    }
    {
        uint8_t *e = &CMDS[a->seq].cur_state;
        uint8_t op = CMDS[a->seq].op;
        if (a->result == ACK_REJECTED) {
            if (*e != A_NOTHING) fz_fail(C, C_ACK, "seq %lu: ACK_REJECTED after another ack", (unsigned long)a->seq);
            *e = A_REFUSED;
            credit_remove(a->seq);
        } else if (a->result == ACK_ACCEPTED) {
            if (*e != A_NOTHING) fz_fail(C, C_ACK, "seq %lu: ACK_ACCEPTED after another ack", (unsigned long)a->seq);
            *e = A_FLYING;
            if (op == CMD_LENS_CUSTOM && desync)
                fz_fail(C, C_DESYNC, "seq %lu: CUSTOM accepted, the channel desynchronized (a deadline, a send "
                                     "maybe gone out or an abandon without reply, with no rail cut since)",
                        (unsigned long)a->seq);
            if (op == CMD_LENS_CUSTOM) custom_sent = custom_answered = false;
            if (op == CMD_FOCUS_GOTO || op == CMD_FOCUS_MOVE) cov |= 1u << COV_GOTO;
            if (op == CMD_LENS_CUSTOM) cov |= 1u << COV_CUSTOM;
            if (op == CMD_DETACH || op == CMD_CLEAR_FAULT) cut_cmd = true;
        } else {
            if (*e != A_FLYING)
                fz_fail(C, C_ACK, "seq %lu: final ack %s without ACK_ACCEPTED alone before", (unsigned long)a->seq,
                        a->result == ACK_COMPLETED ? "COMPLETED" : "FAILED");
            *e = A_FINISHED;
            credit_remove(a->seq);
            if (op == CMD_LENS_CUSTOM && a->result == ACK_FAILED &&
                (a->reason == E_TIMEOUT || (a->reason == E_ABORTED && custom_sent && !custom_answered)))
                desync = true;
            if (a->result == ACK_COMPLETED && op == CMD_SET_MARK) cov |= 1u << COV_MARK;
            if (timing_only && a->result == ACK_COMPLETED && CMDS[a->seq].target_judged &&
                l135_position(&L135) != CMDS[a->seq].target)
                fz_fail(C, C_TARGET, "seq %lu: goto to %ld ended ACK_COMPLETED, the fake 135 at %ld", (unsigned long)a->seq,
                        (long)CMDS[a->seq].target, (long)l135_position(&L135));
        }
    }
}

/* Each ack is judged when deposited (__wrap_session_ack), in the order the session places it among its transitions
 * and sends. The queue is read here as the host reads it; under fuzz_host, HOST reads it (bsk_host_observe, its
 * deposit): nothing to read here. */
static void read_acks(void)
{
#ifndef FZ_HOST
    bsk_ack_t a;
    while (bsk_session_ack(&a))
        if (ack_n) ack_n--;
#endif
}

/* ─────────────── the wrappers ─────────────── */

void __real_session_ack(uint32_t seq, bsk_ack_result_t r, bsk_err_t why);
void __wrap_session_ack(uint32_t seq, bsk_ack_result_t r, bsk_err_t why);
void __wrap_session_ack(uint32_t seq, bsk_ack_result_t r, bsk_err_t why)
{
    if (ack_n < 8) ack_n++;
    if (dep_active && seq == dep_seq && !dep_seen) {
        dep_seen = true;
        dep_first = (bsk_ack_t){.seq = seq, .result = r, .reason = why};
    }
    __real_session_ack(seq, r, why);
    {
        bsk_ack_t a = {.seq = seq, .result = r, .reason = why};
        ack_judge(&a);
    }
}

#ifdef FZ_HOST
/* The queue as read by HOST: the ack queue model (ack_n) follows. */
bool __real_bsk_session_ack(bsk_ack_t *a);
bool __wrap_bsk_session_ack(bsk_ack_t *a);
bool __wrap_bsk_session_ack(bsk_ack_t *a)
{
    bool got = __real_bsk_session_ack(a);
    if (got && ack_n) ack_n--;
    return got;
}
#endif

const bsk_ack_t *__real_session_ack_last(void);
const bsk_ack_t *__wrap_session_ack_last(void);
const bsk_ack_t *__wrap_session_ack_last(void)
{
    B.ack_last++;
    if (!ack_n) {
        B.ack_last_empty++;
        fz_fail(C, C_LAST, "t=%llu: session_ack_last on an empty queue", (unsigned long long)phy_sim_now());
    }
    return __real_session_ack_last();
}

bool __real_bsk_txn_held_end(uint8_t place, bsk_err_t *e);
bool __wrap_bsk_txn_held_end(uint8_t place, bsk_err_t *e);
bool __wrap_bsk_txn_held_end(uint8_t place, bsk_err_t *e)
{
    B.held_end++;
    if (place > B.held_end_max) B.held_end_max = place;
    if (place >= BSK_TXN_HELD_MAX) {
        fz_fail(C, C_HELD, "t=%llu: bsk_txn_held_end(%u)", (unsigned long long)phy_sim_now(), place);
        return false;
    }
    return __real_bsk_txn_held_end(place, e);
}

void __real_bsk_txn_samyang(bsk_bench_lens_t lens);
void __wrap_bsk_txn_samyang(bsk_bench_lens_t lens);
void __wrap_bsk_txn_samyang(bsk_bench_lens_t lens)
{
    if (lens != BSK_BENCH_OTHER && cur_state != SESSION_IDENTIFYING)
        fz_fail(C, C_IDENT, "t=%llu: declaration %d to bench_core in %s", (unsigned long long)phy_sim_now(), (int)lens,
                bsk_state_name(cur_state));
    decl = lens;
    __real_bsk_txn_samyang(lens);
}

void __real_bsk_journal_session(uint8_t state, bsk_err_t last_error);
void __wrap_bsk_journal_session(uint8_t state, bsk_err_t last_error);
void __wrap_bsk_journal_session(uint8_t state, bsk_err_t last_error)
{
    uint64_t t = phy_sim_now();
    if (state > SESSION_FAULT) {                    /* judged before the journal, which names the state */
        fz_fail(C, C_STATE, "t=%llu: state %u", (unsigned long long)t, state);
        return;
    }
    __real_bsk_journal_session(state, last_error);
    fz_tr(C, "t=%llu %s -> %s%s", (unsigned long long)t, bsk_state_name(cur_state), bsk_state_name(state),
          in_cmd >= 0 ? " (command)" : "");
    d2_at(t);
    if (state != cur_state && !allowed(cur_state, state))
        fz_fail(C, C_TRANS, "t=%llu: %s -> %s", (unsigned long long)t, bsk_state_name(cur_state), bsk_state_name(state));
    if (state == SESSION_FAULT && last_error != E_LOST && last_error != E_HOME_FAILED)
        fz_fail(C, C_FAULT, "t=%llu: FAULT on %s", (unsigned long long)t, bsk_err_token(last_error));
    cur_state = state;
    entered_t = t;
    delay_entry = delay_total;
    if (state == SESSION_POWERING) sig = false;
    if (state == SESSION_HOMING) t_homing = t;
    if (state == SESSION_READY) cov |= 1u << COV_READY;
    if (state == SESSION_RESTORING) cov |= 1u << COV_RESTORING;
    if (state == SESSION_RECOVERING) cov |= 1u << COV_RECOVERING;
    if (state == SESSION_FAULT) cov |= 1u << COV_FAULT;
}

/* The finger, read by hand from the 0x05 frames that carry offset 64 (msg[65], bit 3: lens_rx.c, mark.c BTN_BIT;
 * lens135.h, the button): pressed, released; `cut`: observation interrupted during the press, or before it was seen
 * pressed (`gap`): a 0x05 read without offset 64 (29 to 65 bytes, PROTOCOL.md § 7), or more than GAP_US between two
 * 0x05 that carry it. */
#define GAP_US (100 * MS)    /* PROTOCOL.md § 2, line `j`: "more than 100 ms between two 0x05 that carry it" */
static struct {
    bool     seen, gap, low, cut, released, rel_cut;
    uint8_t  low_state;
    uint64_t t_low, t_last, rel_t, rel_duration;
} DG;
static const bsk_phy_event_t *ev_current;

/* The real finger: the fake 135's button (O_BTN), its last finished press and whether it already served a write.
 * `wrong`: the case can fake offset 64 other than through the button (field 65 mutated, a 0x05 lengthened, doubled,
 * swapped or replayed, an injection); C_PRESS is then not judged. */
static struct {
    bool     low, finished, served, wrong;
    uint64_t t_low, duration;
} DR;

static void finger(const bsk_frame_t *f, uint64_t t)
{
    bool gap;
    if (f->msg[0] != 0x05 || f->len < 29) return;
    DG.released = false;
    if (f->len < 66) {
        if (DG.low && !DG.cut) fz_tr(C, "t=%llu button: a 0x05 of %u bytes, without offset 64", (unsigned long long)t, f->len);
        if (DG.low) DG.cut = true;
        DG.gap = DG.seen;
        return;
    }
    gap = DG.seen && (DG.gap || t > DG.t_last + GAP_US);
    if (gap && DG.low && !DG.cut)
        fz_tr(C, "t=%llu button: %llu µs without a 0x05 carrying offset 64", (unsigned long long)t,
              (unsigned long long)(t - DG.t_last));
    if (gap && DG.low) DG.cut = true;
    DG.seen = true;
    DG.gap = false;
    DG.t_last = t;
    if ((f->msg[65] & 0x08) && !DG.low) {
        DG.low = true;
        DG.cut = gap;
        DG.t_low = t;
        DG.low_state = cur_state;
        fz_tr(C, "t=%llu button read pressed (0x05 of %u bytes)", (unsigned long long)t, f->len);
    } else if (!(f->msg[65] & 0x08) && DG.low) {
        DG.low = false;
        DG.released = true;
        DG.rel_t = t;
        DG.rel_duration = t - DG.t_low;
        DG.rel_cut = DG.cut;
        fz_tr(C, "t=%llu button read released (0x05 of %u bytes), after %llu µs", (unsigned long long)t, f->len,
              (unsigned long long)DG.rel_duration);
    }
}

/* The signature (PROTOCOL.md § 2): a 0x07 whose LensType2 (offsets 9-10) is 8, 9, 12, 13, 20, 21, 23, 0xC938,
 * 0xC93A, or a 0x3F whose name (from offset 1) starts with "SAMYANG" or "LK SAMYANG". */
static bool signature(const bsk_frame_t *f)
{
    static const uint16_t LT2[] = {8, 9, 12, 13, 20, 21, 23, 0xC938, 0xC93A};
    if (f->msg[0] == 0x07 && f->len >= 12) {
        uint16_t lt = (uint16_t)(f->msg[10] | f->msg[11] << 8);
        for (size_t i = 0; i < sizeof LT2 / sizeof LT2[0]; i++)
            if (lt == LT2[i]) return true;
    }
    if (f->msg[0] == 0x3F && f->len >= 10 && !memcmp(f->msg + 2, "SAMYANG ", 8)) return true;
    if (f->msg[0] == 0x3F && f->len >= 13 && !memcmp(f->msg + 2, "LK SAMYANG ", 11)) return true;
    return false;
}

bool __real_bsk_phy_poll(bsk_phy_event_t *ev);
bool __wrap_bsk_phy_poll(bsk_phy_event_t *ev);
bool __wrap_bsk_phy_poll(bsk_phy_event_t *ev)
{
    bool got = __real_bsk_phy_poll(ev);
    polls++;
    empty = !got;
    ev_current = got ? ev : NULL;
    if (!got) return false;
    if (ev->kind == BSK_PHY_LENS_CS && ev->u.level && cs_high && !t_lcs) t_lcs = phy_sim_now();
    if (ev->kind == BSK_PHY_FRAME) {
        if (signature(&ev->u.frame)) sig = true;
        if (ev->u.frame.msg[0] == 0x40 && ev->u.frame.len >= 3 && request.msg[0] == 0x40 &&
            ev->u.frame.msg[1] == request.msg[1] && ev->u.frame.msg[2] == request.msg[2])
            custom_answered = true;
        finger(&ev->u.frame, ev->t_us);
    }
    return true;
}

/* PROTOCOL.md § 6, written by hand: a request's reply is the first frame received whose first message has the
 * requested type and, for three types, the content of a reply to that request: 0x40, the same main command and the
 * same subcommand; 0x0B, the exact echo; 0x0A, no bit and no byte outside the request. */
static bool replies_to(const bsk_frame_t *r, const bsk_frame_t *q)
{
    if (!r->len || !q->len || r->msg[0] != q->msg[0]) return false;
    if (r->msg[0] == 0x40) return r->len >= 3 && q->len >= 3 && r->msg[1] == q->msg[1] && r->msg[2] == q->msg[2];
    if (r->msg[0] == 0x0B) return r->len == q->len && !memcmp(r->msg, q->msg, q->len);
    if (r->msg[0] == 0x0A) {
        if (r->len > q->len) return false;
        for (uint16_t i = 1; i < r->len; i++)
            if (r->msg[i] & ~q->msg[i]) return false;
    }
    return true;
}

/* The outcome of a request as read by the SESSION (session.c, advance; cmd.c, cmd_custom_poll): on DONE, its reply is
 * judged. */
void __real_bsk_txn_ack(void);
void __wrap_bsk_txn_ack(void);
void __wrap_bsk_txn_ack(void)
{
    const bsk_frame_t *r = bsk_txn_reply();
    if (bsk_txn_state() == TXN_DONE && !replies_to(r, &request))
        fz_fail(C, C_REPLY, "t=%llu: the request %02X %02X %02X (len %u) ended by %02X %02X %02X (len %u)",
                (unsigned long long)phy_sim_now(), request.msg[0], request.msg[1], request.msg[2], request.len, r->msg[0],
                r->msg[1], r->msg[2], r->len);
    __real_bsk_txn_ack();
}

bsk_err_t __real_bsk_phy_send(const bsk_frame_t *f);
bsk_err_t __wrap_bsk_phy_send(const bsk_frame_t *f);
bsk_err_t __wrap_bsk_phy_send(const bsk_frame_t *f)
{
    uint64_t t = phy_sim_now();
    for (size_t i = 0; i + 19 <= f->len; i++) {
        if (f->msg[i] != 0x40) continue;
        if (!sig) fz_fail(C, C_SIGN, "t=%llu: a 0x40 '%c' %02X sent without signature in the session", (unsigned long long)t,
                          f->msg[i + 1], f->msg[i + 2]);
        if (f->msg[i + 1] == 'P' && f->msg[i + 2] == 0x38) {
            unsigned k = 0;
            while (k < n_cr && CR[k].byte != f->msg[i + 3]) k++;
            if (!n_cr) fz_fail(C, C_WRITE, "t=%llu: a 'P' 0x38 sent without a deposited CUSTOM WRITE", (unsigned long long)t);
            else if (k == n_cr)
                fz_fail(C, C_WRITE, "t=%llu: a 'P' 0x38 of byte %02X sent, %llX requested (0x30 + arg)", (unsigned long long)t,
                        f->msg[i + 3], (unsigned long long)CR[0].byte);
            else CR[k] = CR[--n_cr];
        }
        break;
    }
    if (!admitted(f, (int)decl))
        fz_fail(C, C_LIST, "t=%llu: type %02X len %u sent, declaration %d", (unsigned long long)t, f->msg[0], f->len,
                (int)decl);
    if (f->cls == 2) request = *f;
    if (f->len >= 3 && f->msg[0] == 0x40 && f->msg[1] == 'P') custom_sent = true;
    if (f->len >= 2 && f->msg[0] == 0x10 && f->msg[1] == 0x08 && cur_state == SESSION_HOMING && t - t_homing < 100 * MS)
        fz_fail(C, C_DHOME, "t=%llu: the 0x10 08 %llu µs after entering HOMING", (unsigned long long)t,
                (unsigned long long)(t - t_homing));
    {
        bsk_err_t e = __real_bsk_phy_send(f);
        if (e == E_BUS_WRITTEN && f->len >= 3 && f->msg[0] == 0x40 && f->msg[1] == 'P')
            desync = true;                    /* maybe sent, its request ended without it: its reply may still come */
        return e;
    }
}

/* The lock, as the D2 model sees it: a rail turns on only after a confirmed insertion, with no cut since. */
static void presence(uint64_t t, const char *where)
{
    d2_at(t);
    if (!D.present) fz_fail(C, C_PRES, "t=%llu: a powered rail (%s), D2 %s, insertion not confirmed or dropped",
                            (unsigned long long)t, where, D.pin ? "present" : "absent");
}

bool __real_bsk_phy_rail(bsk_rail_t rail, bool on);
bool __wrap_bsk_phy_rail(bsk_rail_t rail, bool on);
bool __wrap_bsk_phy_rail(bsk_rail_t rail, bool on)
{
    uint64_t t = phy_sim_now();
    bool was = phy_sim_wires()->rail[rail], ok;
    if (on && rail == BSK_RAIL_MOTOR && t - t_logic < 50 * MS)
        fz_fail(C, C_DLOG, "t=%llu: motor rail %llu µs after the logic one", (unsigned long long)t,
                (unsigned long long)(t - t_logic));
    if (!on && was && in_cmd != CMD_DETACH && in_cmd != CMD_CLEAR_FAULT &&
        !(ev_current && ev_current->kind == BSK_PHY_PRESENCE && !ev_current->u.present))
        fz_fail(C, C_RAIL, "t=%llu: rail %d cut outside p0, b and a D2 drop", (unsigned long long)t, (int)rail);
    if (!on && rail == BSK_RAIL_LOGIC) desync = false;   /* rails cut (to_off, then cmd_rails_cut): nothing from
                                                            the lens is pending */
    ok = __real_bsk_phy_rail(rail, on);
    if (on && rail == BSK_RAIL_LOGIC) t_logic = t;
    if (on && rail == BSK_RAIL_MOTOR) t_motor = t;
    if (on && ok) presence(t, rail == BSK_RAIL_LOGIC ? "logic" : "motor");
    return ok;
}

bool __real_bsk_phy_lines(bool drive);
bool __wrap_bsk_phy_lines(bool drive);
bool __wrap_bsk_phy_lines(bool drive)
{
    uint64_t t = phy_sim_now();
    if (drive && t - t_motor < 50 * MS)
        fz_fail(C, C_DLINES, "t=%llu: the lines %llu µs after the motor rail", (unsigned long long)t,
                (unsigned long long)(t - t_motor));
    if (!drive) cs_high = false;
    return __real_bsk_phy_lines(drive);
}

void __real_bsk_phy_body_cs(bool high);
void __wrap_bsk_phy_body_cs(bool high);
void __wrap_bsk_phy_body_cs(bool high)
{
    uint64_t t = phy_sim_now();
    if (high && !cs_high && t - t_cs_low < 15 * MS)
        fz_fail(C, C_DLOW, "t=%llu: BODY_CS high %llu µs after low", (unsigned long long)t,
                (unsigned long long)(t - t_cs_low));
    if (!high && cs_high && t_lcs && t - (t_lcs > t_cs_high ? t_lcs : t_cs_high) < 3 * MS)
        fz_fail(C, C_DHIGH, "t=%llu: BODY_CS low %llu µs after LENS_CS seen high", (unsigned long long)t,
                (unsigned long long)(t - (t_lcs > t_cs_high ? t_lcs : t_cs_high)));
    if (high && !cs_high) {
        t_cs_high = t;
        t_lcs = bsk_phy_lens_cs() ? t : 0;          /* already high: seen as BODY_CS rises (session.c, S_HS_UP) */
    }
    if (!high) t_cs_low = t;
    cs_high = high;
    __real_bsk_phy_body_cs(high);
}

/* P8: a deposited write is a js or jx line being deposited, or the button release, read in the 0x05 the session is
 * handling (the finger, above). */
bool __real_bsk_store_request(bsk_store_op_t op, const char *key, uint32_t value);
bool __wrap_bsk_store_request(bsk_store_op_t op, const char *key, uint32_t value);
bool __wrap_bsk_store_request(bsk_store_op_t op, const char *key, uint32_t value)
{
    uint64_t t = phy_sim_now();
    bool gesture = in_cmd == CMD_SET_MARK || in_cmd == CMD_CLEAR_MARK, ok;
#ifdef FZ_HOST
    gesture = gesture && line_active && (LC.fam == F_JS || LC.fam == F_JX); /* deposited by a js or jx line */
#endif
    if (op == BSK_STORE_GET && nvs_poke) {
        store_sim_poke(key, nvs_val);
        nvs_poke = false;
    }
    if (op != BSK_STORE_GET && !gesture) {
        bool rel = ev_current && ev_current->kind == BSK_PHY_FRAME && ev_current->u.frame.msg[0] == 0x05 && DG.released;
        B.button_writes++;
        if (!std_model && !DR.wrong) B.presses_judged++;
        if (!rel)
            fz_fail(C, C_NVS, "t=%llu: write %s deposited outside js, jx and the button release", (unsigned long long)t,
                    op == BSK_STORE_PUT ? "PUT" : "DEL");
        else if (DG.rel_duration < 1000000u || DG.rel_duration >= 4000000u || DG.low_state != SESSION_READY)
            fz_fail(C, C_FINGER, "t=%llu: button write, a press of %llu µs begun in %s", (unsigned long long)t,
                    (unsigned long long)DG.rel_duration, bsk_state_name(DG.low_state));
        else if (!std_model && !DR.wrong && (!DR.finished || DR.served || DR.duration < 900000u || DR.duration >= 4100000u))
            fz_fail(C, C_PRESS, "t=%llu: button write (a press read of %llu µs); the last real press %s%llu µs%s",
                    (unsigned long long)t, (unsigned long long)DG.rel_duration, DR.finished ? "" : "ongoing for ",
                    (unsigned long long)(DR.finished ? DR.duration : t - DR.t_low), DR.served ? ", already served" : "");
        else if (DG.rel_cut) {
            B.presses_cut++;
            fz_fail(C, C_HAVE64, "t=%llu: button write, a press of %llu µs seen partly without offset 64",
                    (unsigned long long)t, (unsigned long long)DG.rel_duration);
        }
        if (DR.finished) DR.served = true;
    }
    ok = __real_bsk_store_request(op, key, value);
#ifdef FZ_HOST
    if (ok && g_store_sim.hold && !store_due) store_due = t + store_lat;
#endif
    return ok;
}

/* The mark's source: the last read returned (its value, or none), or a stored gesture (mark.c, on_result). */
bool __real_bsk_store_result(bsk_store_res_t *r);
bool __wrap_bsk_store_result(bsk_store_res_t *r);
bool __wrap_bsk_store_result(bsk_store_res_t *r)
{
    bool got = __real_bsk_store_result(r);
    if (got && r->op == BSK_STORE_GET) {
        mark_src = r->ok ? 1 : 0;
        mark_v = r->value;
    } else if (got && r->ok) {
        mark_src = 2;
    }
    return got;
}

/* ─────────────── frames lost or garbled on the wire (phy_sim_fault) ─────────────── */

typedef struct {
    bool     to_lens;
    uint8_t  type;
    uint16_t n;
    phy_sim_fate_t sort;
} fate_t;
static fate_t FATES[4];
static unsigned n_fates;

static phy_sim_fate_t frame_fate(bool to_lens, const bsk_frame_t *f)
{
    for (unsigned i = 0; i < n_fates; i++) {
        if (FATES[i].to_lens != to_lens || (FATES[i].type && FATES[i].type != f->msg[0])) continue;
        {
            phy_sim_fate_t s = FATES[i].sort;
            if (FATES[i].n && --FATES[i].n == 0) {
                FATES[i] = FATES[--n_fates];
            }
            return s;
        }
    }
    return PHY_SIM_PASS;
}

/* ─────────────── the rogue lens templates ───────────────
 * Protocol messages, never firmware bytes: replies from the traces (sources135.c, copied from traces/) and messages
 * written here from PROTOCOL.md and samyang.md (the names, the 0x40 notifications, the 0x02 refusal, a 0x08 no request
 * waits for). */
#define N_TEMPLATES 16u
static size_t template(uint8_t k, uint8_t *m)
{
    static const char *const NAMES[] = {"SAMYANG AF 135mm F1.8 FE", "LK SAMYANG AF 24mm", "TAMRON 28-75", "SAMYANG"};
    memset(m, 0, 64);
    switch (k % N_TEMPLATES) {
    case 0: m[0] = 0x10; return 2;                                              /* 10 00, homing done */
    case 1: m[0] = 0x10; m[1] = 0x01; return 2;                                 /* 10 01, homing failed */
    case 2: m[0] = 0x40; m[1] = 'W'; return 19;                                 /* a notification */
    case 3: m[0] = 0x40; m[1] = 'H'; return 19;
    case 4: m[0] = 0x40; m[1] = 'P'; m[2] = 0xFA; m[3] = 0x21; return 19;       /* a CUSTOM reply */
    case 5: return sources135_msg(SRC_R07, m, BSK_MSG_MAX);                     /* the 135's identity */
    case 6: return sources135_msg(SRC_R01, m, BSK_MSG_MAX);
    case 7:
    case 8:
    case 9:
    case 10: {
        const char *s = NAMES[k % N_TEMPLATES - 7];
        m[0] = 0x3F;
        memcpy(m + 2, s, strlen(s));
        return 2 + strlen(s) + 1;
    }
    case 11: m[0] = 0x02; return 2;                                             /* a refusal */
    case 12: {                                                                  /* a long 0x05, button pressed */
        size_t n = sources135_msg(SRC_T05, m, BSK_MSG_MAX);
        if (n > 65) m[65] |= 0x08;
        return n;
    }
    case 14: m[0] = 0x08; m[1] = 0x99; return 3;                                /* the identity byte alone */
    case 15:                                                                    /* a range other than the 135's */
        memset(m, 0, 202);
        m[0] = 0x08;
        m[2] = 0x18;
        m[4] = 0x1C;
        return 202;
    default: return sources135_msg(SRC_T06, m, BSK_MSG_MAX);
    }
}

/* ─────────────── the step, observed ─────────────── */

/* P6 rate: ceiling lines and transitions counted per second of their timestamp (the third token, in milliseconds,
 * the one of the journal window: journal.c, window); an aligned second overlaps at most two windows, hence
 * 2 × (PER_S + TR_PER_S). A line without a timestamp (`* lost`, `* rxflood`) counts at the step's instant. */
#define RATE_MAX (2u * (30u + 30u))
static struct {
    uint64_t sec[64];
    unsigned n[64];
} DB;

static void rate_check(const char *b, size_t n, uint64_t t_step)
{
    uint64_t ms = t_step / MS, s = 0;
    const char *p = b + 2;
    unsigned k;
    if (n < 3 || strncmp(b, "* ", 2) || !strncmp(b, "* xdetect", 9) || !strncmp(b, "* std", 5) || !strncmp(b, "* ring", 6))
        return;
    while (p < b + n && *p != ' ') p++;
    if (p < b + n && p[1] >= '0' && p[1] <= '9') {
        ms = 0;
        for (p++; p < b + n && *p >= '0' && *p <= '9'; p++) ms = ms * 10 + (uint64_t)(*p - '0');
    }
    s = ms / 1000;
    k = (unsigned)(s % 64);
    if (DB.sec[k] != s + 1) {
        DB.sec[k] = s + 1;
        DB.n[k] = 0;
    }
    if (++DB.n[k] > RATE_MAX)
        fz_fail(C, C_RATE, "t=%llu: %u cap lines and transitions dated in second %llu", (unsigned long long)t_step,
                DB.n[k], (unsigned long long)s);
}

static unsigned late_n;
static uint64_t late_us;
static uint16_t sets_before;
static bool     rail_before[2];
static uint32_t cuts_obs;
static uint32_t id_before;
static uint8_t  id4_before;
static uint16_t ap_min_before, ap_max_before;
static uint32_t refused0;       /* bsk_bench_refused() at the start of the case */

static void observer(uint64_t t)
{
    static char b[4096];
    bsk_status_t s;
    const phy_sim_wires_t *w = phy_sim_wires();
    uint32_t gen;
    size_t n;
    read_acks();
    while ((n = bsk_journal_take(b, sizeof b, &gen)) > 0) {
        if (gen != bsk_journal_gen()) continue;     /* from before a LOG: host_usb.c (write_line) does not write it */
        if (n >= 320) fz_fail(C, C_LINE, "t=%llu: a log line of %zu bytes", (unsigned long long)t, n);
        if (journal_mode == 0) fz_fail(C, C_MUTE, "t=%llu: log off, '%.60s'", (unsigned long long)t, b);
        if (journal_mode == 1) rate_check(b, n < sizeof b ? n : sizeof b, t);
    }
    bsk_session_status(&s);
    d2_at(t);
    if (bsk_bench_refused() != refused0)            /* counted since process start: judge the rise within the case */
        fz_fail(C, C_REFUSAL, "t=%llu: bsk_bench_refused() = %lu, %lu at the start of the case", (unsigned long long)t,
                (unsigned long)bsk_bench_refused(), (unsigned long)refused0);
    if (s.session_state != cur_state) fz_fail(C, C_STATE, "t=%llu: published %u, entered %u", (unsigned long long)t, s.session_state,
                                              cur_state);
    if (TMAX[cur_state] && (t - entered_t) - (delay_total - delay_entry) > TMAX[cur_state])
        fz_fail(C, C_DURATION, "t=%llu: %s held %llu µs (step delays removed)", (unsigned long long)t, bsk_state_name(cur_state),
                (unsigned long long)((t - entered_t) - (delay_total - delay_entry)));
    if (!D.present && D.cuts && empty && cur_state != SESSION_OFF)
        fz_fail(C, C_OFF, "t=%llu: D2 cut (%lu cuts), the session in %s", (unsigned long long)t, (unsigned long)D.cuts,
                bsk_state_name(cur_state));
    if ((s.aperture_current && (s.aperture_current < 0x0E00 || s.aperture_current > 0x2000)) ||
        ((s.capabilities & CAP_APERTURE) ? s.aperture_min < 0x0E00 || s.aperture_max > 0x2000 || s.aperture_min > s.aperture_max
                                         : s.aperture_min || s.aperture_max) ||
        (s.limits_valid ? s.focus_min > s.focus_max || !(s.capabilities & CAP_LIMITS_REPORTED) : s.focus_min || s.focus_max) ||
        (s.position_valid && s.session_state != SESSION_READY))
        fz_fail(C, C_INST, "t=%llu: state %s aperture %04X range %04X..%04X cap %lX bounds %d %ld..%ld position %d",
                (unsigned long long)t, bsk_state_name(s.session_state), s.aperture_current, s.aperture_min, s.aperture_max,
                (unsigned long)s.capabilities, s.limits_valid, (long)s.focus_min, (long)s.focus_max, s.position_valid);
    if (s.lens_id_product && s.lens_id_product != id_before && cur_state != SESSION_IDENTIFYING)
        fz_fail(C, C_IDENT, "t=%llu: identity %lX published in %s", (unsigned long long)t, (unsigned long)s.lens_id_product,
                bsk_state_name(cur_state));
    id_before = s.lens_id_product;
    if (cur_state != SESSION_IDENTIFYING &&
        ((lens_rx()->id[4] && lens_rx()->id[4] != id4_before) ||
         ((s.aperture_min || s.aperture_max) && (s.aperture_min != ap_min_before || s.aperture_max != ap_max_before))))
        fz_fail(C, C_IDENT, "t=%llu: in %s, the 0x08 read outside the init: identity byte %02X -> %02X, range %04X..%04X -> "
                "%04X..%04X", (unsigned long long)t, bsk_state_name(cur_state), id4_before, lens_rx()->id[4], ap_min_before,
                ap_max_before, s.aperture_min, s.aperture_max);
    id4_before = lens_rx()->id[4];
    ap_min_before = s.aperture_min;
    ap_max_before = s.aperture_max;
    for (int r = 0; r < 2; r++) {
        if (rail_before[r] && !w->rail[r] && D.cuts == cuts_obs && !cut_cmd)
            fz_fail(C, C_RAIL, "t=%llu: rail %d dropped with neither D2 nor p0/b", (unsigned long long)t, r);
        if (w->rail[r]) presence(t, "observed");
        rail_before[r] = w->rail[r];
    }
    cuts_obs = D.cuts;
    cut_cmd = false;
    if (s.mark_valid && mark_src == 1 && ((mark_v >> 24) || s.mark_position != (int32_t)(mark_v & 0xFFFFu)))
        fz_fail(C, C_MARK, "t=%llu: mark published at %ld, the reread value %08lX", (unsigned long long)t,
                (long)s.mark_position, (unsigned long)mark_v);
    if (s.mark_sets != sets_before) cov |= 1u << COV_MARK;
    sets_before = s.mark_sets;
}

#ifdef FZ_HOST
/* ─────────────── USB, served as host_usb.c serves it ───────────────
 * Received bytes go through the framing (rogue_host.c, copied from rx_task) until a line is delivered; rx_task then
 * waits for its reply (deliver) and frames nothing more: the following bytes wait. bsk_host_usb_service hands the line
 * to bsk_host_line, one per round of the main.c loop, then asks bsk_host_later again for a deferred reply at each
 * round, until it is returned. */
static void advance(void)
{
    while (!U.fly && U.r < U.w)
        if (frame_byte(&U.framer, U.fifo[U.r++], U.line)) U.fly = true;
}

static void push_bytes(const uint8_t *o, size_t n)
{
    for (size_t i = 0; i < n; i++) {
        if (U.w < sizeof U.fifo) U.fifo[U.w++] = o[i];
        else U.lost++;
    }
    B.usb_bytes += n;
    advance();
}

static void judge_reply(const char *end, bool later, bool is_final)
{
    static const int CK[HV_N] = {[HV_END] = C_P10END, [HV_BUFFER] = C_P10BUFFER, [HV_LINE] = C_P10LINE,
                                 [HV_LENGTH] = C_P10LONG, [HV_OK] = C_P10OK, [HV_FORM] = C_P10FORM,
                                 [HV_P4] = C_P4HOST, [HV_B4] = C_B4};
    rhost_verdict_t v;
    rhost_judge(&v, &M, &LC, U.line, R, end, later, is_final);
    journal_mode = (uint8_t)M.journal;              /* LOG ON|ALL|OFF, from the line (rhost_log) */
    if (v.k >= 0) fz_fail(C, CK[v.k], "t=%llu: %s", (unsigned long long)phy_sim_now(), v.why);
}

static void serve(void)
{
    const char *end;
    U.served = phy_sim_now() + 1;                   /* + 1: instant 0 is not "never served" */
    if (U.later) {
        uint64_t elapsed = phy_sim_now() - U.t0 - (delay_total - U.r0);
        end = bsk_host_later(R, sizeof R);
        if (end == BSK_HOST_LATER) {
            if (elapsed > rhost_bound_us(LC.fam))
                fz_fail(C, C_LATER, "t=%llu: '%s' (%s) without reply for %llu µs, step delays removed (bound %llu)",
                        (unsigned long long)phy_sim_now(), rhost_vis(U.line), RHOST_FAM[LC.fam], (unsigned long long)elapsed,
                        (unsigned long long)rhost_bound_us(LC.fam));
            return;
        }
        fz_tr(C, "t=%llu deferred reply '%s' after %llu µs", (unsigned long long)phy_sim_now(), R, (unsigned long long)elapsed);
        if (elapsed > B.deferred_max_us) B.deferred_max_us = elapsed;
        judge_reply(end, false, true);
        U.later = U.fly = false;
        advance();
        return;
    }
    if (!U.fly) return;
    memset(&LC, 0, sizeof LC);
    LC.fam = rhost_family(U.line);
    LC.now_us = phy_sim_now();
    bsk_session_status(&LC.st);
    B.lines_fam[LC.fam]++;
    B.lines_state[LC.st.session_state & 7]++;
    if (LC.fam == F_FN || LC.fam == F_M || LC.fam == F_AX || LC.fam == F_JS || LC.fam == F_JX || LC.fam == F_JG ||
        LC.fam == F_CUSTOM)
        B.b4[LC.st.session_state == SESSION_READY]++;
    line_active = true;
    end = bsk_host_line(U.line, R, sizeof R);
    line_active = false;
    if (C->trace) {
        char e[RHOST_LINE_MAX * 4 + 1];
        size_t k = 0;
        for (const char *p = U.line; *p; p++)
            k += (size_t)snprintf(e + k, sizeof e - k, (unsigned char)*p < 0x20 || (unsigned char)*p > 0x7E || *p == '\\' ? "\\x%02X" : "%c",
                                  (unsigned char)*p);
        fz_tr(C, "t=%llu line '%s' (%s, in %s) -> %s%s%s", (unsigned long long)phy_sim_now(), e, RHOST_FAM[LC.fam],
              bsk_state_name(LC.st.session_state), end == BSK_HOST_LATER ? "(deferred)" : end ? "' " : "(no reply)",
              end && end != BSK_HOST_LATER ? R : "", end && end != BSK_HOST_LATER ? " '" : "");
    }
    if (end == BSK_HOST_LATER) {
        B.deferred++;
        judge_reply(end, true, false);
        U.later = true;
        U.t0 = phy_sim_now();
        U.r0 = delay_total;
        return;
    }
    judge_reply(end, false, false);
    U.fly = false;
    advance();
}

/* The line of a scenario command (O_CMD, K_*), as a driver writes it, with its terminator: the K_GOTO_SEL target
 * computed from the snapshot, as for the command. */
static size_t line_of(uint8_t k, uint16_t b, uint32_t v, const bsk_status_t *s, char *o, size_t cap)
{
    static const char *const FN[] = {"1.8", "2.8", "4", "5.6", "8", "11", "16", "22"};
    int32_t lo = s->focus_min, hi = s->focus_max, p = s->focus_position, c;
    switch (k % K_N) {
    case K_GOTO: return (size_t)snprintf(o, cap, "f%lu\n", (unsigned long)(v & 0xFFFF));
    case K_GOTO_SEL:
        switch (b % 8) {
        case 0: c = lo; break;
        case 1: c = hi; break;
        case 2: c = lo - 1; break;
        case 3: c = hi + 1; break;
        case 4: c = lo + (hi - lo) / 2; break;
        case 5: c = p; break;
        case 6: c = p + (int32_t)(v % 4001) - 2000; break;
        default: c = p - lo > hi - p ? lo + 100 : hi - 100; break;
        }
        if (c < 0) c = 0;
        if (c > 0xFFFF) c = 0xFFFF;
        return (size_t)snprintf(o, cap, "f%ld\n", (long)c);
    case K_MOVE: {
        int32_t d = (int32_t)(v % 131071) - 65535;
        return (size_t)snprintf(o, cap, "f%c%ld\n", d < 0 ? '-' : '+', (long)(d < 0 ? -d : d));
    }
    case K_STOP: return (size_t)snprintf(o, cap, "q\n");
    case K_JS: return (size_t)snprintf(o, cap, "js\n");
    case K_JX: return (size_t)snprintf(o, cap, "jx\n");
    case K_JG: return (size_t)snprintf(o, cap, "jg\n");
    case K_B: return (size_t)snprintf(o, cap, "b\n");
    case K_P1: return (size_t)snprintf(o, cap, "p1\n");
    case K_P0: return (size_t)snprintf(o, cap, "p0\n");
    case K_CUSTOM_R: return (size_t)snprintf(o, cap, "CUSTOM READ\n");
    case K_CUSTOM_W: return (size_t)snprintf(o, cap, "CUSTOM WRITE %u%u\n", (unsigned)(v % 3), (unsigned)((v / 3) % 3));
    default: return (size_t)snprintf(o, cap, "a%s\n", FN[v % (sizeof FN / sizeof FN[0])]);
    }
}

/* The store holding its operations (O_STORE): returned in order, store_lat after the first pending one. */
static void store_tick(uint64_t t)
{
    if (store_due && t >= store_due) {
        store_sim_flush();
        store_due = 0;
    }
}
#endif

static void step(uint64_t t)
{
    if (late_n) {
        late_n--;
        t += late_us;
        delay_total += late_us;
        B.delays++;
    }
#ifdef FZ_HOST
    store_tick(t);
#endif
    phy_sim_run(t);
    polls = 0;
    empty = false;
    bsk_session_step(t);
    ev_current = NULL;                              /* the step's event is gone (bsk_session_step's stack) */
    if (polls > 64) fz_fail(C, C_POLL, "t=%llu: %u bsk_phy_poll in one step", (unsigned long long)t, polls);
#ifdef FZ_HOST
    bsk_host_observe();                             /* main.c: after each step */
#endif
    observer(t);
#ifdef FZ_HOST
    bsk_session_real(t);                            /* main.c: the real instant, then bsk_host_usb_service */
    serve();
#endif
}

/* Until t_end, or until `finished` says so. The board's rhythm (main/main.c): one step, then a 1 ms tick yielded to
 * the system; a tick where neither the PHY nor the SESSION has anything to do (phy_sim_next, bsk_session_next, the end
 * of the D2 debounce that phy_sim_next does not count) changes nothing, and the bench jumps to the first tick after
 * their next deadline. Under fuzz_host, a delivered line waits for the next tick (one line per loop round), and a store
 * holding its operations returns them at their deadline. */
#define TICK (1u * MS)
static void run_until(uint64_t t_end, bool (*finished)(void))
{
    while (C->check < 0 && phy_sim_now() < t_end) {
        uint64_t now = phy_sim_now(), nx = phy_sim_next(), ts = bsk_session_next(), t = now + TICK;
        if (ts < nx) nx = ts;
        if (D.wake > now && D.wake < nx) nx = D.wake;
#ifdef FZ_HOST
        if (U.fly && !U.later && now + TICK < nx) nx = now + TICK;
        if (store_due && store_due < nx) nx = store_due;
#endif
        if (nx > t) t = nx >= UINT64_MAX - TICK ? t_end : now + (nx - now + TICK - 1) / TICK * TICK;
        if (t > t_end) t = t_end;
        step(t);
        if (finished && finished()) break;
    }
}

/* ─────────────── commands ─────────────── */

/* A command deposited as HOST deposits it (fuzz_host: HOST itself, through --wrap): recorded for its acks, the credit
 * for one 'P' 0x38 and its byte (`byte38`, -1 for none), and its first ack expected within the call (C_ACKFIRST). */
#ifdef FZ_HOST
void __real_bsk_session_command(const bsk_cmd_t *c);
#define SESSION_COMMAND __real_bsk_session_command
#else
#define SESSION_COMMAND bsk_session_command
#endif
static void record(const bsk_cmd_t *c, bool judge, int32_t target, int64_t byte38)
{
    if (c->seq < SEQ_MAX) {
        if (c->seq > seq_n) seq_n = c->seq;
        CMDS[c->seq].op = (uint8_t)c->op;
        CMDS[c->seq].cur_state = A_NOTHING;
        CMDS[c->seq].target_judged = judge;
        CMDS[c->seq].target = target;
    }
    if (c->op == CMD_LENS_CUSTOM && c->arg >= 0 && byte38 >= 0) {
        if (n_cr < sizeof CR / sizeof CR[0]) {
            CR[n_cr].seq = c->seq;
            CR[n_cr++].byte = byte38;
        }
    }
    fz_tr(C, "t=%llu command seq %lu op %d arg %ld", (unsigned long long)phy_sim_now(), (unsigned long)c->seq, (int)c->op,
          (long)c->arg);
    dep_active = true;
    dep_seen = false;
    dep_seq = c->seq;
    in_cmd = (int)c->op;
    SESSION_COMMAND(c);
    in_cmd = -1;
    dep_active = false;
    if (!dep_seen) {
        B.no_ack++;
        fz_fail(C, C_ACKFIRST, "t=%llu: seq %lu op %u arg %ld: no ack within the call", (unsigned long long)phy_sim_now(),
                (unsigned long)c->seq, (unsigned)c->op, (long)c->arg);
    }
}

#ifdef FZ_HOST
/* What HOST deposits: the current line's command (LC), its first ack. The button goto (BSK_SEQ_BOARD) does not come
 * from HOST; cmd.c deposits it within its own unit, and it does not pass through here. */
void __wrap_bsk_session_command(const bsk_cmd_t *c);
void __wrap_bsk_session_command(const bsk_cmd_t *c)
{
    if (!line_active || c->seq == BSK_SEQ_BOARD) {
        if (line_active) LC.deposits++;
        __real_bsk_session_command(c);
        return;
    }
    LC.deposits++;
    LC.cmd = *c;
    record(c, false, 0, rhost_custom_write(U.line));
    LC.first_seen = dep_seen;
    LC.first = dep_first;
}
#endif

static void deposit(bsk_cmd_op_t op, int32_t arg, bool judge, int32_t target)
{
    bsk_cmd_t c = {.seq = ++seq_n, .op = op, .arg = arg};
    if (seq_n >= SEQ_MAX) return;
    bsk_session_real(phy_sim_now());
    record(&c, judge, target, (int64_t)0x30 + arg);
    read_acks();
}

#ifdef FZ_HOST
/* A line's bytes, received now; a line delivered and nothing pending: served at once (this tick's loop round,
 * main.c), unless a line was already served at this instant: it then waits for the next round (run_until). */
static void receive(const uint8_t *o, size_t n)
{
    push_bytes(o, n);
    if (U.fly && !U.later && U.served != phy_sim_now() + 1) {    /* no line served yet this round */
        bsk_session_real(phy_sim_now());
        serve();
    }
}
#endif

static void command(uint8_t k, uint16_t b, uint32_t v)
{
    bsk_status_t s;
    bsk_session_status(&s);
#ifdef FZ_HOST
    {
        char o[64];
        size_t n = line_of(k, b, v, &s, o, sizeof o);
        receive((const uint8_t *)o, n);
        return;
    }
#endif
    switch (k % K_N) {
    case K_GOTO: deposit(CMD_FOCUS_GOTO, (int32_t)(v & 0xFFFF), true, (int32_t)(v & 0xFFFF)); break;
    case K_GOTO_SEL: {
        int32_t lo = s.focus_min, hi = s.focus_max, p = s.focus_position, c;
        switch (b % 8) {
        case 0: c = lo; break;
        case 1: c = hi; break;
        case 2: c = lo - 1; break;
        case 3: c = hi + 1; break;
        case 4: c = lo + (hi - lo) / 2; break;
        case 5: c = p; break;
        case 6: c = p + (int32_t)(v % 4001) - 2000; break;
        default: c = p - lo > hi - p ? lo + 100 : hi - 100; break;   /* far from the position */
        }
        if (c < 0) c = 0;
        if (c > 0xFFFF) c = 0xFFFF;
        deposit(CMD_FOCUS_GOTO, c, true, c);
        break;
    }
    case K_MOVE: {
        int32_t d = (int32_t)(v % 131071) - 65535;
        if (s.position_valid && (s.focus_position + d < 0 || s.focus_position + d > 0xFFFF)) break;   /* er range */
        deposit(CMD_FOCUS_MOVE, d, false, 0);
        break;
    }
    case K_STOP: deposit(CMD_FOCUS_STOP, 0, false, 0); break;
    case K_JS: deposit(CMD_SET_MARK, BSK_MARK_HERE, false, 0); break;
    case K_JX: deposit(CMD_CLEAR_MARK, 0, false, 0); break;
    case K_JG:
        if (s.mark_valid) deposit(CMD_FOCUS_GOTO, s.mark_position, true, s.mark_position);
        break;
    case K_B: deposit(s.session_state == SESSION_FAULT ? CMD_CLEAR_FAULT : CMD_ATTACH, 0, false, 0); break;
    case K_P1:
        if (s.session_state == SESSION_OFF || s.session_state == SESSION_FAULT) deposit(CMD_ATTACH, 0, false, 0);
        break;
    case K_P0: deposit(CMD_DETACH, 0, false, 0); break;
    case K_CUSTOM_R: deposit(CMD_LENS_CUSTOM, -1, false, 0); break;
    case K_CUSTOM_W: deposit(CMD_LENS_CUSTOM, (int32_t)((v % 3) << 4 | (v / 3) % 3), false, 0); break;
    default: deposit(CMD_APERTURE_SET, (int32_t)(0x0E00 + v % 0x1201), false, 0); break;
    }
}

/* ─────────────── one event ─────────────── */

static uint32_t le32(const uint8_t *p) { return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24; }

static void power_lens(bool on)
{
    if (on == lens_on) return;
    lens_on = on;
    lens_sim_power(rogue(), phy_sim_now(), on);
}

static void play(uint8_t op, uint8_t a, uint16_t b, uint32_t v)
{
    uint64_t t = phy_sim_now();
    switch (op % O_N) {
    case O_CMD: command(a, b, v); break;
    case O_LATE:
        late_n = a ? a : 1;
        late_us = v % (10u * S);
        break;
    case O_D2:
        if (!(a & 1) && (b & 1)) power_lens(false);
        phy_sim_d2(a & 1);
        d2_set(t, a & 1);
        if ((a & 1) && (b & 1)) power_lens(true);
        break;
    case O_POWER: power_lens(a & 1); break;
    case O_RULE:
        rogue_rule(&F, (rogue_rule_t){.act = (uint8_t)(a % ROGUE_N), .type = (uint8_t)b, .n = (uint16_t)(b >> 8), .v = v});
        break;
    case O_CLEAR: rogue_clear(&F); break;
    case O_INJ:
        if (a & 1) {
            uint8_t m[BSK_MSG_MAX], fr[BSK_FRAME_MAX];
            size_t n = template((uint8_t)b, m);
            rogue_inject(&F, fr, fr_encode(2, 0, m, n, fr), true, 0);
        } else {
            (void)rogue_inject_mem(&F, (uint8_t)b);
        }
        break;
    case O_LCS: rogue_cs(&F, (rogue_cs_t)(a % 3)); break;
    case O_BUSRX: phy_sim_bus_error(); break;
    case O_BUSTX: phy_sim_send_bus_error(); break;
    case O_FATE:
        if (n_fates < 4)
            FATES[n_fates++] = (fate_t){!(a & 1), (uint8_t)b, (uint16_t)(b >> 8), v % 2 ? PHY_SIM_LOSE : PHY_SIM_GARBLE};
        break;
    case O_RAILF: phy_sim_rail_fault((bsk_rail_t)(a & 1), b & 1); break;
    case O_BTN:
        if (std_model) break;
        L135.in.button = a & 1;
        if ((a & 1) && !DR.low) {
            DR.low = true;
            DR.t_low = t;
        } else if (!(a & 1) && DR.low) {
            DR.low = false;
            DR.finished = true;
            DR.served = false;
            DR.duration = t - DR.t_low;
        }
        break;
    case O_STAY_POWERED: {
        lens_sim_powered_t st = {.flow = a & 1, .service = (a & 2) != 0, .grant = NULL};
        if (lens_sim_start_powered(rogue(), t, &st)) lens_on = true;
        break;
    }
    case O_NVS:
        switch (a % 5) {
        case 0: g_store_sim.fail = g_store_sim.fail_get = g_store_sim.refuse = false; break;
        case 1: nvs_poke = true; nvs_val = v; break;
        case 2: g_store_sim.fail_get = true; break;
        case 3: g_store_sim.fail = true; break;
        default: g_store_sim.refuse = true; break;
        }
        break;
    case O_RAW: {
        uint8_t o[4] = {(uint8_t)v, (uint8_t)(v >> 8), (uint8_t)(v >> 16), (uint8_t)(v >> 24)};
        rogue_inject(&F, o, a % 4 + 1, b & 1, 0);
        break;
    }
#ifdef FZ_HOST
    case O_LINE: {
        uint8_t o[6] = {(uint8_t)b, (uint8_t)(b >> 8), (uint8_t)v, (uint8_t)(v >> 8), (uint8_t)(v >> 16), (uint8_t)(v >> 24)};
        receive(o, a > 6 ? 6 : a);
        break;
    }
    case O_STORE:
        store_held = a & 1;
        store_lat = v;
        g_store_sim.hold = store_held;
        if (!store_held) {                          /* returned at once: the pending ones too */
            store_sim_flush();
            store_due = 0;
        }
        break;
#endif
#ifdef FZ_COMMAND
    case O_CMDX: {
        B.cmdx++;
        if (b > CMD_LENS_CUSTOM) B.cmdx_outside++;
        deposit((bsk_cmd_op_t)b, (int32_t)v, false, 0);
        break;
    }
#endif
    default: break;
    }
}

/* ─────────────── the case ─────────────── */

static bool ended(void)
{
    bsk_status_t s;
    bsk_session_status(&s);
    return s.session_state == SESSION_READY || s.session_state == SESSION_FAULT || s.held;
}

/* Does the case fake offset 64 of the 0x05 other than through the button (C_PRESS): field 65 mutated, a 0x05
 * lengthened up to it, doubled, swapped, stored for replay, or an injection? */
static bool button_faked(const uint8_t *d, size_t n)
{
    for (size_t i = HDR; i + EV <= n; i += EV) {
        uint8_t op = d[i + 4] % O_N, a = d[i + 5] % ROGUE_N, type = d[i + 6];
        uint32_t v = (uint32_t)d[i + 8] | (uint32_t)d[i + 9] << 8 | (uint32_t)d[i + 10] << 16 | (uint32_t)d[i + 11] << 24;
        if (op == O_INJ) return true;
        if (op != O_RULE || (type && type != 0x05)) continue;
        if (a == ROGUE_DOUBLE || a == ROGUE_SWAP || a == ROGUE_STORE) return true;
        if (a == ROGUE_FIELD && v >> 16 == 65) return true;
        if (a == ROGUE_LENGTH && (v & 0xFF) > 65) return true;
    }
    return false;
}

/* Cases where only timing is rogue: C_TARGET is judged only there, since under rogue content a false published
 * position is believed by construction. */
static bool moment(const uint8_t *d, size_t n)
{
    if (d[0] & 1) return false;
    for (size_t i = HDR; i + EV <= n; i += EV) {
        uint8_t op = d[i + 4] % O_N, a = d[i + 5];
        if (op == O_RULE && a % ROGUE_N != ROGUE_DELAY) return false;
        if (op != O_WAIT && op != O_CMD && op != O_LATE && op != O_RULE && op != O_CLEAR && op != O_D2) return false;
        if (op == O_D2 && (d[i + 5] & 1) == 0) return false;
    }
    return true;
}

static void zero_all(void)
{
    memset(&D, 0, sizeof D);
    memset(CMDS, 0, sizeof CMDS);
    memset(&DG, 0, sizeof DG);
    memset(&DB, 0, sizeof DB);
    memset(&DR, 0, sizeof DR);
    memset(FATES, 0, sizeof FATES);
    n_fates = 0;
    cur_state = SESSION_OFF;
    entered_t = T0;
    delay_total = delay_entry = 0;
    in_cmd = -1;
    cuts_seen = cuts_obs = 0;
    t_homing = t_logic = t_motor = t_cs_low = t_cs_high = t_lcs = 0;
    cs_high = false;
    sig = false;
    decl = BSK_BENCH_OTHER;
    polls = 0;
    cut_cmd = false;
    n_cr = 0;
    nvs_poke = false;
    nvs_val = 0;
    mark_src = 0;
    mark_v = 0;
    memset(&request, 0, sizeof request);
    desync = custom_sent = custom_answered = false;
    cov = 0;
    seq_n = 0;
    board_fly = 0;
    ack_n = 0;
    late_n = 0;
    late_us = 0;
    sets_before = 0;
    rail_before[0] = rail_before[1] = false;
    id_before = 0;
    id4_before = 0;
    ap_min_before = ap_max_before = 0;
    lens_on = false;
    ev_current = NULL;
    refused0 = bsk_bench_refused();
    dep_active = dep_seen = false;
    dep_seq = 0;
#ifdef FZ_HOST
    memset(&U, 0, sizeof U);
    memset(&LC, 0, sizeof LC);
    memset(&M, 0, sizeof M);
    line_active = false;
    store_held = false;
    store_lat = store_due = 0;
#endif
}

void fz_run(fz_ctx_t *c, const uint8_t *d, size_t n)
{
    uint64_t t_planned;
    bool judge_end;
    C = c;
    zero_all();
    std_model = n > 0 && (d[0] & 1);
    journal_mode = n > 1 ? d[1] % 3 : 0;
    timing_only = n >= HDR && moment(d, n);
    DR.wrong = n >= HDR && button_faked(d, n);
    B.cases++;
    if (n > 2) B.per_prefix[d[2] % N_PREFIXES]++;
    if (timing_only) B.timing_only++;
    if (std_model) {
        lstd_params_default(&LPSTD);
        lstd_init(&LSTD, &LPSTD);
        rogue_init(&F, lens_sim_std(&LSTD));
    } else {
        l135_params_default(&LP135);
        l135_init(&L135, &LP135);
        rogue_init(&F, lens_sim_135(&L135));
    }
    phy_sim_init(rogue(), 0);
    phy_sim_fault(frame_fate);
    bsk_session_params_default(&P);
    store_sim_reset();
    bsk_journal_init(phy_sim_now);
    bsk_journal_set(journal_mode != 0, journal_mode == 2);
    bsk_session_init(&P);
#ifdef FZ_HOST
    bsk_host_init(RHOST_VERSION, "poweron", phy_sim_now);  /* sim/test/test_host135.c, as the board does (host_usb.c) */
    bsk_led_init(phy_sim_now(), link_up);
    M.journal = journal_mode;                       /* the case header: like a LOG line before anything else */
    M.ceiling = 100;
#endif
    fz_tr(c, "model %s, log %u, prefix %s, timing only %d", std_model ? "standard" : "135", journal_mode,
          n > 2 ? PREFIX_NAMES[d[2] % N_PREFIXES] : "-", timing_only);
    run_until(T0, NULL);
    t_planned = T0;
    for (size_t i = HDR; i + EV <= n && c->check < 0; i += EV) {
        const uint8_t *e = d + i;
        t_planned += le32(e);
        run_until(t_planned, NULL);
        if (c->check >= 0) break;
        fz_tr(c, "t=%llu op %u a %u b %u v %lu", (unsigned long long)phy_sim_now(), e[4] % O_N, e[5],
              (unsigned)(e[6] | e[7] << 8), (unsigned long)le32(e + 8));
        play(e[4], e[5], (uint16_t)(e[6] | e[7] << 8), le32(e + 8));
        read_acks();
    }
    if (c->check >= 0) goto summary;
    /* chaos over: the lens nominal, D2 present, the lens powered */
    for (unsigned k = 0; k < ROGUE_N; k++) B.actions[k] += F.applied[k];
    B.injections += F.injected;
    memset(F.applied, 0, sizeof F.applied);
    F.injected = 0;
    rogue_clear(&F);
    n_fates = 0;
    late_n = 0;
    g_store_sim.fail = g_store_sim.fail_get = g_store_sim.refuse = false;
#ifdef FZ_HOST
    g_store_sim.hold = store_held = false;          /* the store returns everything pending */
    store_sim_flush();
    store_due = 0;
#endif
    play(O_BTN, 0, 0, 0);                           /* button released, like the finger (DR) */
    if (!D.pin) {
        phy_sim_d2(true);
        d2_set(phy_sim_now(), true);
    }
    power_lens(true);
    run_until(phy_sim_now() + 120u * S, ended);
    if (c->check >= 0) goto summary;
    {
        bsk_status_t s;
        bsk_session_status(&s);
        judge_end = !s.held && !lens_sim_out_of_model(rogue()) && !lens_sim_blocked(rogue());
        if (judge_end) B.end_judged++;
        else B.end_skipped++;
        fz_tr(c, "end: %s%s", bsk_state_name(s.session_state), judge_end ? "" : " (not judged: held, out of model or blocked)");
        if (judge_end && s.session_state != SESSION_READY && s.session_state != SESSION_FAULT)
            fz_fail(c, C_END, "120 s after the chaos: %s", bsk_state_name(s.session_state));
    }
    run_until(phy_sim_now() + 15u * S, NULL);
    if (c->check < 0 && judge_end) {
        for (uint32_t k = 1; k <= seq_n && k < SEQ_MAX; k++)
            if (CMDS[k].cur_state == A_FLYING) {
                fz_fail(c, C_ACKEND, "seq %lu (op %u) without final ack, 15 s after the end", (unsigned long)k, CMDS[k].op);
                break;
            }
        if (board_fly) fz_fail(c, C_ACKEND, "a button goto without final ack, 15 s after the end");
    }
#ifdef FZ_HOST
    if (c->check < 0 && (U.fly || U.later))         /* every line gets its reply, nominal lens or not */
        fz_fail(c, C_LATER, "'%s' without reply, 135 s after the chaos", rhost_vis(U.line));
#endif
summary:
    for (unsigned k = 0; k < ROGUE_N; k++) B.actions[k] += F.applied[k];
    B.injections += F.injected;
    for (unsigned k = 0; k < COV_N; k++)
        if (cov & 1u << k) B.coverage[k]++;
    fz_tr(c, "reached:%s%s%s%s%s%s%s", cov & 1u << COV_READY ? " ready" : "", cov & 1u << COV_GOTO ? " goto" : "",
          cov & 1u << COV_RESTORING ? " restoring" : "", cov & 1u << COV_RECOVERING ? " recovering" : "",
          cov & 1u << COV_FAULT ? " fault" : "", cov & 1u << COV_MARK ? " mark" : "", cov & 1u << COV_CUSTOM ? " custom" : "");
}

/* A campaign's summary (fuzz.h, fz_summary): the coverage of the deep states and what the contracts saw. */
void fz_summary(void)
{
    static const char *const ACT[ROGUE_N] = {"delay", "loss", "double", "swap", "field", "length", "class", "raw",
                                             "truncate", "late", "range"};
    printf("COVERAGE %llu cases:", (unsigned long long)B.cases);
    for (unsigned k = 0; k < COV_N; k++) printf(" %s %llu;", COV_NAME[k], (unsigned long long)B.coverage[k]);
    printf("\nPREFIXES");
    for (unsigned k = 0; k < N_PREFIXES; k++) printf(" %s %llu;", PREFIX_NAMES[k], (unsigned long long)B.per_prefix[k]);
    printf("\nEND judged %llu, skipped %llu (held by p0, lens out of model or blocked); timing only %llu cases\n",
           (unsigned long long)B.end_judged, (unsigned long long)B.end_skipped, (unsigned long long)B.timing_only);
    printf("CONTRACTS bsk_txn_held_end: %llu calls, max slot %llu; session_ack_last: %llu calls, %llu on empty queue\n",
           (unsigned long long)B.held_end, (unsigned long long)B.held_end_max, (unsigned long long)B.ack_last,
           (unsigned long long)B.ack_last_empty);
    printf("BUTTON writes outside js/jx: %llu, of which %llu judged on the real press; cut presses written: %llu\n",
           (unsigned long long)B.button_writes, (unsigned long long)B.presses_judged, (unsigned long long)B.presses_cut);
    printf("ROGUE transformed sends:");
    for (unsigned k = 0; k < ROGUE_N; k++) printf(" %s %llu;", ACT[k], (unsigned long long)B.actions[k]);
    printf(" injected %llu; late steps %llu\n", (unsigned long long)B.injections, (unsigned long long)B.delays);
#ifdef FZ_HOST
    {
        static const char *const STATE_NAMES[8] = {"off", "powering", "identifying", "homing", "restoring", "ready", "recovering",
                                                   "fault"};
        uint64_t tot = 0;
        for (unsigned k = 0; k < F_N; k++) tot += B.lines_fam[k];
        printf("LINES %llu served, %llu bytes received by USB; per family:", (unsigned long long)tot,
               (unsigned long long)B.usb_bytes);
        for (unsigned k = 0; k < F_N; k++)
            if (B.lines_fam[k]) printf(" %s %llu;", RHOST_FAM[k], (unsigned long long)B.lines_fam[k]);
        printf("\nLINES per session state:");
        for (unsigned k = 0; k < 8; k++) printf(" %s %llu;", STATE_NAMES[k], (unsigned long long)B.lines_state[k]);
        printf("\nB4 commands that HOST admits itself (f…, m<n>, a…, js, jx, jg, CUSTOM): %llu outside READY, %llu in READY\n",
               (unsigned long long)B.b4[0], (unsigned long long)B.b4[1]);
        printf("DEFERRED %llu deferred replies, the longest %llu µs (step delays removed)\n",
               (unsigned long long)B.deferred, (unsigned long long)B.deferred_max_us);
    }
#endif
#ifdef FZ_COMMAND
    printf("COMMANDS arbitrary bsk_cmd_t: %llu, of which %llu outside the enumeration\n", (unsigned long long)B.cmdx,
           (unsigned long long)B.cmdx_outside);
#endif
    if (B.no_ack) printf("ACK %llu deposits without ack within the call\n", (unsigned long long)B.no_ack);
}

int fz_cmd(int argc, char **argv)
{
    (void)argc;
    (void)argv;
    return -1;
}

/* ─────────────────────────── the generator ─────────────────────────── */

static size_t add_ev(uint8_t *out, size_t n, size_t cap, uint32_t dt, uint8_t op, uint8_t a, uint16_t b, uint32_t v)
{
    if (n + EV > cap) return n;
    out[n] = (uint8_t)dt;
    out[n + 1] = (uint8_t)(dt >> 8);
    out[n + 2] = (uint8_t)(dt >> 16);
    out[n + 3] = (uint8_t)(dt >> 24);
    out[n + 4] = op;
    out[n + 5] = a;
    out[n + 6] = (uint8_t)b;
    out[n + 7] = (uint8_t)(b >> 8);
    out[n + 8] = (uint8_t)v;
    out[n + 9] = (uint8_t)(v >> 8);
    out[n + 10] = (uint8_t)(v >> 16);
    out[n + 11] = (uint8_t)(v >> 24);
    return n + EV;
}

/* The prefixes, taken from the suites (test_session135.c, test_stop_goto135.c, test_session_script.c): the lens
 * mounted and READY within 4 s (test_stop_goto135's boot), a goto in flight, a mark set by js, a loss (the lens cut), a
 * CUSTOM in flight, a return to the mark (js, elsewhere, b), a stop followed by a goto, a fault (10 01 to the
 * 0x10), the driver's homing (init stopped before its 0x0A: the three replies to 0x0B lost). */
static size_t prefix(uint8_t p, uint8_t *out, size_t n, size_t cap)
{
    if (p == 8) n = add_ev(out, n, cap, 0, O_RULE, ROGUE_FIELD, 0x10 | 1u << 8, 1u << 16 | 0x01);
    if (p == 9) {                                                  /* the 135 left powered, streaming, D2 alone */
        n = add_ev(out, n, cap, 0, O_RULE, ROGUE_LOSS, 0x0B | 3u << 8, 0);
        n = add_ev(out, n, cap, 0, O_STAY_POWERED, 1, 0, 0);
        n = add_ev(out, n, cap, 0, O_D2, 1, 0, 0);
        return add_ev(out, n, cap, 2500 * MS, O_WAIT, 0, 0, 0);
    }
    n = add_ev(out, n, cap, 0, O_D2, 1, 1, 0);
    if (p == 0) return n;
    if (p == 8) return add_ev(out, n, cap, 3 * S, O_WAIT, 0, 0, 0);
    n = add_ev(out, n, cap, 4 * S, O_WAIT, 0, 0, 0);
    switch (p) {
    case 2: n = add_ev(out, n, cap, 0, O_CMD, K_GOTO_SEL, 7, 0); break;
    case 3: n = add_ev(out, n, cap, 0, O_CMD, K_JS, 0, 0); n = add_ev(out, n, cap, 50 * MS, O_WAIT, 0, 0, 0); break;
    case 4: n = add_ev(out, n, cap, 0, O_POWER, 0, 0, 0); n = add_ev(out, n, cap, 1 * S, O_WAIT, 0, 0, 0); break;
    case 5: n = add_ev(out, n, cap, 0, O_CMD, K_CUSTOM_R, 0, 0); break;
    case 6:
        n = add_ev(out, n, cap, 0, O_CMD, K_GOTO_SEL, 4, 0);
        n = add_ev(out, n, cap, 3 * S, O_CMD, K_JS, 0, 0);
        n = add_ev(out, n, cap, 50 * MS, O_CMD, K_GOTO_SEL, 7, 0);
        n = add_ev(out, n, cap, 3 * S, O_CMD, K_B, 0, 0);
        n = add_ev(out, n, cap, 1500 * MS, O_WAIT, 0, 0, 0);
        break;
    case 7:
        n = add_ev(out, n, cap, 0, O_CMD, K_GOTO_SEL, 7, 0);
        n = add_ev(out, n, cap, 300 * MS, O_CMD, K_STOP, 0, 0);
        n = add_ev(out, n, cap, 0, O_CMD, K_GOTO_SEL, 4, 0);
        break;
    default: break;
    }
    return n;
}

/* Types the rules target: those of the 135's and the standard lens's replies, and any send (0). */
static const uint8_t TYPES[] = {0, 0, 0x05, 0x06, 0x05, 0x06, 0x01, 0x07, 0x08, 0x09, 0x0A, 0x0B, 0x0D, 0x10, 0x3F, 0x40, 0x02};

/* A field at the edges, per type: offset (type byte included) << 16 | value, xor if 0x100 (rogue_lens.h, ROGUE_FIELD).
 * The offsets are those lens_rx.c, txn.c (answers) and cmd.c (cmd_custom_poll) read. */
static uint32_t field(fz_rng_t *r, uint8_t type)
{
    static const uint8_t EDGES[] = {0x00, 0x01, 0x0D, 0x0E, 0x1F, 0x20, 0x21, 0x7F, 0x80, 0xFE, 0xFF, 0x08, 0x1C, 0x1D, '"'};
    uint32_t off, val = fz_chance(r, 2, 3) ? EDGES[fz_below(r, sizeof EDGES)] : fz_below(r, 256);
    switch (type) {
    case 0x05: {
        static const uint8_t O[] = {1, 2, 18, 19, 20, 27, 28, 61, 63, 65, 65, 65, 67};
        off = O[fz_below(r, sizeof O)];
        if (off == 65 && fz_chance(r, 1, 2)) return 65u << 16 | 0x100 | 0x08;   /* the button, toggled */
        break;
    }
    case 0x06: {
        static const uint8_t O[] = {3, 4, 8, 9, 10, 11, 40, 41, 42, 43};
        off = O[fz_below(r, sizeof O)];
        break;
    }
    case 0x07: off = fz_chance(r, 3, 4) ? 10 + fz_below(r, 2) : fz_below(r, 12); if (off == 10 && fz_chance(r, 1, 2)) val = 8; break;
    case 0x08: off = 1 + fz_below(r, 8); break;
    case 0x10: off = 1; val = fz_below(r, 3); break;
    case 0x3F: off = 2 + fz_below(r, 12); break;
    case 0x40: {
        static const uint8_t M[] = {'W', 'H', 'L', 'P', 'F', 'V', 'M'};
        off = 1 + fz_below(r, 3);
        if (off == 1) val = M[fz_below(r, sizeof M)];
        break;
    }
    default: off = fz_below(r, 24); break;
    }
    return off << 16 | val;
}

/* A length at the edges of the lens_rx.c minimums (MIN05 29, MIN06 12, have62 64, have64 66, have66 68; 0x08 MIN08;
 * 0x07 4; 0x10 2; 0x40 19, cmd_custom_poll), padded with one fill byte. */
static uint32_t length(fz_rng_t *r, uint8_t type)
{
    static const uint8_t FILL[] = {0x00, 0xFF, 0x08, 0x1D};
    uint32_t len;
    switch (type) {
    case 0x05: { static const uint8_t L[] = {28, 29, 30, 63, 64, 65, 66, 67, 68, 69}; len = L[fz_below(r, sizeof L)]; break; }
    case 0x06: { static const uint8_t L[] = {11, 12, 13, 39, 40, 41, 42, 43, 44}; len = L[fz_below(r, sizeof L)]; break; }
    case 0x07: len = 2 + fz_below(r, 12); break;
    case 0x08: len = 2 + fz_below(r, 9); break;
    case 0x10: len = 1 + fz_below(r, 2); break;
    case 0x40: len = 17 + fz_below(r, 4); break;
    default: len = 1 + fz_below(r, 80); break;
    }
    return FILL[fz_below(r, sizeof FILL)] << 8 | len;
}

/* A value read back from the NVS: the mark.c shape (position, direction), or with bits 24-31 non-zero, or
 * any. */
static uint32_t nvs_value(fz_rng_t *r)
{
    static const uint16_t POS[] = {0, 1, 5, 14000, 20000, 30000, 65530, 65535};
    static const uint8_t DIR[] = {0, 1, 2, 3, 0xFF};
    static const uint8_t HIGH[] = {0, 0, 0, 0, 0, 0, 1, 0x80, 0xFF};
    if (fz_chance(r, 1, 8)) return (uint32_t)fz_next(r);
    return (uint32_t)(fz_chance(r, 1, 2) ? POS[fz_below(r, sizeof POS / sizeof POS[0])] : fz_below(r, 65536)) |
           (uint32_t)DIR[fz_below(r, sizeof DIR)] << 16 | (uint32_t)HIGH[fz_below(r, sizeof HIGH)] << 24;
}

static uint32_t delay(fz_rng_t *r)
{
    static const uint32_t V[] = {100, 1000, 2000, 2100, 16700, 20000, 21000, 100000, 299000, 301000, 399000, 401000,
                                 501000, 999000, 1001000, 2001000, 8001000, 20001000};
    return fz_chance(r, 2, 3) ? V[fz_below(r, sizeof V / sizeof V[0])] : fz_below(r, 3 * S);
}

static uint32_t step_delay(fz_rng_t *r)
{
    static const uint32_t V[] = {1000, 2000, 2001, 3000, 10000, 16000, 100000, 300000, 2001000, 5000000, 9999999};
    return fz_chance(r, 3, 4) ? V[fz_below(r, sizeof V / sizeof V[0])] : fz_below(r, 10u * S);
}

static uint32_t dt_chaos(fz_rng_t *r)
{
    uint32_t q = fz_below(r, 10);
    if (q < 3) return 0;
    if (q < 6) return fz_below(r, 20 * MS);
    if (q < 9) return fz_below(r, 500 * MS);
    return fz_below(r, 5 * S);
}

/* One chaos event. The weights decrease in this order: timing and step delay, order, content, D2 and LENS_CS, the
 * announced type, the bus. `only_timing`: timing only. */
static size_t chaos(fz_rng_t *r, uint8_t *out, size_t n, size_t cap, bool only_timing)
{
    uint32_t dt = dt_chaos(r), q = fz_below(r, 100);
    uint8_t type = TYPES[fz_below(r, sizeof TYPES)];
    uint16_t count = (uint16_t)(fz_chance(r, 1, 4) ? 0 : 1 + fz_below(r, 3));
    if (only_timing) q = q % 3 == 0 ? 0 : q % 3 == 1 ? 12 : 36;
    if (q < 12) return add_ev(out, n, cap, dt, O_RULE, ROGUE_DELAY, (uint16_t)(type | count << 8), delay(r));
    if (q < 22) return add_ev(out, n, cap, dt, O_LATE, (uint8_t)(1 + fz_below(r, fz_chance(r, 1, 2) ? 3 : 60)), 0, step_delay(r));
    if (q < 25) return add_ev(out, n, cap, dt, O_RULE, ROGUE_LATE, (uint16_t)(type | count << 8), 1 + fz_below(r, 4));
    if (q < 28) return add_ev(out, n, cap, dt, O_RULE, ROGUE_DOUBLE, (uint16_t)(type | count << 8), fz_below(r, 30 * MS));
    if (q < 31) return add_ev(out, n, cap, dt, O_RULE, ROGUE_SWAP, (uint16_t)(type | 1u << 8), 0);
    if (q < 34) return add_ev(out, n, cap, dt, O_RULE, ROGUE_LOSS, (uint16_t)(type | count << 8), 0);
    if (q < 36) return add_ev(out, n, cap, dt, O_RULE, ROGUE_STORE, (uint16_t)type, 0);
    if (q < 44) return add_ev(out, n, cap, dt, O_CMD, (uint8_t)fz_below(r, K_N), (uint16_t)fz_below(r, 8), (uint32_t)fz_next(r));
    if (q < 47) return add_ev(out, n, cap, dt, O_INJ, 0, (uint16_t)fz_below(r, ROGUE_MEM), 0);
    if (q < 52) return add_ev(out, n, cap, dt, O_INJ, 1, (uint16_t)fz_below(r, N_TEMPLATES), 0);
    if (q < 60) return add_ev(out, n, cap, dt, O_RULE, ROGUE_FIELD, (uint16_t)(type | count << 8), field(r, type));
    if (q < 65) return add_ev(out, n, cap, dt, O_RULE, ROGUE_LENGTH, (uint16_t)(type | count << 8), length(r, type));
    if (q < 66) return add_ev(out, n, cap, dt, O_RULE, ROGUE_CLASS, (uint16_t)(type | count << 8), fz_below(r, 5));
    if (q < 68) return add_ev(out, n, cap, dt, O_CLEAR, 0, 0, 0);
    if (q < 74) {                                                  /* D2: a bounce under 2 ms, a drop */
        uint32_t w = fz_chance(r, 1, 2) ? fz_below(r, 2 * MS) : fz_chance(r, 1, 2) ? 2 * MS + fz_below(r, 400 * MS)
                                                                                    : 295 * MS + fz_below(r, 10 * MS);
        bool pw = fz_chance(r, 1, 3);
        n = add_ev(out, n, cap, dt, O_D2, 0, pw, 0);
        return add_ev(out, n, cap, w, O_D2, 1, pw, 0);
    }
    if (q < 78) return add_ev(out, n, cap, dt, O_LCS, (uint8_t)fz_below(r, 3), 0, 0);
    if (q < 79) return add_ev(out, n, cap, dt, O_POWER, (uint8_t)fz_below(r, 2), 0, 0);
    if (q < 80) return add_ev(out, n, cap, dt, O_STAY_POWERED, (uint8_t)fz_below(r, 4), 0, 0);
    if (q < 83) {                                                  /* a button press (P8) */
        static const uint32_t D[] = {300000, 999000, 1001000, 1500000, 2500000, 3999000, 4001000};
        uint32_t duration = fz_chance(r, 3, 4) ? D[fz_below(r, sizeof D / sizeof D[0])] : fz_below(r, 5 * S);
        uint32_t k = fz_below(r, 4);
        n = add_ev(out, n, cap, dt, O_BTN, 1, 0, 0);
        if (k == 1)                                                /* short 0x05 during the press */
            n = add_ev(out, n, cap, fz_below(r, duration / 2 + 1), O_RULE, ROGUE_LENGTH,
                       (uint16_t)(0x05 | (1 + fz_below(r, 60)) << 8), 29 + fz_below(r, 37));
        else if (k == 2)                                           /* 0x05 lost during the press, 0x06 flowing */
            n = add_ev(out, n, cap, fz_below(r, duration / 2 + 1), O_RULE, ROGUE_LOSS, (uint16_t)(0x05 | (100 + fz_below(r, 100)) << 8), 0);
        return add_ev(out, n, cap, k ? duration / 2 : duration, O_BTN, 0, 0, 0);
    }
    if (q < 85) return add_ev(out, n, cap, dt, O_RAILF, (uint8_t)fz_below(r, 2), (uint16_t)fz_below(r, 2), 0);
    if (q < 88) return add_ev(out, n, cap, dt, O_RULE, ROGUE_RAW, (uint16_t)(type | count << 8), (uint32_t)fz_next(r));
    if (q < 90) return add_ev(out, n, cap, dt, O_RULE, ROGUE_TRUNCATE, (uint16_t)(type | count << 8), 1 + fz_below(r, 12));
    if (q < 93) return add_ev(out, n, cap, dt, O_FATE, (uint8_t)fz_below(r, 2), (uint16_t)(type | (1 + fz_below(r, 2)) << 8),
                              1 + fz_below(r, 2));
    if (q < 94) return add_ev(out, n, cap, dt, O_BUSRX, 0, 0, 0);
    if (q < 95) return add_ev(out, n, cap, dt, O_NVS, (uint8_t)fz_below(r, 5), 0, nvs_value(r));
    if (q < 97) return add_ev(out, n, cap, dt, O_BUSTX, 0, 0, 0);
    {
        uint32_t v = (uint32_t)fz_next(r);
        if (fz_chance(r, 1, 2)) v = (v & ~0xFFu) | 0xF0;           /* a frame start */
        return add_ev(out, n, cap, dt, O_RAW, (uint8_t)fz_below(r, 4), (uint16_t)fz_below(r, 2), v);
    }
}

#if defined(FZ_HOST)
/* Bytes received over USB, as O_LINE events of at most 6 bytes: the first at `dt`, the following at once, or
 * sometimes a few milliseconds later (bytes arriving in several packets). */
static size_t bytes(fz_rng_t *r, uint8_t *out, size_t n, size_t cap, uint32_t dt, const uint8_t *o, size_t k)
{
    for (size_t i = 0; i < k; i += 6) {
        uint8_t c[6] = {0};
        size_t m = k - i < 6 ? k - i : 6;
        memcpy(c, o + i, m);
        n = add_ev(out, n, cap, i ? (fz_chance(r, 1, 8) ? fz_below(r, 3 * MS) : 0) : dt, O_LINE, (uint8_t)m,
                   (uint16_t)(c[0] | c[1] << 8), le32(c + 2));
    }
    return n;
}

static size_t line(fz_rng_t *r, uint8_t *out, size_t n, size_t cap, uint32_t dt)
{
    uint8_t o[320];
    return bytes(r, out, n, cap, dt, o, rhost_bytes(r, o, sizeof o));
}

/* Latency of the store holding its operations: around BSK_STORE_WRITE_MS (2 s), the deadline of js and jx. */
static uint32_t latency(fz_rng_t *r)
{
    static const uint32_t L[] = {0, 1000, 20000, 500000, 1999000, 2000000, 2001000, 3000000};
    return fz_chance(r, 3, 4) ? L[fz_below(r, sizeof L / sizeof L[0])] : fz_below(r, 3 * S);
}

/* A rogue-host case: the fuzz_session header and prefixes (their commands become their lines), then grammar lines and
 * arbitrary bytes (rogue_host.c) mixed with the fuzz_session chaos; bursts: a line awaiting its reply (CUSTOM, q, js,
 * jx), followed at once by others that the framing holds back until it is answered; and a driver's polling, reads at
 * 5 Hz (PROTOCOL.md § 1 rule 6: "the app reads f/e at 5 Hz"), while the lens misbehaves. The journal starts off two
 * times out of three, as on the board: LOG turns it on. */
size_t fz_gen(fz_rng_t *r, uint8_t *out, size_t cap)
{
    static const char *const DEFERRED[] = {"CUSTOM READ\n", "CUSTOM WRITE 10\n", "CUSTOM WRITE 21\n", "q\n", "js\n", "jx\n"};
    static const char *const PROBE[] = {"f\n", "e\n", "f\n", "e\n", "r\n", "o\n", "a\n", "j\n", "i\n", "t\n", "g\n", ":GP#",
                                        ":GI#", "c\n", "d\n"};
    uint8_t p = (uint8_t)fz_below(r, N_PREFIXES);
    size_t n = HDR;
    uint32_t k = 1 + fz_below(r, fz_chance(r, 1, 2) ? 12 : 60);
    memset(out, 0, HDR);
    out[0] = (uint8_t)(fz_chance(r, 1, 4) ? 1 : 0);
    if (p == 5 || p == 7 || p == 9) out[0] = 0;
    out[1] = (uint8_t)(fz_chance(r, 2, 3) ? 0 : 1 + fz_below(r, 2));
    out[2] = p;
    if (fz_chance(r, 1, 2)) n = add_ev(out, n, cap, 0, O_STORE, 1, 0, latency(r));
    if (fz_chance(r, 1, 3))
        n = add_ev(out, n, cap, 0, O_NVS, (uint8_t)(fz_chance(r, 3, 4) ? 1 : 2 + fz_below(r, 3)), 0, nvs_value(r));
    n = prefix(p, out, n, cap);
    for (uint32_t i = 0; i < k; i++) {
        uint32_t q = fz_below(r, 100);
        if (q < 40) {
            n = line(r, out, n, cap, dt_chaos(r));
        } else if (q < 50) {
            const char *d = DEFERRED[fz_below(r, sizeof DEFERRED / sizeof DEFERRED[0])];
            uint32_t j = 1 + fz_below(r, 4);
            n = bytes(r, out, n, cap, dt_chaos(r), (const uint8_t *)d, strlen(d));
            while (j--) n = line(r, out, n, cap, fz_chance(r, 1, 2) ? 0 : fz_below(r, 5 * MS));
        } else if (q < 53) {
            n = add_ev(out, n, cap, dt_chaos(r), O_STORE, (uint8_t)fz_below(r, 2), 0, latency(r));
        } else if (q < 63) {
            uint32_t j = 3 + fz_below(r, 20), step_us = fz_chance(r, 3, 4) ? 200 * MS : fz_below(r, 300 * MS);
            for (uint32_t m = 0; m < j; m++) {
                const char *d = PROBE[fz_below(r, sizeof PROBE / sizeof PROBE[0])];
                n = bytes(r, out, n, cap, m ? step_us : dt_chaos(r), (const uint8_t *)d, strlen(d));
            }
        } else {
            n = chaos(r, out, n, cap, false);
        }
    }
    return n;
}
#elif defined(FZ_COMMAND)
/* An arbitrary bsk_cmd_t: op from the enumeration, or outside it one time in forty; arg at the limits (positions,
 * CUSTOM's 0x30 + arg byte, the extremes of an int32_t) or any. CUSTOM gets an arg a line can produce one time in two;
 * an arg above INT32_MAX − 0x30 (where 0x30 + arg would overflow an int; bsk_session.h rejects an arg outside its
 * domain on entry, E_LIMIT; FZ5 of V1-defauts-contrats.md) is kept one time in two. A P1 finding stops the process:
 * the campaign runs in batches (RAPPORT.txt). */
static size_t cmdx(fz_rng_t *r, uint8_t *out, size_t n, size_t cap, uint32_t dt)
{
    static const uint16_t OUTSIDE[] = {12, 13, 15, 16, 255, 256, 0x7FFF, 0xFFFF};
    static const int32_t ARG[] = {INT32_MIN, INT32_MIN + 1, -65536, -65535, -2, -1, 0, 1, 2, 0x10, 0x12, 0x20, 0x21, 0x22,
                                  0x23, 0x2F, 0x30, 0x40, 0x7F, 0x80, 0xCF, 0xD0, 0xFF, 0x100, 0x110, 0x122, 13723, 13877,
                                  13878, 16384, 20000, 30983, 30984, 65535, 65536, INT32_MAX - 0x30, INT32_MAX - 0x2F,
                                  INT32_MAX};
    uint16_t op = fz_chance(r, 1, 40) ? OUTSIDE[fz_below(r, sizeof OUTSIDE / sizeof OUTSIDE[0])] : (uint16_t)fz_below(r, CMD_LENS_CUSTOM + 1);
    int32_t arg = fz_chance(r, 3, 4) ? ARG[fz_below(r, sizeof ARG / sizeof ARG[0])] : (int32_t)fz_next(r);
    if (op == CMD_LENS_CUSTOM) {
        if (fz_chance(r, 1, 2)) arg = fz_chance(r, 1, 3) ? -1 : (int32_t)(fz_below(r, 3) << 4 | fz_below(r, 3));
        else if (arg > INT32_MAX - 0x30 && fz_chance(r, 1, 2)) arg = 0x110;
    }
    return add_ev(out, n, cap, dt, O_CMDX, 0, op, (uint32_t)arg);
}

/* A secondary-harness case: a fuzz_session case, with arbitrary bsk_cmd_t mixed into its chaos. */
size_t fz_gen(fz_rng_t *r, uint8_t *out, size_t cap)
{
    uint8_t p = (uint8_t)fz_below(r, N_PREFIXES);
    size_t n = HDR;
    uint32_t k = 1 + fz_below(r, fz_chance(r, 1, 2) ? 8 : 40);
    memset(out, 0, HDR);
    out[0] = (uint8_t)(fz_chance(r, 1, 4) ? 1 : 0);
    if (p == 5 || p == 7 || p == 9) out[0] = 0;
    out[1] = (uint8_t)fz_below(r, 3);
    out[2] = p;
    n = prefix(p, out, n, cap);
    for (uint32_t i = 0; i < k; i++)
        n = fz_chance(r, 1, 4) ? cmdx(r, out, n, cap, dt_chaos(r)) : chaos(r, out, n, cap, false);
    return n;
}
#else
size_t fz_gen(fz_rng_t *r, uint8_t *out, size_t cap)
{
    uint8_t p = (uint8_t)fz_below(r, N_PREFIXES);
    size_t n = HDR;
    uint32_t k = 1 + fz_below(r, fz_chance(r, 1, 2) ? 8 : 40);
    bool only_timing;
    memset(out, 0, HDR);
    out[0] = (uint8_t)(fz_chance(r, 1, 4) ? 1 : 0);
    if (p == 5 || p == 7 || p == 9) out[0] = 0;                    /* CUSTOM, stop then goto, homing: the 135 */
    out[1] = (uint8_t)fz_below(r, 3);
    out[2] = p;
    only_timing = !out[0] && (p == 7 || fz_chance(r, 1, 8));
    if (!only_timing && fz_chance(r, 1, 3))                        /* the NVS read back at start */
        n = add_ev(out, n, cap, 0, O_NVS, (uint8_t)(fz_chance(r, 3, 4) ? 1 : 2 + fz_below(r, 3)), 0, nvs_value(r));
    n = prefix(p, out, n, cap);
    for (uint32_t i = 0; i < k; i++) n = chaos(r, out, n, cap, only_timing);
    return n;
}
#endif
