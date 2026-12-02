/* SESSION, TRANSACTION, MOTION and HOST against a minimal responder (sim/test/phy_script.c), each transition isolated;
 * motion against a scripted motor (motor()). Run by 4_Firmware/run.sh; each transition is also held by a mutant of
 * sim/test/mutations.txt.
 *
 * The responder returns only the messages this file gives it, and each one is cited. The lens traces of
 * 4_Firmware/traces are frozen captured data; a line of them is cited `full:<line>`, `astro-normal:<line>`,
 * `dump05:<line>`.
 *   - the Samyang 135: the templates of sim/sources135.c, copied from the lens traces of 4_Firmware/traces (each
 *     template cites its trace line in sources135.c); 5 ms delay, the fastest init response in the traces
 *     (full:8-9), 700 ms for the end of homing (astro-normal:241-251);
 *   - the Tamron F051: its 0x07, `07 01 03 70 00 00 01 03 00 A0 34 C1` (7_Docs/E-Mount/tamron.md § 1.2 and
 *     protocol.md § 7.7, the published fields of its first twelve bytes, the others zero; LensType2 is at
 *     offsets 9-10), and `10 01` (tamron.md § 3);
 *   - the 135's 0x3F name, for recognition by name only (t_name_3f): 7_Docs/E-Mount/samyang.md § 1.1
 *     (7_Docs/E-Mount/traces/firmware2_ring.txt lines 17-18), as the fake 135 returns it.
 * Otherwise no 0x3F: the traces have none, and the session tolerates its absence.
 * The Sony FE 24-105 G: its frames copied from the captures of 7_Docs/E-Mount/traces (see the Sony section,
 * below). */
#define _POSIX_C_SOURCE 200809L   /* setitimer, the duration guard */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "bsk_bench_core.h"
#include "bsk_host.h"
#include "bsk_journal.h"
#include "bsk_led.h"
#include "bsk_session.h"
#include "bsk_txn.h"
#include "../../components/session/drive.h"   /* 0x1D, AF bit, 0x1C */
#include "../../components/session/init.h"    /* the declaration to bench_core (t_stray_08) */
#include "../../components/session/lens_rx.h" /* the acks of an unread frame (t_unread_acks) */
#include "../../components/session/mark.h"    /* the mark's direction, which the snapshot does not publish */
#include "frame.h"
#include "phy_script.h"
#include "sources135.h"
#include "store_sim.h"

#define MS 1000u
#define T0 (1000u * MS)

static int checks, fails;

/* A machine that never gives control back is a failure, not a crash: the duration guard reports it like
 * a check (exit 1), and mutants.sh counts it killed. */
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

static const uint8_t TAMRON07[] = {0x07, 0x01, 0x03, 0x70, 0x00, 0x00, 0x01, 0x03, 0x00, 0xA0, 0x34, 0xC1};
static const uint8_t TAMRON10[] = {0x10, 0x01};
static const char NAME135[] = "SAMYANG AF 135mm F1.8";   /* samyang.md § 1.1 */

static bsk_session_params_t P;
static uint32_t refused0;

/* The published state changes, timestamped. */
typedef struct { uint64_t t; uint8_t state; } chg_t;
static chg_t chg[512];
static size_t n_chg;
static uint8_t last_state;
static chg_t mchg[512];     /* motion_state */
static size_t n_mchg;
static uint8_t last_mv;

typedef struct { bsk_ack_t a; uint64_t t; } ack_rec_t;
static ack_rec_t ACKS[256];
static size_t n_acks;
static uint32_t seq_n;

static bsk_status_t status(void)
{
    bsk_status_t s;
    bsk_session_status(&s);
    return s;
}

static void note_state(uint64_t t)
{
    bsk_ack_t a;
    bsk_status_t st = status();
    uint8_t s = st.session_state;
    if (s != last_state && n_chg < sizeof chg / sizeof chg[0]) chg[n_chg++] = (chg_t){t, s};
    last_state = s;
    while (bsk_session_ack(&a))
        if (n_acks < sizeof ACKS / sizeof ACKS[0]) ACKS[n_acks++] = (ack_rec_t){a, t};
    if (st.motion_state != last_mv && n_mchg < sizeof mchg / sizeof mchg[0]) mchg[n_mchg++] = (chg_t){t, st.motion_state};
    last_mv = st.motion_state;
}

static void run_to(uint64_t t_end)
{
    uint64_t prev = UINT64_MAX;
    unsigned same = 0;
    for (;;) {
        uint64_t t = ps_next(), ts = bsk_session_next();
        if (ts < t) t = ts;
        if (t > t_end) t = t_end;
        ps_run(t);
        bsk_session_step(t);
        note_state(t);
        if (t >= t_end) break;
        same = t == prev ? same + 1 : 0;
        prev = t;
        if (same > 100000) {   /* time stands still: a deadline never handled */
            CHECK(0, "time no longer advances at %llu µs", (unsigned long long)t);
            break;
        }
    }
}

static void run_for(uint64_t us) { run_to(ps_now() + us); }

/* Instant of the first entry into `state` from change `from`, 0 otherwise. */
static uint64_t entered(uint8_t state, size_t from)
{
    for (size_t i = from; i < n_chg; i++)
        if (chg[i].state == state) return chg[i].t;
    return 0;
}

static size_t chg_index_after(uint64_t t)
{
    size_t i = 0;
    while (i < n_chg && chg[i].t < t) i++;
    return i;
}

static long sent(size_t from, uint8_t cls, uint8_t type)
{
    for (size_t i = from; i < g_ps_n && i < PS_LOG_CAP; i++)
        if (g_ps_log[i].kind == PS_SEND && g_ps_log[i].frame.cls == cls && g_ps_log[i].frame.msg[0] == type) return (long)i;
    return -1;
}

static size_t count_sent(uint64_t t_from, uint64_t t_to, uint8_t type)
{
    size_t n = 0;
    for (size_t i = 0; i < g_ps_n && i < PS_LOG_CAP; i++)
        if (g_ps_log[i].kind == PS_SEND && g_ps_log[i].t >= t_from && g_ps_log[i].t < t_to && g_ps_log[i].frame.msg[0] == type) n++;
    return n;
}

static long act(size_t from, ps_act_kind_t kind)
{
    for (size_t i = from; i < g_ps_n && i < PS_LOG_CAP; i++)
        if (g_ps_log[i].kind == kind) return (long)i;
    return -1;
}

static uint64_t t_of(long i) { return i < 0 ? 0 : g_ps_log[i].t; }

/* The 0x03 sent since journal entry `from` all carry the aperture setpoint `code` at offsets 3-6,
 * little-endian, twice; at least one 0x03. */
static bool ap03_all(size_t from, uint16_t code)
{
    size_t n = 0;
    for (size_t i = from; i < g_ps_n && i < PS_LOG_CAP; i++) {
        const bsk_frame_t *f = &g_ps_log[i].frame;
        if (g_ps_log[i].kind != PS_SEND || f->msg[0] != 0x03) continue;
        if (f->msg[4] != (uint8_t)code || f->msg[5] != code >> 8 || f->msg[6] != (uint8_t)code || f->msg[7] != code >> 8)
            return false;
        n++;
    }
    return n > 0;
}

/* A silent lens, D2 present at T0: the session starts. */
static void boot(void)
{
    ps_init(T0);
    bsk_session_params_default(&P);
    store_sim_reset();                             /* no mark stored */
    bsk_session_init(&P);
    n_chg = 0;
    n_mchg = 0;
    n_acks = 0;
    last_state = SESSION_OFF;
    last_mv = MOTION_IDLE;
    refused0 = bsk_bench_refused();
}

static void answer_src(uint8_t type, src_id_t id, uint64_t delay_us)
{
    uint8_t m[BSK_MSG_MAX];
    size_t n = sources135_msg(id, m, sizeof m);
    ps_answer(type, m, n, delay_us);
}

/* The 135 of the traces: init responses, stream after the 0x0A, handshake. */
static void lens_135(void)
{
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
}

static void no_answer(uint8_t type) { g_ps.reply[type].len = 0; }

/* The position in the stream's 0x06, offsets 2-3. */
static void set_pos(uint16_t pos)
{
    g_ps.m06[3] = (uint8_t)pos;
    g_ps.m06[4] = (uint8_t)(pos >> 8);
}

/* The limits in the stream's 0x06, offsets 7-8 and 9-10. */
static void set_limits(uint16_t lo, uint16_t hi)
{
    g_ps.m06[8] = (uint8_t)lo;
    g_ps.m06[9] = (uint8_t)(lo >> 8);
    g_ps.m06[10] = (uint8_t)hi;
    g_ps.m06[11] = (uint8_t)(hi >> 8);
}

/* ─────────────────────────── TRANSACTION ─────────────────────────── */

static void pump(uint64_t t)
{
    bsk_phy_event_t e;
    ps_run(t);
    while (bsk_phy_poll(&e)) {
        bsk_txn_tick(e.t_us);         /* what fell due before the event first, like the session */
        bsk_txn_on_event(&e);
    }
    bsk_txn_tick(t);
}

/* TRANSACTION alone, without SESSION: no real instant given (bsk_txn_real at 0), no frame of the pair is late,
 * except in the cases that give it themselves. */
static void txn_boot(void)
{
    ps_init(T0);
    bsk_txn_loop(false);
    bsk_txn_ack();
    bsk_txn_samyang(false);
    bsk_txn_real(0);
}

/* A request's life: IDLE; WAIT once sent as a class 2 frame, the message as is, its deadline from the send; DONE on
 * the reply of its type only, a frame of another type leaving it waiting; IDLE once the reply is read. */
static void t_txn_done(void)
{
    const uint8_t q[] = {0x07, 0x00};
    uint8_t other[] = {0x05, 0, 0};
    printf("TRANSACTION: IDLE -> WAIT -> DONE -> IDLE\n");
    txn_boot();
    answer_src(0x07, SRC_R07, 5 * MS);
    CHECK(bsk_txn_state() == TXN_IDLE, "at start: IDLE");
    CHECK(bsk_txn_request(q, sizeof q, 300, ps_now()) == TXN_WAIT && bsk_txn_state() == TXN_WAIT, "request sent: WAIT");
    CHECK(g_ps_n == 1 && g_ps_log[0].frame.cls == 2 && g_ps_log[0].frame.len == 2 && g_ps_log[0].frame.msg[0] == 0x07,
          "a class 2 frame, the message as is");
    CHECK(bsk_txn_deadline() == T0 + 300 * MS, "deadline 300 ms after sending");
    ps_frame(1, other, sizeof other, T0 + 1 * MS);
    pump(T0 + 2 * MS);
    CHECK(bsk_txn_state() == TXN_WAIT, "a frame of another type does not end the request");
    pump(T0 + 5 * MS);
    CHECK(bsk_txn_state() == TXN_DONE && bsk_txn_reply()->msg[0] == 0x07 && bsk_txn_reply()->len == 35,
          "the reply of the same type: DONE, the reply readable");
    CHECK(bsk_txn_deadline() == UINT64_MAX, "outside WAIT, no deadline");
    bsk_txn_ack();
    CHECK(bsk_txn_state() == TXN_IDLE, "read: IDLE");
}

/* The response judged on its content (bsk_txn.h), on frames set by hand: what the frame carries beyond its length
 * is never read (the PHY copies only its bytes, phy_common.c, fr_decode: the rest of the buffer is stale); a 0x0B or
 * a 0x0A longer than the request is not its response; a masked 0x0A is, a 0x0A carrying a bit outside the request is
 * not. The requests are the board's (cmd.c, init.c), written by hand. */
static void t_txn_answers(void)
{
    static const uint8_t q40[19] = {0x40, 'P', 0xFA};
    static const uint8_t q0b[3] = {0x0B, 0x60, 0x00};
    static const uint8_t q0a[17] = {0x0A, 0xFF, 0x7F, 0, 0, 0, 0, 0, 0, 0x3F};
    bsk_phy_event_t e = {.kind = BSK_PHY_FRAME};
    printf("TRANSACTION: the reply judged on its content (0x40, 0x0B, 0x0A), nothing read beyond the frame\n");
    txn_boot();
    bsk_txn_samyang(BSK_BENCH_SAMYANG135);
    e.u.frame.cls = 2;
    CHECK(bsk_txn_request(q40, sizeof q40, 1000, ps_now()) == TXN_WAIT, "40 50 FA: WAIT");
    e.t_us = ps_now() + 1 * MS;
    memcpy(e.u.frame.msg, q40, 3);
    e.u.frame.len = 2;
    bsk_txn_on_event(&e);
    CHECK(bsk_txn_state() == TXN_WAIT, "0x40 of 2 bytes, 'P' FA in the buffer beyond: not the reply, WAIT");
    e.u.frame.len = 3;
    bsk_txn_on_event(&e);
    CHECK(bsk_txn_state() == TXN_DONE, "40 50 FA, 3 bytes: the reply (its length is judged by CMD_LENS_CUSTOM)");
    bsk_txn_ack();
    CHECK(bsk_txn_request(q0b, sizeof q0b, 300, ps_now()) == TXN_WAIT, "0B 60 00: WAIT");
    memcpy(e.u.frame.msg, (const uint8_t[]){0x0B, 0x60, 0x00, 0x00}, 4);
    e.u.frame.len = 4;
    bsk_txn_on_event(&e);
    CHECK(bsk_txn_state() == TXN_WAIT, "0B 60 00 00: one byte more, not the exact echo, WAIT");
    e.u.frame.len = 3;
    bsk_txn_on_event(&e);
    CHECK(bsk_txn_state() == TXN_DONE, "0B 60 00: the echo, DONE");
    bsk_txn_ack();
    CHECK(bsk_txn_request(q0a, sizeof q0a, 400, ps_now()) == TXN_WAIT, "0A FF 7F … 3F: WAIT");
    memcpy(e.u.frame.msg, q0a, sizeof q0a);
    e.u.frame.msg[17] = 0x00;
    e.u.frame.len = 18;
    bsk_txn_on_event(&e);
    CHECK(bsk_txn_state() == TXN_WAIT, "the echo and one more null byte: longer than the request, WAIT");
    e.u.frame.len = 17;
    e.u.frame.msg[3] = 0x01;
    bsk_txn_on_event(&e);
    CHECK(bsk_txn_state() == TXN_WAIT, "the echo and a bit of offset 2, absent from the request: WAIT");
    e.u.frame.msg[3] = 0x00;
    e.u.frame.msg[2] = 0x03;
    e.u.frame.msg[9] = 0x00;
    bsk_txn_on_event(&e);
    CHECK(bsk_txn_state() == TXN_DONE, "0A FF 03 … 00: the masked request, its bits within the request, DONE");
    bsk_txn_ack();
    bsk_txn_samyang(BSK_BENCH_OTHER);
}

/* A request without a reply fails E_TIMEOUT at its deadline, not a microsecond before. */
static void t_txn_timeout(void)
{
    const uint8_t q[] = {0x07, 0x00};
    printf("TRANSACTION: WAIT -> FAILED (E_TIMEOUT) at the deadline\n");
    txn_boot();
    (void)bsk_txn_request(q, sizeof q, 300, ps_now());
    pump(T0 + 300 * MS - 1);
    CHECK(bsk_txn_state() == TXN_WAIT, "300 ms minus 1 µs: still WAIT");
    pump(T0 + 300 * MS);
    CHECK(bsk_txn_state() == TXN_FAILED && bsk_txn_error() == E_TIMEOUT, "at 300 ms: FAILED, E_TIMEOUT");
}

/* A receive error costs only the frame (by design): the request waits for its response until its deadline. Only a
 * failed transmission of it ends it earlier. */
static void t_txn_phy_error(void)
{
    const uint8_t q[] = {0x07, 0x00};
    printf("TRANSACTION: a receive error does not end the request, its failed send does\n");
    txn_boot();
    answer_src(0x07, SRC_R07, 5 * MS);
    (void)bsk_txn_request(q, sizeof q, 300, ps_now());
    ps_run(T0 + 2 * MS);
    ps_error(E_FRAMING);
    pump(T0 + 2 * MS);
    CHECK(bsk_txn_state() == TXN_WAIT && bsk_txn_deadline() == T0 + 300 * MS, "E_FRAMING during WAIT: still WAIT");
    ps_error(E_BUS);
    pump(T0 + 3 * MS);
    CHECK(bsk_txn_state() == TXN_WAIT && bsk_txn_deadline() == T0 + 300 * MS, "E_BUS during WAIT: still WAIT");
    pump(T0 + 5 * MS);
    CHECK(bsk_txn_state() == TXN_DONE && bsk_txn_reply()->msg[0] == 0x07, "then its reply: DONE");
    bsk_txn_ack();
    no_answer(0x07);
    (void)bsk_txn_request(q, sizeof q, 300, ps_now());
    ps_error(E_FRAMING);
    pump(T0 + 300 * MS + 5 * MS - 1);
    CHECK(bsk_txn_state() == TXN_WAIT, "without reply, an error received: WAIT until its deadline");
    pump(T0 + 300 * MS + 5 * MS);
    CHECK(bsk_txn_state() == TXN_FAILED && bsk_txn_error() == E_TIMEOUT, "at its deadline: FAILED, E_TIMEOUT");
    bsk_txn_ack();
    g_ps.fail_sends = 1;
    CHECK(bsk_txn_request(q, sizeof q, 300, ps_now()) == TXN_FAILED && bsk_txn_error() == E_BUS && g_ps.fail_sends == 0,
          "its failed send: FAILED, E_BUS, at once");
}

/* No link retry: a request without a response is sent once, and ends at its deadline; the policy retry
 * is SESSION's. */
static void t_txn_no_retry(void)
{
    const uint8_t q[] = {0x07, 0x00};
    size_t n = 0;
    printf("TRANSACTION: no link retry, a request without reply goes out only once\n");
    txn_boot();
    (void)bsk_txn_request(q, sizeof q, 300, ps_now());
    pump(T0 + 300 * MS);
    pump(T0 + 700 * MS);
    pump(T0 + 2000 * MS);
    for (size_t i = 0; i < g_ps_n; i++) n += g_ps_log[i].kind == PS_SEND && g_ps_log[i].frame.msg[0] == 0x07;
    CHECK(n == 1, "a single send of the 0x07 in 2 s (%zu)", n);
    CHECK(bsk_txn_state() == TXN_FAILED && bsk_txn_error() == E_TIMEOUT, "FAILED, E_TIMEOUT, without a new try");
}

/* A request bench_core does not list (0x0C) fails E_FORBIDDEN without anything sent, and the refusal is counted:
 * bench_core is the last barrier before the lens. */
static void t_txn_forbidden(void)
{
    const uint8_t q[] = {0x0C, 0x00};
    uint32_t r0 = bsk_bench_refused();
    printf("TRANSACTION: IDLE -> FAILED, refusal by bench_core\n");
    txn_boot();
    CHECK(bsk_txn_request(q, sizeof q, 300, ps_now()) == TXN_FAILED && bsk_txn_error() == E_FORBIDDEN,
          "0x0C (not listed): FAILED, E_FORBIDDEN");
    CHECK(g_ps_n == 0 && bsk_bench_refused() == r0 + 1, "nothing sent, the refusal counted");
}

/* The loop: at each VD edge a 0x03 (21 bytes, without the 0x2F the traced board echoed) then a 0x04 (14 bytes), class
 * 1, under one sequence number, the next edge under the next one; nothing while the loop is stopped. The 0x1C is a
 * class 1 frame and opens no request. */
static void t_txn_loop(void)
{
    printf("TRANSACTION: the 0x03/0x04 loop at each VD, under one number; the 0x1C in class 1\n");
    txn_boot();
    bsk_phy_vd(60);
    g_ps_n = 0;
    /* An edge every 16.666 ms from T0, its pair finished 10.1 ms after it; each reading falls after the pair of one
     * edge and before the next. */
    pump(T0 + 27 * MS);
    CHECK(g_ps_n == 0, "loop stopped: nothing on the VD edge");
    bsk_txn_loop(true);
    CHECK(bsk_txn_loop_on(), "loop started");
    pump(T0 + 44 * MS);
    CHECK(g_ps_n == 2 && g_ps_log[0].frame.msg[0] == 0x03 && g_ps_log[1].frame.msg[0] == 0x04 &&
              g_ps_log[0].frame.cls == 1 && g_ps_log[1].frame.cls == 1 && g_ps_log[0].frame.len == 21 &&
              g_ps_log[1].frame.len == 14,
          "one edge: 0x03 (21 bytes, without the 0x2F echo) then 0x04 (14 bytes), class 1");
    CHECK(g_ps_n == 2 && g_ps_log[0].frame.seq == g_ps_log[1].frame.seq, "the pair under a single number");
    pump(T0 + 61 * MS);
    CHECK(g_ps_n == 4 && g_ps_log[2].frame.seq == (uint8_t)(g_ps_log[0].frame.seq + 1), "next edge: next number");
    CHECK(drive_stop() == E_OK && g_ps_n == 5 && g_ps_log[4].frame.cls == 1 && g_ps_log[4].frame.len == 1 &&
              g_ps_log[4].frame.msg[0] == 0x1C && bsk_txn_state() == TXN_IDLE,
          "0x1C: a class 1 frame, no request in flight");
    bsk_txn_loop(false);
    pump(T0 + 78 * MS);
    CHECK(g_ps_n == 5, "loop stopped: nothing more");
    bsk_phy_vd(0);
}

/* A field of the 0x04 set by the layer above, the other bits and bytes unchanged, held from one pair to the next
 * until it changes it. The loop's 0x04, type byte included: 04 00 00 19 81 00 00 3D 00 00 00 01 00 00;
 * byte 3 (offset 3, type excluded) with its bit 1: 0x83. */
static void t_txn_loop04(void)
{
    static const uint8_t m04[] = {0x04, 0x00, 0x00, 0x19, 0x83, 0x00, 0x00, 0x3D, 0x00, 0x00, 0x00, 0x01, 0x00, 0x00};
    printf("TRANSACTION: byte 3 of the 0x04 set by the layer above, bit by bit, held\n");
    txn_boot();
    bsk_phy_vd(60);
    bsk_txn_loop(true);
    bsk_txn_loop04(3, 0x02, 0xFF);                   /* only the mask counts: bit 1, not the others */
    g_ps_n = 0;
    pump(T0 + 27 * MS);                              /* after the pair of the first edge (26.8 ms) */
    CHECK(g_ps_n == 2 && g_ps_log[1].frame.len == 14 && !memcmp(g_ps_log[1].frame.msg, m04, sizeof m04),
          "the next 0x04: 04 00 00 19 83 00 00 3D 00 00 00 01 00 00 (byte 3: 0x%02X)", g_ps_log[1].frame.msg[4]);
    pump(T0 + 44 * MS);
    CHECK(g_ps_n == 4 && g_ps_log[3].frame.msg[4] == 0x83, "held on the next pair");
    bsk_txn_loop04(3, 0x02, 0x00);
    pump(T0 + 61 * MS);
    CHECK(g_ps_n == 6 && g_ps_log[5].frame.msg[4] == 0x81, "removed: 0x81, the v1's 0x04 (0x%02X)", g_ps_log[5].frame.msg[4]);
    bsk_txn_loop(false);
    bsk_phy_vd(0);
}

/* The pair at the NEX-7's phase. The first VD edge at T0 + 16666 µs (bsk_phy_vd(60) at T0), the 0x03 8600 µs after it,
 * the 0x04 at 10100 µs (7_Docs/E-Mount/protocol.md § 6.2), instants written by hand. */
#define VD1 (T0 + 16666u)

static size_t obs_n, obs_at;          /* reports received; the scripted PHY's journal at the last one */
static void obs(void)
{
    obs_n++;
    obs_at = g_ps_n;
}

/* The pair at its phase, to the microsecond (VD1 above): nothing before VD + 8600 µs, the 0x03 alone then, the 0x04
 * at VD + 10100 µs under the same number, the report right after it; the same at the next edge. */
static void t_txn_phase(void)
{
    printf("TRANSACTION: the 0x03 at VD + 8.6 ms, the 0x04 at VD + 10.1 ms, not before\n");
    txn_boot();
    bsk_phy_vd(60);
    bsk_txn_loop(true);
    obs_n = 0;
    bsk_txn_loop_observer(obs);
    g_ps_n = 0;
    pump(VD1);
    CHECK(g_ps_n == 0 && bsk_txn_next() == VD1 + 8600, "at the edge: nothing, the next deadline at +8600 µs");
    pump(VD1 + 8599);
    CHECK(g_ps_n == 0, "at +8599 µs: nothing");
    pump(VD1 + 8600);
    CHECK(g_ps_n == 1 && g_ps_log[0].frame.msg[0] == 0x03 && g_ps_log[0].t == VD1 + 8600 && bsk_txn_next() == VD1 + 10100,
          "at +8600 µs: the 0x03 alone; the next deadline at +10100 µs");
    pump(VD1 + 10099);
    CHECK(g_ps_n == 1 && obs_n == 0, "at +10099 µs: nothing more, no report");
    pump(VD1 + 10100);
    CHECK(g_ps_n == 2 && g_ps_log[1].frame.msg[0] == 0x04 && g_ps_log[1].t == VD1 + 10100 &&
              g_ps_log[1].frame.seq == g_ps_log[0].frame.seq,
          "at +10100 µs: the 0x04, under the 0x03's number");
    CHECK(obs_n == 1 && obs_at == 2 && bsk_txn_next() == UINT64_MAX, "the report after it; no more deadline");
    pump(VD1 + 16666 + 8599);
    CHECK(g_ps_n == 2, "next edge, +8599 µs: nothing");
    pump(VD1 + 16666 + 8600);
    pump(VD1 + 16666 + 10100);
    CHECK(g_ps_n == 4 && g_ps_log[2].t == VD1 + 16666 + 8600 && g_ps_log[3].t == VD1 + 16666 + 10100,
          "next edge: 0x03 at +8600, 0x04 at +10100");
    bsk_txn_loop(false);
    bsk_txn_loop_observer(NULL);
    bsk_phy_vd(0);
}

/* Between the 0x03 and the 0x04, nothing is sent: the 0x1C (bsk_txn_send) and a request held, behind the 0x04, in
 * order, before the report; the message attached after them goes after them, with the next pair: in this 0x04 it would
 * reach the lens ahead of the 0x1C, against the order of submission. */
static void t_txn_held(void)
{
    static const uint8_t q[] = {0x07, 0x00}, stop[] = {0x1C}, m1d[] = {0x1D, 0x56, 0x34, 0x00, 0x00};
    uint8_t r07[35] = {0x07};
    printf("TRANSACTION: between the 0x03 and the 0x04, the 0x1C and a request held, sent behind the 0x04\n");
    txn_boot();
    bsk_phy_vd(60);
    bsk_txn_loop(true);
    obs_n = 0;
    bsk_txn_loop_observer(obs);
    g_ps_n = 0;
    pump(VD1 + 9000);
    CHECK(g_ps_n == 1 && g_ps_log[0].frame.msg[0] == 0x03, "+9000 µs: the 0x03 has gone out");
    CHECK(bsk_txn_send(stop, sizeof stop) == E_OK && g_ps_n == 1, "the 0x1C: E_OK, held, nothing sent");
    CHECK(bsk_txn_request(q, sizeof q, 300, ps_now()) == TXN_WAIT && g_ps_n == 1 && bsk_txn_deadline() == UINT64_MAX,
          "the request: WAIT, held, without deadline as long as it has not gone out");
    bsk_txn_attach(m1d, sizeof m1d);
    ps_frame(2, r07, sizeof r07, ps_now() + 100);
    pump(VD1 + 9500);
    CHECK(bsk_txn_state() == TXN_WAIT, "a frame of its type before it goes out does not end it");
    ps_error(E_FRAMING);
    pump(VD1 + 9600);
    CHECK(bsk_txn_state() == TXN_WAIT && g_ps_n == 1 && obs_n == 0, "nor does a PHY error; still nothing sent");
    pump(VD1 + 10100);
    CHECK(g_ps_n == 4 && g_ps_log[1].frame.msg[0] == 0x04 && g_ps_log[1].frame.len == 14 &&
              g_ps_log[1].frame.seq == g_ps_log[0].frame.seq,
          "+10100 µs: the 0x04, under the 0x03's number, without the 1D attached after the 0x1C and the request");
    CHECK(g_ps_n == 4 && g_ps_log[2].frame.msg[0] == 0x1C && g_ps_log[2].frame.cls == 1 &&
              g_ps_log[2].frame.seq == (uint8_t)(g_ps_log[0].frame.seq + 1) && g_ps_log[3].frame.msg[0] == 0x07 &&
              g_ps_log[3].frame.cls == 2 && g_ps_log[3].frame.seq == (uint8_t)(g_ps_log[0].frame.seq + 2) &&
              g_ps_log[2].t == VD1 + 10100 && g_ps_log[3].t == VD1 + 10100,
          "then the 0x1C, then the request, in the order they were queued, next numbers");
    CHECK(obs_n == 1 && obs_at == 4, "the report after them");
    CHECK(bsk_txn_state() == TXN_WAIT && bsk_txn_deadline() == VD1 + 10100 + 300 * MS, "the deadline counted from its departure");
    ps_frame(2, r07, sizeof r07, ps_now() + 5 * MS);
    pump(VD1 + 10100 + 5 * MS);
    CHECK(bsk_txn_state() == TXN_DONE, "gone out, its reply ends it");
    bsk_txn_ack();
    CHECK(bsk_txn_send(stop, sizeof stop) == E_OK && g_ps_n == 5, "outside the interval, the 0x1C goes out at once");

    /* A held request replaces the previous one, held or in flight; the held 0x1C does not replace it. */
    pump(VD1 + 16666 + 9000);
    {
        const uint8_t q2[] = {0x08, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00};
        size_t n0 = g_ps_n;
        (void)bsk_txn_request(q, sizeof q, 300, ps_now());
        (void)bsk_txn_send(stop, sizeof stop);
        (void)bsk_txn_request(q2, sizeof q2, 400, ps_now());
        CHECK(g_ps_n == n0, "nothing sent in the interval");
        pump(VD1 + 16666 + 10100);
        CHECK(g_ps_n == n0 + 3 && g_ps_log[n0].frame.msg[0] == 0x04 && g_ps_log[n0 + 1].frame.msg[0] == 0x08 &&
                  g_ps_log[n0 + 2].frame.msg[0] == 0x1C && bsk_txn_deadline() == VD1 + 16666 + 10100 + 400 * MS,
              "the 0x04, the last request in place of the first, the 0x1C; its own deadline");
        CHECK(g_ps_log[n0].frame.len == 19 && !memcmp(g_ps_log[n0].frame.msg + 14, m1d, sizeof m1d),
              "this 0x04 carries the 1D attached to the previous pair, queued before what is held there");
    }
    /* The queue of held items: four, beyond that refused (E_BUSY), nothing lost of what is held. */
    pump(VD1 + 2 * 16666 + 9000);
    {
        size_t n0 = g_ps_n;
        bsk_err_t e[5];
        for (int i = 0; i < 5; i++) e[i] = bsk_txn_send(stop, sizeof stop);
        CHECK(e[0] == E_OK && e[3] == E_OK && e[4] == E_BUSY, "four 0x1C held, the fifth refused, E_BUSY");
        CHECK(bsk_txn_request(q, sizeof q, 300, ps_now()) == TXN_FAILED && bsk_txn_error() == E_BUSY,
              "a request, queue full: FAILED, E_BUSY");
        pump(VD1 + 2 * 16666 + 10100);
        CHECK(g_ps_n == n0 + 5 && g_ps_log[n0 + 4].frame.msg[0] == 0x1C, "the 0x04 then the four 0x1C");
    }
    bsk_txn_loop(false);
    bsk_txn_loop_observer(NULL);
    bsk_phy_vd(0);
}

/* No pair without a reason to go out: the loop stopped before the 0x03, then between the 0x03 and the 0x04
 * (nothing that was waiting for the 0x04 is sent, a held request ends in E_ABORTED without having been sent); the 0x03
 * failed, no 0x04, no report, and the attached message postponed to the next pair (bsk_txn_attach). */
static void t_txn_cancel(void)
{
    static const uint8_t stop[] = {0x1C}, m1d[] = {0x1D, 0x56, 0x34, 0x00, 0x00}, q[] = {0x07, 0x00};
    printf("TRANSACTION: loop stopped before the deadline, the pair does not go out; the 0x03 failed, no 0x04\n");
    txn_boot();
    bsk_phy_vd(60);
    bsk_txn_loop(true);
    obs_n = 0;
    bsk_txn_loop_observer(obs);
    g_ps_n = 0;
    pump(VD1 + 5000);
    bsk_txn_loop(false);
    CHECK(bsk_txn_next() == UINT64_MAX, "stopped before the 0x03: no more deadline");
    pump(VD1 + 16000);
    CHECK(g_ps_n == 0 && obs_n == 0, "neither 0x03 nor 0x04, no report");

    bsk_txn_loop(true);
    pump(VD1 + 16666 + 9000);
    CHECK(g_ps_n == 1 && g_ps_log[0].frame.msg[0] == 0x03, "restarted: the 0x03 of the next edge");
    (void)bsk_txn_send(stop, sizeof stop);
    CHECK(g_ps_n == 1, "the 0x1C held");
    CHECK(bsk_txn_request(q, sizeof q, 300, ps_now()) == TXN_WAIT && g_ps_n == 1, "the request held, WAIT");
    bsk_txn_loop(false);
    CHECK(g_ps_n == 1, "stopped between the two: neither the held 0x1C nor the held request goes out, no 0x04 will follow");
    CHECK(bsk_txn_state() == TXN_FAILED && bsk_txn_error() == E_ABORTED && bsk_txn_deadline() == UINT64_MAX,
          "the held request: FAILED, E_ABORTED, without deadline");
    bsk_txn_ack();
    pump(VD1 + 2 * 16666);
    CHECK(g_ps_n == 1 && obs_n == 0, "no 0x04, no report, nothing held sent afterwards");

    bsk_txn_loop(true);
    bsk_txn_attach(m1d, sizeof m1d);
    g_ps.fail_sends = 1;
    pump(VD1 + 3 * 16666 + 8600);                    /* the edge at VD1 + 2 × 16666, loop stopped: no pair */
    CHECK(g_ps_n == 1 && obs_n == 0 && bsk_txn_next() == UINT64_MAX,
          "the 0x03 failed: no report, nothing of the previous stop released; no more deadline");
    pump(VD1 + 4 * 16666);
    CHECK(g_ps_n == 1 && obs_n == 0, "and no 0x04 (std.c:426-427)");
    pump(VD1 + 4 * 16666 + 8600);
    pump(VD1 + 4 * 16666 + 10100);
    CHECK(g_ps_n == 3 && g_ps_log[2].frame.len == 19 && !memcmp(g_ps_log[2].frame.msg + 14, m1d, sizeof m1d) && obs_n == 1,
          "the next pair carries the attached message, as is; its report");
    CHECK(!bsk_txn_attach_failed(), "N2: the 0x03 failed, its 0x04 never tried: a deferral without sending, nothing recorded");
    pump(VD1 + 5 * 16666 + 10100);
    CHECK(g_ps_n == 5 && g_ps_log[4].frame.len == 14, "gone out once: the pair after, without it");
    pump(VD1 + 6 * 16666 + 8600);
    g_ps.fail_sends = 1;                             /* the 0x04 of the edge at VD1 + 6 × 16666, nothing attached */
    pump(VD1 + 6 * 16666 + 10100);
    CHECK(g_ps_n == 6 && g_ps_log[5].frame.msg[0] == 0x03 && g_ps.fail_sends == 0 && !bsk_txn_attach_failed(),
          "N2: a failed 0x04 that carries no message: nothing recorded for the message already gone out");
    bsk_txn_loop(false);
    bsk_txn_loop_observer(NULL);
    bsk_phy_vd(0);
}

/* The 0x03 sent, the 0x04 dropped outside its window: the step's real instant given by hand (bsk_txn_real), 2001 µs
 * after the 0x04's deadline. What was waiting for the 0x04 (the 0x1C, a request) goes in its place, in order, nothing
 * lost, nothing between the 0x03 and it; no report; the attached message stays, the next pair carries it. */
static void t_txn_window(void)
{
    static const uint8_t stop[] = {0x1C}, m1d[] = {0x1D, 0x56, 0x34, 0x00, 0x00}, q[] = {0x07, 0x00};
    bsk_txn_late_t l0 = bsk_txn_late(), l;
    printf("TRANSACTION: the 0x04 outside its window, dropped; what was waiting for it goes out, the attached message stays\n");
    txn_boot();
    bsk_phy_vd(60);
    bsk_txn_loop(true);
    obs_n = 0;
    bsk_txn_loop_observer(obs);
    bsk_txn_attach(m1d, sizeof m1d);
    g_ps_n = 0;
    bsk_txn_real(VD1 + 8600);
    pump(VD1 + 8600);
    CHECK(g_ps_n == 1 && g_ps_log[0].frame.msg[0] == 0x03, "the 0x03 at its deadline");
    CHECK(bsk_txn_send(stop, sizeof stop) == E_OK && bsk_txn_request(q, sizeof q, 300, ps_now()) == TXN_WAIT && g_ps_n == 1,
          "the 0x1C and the request held");
    bsk_txn_real(VD1 + 12101);
    pump(VD1 + 12101);
    l = bsk_txn_late();
    CHECK(g_ps_n == 3 && g_ps_log[1].frame.msg[0] == 0x1C && g_ps_log[2].frame.msg[0] == 0x07 && g_ps_log[2].frame.cls == 2 &&
              g_ps_log[1].frame.seq == g_ps_log[0].frame.seq && g_ps_log[2].frame.seq == (uint8_t)(g_ps_log[0].frame.seq + 1),
          "the 0x04 2001 µs after its deadline: dropped; the 0x1C then the request go out, in order, without 0x04");
    CHECK(l.n == l0.n + 1 && l.max_us >= 2001 && obs_n == 0, "one pair dropped, counted; no report");
    CHECK(!bsk_txn_attach_failed(), "N2: the 0x04 dropped outside its window was not tried: a deferral without sending");
    CHECK(bsk_txn_state() == TXN_WAIT && bsk_txn_deadline() == VD1 + 12101 + 300 * MS, "the request gone out, its deadline from there");
    CHECK(bsk_txn_send(stop, sizeof stop) == E_OK && g_ps_n == 4 && g_ps_log[3].frame.msg[0] == 0x1C,
          "a 0x1C requested afterwards goes out behind them, at once");
    bsk_txn_real(VD1 + 16666 + 10100);
    pump(VD1 + 16666 + 10100);
    CHECK(g_ps_n == 6 && g_ps_log[5].frame.msg[0] == 0x04 && g_ps_log[5].frame.len == 19 &&
              !memcmp(g_ps_log[5].frame.msg + 14, m1d, sizeof m1d) && obs_n == 1 && bsk_txn_late().n == l.n,
          "the next pair, on time, carries the attached message; its report");
    bsk_txn_loop(false);
    bsk_txn_loop_observer(NULL);
    bsk_phy_vd(0);
    bsk_txn_ack();
}

/* The frame at `i` of the scripted PHY's journal: a 0x04 carrying the 1D `m1d`; a 0x04 alone; a class 1 0x1C. */
static bool o4_1d(size_t i, const uint8_t *m1d)
{
    return i < g_ps_n && g_ps_log[i].frame.msg[0] == 0x04 && g_ps_log[i].frame.len == 19 && !memcmp(g_ps_log[i].frame.msg + 14, m1d, 5);
}

static bool o4_alone(size_t i) { return i < g_ps_n && g_ps_log[i].frame.msg[0] == 0x04 && g_ps_log[i].frame.len == 14; }

static bool o1c(size_t i) { return i < g_ps_n && g_ps_log[i].frame.msg[0] == 0x1C && g_ps_log[i].frame.cls == 1; }

/* The transmission order is the order of submission: a stop reaches the lens before a goto submitted after it. A
 * message attached while a held transmission is already waiting for the 0x04 does not go in that 0x04, ahead of it,
 * but with the next pair, behind it; attached before it within the interval, it goes in that 0x04, ahead of it. The
 * 0x04 it waits for sent, failed (E_BUS: it did not carry the message, nothing recorded, bsk_txn_attach_failed) or
 * dropped outside its window; the loop stopped between the two then restarted (the message stays, the held item is
 * lost, bsk_txn_loop): the next pair carries it. An edge every 16666 µs from T0, the pair at +8600 and +10100 µs. */
static void t_txn_after_held(void)
{
    static const uint8_t stop[] = {0x1C}, m1d[] = {0x1D, 0x56, 0x34, 0x00, 0x00};
    uint64_t v = VD1;
    size_t n0;
    printf("TRANSACTION: a message attached after a held send goes out after it, with the next pair\n");
    txn_boot();
    bsk_phy_vd(60);
    bsk_txn_loop(true);
    g_ps_n = 0;
    pump(v + 9000);
    CHECK(g_ps_n == 1 && bsk_txn_send(stop, sizeof stop) == E_OK && g_ps_n == 1, "the 0x03 gone out, the 0x1C held");
    bsk_txn_attach(m1d, sizeof m1d);
    pump(v + 10100);
    CHECK(g_ps_n == 3 && o4_alone(1) && o1c(2), "the 0x04 without the 1D attached after the 0x1C, then the 0x1C");
    v += 16666;
    pump(v + 10100);
    CHECK(g_ps_n == 5 && o4_1d(4, m1d), "the next pair carries the 1D, behind the 0x1C");

    v += 16666;                                      /* attached before the 0x1C within the interval: ahead of it */
    pump(v + 9000);
    n0 = g_ps_n;
    bsk_txn_attach(m1d, sizeof m1d);
    (void)bsk_txn_send(stop, sizeof stop);
    pump(v + 10100);
    CHECK(g_ps_n == n0 + 2 && o4_1d(n0, m1d) && o1c(n0 + 1), "attached before the 0x1C: in this 0x04, then the 0x1C");

    v += 16666;                                      /* the 0x04 failed */
    pump(v + 9000);
    n0 = g_ps_n;
    (void)bsk_txn_send(stop, sizeof stop);
    bsk_txn_attach(m1d, sizeof m1d);
    g_ps.fail_sends = 1;
    pump(v + 10100);
    CHECK(g_ps.fail_sends == 0 && g_ps_n == n0 + 1 && o1c(n0) && !bsk_txn_attach_failed(),
          "the failed 0x04 did not carry the 1D: nothing recorded (bsk_txn_attach_failed); the 0x1C goes out");
    v += 16666;
    pump(v + 10100);
    CHECK(g_ps_n == n0 + 3 && o4_1d(n0 + 2, m1d) && !bsk_txn_attach_failed(), "the next pair carries it, a single send");

    v += 16666;                                      /* the 0x04 dropped outside its window */
    pump(v + 9000);
    n0 = g_ps_n;
    (void)bsk_txn_send(stop, sizeof stop);
    bsk_txn_attach(m1d, sizeof m1d);
    bsk_txn_real(v + 12101);
    pump(v + 12101);
    CHECK(g_ps_n == n0 + 1 && o1c(n0) && !bsk_txn_attach_failed(), "the 0x04 dropped: the 0x1C goes out in its place");
    v += 16666;
    pump(v + 10100);
    CHECK(g_ps_n == n0 + 3 && o4_1d(n0 + 2, m1d), "the next pair carries the 1D");
    bsk_txn_real(0);

    v += 16666;                                      /* the loop stopped between the two, then restarted */
    pump(v + 9000);
    n0 = g_ps_n;
    (void)bsk_txn_send(stop, sizeof stop);
    bsk_txn_attach(m1d, sizeof m1d);
    bsk_txn_loop(false);
    bsk_txn_loop(true);
    v += 16666;
    pump(v + 10100);
    CHECK(g_ps_n == n0 + 2 && g_ps_log[n0].frame.msg[0] == 0x03 && o4_1d(n0 + 1, m1d),
          "restarted: the held 0x1C lost (bsk_txn_loop), the first pair carries the 1D");
    bsk_txn_loop(false);
    bsk_txn_attach(NULL, 0);
    bsk_phy_vd(0);
}

/* The transmission that follows the next 0x04 sent fails (E_BUS, nothing on the wire): that of what was waiting for
 * this 0x04. The hook removes itself after this 0x04, and passes each frame to the hook it replaces (fail04_next: the
 * scripted motor, or none). */
static void (*fail04_next)(const bsk_frame_t *f, uint64_t t);

static void fail_after_04(const bsk_frame_t *f, uint64_t t)
{
    if (fail04_next) fail04_next(f, t);
    if (f->cls != 1 || f->msg[0] != 0x04) return;
    g_ps.fail_sends = 1;
    g_ps.on_send = fail04_next;
}

static void fail_next_04(void)
{
    fail04_next = g_ps.on_send;
    g_ps.on_send = fail_after_04;
}

/* The outcome of a single held message, read at its place (bsk_txn_held_place, bsk_txn_held_end): pending until the
 * 0x04, then sent, or failed (the transmission following the 0x04: E_BUS), or abandoned with the loop (E_ABORTED,
 * nothing sent); outside the interval, or with the queue full, no place. A held request whose transmission fails behind
 * the 0x04 ends FAILED, E_BUS, at its departure, without waiting for its deadline, as on the direct path of this
 * failure (t_txn_phy_error, t_txn_forbidden). */
static void t_txn_held_end(void)
{
    static const uint8_t stop[] = {0x1C}, q[] = {0x07, 0x00};
    bsk_err_t e = E_FRAMING, e1 = E_FRAMING;
    uint64_t v = VD1;
    size_t n0;
    printf("TRANSACTION: the outcome of a message held at its place, gone out, failed, abandoned; the held request failed\n");
    txn_boot();
    bsk_phy_vd(60);
    bsk_txn_loop(true);
    g_ps_n = 0;
    CHECK(bsk_txn_send(stop, sizeof stop) == E_OK && g_ps_n == 1 && bsk_txn_held_place() == BSK_TXN_SENT,
          "outside the interval: the 0x1C gone out, no place");
    pump(v + 9000);
    CHECK(g_ps_n == 2 && bsk_txn_send(stop, sizeof stop) == E_OK && bsk_txn_held_place() == 0 && !bsk_txn_held_end(0, &e),
          "the 0x03 gone out: a 0x1C held at place 0, pending");
    CHECK(bsk_txn_send(stop, sizeof stop) == E_OK && bsk_txn_held_place() == 1 && !bsk_txn_held_end(1, &e),
          "a second one at place 1, pending");
    pump(v + 10099);
    CHECK(g_ps_n == 2 && !bsk_txn_held_end(0, &e) && !bsk_txn_held_end(1, &e), "+10099 µs: nothing sent, both pending");
    fail_next_04();
    pump(v + 10100);
    CHECK(g_ps.fail_sends == 0 && g_ps_n == 4 && o4_alone(2) && o1c(3) && bsk_txn_held_end(0, &e) && e == E_BUS &&
              bsk_txn_held_end(1, &e1) && e1 == E_OK,
          "+10100 µs: the 0x04, the first 0x1C failed (E_BUS), the second gone out (E_OK)");
    CHECK(bsk_txn_send(stop, sizeof stop) == E_OK && g_ps_n == 5 && bsk_txn_held_place() == BSK_TXN_SENT,
          "outside the interval again: gone out, no place");

    v += 16666;                                      /* the loop stopped before the 0x04 */
    pump(v + 9000);
    n0 = g_ps_n;
    CHECK(bsk_txn_send(stop, sizeof stop) == E_OK && bsk_txn_held_place() == 0 && !bsk_txn_held_end(0, &e), "held, place 0");
    bsk_txn_loop(false);
    CHECK(bsk_txn_held_end(0, &e) && e == E_ABORTED && g_ps_n == n0, "the loop stopped: E_ABORTED, nothing sent");
    bsk_txn_loop(true);

    v += 2 * 16666;                                  /* the queue full */
    pump(v + 9000);
    for (uint8_t k = 0; k < 4; k++) (void)bsk_txn_send(stop, sizeof stop);
    CHECK(bsk_txn_held_place() == 3 && bsk_txn_send(stop, sizeof stop) == E_BUSY && bsk_txn_held_place() == BSK_TXN_SENT,
          "the fourth at place 3; the fifth refused, E_BUSY, no place");
    pump(v + 10100);

    v += 16666;                                      /* the held request, its transmission failed behind the 0x04 */
    pump(v + 9000);
    n0 = g_ps_n;
    CHECK(bsk_txn_request(q, sizeof q, 300, ps_now()) == TXN_WAIT && g_ps_n == n0, "the request held, WAIT");
    fail_next_04();
    pump(v + 10100);
    CHECK(g_ps.fail_sends == 0 && g_ps_n == n0 + 1 && o4_alone(n0) && bsk_txn_state() == TXN_FAILED && bsk_txn_error() == E_BUS,
          "+10100 µs: the 0x04 gone out, the request failed behind it: FAILED, E_BUS, at its departure");
    bsk_txn_ack();
    bsk_txn_loop(false);
    bsk_phy_vd(0);
}

/* The 0x03 and 0x04 sent since journal entry `from`: how many carry the AF bit, how many 0x04
 * carry a 0x1D. */
static void count_af_1d(size_t from, size_t *af, size_t *n1d)
{
    *af = *n1d = 0;
    for (size_t i = from; i < g_ps_n; i++) {
        const bsk_frame_t *f = &g_ps_log[i].frame;
        if (g_ps_log[i].kind != PS_SEND) continue;
        if (f->msg[0] == 0x03 && (f->msg[13] & 0x10)) (*af)++;
        if (f->msg[0] == 0x04 && f->len == 19 && f->msg[14] == 0x1D) (*n1d)++;
    }
}

/* A goto's 0x1D rides in the 0x04 of the next pair, under the 0x03's number, with the AF bit on exactly 30 pairs,
 * through bench_core; a stop is a lone class 1 0x1C, and a setpoint that has not left is dropped with its AF bit. A
 * pair carrying the 0x1D that fails is never answered by a 0x1C: the same 0x1D goes in the next pair, and a 0x04 tried
 * and failed is recorded for MOTION. Stopping the loop forgets the setpoint and the AF bit. */
static void t_txn_goto(void)
{
    static const uint8_t m1d[] = {0x1D, 0x56, 0x34, 0x00, 0x00};
    size_t af, n1d, from;
    uint32_t r0 = bsk_bench_refused();
    printf("TRANSACTION: 0x1D attached to the 0x04, AF bit held 30 pairs, 0x1C stop, failed pair deferred, loop stopped\n");
    txn_boot();
    bsk_phy_vd(60);
    bsk_txn_loop(true);
    pump(T0 + 17 * MS);
    from = g_ps_n;
    drive_goto(0x3456);
    CHECK(g_ps_n == from, "nothing is sent on queueing");
    pump(T0 + 34 * MS);
    CHECK(g_ps_n == from + 2 && g_ps_log[from].frame.msg[0] == 0x03 && (g_ps_log[from].frame.msg[13] & 0x10) &&
              g_ps_log[from].frame.len == 21,
          "the next pair: 0x03 with the AF bit (offset 12, bit 4, std.c:407-408)");
    CHECK(g_ps_n == from + 2 && g_ps_log[from + 1].frame.len == 19 && g_ps_log[from + 1].frame.msg[0] == 0x04 &&
              g_ps_log[from + 1].frame.cls == 1 && !memcmp(g_ps_log[from + 1].frame.msg + 14, m1d, sizeof m1d) &&
              g_ps_log[from + 1].frame.seq == g_ps_log[from].frame.seq,
          "0x04 then 1D 56 34 00 00 in the same frame (unit 0, mode 0, std.c:568), under the 0x03's number");
    pump(T0 + 700 * MS);
    count_af_1d(from, &af, &n1d);
    CHECK(af == 30 && n1d == 1, "AF bit on exactly 30 pairs (%zu), a single 0x1D (%zu)", af, n1d);
    CHECK(bsk_bench_refused() == r0, "the 0x04 + 0x1D frame passes bench_core");

    from = g_ps_n;
    drive_goto(0x3456);
    CHECK(drive_stop() == E_OK && g_ps_n == from + 1 && g_ps_log[from].frame.len == 1 &&
              g_ps_log[from].frame.msg[0] == 0x1C && g_ps_log[from].frame.cls == 1,
          "stop: 0x1C alone, in class 1");
    pump(T0 + 800 * MS);
    count_af_1d(from, &af, &n1d);
    CHECK(af == 0 && n1d == 0, "after the stop: neither the setpoint that never left nor the AF bit (%zu, %zu)", n1d, af);

    /* The pair carrying the 0x1D fails, twice: its 0x03 (the 0x04 does not go without it), then the 0x04 of the next one
     * (E_BUS: possibly partly sent). Neither a 0x1C nor a lost setpoint: the same 0x1D in the pair after (by
     * design: an absolute position is resent). The AF bit is counted only by the pairs sent: 30,
     * and the 0x03 of the pair whose 0x04 failed carries it too, 31 in all. An edge every 16666 µs from T0: at
     * T0 + 799.97 ms (0x03 at 808.57), 816.63 ms (0x03 at 825.23, 0x04 at 826.73), 833.30 ms (0x04 at 843.40). */
    from = g_ps_n;
    drive_goto(0x3456);
    g_ps.fail_sends = 1;                              /* the 0x03 of the edge at 799.97 ms */
    pump(T0 + 826 * MS);                              /* the 0x03 of the edge at 816.63 ms goes out */
    CHECK(g_ps.fail_sends == 0 && g_ps_n == from + 1 && g_ps_log[from].frame.msg[0] == 0x03, "a failed 0x03, the next one gone out");
    CHECK(!bsk_txn_attach_failed(), "N2: the 0x03 failed, its 0x04 never tried: nothing recorded");
    g_ps.fail_sends = 1;                              /* its 0x04 */
    pump(T0 + 844 * MS);
    count_af_1d(from, &af, &n1d);
    CHECK(sent(from, 1, 0x1C) < 0 && g_ps.fail_sends == 0, "the pair that carries the 0x1D failed, twice: no 0x1C");
    CHECK(bsk_txn_attach_failed() && drive_goto_failed(),
          "N2: the 0x04 that carries the 0x1D tried and failed (maybe gone out): recorded, read by MOTION");
    CHECK(n1d == 1 && g_ps_n == from + 3 && g_ps_log[g_ps_n - 1].frame.msg[0] == 0x04 &&
              !memcmp(g_ps_log[g_ps_n - 1].frame.msg + 14, m1d, sizeof m1d),
          "the pair after, gone out, carries the same 0x1D (std.c:568)");
    pump(T0 + 1400 * MS);
    count_af_1d(from, &af, &n1d);
    CHECK(af == 31 && n1d == 1, "AF bit: 30 pairs gone out and the 0x03 alone (%zu), a single 0x1D gone out (%zu)", af, n1d);
    CHECK(drive_goto_failed(), "N2: still recorded once the deferred 0x1D has gone out");

    from = g_ps_n;
    drive_goto(0x3456);
    CHECK(!drive_goto_failed(), "N2: a new queueing starts from a single send");
    bsk_txn_loop(false);
    drive_forget();                   /* MOTION's forget, after the loop is stopped, like the session */
    bsk_txn_loop(true);
    pump(T0 + 1600 * MS);
    count_af_1d(from, &af, &n1d);
    CHECK(g_ps_n > from && af == 0 && n1d == 0, "loop stopped then restarted: the setpoint and the AF bit are forgotten");
    bsk_phy_vd(0);
}

/* The AF bit over 30 pairs (7_Docs/E-Mount/protocol.md § 7.3) when the goto is submitted between the 0x03 and the 0x04:
 * with nothing held, the 0x1D goes in that 0x04, whose 0x03 already went without the bit; behind a held 0x1C, it is
 * postponed to the next pair with the bit; submitted again within the interval, the bit of the previous goto still set,
 * this 0x03 sent before the submission does not count either: the 30 pairs are counted from the submission. The direct
 * case, outside the interval, is t_txn_goto. An edge every 16666 µs from T0, the pair at +8600 and +10100 µs. */
static void t_txn_goto_between(void)
{
    static const uint8_t stop[] = {0x1C}, m1d[] = {0x1D, 0x56, 0x34, 0x00, 0x00};
    size_t af, n1d, from;
    uint64_t v = VD1;
    printf("TRANSACTION: AF bit held 30 pairs, the goto queued between the 0x03 and the 0x04, direct, deferred, re-queued\n");
    txn_boot();
    bsk_phy_vd(60);
    bsk_txn_loop(true);

    pump(v + 9000);                                  /* the 0x03 sent, nothing held */
    from = g_ps_n;
    drive_goto(0x3456);
    pump(v + 10100);
    CHECK(g_ps_n == from + 1 && o4_1d(from, m1d), "queued between the 0x03 and the 0x04, nothing held: the 0x1D in this 0x04");
    v += 40 * 16666;
    pump(v);
    count_af_1d(from, &af, &n1d);
    CHECK(af == 30 && n1d == 1, "in this 0x04: AF bit on 30 pairs since queueing (%zu), a single 0x1D (%zu)", af, n1d);

    pump(v + 9000);                                  /* behind a held 0x1C */
    from = g_ps_n;
    CHECK(bsk_txn_send(stop, sizeof stop) == E_OK && g_ps_n == from, "the 0x03 gone out, the 0x1C held");
    drive_goto(0x3456);
    pump(v + 10100);
    CHECK(g_ps_n == from + 2 && o4_alone(from) && o1c(from + 1), "deferred: this 0x04 without the 0x1D, then the 0x1C");
    v += 16666;
    pump(v + 10100);
    CHECK(g_ps_n == from + 4 && g_ps_log[from + 2].frame.msg[0] == 0x03 && (g_ps_log[from + 2].frame.msg[13] & 0x10) &&
              o4_1d(from + 3, m1d),
          "the next pair: the 0x03 with the AF bit, the 0x04 with the 0x1D");
    v += 40 * 16666;
    pump(v);
    count_af_1d(from, &af, &n1d);
    CHECK(af == 30 && n1d == 1, "deferred: AF bit on 30 pairs since queueing (%zu), a single 0x1D (%zu)", af, n1d);

    drive_goto(0x3456);                              /* direct, then resubmitted 10 pairs later in the interval */
    v += 10 * 16666;
    pump(v + 9000);
    CHECK(g_ps_log[g_ps_n - 1].frame.msg[0] == 0x03 && (g_ps_log[g_ps_n - 1].frame.msg[13] & 0x10),
          "the 0x03 gone out with the bit of the previous goto");
    from = g_ps_n;
    drive_goto(0x3456);
    pump(v + 10100);
    CHECK(g_ps_n == from + 1 && o4_1d(from, m1d), "re-queued: the 0x1D in this 0x04");
    v += 40 * 16666;
    pump(v);
    count_af_1d(from, &af, &n1d);
    CHECK(af == 30 && n1d == 1, "re-queued: AF bit on 30 pairs since queueing (%zu), a single 0x1D (%zu)", af, n1d);
    bsk_txn_loop(false);
    drive_forget();
    bsk_phy_vd(0);
}

/* The sequence number runs from 0 to 0xEF, then wraps to 0, like the lens's (7_Docs/E-Mount/protocol.md § 3.4). */
static void t_txn_seq(void)
{
    const uint8_t q[] = {0x07, 0x00};
    int wrapped = 0;
    printf("TRANSACTION: sequence number from 0 to 0xEF (link.c:seq_advance)\n");
    txn_boot();
    for (int i = 0; i < 0x200; i++) {
        (void)bsk_txn_request(q, sizeof q, 1, ps_now());
        bsk_txn_ack();
        if (i && g_ps_log[i].frame.seq != (uint8_t)(g_ps_log[i - 1].frame.seq + 1)) {
            wrapped += g_ps_log[i - 1].frame.seq == 0xEF && g_ps_log[i].frame.seq == 0;
            CHECK(g_ps_log[i - 1].frame.seq == 0xEF && g_ps_log[i].frame.seq == 0, "after 0x%02X: 0x%02X",
                  g_ps_log[i - 1].frame.seq, g_ps_log[i].frame.seq);
        }
    }
    CHECK(wrapped >= 2, "the number wraps to 0 after 0xEF");
}

/* ─────────────────────────── SESSION ─────────────────────────── */

static uint32_t cmd(bsk_cmd_op_t op, int32_t arg);

/* OFF with D2 absent: 10 s without anything on the wire, no frame, no BODY_CS, no rail, no VD. Without a lens the
 * board drives nothing. */
static void t_off(void)
{
    printf("OFF: D2 absent, no communication (E1)\n");
    boot();
    run_for(10000 * MS);
    CHECK(g_ps_n == 0, "10 s without D2: no frame, no BODY_CS, no rail, no VD");
    CHECK(status().session_state == SESSION_OFF, "OFF");
}

/* Start of a freshly powered lens, the 135 of the traces, without 0x3F. Init done, READY without the driver's
 * homing; the limits are those of the traces' 0x06, offsets 7-10: 31 36 12 78, 13873 / 30738 (dump05:11),
 * tightened by 5 steps: 13878 / 30733. */
static void t_cold_start(void)
{
    long i01, i10, i10r, i, i1c;
    uint64_t t01;
    bsk_status_t s;
    printf("startup: POWERING, handshake, IDENTIFYING, init, loop with the 0x10, READY\n");
    boot();
    lens_135();
    ps_presence(true);
    run_for(1 * MS);
    CHECK(entered(SESSION_POWERING, 0) == T0, "D2 present: POWERING at once");
    i = act(0, PS_RAIL);
    CHECK(i >= 0 && g_ps_log[i].rail == BSK_RAIL_LOGIC && g_ps_log[i].on && t_of(i) == T0, "logic rail first");
    run_for(3000 * MS);
    i = act((size_t)(i + 1), PS_RAIL);
    CHECK(i >= 0 && g_ps_log[i].rail == BSK_RAIL_MOTOR && g_ps_log[i].on && t_of(i) == T0 + 50 * MS, "motor rail 50 ms after");
    i = act(0, PS_VD);
    CHECK(i >= 0 && g_ps_log[i].hz == 60 && t_of(i) == T0 + 100 * MS, "VD at 60 Hz 50 ms after");
    i = act(0, PS_BODY_CS);
    CHECK(i >= 0 && !g_ps_log[i].on && t_of(i) == T0 + 100 * MS, "handshake: BODY_CS low");
    i = act((size_t)(i + 1), PS_BODY_CS);
    CHECK(i >= 0 && g_ps_log[i].on && t_of(i) == T0 + 115 * MS, "BODY_CS high 15 ms after");
    i = act((size_t)(i + 1), PS_BODY_CS);
    CHECK(i >= 0 && !g_ps_log[i].on && t_of(i) == T0 + 115 * MS + 1100 + 3 * MS, "BODY_CS low 3 ms after LENS_CS high");
    i01 = sent(0, 2, 0x01);
    t01 = t_of(i01);
    CHECK(i01 >= 0 && t01 == T0 + 115 * MS + 2200 + 3 * MS, "0x01 on the drop of LENS_CS");
    CHECK(entered(SESSION_IDENTIFYING, 0) == t01, "IDENTIFYING with the 0x01");
    CHECK(count_sent(0, t01, 0x03) == 0, "no loop before the 0x01");
    {
        /* the 0x3F unanswered, resent as is, three sends in total */
        static const uint8_t order[] = {0x01, 0x07, 0x3F, 0x3F, 0x3F, 0x08, 0x0B, 0x09, 0x0D, 0x10, 0x0A};
        size_t k = 0;
        for (size_t j = 0; j < g_ps_n; j++)
            if (g_ps_log[j].kind == PS_SEND && g_ps_log[j].frame.cls == 2) {
                CHECK(k < sizeof order && g_ps_log[j].frame.msg[0] == order[k], "request %zu: 0x%02X", k,
                      g_ps_log[j].frame.msg[0]);
                k++;
            }
        CHECK(k == sizeof order, "the init requests, in the v1's order, the 0x3F three times, and nothing else (%zu)", k);
    }
    i = sent(0, 2, 0x08);
    CHECK(i >= 0 && g_ps_log[i].frame.msg[1] == 0x06, "0x08: flags 06, Samyang recognized by its LensType2");
    CHECK(i >= 0 && sent(0, 2, 0x3F) >= 0 && t_of(i) == t_of(sent(0, 2, 0x3F)) + 3 * 300 * MS,
          "0x3F without reply: resent at each deadline, 300 ms, then 0x08 at the third one's deadline");
    i10 = sent(0, 2, 0x10);
    i10r = sent(0, 2, 0x0A);
    CHECK(i10 >= 0 && g_ps_log[i10].frame.msg[1] == 0x1F, "0x10 1F");
    CHECK(i10 >= 0 && i10r >= 0 && count_sent(t_of(i10), t_of(i10r), 0x03) >= 30,
          "the loop runs during the 0x10, started with it (Samyang recognized)");
    i1c = sent(0, 1, 0x1C);
    CHECK(i10r >= 0 && i1c < 0 && entered(SESSION_HOMING, 0) == 0 && entered(SESSION_READY, 0) > t_of(i10r) &&
              entered(SESSION_READY, 0) < t_of(i10r) + 100 * MS,
          "init done: READY at the first 0x05, without the driver's homing (no 0x1C, no HOMING; lensctl.c:232)");
    CHECK(sent(0, 2, 0x40) < 0 && sent(0, 1, 0x40) < 0, "no 0x40 frame");
    CHECK(ap03_all(0, 0x11BF), "each 0x03 carries BF 11 BF 11 at offsets 3-6: f/1.8 of each session (std.c:123, B2 11), "
          "brought down to the minimum of the 0x08 range, BF 11");
    s = status();
    CHECK(s.session_state == SESSION_READY && s.last_error == E_OK, "READY");
    CHECK(s.focus_min == 13878 && s.focus_max == 30733, "limits: the 0x06, offsets 7-10, 31 36 12 78, ± 5 steps (%d / %d)",
          (int)s.focus_min, (int)s.focus_max);
    CHECK(s.capabilities & CAP_LIMITS_REPORTED, "CAP_LIMITS_REPORTED: the limits announced by the lens, read in the 0x06");
    CHECK(s.position_valid && s.focus_position == 14623, "position published: that of the 0x06 (dump05:11, 14623)");
    CHECK(s.lens_id_product == 8 && s.lens_name[0] == 0, "identity: LensType2 8; no name without 0x3F");
    CHECK(bsk_bench_refused() == refused0, "no frame refused by bench_core");
}

/* The limits reread at each valid 0x06, offsets 7-10, with the position; a 0x06 shorter than 12 bytes refreshes
 * nothing; without a 0x06, every target is refused. Each limit tightened by 5 steps; a limit published at 0 or at
 * 65535 does not overflow. Test values, with no other source. */
static void t_limits_06(void)
{
    bsk_status_t s;
    uint32_t q;
    printf("limits: the 0x06, offsets 7-10, followed when they change; too-short 0x06 ignored; without 0x06, everything refused\n");
    boot();
    lens_135();
    ps_presence(true);
    run_for(3000 * MS);
    s = status();
    CHECK(s.session_state == SESSION_READY && s.position_valid && s.focus_min == 13878 && s.focus_max == 30733,
          "READY, limits from the 0x06 of the traces, ± 5 steps (%d / %d)", (int)s.focus_min, (int)s.focus_max);
    set_limits(15000, 20000);
    set_pos(16000);
    run_for(100 * MS);
    s = status();
    CHECK(s.focus_min == 15005 && s.focus_max == 19995 && s.focus_position == 16000, "limits and position followed (%d / %d, %d)",
          (int)s.focus_min, (int)s.focus_max, (int)s.focus_position);
    q = cmd(CMD_FOCUS_GOTO, 15000);
    CHECK(n_acks > 0 && ACKS[n_acks - 1].a.seq == q && ACKS[n_acks - 1].a.reason == E_LIMIT, "at the published limit 15000: E_LIMIT");
    q = cmd(CMD_FOCUS_GOTO, 20000);
    CHECK(n_acks > 0 && ACKS[n_acks - 1].a.seq == q && ACKS[n_acks - 1].a.reason == E_LIMIT, "at the published limit 20000: E_LIMIT");
    set_limits(15100, 20100);
    set_pos(16100);
    g_ps.n06 = 11;                                  /* the second limit cut off: too short */
    run_for(100 * MS);
    s = status();
    CHECK(s.focus_min == 15005 && s.focus_max == 19995 && s.focus_position == 16000,
          "0x06 of 11 bytes: neither limits nor position refreshed (%d / %d, %d)", (int)s.focus_min, (int)s.focus_max,
          (int)s.focus_position);
    g_ps.n06 = 12;
    run_for(100 * MS);
    s = status();
    CHECK(s.focus_min == 15105 && s.focus_max == 20095 && s.focus_position == 16100, "0x06 of 12 bytes: read (%d / %d, %d)",
          (int)s.focus_min, (int)s.focus_max, (int)s.focus_position);
    set_limits(0, 65535);
    run_for(100 * MS);
    s = status();
    CHECK(s.focus_min == 5 && s.focus_max == 65530, "published limits 0 / 65535: 5 / 65530, without overflow (%d / %d)",
          (int)s.focus_min, (int)s.focus_max);
    set_limits(0, 0);
    run_for(100 * MS);
    s = status();
    q = cmd(CMD_FOCUS_GOTO, 0);
    CHECK(!s.limits_valid && s.focus_min == 0 && s.focus_max == 0 && s.position_valid && n_acks > 0 &&
              ACKS[n_acks - 1].a.seq == q && ACKS[n_acks - 1].a.reason == E_LIMIT,
          "published limits 0 / 0: 5 / -5 narrowed, empty, unknown (%d / %d), no target admitted", (int)s.focus_min,
          (int)s.focus_max);

    boot();                                         /* a lens that sends only 0x05: neither position nor limits */
    lens_135();
    g_ps.n06 = 0;
    ps_presence(true);
    run_for(3000 * MS);
    s = status();
    CHECK(s.session_state == SESSION_READY && !s.position_valid, "READY without 0x06: position invalid");
    CHECK(!(s.capabilities & CAP_LIMITS_REPORTED), "without 0x06: no limit announced, no CAP_LIMITS_REPORTED");
    q = cmd(CMD_SET_MARK, BSK_MARK_HERE);           /* neither position nor limits, no mark */
    CHECK(n_acks > 0 && ACKS[n_acks - 1].a.seq == q && ACKS[n_acks - 1].a.reason == E_LIMIT && !status().mark_valid,
          "without 0x06, CMD_SET_MARK (ms): E_LIMIT, no mark");
    for (int32_t t = 0; t <= 20000; t += 20000) {   /* 0 too: without a 0x06, the limits are 0 */
        q = cmd(CMD_FOCUS_GOTO, t);
        CHECK(n_acks > 0 && ACKS[n_acks - 1].a.seq == q && ACKS[n_acks - 1].a.result == ACK_REJECTED &&
                  ACKS[n_acks - 1].a.reason == E_LIMIT && status().motion_state == MOTION_IDLE,
              "without 0x06, a goto to %d: E_LIMIT, nothing queued", (int)t);
    }
}

/* A lens that is not a Samyang (the Tamron's 0x07): 0x08 flags 00, no loop before the end of the init and the loop
 * after it, identity 0xC134, READY, and no 0x40 frame. A non-standard message goes only to a lens recognised by
 * signature: an FE 24-105 G that receives a 'V' floods 0x02 until its power is cut. */
static void t_not_samyang(void)
{
    long i10, i10r;
    printf("non-Samyang lens (0x07 Tamron): READY, without loop with the 0x10, without 0x40\n");
    boot();
    lens_135();
    ps_answer(0x07, TAMRON07, sizeof TAMRON07, 5 * MS);
    ps_presence(true);
    run_for(4000 * MS);
    i10 = sent(0, 2, 0x10);
    i10r = sent(0, 2, 0x0A);
    CHECK(status().session_state == SESSION_READY, "READY");
    CHECK(sent(0, 2, 0x08) >= 0 && g_ps_log[sent(0, 2, 0x08)].frame.msg[1] == 0x00, "0x08: flags 00");
    CHECK(i10 >= 0 && i10r >= 0 && count_sent(0, t_of(i10r), 0x03) == 0, "no loop before the end of the init");
    CHECK(count_sent(t_of(i10r), ps_now(), 0x03) > 0, "the loop after the init (lensctl.c:151)");
    CHECK(sent(0, 2, 0x40) < 0 && sent(0, 1, 0x40) < 0, "no 0x40 frame");
    CHECK(status().lens_id_product == 0xC134, "identity: LensType2 0xC134");
    CHECK(bsk_bench_refused() == refused0, "no frame refused by bench_core");
}

/* The LensType2 codes recognised as a Samyang, written by hand: the rule of 7_Docs/E-Mount/samyang.md § 1.2, never read
 * from init.c. The first is the AF 135. The refused codes are neighbours of listed ones, and one that nothing lists: a
 * typo or an added code sends the 0x08 flags to a lens that is no Samyang. */
static const uint16_t LT2_SAMYANG[] = {8, 9, 12, 13, 20, 21, 23, 0xC938, 0xC93A};
static const uint16_t LT2_REFUSED[] = {10, 0xC939, 0xC93E, 0x4242};

/* The init of a lens known by its LensType2 alone (the 0x07 of the 135 under that code, no 0x3F name): the flags of its
 * 0x08 and the declaration to bench_core, which opens the channel 0x40. */
static void lens_lt2(uint16_t code)
{
    uint8_t m07[BSK_MSG_MAX];
    size_t n07 = sources135_msg(SRC_R07, m07, sizeof m07);
    m07[10] = (uint8_t)code;                          /* the LensType2, offsets 9-10 of the 0x07 */
    m07[11] = (uint8_t)(code >> 8);
    boot();
    lens_135();
    ps_answer(0x07, m07, n07, 5 * MS);
    ps_presence(true);
    run_for(3000 * MS);
}

/* Recognition decides the 0x08 of the init (06 against 00) and the channel 0x40: each listed code is recognised, the
 * neighbours are not (7_Docs/PROTOCOL.md § 2, "Recognised Samyang"). */
static void t_samyang_list(void)
{
    long i;
    printf("recognition by LensType2: each code of the hand-written list, flags 06; each refused neighbour, flags 00\n");
    for (size_t k = 0; k < sizeof LT2_SAMYANG / sizeof LT2_SAMYANG[0]; k++) {
        uint16_t code = LT2_SAMYANG[k];
        lens_lt2(code);
        i = sent(0, 2, 0x08);
        CHECK(status().lens_id_product == code && i >= 0 && g_ps_log[i].frame.msg[1] == 0x06,
              "LensType2 0x%04X: the 0x08 carries flags 06", code);
        CHECK(init_lens() == (code == 8 ? BSK_BENCH_SAMYANG135 : BSK_BENCH_SAMYANG),
              "LensType2 0x%04X: declared %d to bench_core", code, (int)init_lens());
    }
    for (size_t k = 0; k < sizeof LT2_REFUSED / sizeof LT2_REFUSED[0]; k++) {
        uint16_t code = LT2_REFUSED[k];
        lens_lt2(code);
        i = sent(0, 2, 0x08);
        CHECK(status().lens_id_product == code && i >= 0 && g_ps_log[i].frame.msg[1] == 0x00,
              "LensType2 0x%04X: the 0x08 carries flags 00", code);
        CHECK(init_lens() == BSK_BENCH_OTHER, "LensType2 0x%04X: declared %d to bench_core", code, (int)init_lens());
    }
}

/* The published list is the one written above: the codes that follow "among" in the "Recognised Samyang" paragraph of
 * PROTOCOL.md, up to the ";", in the same order. protocol: the path of 7_Docs/PROTOCOL.md. */
static void t_samyang_doc(const char *protocol)
{
    static char text[1 << 18];
    FILE *f = fopen(protocol, "r");
    size_t n = f ? fread(text, 1, sizeof text - 1, f) : 0, k = 0;
    const char *p;
    const size_t want = sizeof LT2_SAMYANG / sizeof LT2_SAMYANG[0];
    bool same = true;
    printf("PROTOCOL.md, Recognised Samyang: the codes it publishes are those of the hand-written list\n");
    CHECK(f && n > 0 && n < sizeof text - 1, "%s read whole (%zu bytes)", protocol, n);
    if (f) fclose(f);
    text[n] = 0;
    p = strstr(text, "**Recognised Samyang.**");
    p = p ? strstr(p, " among ") : NULL;
    CHECK(p != NULL, "the paragraph and its list found in %s", protocol);
    if (!p) return;
    for (p += strlen(" among "); *p && *p != ';'; ) {
        char *e;
        unsigned long v;
        if (*p == ' ' || *p == ',' || *p == '`' || *p == '\n') { p++; continue; }
        v = strtoul(p, &e, 0);
        if (e == p) { same = false; break; }
        same = same && k < want && LT2_SAMYANG[k] == v;
        k++;
        p = e;
    }
    CHECK(same && k == want && *p == ';', "%zu codes read, %zu expected, in the order of the list", k, want);
}

/* The init's 0x10 answered 10 01, the lens's homing failed: FAULT, E_HOME_FAILED, no 0x0A, and no RECOVERING. */
static void t_home_failed_init(void)
{
    printf("10 01 to the init's 0x10: FAULT, E_HOME_FAILED (E3)\n");
    boot();
    lens_135();
    ps_answer(0x07, TAMRON07, sizeof TAMRON07, 5 * MS);
    ps_answer(0x10, TAMRON10, sizeof TAMRON10, 700 * MS);
    ps_presence(true);
    run_for(10000 * MS);
    CHECK(status().session_state == SESSION_FAULT && status().last_error == E_HOME_FAILED, "FAULT, E_HOME_FAILED");
    CHECK(sent(0, 2, 0x0A) < 0, "no 0x0A");
    CHECK(entered(SESSION_RECOVERING, 0) == 0, "without going through the resume");
}

/* A 0x10 answered late, 7 s after it, within its 8 s deadline: the 0x0A waits for that reply, then READY. */
static void t_10_late(void)
{
    long i10, i0a;
    printf("10 xx delayed: the 0x0A goes out only after it\n");
    boot();
    lens_135();
    ps_answer(0x10, (const uint8_t[]){0x10, 0x00}, 2, 7000 * MS);
    ps_presence(true);
    run_for(9000 * MS);
    i10 = sent(0, 2, 0x10);
    i0a = sent(0, 2, 0x0A);
    CHECK(i10 >= 0 && i0a >= 0 && t_of(i0a) == t_of(i10) + 7000 * MS, "0x0A at the reply, 7 s after the 0x10");
    CHECK(status().session_state == SESSION_READY, "READY");
}

/* The class 2 requests sent before `t_end`, in order, compared with `want` (n types). */
static bool requests_are(const uint8_t *want, size_t n, uint64_t t_end)
{
    size_t k = 0;
    for (size_t j = 0; j < g_ps_n && j < PS_LOG_CAP; j++)
        if (g_ps_log[j].kind == PS_SEND && g_ps_log[j].frame.cls == 2 && g_ps_log[j].t < t_end) {
            if (k >= n || g_ps_log[j].frame.msg[0] != want[k]) return false;
            k++;
        }
    return k == n;
}

/* An unanswered 0x01 is resent, as is, at its deadline (init_ms, 300 ms); answered on the second try, the init
 * continues without a soft reset. */
static void t_01_once(void)
{
    static const uint8_t order[] = {0x01, 0x01, 0x07, 0x3F, 0x3F, 0x3F, 0x08, 0x0B, 0x09, 0x0D, 0x10, 0x0A};   /* the 0x3F, three sends */
    long i01, i01b, i07;
    printf("0x01 without reply once, then answered: the same 0x01 300 ms later, the init, READY, without soft reset\n");
    boot();
    lens_135();
    g_ps.skip[0x01] = 1;
    ps_presence(true);
    run_for(4000 * MS);
    i01 = sent(0, 2, 0x01);
    i01b = i01 >= 0 ? sent((size_t)i01 + 1, 2, 0x01) : -1;
    i07 = sent(0, 2, 0x07);
    CHECK(i01b >= 0 && t_of(i01b) == t_of(i01) + 300 * MS && g_ps_log[i01b].frame.len == g_ps_log[i01].frame.len &&
              !memcmp(g_ps_log[i01b].frame.msg, g_ps_log[i01].frame.msg, g_ps_log[i01].frame.len),
          "the second try: the same 0x01, at the first one's deadline (300 ms)");
    CHECK(i07 > i01b && t_of(i07) == t_of(i01b) + 5 * MS, "answered: the 0x07 at its reply");
    CHECK(requests_are(order, sizeof order, UINT64_MAX), "two 0x01, then the init; the only 0x0A is the init's: no soft reset");
    CHECK(status().session_state == SESSION_READY && entered(SESSION_RECOVERING, 0) == 0, "READY, without resume");
}

/* Three unanswered 0x01, then the soft reset: the init's 0x0A, 400 ms deadline (info_ms), then the full init
 * from the 0x01, like a start. */
static void t_01_reset(void)
{
    static const uint8_t order[] = {0x01, 0x01, 0x01, 0x0A, 0x01, 0x07, 0x3F, 0x3F, 0x3F, 0x08, 0x0B, 0x09, 0x0D, 0x10,
                                    0x0A};   /* the 0x3F, three sends */
    static const uint8_t m0a[] = {0x0A, 0xFF, 0x7F, 0, 0, 0, 0, 0, 0, 0x3F, 0, 0, 0, 0, 0, 0, 0};
    long i01, i0a, i01r;
    printf("0x01 without reply three times: soft reset (0x0A), then the init from the 0x01, READY, without a failure counted\n");
    boot();
    lens_135();
    g_ps.skip[0x01] = 3;
    ps_presence(true);
    run_for(5000 * MS);
    i01 = sent(0, 2, 0x01);
    i0a = sent(0, 2, 0x0A);
    i01r = i0a >= 0 ? sent((size_t)i0a + 1, 2, 0x01) : -1;
    CHECK(requests_are(order, sizeof order, UINT64_MAX), "three 0x01, the soft reset's 0x0A, then the whole init");
    CHECK(i01 >= 0 && i0a >= 0 && t_of(i0a) == t_of(i01) + 900 * MS, "the 0x0A at the third 0x01's deadline (3 x 300 ms)");
    CHECK(i0a >= 0 && g_ps_log[i0a].frame.len == sizeof m0a && !memcmp(g_ps_log[i0a].frame.msg, m0a, sizeof m0a),
          "the soft reset's 0x0A: the init's, 0A FF 7F 00 00 00 00 00 00 3F 00…");
    CHECK(i01r >= 0 && t_of(i01r) == t_of(i0a) + 5 * MS, "the 0x01 at the reply to the 0x0A");
    CHECK(count_sent(0, t_of(i01r), 0x03) == 0, "no loop before the init");
    CHECK(status().session_state == SESSION_READY && entered(SESSION_RECOVERING, 0) == 0 &&
              entered(SESSION_POWERING, 1) == 0,
          "READY, without a failure counted nor a new POWERING");
}

/* A silent lens. Three 0x01, the soft reset (unanswered, 400 ms), three 0x01: the failure is counted, RECOVERING; no
 * loop, ever. 3 s wait, then POWERING, without cutting the rails, without putting the lines at rest, VD running (by
 * design, recovery never cuts the rails). */
static void t_01_silent(void)
{
    static const uint8_t order[] = {0x01, 0x01, 0x01, 0x0A, 0x01, 0x01, 0x01};
    long i01, i;
    uint64_t tr;
    printf("mute lens: 3 x 0x01, soft reset, 3 x 0x01, failure counted (E5), RECOVERING, POWERING 3 s after, without cut\n");
    boot();
    g_ps.handshake = true;
    ps_presence(true);
    run_for(7000 * MS);
    i01 = sent(0, 2, 0x01);
    tr = entered(SESSION_RECOVERING, 0);
    CHECK(tr && requests_are(order, sizeof order, tr + 1), "three 0x01, the 0x0A, three 0x01, then the failure");
    CHECK(i01 >= 0 && tr == t_of(i01) + 2200 * MS, "RECOVERING 3 x 300 + 400 + 3 x 300 ms after the first 0x01 (%llu)",
          (unsigned long long)(tr - t_of(i01)));
    CHECK(count_sent(0, ps_now(), 0x03) == 0, "no loop");
    CHECK(entered(SESSION_POWERING, chg_index_after(tr)) == tr + 3000 * MS, "POWERING 3 s after (retry_wait_ms)");
    for (i = act(0, PS_RAIL); i >= 0; i = act((size_t)i + 1, PS_RAIL))
        CHECK(g_ps_log[i].on, "no rail cut (%llu µs)", (unsigned long long)t_of(i));
    for (i = act(0, PS_LINES); i >= 0; i = act((size_t)i + 1, PS_LINES))
        CHECK(g_ps_log[i].on, "no line put at rest (%llu µs)", (unsigned long long)t_of(i));
    for (i = act(0, PS_VD); i >= 0; i = act((size_t)i + 1, PS_VD))
        CHECK(g_ps_log[i].hz == 60, "the VD never stopped (%llu µs)", (unsigned long long)t_of(i));
    i = act(0, PS_BODY_CS);
    while (i >= 0 && !(t_of(i) > tr && g_ps_log[i].on)) i = act((size_t)i + 1, PS_BODY_CS);
    CHECK(i >= 0 && t_of(i) == tr + 3000 * MS + 115 * MS, "the handshake is sent again");
}

/* The init served but no 0x05 after the 0x0A: the lens is not served (NOCAP), RECOVERING 500 ms (the first 0x05)
 * plus 300 ms (the probe) after the reply to the 0x0A, never HOMING. The loop runs during the 3 s wait, and POWERING
 * stops it with the session it forgets, the VD running. */
static void t_nocap(void)
{
    long i0a;
    uint64_t tr;
    printf("init served, no 0x05: not served (NOCAP), failure counted, RECOVERING\n");
    boot();
    lens_135();
    g_ps.flow_on_0a = false;
    ps_presence(true);
    run_for(6000 * MS);
    i0a = sent(0, 2, 0x0A);
    tr = entered(SESSION_RECOVERING, 0);
    CHECK(i0a >= 0 && tr == t_of(i0a) + 5 * MS + 500 * MS + 300 * MS,
          "RECOVERING 500 ms (first 0x05) + 300 ms (probe) after the reply to the 0x0A");
    CHECK(entered(SESSION_HOMING, 0) == 0, "never served");
    CHECK(count_sent(tr + 2900 * MS, tr + 3000 * MS, 0x03) > 0, "the loop runs during the wait, like the v1");
    /* Without a power cut, the VD keeps running: the window starts at POWERING, 3 s after RECOVERING. */
    CHECK(count_sent(tr + 3000 * MS, tr + 3100 * MS, 0x03) == 0,
          "POWERING forgets the session: loop stopped, the VD running (lensctl.c:114)");
}

/* 0x0B, 0x09, 0x0D required: the sequence stops at the first one missing, after its three sends; 0x0A missing: init
 * not done, no resend. In all four cases: the loop, the probe, the standard homing, READY. */
static void t_required_missing(void)
{
    static const uint8_t req[] = {0x0B, 0x09, 0x0D, 0x0A};
    for (size_t k = 0; k < sizeof req; k++) {
        long im, i1c;
        uint64_t tm;
        unsigned sends = req[k] == 0x0A ? 1 : 3;    /* the 0x0A is never resent */
        printf("0x%02X missing: we carry on without it, the loop, standard homing, READY\n", req[k]);
        boot();
        lens_135();
        no_answer(req[k]);
        g_ps.flow = true;
        ps_presence(true);
        run_for(7000 * MS);
        im = sent(0, 2, req[k]);
        tm = t_of(im) + (req[k] == 0x0A ? 400 * MS : 3 * 300 * MS);
        CHECK(im >= 0 && count_sent(0, UINT64_MAX, req[k]) == sends,
              "0x%02X: %u send(s)", req[k], sends);
        for (unsigned n = 1; im >= 0 && n < sends; n++)
            CHECK(count_sent(t_of(im) + n * 300 * MS, t_of(im) + n * 300 * MS + 1, req[k]) == 1,
                  "0x%02X: send %u at the deadline of the previous one, %u ms after the first", req[k], n + 1, n * 300);
        {
            static const uint8_t init[] = {0x07, 0x3F, 0x08, 0x0B, 0x09, 0x0D, 0x0A};
            size_t other = 0;
            for (size_t j = 0; im >= 0 && j < sizeof init; j++)
                if (init[j] != req[k]) other += count_sent(t_of(im) + 1, ps_now(), init[j]);
            CHECK(im >= 0 && other == 0, "0x%02X: no other init request after it", req[k]);
        }
        if (req[k] != 0x0A)   /* the 0x0A goes after the 0x10, which already started the loop (Samyang recognized) */
            /* the first 0x03, 8.6 ms after the first VD edge that follows (16.7 ms at most) */
            CHECK(count_sent(t_of(im), tm, 0x03) == 0 && count_sent(tm, tm + 26 * MS, 0x03) >= 1,
                  "0x%02X: the loop starts at the exact deadline of the third send, 900 ms, not before", req[k]);
        i1c = sent(0, 1, 0x1C);
        CHECK(i1c >= 0 && (req[k] == 0x0A ? t_of(i1c) == tm : t_of(i1c) >= tm) && sent((size_t)i1c, 2, 0x10) >= 0 &&
                  g_ps_log[sent((size_t)i1c, 2, 0x10)].frame.msg[1] == 0x08,
              "0x%02X: init not done, standard homing: 0x1C then 0x10 08 (0x0A: 0x1C at its exact deadline, 400 ms)",
              req[k]);
        CHECK(status().session_state == SESSION_READY, "0x%02X: READY", req[k]);
    }
}

/* 0x07, 0x3F and 0x08 unanswered are tolerated: three sends each, the next request at the third one's deadline, the
 * init goes on to READY without the board's homing, and no identity is published. */
static void t_optional_missing(void)
{
    printf("0x07, 0x3F and 0x08 without reply: tolerated, the init goes on, READY without the driver's homing\n");
    boot();
    lens_135();
    no_answer(0x07);
    no_answer(0x08);
    ps_presence(true);
    run_for(6000 * MS);
    CHECK(sent(0, 2, 0x0B) >= 0 && sent(0, 2, 0x0A) >= 0, "0x0B and the rest sent");
    CHECK(count_sent(0, UINT64_MAX, 0x07) == 3 && count_sent(0, UINT64_MAX, 0x08) == 3 && count_sent(0, UINT64_MAX, 0x3F) == 3,
          "0x07, 0x3F and 0x08 without reply: three sends each");
    CHECK(sent(0, 2, 0x07) >= 0 && sent(0, 2, 0x3F) >= 0 &&
              t_of(sent(0, 2, 0x3F)) == t_of(sent(0, 2, 0x07)) + 3 * 300 * MS,
          "0x07 without reply: 0x3F at the third one's deadline, 3 x 300 ms");
    CHECK(sent(0, 2, 0x08) >= 0 && t_of(sent(0, 2, 0x0B)) == t_of(sent(0, 2, 0x08)) + 3 * 400 * MS,
          "0x08 without reply: 0x0B at the third one's deadline, 3 x 400 ms");
    CHECK(sent(0, 2, 0x0A) >= 0 && sent(0, 1, 0x1C) < 0 && entered(SESSION_HOMING, 0) == 0 &&
              status().session_state == SESSION_READY,
          "init done: READY without the driver's homing (no 0x1C nor HOMING)");
    CHECK(status().lens_id_product == 0, "without 0x07: no identity");
}

/* The init's 0x10 unanswered: no 0x0A; at its 8 s deadline exactly, the board's own homing, 0x1C then 0x10 08 100 ms
 * later; READY. */
static void t_10_missing(void)
{
    long i10, ih;
    printf("init's 0x10 without reply in 8 s: we carry on without it, standard homing, READY\n");
    boot();
    lens_135();
    g_ps.skip[0x10] = 1;
    g_ps.flow = true;
    ps_presence(true);
    run_for(12000 * MS);
    i10 = sent(0, 2, 0x10);
    ih = i10 >= 0 ? sent((size_t)i10 + 1, 2, 0x10) : -1;
    CHECK(sent(0, 2, 0x0A) < 0, "no 0x0A");
    CHECK(i10 >= 0 && sent(0, 1, 0x1C) >= 0 && t_of(sent(0, 1, 0x1C)) == t_of(i10) + 8000 * MS,
          "at the 8 s deadline exactly, standard homing: 0x1C (the 0x05 is already there, served at once)");
    CHECK(i10 >= 0 && ih >= 0 && g_ps_log[ih].frame.msg[1] == 0x08 && t_of(ih) == t_of(i10) + 8100 * MS,
          "0x10 08 100 ms after");
    CHECK(status().session_state == SESSION_READY, "READY");
}

/* on_send: after the 0x01, the next transmission fails. */
static void fail_after_01(const bsk_frame_t *f, uint64_t t)
{
    (void)t;
    if (f->msg[0] == 0x01) g_ps.fail_sends = 1;
}

/* A failed transmission (E_BUS from the PHY) is the only bus error that ends a request before its deadline (bsk_txn.h):
 * the init's 0x07 failed (on_send: the 0x01 seen, the next transmission failed, nothing goes out), resent at once, at
 * the instant of the response to the 0x01 (5 ms after it), `why=bus`. */
static void t_resend_bus(void)
{
    long a, b;
    int r = 0;
    printf("a failed send ends the request: the init's 0x07 failed, resent at once, why=bus\n");
    boot();
    lens_135();
    g_ps.on_send = fail_after_01;
    bsk_journal_set(true, false);
    ps_presence(true);
    run_for(300 * MS);
    g_ps.on_send = NULL;
    {
        char l[400];
        uint32_t g;
        size_t n;
        while ((n = bsk_journal_take(l, sizeof l - 1, &g)) > 0) {
            l[n] = 0;
            r += !strncmp(l, "* resend ", 9) && strstr(l, " msg=07 n=2 why=bus") != NULL;
        }
    }
    bsk_journal_set(false, false);
    a = sent(0, 2, 0x01);
    b = sent(0, 2, 0x07);
    CHECK(r == 1 && a >= 0 && b >= 0 && count_sent(0, UINT64_MAX, 0x07) == 1 && t_of(b) == t_of(a) + 5 * MS &&
              g_ps.fail_sends == 0,
          "the 0x07 failed: resent at the very instant, a single one on the wire; in the log, 'msg=07 n=2 why=bus' (%d)", r);
}

/* A response too short for what the sequence reads from it is the absence of a response for that step. The
 * 135 of the traces, each response truncated to one byte less than what is read: the 0x10 without its result byte,
 * `10` (the init as well as the driver's homing, 700 ms); the 0x07 of 3 bytes, `07 01 03` (the identity reads 4); the
 * 0x08 of 5, `08 BF 11 00 19` (the range, bytes 1-4). Expected, by hand, as if unanswered:
 *   - the 0x07 and the 0x08 resent, three sends each (resends, `* resend`), then tolerated: no identity, no range;
 *   - the init's 0x10: the sequence stops there (init_end), no 0x0A; the driver's homing follows (0x1C, then 0x10 08
 *     100 ms later);
 *   - the homing's 0x10 08: a counted failure, RECOVERING at its response, 700 ms after it.
 * Without the rule: identity and homing taken as done, the 0x0A sent, READY. */
static void t_short_replies(void)
{
    long i10, ih;
    printf("a reply too short for what the sequence reads from it: as without reply (0x07, 0x08, 0x10 of the init and of the "
           "homing)\n");
    boot();
    lens_135();
    ps_answer(0x07, (const uint8_t[]){0x07, 0x01, 0x03}, 3, 5 * MS);
    ps_answer(0x08, (const uint8_t[]){0x08, 0xBF, 0x11, 0x00, 0x19}, 5, 5 * MS);
    ps_answer(0x10, (const uint8_t[]){0x10}, 1, 700 * MS);
    g_ps.flow = true;                               /* stream without the 0x0A, as after an unanswered 0x10 (t_10_missing) */
    bsk_journal_set(true, false);
    ps_presence(true);
    run_for(6000 * MS);
    {
        char b[400];
        uint32_t g;
        size_t n;
        int r07 = 0, r08 = 0;
        while ((n = bsk_journal_take(b, sizeof b - 1, &g)) > 0) {
            b[n] = 0;
            r07 += !strncmp(b, "* resend ", 9) && (strstr(b, " msg=07 n=2 why=framing") || strstr(b, " msg=07 n=3 why=framing") ||
                                                    strstr(b, " msg=07 giveup why=framing"));
            r08 += !strncmp(b, "* resend ", 9) && (strstr(b, " msg=08 n=2 why=framing") || strstr(b, " msg=08 n=3 why=framing") ||
                                                    strstr(b, " msg=08 giveup why=framing"));
        }
        CHECK(r07 == 3 && r08 == 3, "in the log: two resends and the abandonment of each, why=framing (%d, %d)", r07, r08);
    }
    bsk_journal_set(false, false);
    i10 = sent(0, 2, 0x10);
    ih = i10 >= 0 ? sent((size_t)i10 + 1, 2, 0x10) : -1;
    CHECK(count_sent(0, UINT64_MAX, 0x07) == 3 && count_sent(0, UINT64_MAX, 0x08) == 3,
          "the 0x07 of 3 bytes, the 0x08 of 5: three sends each (%zu, %zu)", count_sent(0, UINT64_MAX, 0x07),
          count_sent(0, UINT64_MAX, 0x08));
    CHECK(status().lens_id_product == 0 && !(status().capabilities & CAP_APERTURE), "neither identity nor range");
    CHECK(i10 >= 0 && g_ps_log[i10].frame.msg[1] == 0x1F && sent(0, 2, 0x0A) < 0,
          "the init's 0x10 without its result: no 0x0A");
    CHECK(ih >= 0 && g_ps_log[ih].frame.msg[1] == 0x08 && sent((size_t)i10, 1, 0x1C) >= 0, "the driver's homing: 0x1C, 0x10 08");
    CHECK(ih >= 0 && entered(SESSION_RECOVERING, 0) == t_of(ih) + 700 * MS && entered(SESSION_READY, 0) == 0,
          "the 0x10 08 without its result: RECOVERING at its reply, never READY (%lld µs)",
          (long long)(entered(SESSION_RECOVERING, 0) - t_of(ih)));
}

/* Recognition by the 0x3F name: a LensType2 not listed (the Tamron's) with the 135's name in the 0x3F is a Samyang:
 * 0x08 flags 06, the loop with the 0x10, name and LensType2 published, READY. */
static void t_name_3f(void)
{
    uint8_t m3f[66] = {0x3F, 0x00};
    long i10, i10r, i08;
    printf("recognition by the 0x3F name (LensType2 not listed): flags 06, loop with the 0x10\n");
    boot();
    lens_135();
    memcpy(m3f + 2, NAME135, sizeof NAME135 - 1);
    ps_answer(0x07, TAMRON07, sizeof TAMRON07, 5 * MS);
    ps_answer(0x3F, m3f, sizeof m3f, 6 * MS);
    ps_presence(true);
    run_for(4000 * MS);
    i08 = sent(0, 2, 0x08);
    i10 = sent(0, 2, 0x10);
    i10r = sent(0, 2, 0x0A);
    CHECK(i08 >= 0 && g_ps_log[i08].frame.msg[1] == 0x06, "0x08: flags 06");
    CHECK(i10 >= 0 && i10r >= 0 && count_sent(t_of(i10), t_of(i10r), 0x03) > 0, "the loop with the 0x10");
    CHECK(!strcmp(status().lens_name, NAME135) && status().lens_id_product == 0xC134, "name and LensType2 published");
    CHECK(status().session_state == SESSION_READY, "READY");
}

/* The board's homing unanswered: its 0x10 08 fails at its 20 s deadline, a failure counted, RECOVERING. */
static void t_home_timeout(void)
{
    long ih;
    printf("standard homing without reply in 20 s: failure counted, RECOVERING\n");
    boot();
    lens_135();
    no_answer(0x0B);
    no_answer(0x10);
    g_ps.flow = true;
    ps_presence(true);
    run_for(25000 * MS);
    ih = sent(0, 2, 0x10);
    CHECK(ih >= 0 && g_ps_log[ih].frame.msg[1] == 0x08, "0x10 08 sent");
    CHECK(entered(SESSION_RECOVERING, 0) == t_of(ih) + 20000 * MS, "RECOVERING at 20 s");
}

/* The session run until a 0x10 with subcommand `sub` is sent: its instant; 0 if none is sent within 10 s. */
static uint64_t until_sent10(uint8_t sub)
{
    for (int k = 0; k < 10000; k++) {
        for (long i = sent(0, 2, 0x10); i >= 0; i = sent((size_t)i + 1, 2, 0x10))
            if (g_ps_log[i].frame.msg[1] == sub) return t_of(i);
        run_for(1 * MS);
    }
    return 0;
}

/* An E_FRAMING 100 ms after `t`, then an E_BUS 200 ms after it. */
static void rx_errors_after(uint64_t t)
{
    run_to(t + 100 * MS);
    ps_error(E_FRAMING);
    run_to(t + 200 * MS);
    ps_error(E_BUS);
}

/* A receive error costs only the frame, for the 0x10 too, which is never resent (PROTOCOL.md § 7): an error that
 * ended it would stop the init without a 0x0A, or count a failed homing against a lens that is homing. The 135 of the
 * traces answers the 0x10 700 ms after it; an E_FRAMING 100 ms after the send, an E_BUS 200 ms after.
 *   - the init's 0x10 1F: a single send, its response awaited, then the 0x0A at that response (the full init), READY
 *     without recovery;
 *   - the 0x10 08 of the driver's homing (the 0x0B unanswered: the init stops, the homing follows): a single send, no
 *     failure counted, no RECOVERING, READY. */
static void t_home_rx_error(void)
{
    uint64_t t10;
    long i0a;
    printf("M6: a receive error during a 0x10 (the init, the driver's homing) does not make it fail\n");
    boot();
    lens_135();
    ps_presence(true);
    t10 = until_sent10(0x1F);
    rx_errors_after(t10);
    run_for(3000 * MS);
    i0a = sent(0, 2, 0x0A);
    CHECK(t10 && count_sent(0, UINT64_MAX, 0x10) == 1 && i0a >= 0 && t_of(i0a) == t10 + 700 * MS,
          "the init's 0x10 1F, two errors received: a single send, the 0x0A at its reply (700 ms)");
    CHECK(status().session_state == SESSION_READY && entered(SESSION_RECOVERING, 0) == 0, "READY, without resume");

    boot();
    lens_135();
    no_answer(0x0B);
    g_ps.flow = true;
    ps_presence(true);
    t10 = until_sent10(0x08);
    rx_errors_after(t10);
    run_for(5000 * MS);
    CHECK(t10 && count_sent(t10, UINT64_MAX, 0x10) == 1 && entered(SESSION_RECOVERING, 0) == 0 &&
              status().session_state == SESSION_READY,
          "the homing's 0x10 08, two errors received: a single send, neither failure counted nor resume, READY");
}

/* The lens answers the board's homing (0x10 08) with 10 01, its homing failed: FAULT, E_HOME_FAILED. */
static void t_home_failed_std(void)
{
    printf("10 01 at the standard homing: FAULT, E_HOME_FAILED (E3)\n");
    boot();
    lens_135();
    no_answer(0x0B);
    ps_answer(0x10, TAMRON10, sizeof TAMRON10, 700 * MS);
    g_ps.flow = true;
    ps_presence(true);
    run_for(5000 * MS);
    CHECK(status().session_state == SESSION_FAULT && status().last_error == E_HOME_FAILED, "FAULT, E_HOME_FAILED");
}

/* The board's homing that does not come to rest, the motion byte of the 0x05 nonzero: a failure counted, RECOVERING
 * 3 s after the reply to the 0x10. */
static void t_still_fails(void)
{
    uint64_t th;
    long ih;
    printf("standard homing that does not come to rest within 3 s: failure counted\n");
    boot();
    lens_135();
    no_answer(0x0B);
    g_ps.flow = true;
    g_ps.m05[61] = 0x01;   /* nonzero motion byte: the lens reports itself moving */
    ps_presence(true);
    run_for(8000 * MS);
    ih = sent(0, 2, 0x10);
    th = t_of(ih) + 700 * MS;
    CHECK(ih >= 0 && entered(SESSION_RECOVERING, 0) == th + 3000 * MS, "RECOVERING 3 s after the reply to the 0x10");
}

/* Stillness after the board's homing is judged on fresh 0x06: a second of silence after the reply is a gap
 * (still.c), and the 300 ms window restarts at the first resumed 0x06. */
static void t_still_stale(void)
{
    long ih;
    uint64_t tres, trdy;
    printf("standard homing, 0x06 interrupted then resumed: stillness needs 300 ms of resumed 0x06\n");
    boot();
    lens_135();
    no_answer(0x0B);
    g_ps.flow = true;
    ps_presence(true);
    for (ih = -1; ih < 0 && ps_now() < T0 + 5000 * MS; ih = sent(0, 2, 0x10)) run_for(1 * MS);
    g_ps.flow = false;
    run_to(t_of(ih) + 700 * MS + 1000 * MS);   /* response to the 0x10, then 1 s without telemetry */
    tres = ps_now();
    g_ps.flow = true;
    run_for(2000 * MS);
    trdy = entered(SESSION_READY, 0);
    CHECK(ih >= 0 && trdy > tres + 300 * MS && trdy <= tres + 340 * MS,
          "READY 300 ms after the resumption (%lld µs): the window opened at the reply, over a second of silence, restarts "
          "at the first resumed 0x06 (a gap, still.c; C05)", (long long)(trdy - tres));
}

/* on_send: the stream's 0x06 kept after one 0x04 in five. */
static struct { uint16_t n06; unsigned k; } SP;

static void sparse06(const bsk_frame_t *f, uint64_t t)
{
    (void)t;
    if (f->cls == 1 && f->msg[0] == 0x04) g_ps.n06 = SP.k++ % 5 ? 0 : SP.n06;
}

/* One 0x06 in five (83 ms apart, under the 100 ms of a gap, still.c): the homing window is not reset, and stillness
 * waits for its ten 0x06, not just 300 ms. The window opened at the response to the 0x10 08 (tr, 700 ms); the first
 * 0x06 that follows within 83.3 ms, the tenth between 750 and 834 ms after tr: READY there, not at 300 ms. */
static void t_still_sparse(void)
{
    long ih;
    uint64_t tr, ty;
    printf("standard homing, one 0x06 in five, without a gap: stillness waits for its ten 0x06\n");
    boot();
    lens_135();
    no_answer(0x0B);
    SP.n06 = g_ps.n06;
    SP.k = 0;
    g_ps.on_send = sparse06;
    g_ps.flow = true;
    ps_presence(true);
    for (ih = -1; ih < 0 && ps_now() < T0 + 5000 * MS; ih = sent(0, 2, 0x10)) run_for(1 * MS);
    tr = t_of(ih) + 700 * MS;
    run_to(tr + 2000 * MS);
    ty = entered(SESSION_READY, 0);
    CHECK(ih >= 0 && ty > tr + 740 * MS && ty <= tr + 840 * MS, "READY at the tenth 0x06 after the reply (%lld µs), not at "
          "300 ms", (long long)(ty - tr));
}

/* The loss is armed only in READY. A standard homing whose telemetry goes silent for 5 s while the
 * 0x10 08 is in flight stays in HOMING, then ends in READY. */
static void t_no_loss_in_homing(void)
{
    long ih;
    uint64_t th;
    printf("HOMING without telemetry for 5 s: no loss, the loss is armed only in READY (E7)\n");
    boot();
    lens_135();
    no_answer(0x0B);
    answer_src(0x10, SRC_R10, 6000 * MS);
    g_ps.flow = true;
    ps_presence(true);
    for (ih = -1; ih < 0 && ps_now() < T0 + 5000 * MS; ih = sent(0, 2, 0x10)) run_for(1 * MS);
    th = ps_now();
    g_ps.flow = false;
    run_to(th + 5000 * MS);
    CHECK(ih >= 0 && status().session_state == SESSION_HOMING && entered(SESSION_RECOVERING, 0) == 0,
          "5 s without 0x05 or 0x06 in HOMING: still HOMING, no loss");
    g_ps.flow = true;
    run_for(3000 * MS);
    CHECK(status().session_state == SESSION_READY && entered(SESSION_RECOVERING, 0) == 0, "the reply to the 0x10, then READY");
}

/* D2 drops during the start-up homing: OFF, rails cut, VD stopped, no more frames, and the reply to the 0x10 does not
 * bring the session back. Before the drop, the position is invalid while the stream runs, and q is refused E_BUSY
 * without anything sent. */
static void t_d2_homing(void)
{
    long i;
    uint64_t td;
    printf("D2 drops during HOMING: OFF; q during this homing: E_BUSY\n");
    boot();
    lens_135();
    no_answer(0x0B);
    g_ps.flow = true;
    ps_presence(true);
    while (status().session_state != SESSION_HOMING && ps_now() < T0 + 5000 * MS) run_for(1 * MS);
    run_for(200 * MS);
    CHECK(status().session_state == SESSION_HOMING, "HOMING, 0x10 in flight");
    CHECK(!status().position_valid, "HOMING: position invalid, yet the stream runs");
    {
        size_t from = g_ps_n;
        uint32_t q = cmd(CMD_FOCUS_STOP, 0);
        CHECK(n_acks > 0 && ACKS[n_acks - 1].a.seq == q && ACKS[n_acks - 1].a.result == ACK_REJECTED &&
                  ACKS[n_acks - 1].a.reason == E_BUSY && g_ps_n == from && status().session_state == SESSION_HOMING,
              "q during the startup homing: E_BUSY, nothing sent, still HOMING");
    }
    td = ps_now();
    ps_presence(false);
    run_for(3000 * MS);
    CHECK(status().session_state == SESSION_OFF, "OFF");
    i = act(0, PS_RAIL);
    while (i >= 0 && t_of(i) < td) i = act((size_t)i + 1, PS_RAIL);
    CHECK(i >= 0 && !g_ps_log[i].on && i + 1 < (long)g_ps_n && g_ps_log[i + 1].kind == PS_RAIL && !g_ps_log[i + 1].on,
          "rails cut");
    i = act(0, PS_VD);
    while (i >= 0 && t_of(i) < td) i = act((size_t)i + 1, PS_VD);
    CHECK(i >= 0 && g_ps_log[i].hz == 0, "VD stopped");
    CHECK(count_sent(td, ps_now(), 0x03) == 0 && count_sent(td, ps_now(), 0x10) == 0, "no more frames");
    CHECK(entered(SESSION_READY, 0) == 0, "neither the reply to the 0x10 nor anything else brings the session back");
}

/* D2 dropping in READY: OFF, rails cut, VD stopped, nothing more; neither loss nor recovery afterwards. */
static void t_d2_ready(void)
{
    long i;
    uint64_t td;
    printf("D2 drops in READY: OFF, and nothing restarts\n");
    boot();
    lens_135();
    ps_presence(true);
    run_for(3000 * MS);
    CHECK(status().session_state == SESSION_READY, "READY");
    td = ps_now();
    ps_presence(false);
    run_for(10000 * MS);
    CHECK(entered(SESSION_OFF, chg_index_after(td)) == td, "OFF on the drop of D2");
    CHECK(status().session_state == SESSION_OFF && entered(SESSION_RECOVERING, 0) == 0 &&
              entered(SESSION_POWERING, chg_index_after(td + 1)) == 0,
          "10 s after: still OFF, neither loss counted nor new try");
    i = act(0, PS_RAIL);
    while (i >= 0 && t_of(i) < td) i = act((size_t)i + 1, PS_RAIL);
    CHECK(i >= 0 && t_of(i) == td && !g_ps_log[i].on && i + 1 < (long)g_ps_n && g_ps_log[i + 1].kind == PS_RAIL &&
              !g_ps_log[i + 1].on && act((size_t)i + 2, PS_RAIL) < 0,
          "rails cut on the drop, never turned back on");
    i = act(0, PS_VD);
    while (i >= 0 && t_of(i) < td) i = act((size_t)i + 1, PS_VD);
    CHECK(i >= 0 && t_of(i) == td && g_ps_log[i].hz == 0, "VD stopped");
    CHECK(count_sent(td + 1, ps_now(), 0x03) == 0 && count_sent(td + 1, ps_now(), 0x01) == 0, "no more frames");
    CHECK(bsk_bench_refused() == refused0, "no frame refused by bench_core");
}

/* D2 dropping in RECOVERING, during the wait: OFF, and the rails are never powered again on an empty mount (the
 * recovery does not get as far as POWERING). */
static void t_d2_recovering(void)
{
    uint64_t tr, td;
    long i;
    printf("D2 drops in RECOVERING, 1000 ms after entering it: OFF, rails never turned back on\n");
    boot();
    ps_presence(true);
    while (status().session_state != SESSION_RECOVERING && ps_now() < T0 + 5000 * MS) run_for(1 * MS);
    tr = entered(SESSION_RECOVERING, 0);
    CHECK(tr != 0, "a mute lens: RECOVERING");
    run_to(tr + 1000 * MS);                         /* within the 3 s wait */
    td = ps_now();
    ps_presence(false);
    run_for(10000 * MS);
    CHECK(entered(SESSION_OFF, chg_index_after(td)) == td, "OFF on the drop of D2");
    CHECK(status().session_state == SESSION_OFF && entered(SESSION_POWERING, chg_index_after(td + 1)) == 0,
          "10 s after: still OFF, no POWERING");
    i = act(0, PS_RAIL);
    while (i >= 0 && !(t_of(i) >= td && g_ps_log[i].on)) i = act((size_t)i + 1, PS_RAIL);
    CHECK(i < 0, "no rail turned back on after the drop");
    i = act(0, PS_VD);
    while (i >= 0 && t_of(i) < td) i = act((size_t)i + 1, PS_VD);
    CHECK(i >= 0 && t_of(i) == td && g_ps_log[i].hz == 0, "VD stopped");
    CHECK(count_sent(td + 1, ps_now(), 0x01) == 0 && count_sent(td + 1, ps_now(), 0x03) == 0, "no more frames");
}

/* D2 drops during the handshake, BODY_CS high: the lines released at once, BODY_CS falls through the pull-down; OFF. */
static void t_d2_handshake(void)
{
    long i, il;
    printf("D2 drops during the handshake: BODY_CS lowered again (lines released)\n");
    boot();
    ps_presence(true);
    run_for(116 * MS);
    ps_presence(false);
    run_for(10 * MS);
    i = act(0, PS_BODY_CS);
    for (long j = i; j >= 0; j = act((size_t)j + 1, PS_BODY_CS)) i = j;
    il = act(0, PS_LINES);
    for (long j = il; j >= 0; j = act((size_t)j + 1, PS_LINES)) il = j;
    CHECK(i >= 0 && g_ps_log[i].on && t_of(i) == T0 + 115 * MS && il > i && !g_ps_log[il].on && t_of(il) == T0 + 116 * MS,
          "BODY_CS raised by the handshake, then the lines released: BODY_CS drops through the pull-down");
    CHECK(status().session_state == SESSION_OFF, "OFF");
}

/* LENS_CS already high before the handshake and staying high: the 0x01 leaves at the 500 ms deadline counted from
 * BODY_CS lowered again, and the start-up reaches READY. */
static void t_hs_stuck(void)
{
    long i01;
    printf("handshake: LENS_CS already high then stayed high: 0x01 at the deadline (E9)\n");
    boot();
    lens_135();
    g_ps.handshake = false;
    ps_lens_cs(true, T0 + 10 * MS);
    ps_presence(true);
    run_for(4000 * MS);
    i01 = sent(0, 2, 0x01);
    CHECK(i01 >= 0 && t_of(i01) == T0 + 115 * MS + 3 * MS + 500 * MS, "0x01 500 ms after BODY_CS lowered again");
    CHECK(status().session_state == SESSION_READY, "READY");
}

/* ─────────────────────────── the Sony that stayed powered ───────────────────────────
 * A Sony FE 24-105 G, as its captures show it. The bench capture
 * 7_Docs/E-Mount/traces/emount-bench-2026-09-28T17-45-01-034Z.txt is frozen data; its lines are cited `:<line>`.
 *   - :15, `lens_cs_up_us=14`: LENS_CS already high when BODY_CS rises; the board waits 3 ms, lowers BODY_CS again,
 *     waits for LENS_CS to drop, and its 0x01 is served (:16-17). The init responses are those of :17-47, bytes
 *     copied, fragments concatenated, each after the delay the capture shows from transmission to reception (in ms);
 *   - a capture of the same session that the repository does not publish (7_Docs/E-Mount/provenance.md, "Original
 *     captures remain original"): a board that ignores LENS_CS already high goes to the end of the 500 ms of the
 *     handshake, and its 0x01, sent with LENS_CS still high, stays unanswered;
 *   - the stream, 0x05 and 0x06: :65-66 and :68.
 * The 0x02 that the Sony sends continuously is not played: nothing here depends on it, TRANSACTION recognizes a
 * response by its type. No refusal is invented: a message received with LENS_CS high is unanswered (mute_cs_high).
 * The delay of LENS_CS dropping after BODY_CS low is in no capture: 1.1 ms, the responder's (HS_US). */
typedef struct {
    uint8_t     type;
    uint32_t    delay_ms;
    const char *hex[4];
} capture_t;

static const capture_t SONY[] = {
    {0x01, 6, {"F0 29 00 02 00 01 FF 9F FF 5D EE 60 18 DE FF 0F F8 01 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 "
               "00 00 00 00 71 07 55"}},                                                       /* :16-17, 6955 -> 6961 */
    {0x07, 13, {"F0 2B 00 02 00 07 01 07 60 01 00 03 01 17 A0 25 80 00 00 00 00 60 92 86 5E 00 00 00 00 00 00 00 42 "
                "0D 03 00 00 00 00 00 25 04 55"}},                                             /* :19-20, 6962 -> 6975 */
    {0x3F, 6, {"F0 4A 00 02 00 3F 00 46 45 20 32 34 2D 31 30 35 6D 6D 20 46 34 20 47 20 4F 53 53 00 00 00 00 00 00 00 "
               "00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00",
               "00 00 00 00 00 00 00 4F 05 55"}},                                              /* :22-24, 6976 -> 6982 */
    {0x08, 10, {"F0 D2 00 02 00 08 05 14 00 19 04 00 00 80 00 14 01 01 12 E1 01 82 00 24 01 05 40 00 08 00 19 00 10 "
                "31 A8 1D 00 16 00 00 00 00 00 00 00 00 E0 74 00 F0 FF 84 38 00 00 08 32 35 40 2A 00 00 00 00",
                "00 00 00 74 35 04 32 00 00 00 00 00 00 00 F3 F3 07 FB FB 00 08 01 04 04 24 BD 00 80 01 00 00 00 00 "
                "00 00 00 00 01 01 01 09 09 00 00 00 00 00 E6 80 DD 52 00 D0 DD DF F0 00 08 A0 DD E0 00 52 00",
                "10 10 00 03 00 00 00 00 00 00 00 84 64 27 00 06 10 FF 33 00 00 00 00 00 03 00 00 00 00 00 00 00 00 "
                "00 00 00 00 0C 0C 00 00 00 00 00 00 00 05 00 01 00 40 42 00 00 07 07 00 00 07 00 00 00 00 00",
                "00 00 00 00 00 00 00 00 00 13 00 F6 00 0A 01 F5 1C 55"}},                     /* :26-30, 6984 -> 6994 */
    {0x0B, 13, {"F0 0B 00 02 00 0B 60 00 78 00 55"}},                                          /* :32-33, 6996 -> 7009 */
    {0x09, 5, {"F0 14 00 02 00 09 10 00 00 00 00 00 00 00 00 00 00 2F 00 55"}},               /* :34-35, 7010 -> 7015 */
    {0x0D, 33, {"F0 0A 00 02 00 0D 01 1A 00 55"}},                                             /* :36-37, 7016 -> 7049 */
    {0x10, 414, {"F0 0A 00 02 00 10 00 1C 00 55"}},                                            /* :39-43, 7050 -> 7464 */
    {0x0A, 10, {"F0 19 00 02 00 0A FF 7F 00 00 00 00 00 00 3F 00 00 00 00 00 00 00 E2 01 55"}}, /* :45-47, 7465 -> 7475 */
};

static const char *const SONY05[] = {   /* :65-66 */
    "F0 69 00 01 53 05 05 14 05 14 01 00 00 00 02 AA 00 AA 00 54 01 54 01 00 00 00 00 07 80 FF F2 00 F0 00 2E 01 00 00 "
    "A0 36 1A 0C 09 05 25 D4 30 08 04 04 00 00 00 00 00 00 00 00 00 00 00 00 00 00",
    "00 00 00 00 01 00 10 00 10 07 00 00 00 00 00 00 00 00 00 DD DD 00 00 F3 00 70 00 00 00 00 00 70 00 00 00 00 00 11 "
    "95 0C 55",
    NULL};
static const char *const SONY06[] = {   /* :68 */
    "F0 30 00 01 53 06 82 00 CE 3F D8 0F 10 EE 3E 51 44 5E 00 01 00 1C 28 28 1B 00 CD 3F 00 00 87 00 45 02 00 00 00 00 "
    "00 00 00 00 00 00 00 91 07 55",
    NULL};

/* A capture frame, fragments concatenated, decoded by fr_decode: a faulty copy does not pass the checksum.
 * Returns the length of the message, type included; 0 if the frame does not decode. */
static uint16_t capture_msg(const char *const *hex, size_t n_hex, uint8_t *msg, size_t cap)
{
    uint8_t b[BSK_FRAME_MAX];
    size_t n = 0;
    bsk_frame_t f;
    for (size_t i = 0; i < n_hex && hex[i]; i++) n += fr_hex(hex[i], b + n, sizeof b - n);
    if (fr_decode(b, n, &f) != E_OK || f.len > cap) return 0;
    memcpy(msg, f.msg, f.len);
    return f.len;
}

/* The Sony, its handshake LENS_CS high before the board starts; `seen`: the PHY reads it
 * (ps_lens_cs_start). */
static void sony(bool seen)
{
    bool ok = true;
    for (size_t i = 0; i < sizeof SONY / sizeof SONY[0]; i++) {
        uint8_t m[BSK_MSG_MAX];
        uint16_t n = capture_msg(SONY[i].hex, 4, m, sizeof m);
        ok = ok && n && m[0] == SONY[i].type;
        ps_answer(SONY[i].type, m, n, (uint64_t)SONY[i].delay_ms * MS);
    }
    g_ps.n05 = capture_msg(SONY05, 4, g_ps.m05, sizeof g_ps.m05);
    g_ps.n06 = capture_msg(SONY06, 4, g_ps.m06, sizeof g_ps.m06);
    CHECK(ok && g_ps.n05 && g_ps.m05[0] == 0x05 && g_ps.n06 && g_ps.m06[0] == 0x06,
          "the Sony's frames decode (checksum, length), each of the expected type");
    g_ps.flow_on_0a = true;
    g_ps.handshake = true;
    g_ps.mute_cs_high = true;
    ps_lens_cs_start(true, seen);
}

/* The Sony left powered, its LENS_CS high before the board starts and read at POWERING: BODY_CS lowered again 3 ms
 * after its rise, not at the 500 ms deadline; a single 0x01, on the drop of LENS_CS, served; READY with the capture's
 * name, LensType2 0x8025 and position 16334. A 0x01 sent while LENS_CS is high goes unanswered. */
static void t_sony_cs_high(void)
{
    long iu, id, i01, i07;
    bsk_status_t s;
    printf("Sony left powered, LENS_CS already high: seen, 3 ms, BODY_CS low, 0x01 on the drop, READY\n");
    boot();
    sony(true);
    ps_presence(true);
    run_for(3000 * MS);
    iu = act(0, PS_BODY_CS);
    while (iu >= 0 && !g_ps_log[iu].on) iu = act((size_t)iu + 1, PS_BODY_CS);
    id = iu >= 0 ? act((size_t)iu + 1, PS_BODY_CS) : -1;
    CHECK(iu >= 0 && t_of(iu) == T0 + 115 * MS, "BODY_CS high 15 ms after the low");
    CHECK(id >= 0 && !g_ps_log[id].on && t_of(id) == T0 + 118 * MS,
          "LENS_CS already high seen on the level: BODY_CS low 3 ms after the high, not at the 500 ms deadline");
    i01 = sent(0, 2, 0x01);
    CHECK(i01 >= 0 && t_of(i01) == T0 + 118 * MS + 1100, "0x01 on the drop of LENS_CS, 1.1 ms after BODY_CS low (%llu)",
          (unsigned long long)(t_of(i01) - T0));
    CHECK(count_sent(0, ps_now(), 0x01) == 1, "a single 0x01");
    i07 = sent(0, 2, 0x07);
    CHECK(i07 >= 0 && t_of(i07) == t_of(i01) + 6 * MS, "0x01 served: the 0x07 at its reply, 6 ms after");
    s = status();
    CHECK(s.session_state == SESSION_READY && entered(SESSION_RECOVERING, 0) == 0, "READY, without resume");
    CHECK(!strcmp(s.lens_name, "FE 24-105mm F4 G OSS") && s.lens_id_product == 0x8025,
          "identity: the 0x3F name and the LensType2 0x8025 from the capture ('%s', 0x%04X)", s.lens_name,
          (unsigned)s.lens_id_product);
    CHECK(s.position_valid && s.focus_position == 16334, "position: that of the capture's 0x06, 16334");
    CHECK(bsk_bench_refused() == refused0, "no frame refused by bench_core");
}

/* The same Sony, LENS_CS known only by its edges (`seen` false): SESSION believes it low. Replays the unpublished
 * capture of the same session (head of this section): the handshake goes to the end of its 500 ms, BODY_CS drops,
 * and the 0x01 goes out at once, LENS_CS still high: unanswered. The second try, 300 ms later, LENS_CS dropped, is
 * served. */
static void t_sony_edges_only(void)
{
    long i01, i01b;
    printf("the same Sony, LENS_CS known by its edges alone (not read at POWERING): 0x01 at 500 ms, without reply; the 2nd served\n");
    boot();
    sony(false);
    ps_presence(true);
    run_for(3000 * MS);
    i01 = sent(0, 2, 0x01);
    CHECK(i01 >= 1 && t_of(i01) == T0 + 615 * MS && g_ps_log[i01 - 1].kind == PS_BODY_CS && !g_ps_log[i01 - 1].on,
          "0x01 at the handshake's deadline, at the instant BODY_CS drops (capture: powering 4990, "
          "identifying 5605)");
    i01b = i01 >= 0 ? sent((size_t)i01 + 1, 2, 0x01) : -1;
    CHECK(i01b >= 0 && t_of(i01b) == t_of(i01) + 300 * MS && sent((size_t)i01 + 1, 2, 0x07) > i01b,
          "0x01 sent with LENS_CS high: without reply; the second, 300 ms later, served");
    CHECK(status().session_state == SESSION_READY, "READY");
}

/* ─────────────────────────── the handshake line ───────────────────────────
 * Each outcome of the handshake leaves a line `* std <t> step=handshake …` under LOG ON. The instants and the
 * durations are written by hand: BODY_CS high at T0 + 115 ms (rails 100 ms, BODY_CS low 15 ms), LENS_CS raised and
 * lowered 1.1 ms after BODY_CS by the responder (HS_US), 3 ms hold, 500 ms per deadline. */

/* The `* std … step=handshake` line of the journal since the last call (the first one), "" if there is none; `n_std`:
 * how many (`* std … step=08` is another one, t_body08_journal). */
static const char *std_line(size_t *n_std)
{
    static char l[400], b[400];
    uint32_t g;
    size_t n;
    l[0] = 0;
    *n_std = 0;
    while ((n = bsk_journal_take(b, sizeof b - 1, &g)) > 0) {
        b[n] = 0;
        if (strncmp(b, "* std ", 6) || !strstr(b, " step=handshake ")) continue;
        if ((*n_std)++ == 0) memcpy(l, b, n + 1);
    }
    return l;
}

static void hs_boot(void)
{
    size_t n;
    boot();
    bsk_journal_init(ps_now);
    bsk_journal_set(true, false);
    (void)std_line(&n);
}

/* Each outcome of the handshake, one `* std <t> step=handshake` line (PROTOCOL.md § 3): ok with the rise of LENS_CS
 * measured from BODY_CS high (1100 µs for the 135, 0 for the Sony already high); LENS_CS_never_high at the deadline of
 * its rise; LENS_CS_stuck_high at the deadline of its drop. */
static void t_hs_journal(void)
{
    const char *l;
    size_t n;
    printf("handshake: its result in the log, in each of its outcomes\n");

    hs_boot();
    lens_135();
    ps_presence(true);
    run_for(1000 * MS);
    l = std_line(&n);
    CHECK(n == 1 && !strcmp(l, "* std 1120 step=handshake result=ok lens_cs_up_us=1100"),
          "LENS_CS raised 1.1 ms after BODY_CS, dropped: ok, lens_cs_up_us=1100, on the drop ('%s', %zu)", l, n);

    hs_boot();
    sony(true);
    ps_presence(true);
    run_for(1000 * MS);
    l = std_line(&n);
    CHECK(n == 1 && !strcmp(l, "* std 1119 step=handshake result=ok lens_cs_up_us=0"),
          "the Sony, LENS_CS already high: ok, lens_cs_up_us=0 ('%s', %zu)", l, n);

    hs_boot();
    sony(false);
    ps_presence(true);
    run_for(1000 * MS);
    l = std_line(&n);
    CHECK(n == 1 && !strcmp(l, "* std 1615 step=handshake result=LENS_CS_never_high"),
          "LENS_CS never seen high: the deadline of its rise, 500 ms after BODY_CS high ('%s', %zu)", l, n);

    hs_boot();
    lens_135();
    g_ps.handshake = false;
    ps_lens_cs(true, T0 + 117 * MS);
    ps_presence(true);
    run_for(1000 * MS);
    l = std_line(&n);
    CHECK(n == 1 && !strcmp(l, "* std 1620 step=handshake result=LENS_CS_stuck_high lens_cs_up_us=2000"),
          "LENS_CS raised 2 ms after BODY_CS, never dropped: the deadline of its drop, 500 ms after BODY_CS low "
          "('%s', %zu)", l, n);
    bsk_journal_set(false, false);
}

/* ─────────────────────────── delays under lag ───────────────────────────
 * A minimum delay that follows an action of the board counts from the real instant of the action, even when the session
 * task has fallen behind: counted from the scheduled instant, a late step would perform two actions together that must
 * be apart. A deadline that bounds a wait for the lens is still judged on the date of the event. The lag is played by
 * holding back the steps: the scripted PHY advances its clock and dates what arrives, no step reads it, then one step
 * at the real instant; each hardware call is dated by the PHY's clock at its call. The delays are written by hand:
 * 50 ms after each rail, 15 ms of BODY_CS low before it is raised, 3 ms of BODY_CS high held after LENS_CS seen high,
 * 100 ms between the 0x1C and the 0x10 08 of the driver's homing (session.c). */

/* No step until `t`, then one step at `t`. */
static void lag(uint64_t t)
{
    ps_run(t);
    bsk_session_step(t);
    note_state(t);
}

/* Like run_to, each step `late` after the instant at which the PHY or the session has something to do. */
static void run_late(uint64_t t_end, uint64_t late)
{
    for (;;) {
        uint64_t t = ps_next(), ts = bsk_session_next();
        if (ts < t) t = ts;
        t = t >= t_end - late ? t_end : t + late;
        ps_run(t);
        bsk_session_step(t);
        note_state(t);
        if (t >= t_end) break;
    }
}

static long rail_on(bsk_rail_t rail)
{
    for (long i = act(0, PS_RAIL); i >= 0; i = act((size_t)i + 1, PS_RAIL))
        if (g_ps_log[i].rail == rail && g_ps_log[i].on) return i;
    return -1;
}

/* The real gaps between the calls of the first start in the scripted PHY's journal, each at least its delay. `cs_us`:
 * LENS_CS raised by the lens this long after BODY_CS high (the responder: 1.1 ms), 0 if it already was; BODY_CS
 * high is held at least 3 ms after it is raised and after LENS_CS is raised. */
static void gaps_hold(const char *what, uint64_t cs_us)
{
    long lg = rail_on(BSK_RAIL_LOGIC), mo = rail_on(BSK_RAIL_MOTOR), li = act(0, PS_LINES), hi = act(0, PS_BODY_CS), lo;
    while (hi >= 0 && !g_ps_log[hi].on) hi = act((size_t)hi + 1, PS_BODY_CS);
    lo = hi >= 0 ? act((size_t)hi + 1, PS_BODY_CS) : -1;
    CHECK(lg >= 0 && mo >= 0 && t_of(mo) >= t_of(lg) + 50 * MS, "%s: motor rail %lld µs after the logic rail, 50 ms at least",
          what, (long long)(t_of(mo) - t_of(lg)));
    CHECK(mo >= 0 && li >= 0 && g_ps_log[li].on && t_of(li) >= t_of(mo) + 50 * MS,
          "%s: lines driven %lld µs after the motor rail, 50 ms at least", what, (long long)(t_of(li) - t_of(mo)));
    CHECK(li >= 0 && hi >= 0 && t_of(hi) >= t_of(li) + 15 * MS,
          "%s: BODY_CS high %lld µs after the lines and BODY_CS low, 15 ms at least", what, (long long)(t_of(hi) - t_of(li)));
    CHECK(hi >= 0 && lo >= 0 && !g_ps_log[lo].on && t_of(lo) >= t_of(hi) + cs_us + 3 * MS,
          "%s: BODY_CS lowered again %lld µs after its rise (LENS_CS raised %llu µs after it), 3 ms at least after LENS_CS high",
          what, (long long)(t_of(lo) - t_of(hi)), (unsigned long long)cs_us);
}

/* The logic rail on at T0, then 150 ms without a step, then a step, then steps on time. The motor rail goes at the
 * late step, each following delay counts from it: lines 50 ms after, BODY_CS high 15 ms after, then the responder's
 * handshake (1.1 ms, 3 ms, 1.1 ms), the 0x01 and the init, READY. Counted from the scheduled instants, the motor rail,
 * the lines and BODY_CS low and high would all go at T0 + 150 ms, together. */
static void t_lag_audit(void)
{
    long i01;
    printf("delays under lateness: 150 ms without a step after the logic rail (audit R-02), each delay counted from the action\n");
    boot();
    lens_135();
    ps_presence(true);
    run_for(1 * MS);
    lag(T0 + 150 * MS);
    run_for(3000 * MS);
    gaps_hold("135, 150 ms without a step", 1100);
    CHECK(t_of(rail_on(BSK_RAIL_MOTOR)) == T0 + 150 * MS && t_of(act(0, PS_LINES)) == T0 + 200 * MS,
          "motor rail at the late step, T0 + 150 ms; lines 50 ms after it");
    i01 = sent(0, 2, 0x01);
    CHECK(i01 >= 0 && t_of(i01) == T0 + 215 * MS + 2200 + 3 * MS && count_sent(0, ps_now(), 0x01) == 1,
          "BODY_CS high at T0 + 215 ms, then the handshake: a 0x01, on the drop of LENS_CS");
    CHECK(status().session_state == SESSION_READY && entered(SESSION_RECOVERING, 0) == 0, "READY, without resume");
}

/* Each step 60 ms late (more than each start-up delay): each action goes from a late step, and each delay that follows
 * it counts from that step. The 135 raises LENS_CS 1.1 ms after BODY_CS; the Sony that stayed powered already holds it
 * high. The handshake line measures the rise of LENS_CS from BODY_CS raised, in real time: 1100 µs, and 0 for the Sony,
 * where it is high before (BODY_CS raised by a step late on the deadline that raises it). Nothing else: 60 ms late, no
 * pair is within its 2 ms window. */
static void t_lag_steps(void)
{
    const char *l;
    size_t n;
    printf("delays under lateness: each startup step 60 ms late, the 135 and the Sony with LENS_CS already high\n");
    hs_boot();
    lens_135();
    ps_presence(true);
    run_late(T0 + 1000 * MS, 60 * MS);
    gaps_hold("135, steps 60 ms late", 1100);
    l = std_line(&n);
    CHECK(n == 1 && strstr(l, " step=handshake result=ok lens_cs_up_us=1100") && sent(0, 2, 0x01) >= 0,
          "135: handshake ok, LENS_CS raised 1100 µs after the actual BODY_CS, then the 0x01 ('%s', %zu)", l, n);

    hs_boot();
    sony(true);
    ps_presence(true);
    run_late(T0 + 1000 * MS, 60 * MS);
    gaps_hold("Sony, steps 60 ms late", 0);
    l = std_line(&n);
    CHECK(n == 1 && strstr(l, " step=handshake result=ok lens_cs_up_us=0") && sent(0, 2, 0x01) >= 0,
          "Sony: handshake ok, LENS_CS already high, 0, then the 0x01 ('%s', %zu)", l, n);
    bsk_journal_set(false, false);
}

/* LENS_CS raised at T0 + 116.1 ms, read by a step that begins before it, at T0 + 116 ms (the board's PHY dates an edge
 * at its interrupt, during the step): the 3 ms of BODY_CS high hold count from the rise, not from the start of the
 * step. */
static void t_lag_edge_in_step(void)
{
    printf("delays: LENS_CS raised during the step that reads it, 3 ms counted from the rise\n");
    boot();
    lens_135();
    ps_presence(true);
    run_to(T0 + 115 * MS);
    ps_run(T0 + 115 * MS + 1100);
    bsk_session_step(T0 + 115 * MS + 1000);
    note_state(T0 + 115 * MS + 1000);
    run_for(3000 * MS);
    gaps_hold("135, LENS_CS raised during the step", 1100);
    CHECK(status().session_state == SESSION_READY, "READY");
}

/* The driver's homing (the init's 0x10 unanswered, t_10_missing): its 8 s deadline read 150 ms late. The 0x1C goes
 * at the late step, the 0x10 08 at least 100 ms after it; counted from the deadline, both would go in the same step. */
static void t_lag_home(void)
{
    uint64_t t10;
    long i1c, ih;
    printf("delays under lateness: the stop of the driver's homing read 150 ms late, the 0x10 08 100 ms after the 0x1C\n");
    boot();
    lens_135();
    g_ps.skip[0x10] = 1;
    g_ps.flow = true;
    ps_presence(true);
    t10 = until_sent10(0x1F);
    run_to(t10 + 8000 * MS - 1);
    lag(t10 + 8150 * MS);
    run_for(3000 * MS);
    i1c = sent(0, 1, 0x1C);
    for (ih = sent(0, 2, 0x10); ih >= 0 && g_ps_log[ih].frame.msg[1] != 0x08; ih = sent((size_t)ih + 1, 2, 0x10)) {}
    CHECK(t10 && i1c >= 0 && t_of(i1c) == t10 + 8150 * MS, "0x1C at the late step, 8150 ms after the 0x10 1F");
    CHECK(i1c >= 0 && ih >= 0 && t_of(ih) >= t_of(i1c) + 100 * MS, "0x10 08 %lld µs after the 0x1C, 100 ms at least",
          (long long)(t_of(ih) - t_of(i1c)));
    CHECK(status().session_state == SESSION_READY, "READY");
}

/* Waits for the lens are still judged on the date of the event: LENS_CS raised 1.1 ms after BODY_CS high, read 585 ms
 * later, after the deadline for its rise (500 ms), is on time: handshake ok, 1100 µs, BODY_CS held 3 ms from the step
 * that reads it; the response to the 0x01, 5 ms after it, read 400 ms later, after its deadline (300 ms), serves it: a
 * single 0x01, the 0x07 at the late step. */
static void t_lag_waits(void)
{
    const char *l;
    size_t n;
    long i01, i07;
    uint64_t t01 = T0 + 115 * MS + 2200 + 3 * MS;
    printf("lens waits under lateness: an event dated before its deadline is on time\n");
    hs_boot();
    lens_135();
    ps_presence(true);
    run_to(T0 + 115 * MS);
    lag(T0 + 700 * MS);
    run_for(1000 * MS);
    l = std_line(&n);
    CHECK(n == 1 && !strcmp(l, "* std 1704 step=handshake result=ok lens_cs_up_us=1100"),
          "LENS_CS read after the deadline of its rise: ok, 1100 µs, BODY_CS low 3 ms after the late step ('%s', %zu)", l,
          n);
    bsk_journal_set(false, false);

    boot();
    lens_135();
    ps_presence(true);
    run_to(t01);
    i01 = sent(0, 2, 0x01);
    lag(t01 + 400 * MS);
    i07 = sent(0, 2, 0x07);
    CHECK(i01 >= 0 && t_of(i01) == t01 && count_sent(0, ps_now() + 1, 0x01) == 1 && i07 >= 0 && t_of(i07) == t01 + 400 * MS,
          "the reply to the 0x01 read after its deadline: served, the 0x07 at the late step, no resend of the 0x01");
}

/* Telemetry stops in READY: RECOVERING 2 s after the last 0x06 (plus 1 µs), the session forgotten with its loop,
 * POWERING 3 s later without a rail cut, and a new 0x01. */
static void t_loss(void)
{
    uint64_t tl, tr;
    printf("READY, no more telemetry: loss at 2 s (E6), RECOVERING, new try\n");
    boot();
    lens_135();
    ps_presence(true);
    run_for(3000 * MS);
    CHECK(status().session_state == SESSION_READY, "READY");
    g_ps.flow = false;
    g_ps.handshake = false;
    tl = 0;
    for (size_t j = 0; j < g_ps_n; j++)
        if (g_ps_log[j].kind == PS_SEND && g_ps_log[j].frame.msg[0] == 0x04) tl = g_ps_log[j].t + 3 * MS;   /* 0x06 */
    run_for(10000 * MS);
    tr = entered(SESSION_RECOVERING, 0);
    CHECK(tr == tl + 2000 * MS + 1, "RECOVERING 2 s after the last 0x06 (gap %lld µs)", (long long)(tr - tl));
    CHECK(count_sent(tr, tr + 3000 * MS, 0x03) == 0, "the session forgotten: loop stopped");
    CHECK(entered(SESSION_POWERING, chg_index_after(tr)) == tr + 3000 * MS, "POWERING 3 s after (without cut)");
    CHECK(sent(0, 2, 0x01) >= 0 && count_sent(tr + 3000 * MS, ps_now(), 0x01) >= 1, "new attempt: 0x01");
}

static bsk_mark_t mark_now(bool *ok);

/* Telemetry from a previous session, received after the forget, does not count in the next one. The 135 in READY, then
 * CMD_ATTACH (`b`): forget(), the loop stopped; the 0x05 then the 0x06 of the last pair, still in flight, arrive 2 and
 * 3 ms later (the stream delays, FLOW_05_US and FLOW_06_US of the responder; the stream frames as they are). The next
 * lens returns the F051's 0x07: not a Samyang, its loop is started only at the end of the init (the 0x0A answered); it
 * answers neither the 0x3F nor the 0x08 (tolerated, three sends each, 900 and 1200 ms): from these frames to the end of
 * the init, more than 2 s. Its stream resumes at its 0x0A (flow_on_0a). The earlier 0x06 carries a different position
 * from those of the next stream (1000 steps more). Expected, computed by hand: the loop's first 0x05 arrives 2 ms after
 * its first 0x04; it serves S_FIRST05 and S_PROBE05; the end of the start waits for the loop's first 0x06, 3 ms after
 * that 0x04 (S_MARK: the mark, none, the store is empty, and a 0x06 of this very loop): READY at that instant, not at
 * the end of the init nor at the 0x05; READY holds as long as the stream runs; the mark set here is at the stream's
 * position, direction unknown (no change seen in the session: the earlier 0x06 does not count); the stream stopped,
 * RECOVERING 2 s after its last 0x06 (plus 1 µs, on_frame), not before. If the earlier frames counted: READY at the
 * response to the 0x0A (S_FIRST05 and S_PROBE05 served by the earlier 0x05, S_MARK by the earlier 0x06), and the loss
 * at the same instant (deadline armed on the earlier 0x06, more than 2 s earlier); the earlier 0x06 read, READY at the
 * first 0x05 and the mark in the decreasing direction. */
static void t_stale_telemetry(void)
{
    size_t from, ci;
    long i0a, i04;
    uint64_t tb, ta, t06, tl, tr;
    uint8_t old06[BSK_MSG_MAX];
    uint16_t pos;
    bsk_mark_t m;
    bool ok;
    printf("the telemetry of a previous session, received after it is forgotten, does not serve the next one\n");
    boot();
    lens_135();
    ps_presence(true);
    run_for(3000 * MS);
    CHECK(status().session_state == SESSION_READY, "the 135: READY");
    ps_answer(0x07, TAMRON07, sizeof TAMRON07, 5 * MS);
    no_answer(0x08);
    g_ps.flow = false;                              /* turned back on by its 0x0A (flow_on_0a) */
    g_ps.handshake = true;
    tb = ps_now();
    from = g_ps_n;
    ci = n_chg;
    (void)cmd(CMD_ATTACH, 0);
    pos = (uint16_t)(g_ps.m06[3] | g_ps.m06[4] << 8);
    memcpy(old06, g_ps.m06, g_ps.n06);
    old06[3] = (uint8_t)(pos + 1000);               /* earlier position: 1000 steps more than that of the next stream */
    old06[4] = (uint8_t)((pos + 1000) >> 8);
    ps_frame(1, g_ps.m05, g_ps.n05, tb + 2 * MS);
    ps_frame(1, old06, g_ps.n06, tb + 3 * MS);
    run_for(6000 * MS);
    i0a = sent(from, 2, 0x0A);
    ta = t_of(i0a) + 5 * MS;                        /* the response to the 0x0A: the end of the init */
    i04 = i0a >= 0 ? sent((size_t)i0a + 1, 1, 0x04) : -1;   /* the loop's first 0x04 */
    t06 = t_of(i04) + 3 * MS;                       /* FLOW_06_US */
    CHECK(i0a >= 0 && ta > tb + 3 * MS + 2000 * MS, "the init ends more than 2 s after the earlier 0x06 (%lld µs)",
          (long long)(ta - tb));
    CHECK(i04 > i0a && t_of(i04) >= ta && sent(from, 1, 0x04) == i04, "the loop started at the end of the init, not before");
    CHECK(entered(SESSION_READY, ci) == t06,
          "READY at the first 0x06 of the session's loop (%lld µs after the end of the init), not before",
          (long long)(entered(SESSION_READY, ci) - ta));
    CHECK(status().session_state == SESSION_READY && entered(SESSION_RECOVERING, ci) == 0,
          "READY holds while the stream runs: no loss");
    (void)cmd(CMD_SET_MARK, BSK_MARK_HERE);
    m = mark_now(&ok);
    CHECK(ok && m.position == pos && m.approach_dir == BSK_APPROACH_UNKNOWN,
          "the mark set here: %u, direction unknown, the earlier 0x06 does not count (%u, direction %u)", (unsigned)pos,
          (unsigned)m.position, (unsigned)m.approach_dir);
    g_ps.flow = false;
    tl = 0;
    for (size_t j = 0; j < g_ps_n; j++)
        if (g_ps_log[j].kind == PS_SEND && g_ps_log[j].frame.msg[0] == 0x04) tl = g_ps_log[j].t + 3 * MS;   /* 0x06 */
    run_for(3000 * MS);
    tr = entered(SESSION_RECOVERING, ci);
    CHECK(tr == tl + 2000 * MS + 1, "the stream stopped: RECOVERING 2 s after its last 0x06 (gap %lld µs)",
          (long long)(tr - tl));
}

static void home_still_at_due(uint64_t tr);   /* further down, with the scripted motor */

/* The loss detector is armed from the entry, never from the last telemetry. The driver's homing (the init stopped at
 * the 0x0B), the response to the 0x10 08 at tr (700 ms, lens_135); stillness is established at the homing deadline,
 * tr + 3 s (still_ms), by home_still_at_due, and the start ends there, without a mark (empty store): READY, its last
 * telemetry 60 to 77 ms old. Expected, by hand: READY at tr + 3 s; RECOVERING 2 s after the entry, tr + 5 s plus 1 µs
 * (watch), neither before nor from the last telemetry. The same in RESTORING: t_restore_homing. */
static void t_loss_from_entry(void)
{
    long i10;
    uint64_t tr;
    printf("READY entered with telemetry over 2 s old: the loss 2 s after entering, not at the same instant\n");
    boot();
    lens_135();
    g_ps.flow = true;
    no_answer(0x0B);
    ps_presence(true);
    for (i10 = -1; i10 < 0 && ps_now() < T0 + 5000 * MS; i10 = sent(0, 2, 0x10)) run_for(1 * MS);
    tr = t_of(i10) + 700 * MS;                      /* the response to the 0x10 08 */
    CHECK(i10 >= 0 && g_ps_log[i10].frame.msg[1] == 0x08, "the driver's homing: 0x10 08");
    home_still_at_due(tr);
    run_to(tr + 5100 * MS);
    CHECK(entered(SESSION_READY, 0) == tr + 3000 * MS, "READY at the homing's deadline (%lld µs after the reply)",
          (long long)(entered(SESSION_READY, 0) - tr));
    CHECK(entered(SESSION_RECOVERING, 0) == tr + 5000 * MS + 1, "RECOVERING 2 s after entering READY (%lld µs after it)",
          (long long)(entered(SESSION_RECOVERING, 0) - tr - 3000 * MS));
}

/* lens_rx's guard covers the 0x05: no cyclic frame received before the session's loop is started is read. The 135
 * in READY (ring in aperture), then CMD_ATTACH (`b`): forget(), the loop stopped; the 0x05 of the last pair arrives
 * 2 ms later (FLOW_05_US), but carries 01 at offset 62 (aperture) and a nominal focal length of 500 (50 mm); the next
 * stream carries 03 (focus) and the focal length of the 135 of the traces (1350). The next lens is that of
 * t_stale_telemetry (the F051's 0x07, neither 0x3F nor 0x08): its loop is started only at the end of the init, more
 * than 2 s later. Expected, by hand: until the loop's first 0x05 (2 ms after its first 0x04), the ring's role stays
 * unknown (ring_forget), the loop's first 0x04 goes without the bit (04 00 00 19 81: the earlier 0x05 would have set
 * it, 83) and no read is requested from the store (no key: neither the focal length nor the earlier 0x05 counts; the
 * earlier key, the F051's identity and 50 mm, would be 010334c100032); at the loop's first 0x05, the focus role, the
 * key requested once; the mark set in READY stored under the stream's key, 01 03 34 C1, 00 (no 0x08), 135 mm:
 * 010334c100087. If the earlier 0x05 counted: aperture and bit set from it, a read requested under the 50 mm key at
 * the response to the 0x07. */
static bool body_all(size_t from, bool on);

static void t_stale_05(void)
{
    size_t from;
    long i04;
    uint32_t r0, v = 0;
    uint64_t tb, t05;
    uint8_t old05[BSK_MSG_MAX];
    printf("the 0x05 of a previous session, received after it is forgotten: neither the ring, nor the 0x04's bit, nor the mark's key\n");
    boot();
    lens_135();
    ps_presence(true);
    run_for(3000 * MS);
    CHECK(status().session_state == SESSION_READY && status().ring == RING_APERTURE, "the 135: READY, ring on aperture");
    ps_answer(0x07, TAMRON07, sizeof TAMRON07, 5 * MS);
    no_answer(0x08);
    g_ps.flow = false;                              /* turned back on by its 0x0A (flow_on_0a) */
    g_ps.handshake = true;
    memcpy(old05, g_ps.m05, g_ps.n05);
    old05[63] = 0x01;                               /* the earlier offset 62: aperture */
    old05[27] = (uint8_t)500;                       /* the earlier nominal focal length, offsets 26-27: 50 mm */
    old05[28] = (uint8_t)(500 >> 8);
    g_ps.m05[63] = 0x03;                            /* the next stream: focus, 135 mm (m05[27-28] unchanged) */
    tb = ps_now();
    from = g_ps_n;
    (void)cmd(CMD_ATTACH, 0);
    r0 = g_store_sim.requests;
    ps_frame(1, old05, g_ps.n05, tb + 2 * MS);
    for (i04 = -1; i04 < 0 && ps_now() < tb + 6000 * MS; i04 = sent(from, 1, 0x04)) run_for(1 * MS);
    t05 = t_of(i04) + 2 * MS;                       /* FLOW_05_US: the loop's first 0x05 */
    CHECK(i04 >= 0 && t_of(i04) > tb + 2000 * MS && ps_now() < t05, "the loop started more than 2 s after the earlier 0x05");
    CHECK(i04 >= 0 && g_ps_log[i04].frame.msg[4] == 0x81, "the loop's first 0x04 without the bit (0x%02X)",
          i04 >= 0 ? g_ps_log[i04].frame.msg[4] : 0);
    CHECK(status().ring == RING_UNKNOWN, "before the loop's first 0x05: the ring unknown (%u)", status().ring);
    CHECK(g_store_sim.requests == r0, "before the loop's first 0x05: no key, nothing requested from the store (%u)",
          (unsigned)(g_store_sim.requests - r0));
    run_to(t05);
    CHECK(status().ring == RING_FOCUS && g_store_sim.requests == r0 + 1,
          "at the loop's first 0x05: focus, the key requested once (%u, %u)", status().ring,
          (unsigned)(g_store_sim.requests - r0));
    from = g_ps_n;
    run_for(1000 * MS);
    CHECK(status().session_state == SESSION_READY && body_all(from, false), "READY, each 0x04 without the bit");
    (void)cmd(CMD_SET_MARK, BSK_MARK_HERE);
    run_for(10 * MS);
    CHECK(store_sim_peek("010334c100087", &v) && !store_sim_peek("010334c100032", &v),
          "the mark stored under the stream's key, 010334c100087, not under that of the earlier 0x05");
}

/* A 0x05 or a 0x06 too short to be read is not received. lens_rx reads a 0x05 only from 29 bytes (the focal
 * length, offsets 26-27, msg[27-28]) and a 0x06 only from 12 (the limits, offsets 7-10, msg[8-11]): the stream returns
 * them with 28 and 11 bytes, the same bytes truncated. The 135 in READY, ring in aperture (offset 62 at 01); the last
 * whole pair carries a pulse toward closed (offset 60 at 01, msg[61]): a single one, not a third (two pulses per
 * third). Expected, by hand: the 0x03 setpoint does not change (replaying the pulse at each truncated 0x05 would make a
 * third at the next one); RECOVERING 2 s after the last whole 0x06, plus 1 µs (watch), 3 ms after the 0x04 of its pair
 * (FLOW_06_US); if they counted, no loss as long as the truncated stream runs. */
static struct { unsigned k; uint64_t t04; } SH;
static bool setpoint(uint16_t code);

static void short_hook(const bsk_frame_t *f, uint64_t t)
{
    if (f->cls != 1 || f->msg[0] != 0x04) return;
    if (SH.k++ == 0) {                              /* the last whole pair: one pulse */
        g_ps.m05[61] = 0x01;
        SH.t04 = t;
        return;
    }
    g_ps.m05[61] = 0x00;
    g_ps.n05 = 28;                                  /* one byte less than the focal length */
    g_ps.n06 = 11;                                  /* one byte less than the limits */
}

static void t_short_05_06(void)
{
    long i03;
    uint16_t code;
    size_t ci;
    uint64_t tl;
    printf("a 0x05 or a 0x06 too short to be read: neither the loss re-armed, nor the ring's pulse replayed\n");
    boot();
    lens_135();
    ps_presence(true);
    run_for(3000 * MS);
    CHECK(status().session_state == SESSION_READY && status().ring == RING_APERTURE, "READY, ring on aperture");
    i03 = -1;
    for (size_t j = 0; j < g_ps_n; j++)
        if (g_ps_log[j].kind == PS_SEND && g_ps_log[j].frame.msg[0] == 0x03) i03 = (long)j;
    code = i03 >= 0 ? (uint16_t)(g_ps_log[i03].frame.msg[4] | g_ps_log[i03].frame.msg[5] << 8) : 0;
    ci = n_chg;
    SH.k = 0;
    g_ps.on_send = short_hook;
    run_for(1500 * MS);
    tl = SH.t04 + 3 * MS;                           /* the last whole 0x06 */
    CHECK(SH.k > 50 && setpoint(code), "the truncated stream: the setpoint stays 0x%04X, the pulse is not replayed", code);
    run_for(1500 * MS);
    CHECK(entered(SESSION_RECOVERING, ci) == tl + 2000 * MS + 1,
          "RECOVERING 2 s after the last whole 0x06, the truncated stream re-arms nothing (gap %lld µs)",
          (long long)(entered(SESSION_RECOVERING, ci) - tl));
    g_ps.on_send = NULL;
}

/* A 0x05 or a 0x06 too short to be read does not touch the acks: it is not received, and ack1d, ack1c say
 * "the last frame received" (lens_rx.h). lens_rx played alone, its loop started, frames written by hand: a 42-byte
 * 0x06, position and limits of the 135 (16384, 13873 / 30738), the ack 1D 00 at msg[40-41], the place of the acks
 * (BSK_FLOW_LEN06, samyang.md § 4.4); then an 11-byte 0x06 and a 28-byte 0x05, one less than the read (12, 29),
 * returned 0; then a 42-byte 0x06 carrying 1C 00; then a 2-byte 0x40, a received frame that carries no ack.
 * Expected: 1D alone after the first, unchanged after the two too-short ones; 1C alone after the second 0x06,
 * unchanged after a too-short one; none after the 0x40. */
static uint8_t rx(const uint8_t *m, uint16_t len)
{
    bsk_frame_t f = {.cls = 1, .seq = 0, .len = len};
    memcpy(f.msg, m, len);
    return lens_rx_frame(&f);
}

static void t_unread_acks(void)
{
    uint8_t m06[42] = {0x06, 0, 0, 0x00, 0x40, 0, 0, 0, 0x31, 0x36, 0x12, 0x78};   /* 16384; 0x3631, 0x7812 */
    uint8_t m05[28] = {0x05};
    static const uint8_t M40[] = {0x40, 0x00};
    const lens_rx_t *l = lens_rx();
    uint8_t r;
    printf("a 0x05 or a 0x06 too short to be read leaves the acks as they were (FZ2)\n");
    boot();
    lens_rx_forget();
    lens_rx_loop();
    m06[40] = 0x1D;
    r = rx(m06, 42);
    CHECK(r == 0x06 && l->ack1d && !l->ack1c, "0x06 read, 1D 00: ack1d alone (%02X, %d, %d)", r, l->ack1d, l->ack1c);
    r = rx(m06, 11);
    CHECK(r == 0 && l->ack1d && !l->ack1c, "0x06 of 11 bytes, not read: ack1d kept (%02X, %d, %d)", r, l->ack1d, l->ack1c);
    r = rx(m05, 28);
    CHECK(r == 0 && l->ack1d && !l->ack1c, "0x05 of 28 bytes, not read: ack1d kept (%02X, %d, %d)", r, l->ack1d, l->ack1c);
    m06[40] = 0x1C;
    r = rx(m06, 42);
    CHECK(r == 0x06 && !l->ack1d && l->ack1c, "0x06 read, 1C 00: ack1c alone (%02X, %d, %d)", r, l->ack1d, l->ack1c);
    r = rx(m06, 11);
    CHECK(r == 0 && !l->ack1d && l->ack1c, "0x06 of 11 bytes, not read: ack1c kept (%02X, %d, %d)", r, l->ack1d, l->ack1c);
    r = rx(M40, sizeof M40);
    CHECK(r == 0x40 && !l->ack1d && !l->ack1c, "0x40 received, without ack: none (%02X, %d, %d)", r, l->ack1d, l->ack1c);
}

/* The instant of the last 0x04 sent no later than `t`: its pair is served by the stream as it was then. */
static uint64_t last_04_at(uint64_t t)
{
    uint64_t r = 0;
    for (size_t j = 0; j < g_ps_n; j++)
        if (g_ps_log[j].kind == PS_SEND && g_ps_log[j].frame.cls == 1 && g_ps_log[j].frame.msg[0] == 0x04 && g_ps_log[j].t <= t)
            r = g_ps_log[j].t;
    return r;
}

/* One stream stopping, the other running. The 135 of the traces in READY: 0x05 and 0x06 of the stream 2 and
 * 3 ms after each 0x04 (FLOW_05_US, FLOW_06_US). Its 0x05 (SRC_T05) carries the aperture B2 11, offset 62 at 01 (AF:
 * mf=0), offset 64 (oss known), the nominal focal length 1350 (the mark's key); its 0x06 the position and the limits.
 * Expected, by hand:
 *   - the 0x06 alone stopped: everything it carries stays valid up to 2 s after its last one, to the µs, and is invalid
 *     1 µs later (the loss duration, watch): position not valid, position and limits at 0, CAP_LIMITS_REPORTED cleared;
 *     a goto and a mark set refused (E_LIMIT) as without any 0x06; the session stays READY (the 0x05 runs); the first
 *     0x06 that returns makes everything valid;
 *   - the 0x05 alone stopped, a mark set: 2 s plus 1 µs after its last one, the aperture reread at 0 (none), mf and oss
 *     unknown, the mark lost (the focal length, in its key, unknown), the ring's role kept (ring.c changes only on
 *     an offset 62 read); READY; nothing requested from the store, there is no key to read; the first 0x05 that returns
 *     gives back the mark (reread from the store) and mf. */
static void t_one_stream(void)
{
    uint64_t tl;
    bsk_status_t st;
    uint32_t q, r0;
    printf("one stream stopped, the other running: its data invalid after the loss duration, without loss\n");
    boot();
    lens_135();
    ps_presence(true);
    run_for(3000 * MS);
    CHECK(status().session_state == SESSION_READY && status().position_valid, "READY, the position valid");
    tl = last_04_at(ps_now()) + 3 * MS;             /* the last 0x06 */
    g_ps.n06 = 0;
    run_to(tl + 2000 * MS);
    CHECK(status().position_valid, "the 0x06 stopped: the position still valid 2 s after its last");
    run_to(tl + 2000 * MS + 1);
    st = status();
    CHECK(st.session_state == SESSION_READY && !st.position_valid && st.focus_position == 0 && st.focus_min == 0 &&
              st.focus_max == 0 && !(st.capabilities & CAP_LIMITS_REPORTED),
          "1 µs later: READY, neither position nor limits (%u, %d, %ld, %ld, 0x%lx)", st.session_state, st.position_valid,
          (long)st.focus_position, (long)st.focus_max, (unsigned long)st.capabilities);
    q = cmd(CMD_FOCUS_GOTO, 20000);
    CHECK(n_acks > 0 && ACKS[n_acks - 1].a.seq == q && ACKS[n_acks - 1].a.result == ACK_REJECTED &&
              ACKS[n_acks - 1].a.reason == E_LIMIT,
          "a goto refused as with no 0x06 at all: E_LIMIT");
    q = cmd(CMD_SET_MARK, BSK_MARK_HERE);
    CHECK(n_acks > 0 && ACKS[n_acks - 1].a.seq == q && ACKS[n_acks - 1].a.reason == E_LIMIT, "js refused: E_LIMIT");
    run_for(1000 * MS);
    CHECK(status().session_state == SESSION_READY, "the short 0x05: no loss");
    lens_135();                                     /* both streams */
    run_for(20 * MS);
    CHECK(status().position_valid && status().focus_max != 0, "the 0x06 back: the position and the limits valid");

    boot();
    lens_135();
    ps_presence(true);
    run_for(3000 * MS);
    (void)cmd(CMD_SET_MARK, BSK_MARK_HERE);
    run_for(10 * MS);
    st = status();
    CHECK(st.mark_valid && st.aperture_current == 0x11B2 && st.mf == BSK_NO && st.oss != BSK_UNKNOWN,
          "a mark set; the aperture B2 11, mf=0, oss known");
    tl = last_04_at(ps_now()) + 2 * MS;             /* the last 0x05 */
    g_ps.n05 = 0;
    r0 = g_store_sim.requests;
    run_to(tl + 2000 * MS);
    st = status();
    CHECK(st.aperture_current == 0x11B2 && st.mf == BSK_NO && st.mark_valid, "the 0x05 stopped: valid 2 s after its last");
    run_to(tl + 2000 * MS + 1);
    st = status();
    CHECK(st.session_state == SESSION_READY && st.position_valid && st.aperture_current == 0 && st.mf == BSK_UNKNOWN &&
              st.oss == BSK_UNKNOWN && !st.mark_valid && st.ring == RING_APERTURE,
          "1 µs later: READY, the position valid; no aperture, no mf, no oss, no mark; the ring kept "
          "(%u, %d, 0x%04X, %u, %u, %d, %u)", st.session_state, st.position_valid, st.aperture_current, st.mf, st.oss,
          st.mark_valid, st.ring);
    CHECK(g_store_sim.requests == r0, "no key: nothing requested from the store (%u)", (unsigned)(g_store_sim.requests - r0));
    g_ps.n05 = (uint16_t)sources135_msg(SRC_T05, g_ps.m05, sizeof g_ps.m05);
    run_for(30 * MS);
    st = status();
    CHECK(st.aperture_current == 0x11B2 && st.mf == BSK_NO && st.mark_valid, "the 0x05 back: the aperture, mf, the mark");
}

/* The failure counter: the fourth consecutive failure is FAULT, E_LOST, after four tries of six 0x01; D2 dropping
 * forgets the fault and the count. READY resets the count (a loss after a fourth try that succeeds is a single
 * failure), and so does D2 dropping during RECOVERING. */
static void t_counter(void)
{
    printf("cap: at the 4th consecutive failure FAULT (E_LOST); READY and D2 reset the count to zero\n");
    boot();
    ps_presence(true);
    run_for(30000 * MS);
    CHECK(status().session_state == SESSION_FAULT && status().last_error == E_LOST, "4 failures: FAULT, E_LOST");
    CHECK(count_sent(0, ps_now(), 0x01) == 24, "four tries of six 0x01 each (%zu)", count_sent(0, ps_now(), 0x01));
    ps_presence(false);
    run_for(10 * MS);
    CHECK(status().session_state == SESSION_OFF && status().last_error == E_OK, "FAULT, D2 drops: OFF, error forgotten");
    ps_presence(true);
    run_for(10 * MS);
    CHECK(status().session_state == SESSION_POWERING, "D2 returns: POWERING");

    boot();
    ps_presence(true);
    run_for(19000 * MS);   /* three failures (2.815 s + 3 s each), the 4th try under way */
    CHECK(status().session_state == SESSION_POWERING || status().session_state == SESSION_IDENTIFYING,
          "three failures: a 4th try");
    lens_135();
    g_ps.handshake = false;
    g_ps.flow = true;
    run_for(5000 * MS);
    CHECK(status().session_state == SESSION_READY, "the 4th try succeeds: READY");
    g_ps.flow = false;
    run_for(3000 * MS);
    CHECK(status().session_state == SESSION_RECOVERING, "loss after READY: a single failure counted, RECOVERING");

    boot();
    ps_presence(true);
    run_for(16000 * MS);   /* three failures counted (the 3rd at 14.445 s), the 4th try not yet started (17.445 s) */
    CHECK(status().session_state == SESSION_RECOVERING, "three failures: RECOVERING");
    ps_presence(false);
    run_for(10 * MS);
    CHECK(status().session_state == SESSION_OFF, "D2 drops: OFF");
    ps_presence(true);
    run_for(3000 * MS);
    CHECK(status().session_state == SESSION_RECOVERING, "D2 returns, one failure: RECOVERING, not FAULT");
}

/* ─────────────────────────── MOTION ─────────────────────────── */

static uint32_t cmd(bsk_cmd_op_t op, int32_t arg)
{
    bsk_cmd_t c = {.seq = ++seq_n, .op = op, .arg = arg};
    bsk_session_command(&c);
    note_state(ps_now());
    return c.seq;
}

/* The final ack of `seq` after its ACK_ACCEPTED: `r`, `why`, and its instant. */
static bool final_is(uint32_t seq, bsk_ack_result_t r, bsk_err_t why, uint64_t *t)
{
    size_t k = 0;
    const ack_rec_t *f[3] = {0};
    for (size_t i = 0; i < n_acks && k < 3; i++)
        if (ACKS[i].a.seq == seq) f[k++] = &ACKS[i];
    if (k != 2 || f[0]->a.result != ACK_ACCEPTED || f[1]->a.result != r || f[1]->a.reason != why) return false;
    if (t) *t = f[1]->t;
    return true;
}

/* Instant of the first entry into motion state `mv` from change `from`, 0 otherwise. */
static uint64_t mv_entered(uint8_t mv, size_t from)
{
    for (size_t i = from; i < n_mchg; i++)
        if (mchg[i].state == mv) return mchg[i].t;
    return 0;
}

/* A scripted motor behind the stream: it reads the 0x1D of the 0x04 and advances 250 steps per frame toward the
 * target, published in the 0x06 of the same pair (3 ms after the 0x04, the responder's FLOW_06_US). Each
 * behavior is a setting: the ack 1D 00 after the 0x06 of the arrival (samyang.md § 4.4, and § 4.3 if the target
 * is the position), the motion byte of the 0x05 (offset 60) during the
 * motion and `hold` frames after, a start delayed by one frame (`lag`, motion byte only), a
 * motor that never moves (`frozen`), an unstable position (`jitter`), and a nonzero motion byte
 * `nz_left` frames without moving, after `wait` still frames. Test values, no source. `evict`: the 135 that is not
 * yet executing a 0x1D abandons it for the same one received again, and acks the first with `1D 00` (samyang.md
 * § 4.4); played here by acking `1D 00` for each 0x1D received, without moving (with `frozen`). */
static struct {
    bool     ack, move_byte, lag, frozen, jitter, evict;
    bool     ack1c, pend1c;                /* 1C 00 after the 0x06 that follows a 0x1C (samyang.md § 4.4) */
    unsigned hold, wait;
    int32_t  pos, target;
    bool     run, fresh, flip;
    unsigned nz_left;
    uint8_t  prev_mv;
    uint64_t t_ack06, t_arrive06, t_nz05, t_zero05;
} M;

static void motor(const bsk_frame_t *f, uint64_t t)
{
    bool ack = false;
    uint8_t mv = 0;
    if (f->cls == 1 && f->msg[0] == 0x1C) {
        M.run = false;
        M.pend1c = M.ack1c;
    }
    if (!(f->cls == 1 && f->msg[0] == 0x04)) return;
    if (f->len == 19 && f->msg[14] == 0x1D && !M.frozen) {
        M.target = f->msg[15] | f->msg[16] << 8;
        M.run = M.target != M.pos;
        M.fresh = true;
        ack = !M.run && M.ack;
    }
    if (f->len == 19 && f->msg[14] == 0x1D && M.evict) ack = true;
    if (M.jitter) {
        M.flip = !M.flip;
        M.pos += M.flip ? 1 : -1;
    } else if (M.run && M.fresh && M.lag) {
        mv = M.move_byte;
    } else if (M.run) {
        int32_t d = M.target - M.pos;
        M.pos += d > 250 ? 250 : d < -250 ? -250 : d;
        mv = M.move_byte;
        if (M.pos == M.target) {
            M.run = false;
            ack = M.ack;
            M.nz_left = M.hold;
            M.t_arrive06 = t + 3 * MS;
        }
    } else if (M.wait) {
        M.wait--;
    } else if (M.nz_left) {
        M.nz_left--;
        mv = 1;
    }
    M.fresh = false;
    if (mv && !M.prev_mv && !M.t_nz05) M.t_nz05 = t + 2 * MS;
    if (!mv && M.prev_mv) M.t_zero05 = t + 2 * MS;
    M.prev_mv = mv;
    set_pos((uint16_t)M.pos);
    g_ps.m05[61] = mv;
    g_ps.n06 = 40;
    if (ack) {
        g_ps.m06[40] = 0x1D;
        g_ps.m06[41] = 0x00;
        g_ps.n06 = 42;
        M.t_ack06 = t + 3 * MS;
    }
    if (M.pend1c) {
        g_ps.m06[g_ps.n06] = 0x1C;
        g_ps.m06[g_ps.n06 + 1] = 0x00;
        g_ps.n06 = (uint16_t)(g_ps.n06 + 2);
        M.pend1c = false;
    }
}

/* Homing stillness established at its deadline, tr + 3 s (tr: the response to the 0x10 08, still_ms), not on a frame,
 * with a 0x06 less than 100 ms old (still.c: no gap). The scripted motor at 14623, its position unstable (jitter): no
 * stillness on the frames; stable from tr + 3 s - 316 ms, the window started at the last 0x06 that moved, between 330
 * and 313 ms before the deadline; the stream cut at tr + 3 s - 60 ms, the last 0x06 between 77 and 57 ms before it. At
 * the last 0x06, the window is under 273 ms; at the deadline, over 313 ms, at least fourteen 0x06, and no gap. */
static void home_still_at_due(uint64_t tr)
{
    if (g_ps.on_send != motor) {
        memset(&M, 0, sizeof M);
        M.pos = 14623;
        g_ps.on_send = motor;
    }
    M.jitter = true;
    run_to(tr + 3000 * MS - 316 * MS);
    M.jitter = false;
    run_to(tr + 3000 * MS - 60 * MS);
    g_ps.flow = false;
}

/* A stream lens in READY, then the scripted motor, set by the caller afterwards. */
static void ready_motor(void)
{
    boot();
    lens_135();
    g_ps.flow = true;
    ps_presence(true);
    run_for(2000 * MS);
    CHECK(status().session_state == SESSION_READY && status().focus_position == 14623, "READY at 14623");
    memset(&M, 0, sizeof M);
    M.pos = 14623;
    g_ps.on_send = motor;
}

/* MOTION ends a goto on the lens's 1D 00: SETTLING at the 0x06 that carries the ack, even while the position has just
 * changed; ARRIVED and ACK_COMPLETED at stillness, 300 ms and ten 0x06 later; the final position published. */
static void t_mv_ack(void)
{
    uint64_t tf = 0;
    uint32_t q;
    size_t m0;
    printf("MOTION: MOVING -> SETTLING at the 1D ack, on the arrival frame; ARRIVED at stillness\n");
    ready_motor();
    M.ack = true;
    m0 = n_mchg;
    q = cmd(CMD_FOCUS_GOTO, 16623);
    run_for(2000 * MS);
    CHECK(mv_entered(MOTION_MOVING, m0) != 0 && M.t_ack06 != 0 && mv_entered(MOTION_SETTLING, m0) == M.t_ack06,
          "SETTLING at the 0x06 that carries the ack, while the position has just changed");
    CHECK(final_is(q, ACK_COMPLETED, E_OK, &tf) && mv_entered(MOTION_ARRIVED, m0) == tf && tf > M.t_ack06 + 300 * MS &&
              tf < M.t_ack06 + 350 * MS,
          "ARRIVED, ACK_COMPLETED, at stillness: 300 ms and ten 0x06 (%lld µs)", (long long)(tf - M.t_ack06));
    CHECK(status().focus_position == 16623 && status().motion_state == MOTION_ARRIVED, "final position published");
}

/* Without ack or motion byte, MOTION falls back on the position: SETTLING at the first 0x06 without change, one frame
 * after the arrival; ARRIVED, ACK_COMPLETED. */
static void t_mv_fallback(void)
{
    uint32_t q;
    size_t m0;
    printf("MOTION: neither ack nor motion byte: SETTLING at the first 0x06 without change\n");
    ready_motor();
    m0 = n_mchg;
    q = cmd(CMD_FOCUS_GOTO, 16623);
    run_for(2000 * MS);
    CHECK(M.t_arrive06 != 0 && mv_entered(MOTION_SETTLING, m0) == M.t_arrive06 + 16666,
          "SETTLING one frame after the arrival (%lld µs)", (long long)(mv_entered(MOTION_SETTLING, m0) - M.t_arrive06));
    CHECK(final_is(q, ACK_COMPLETED, E_OK, NULL) && status().focus_position == 16623, "ARRIVED, ACK_COMPLETED");
}

/* The motion byte of the 0x05: MOVING at its first nonzero value, before the position changes; SETTLING only when it
 * returns to 0, however long the position has been still; ARRIVED 300 ms later. A target equal to the position that
 * the lens still moves on is judged the same way, its stillness counted from the start, not from the submission. */
static void t_mv_move_byte(void)
{
    uint64_t tf = 0;
    uint32_t q;
    size_t m0;
    printf("MOTION: motion byte of the 0x05: start, no stillness as long as it has not returned to 0\n");
    ready_motor();
    M.move_byte = true;
    M.lag = true;
    M.hold = 30;
    m0 = n_mchg;
    q = cmd(CMD_FOCUS_GOTO, 16623);
    run_for(3000 * MS);
    CHECK(M.t_nz05 != 0 && mv_entered(MOTION_MOVING, m0) == M.t_nz05,
          "COMMANDED -> MOVING at the non-zero 0x05, the position has not changed yet");
    CHECK(M.t_zero05 > M.t_arrive06 + 400 * MS && mv_entered(MOTION_SETTLING, m0) == M.t_zero05,
          "position stopped for 30 frames: SETTLING only when the byte returns to 0");
    CHECK(final_is(q, ACK_COMPLETED, E_OK, &tf) && tf > M.t_zero05 + 300 * MS && tf < M.t_zero05 + 350 * MS,
          "ARRIVED 300 ms after the return to 0, not before");

    /* target = position: still for 5 frames, then the nonzero byte for `nz` frames, without moving; 4 frames, 67 ms: less
     * than a gap (still.c), the tracking from before the start would not be reset by it */
    for (unsigned nz = 30; nz; nz = nz == 30 ? 4 : 0) {
        ready_motor();
        M.wait = 5;
        M.nz_left = nz;
        m0 = n_mchg;
        q = cmd(CMD_FOCUS_GOTO, 14623);
        run_for(3000 * MS);
        CHECK(mv_entered(MOTION_MOVING, m0) == M.t_nz05 && mv_entered(MOTION_SETTLING, m0) == M.t_zero05,
              "target = position, %u frames: MOVING at the non-zero byte, SETTLING at its return to 0", nz);
        CHECK(final_is(q, ACK_COMPLETED, E_OK, &tf) && tf > M.t_zero05 + 300 * MS && tf < M.t_zero05 + 350 * MS,
              "%u frames: stillness is counted from the start, not from the queueing (%lld µs)", nz,
              (long long)(tf - M.t_zero05));
    }
}

/* A target equal to the position, without ack: ARRIVED at stillness, never MOVING nor STALLED. */
static void t_mv_same(void)
{
    uint64_t tf = 0, t0;
    uint32_t q;
    size_t m0;
    printf("MOTION: target equal to the position, without ack: ARRIVED as soon as still, not STALLED\n");
    ready_motor();
    m0 = n_mchg;
    t0 = ps_now();
    q = cmd(CMD_FOCUS_GOTO, 14623);
    run_for(2000 * MS);
    CHECK(final_is(q, ACK_COMPLETED, E_OK, &tf) && tf > t0 + 300 * MS && tf < t0 + 400 * MS,
          "ARRIVED, ACK_COMPLETED, at stillness (%lld µs)", (long long)(tf - t0));
    CHECK(mv_entered(MOTION_STALLED, m0) == 0 && mv_entered(MOTION_MOVING, m0) == 0, "neither MOVING nor STALLED");
}

/* No start and no ack within 1 s, three times, the 0x1D resent each time: STALLED, ACK_FAILED E_STALL at exactly 3 s,
 * the session staying READY; a new goto starts again from IDLE. */
static void t_mv_stall_start(void)
{
    uint64_t tf, t0;
    uint32_t q;
    size_t from, af, n1d;
    printf("MOTION: neither start nor ack within 1 s, three times (the 0x1D resent): STALLED, E_STALL, the session stays READY\n");
    ready_motor();
    M.frozen = true;
    t0 = ps_now();
    from = g_ps_n;
    q = cmd(CMD_FOCUS_GOTO, 16623);
    run_for(4000 * MS);
    count_af_1d(from, &af, &n1d);
    CHECK(final_is(q, ACK_FAILED, E_STALL, &tf) && tf == t0 + 3000 * MS,
          "ACK_FAILED, E_STALL, at exactly 3 s: the end of the third window");
    CHECK(n1d == 3, "three 0x1D sent (%zu)", n1d);
    CHECK(status().motion_state == MOTION_STALLED && status().session_state == SESSION_READY, "STALLED, READY");
    q = cmd(CMD_FOCUS_GOTO, 14000);
    CHECK(status().motion_state == MOTION_COMMANDED, "a new goto starts again (STALLED -> IDLE -> COMMANDED)");
}

/* By design, the 0x04 carrying the 0x1D is reported failed (fail_sends: E_BUS, nothing on the wire here; on the board,
 * the wait for end of transmission exceeded, the bytes possibly sent); TRANSACTION postpones the same 0x1D to the next
 * pair. The stuck 135, which would have received both, acks the first, evicted, with `1D 00` (`evict`), without moving.
 * This ack is not an arrival: never SETTLING nor ARRIVED, the 0x1D resent by MOTION at 1 s and at 2 s, STALLED at 3 s,
 * ACK_FAILED E_STALL (g does not return ok). The same ack behind a postponement with no transmission attempted (the
 * pair's 0x03 failed, its 0x04 never attempted) counts as a single transmission: SETTLING at the 0x06 that carries it,
 * then ARRIVED at stillness. The command submitted 1 ms after a 0x04: the 0x1D and the AF bit go in the next pair. */
static void t_mv_resent_by_txn(void)
{
    uint64_t t4 = 0, t0, tf = 0;
    uint32_t q;
    size_t from, m0, af, n1d;
    printf("MOTION: the 0x1D deferred after its failed 0x04, then 1D 00 without motion: not an arrival, STALLED\n");
    for (int k = 0; k < 2; k++) {
        bool fail04 = k == 0;
        ready_motor();
        M.frozen = true;
        M.evict = true;
        for (size_t j = 0; j < g_ps_n && j < PS_LOG_CAP; j++)
            if (g_ps_log[j].kind == PS_SEND && g_ps_log[j].frame.msg[0] == 0x04) t4 = g_ps_log[j].t;
        run_to(t4 + 1000);                           /* 1 ms after the last 0x04: before the next 0x03, at t4 + 15166 */
        m0 = n_mchg;
        from = g_ps_n;
        t0 = ps_now();
        q = cmd(CMD_FOCUS_GOTO, 16623);
        if (fail04) run_to(t4 + 15166 + 500);        /* the pair's 0x03 sent, its 0x04 at t4 + 16666 */
        g_ps.fail_sends = 1;                         /* the next transmission: the 0x04 (fail04) or the pair's 0x03 */
        run_for(4000 * MS);
        count_af_1d(from, &af, &n1d);
        if (fail04) {
            CHECK(g_ps.fail_sends == 0 && count_sent(t4 + 15166, t4 + 15167, 0x03) == 1 &&
                      count_sent(t4 + 16666, t4 + 16667, 0x04) == 0 && count_sent(t4 + 33332, t4 + 33333, 0x04) == 1,
                  "the 0x03 gone out, its 0x04 failed; the 0x04 of the next pair gone out");
            CHECK(n1d == 3 && M.t_ack06 != 0, "the 0x1D deferred, then resent at 1 s and 2 s: three on the wire (%zu); 1D 00 received", n1d);
            CHECK(final_is(q, ACK_FAILED, E_STALL, &tf) && tf == t0 + 3000 * MS && status().motion_state == MOTION_STALLED,
                  "ACK_FAILED, E_STALL, 3 s after queueing (%lld µs); STALLED", (long long)(tf - t0));
            CHECK(mv_entered(MOTION_SETTLING, m0) == 0 && mv_entered(MOTION_ARRIVED, m0) == 0,
                  "1D 00 after the deferral of a tried 0x04: never SETTLING nor ARRIVED");
        } else {
            CHECK(g_ps.fail_sends == 0 && count_sent(t4 + 15166, t4 + 16667, 0x03) == 0 &&
                      count_sent(t4 + 15166, t4 + 16667, 0x04) == 0,
                  "the pair's 0x03 failed, no 0x04");
            CHECK(n1d == 1 && M.t_ack06 != 0 && mv_entered(MOTION_SETTLING, m0) == M.t_ack06,
                  "a deferral without a tried send: a single 0x1D (%zu), SETTLING at the 0x06 that carries 1D 00", n1d);
            CHECK(final_is(q, ACK_COMPLETED, E_OK, &tf) && tf > M.t_ack06 + 300 * MS && tf < M.t_ack06 + 350 * MS,
                  "ARRIVED at stillness, like a single send (%lld µs)", (long long)(tf - M.t_ack06));
        }
    }
}

/* A position that never settles: STALLED, ACK_FAILED E_STALL, 10 s after the start; the session stays READY. A goto is
 * bounded in time even while the lens keeps moving. */
static void t_mv_stall_still(void)
{
    uint64_t tf = 0, tm;
    uint32_t q;
    size_t m0;
    printf("MOTION: position unstable 10 s: STALLED, E_STALL\n");
    ready_motor();
    M.jitter = true;
    m0 = n_mchg;
    q = cmd(CMD_FOCUS_GOTO, 16623);
    run_for(12000 * MS);
    tm = mv_entered(MOTION_MOVING, m0);
    CHECK(tm != 0 && final_is(q, ACK_FAILED, E_STALL, &tf) && tf == tm + 10000 * MS,
          "MOVING, then STALLED 10 s after the start (%lld µs)", (long long)(tf - tm));
    CHECK(status().session_state == SESSION_READY, "READY");
}

/* STALLED stops the lens: a 0x1C at the same instant, watched like q's (resent at 1.5 s and at 3 s without ack or
 * stillness). The frozen motor (frozen) is still: a single 0x1C, stillness ends the watch. The unstable motor
 * (jitter) never is: three 0x1C; a first 0x1C that does not go out (E_BUS) is resent likewise. No 0x1D goes out
 * after STALLED (drive_stop removes a 0x1D still attached: bsk_txn.h, bsk_txn_attach); a goto submitted 0.5 s later,
 * the motor stable again, waits for the end of the stop, stillness 0.3 s later: no extra 0x1C, no earlier 0x1D, then
 * its own, which arrives. */
static void t_mv_stall_stop(void)
{
    uint64_t ts = 0, tm;
    uint32_t q;
    size_t from, m0, af, n1d;
    printf("MOTION: STALLED sends a 0x1C, watched like that of q; no 0x1D attached after it\n");
    ready_motor();
    M.frozen = true;
    q = cmd(CMD_FOCUS_GOTO, 16623);
    run_for(8000 * MS);
    CHECK(final_is(q, ACK_FAILED, E_STALL, &ts), "STALLED, E_STALL");
    from = g_ps_n;
    while (from > 0 && g_ps_log[from - 1].t >= ts) from--;
    CHECK(count_sent(ts, ts + 1, 0x1C) == 1, "a 0x1C at the instant of STALLED");
    CHECK(count_sent(ts + 1, ts + 5000 * MS, 0x1C) == 0, "the motor still: the stop confirmed, no resend");
    count_af_1d(from, &af, &n1d);
    CHECK(n1d == 0, "no 0x1D after STALLED (%zu)", n1d);

    ready_motor();
    M.jitter = true;
    m0 = n_mchg;
    q = cmd(CMD_FOCUS_GOTO, 16623);
    run_for(16000 * MS);
    tm = mv_entered(MOTION_MOVING, m0);
    CHECK(final_is(q, ACK_FAILED, E_STALL, &ts) && ts == tm + 10000 * MS, "unstable: STALLED 10 s after the start");
    CHECK(count_sent(ts, ts + 1, 0x1C) == 1 && count_sent(ts + 1500 * MS, ts + 1500 * MS + 1, 0x1C) == 1 &&
              count_sent(ts + 3000 * MS, ts + 3000 * MS + 1, 0x1C) == 1 && count_sent(ts, ts + 6000 * MS, 0x1C) == 3,
          "never still, without ack: three 0x1C, at 0, 1.5 and 3 s from STALLED");

    ready_motor();                                  /* the first 0x1C does not go out (E_BUS): watched anyway */
    M.jitter = true;
    m0 = n_mchg;
    q = cmd(CMD_FOCUS_GOTO, 16623);
    run_for(100 * MS);
    tm = mv_entered(MOTION_MOVING, m0);
    run_to(tm + 10000 * MS - 1);
    g_ps.fail_sends = 1;
    run_for(6000 * MS);
    CHECK(final_is(q, ACK_FAILED, E_STALL, &ts) && ts == tm + 10000 * MS && g_ps.fail_sends == 0, "unstable: STALLED, its 0x1C failed");
    CHECK(count_sent(ts, ts + 1500 * MS, 0x1C) == 0 && count_sent(ts + 1500 * MS, ts + 1500 * MS + 1, 0x1C) == 1 &&
              count_sent(ts + 3000 * MS, ts + 3000 * MS + 1, 0x1C) == 1,
          "the STALLED 0x1C not gone out: resent at 1.5 s and at 3 s, like a 0x1C without ack");

    ready_motor();
    M.jitter = true;
    q = cmd(CMD_FOCUS_GOTO, 16623);
    run_for(10200 * MS);
    CHECK(final_is(q, ACK_FAILED, E_STALL, &ts), "unstable: STALLED");
    run_for(500 * MS);
    M.jitter = false;
    from = g_ps_n;
    q = cmd(CMD_FOCUS_GOTO, 14000);
    run_for(5000 * MS);
    CHECK(count_sent(ts + 1, ts + 6000 * MS, 0x1C) == 0,
          "a goto queued 0.5 s after STALLED, the motor stable: the stop finished at stillness, no resend");
    count_af_1d(from, &af, &n1d);
    CHECK(n1d == 1 && final_is(q, ACK_COMPLETED, E_OK, NULL) && M.pos == 14000,
          "then its 0x1D, alone, and the goto ARRIVED at 14000 (%d)", (int)M.pos);
}

/* A loss during a goto: the goto ends ACK_FAILED E_LOST on entering RECOVERING, the motion forgotten with the session,
 * and its deadline with it: never STALLED afterwards. */
static void t_mv_loss(void)
{
    uint32_t q;
    uint64_t tf;
    printf("MOTION: loss during a goto: ACK_FAILED, E_LOST, RECOVERING\n");
    ready_motor();
    M.jitter = true;                            /* moving, never still */
    q = cmd(CMD_FOCUS_GOTO, 16623);
    run_for(100 * MS);
    CHECK(status().motion_state == MOTION_MOVING, "MOVING");
    g_ps.flow = false;
    g_ps.flow_on_0a = false;                    /* silent to the end: recovery does not aim at the lost goto (its target,
                                                   the recovery position), whose deadline the new goto would replace */
    run_for(3000 * MS);
    CHECK(final_is(q, ACK_FAILED, E_LOST, &tf) && tf == entered(SESSION_RECOVERING, 0), "ACK_FAILED, E_LOST, on entering RECOVERING");
    CHECK(status().motion_state == MOTION_IDLE, "the motion is forgotten with the session");
    run_for(12000 * MS);
    CHECK(mv_entered(MOTION_STALLED, 0) == 0 && status().motion_state == MOTION_IDLE, "and its deadline with it: never STALLED");
}

/* D2 drops before the goto's 0x1D leaves: the goto dies with the session, and the next session sends neither 0x1D nor
 * AF bit. A command never outlives its lens. */
static void t_mv_forgotten(void)
{
    size_t af = 0, n1d = 0;
    long i01;
    printf("MOTION: D2 drops before the 0x1D goes out: nothing restarts in the next session\n");
    ready_motor();
    (void)cmd(CMD_FOCUS_GOTO, 16623);
    ps_presence(false);
    run_for(10 * MS);
    CHECK(status().session_state == SESSION_OFF, "OFF");
    ps_presence(true);
    run_for(3000 * MS);
    i01 = sent(0, 2, 0x01);
    while (i01 >= 0 && sent((size_t)i01 + 1, 2, 0x01) >= 0) i01 = sent((size_t)i01 + 1, 2, 0x01);
    CHECK(i01 >= 0 && status().session_state == SESSION_READY, "new session, READY");
    count_af_1d(0, &af, &n1d);
    CHECK(n1d == 0 && af == 0, "no 0x1D nor AF bit, before as after (%zu, %zu)", n1d, af);
}

/* ─────────────────────────── the aperture ─────────────────────────── */

/* The last ack of `seq`: r, why; `n` acks in all. */
static bool acks_are(uint32_t seq, size_t n, bsk_ack_result_t r, bsk_err_t why)
{
    size_t k = 0;
    const ack_rec_t *last = NULL;
    for (size_t i = 0; i < n_acks; i++)
        if (ACKS[i].a.seq == seq) {
            k++;
            last = &ACKS[i];
        }
    return k == n && last && last->a.result == r && last->a.reason == why;
}

/* CMD_APERTURE_SET against the 135 of the traces: its range, response to the 0x08, BF 11 / 00 19 (SRC_R08, full:15);
 * the setpoint goes in the next 0x03, clamped to the range (in codes), finished at once; a new session brings it back
 * to f/1.8, B2 11, also clamped to the range: BF 11.
 * Test codes: 0x14F9 (f/5.6), 0x1000 and 0x2000 (out of range). */
static void t_aperture(void)
{
    bsk_status_t s;
    uint32_t q;
    size_t from;
    printf("aperture: the range from the 0x08, the setpoint in the 0x03, clamped, finished at once; f/1.8 at each session\n");
    boot();
    lens_135();
    q = cmd(CMD_APERTURE_SET, 0x14F9);
    CHECK(acks_are(q, 1, ACK_REJECTED, E_BUSY), "OFF: ACK_REJECTED, E_BUSY");
    ps_presence(true);
    run_for(3000 * MS);
    s = status();
    CHECK(s.session_state == SESSION_READY && s.aperture_min == 0x11BF && s.aperture_max == 0x1900,
          "range: the 0x08, bytes 1-4, BF 11 00 19 (0x%04X, 0x%04X)", s.aperture_min, s.aperture_max);
    CHECK(s.aperture_current == 0x11B2, "read back: the 0x05 of the stream, offsets 0-1, B2 11 (0x%04X)", s.aperture_current);
    CHECK(s.capabilities & CAP_APERTURE, "capabilities: aperture (0x%X)", (unsigned)s.capabilities);
    from = g_ps_n;
    q = cmd(CMD_APERTURE_SET, 0x14F9);
    CHECK(acks_are(q, 2, ACK_COMPLETED, E_OK) && g_ps_n == from, "ACK_ACCEPTED then ACK_COMPLETED, nothing sent within the call");
    run_for(50 * MS);
    CHECK(ap03_all(from, 0x14F9), "the next 0x03 carries F9 14 F9 14");
    from = g_ps_n;
    q = cmd(CMD_APERTURE_SET, 0x1000);
    run_for(50 * MS);
    CHECK(acks_are(q, 2, ACK_COMPLETED, E_OK) && ap03_all(from, 0x11BF), "below the range: clamped to the minimum, BF 11");
    from = g_ps_n;
    q = cmd(CMD_APERTURE_SET, 0x2000);
    run_for(50 * MS);
    CHECK(acks_are(q, 2, ACK_COMPLETED, E_OK) && ap03_all(from, 0x1900), "above: clamped to the maximum, 00 19");
    CHECK(status().aperture_current == 0x11B2, "read back: still the lens's 0x05, not the setpoint");

    q = cmd(CMD_ATTACH, 0);                          /* a new session */
    from = g_ps_n;
    run_for(3000 * MS);
    CHECK(status().session_state == SESSION_READY && ap03_all(from, 0x11BF),
          "new session: the setpoint returns to f/1.8, bounded to the range, BF 11");

    ready_motor();                                   /* a goto in flight: CMD_APERTURE_SET refused, E_BUSY */
    M.frozen = true;
    (void)cmd(CMD_FOCUS_GOTO, 16623);
    from = g_ps_n;
    q = cmd(CMD_APERTURE_SET, 0x14F9);
    run_for(50 * MS);
    CHECK(acks_are(q, 1, ACK_REJECTED, E_BUSY) && ap03_all(from, 0x11BF), "during a goto: E_BUSY, the setpoint unchanged");
}

/* The aperture range is read from a response to the 0x08 of at least 6 bytes; it belongs to the session. Without it:
 * neither capability nor setpoint (E_NOCAP). Test values, with no other source. */
static void t_aperture_08(void)
{
    uint32_t q;
    printf("aperture: 0x08 reply of 6 bytes read, of 5 ignored; without 0x08, E_NOCAP; the range forgotten with the session\n");
    boot();
    lens_135();
    ps_answer(0x08, (const uint8_t[]){0x08, 0x01, 0x12, 0x02, 0x19, 0x00}, 6, 5 * MS);
    ps_presence(true);
    run_for(3000 * MS);
    CHECK(status().aperture_min == 0x1201 && status().aperture_max == 0x1902 && (status().capabilities & CAP_APERTURE),
          "0x08 of 6 bytes: range 0x1201 / 0x1902 (0x%04X, 0x%04X)", status().aperture_min, status().aperture_max);
    ps_answer(0x08, (const uint8_t[]){0x08, 0x01, 0x12, 0x02, 0x19}, 5, 5 * MS);
    (void)cmd(CMD_ATTACH, 0);
    run_for(3000 * MS);
    CHECK(status().session_state == SESSION_READY && !(status().capabilities & CAP_APERTURE) &&
              status().aperture_min == 0 &&
              status().aperture_max == 0,
          "new session, 0x08 of 5 bytes: no range, the earlier one forgotten (0x%X)", (unsigned)status().capabilities);
    q = cmd(CMD_APERTURE_SET, 0x14F9);
    CHECK(acks_are(q, 1, ACK_REJECTED, E_NOCAP), "without range: ACK_REJECTED, E_NOCAP");
}


/* The f/1.8 setpoint of each session brought back to the 0x08's range as soon as it is known. The 135 of the
 * traces whose response to the 0x08 carries a range f/4 - f/22: 00 14 / EB 18, codes by hand, round(256 × (2·log2(f) +
 * 16)): f/4 -> 5120 = 0x1400, f/22 -> 6379 = 0x18EB. Expected: every 0x03 of the session, from the first (the loop
 * started with the 0x10, after the response to the 0x08), carries f/4, 00 14, never f/1.8, B2 11. */
static void t_aperture_start(void)
{
    printf("the start-of-session f/1.8 setpoint brought back into the 0x08's range: f/4 for a lens that opens at f/4\n");
    boot();
    lens_135();
    ps_answer(0x08, (const uint8_t[]){0x08, 0x00, 0x14, 0xEB, 0x18, 0x00}, 6, 5 * MS);
    ps_presence(true);
    run_for(3000 * MS);
    CHECK(status().session_state == SESSION_READY && status().aperture_min == 0x1400, "READY, the range f/4 - f/22");
    CHECK(ap03_all(0, 0x1400), "each 0x03 carries f/4, 00 14");
}

/* A 0x08 range one of whose codes is outside the domain the board converts, 0x0E00 to 0x2000 (bsk_contract.h), is
 * unknown: a 6-byte 0x08, a response, not an absence. The 135 of the traces whose response to the 0x08 carries BF 11 /
 * FF FF (0xFFFF, beyond f/256), then FF 0D / 00 19 (0x0DFF, below f/0.5). Expected, by hand: the 0x08 sent once (not
 * resent); neither range (0, 0) nor CAP_APERTURE; the starting setpoint stays f/1.8, B2 11 (clamped to BF 11 / FF FF,
 * it would be BF 11); CMD_APERTURE_SET refused, E_NOCAP. */
static void t_aperture_absurd(void)
{
    static const uint8_t r08[2][6] = {{0x08, 0xBF, 0x11, 0xFF, 0xFF, 0x00}, {0x08, 0xFF, 0x0D, 0x00, 0x19, 0x00}};
    uint32_t q;
    bsk_status_t st;
    printf("a 0x08 range outside the range of the codes: unknown, without resend; the starting setpoint not clamped to it\n");
    for (int k = 0; k < 2; k++) {
        boot();
        lens_135();
        ps_answer(0x08, r08[k], sizeof r08[k], 5 * MS);
        ps_presence(true);
        run_for(3000 * MS);
        st = status();
        CHECK(st.session_state == SESSION_READY && count_sent(0, UINT64_MAX, 0x08) == 1,
              "0x%02X%02X / 0x%02X%02X: READY, the 0x08 sent once (%zu)", r08[k][2], r08[k][1], r08[k][4], r08[k][3],
              count_sent(0, UINT64_MAX, 0x08));
        CHECK(!(st.capabilities & CAP_APERTURE) && st.aperture_min == 0 && st.aperture_max == 0,
              "no range (0x%04X, 0x%04X, 0x%X)", st.aperture_min, st.aperture_max, (unsigned)st.capabilities);
        CHECK(ap03_all(0, 0x11B2), "the starting setpoint, f/1.8, B2 11, not clamped to the absurd range");
        q = cmd(CMD_APERTURE_SET, 0x14F9);
        CHECK(acks_are(q, 1, ACK_REJECTED, E_NOCAP), "CMD_APERTURE_SET: E_NOCAP");
    }
}
/* `a` and `o` through the HOST layer, against the Sony FE 24-105 G of the captures (sony(), above): its range, response
 * to the 0x08, 05 14 / 00 19 (the bench capture of the Sony section, :26-30), f/4.03 and f/22.6; its aperture reread
 * from the 0x05, 05 14 (:65-66), f/4 — and not the board's f/1.8 setpoint. After a5.6, the 0x03 carries the code of
 * f/5.6, round(256 × (2·log2(5.6) + 16)) = 5369 = 0x14F9, computed by hand; the Sony reread stays at f/4 (its frame is
 * frozen). */
static void t_aperture_sony(void)
{
    char r[BSK_HOST_REPLY_MAX];
    size_t from;
    printf("aperture, HOST against the Sony: a -> 4.0-22, o -> 4.0 (read back), a5.6 -> ok and F9 14 F9 14 in the 0x03\n");
    boot();
    sony(true);
    bsk_host_init("2.0.0-dev", "poweron", ps_now);
    ps_presence(true);
    run_for(3000 * MS);
    CHECK(status().session_state == SESSION_READY && status().aperture_current == 0x1405 && status().aperture_min == 0x1405 &&
              status().aperture_max == 0x1900,
          "READY; read back 0x1405, range 0x1405 / 0x1900 (0x%04X, 0x%04X, 0x%04X)", status().aperture_current,
          status().aperture_min, status().aperture_max);
    CHECK(bsk_host_line("a", r, sizeof r) && !strcmp(r, "4.0-22"), "a -> '%s', expected '4.0-22'", r);
    CHECK(bsk_host_line("o", r, sizeof r) && !strcmp(r, "4.0"), "o -> '%s', expected '4.0'", r);
    from = g_ps_n;
    CHECK(bsk_host_line("a5.6", r, sizeof r) && !strcmp(r, "ok"), "a5.6 -> '%s', expected 'ok'", r);
    run_for(50 * MS);
    CHECK(ap03_all(from, 0x14F9), "after a5.6: each 0x03 carries F9 14 F9 14");
    CHECK(bsk_host_line("o", r, sizeof r) && !strcmp(r, "4.0"), "o -> '%s': the aperture read back, not the setpoint", r);
    CHECK(bsk_host_line("a1.7", r, sizeof r) && !strcmp(r, "er range ap"), "a1.7 -> '%s', expected 'er range ap'", r);
}

/* ─────────────────────────── the ring ─────────────────────────── */

/* The 0x04 sent since journal entry `from` all have bit 1 of their byte 3 (offset 3, type excluded) at `on`, the
 * rest of the byte 0x81; at least one 0x04. */
static bool body_all(size_t from, bool on)
{
    size_t n = 0;
    for (size_t i = from; i < g_ps_n && i < PS_LOG_CAP; i++) {
        const bsk_frame_t *f = &g_ps_log[i].frame;
        if (g_ps_log[i].kind != PS_SEND || f->msg[0] != 0x04) continue;
        if (((f->msg[4] & 0x02) != 0) != on || (f->msg[4] & ~0x02) != 0x81) return false;
        n++;
    }
    return n > 0;
}

/* A line played through the HOST layer: its response is `want`. */
static bool host_is(const char *line, const char *want, char *r, size_t cap)
{
    return bsk_host_line(line, r, cap) && !strcmp(r, want);
}

#define HOST(line, want) CHECK(host_is(line, want, r, sizeof r), "%s -> '%s', expected '%s'", line, r, want)

/* Offset 62 of the stream's 0x05 (m05[63], the type byte at m05[0]); the next 0x05 carries it, and the 0x04 after it
 * follows the role: 50 ms, three pairs. The 135 of the traces publishes 01 there (SRC_T05, dump05:7), its switch at
 * M1. */
static void sw62(uint8_t v)
{
    g_ps.m05[63] = v;
    run_for(20 * MS);
}

/* The role, at the end of the `t` line (` ring=ap|focus|-`). */
static bool t_ring_is(const char *want, char *r, size_t cap)
{
    char k[24];
    const char *p;
    snprintf(k, sizeof k, " ring=%s", want);
    return bsk_host_line("t", r, cap) && (p = strstr(r, k)) != NULL && !strcmp(p, k);
}

#define RING_T(want) CHECK(t_ring_is(want, r, sizeof r), "t: ring=%s ('%s')", want, r)

/* The role follows offset 62 (01: aperture, 03: focus), bit 1 of byte 3 of the 0x04 with it; no host line forces it
 * (`uf`, `ua`, `ux` -> er nocap and nothing changes); `t` publishes it (`ring`) with `mf` and `oss`. The bit drops with
 * the session and comes back at the first 0x05. */
static void t_ring_role(void)
{
    char r[BSK_HOST_REPLY_MAX];
    bsk_status_t s;
    size_t from;
    long i04;
    printf("ring: the role follows offset 62 of the 0x05, the 0x04's bit with it; uf, ua, ux do not touch it; the bit drops "
           "with the session\n");
    boot();
    lens_135();
    bsk_host_init("2.0.0-dev", "poweron", ps_now);
    ps_presence(true);
    run_for(3000 * MS);
    s = status();
    CHECK(s.session_state == SESSION_READY && s.ring == RING_APERTURE && s.mf == BSK_NO && s.oss == BSK_NO,
          "READY, offset 62 at 01: aperture, mf no; offset 64 at 00: oss no (%u, %u, %u)", s.ring, s.mf, s.oss);
    from = g_ps_n;
    run_for(50 * MS);
    CHECK(body_all(from, true), "offset 62 at 01: every 0x04 carries 04 00 00 19 83");
    RING_T("ap");
    CHECK(bsk_host_line("t", r, sizeof r) && strstr(r, " mf=0 oss=0"), "t: mf=0 oss=0 ('%s')", r);

    sw62(0x03);
    from = g_ps_n;
    run_for(50 * MS);
    s = status();
    CHECK(body_all(from, false) && s.ring == RING_FOCUS && s.mf == BSK_YES, "offset 62 at 03: focus, bit cleared, mf yes");
    RING_T("focus");
    CHECK(bsk_host_line("t", r, sizeof r) && strstr(r, " mf=1 oss=0"), "t: mf=1 oss=0 ('%s')", r);
    sw62(0x01);
    from = g_ps_n;
    run_for(50 * MS);
    CHECK(body_all(from, true), "01 again: the bit comes back");

    from = g_ps_n;
    HOST("uf", "er nocap");                          /* an unknown line, nothing changes */
    run_for(50 * MS);
    CHECK(body_all(from, true) && status().ring == RING_APERTURE, "uf, switch at AF: nothing forced, aperture, bit set");
    sw62(0x03);
    from = g_ps_n;
    HOST("ua", "er nocap");
    HOST("ux", "er nocap");
    run_for(50 * MS);
    CHECK(body_all(from, false) && status().ring == RING_FOCUS, "ua, ux, switch at MF: nothing forced, focus, bit cleared");
    sw62(0x01);
    from = g_ps_n;
    run_for(50 * MS);
    CHECK(body_all(from, true) && status().ring == RING_APERTURE, "01 again: aperture, bit set");

    (void)cmd(CMD_ATTACH, 0);                        /* a new session, in aperture role */
    from = g_ps_n;
    run_for(3000 * MS);
    i04 = sent(from, 1, 0x04);
    CHECK(i04 >= 0 && g_ps_log[i04].frame.msg[4] == 0x81, "new session: the first 0x04 without the bit (0x%02X)",
          i04 >= 0 ? g_ps_log[i04].frame.msg[4] : 0);
    from = g_ps_n;
    run_for(50 * MS);
    CHECK(status().session_state == SESSION_READY && body_all(from, true) && status().ring == RING_APERTURE,
          "READY: the bit back with the first 0x05, aperture");
}

/* Without offset 62 (a 63-byte 0x05, type included), the role is unknown: `ring=-`, nothing set; offset 62 without
 * offset 64 (64 bytes): the role, not the stabilizer. The Sony of the captures (sony()): offset 62 at 01, 64 at 0x10
 * (the bench capture of the Sony section, :65-66), mf=0, aperture, oss=1. */
static void t_ring_nocap(void)
{
    char r[BSK_HOST_REPLY_MAX];
    size_t from;
    printf("ring: without offset 62, ring=- and nothing set; without offset 64, oss=-; the Sony, oss=1\n");
    boot();
    lens_135();
    g_ps.n05 = 63;
    bsk_host_init("2.0.0-dev", "poweron", ps_now);
    ps_presence(true);
    run_for(3000 * MS);
    CHECK(status().session_state == SESSION_READY && status().ring == RING_UNKNOWN && status().mf == BSK_UNKNOWN &&
              status().oss == BSK_UNKNOWN,
          "0x05 without offset 62: role, mf and oss unknown");
    RING_T("-");
    HOST("u", "er nocap");
    CHECK(bsk_host_line("t", r, sizeof r) && strstr(r, " mf=- oss=-"), "t: mf=- oss=- ('%s')", r);
    from = g_ps_n;
    run_for(50 * MS);
    CHECK(body_all(from, false), "the bit is not set");

    g_ps.n05 = 64;
    (void)cmd(CMD_ATTACH, 0);
    run_for(3000 * MS);
    CHECK(status().ring == RING_APERTURE && status().mf == BSK_NO && status().oss == BSK_UNKNOWN,
          "64-byte 0x05: offset 62 read, not offset 64");

    boot();
    sony(true);
    bsk_host_init("2.0.0-dev", "poweron", ps_now);
    ps_presence(true);
    run_for(3000 * MS);
    CHECK(status().session_state == SESSION_READY && bsk_host_line("t", r, sizeof r) && strstr(r, " mf=0 oss=1"),
          "the Sony in AF, stabilizer on: t -> mf=0 oss=1 ('%s')", r);
    RING_T("ap");
}

/* The ring turned: these bytes at offset 60 (m05[61]) of the following 0x05, one per frame, then 0; the time to play
 * them and three more frames. Values from the capture 195_samyang.txt (23:02:14 to 19): FF or 01, one or two frames
 * per detent, then 00. */
static struct {
    uint8_t v[16];
    size_t  n, i;
} PUL;

static void pulse_hook(const bsk_frame_t *f, uint64_t t)
{
    (void)t;
    if (f->cls == 1 && f->msg[0] == 0x04) g_ps.m05[61] = PUL.i < PUL.n ? PUL.v[PUL.i++] : 0;
}

static void turn(const uint8_t *v, size_t n)
{
    memcpy(PUL.v, v, n);
    PUL.n = n;
    PUL.i = 0;
    g_ps.on_send = pulse_hook;
    run_for((n + 3) * 17 * MS);
}

#define TURN(...) turn((const uint8_t[]){__VA_ARGS__}, sizeof((const uint8_t[]){__VA_ARGS__}))

/* The ring's cap expired, 1/3 s without a third applied (written by hand, not from the ring.c constant), for a test
 * that judges a rule other than it. The ongoing gesture is closed with it (the 400 ms pause: TURN and the setpoint have
 * already used about a hundred ms of it). */
static void cap_elapsed(void) { run_for(334 * MS); }

/* The setpoint carried by the 0x03 sent in the following 50 ms. */
static bool setpoint(uint16_t code)
{
    size_t from = g_ps_n;
    run_for(50 * MS);
    return ap03_all(from, code);
}

/* The ring in aperture role against the 135 of the traces (offset 62 at 01), its range BF 11 / 00 19 (SRC_R08): two
 * pulses in the same direction make a third in the `thirds` table, the setpoint clamped to the range and set in the
 * 0x03 like CMD_APERTURE_SET. Codes computed by hand, round(256 × (2·log2(f) + 16)): f/5.6 -> 5368.7 -> 5369 = 0x14F9;
 * f/5.0 -> 5284.8 -> 0x14A5; f/6.3 -> 5455.5 -> 5456 = 0x1550; f/4 -> 5120 = 0x1400; f/4.5 -> 5206.9 -> 0x1457; f/22
 * -> 6379.2 -> 0x18EB, the stop closest to 0x1900; f/25 -> 6473.6 -> 0x194A; f/1.6 -> 4442.6 -> 0x115B. */
static void t_ring_aperture(void)
{
    printf("ring in aperture role: two pulses per third, one direction then the other, clamped to the range; the pause, the "
           "direction change; the published aperture\n");
    boot();
    lens_135();
    ps_presence(true);
    run_for(3000 * MS);
    CHECK(status().session_state == SESSION_READY && status().ring == RING_APERTURE, "READY, ring on aperture");
    (void)cmd(CMD_APERTURE_SET, 0x14F9);
    CHECK(setpoint(0x14F9), "f/5.6 by CMD_APERTURE_SET");
    TURN(0xFF, 0xFF);
    CHECK(setpoint(0x14A5), "two FF pulses: one third toward open, f/5.0, A5 14");
    cap_elapsed();
    TURN(0x01, 0x01);
    CHECK(setpoint(0x14F9), "two 01 pulses: one third toward closed, f/5.6, F9 14");
    TURN(0x01);
    CHECK(setpoint(0x14F9), "a single pulse: nothing");
    run_for(500 * MS);
    TURN(0x01);
    CHECK(setpoint(0x14F9), "a second one after a pause of more than 400 ms: the gesture was closed, nothing");
    run_for(500 * MS);
    TURN(0xFF, 0x01, 0x01);
    CHECK(setpoint(0x1550), "FF then 01 01: the direction change starts again from zero, one third toward closed, f/6.3");
    (void)cmd(CMD_APERTURE_SET, 0x1900);
    TURN(0x01, 0x01);
    CHECK(setpoint(0x1900), "at the maximum of the range: f/25 (0x194A) clamped to 00 19");
    (void)cmd(CMD_APERTURE_SET, 0x11BF);
    TURN(0xFF, 0xFF);
    CHECK(setpoint(0x11BF), "at the minimum: f/1.6 (0x115B) clamped to BF 11");

    (void)cmd(CMD_APERTURE_SET, 0x14F9);
    g_ps.m05[63] = 0x03;
    TURN(0x01, 0x01);
    CHECK(status().ring == RING_FOCUS && setpoint(0x14F9), "ring in focus: the pulses do not touch the aperture");
    sw62(0x01);
    TURN(0x01);                                      /* one pulse, then a back-and-forth flip in under 400 ms */
    sw62(0x03);
    sw62(0x01);
    TURN(0x01);
    CHECK(setpoint(0x14F9), "one pulse on each side of a switch toggle: the gesture was forgotten at the toggle, nothing");
    run_for(500 * MS);

    g_ps.m05[20] = 0x01;                             /* offset 19, bit 0: the lens publishes its aperture, offsets 17-18 */
    g_ps.m05[18] = 0x00;
    g_ps.m05[19] = 0x14;
    run_for(20 * MS);                                /* the next 0x05 carries it */
    CHECK(setpoint(0x14F9), "the first published aperture, 0x1400, is not taken: it has not changed");
    g_ps.m05[18] = 0x57;
    run_for(20 * MS);
    CHECK(setpoint(0x1457), "it changes, 0x1457: taken");
    TURN(0x01, 0x01);
    CHECK(setpoint(0x1457), "within the following second, the pulses wait");
    run_for(1100 * MS);
    TURN(0x01, 0x01);
    CHECK(setpoint(0x14A5), "more than one second without change: the pulses resume, f/5.0");
}

/* The scale of third stops, f/1.0 to f/45, a SESSION list (BSK_APERTURE_THIRDS, bsk_session.h) read in two columns:
 * in codes by the ring (ring.c, THIRDS: SESSION does not compute in floating point) and in f/ x10 by the HOST layer
 * (host.c, thirds: the usual name of a reread aperture). Both are checked here, stop by stop, against a single list
 * written by hand, which does not derive from them: the usual name, its code, round(256 × (2·log2(f) + 16)), and a
 * probe, a code less than half a third from the stop (|ln(f_probe / f)| < 0.06, the nearest usual stop) whose exact
 * f/, 10 × 2^((code/256 − 16)/2), rounded to the tenth, is not the usual name (the rounded value in the comment, in
 * f/ x10): at the probe, only the stop of HOST's table gives the expected name. The 135 of the traces, its 0x08 range
 * widened to 00 0E / 00 1C (f/0.5 - f/64) so that neither the setpoint nor the reread aperture is clamped at the end
 * of the scale.
 * The ring: CMD_APERTURE_SET f/1.0 then FF FF (the first stop, with no wider stop), then 01 01, one third at a time,
 * up to the last; the aperture reread (offsets 0-1 of the 0x05) at the code, then at the probe, read by `o`. */
static const struct {
    uint16_t    code;
    const char *f;
    uint16_t    probe;
} SCALE[] = {
    {0x1000, "1.0", 0x0FD8},   /* f/0.95 -> 9 */
    {0x1046, "1.1", 0x1024},   /* f/1.0499 -> 10 */
    {0x1087, "1.2", 0x10A7},   /* f/1.25 -> 13 */
    {0x10F9, "1.4", 0x1114},   /* f/1.45 -> 15 */
    {0x115B, "1.6", 0x1173},   /* f/1.65 -> 17 */
    {0x11B2, "1.8", 0x119C},   /* f/1.75 -> 17 */
    {0x1200, "2.0", 0x1213},   /* f/2.05 -> 21 */
    {0x1246, "2.2", 0x1234},   /* f/2.15 -> 21 */
    {0x12A5, "2.5", 0x1295},   /* f/2.45 -> 24 */
    {0x12F9, "2.8", 0x1307},   /* f/2.86 -> 29 */
    {0x135B, "3.2", 0x134F},   /* f/3.15 -> 31 */
    {0x139D, "3.5", 0x1392},   /* f/3.45 -> 34 */
    {0x1400, "4.0", 0x13F6},   /* f/3.95 -> 39 */
    {0x1457, "4.5", 0x144E},   /* f/4.45 -> 44 */
    {0x14A5, "5.0", 0x149D},   /* f/4.95 -> 49 */
    {0x14F9, "5.6", 0x1500},   /* f/5.66 -> 57 */
    {0x1550, "6.3", 0x1556},   /* f/6.36 -> 64 */
    {0x15A8, "7.1", 0x15A2},   /* f/7.04 -> 70 */
    {0x1600, "8.0", 0x15FB},   /* f/7.95 -> 79 */
    {0x1657, "9.0", 0x1652},   /* f/8.94 -> 89 */
    {0x16A5, "10.0", 0x16A9},  /* f/10.06 -> 101 */
    {0x16EB, "11.0", 0x16E7},  /* f/10.94 -> 109 */
    {0x1767, "13.0", 0x176A},  /* f/13.06 -> 131 */
    {0x179D, "14.0", 0x179A},  /* f/13.94 -> 139 */
    {0x1800, "16.0", 0x17FD},  /* f/15.94 -> 159 */
    {0x1857, "18.0", 0x1854},  /* f/17.93 -> 179 */
    {0x18A5, "20.0", 0x18A7},  /* f/20.06 -> 201 */
    {0x18EB, "22.0", 0x18E9},  /* f/21.93 -> 219 */
    {0x194A, "25.0", 0x1948},  /* f/24.94 -> 249 */
    {0x19B7, "29.0", 0x19B5},  /* f/28.91 -> 289 */
    {0x1A00, "32.0", 0x19FE},  /* f/31.91 -> 319 */
    {0x1A57, "36.0", 0x1A55},  /* f/35.90 -> 359 */
    {0x1AA5, "40.0", 0x1AA6},  /* f/40.06 -> 401 */
    {0x1AFC, "45.0", 0x1AFD},  /* f/45.07 -> 451 */
};

static void t_thirds(void)
{
    char r[BSK_HOST_REPLY_MAX];
    const size_t n = sizeof SCALE / sizeof SCALE[0];
    printf("the thirds scale, f/1.0 to f/45: the ring (codes) and the HOST layer (usual names) against a hand-written list\n");
    CHECK(n == 34, "34 stops in the list (%zu)", n);
    boot();
    lens_135();
    ps_answer(0x08, (const uint8_t[]){0x08, 0x00, 0x0E, 0x00, 0x1C, 0x00}, 6, 5 * MS);
    bsk_host_init("2.0.0-dev", "poweron", ps_now);
    ps_presence(true);
    run_for(3000 * MS);
    CHECK(status().session_state == SESSION_READY && status().ring == RING_APERTURE && status().aperture_min == 0x0E00 &&
              status().aperture_max == 0x1C00,
          "READY, ring in aperture, range 0x0E00 / 0x1C00 (0x%04X, 0x%04X)", status().aperture_min, status().aperture_max);
    (void)cmd(CMD_APERTURE_SET, 0x1000);
    TURN(0xFF, 0xFF);
    CHECK(setpoint(SCALE[0].code), "f/1.0, FF FF: the first stop, 0x%04X", SCALE[0].code);
    for (size_t k = 1; k < n; k++) {
        cap_elapsed();
        TURN(0x01, 0x01);
        CHECK(setpoint(SCALE[k].code), "01 01: f/%s, 0x%04X", SCALE[k].f, SCALE[k].code);
    }
    for (size_t k = 0; k < n; k++) {
        g_ps.m05[1] = (uint8_t)SCALE[k].code;
        g_ps.m05[2] = (uint8_t)(SCALE[k].code >> 8);
        run_for(20 * MS);
        CHECK(bsk_host_line("o", r, sizeof r) && !strcmp(r, SCALE[k].f), "o, read back 0x%04X -> '%s', expected '%s'",
              SCALE[k].code, r, SCALE[k].f);
        g_ps.m05[1] = (uint8_t)SCALE[k].probe;
        g_ps.m05[2] = (uint8_t)(SCALE[k].probe >> 8);
        run_for(20 * MS);
        CHECK(bsk_host_line("o", r, sizeof r) && !strcmp(r, SCALE[k].f), "o, read back 0x%04X (probe) -> '%s', expected '%s'",
              SCALE[k].probe, r, SCALE[k].f);
    }
}

/* Without an aperture range (a 5-byte response to the 0x08, t_aperture_08: tolerated, READY reached), the ring sets
 * nothing: CMD_APERTURE_SET is refused there (E_NOCAP), and clamping to an unknown range (0, 0) would set code 0.
 * The setpoint stays that of the start of the session, f/1.8, B2 11. */
static void t_ring_no_range(void)
{
    printf("ring in aperture role without a range from the 0x08: neither a pulse nor a published aperture sets a setpoint\n");
    boot();
    lens_135();
    ps_answer(0x08, (const uint8_t[]){0x08, 0x01, 0x12, 0x02, 0x19}, 5, 5 * MS);
    ps_presence(true);
    run_for(3000 * MS);
    CHECK(status().session_state == SESSION_READY && status().ring == RING_APERTURE && !(status().capabilities & CAP_APERTURE),
          "READY, ring in aperture, no range");
    TURN(0x01, 0x01);
    CHECK(setpoint(0x11B2), "two pulses: the setpoint stays B2 11, not 00 00");
    g_ps.m05[20] = 0x01;
    g_ps.m05[18] = 0x00;
    g_ps.m05[19] = 0x14;
    run_for(50 * MS);
    g_ps.m05[18] = 0x57;
    run_for(20 * MS);
    CHECK(setpoint(0x11B2), "a published aperture that changes: the setpoint stays B2 11");
}

/* on_send: offset 60 at 01 in two 0x05 out of three until READY, at 0 from READY on. */
static void pulse_until_ready(const bsk_frame_t *f, uint64_t t)
{
    static unsigned k;
    (void)t;
    if (f->cls == 1 && f->msg[0] == 0x04)          /* 01 01 00, looping: detents, offset 60 back to 0 between them */
        g_ps.m05[61] = status().session_state == SESSION_READY || ++k % 3 == 0 ? 0 : 0x01;
}

/* After `q` (ABORTED) or STALLED, no motion command is in flight, but the lens may still publish its motion at offset
 * 60; it is not counted before it is back to 0. Here the lens publishes 01 from the goto, without interruption (no
 * source: a motion as MOTION reads it), and five more frames after the stop; then the ring turned, 01 01: f/1.8 clamped
 * to the range, BF 11 (the nearest stop, B2 11, f/1.8) -> f/2.0, round(256 × (2·log2(2) + 16)) = 4608 = 0x1200, by
 * hand. The second goto is submitted during the watch of q's stop, which the lens never confirms (01 constantly, no
 * ack): its 0x1D waits for the 0x1C to be abandoned, 4.5 s after q (three windows of 1.5 s), and the goto starts at the
 * 0x05 that follows (one frame at most, 16.7 ms); STALLED 10 s later: at q + 14.5 s and 16.7 ms at most, judged at
 * q + 14.6 s. */
static void t_ring_motion_tail(void)
{
    uint64_t tq;
    printf("ring in aperture role: after q or STALLED, offset 60 is counted only once back to 0\n");
    boot();
    lens_135();
    ps_presence(true);
    run_for(3000 * MS);
    g_ps.m05[61] = 0x01;                             /* the lens moves, the responder keeps its position */
    (void)cmd(CMD_FOCUS_GOTO, 16623);
    run_for(100 * MS);
    CHECK(status().motion_state == MOTION_MOVING, "offset 60 non-zero: MOVING");
    tq = ps_now();
    (void)cmd(CMD_FOCUS_STOP, 0);
    CHECK(status().motion_state == MOTION_ABORTED, "q: ABORTED, nothing in flight any more");
    TURN(0x01, 0x01, 0x01, 0x01, 0x01);
    CHECK(setpoint(0x11BF), "five 01 frames in a row after the stop: the setpoint stays f/1.8, clamped to the range, BF 11");
    TURN(0x01, 0x01);
    CHECK(setpoint(0x1200), "offset 60 back to 0, then 01 01: f/2.0, 00 12 — the ring resumes");

    g_ps.on_send = NULL;
    g_ps.m05[61] = 0x01;
    (void)cmd(CMD_FOCUS_GOTO, 16623);
    run_to(tq + 14600 * MS);
    CHECK(status().motion_state == MOTION_STALLED,
          "moving without ever coming to rest: STALLED 10 s after its start, which waits for the abandonment of the 0x1C of q");
    TURN(0x01, 0x01, 0x01, 0x01, 0x01);
    CHECK(setpoint(0x1200), "five 01 frames in a row: the setpoint stays f/2.0");
    TURN(0x01, 0x01);
    CHECK(setpoint(0x1246), "back to 0, then 01 01: f/2.2, 46 12");
}

/* The ring counts its pulses again after the end of an ARRIVED goto, as after q or STALLED (t_ring_motion_tail). The
 * scripted motor carries 01 at offset 60 during the goto and three frames after the arrival (hold); ARRIVED, the
 * setpoint stays f/1.8 clamped to the range, BF 11; offset 60 back to 0, then 01 01: f/2.0, 00 12. */
static void t_ring_after_goto(void)
{
    printf("ring in aperture role: after an arrived goto, offset 60 back to 0, the pulses counted again\n");
    ready_motor();
    M.move_byte = true;
    M.hold = 3;
    (void)cmd(CMD_FOCUS_GOTO, 16623);
    run_for(2000 * MS);
    CHECK(M.t_nz05 != 0 && M.t_zero05 > M.t_nz05 && status().motion_state == MOTION_ARRIVED && status().ring == RING_APERTURE &&
              setpoint(0x11BF),
          "the goto arrived, offset 60 back to 0, the ring in aperture: the setpoint stayed f/1.8, clamped, BF 11");
    TURN(0x01, 0x01);
    CHECK(setpoint(0x1200), "01 01 after the end of the goto: f/2.0, 00 12 — the ring counts again");
    cap_elapsed();
    TURN(0x01, 0x01);
    CHECK(setpoint(0x1246), "then 01 01: f/2.2, 46 12");
}

/* Offset 60 is also the motion byte (motion.c): it is not counted during a focus motion; nor outside READY, where
 * CMD_APERTURE_SET is not served (homing moves too). A goto whose 0x05 carry 01 there, then pulses before READY: the
 * setpoint stays f/1.8 clamped to the range, BF 11. */
static void t_ring_motion(void)
{
    printf("ring in aperture role: offset 60 during a goto, then before READY, does not touch the aperture\n");
    ready_motor();
    M.move_byte = true;
    (void)cmd(CMD_FOCUS_GOTO, 16623);
    run_for(2000 * MS);
    CHECK(M.t_nz05 != 0 && status().motion_state == MOTION_ARRIVED && status().ring == RING_APERTURE,
          "a goto whose 0x05 carries 01 at offset 60, arrived, ring in aperture");
    CHECK(setpoint(0x11BF), "the setpoint stayed f/1.8, clamped to the range, BF 11");

    boot();
    lens_135();
    g_ps.flow = true;                                /* the stream from the init on: 0x05 before READY */
    g_ps.on_send = pulse_until_ready;
    ps_presence(true);
    run_for(3000 * MS);
    CHECK(status().session_state == SESSION_READY && status().ring == RING_APERTURE && setpoint(0x11BF),
          "pulses before READY: the setpoint stayed f/1.8, clamped to the range, BF 11");
}

/* The `* lens`, `* ring`, `* btn`, `* mark` and `* restore` lines of the journal since the last call. */
static char JL[32][160];
static size_t n_jl;
static void jdrain(void)
{
    char b[400];
    uint32_t g;
    size_t n;
    n_jl = 0;
    while ((n = bsk_journal_take(b, sizeof b - 1, &g)) > 0) {
        b[n] = 0;
        if ((strncmp(b, "* lens ", 7) && strncmp(b, "* ring ", 7) && strncmp(b, "* btn ", 6) && strncmp(b, "* mark ", 7) &&
             strncmp(b, "* restore ", 10) && strncmp(b, "* refused ", 10)) ||
            n_jl == sizeof JL / sizeof JL[0])
            continue;
        snprintf(JL[n_jl++], sizeof JL[0], "%.150s", b);
    }
}

static size_t jcount(const char *sub)
{
    size_t k = 0;
    for (size_t i = 0; i < n_jl; i++) k += strstr(JL[i], sub) != NULL;
    return k;
}

/* Under LOG ON: a line at each change of offsets 62, 64, 66 of the 0x05, raw value; a line at each change of role;
 * none when nothing changes, never one per frame. A new session states them again. */
static void t_ring_journal(void)
{
    printf("ring: the log, one line per change of offsets 62, 64, 66 and of the role, none otherwise\n");
    boot();
    lens_135();
    ps_presence(true);
    run_for(3000 * MS);
    bsk_journal_init(ps_now);
    bsk_journal_set(true, false);
    jdrain();
    run_for(500 * MS);
    jdrain();
    CHECK(n_jl == 0, "30 frames without change: no line (%zu)", n_jl);
    sw62(0x03);
    run_for(100 * MS);
    jdrain();
    CHECK(n_jl == 2 && strstr(JL[0], " 0x05[62]=03") && strstr(JL[1], " mode=focus source=0x05"),
          "offset 62 at 03: '* lens <t> 0x05[62]=03' then '* ring <t> mode=focus source=0x05' (%zu: '%s')", n_jl,
          n_jl ? JL[0] : "");
    g_ps.m05[65] = 0x10;
    run_for(100 * MS);
    jdrain();
    CHECK(n_jl == 1 && jcount(" 0x05[64]=10"), "offset 64 at 10: one line (%zu)", n_jl);
    g_ps.m05[67] = 0x30;
    run_for(100 * MS);
    jdrain();
    CHECK(n_jl == 1 && jcount(" 0x05[66]=30"), "offset 66 at 30: one line (%zu)", n_jl);
    (void)cmd(CMD_ATTACH, 0);
    run_for(3000 * MS);
    jdrain();
    CHECK(jcount(" 0x05[62]=03") == 1 && jcount(" 0x05[64]=10") == 1 && jcount(" 0x05[66]=30") == 1,
          "new session: each offset reported again once (%zu lines)", n_jl);
    bsk_journal_set(false, false);
}

/* At the end of each gesture in aperture role, closed by the 400 ms pause or by a change of direction, a line
 * `* ring <t> gesture pulses=<n> thirds=<m>`: the signed pulses, the thirds that changed the setpoint. The 135 of the
 * traces, its range BF 11 / 00 19 (SRC_R08). Codes computed by hand, round(256 × (2·log2(f) + 16)): f/5.6 -> 0x14F9;
 * f/6.3 -> 0x1550; f/7.1 -> 5543.8 -> 0x15A8; f/8 -> 5632 = 0x1600; f/5.0 -> 0x14A5. */
static void t_ring_gesture(void)
{
    uint32_t d0;
    printf("ring in aperture role: one `* ring <t> gesture` line per gesture, its signed pulses and its applied thirds; "
           "a direction change, two lines; outside the cap\n");
    boot();
    lens_135();
    ps_presence(true);
    run_for(3000 * MS);
    CHECK(status().session_state == SESSION_READY && status().ring == RING_APERTURE, "READY, ring on aperture");
    bsk_journal_init(ps_now);
    bsk_journal_set(true, false);
    (void)cmd(CMD_APERTURE_SET, 0x14F9);
    jdrain();

    TURN(0x01, 0x01, 0x01, 0x01, 0x01);
    CHECK(setpoint(0x1550), "five 01 pulses: one third, f/5.6 -> f/6.3, 50 15; the second, due 2 frames later, lost");
    jdrain();
    CHECK(n_jl == 0, "the gesture is not closed before the pause: no line (%zu)", n_jl);
    run_for(400 * MS);
    jdrain();
    CHECK(n_jl == 1 && strstr(JL[0], "* ring ") == JL[0] && strstr(JL[0], " gesture pulses=5 thirds=1 frames=5 capped=1"),
          "the pause: '* ring <t> gesture pulses=5 thirds=1 frames=5 capped=1' (%zu: '%s')", n_jl, n_jl ? JL[0] : "");

    TURN(0x01, 0x01, 0x01, 0xFF, 0xFF);
    run_for(500 * MS);
    jdrain();
    CHECK(n_jl == 2 && strstr(JL[0], " gesture pulses=3 thirds=1 frames=3 capped=0") &&
              strstr(JL[1], " gesture pulses=-2 thirds=0 frames=2 capped=1"),
          "01 01 01 then FF FF: two lines, pulses=3 thirds=1 frames=3 capped=0 then pulses=-2 thirds=0 frames=2 capped=1, the "
          "cap carries over from one gesture to the next (%zu: '%s')", n_jl, n_jl ? JL[0] : "");
    CHECK(setpoint(0x15A8), "f/6.3 -> f/7.1, the third toward open 3 frames later lost: A8 15");

    (void)cmd(CMD_APERTURE_SET, 0x1900);
    TURN(0x01, 0x01);
    run_for(500 * MS);
    jdrain();
    CHECK(n_jl == 1 && strstr(JL[0], " gesture pulses=2 thirds=0 frames=2"),
          "at the maximum of the range, 01 01: the third does not change the setpoint, pulses=2 thirds=0 frames=2 ('%s')",
          n_jl ? JL[0] : "");

    (void)cmd(CMD_APERTURE_SET, 0x14F9);
    TURN(0x01);                                      /* one pulse, then a back-and-forth flip in under 400 ms */
    sw62(0x03);
    sw62(0x01);
    TURN(0x01);
    run_for(500 * MS);
    jdrain();
    CHECK(jcount(" gesture ") == 1 && jcount(" gesture pulses=1 thirds=0 frames=1") == 1,
          "one pulse on each side of a switch toggle: the first gesture forgotten without a line, pulses=1 thirds=0 (%zu)", n_jl);

    bsk_journal_set(true, true);                     /* LOG ALL: frames do not take up the rate ceiling's window */
    jdrain();
    d0 = bsk_journal_dropped();
    TURN(0xFF, 0xFF);
    run_for(500 * MS);
    jdrain();
    CHECK(setpoint(0x14A5) && jcount(" gesture pulses=-2 thirds=1 frames=2") == 1 && bsk_journal_dropped() == d0,
          "LOG ALL, nothing muted by the cap: the gesture line comes out, pulses=-2 thirds=1, f/5.0 (%zu)", n_jl);
    bsk_journal_set(false, false);
}

/* The ring counts the signed value of offset 60 of each 0x05 (an edge count, like the Tamron F051), filters it in the
 * unit of the sum: two units of the same direction per third, the remainder kept. Codes computed by hand
 * (t_ring_gesture): f/5.6 -> 0x14F9; f/6.3 -> 0x1550; f/5.0 -> 0x14A5. */
static void t_ring_sum(void)
{
    printf("ring in aperture role: a 0x05 at 02 counts for 2, one at FD for -3, the remainder kept; the line gives its 0x05 that are not "
           "zero\n");
    boot();
    lens_135();
    ps_presence(true);
    run_for(3000 * MS);
    CHECK(status().session_state == SESSION_READY && status().ring == RING_APERTURE, "READY, ring on aperture");
    bsk_journal_init(ps_now);
    bsk_journal_set(true, false);
    (void)cmd(CMD_APERTURE_SET, 0x14F9);
    jdrain();
    TURN(0x02);
    CHECK(setpoint(0x1550), "a 0x05 at 02: two units, one third, f/5.6 -> f/6.3, 50 15");
    run_for(500 * MS);
    jdrain();
    CHECK(n_jl == 1 && strstr(JL[0], " gesture pulses=2 thirds=1 frames=1"),
          "the line: pulses=2 thirds=1 frames=1 ('%s')", n_jl ? JL[0] : "");
    TURN(0xFD);
    CHECK(setpoint(0x14F9), "a 0x05 at FD: three units toward open, one third, f/6.3 -> f/5.6, one unit kept");
    run_for(250 * MS);                               /* the FF ~370 ms after the FD, cap expired, pause not reached */
    TURN(0xFF);
    CHECK(setpoint(0x14A5), "then FF: with the kept unit, a second third, f/5.0, A5 14");
    run_for(500 * MS);
    jdrain();
    CHECK(n_jl == 1 && strstr(JL[0], " gesture pulses=-4 thirds=2 frames=2 capped=0"),
          "the line: pulses=-4 thirds=2 frames=2 capped=0 ('%s')", n_jl ? JL[0] : "");
    TURN(0x05);
    CHECK(setpoint(0x14F9), "a 0x05 at 05: two thirds due, one applied, f/5.0 -> f/5.6, F9 14; the other lost");
    run_for(500 * MS);
    jdrain();
    CHECK(n_jl == 1 && strstr(JL[0], " gesture pulses=5 thirds=1 frames=1 capped=1"),
          "the line: pulses=5 thirds=1 frames=1 capped=1 ('%s')", n_jl ? JL[0] : "");
    bsk_journal_set(false, false);
}

/* The ring turned for a long time: `v` at offset 60 of one 0x05 in `every`, `n` 0x05 in a row (one per 0x04 sent, the
 * VD at 60 Hz: 16666 µs), then 0; `last`: the transmission of the 0x04 whose 0x05 carries the last nonzero value. */
static struct {
    uint8_t  v;
    unsigned every, n, i;
    uint64_t last;
} SPIN;

static void spin_hook(const bsk_frame_t *f, uint64_t t)
{
    if (f->cls != 1 || f->msg[0] != 0x04) return;
    g_ps.m05[61] = SPIN.i < SPIN.n && SPIN.i % SPIN.every == 0 ? SPIN.v : 0;
    if (g_ps.m05[61]) SPIN.last = t;
    SPIN.i++;
}

static void spin(uint8_t v, unsigned every, unsigned n)
{
    SPIN.v = v;
    SPIN.every = every;
    SPIN.n = n;
    SPIN.i = 0;
    g_ps.on_send = spin_hook;
    run_for((n + 3) * 17 * MS);
}

/* The changes of the aperture setpoint in the 0x03 sent since `from` (offsets 3-4): their code and their instant. */
static uint16_t CH_CODE[64];
static uint64_t CH_T[64];
static size_t ap03_changes(size_t from, uint16_t code0)
{
    size_t n = 0;
    uint16_t prev = code0;
    for (size_t i = from; i < g_ps_n && i < PS_LOG_CAP; i++) {
        const bsk_frame_t *f = &g_ps_log[i].frame;
        uint16_t c;
        if (g_ps_log[i].kind != PS_SEND || f->msg[0] != 0x03) continue;
        c = (uint16_t)(f->msg[4] | f->msg[5] << 8);
        if (c == prev) continue;
        prev = c;
        if (n < 64) {
            CH_CODE[n] = c;
            CH_T[n] = g_ps_log[i].t;
        }
        n++;
    }
    return n;
}

/* Two successive changes at least 1/3 s apart: 333334 µs, 1/3 s rounded up (written by hand). */
static bool spaced(size_t n)
{
    for (size_t i = 1; i < n && i < 64; i++)
        if (CH_T[i] - CH_T[i - 1] < 333334u) {
            printf("  changes %zu and %zu at %llu µs\n", i - 1, i, (unsigned long long)(CH_T[i] - CH_T[i - 1]));
            return false;
        }
    return true;
}

/* By design, the ring applies no more than 3 thirds per second, the excess lost and counted (`capped=`),
 * nothing on a 0x05 whose offset 60 is zero; neither CMD_APERTURE_SET nor the published aperture goes through the cap.
 * The 135 of the traces, its range BF 11 / 00 19. Oracle written by hand, the VD at 60 Hz (16666 µs):
 *   - fast, 01 on 120 0x05 in a row (2 s): a third due at the even 0x05 k = 2, 4, …, 120 (2 units per third); applied
 *     k = 2, then the first even one at least 1/3 s later, (k − 2) × 16666 ≥ 333334, i.e. 22 frames further (20 make
 *     333320 µs): k = 2, 24, 46, 68, 90, 112, six thirds, 54 lost; f/5.6 -> f/6.3, 7.1, 8, 9, 10, 11: 0x1550, 0x15A8,
 *     0x1600, 0x1657, 0x16A5, 0x16EB (round(256 × (2·log2(f) + 16)): f/9 -> 5719, f/10 -> 5797, f/11 -> 5867);
 *   - then a single 01, ~350 ms after the last (within the gesture, cap expired): the sum keeps nothing of the lost
 *     thirds, nothing;
 *   - slow, 01 every 12 frames (199992 µs), 10 times: a third every 24 frames (399984 µs), five, none lost;
 *     f/5.6 -> 0x16A5;
 *   - 04 04 (an edge count, the Tamron): four thirds due in 17 ms, one applied, three lost, f/5.6 -> f/6.3. */
static void t_ring_cap(void)
{
    static const uint16_t FAST[] = {0x1550, 0x15A8, 0x1600, 0x1657, 0x16A5, 0x16EB};
    size_t from, n;
    bool same;
    printf("ring in aperture role: at most 3 thirds per second, the excess lost and counted, nothing after the stop; neither a<f> nor "
           "the published aperture goes through the cap\n");
    boot();
    lens_135();
    ps_presence(true);
    run_for(3000 * MS);
    CHECK(status().session_state == SESSION_READY && status().ring == RING_APERTURE, "READY, ring on aperture");
    bsk_journal_init(ps_now);
    bsk_journal_set(true, false);
    (void)cmd(CMD_APERTURE_SET, 0x14F9);
    run_for(500 * MS);
    jdrain();

    from = g_ps_n;
    spin(0x01, 1, 120);
    run_for(280 * MS);
    n = ap03_changes(from, 0x14F9);
    same = n == 6;
    for (size_t i = 0; same && i < 6; i++) same = CH_CODE[i] == FAST[i];
    CHECK(same, "fast, 120 0x05 at 01: six thirds, f/5.6 -> f/11, 50 15 … EB 16 (%zu changes, the last %04X)", n,
          n && n <= 64 ? CH_CODE[n - 1] : 0);
    CHECK(spaced(n), "... spaced at least 1/3 s apart");
    CHECK(n >= 1 && n <= 64 && CH_T[n - 1] <= SPIN.last + 16666u,
          "the sharp stop: no third after the 0x03 that follows the last non-zero 0x05");
    from = g_ps_n;
    TURN(0x01);
    CHECK(ap03_changes(from, 0x16EB) == 0 && setpoint(0x16EB), "a single 01, within the gesture: the lost thirds are not "
                                                               "deferred, nothing; f/11, EB 16");
    run_for(500 * MS);
    jdrain();
    CHECK(n_jl == 1 && strstr(JL[0], " gesture pulses=121 thirds=6 frames=121 capped=54"),
          "the line: pulses=121 thirds=6 frames=121 capped=54 ('%s')", n_jl ? JL[0] : "");

    (void)cmd(CMD_APERTURE_SET, 0x14F9);
    run_for(500 * MS);
    jdrain();
    from = g_ps_n;
    spin(0x01, 12, 109);
    run_for(500 * MS);
    n = ap03_changes(from, 0x14F9);
    CHECK(n == 5 && spaced(n) && CH_CODE[4] == 0x16A5,
          "slow, one 01 every 200 ms, ten: five thirds, f/5.6 -> f/10, A5 16, the cap does not act (%zu changes)", n);
    jdrain();
    CHECK(n_jl == 1 && strstr(JL[0], " gesture pulses=10 thirds=5 frames=10 capped=0"),
          "the line: pulses=10 thirds=5 frames=10 capped=0 ('%s')", n_jl ? JL[0] : "");

    (void)cmd(CMD_APERTURE_SET, 0x14F9);
    run_for(500 * MS);
    jdrain();
    TURN(0x04, 0x04);
    CHECK(setpoint(0x1550), "04 04, the Tamron: four thirds due in one frame, one applied, f/5.6 -> f/6.3, 50 15");
    run_for(500 * MS);
    jdrain();
    CHECK(n_jl == 1 && strstr(JL[0], " gesture pulses=8 thirds=1 frames=2 capped=3"),
          "the line: pulses=8 thirds=1 frames=2 capped=3 ('%s')", n_jl ? JL[0] : "");

    TURN(0x04);                                      /* a third lost, then a back-and-forth flip: the gesture forgotten */
    sw62(0x03);
    sw62(0x01);
    TURN(0x01);
    run_for(500 * MS);
    jdrain();
    CHECK(jcount(" gesture ") == 1 && jcount(" gesture pulses=1 thirds=0 frames=1 capped=0") == 1,
          "the lost thirds forgotten with the gesture at the switch toggle: pulses=1 thirds=0 frames=1 capped=0 (%zu)", n_jl);

    TURN(0x02);
    (void)cmd(CMD_APERTURE_SET, 0x1600);
    CHECK(setpoint(0x1600), "a<f> within a third of a second of a ring third: served, f/8, 00 16");
    g_ps.m05[20] = 0x01;                             /* offset 19, bit 0: the lens publishes its aperture, offsets 17-18 */
    g_ps.m05[18] = 0x00;
    g_ps.m05[19] = 0x14;
    run_for(20 * MS);
    g_ps.m05[18] = 0x57;
    run_for(20 * MS);
    CHECK(setpoint(0x1457), "the published aperture that changes, within a third of a second of a ring third: taken, 0x1457");
    g_ps.m05[20] = 0x00;
    bsk_journal_set(false, false);
}

/* The ring turned endlessly: `v` at offset 60 of `n` 0x05 in a row, `tail` at the last, then 0; the changes of the
 * aperture setpoint of the 0x03 sent, tracked at transmission (the scripted PHY's log, PS_LOG_CAP actions, does not
 * hold that many). */
static struct {
    unsigned n, i;
    uint8_t v, tail;
    uint16_t code;     /* the setpoint of the last 0x03 sent */
    unsigned changes;  /* ... its changes */
} ENDLESS;

static void endless_hook(const bsk_frame_t *f, uint64_t t)
{
    (void)t;
    if (f->cls != 1) return;
    if (f->msg[0] == 0x03) {
        uint16_t c = (uint16_t)(f->msg[4] | f->msg[5] << 8);
        ENDLESS.changes += c != ENDLESS.code;
        ENDLESS.code = c;
    }
    if (f->msg[0] == 0x04) {
        unsigned i = ENDLESS.i++;
        g_ps.m05[61] = i + 1 < ENDLESS.n ? ENDLESS.v : i < ENDLESS.n ? ENDLESS.tail : 0;
    }
}

static void endless_play(unsigned n, uint8_t v, uint8_t tail, uint16_t code)
{
    ENDLESS.n = n;
    ENDLESS.i = 0;
    ENDLESS.v = v;
    ENDLESS.tail = tail;
    ENDLESS.code = code;
    ENDLESS.changes = 0;
    g_ps.on_send = endless_hook;
    run_for((n + 3) * 17 * MS);
}

/* A defective stream, offset 60 at +127 endlessly: the gesture's signed sum (int32_t) would overflow after 2^31 / 127
 * 0x05, 78 h at 60 Hz; the bound closes the gesture at its 4096th nonzero 0x05 (written by hand, not from the ring.c
 * constant). The 135 of the traces, its range BF 11 / 00 19 (SRC_R08), 4100 0x05 at 7F from f/5.6, the cap expired.
 * Oracle written by hand, the VD at 60 Hz (16666 µs):
 *   - the thirds due: 63 at the first 0x05 (127 units, one kept), 64 at the second (1 + 127), 127 per pair; 4096 0x05,
 *     2048 pairs, 260096 thirds due; the next 4, 254;
 *   - the cap: one third applied at frame 1, then every 21 frames (20 make 333320 µs, less than 1/3 s; 21, 349986), at
 *     frames 1 + 21k: k = 0 to 195 within the first 4096 (1 + 21 × 195 = 4096), none in the next 4 (the next one,
 *     4117); each of the other thirds due is lost, counted;
 *   - the setpoint: f/5.6 toward closed, stop by stop up to the edge of the range, 0x14F9 -> 0x1550, 0x15A8, 0x1600,
 *     0x1657, 0x16A5, 0x16EB, 0x1767, 0x179D, 0x1800, 0x1857, 0x18A5, 0x18EB, then 0x194A clamped to 0x1900:
 *     13 changes, the first 13 thirds applied; the 183 others change nothing (at the edge, the stop closest to 0x1900
 *     is 0x18EB, the next 0x194A, clamped to 0x1900): neither thirds nor capped;
 *   - the first gesture closed at its 4096th frame: pulses = 127 × 4096 = 520192, thirds = 13, frames = 4096, capped =
 *     260096 − 196 = 259900; the second at the pause: pulses = 508, thirds = 0, frames = 4, capped = 254. Without the
 *     bound, a single line, pulses=520700 frames=4100;
 *   - the setpoint is that of an unbounded gesture: the bound touches neither the remainder of the sum nor the cap.
 *     Played under UBSan (4_Firmware/run.sh, step 5): no overflow. */
static void t_ring_bound(void)
{
    printf("ring in aperture role: an endless stream at +127, the gesture closed at its 4096th non-zero 0x05, the setpoint "
           "unchanged\n");
    boot();
    lens_135();
    ps_presence(true);
    run_for(3000 * MS);
    CHECK(status().session_state == SESSION_READY && status().ring == RING_APERTURE, "READY, ring on aperture");
    bsk_journal_init(ps_now);
    bsk_journal_set(true, false);
    (void)cmd(CMD_APERTURE_SET, 0x14F9);
    cap_elapsed();
    CHECK(setpoint(0x14F9), "f/5,6, F9 14");
    jdrain();
    endless_play(4100, 0x7F, 0x7F, 0x14F9);         /* 7F: +127, the largest positive count of a signed byte */
    run_for(500 * MS);
    jdrain();
    CHECK(n_jl == 2 && strstr(JL[0], " gesture pulses=520192 thirds=13 frames=4096 capped=259900") &&
              strstr(JL[1], " gesture pulses=508 thirds=0 frames=4 capped=254"),
          "two lines, pulses=520192 thirds=13 frames=4096 capped=259900 then pulses=508 thirds=0 frames=4 capped=254 "
          "(%zu: '%s', '%s')", n_jl, n_jl ? JL[0] : "", n_jl > 1 ? JL[1] : "");
    CHECK(ENDLESS.changes == 13 && ENDLESS.code == 0x1900,
          "the setpoint: 13 changes, f/5.6 -> the edge of the range, 00 19 (%u, %04X)", ENDLESS.changes, ENDLESS.code);
    g_ps.on_send = NULL;
    bsk_journal_set(false, false);
}

/* The stream stopped on the 0x05 that closes the gesture by its bound, a remainder in the sum: the pause discards it,
 * as without the bound. Edge counts (the Tamron F051, 7_Docs/E-Mount/protocol.md § 7.5), played against the 135 of
 * the traces: ring.c counts offset 60 at its signed value, whatever the lens. Oracle written by hand, the VD at 60 Hz,
 * the cap expired:
 *   - 4095 0x05 at 02 then one at 01: a third due at each of the first 4095, the sum at 0 after it; the 4096th leaves
 *     it at 1, with no third due, and closes the gesture;
 *   - the cap: one third applied at frames 1 + 21k, k = 0 to 194 (1 + 21 × 194 = 4075; 4096 has no third due): 195
 *     applied, 4095 − 195 = 3900 lost; the first 13 bring f/5.6 to the edge of the range, 00 19 (t_ring_bound);
 *   - the line: pulses = 2 × 4095 + 1 = 8191, thirds = 13, frames = 4096, capped = 3900; the pause writes no
 *     other;
 *   - f/5.6 set again by a<f>, then a 0x05 at 01: the pause discarded the remainder, the sum is 1, no third; the
 *     setpoint stays F9 14, the line pulses=1 thirds=0 frames=1 capped=0. With the remainder kept, the sum would be 2:
 *     a third, 0x1550. */
static void t_ring_bound_rest(void)
{
    printf("ring in aperture role: the stream stopped on the limit, a remainder in the sum, discarded at the pause\n");
    boot();
    lens_135();
    ps_presence(true);
    run_for(3000 * MS);
    CHECK(status().session_state == SESSION_READY && status().ring == RING_APERTURE, "READY, ring on aperture");
    bsk_journal_init(ps_now);
    bsk_journal_set(true, false);
    (void)cmd(CMD_APERTURE_SET, 0x14F9);
    cap_elapsed();
    CHECK(setpoint(0x14F9), "f/5,6, F9 14");
    jdrain();
    endless_play(4096, 0x02, 0x01, 0x14F9);
    run_for(500 * MS);
    jdrain();
    CHECK(n_jl == 1 && strstr(JL[0], " gesture pulses=8191 thirds=13 frames=4096 capped=3900"),
          "one line, pulses=8191 thirds=13 frames=4096 capped=3900 (%zu: '%s')", n_jl, n_jl ? JL[0] : "");
    CHECK(ENDLESS.changes == 13 && ENDLESS.code == 0x1900,
          "the setpoint: 13 changes, f/5.6 -> the edge of the range, 00 19 (%u, %04X)", ENDLESS.changes, ENDLESS.code);
    (void)cmd(CMD_APERTURE_SET, 0x14F9);              /* the scripted PHY's log is full: tracked at transmission */
    run_for(50 * MS);
    CHECK(ENDLESS.code == 0x14F9, "f/5.6 set again, F9 14 (%04X)", ENDLESS.code);
    jdrain();
    endless_play(1, 0x01, 0x01, 0x14F9);
    run_for(500 * MS);
    jdrain();
    CHECK(n_jl == 1 && strstr(JL[0], " gesture pulses=1 thirds=0 frames=1 capped=0"),
          "the 01 after the pause: pulses=1 thirds=0 frames=1 capped=0, the remainder discarded (%zu: '%s')", n_jl,
          n_jl ? JL[0] : "");
    CHECK(ENDLESS.changes == 0 && ENDLESS.code == 0x14F9,
          "the setpoint unchanged, F9 14 (%u, %04X)", ENDLESS.changes, ENDLESS.code);
    g_ps.on_send = NULL;
    bsk_journal_set(false, false);
}

/* Offsets 32 to 38 of the 0x06 the stream sends (g_ps.m06[33..39]: offset k is msg[k + 1]), one line of `row` per
 * 0x06, the one of the pair of each 0x04 sent, then 0. */
static struct {
    const uint8_t (*row)[7];
    size_t n, i;
} D6;

static void d06_hook(const bsk_frame_t *f, uint64_t t)
{
    (void)t;
    if (f->cls != 1 || f->msg[0] != 0x04) return;
    if (D6.i < D6.n) memcpy(&g_ps.m06[33], D6.row[D6.i++], 7);
    else memset(&g_ps.m06[33], 0, 7);
}

static void d06_play(const uint8_t (*row)[7], size_t n)
{
    D6.row = row;
    D6.n = n;
    D6.i = 0;
    g_ps.on_send = d06_hook;
    run_for((n + 3) * 17 * MS);
}

/* Offsets 32 to 38 of the 60 0x06 that the Sony FE 24-105 G sent from 33914 to 34897 ms while its ring was being turned
 * in AF position (a LOG ALL capture the repository does not publish, 7_Docs/E-Mount/provenance.md, "Original captures
 * remain original"; one line in four, each delta line reconstructed by the rule of PROTOCOL.md § "LOG ALL"); its offset
 * 60 stays at 0. */
static const uint8_t SONY_RING[60][7] = {
    {0x00, 0x00, 0x00, 0x00, 0x01, 0xFF, 0x01}, {0x01, 0xFF, 0x00, 0x00, 0x00, 0x00, 0x00}, {0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00}, {0x00, 0x00, 0x01, 0xFF, 0x00, 0x00, 0x00},   /* r0 */
    {0x01, 0xFF, 0x00, 0x00, 0x00, 0x00, 0x00}, {0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00}, {0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00}, {0x01, 0x00, 0xFF, 0x00, 0x00, 0x00, 0x00},   /* r4 */
    {0x00, 0x00, 0x00, 0x00, 0x00, 0x01, 0x00}, {0x01, 0xFF, 0x00, 0x01, 0xFF, 0x00, 0x00}, {0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00}, {0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00},   /* r8 */
    {0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00}, {0x00, 0x00, 0x01, 0xFF, 0x00, 0x00, 0x00}, {0x00, 0x01, 0xFF, 0x00, 0x01, 0xFF, 0x00}, {0xFF, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00},   /* r12 */
    {0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00}, {0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00}, {0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00}, {0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00},   /* r16 */
    {0x00, 0x00, 0x00, 0x00, 0x01, 0xFF, 0x00}, {0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00}, {0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00}, {0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x01},   /* r20 */
    {0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00}, {0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00}, {0x00, 0x00, 0x00, 0x01, 0xFF, 0x00, 0x00}, {0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00},   /* r24 */
    {0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00}, {0x00, 0x00, 0x01, 0xFF, 0x00, 0x01, 0x00}, {0x00, 0x00, 0x00, 0x00, 0x00, 0x01, 0xFF}, {0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00},   /* r28 */
    {0x00, 0x01, 0x00, 0x00, 0xFF, 0x00, 0x01}, {0x00, 0x00, 0x00, 0x01, 0xFF, 0x00, 0x00}, {0x00, 0x01, 0x00, 0xFF, 0x01, 0xFF, 0x00}, {0x00, 0x00, 0x01, 0x00, 0x00, 0xFF, 0x00},   /* r32 */
    {0xFF, 0x00, 0x01, 0xFF, 0x01, 0x00, 0x00}, {0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00}, {0xFF, 0x01, 0xFF, 0x01, 0x00, 0x00, 0x00}, {0x01, 0xFF, 0x01, 0xFF, 0x00, 0x01, 0x00},   /* r36 */
    {0x00, 0x01, 0xFF, 0x00, 0x00, 0x00, 0x00}, {0x00, 0x00, 0x00, 0x00, 0x01, 0xFF, 0x01}, {0x00, 0x00, 0x01, 0x00, 0xFF, 0x00, 0x00}, {0x00, 0x01, 0xFF, 0x01, 0xFF, 0x00, 0x01},   /* r40 */
    {0x00, 0x00, 0x01, 0xFF, 0x00, 0x01, 0x00}, {0xFF, 0x00, 0x01, 0xFF, 0x00, 0x00, 0x00}, {0x01, 0xFF, 0x00, 0x01, 0x00, 0xFF, 0x00}, {0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00},   /* r44 */
    {0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00}, {0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00}, {0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00}, {0x00, 0x00, 0x00, 0x01, 0x00, 0xFF, 0x00},   /* r48 */
    {0x00, 0x01, 0xFF, 0x00, 0x00, 0x00, 0x00}, {0xFF, 0x00, 0x01, 0xFF, 0x00, 0x01, 0xFF}, {0x00, 0x01, 0xFF, 0x01, 0x00, 0xFF, 0x00}, {0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00},   /* r52 */
    {0x00, 0x00, 0x00, 0x01, 0x00, 0xFF, 0x00}, {0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00}, {0x00, 0x01, 0x00, 0xFF, 0x00, 0x00, 0x00}, {0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00},   /* r56 */
};

/* A 0x06 whose offsets 32 to 38 are not zero never changes the aperture. These seven bytes are the speed trace of the
 * measured focus position (weiziqian, https://github.com/weiziqian/E-mount-protocol-RE, docs/msg_0x06.md; the 135 makes
 * them non-zero during a move, samyang.md § 4.8): the Sony makes them non-zero when its measured position jitters
 * around its setpoint, the ring turned in AF not moving the focus. Read as the ring, these 60 0x06 would make three
 * thirds and four gestures. Expected here: no setpoint change, no gesture line, neither on them nor on two 0x06 with a
 * strong sum (00 E0 E0 E2 FD 00 00: a capture of the 135, unpublished, the 135's ack 1D 00; seven 01: test value). Then
 * the ring turned through offset 60, 01 01: one third, f/5.6 -> f/6.3, 0x1550 (codes of t_ring_gesture, computed by
 * hand) — the ring is indeed alive in this session. */
static void t_ring_sony06(void)
{
    static const uint8_t STRONG[2][7] = {{0x00, 0xE0, 0xE0, 0xE2, 0xFD, 0x00, 0x00}, {0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01}};
    size_t from, n;
    printf("ring in aperture role: offsets 32 to 38 of the 0x06 (the focus speed trace) never touch "
           "the aperture, the 0x06 of the Sony FE 24-105 G capture replayed\n");
    boot();
    sony(true);
    ps_presence(true);
    run_for(3000 * MS);
    CHECK(status().session_state == SESSION_READY && status().ring == RING_APERTURE && g_ps.m05[61] == 0 && g_ps.n06 == 40,
          "READY, ring in aperture, offset 60 of the 0x05 at 0, a 40-byte 0x06");
    bsk_journal_init(ps_now);
    bsk_journal_set(true, false);
    (void)cmd(CMD_APERTURE_SET, 0x14F9);
    run_for(500 * MS);
    jdrain();

    from = g_ps_n;
    d06_play(SONY_RING, 60);
    d06_play(STRONG, 2);
    run_for(500 * MS);
    n = ap03_changes(from, 0x14F9);
    CHECK(n == 0 && setpoint(0x14F9), "the 60 0x06 of the Sony, then two with a large sum: the setpoint stays f/5.6, F9 14 (%zu "
                                      "changes, the first %04X)", n, n ? CH_CODE[0] : 0);
    jdrain();
    CHECK(jcount(" gesture ") == 0, "no gesture line (%zu: '%s')", n_jl, n_jl ? JL[0] : "");

    TURN(0x01, 0x01);
    CHECK(setpoint(0x1550), "then offset 60, 01 01: one third, f/6.3, 50 15");
    run_for(500 * MS);
    jdrain();
    CHECK(n_jl == 1 && strstr(JL[0], " gesture pulses=2 thirds=1 frames=2 capped=0"),
          "its line: pulses=2 thirds=1 frames=2 capped=0 ('%s')", n_jl ? JL[0] : "");
    bsk_journal_set(false, false);
}

/* The journal's ` step=08 ` lines since the last call; the first one in `first`. */
static size_t step08(char *first, size_t cap)
{
    char b[400];
    uint32_t g;
    size_t n, k = 0;
    first[0] = 0;
    while ((n = bsk_journal_take(b, sizeof b - 1, &g)) > 0) {
        b[n] = 0;
        if (!strstr(b, " step=08 ")) continue;
        if (!k++) snprintf(first, cap, "%.150s", b);
    }
    return k;
}

/* The init's 0x08 in the journal (LOG ON), one line per init, its byte 0 and the Samyang recognition at its sending.
 * The 135 of the traces, recognized by its LensType2 in the 0x07 (8, in the Samyang list): 06, yes; the Sony of the
 * captures, LensType2 outside the list and no 0x3F: 00, no. Then a new session: its line. */
static void t_body08_journal(void)
{
    char l[160];
    size_t n;
    printf("init: the 0x08 flag and the Samyang recognition in the log, one line per init\n");
    boot();
    lens_135();
    bsk_journal_init(ps_now);
    bsk_journal_set(true, false);
    (void)step08(l, sizeof l);
    ps_presence(true);
    run_for(3000 * MS);
    n = step08(l, sizeof l);
    CHECK(status().session_state == SESSION_READY && n == 1 && !strncmp(l, "* std ", 6) &&
              !strcmp(strstr(l, " step=08 "), " step=08 body_flags=06 samyang=yes"),
          "the 135 recognized: a line '* std <t> step=08 body_flags=06 samyang=yes' (%zu: '%s')", n, l);
    (void)cmd(CMD_ATTACH, 0);
    run_for(3000 * MS);
    n = step08(l, sizeof l);
    CHECK(n == 1 && strstr(l, " step=08 body_flags=06 samyang=yes"), "a new session, a new init: its line (%zu)", n);

    boot();
    sony(true);
    bsk_journal_init(ps_now);
    bsk_journal_set(true, false);
    (void)step08(l, sizeof l);
    ps_presence(true);
    run_for(3000 * MS);
    n = step08(l, sizeof l);
    CHECK(status().session_state == SESSION_READY && n == 1 && strstr(l, " step=08 body_flags=00 samyang=no"),
          "the Sony: a line '* std <t> step=08 body_flags=00 samyang=no' (%zu: '%s')", n, l);
    bsk_journal_set(false, false);
}

/* CMD_CLEAR_FAULT: OFF, then POWERING at the same instant, D2 present, with no other event to wake the loop (VD stopped
 * by OFF): bsk_session_next says so. */
static void t_clear_fault_now(void)
{
    uint64_t tc;
    uint32_t q;
    printf("CMD_CLEAR_FAULT in FAULT: OFF, ACK_COMPLETED, then POWERING at the same instant (bsk_session_next)\n");
    boot();
    ps_presence(true);
    run_for(30000 * MS);
    CHECK(status().session_state == SESSION_FAULT, "silent lens: FAULT");
    tc = ps_now();
    q = cmd(CMD_CLEAR_FAULT, 0);
    CHECK(final_is(q, ACK_COMPLETED, E_OK, NULL) && status().session_state == SESSION_OFF, "OFF, ACK_COMPLETED");
    CHECK(bsk_session_next() == tc, "something to do right away");
    run_for(1000 * MS);
    CHECK(entered(SESSION_POWERING, chg_index_after(tc)) == tc, "POWERING at the same instant");
}

/* ─────────────────────────── the mark and the barrel button ─────────────────────────── */

/* The mark keys (bytes 1-2 and 10-11 of the 0x07, byte 1 of the reply to the 0x08, type included, then the nominal
 * focal length of the 0x05, offsets 26-27, (f + 5) / 10 mm on three hex digits), computed by hand:
 *   - the 135 of the traces: 0x07 of full:12, 07 01 03 70 01 00 01 05 00 00 08 00: 01 03, 08 00; reply to the 0x08 of
 *     full:15, 08 BF 11: BF; 0x05 of dump05:7, offsets 26-27 46 05: 1350, 135 mm, 087 -> 01030800bf087;
 *   - the Sony of the captures, lines of the bench capture of the Sony section: 0x07 of :19-20,
 *     07 01 07 60 01 00 03 01 17 A0 25 80: 01 07, 25 80; reply to the 0x08 of :26-30, 08 05 14: 05; 0x05 of :65-66,
 *     offsets 26-27 F0 00: 240, 24 mm, 018 -> 0107258005018. */
#define KEY135  "01030800bf087"
#define KEYSONY "0107258005018"

/* The barrel button: offset 64 of the stream's 0x05 (m05[65]), bit 3 (7_Docs/E-Mount/traces/195_samyang.txt,
 * lines 865 and 875); the next 0x05 carries it. */
static void btn(bool down)
{
    if (down) g_ps.m05[65] |= 0x08;
    else g_ps.m05[65] &= (uint8_t)~0x08;
}

/* A press of `ms` milliseconds, then 50 ms. */
static void press_for(uint32_t ms)
{
    btn(true);
    run_for((uint64_t)ms * MS);
    btn(false);
    run_for(50 * MS);
}

static size_t board_acks(void)
{
    size_t n = 0;
    for (size_t i = 0; i < n_acks; i++) n += ACKS[i].a.seq == BSK_SEQ_BOARD;
    return n;
}

/* The session's mark, direction included (mark.h); `ok` false without a mark. */
static bsk_mark_t mark_now(bool *ok)
{
    bsk_mark_t m = {0};
    *ok = mark_get(&m);
    return m;
}

/* The mark set at n, CMD_SET_MARK n, which no line submits (`m<n>` is a move), submitted directly;
 * E_OK: served (ACK_ACCEPTED then ACK_COMPLETED), otherwise refused for `why`. */
static bool mark_at(int32_t n, bsk_err_t why)
{
    uint32_t q = cmd(CMD_SET_MARK, n);
    return why == E_OK ? acks_are(q, 2, ACK_COMPLETED, E_OK) : acks_are(q, 1, ACK_REJECTED, why);
}

#define MARK_AT(n, why) CHECK(mark_at(n, why), "CMD_SET_MARK %d: %s expected", n, (why) == E_OK ? "served" : bsk_err_token(why))

/* j, js, jg, jx through HOST (PROTOCOL.md, line `j`), CMD_SET_MARK n submitted directly; the 135's 0x06 limits,
 * 13873 / 30738, narrowed by 5; the store queue full (er busy, nothing changed); a failed write (ACK_FAILED E_STORE,
 * the key read back: what is stored); the stored mark survives the session. */
static void t_mark_letters(void)
{
    char r[BSK_HOST_REPLY_MAX];
    uint32_t v = 0, w0, q;
    printf("mark: j, js, jg, jx through HOST, CMD_SET_MARK n; the queue full, a failed write\n");
    ready_motor();
    bsk_host_init("2.0.0-dev", "poweron", ps_now);
    bsk_journal_init(ps_now);
    bsk_journal_set(true, false);
    jdrain();
    HOST("j", "-");
    HOST("jg", "er range nomark");
    HOST("js", "ok");
    HOST("j", "14623");
    CHECK(store_sim_peek(KEY135, &v) && v == 14623, "js: 14623 stored under " KEY135 ", direction unknown, no change of "
          "position seen (0x%X)", v);
    jdrain();
    CHECK(n_jl == 1 && strstr(JL[0], " set key=" KEY135 " pos=14623 dir=unknown"), "* mark <t> set key=… pos=14623 "
          "dir=unknown (%zu: '%s')", n_jl, n_jl ? JL[0] : "");
    MARK_AT(16340, E_OK);
    HOST("j", "16340");
    MARK_AT(13877, E_LIMIT);
    MARK_AT(30734, E_LIMIT);
    HOST("j", "16340");
    MARK_AT(13878, E_OK);
    MARK_AT(30733, E_OK);
    MARK_AT(16340, E_OK);
    HOST("jg", "ok");
    run_for(2000 * MS);
    CHECK(status().motion_state == MOTION_ARRIVED && status().focus_position == 16340, "jg: arrived at 16340");
    jdrain();
    HOST("jx", "ok");
    HOST("j", "-");
    CHECK(!store_sim_peek(KEY135, &v), "jx: cleared from the store");
    HOST("jx", "ok");
    HOST("jg", "er range nomark");
    jdrain();
    CHECK(jcount(" clear key=" KEY135) == 2, "* mark <t> clear key=… twice (%zu)", jcount(" clear key="));

    MARK_AT(16000, E_OK);
    g_store_sim.refuse = true;
    w0 = g_store_sim.writes;
    HOST("js", "er busy");
    MARK_AT(17000, E_BUSY);
    HOST("jx", "er busy");
    HOST("j", "16000");
    CHECK(g_store_sim.writes == w0, "the queue full: nothing submitted");
    g_store_sim.refuse = false;

    g_store_sim.fail = true;
    jdrain();
    q = cmd(CMD_SET_MARK, 17000);
    CHECK(final_is(q, ACK_FAILED, E_STORE, NULL), "CMD_SET_MARK 17000, the failed write: ACK_FAILED, E_STORE");
    HOST("j", "16000");
    jdrain();
    CHECK(jcount(" store=er key=" KEY135) == 1, "* mark <t> store=er key=… (%zu)", n_jl);
    g_store_sim.fail = false;

    (void)cmd(CMD_ATTACH, 0);
    run_for(3000 * MS);
    CHECK(status().session_state == SESSION_READY, "new session: READY");
    HOST("j", "16000");
    bsk_journal_set(false, false);
}

/* The mark key, computed by hand (KEY135, KEYSONY); an 11-byte 0x07 (its byte 3, then 0), a 3-byte reply to the 0x08
 * (its byte 1), no reply to the 0x08 (0); a 3-byte 0x07: no identity, no mark. */
static void t_mark_key(void)
{
    char r[BSK_HOST_REPLY_MAX];
    uint8_t m07[BSK_MSG_MAX];
    size_t n07 = sources135_msg(SRC_R07, m07, sizeof m07);
    uint32_t v = 0;
    printf("mark: the v1 key, by hand for the 135 and the Sony, short 0x07 and 0x08\n");
    ready_motor();
    bsk_host_init("2.0.0-dev", "poweron", ps_now);
    HOST("js", "ok");
    CHECK(g_store_sim.writes == 1 && store_sim_peek(KEY135, &v) && v == 14623, "the 135: " KEY135 " -> 14623 (0x%X)", v);

    boot();
    sony(true);
    bsk_host_init("2.0.0-dev", "poweron", ps_now);
    ps_presence(true);
    run_for(3000 * MS);
    CHECK(status().session_state == SESSION_READY, "the Sony: READY");
    HOST("js", "ok");
    CHECK(g_store_sim.writes == 1 && store_sim_peek(KEYSONY, &v) && v == 16334, "the Sony: " KEYSONY " -> 16334, the position "
          "of its 0x06 (CE 3F) (0x%X)", v);

    boot();
    lens_135();
    ps_answer(0x07, m07, 11, 5 * MS);
    ps_answer(0x08, (const uint8_t[]){0x08, 0xBF, 0x11}, 3, 5 * MS);
    g_ps.flow = true;
    ps_presence(true);
    run_for(3000 * MS);
    HOST("js", "ok");
    CHECK(status().session_state == SESSION_READY && store_sim_peek("01037000bf087", &v),
          "11-byte 0x07: its byte 3, 70, then 00; 3-byte 0x08: BF -> 01037000bf087");

    boot();
    lens_135();
    no_answer(0x08);
    g_ps.flow = true;
    ps_presence(true);
    run_for(3000 * MS);
    HOST("js", "ok");
    CHECK(status().session_state == SESSION_READY && store_sim_peek("0103080000087", &v), "no reply to the 0x08: 00 -> "
          "0103080000087");

    boot();
    lens_135();
    ps_answer(0x07, m07, 3, 5 * MS);
    g_ps.flow = true;
    ps_presence(true);
    run_for(3000 * MS);
    CHECK(status().session_state == SESSION_READY && n07 >= 12, "3-byte 0x07: READY");
    HOST("j", "-");
    HOST("js", "er nocap");
    HOST("jx", "er nocap");
    CHECK(g_store_sim.requests == 0, "without identity, nothing is requested from the store");
}

/* A value without direction (the position only, bits 16-23 zero) reads back, direction unknown; a value that carries
 * its direction (bits 16-23); an invalid direction reads back unknown, the mark kept. A value whose bits 24-31 are not
 * zero is unreadable: no mark, and the journal reports a read error, never an absence, so that the `js` overwriting it
 * does not destroy a value nobody saw. That `js` stays served, and the `jx` that follows leaves an absence. Read back at
 * each session. */
static void t_mark_v1(void)
{
    char r[BSK_HOST_REPLY_MAX];
    bsk_mark_t m;
    bool ok;
    uint32_t v = 0;
    long er = -1, skip = -1;
    printf("mark: a v1 value read back, direction unknown; the direction stored; an invalid direction read as unknown; "
           "an unreadable value reported as a read error, then overwritten by js\n");
    boot();
    store_sim_poke(KEY135, 15000);
    lens_135();
    g_ps.flow = true;
    ps_presence(true);
    run_for(6000 * MS);                             /* RESTORING toward 15000, no motor: STALLED, READY */
    m = mark_now(&ok);
    CHECK(status().session_state == SESSION_READY && status().mark_valid && status().mark_position == 15000 && ok &&
              m.approach_dir == BSK_APPROACH_UNKNOWN,
          "15000, stored by the v1: mark 15000, direction unknown");
    store_sim_poke(KEY135, 15000u | 2u << 16);
    (void)cmd(CMD_ATTACH, 0);
    run_for(6000 * MS);
    m = mark_now(&ok);
    CHECK(ok && m.position == 15000 && m.approach_dir == BSK_APPROACH_DECREASING, "0x23A98: 15000, decreasing");
    store_sim_poke(KEY135, 15000u | 3u << 16);
    (void)cmd(CMD_ATTACH, 0);
    run_for(6000 * MS);
    m = mark_now(&ok);
    CHECK(status().session_state == SESSION_READY && status().mark_valid && status().mark_position == 15000 && ok &&
              m.position == 15000 && m.approach_dir == BSK_APPROACH_UNKNOWN,
          "0x33A98: an invalid direction, the mark 15000, direction unknown");
    store_sim_poke(KEY135, 15000u | 5u << 16);
    (void)cmd(CMD_ATTACH, 0);
    run_for(6000 * MS);
    m = mark_now(&ok);
    bsk_host_init("2.0.0-dev", "poweron", ps_now);
    HOST("j", "15000");
    CHECK(ok && m.approach_dir == BSK_APPROACH_UNKNOWN, "0x53A98: m -> 15000, direction unknown");
    bsk_journal_init(ps_now);
    bsk_journal_set(true, false);
    store_sim_poke(KEY135, 15000u | 1u << 24);
    (void)cmd(CMD_ATTACH, 0);
    run_for(6000 * MS);
    jdrain();
    CHECK(status().session_state == SESSION_READY && !status().mark_valid, "0x1003A98: no mark");
    HOST("j", "-");
    CHECK(mark_failed(), "0x1003A98: the read counts as failed");
    for (size_t i = 0; i < n_jl; i++) {
        if (!strncmp(JL[i], "* mark ", 7) && strstr(JL[i], " load=er key=" KEY135)) er = (long)i;
        if (!strncmp(JL[i], "* restore ", 10) && strstr(JL[i], " skip=storeer")) skip = (long)i;
    }
    CHECK(er >= 0 && skip > er && jcount(" load=er ") == 1 && jcount(" skip=") == 1,
          "0x1003A98: * mark <t> load=er key=" KEY135 ", then * restore <t> skip=storeer (%ld, %ld, %zu lines)", er, skip, n_jl);
    HOST("js", "ok");
    HOST("j", "14623");
    CHECK(!mark_failed() && status().mark_valid && status().mark_position == 14623, "js over 0x1003A98: the mark 14623");
    CHECK(store_sim_peek(KEY135, &v) && v == 14623, "js over 0x1003A98: 14623 stored, the value overwritten (0x%X)", v);
    jdrain();
    CHECK(n_jl == 1 && strstr(JL[0], " set key=" KEY135 " pos=14623 dir=unknown"),
          "js over 0x1003A98: * mark <t> set key=" KEY135 " pos=14623 dir=unknown (%zu: '%s')", n_jl, n_jl ? JL[0] : "");
    bsk_journal_set(false, false);
    HOST("jx", "ok");
    HOST("j", "-");
    CHECK(!mark_failed(), "jx: the key holds nothing, an absence and not a failed read");
}

/* The nominal focal length `name`, in tenths of a mm, set in the stream's 0x05; then 50 ms. */
static void focal(uint16_t name)
{
    g_ps.m05[27] = (uint8_t)name;
    g_ps.m05[28] = (uint8_t)(name >> 8);
    run_for(50 * MS);
}

/* The nominal focal length (offsets 26-27, m05[27-28]) is in the key, rounded to the mm: 1345 to 1354 make 135 mm; the
 * current focal length (offsets 24-25) is not; the identity (the 0x07) is. */
static void t_mark_focal(void)
{
    char r[BSK_HOST_REPLY_MAX];
    printf("mark: per nominal focal length rounded to the mm, per lens; the current focal length is not part of it\n");
    ready_motor();
    bsk_host_init("2.0.0-dev", "poweron", ps_now);
    MARK_AT(16340, E_OK);
    focal(1354);
    HOST("j", "16340");
    focal(1345);
    HOST("j", "16340");
    focal(1344);
    HOST("j", "-");
    MARK_AT(15000, E_OK);
    focal(1355);
    HOST("j", "-");
    focal(1350);
    HOST("j", "16340");
    g_ps.m05[25] = 0x00;                           /* the current focal length, offsets 24-25: 0x0C00 */
    g_ps.m05[26] = 0x0C;
    run_for(50 * MS);
    HOST("j", "16340");
    focal(1340);
    HOST("j", "15000");
    focal(1350);

    ps_answer(0x07, TAMRON07, sizeof TAMRON07, 5 * MS);   /* another lens: 01 03 34 C1 */
    (void)cmd(CMD_ATTACH, 0);
    run_for(6000 * MS);
    CHECK(status().session_state == SESSION_READY, "the identity of the F051: READY");
    HOST("j", "-");
    answer_src(0x07, SRC_R07, 5 * MS);
    (void)cmd(CMD_ATTACH, 0);
    run_for(6000 * MS);
    HOST("j", "16340");
}

/* The mark's direction: that of the last position change seen in the 0x06 before it was set, goto or ring;
 * CMD_SET_MARK n: unknown; forgotten with the session. */
static void t_mark_dir(void)
{
    bsk_mark_t m;
    bool ok;
    uint32_t v = 0;
    printf("mark: the direction of the last position change in the 0x06, goto or ring; CMD_SET_MARK n without direction\n");
    ready_motor();
    (void)cmd(CMD_FOCUS_GOTO, 20000);
    run_for(2000 * MS);
    (void)cmd(CMD_SET_MARK, BSK_MARK_HERE);
    m = mark_now(&ok);
    CHECK(ok && m.position == 20000 && m.approach_dir == BSK_APPROACH_INCREASING && store_sim_peek(KEY135, &v) &&
              v == (20000u | 1u << 16),
          "after an increasing goto: 20000, increasing, stored 0x14E20 (0x%X)", v);
    (void)cmd(CMD_FOCUS_GOTO, 18000);
    run_for(2000 * MS);
    (void)cmd(CMD_SET_MARK, BSK_MARK_HERE);
    m = mark_now(&ok);
    CHECK(ok && m.position == 18000 && m.approach_dir == BSK_APPROACH_DECREASING && store_sim_peek(KEY135, &v) &&
              v == (18000u | 2u << 16),
          "after a decreasing goto: 18000, decreasing (0x%X)", v);
    M.pos = 18500;                                 /* the ring turned: the lens publishes another position, no goto */
    run_for(100 * MS);
    (void)cmd(CMD_SET_MARK, BSK_MARK_HERE);
    m = mark_now(&ok);
    CHECK(ok && m.position == 18500 && m.approach_dir == BSK_APPROACH_INCREASING, "the ring, increasing: 18500, increasing");
    (void)cmd(CMD_SET_MARK, 17000);
    m = mark_now(&ok);
    CHECK(ok && m.position == 17000 && m.approach_dir == BSK_APPROACH_UNKNOWN && store_sim_peek(KEY135, &v) && v == 17000,
          "CMD_SET_MARK 17000: direction unknown");
    M.pos = 18000;
    run_for(100 * MS);
    (void)cmd(CMD_CLEAR_MARK, 0);                   /* no mark, no return to it, nothing moves */
    (void)cmd(CMD_ATTACH, 0);
    run_for(3000 * MS);
    (void)cmd(CMD_SET_MARK, BSK_MARK_HERE);
    m = mark_now(&ok);
    CHECK(status().session_state == SESSION_READY && ok && m.position == 18000 && m.approach_dir == BSK_APPROACH_UNKNOWN,
          "new session, no change seen: direction unknown");
}

/* The board's store returns its results later (bsk_store.h; `hold` holds them back): as long as the read of the current
 * key is not returned, no mark; a stale read is never taken: the one from before a write, from a key left then taken
 * again, or that of another key when the read of the current one could not be submitted; the latter is submitted again;
 * the results are collected at each step. 134 mm: the key 01030800bf086. */
static void t_mark_async(void)
{
    char r[BSK_HOST_REPLY_MAX];
    uint32_t q;
    printf("mark: the asynchronous store, reads pending, stale, submitted again\n");
    boot();
    store_sim_poke(KEY135, 15000);
    store_sim_poke("01030800bf086", 12345);
    g_store_sim.hold = true;
    lens_135();
    g_ps.flow = true;
    ps_presence(true);
    run_for(3000 * MS);
    bsk_host_init("2.0.0-dev", "poweron", ps_now);
    CHECK(status().session_state == SESSION_READY, "READY");
    HOST("j", "-");
    store_sim_flush();
    HOST("j", "-");
    run_for(20 * MS);
    HOST("j", "15000");

    focal(1340);                                    /* read pending: 134 mm, then 135 mm; the 134 mm one stale */
    focal(1350);
    store_sim_flush();
    run_for(20 * MS);
    HOST("j", "15000");

    focal(1340);                                    /* read pending: 134 mm, then 135 mm again */
    focal(1350);
    q = cmd(CMD_SET_MARK, 16000);                   /* the write after the 135 mm read, before it is done */
    CHECK(acks_are(q, 1, ACK_ACCEPTED, E_OK), "CMD_SET_MARK 16000, the write pending: accepted, in flight");
    focal(1340);
    focal(1350);
    HOST("j", "-");                                 /* read back: pending */
    store_sim_flush();
    run_for(20 * MS);
    CHECK(acks_are(q, 2, ACK_COMPLETED, E_OK), "the write stored: ACK_COMPLETED");
    HOST("j", "16000");

    focal(1340);                                    /* the 134 mm read pending, the 135 mm one refused */
    g_store_sim.refuse = true;
    focal(1350);
    store_sim_flush();
    run_for(20 * MS);
    HOST("j", "-");
    g_store_sim.refuse = false;
    run_for(20 * MS);
    store_sim_flush();
    run_for(20 * MS);
    HOST("j", "16000");
    g_store_sim.hold = false;
}

/* The mark gestures counted in the snapshot, for the LED. js, CMD_SET_MARK n, jx and the long press of the button,
 * served, count one each; a refusal (outside the limits, the store queue full), a zoom (the key changes, the published
 * mark too), a read-back returned after entering READY, the short press (a goto) and a new session count nothing.
 * 134 mm: a key without a mark. */
static void t_mark_gestures(void)
{
    char r[BSK_HOST_REPLY_MAX];
    bsk_status_t s;
    printf("mark: the gestures counted in the snapshot, not refusals, zoom, read-back or session\n");
    ready_motor();
    bsk_host_init("2.0.0-dev", "poweron", ps_now);
    s = status();
    CHECK(s.mark_sets == 0 && s.mark_clears == 0, "READY: no gesture (%u, %u)", s.mark_sets, s.mark_clears);
    HOST("js", "ok");
    MARK_AT(16340, E_OK);
    HOST("jx", "ok");
    s = status();
    CHECK(s.mark_sets == 2 && s.mark_clears == 1, "js, CMD_SET_MARK 16340, jx: two sets, one clear (%u, %u)", s.mark_sets,
          s.mark_clears);
    MARK_AT(13877, E_LIMIT);
    g_store_sim.refuse = true;
    HOST("js", "er busy");
    HOST("jx", "er busy");
    g_store_sim.refuse = false;
    s = status();
    CHECK(s.mark_sets == 2 && s.mark_clears == 1 && !s.mark_valid, "refused: nothing counted (%u, %u)", s.mark_sets,
          s.mark_clears);

    MARK_AT(16340, E_OK);
    focal(1344);
    s = status();
    CHECK(!s.mark_valid && s.mark_sets == 3 && s.mark_clears == 1, "a zoom, 134 mm: no mark any more, nothing counted (%u, %u)",
          s.mark_sets, s.mark_clears);
    g_store_sim.hold = true;
    focal(1350);
    CHECK(!status().mark_valid, "135 mm: the read-back pending");
    store_sim_flush();
    run_for(20 * MS);
    g_store_sim.hold = false;
    s = status();
    CHECK(s.session_state == SESSION_READY && s.mark_valid && s.mark_position == 16340 && s.mark_sets == 3 && s.mark_clears == 1,
          "the read-back returned in READY: the mark 16340 comes back, nothing counted (%u, %u)", s.mark_sets, s.mark_clears);

    press_for(1500);
    s = status();
    CHECK(s.mark_position == 14623 && s.mark_sets == 4 && s.mark_clears == 1, "the long press: the mark here, one set (%u, %u)",
          s.mark_sets, s.mark_clears);
    press_for(300);
    run_for(500 * MS);
    s = status();
    CHECK(board_acks() >= 1 && s.mark_sets == 4 && s.mark_clears == 1, "the short press: the button's goto, nothing counted");

    (void)cmd(CMD_ATTACH, 0);
    run_for(3000 * MS);
    s = status();
    CHECK(s.session_state == SESSION_READY && s.mark_valid && s.mark_sets == 4 && s.mark_clears == 1,
          "a new session: the counters kept (%u, %u)", s.mark_sets, s.mark_clears);
}

/* CMD_SET_MARK outside READY (here HOMING, the init stopped before the 0x0A): E_BUSY, like a goto, no mark; the
 * identity and the 0x06 are there nonetheless. */
static void t_mark_homing(void)
{
    uint32_t q;
    printf("mark: CMD_SET_MARK in HOMING, E_BUSY\n");
    boot();
    lens_135();
    no_answer(0x0B);
    g_ps.flow = true;
    ps_presence(true);
    while (status().session_state != SESSION_HOMING && ps_now() < T0 + 5000 * MS) run_for(1 * MS);
    q = cmd(CMD_SET_MARK, BSK_MARK_HERE);
    CHECK(status().session_state == SESSION_HOMING && acks_are(q, 1, ACK_REJECTED, E_BUSY) && !status().mark_valid &&
              g_store_sim.writes == 0,
          "CMD_SET_MARK in HOMING: E_BUSY, no mark, nothing written");
}

/* During a goto (the motor unstable: it never comes to rest, the command stays in flight until STALLED, 10 s), a short
 * press and a long press are ignored and journaled: no goto, no mark, nothing written. */
static void t_btn_busy(void)
{
    uint32_t w0;
    bool ok;
    printf("button: during a goto, short and long ignored, logged\n");
    ready_motor();
    bsk_journal_init(ps_now);
    bsk_journal_set(true, false);
    (void)cmd(CMD_SET_MARK, 16340);
    w0 = g_store_sim.writes;
    M.jitter = true;
    (void)cmd(CMD_FOCUS_GOTO, 20000);
    run_for(100 * MS);
    CHECK(status().motion_state == MOTION_MOVING, "the goto in flight");
    jdrain();
    press_for(300);
    press_for(2000);
    jdrain();
    CHECK(status().motion_state == MOTION_MOVING, "still in flight");
    CHECK(jcount("press=short result=ignore why=busy") == 1 && jcount("press=long result=ignore why=busy") == 1 && jcount("* btn ") == 2,
          "'* btn <t> press=short|long result=ignore why=busy' (%zu: '%s')", n_jl, n_jl ? JL[0] : "");
    CHECK(mark_now(&ok).position == 16340 && ok && g_store_sim.writes == w0 && board_acks() == 0,
          "no mark set, no goto from the button");
    bsk_journal_set(false, false);
}

/* A press begun in HOMING (the init stopped before the 0x0A: the driver's homing) and released in READY, 1.5 s later:
 * forgotten, whereas a press of that duration born in READY would set the mark. */
static void t_btn_homing(void)
{
    uint64_t t0;
    bool ok;
    printf("button: a press started in HOMING and released in READY is forgotten\n");
    boot();
    lens_135();
    no_answer(0x0B);
    g_ps.flow = true;
    ps_presence(true);
    while (status().session_state != SESSION_HOMING && ps_now() < T0 + 5000 * MS) run_for(1 * MS);
    CHECK(status().session_state == SESSION_HOMING, "HOMING");
    bsk_journal_init(ps_now);
    bsk_journal_set(true, false);
    jdrain();
    btn(true);
    t0 = ps_now();
    while (status().session_state != SESSION_READY && ps_now() < t0 + 1400 * MS) run_for(1 * MS);
    CHECK(status().session_state == SESSION_READY, "READY, the button still pressed");
    run_to(t0 + 1500 * MS);
    btn(false);
    run_for(50 * MS);
    jdrain();
    CHECK(jcount("press=long result=ignore why=homing") == 1 && jcount("* btn ") == 1,
          "'* btn <t> press=long result=ignore why=homing' (%zu: '%s')", n_jl, n_jl ? JL[0] : "");
    mark_now(&ok);
    CHECK(!ok && g_store_sim.writes == 0 && board_acks() == 0, "no mark set, no goto");
    press_for(1500);
    jdrain();
    CHECK(jcount("press=long result=ok") == 1 && mark_now(&ok).position == 14623 && ok,
          "the same press born in READY: the mark at 14623");
    bsk_journal_set(false, false);
}

/* A short press without a mark: nothing, journaled. A mark outside the 0x06 limits (a value without direction,
 * 13000 < 13878): the button's goto is refused by the admission of an f<n> (E_LIMIT), journaled, nothing sent; mg
 * too. */
static void t_btn_nomark_limit(void)
{
    char r[BSK_HOST_REPLY_MAX];
    size_t from;
    printf("button: short without a mark, nothing; short toward a mark outside the limits, refused (E_LIMIT)\n");
    ready_motor();
    bsk_journal_init(ps_now);
    bsk_journal_set(true, false);
    jdrain();
    press_for(300);
    jdrain();
    CHECK(jcount("press=short result=er why=nomark") == 1 && jcount("* btn ") == 1 && board_acks() == 0,
          "'* btn <t> press=short result=er why=nomark', no goto (%zu)", jcount("* btn "));

    boot();
    store_sim_poke(KEY135, 13000);
    lens_135();
    g_ps.flow = true;
    ps_presence(true);
    run_for(2000 * MS);
    bsk_host_init("2.0.0-dev", "poweron", ps_now);
    bsk_journal_init(ps_now);
    bsk_journal_set(true, false);
    CHECK(status().session_state == SESSION_READY && status().mark_position == 13000, "READY, mark 13000");
    jdrain();
    from = g_ps_n;
    press_for(300);
    jdrain();
    CHECK(jcount("press=short result=er why=limit") == 1 && jcount("* btn ") == 1,
          "'* btn <t> press=short result=er why=limit' (%zu)", jcount("* btn "));
    CHECK(board_acks() == 1 && ACKS[n_acks - 1].a.seq == BSK_SEQ_BOARD && ACKS[n_acks - 1].a.result == ACK_REJECTED &&
              ACKS[n_acks - 1].a.reason == E_LIMIT,
          "the button's goto: ACK_REJECTED, E_LIMIT, under BSK_SEQ_BOARD");
    {
        bool d1 = false;
        for (size_t i = from; i < g_ps_n && i < PS_LOG_CAP; i++)
            d1 = d1 || (g_ps_log[i].kind == PS_SEND && g_ps_log[i].frame.msg[0] == 0x04 && g_ps_log[i].frame.len == 19);
        CHECK(!d1 && status().motion_state == MOTION_IDLE, "no 0x1D sent");
    }
    HOST("jg", "er range limits");
    bsk_journal_set(false, false);
}

/* ─────────────────────────── RESTORING ─────────────────────────── */

/* The 135 of the traces, `v` stored under KEY135 (m07: another 0x07, its key `key`), the motor scripted from the start,
 * at 14623; D2 present. The startup: the init done, the loop started with the 0x10 (a recognized Samyang), the end of
 * startup at the reply to the 0x0A (5 ms), the stream already there. */
static void restore_script(const char *key, uint32_t v, const uint8_t *m07, size_t n07)
{
    boot();
    store_sim_poke(key, v);
    lens_135();
    if (m07) ps_answer(0x07, m07, n07, 5 * MS);
    memset(&M, 0, sizeof M);
    M.pos = 14623;
    g_ps.on_send = motor;
    g_ps.flow = true;
    bsk_journal_init(ps_now);
    ps_presence(true);
}

/* Up to the init's 0x0A sent; then LOG ON (the first second of startup is full, see t_journal of
 * test_session135.c). */
static long until_0a(void)
{
    while (sent(0, 2, 0x0A) < 0 && ps_now() < T0 + 3000 * MS) run_for(1 * MS);
    bsk_journal_set(true, false);
    jdrain();
    return sent(0, 2, 0x0A);
}

/* The targets of the 0x1D sent since entry `from`, in order; their count. */
static size_t targets_1d(size_t from, uint16_t *t, size_t cap)
{
    size_t n = 0;
    for (size_t i = from; i < g_ps_n && i < PS_LOG_CAP; i++) {
        const bsk_frame_t *f = &g_ps_log[i].frame;
        if (g_ps_log[i].kind != PS_SEND || f->msg[0] != 0x04 || f->len != 19 || f->msg[14] != 0x1D) continue;
        if (n < cap) t[n] = (uint16_t)(f->msg[15] | f->msg[16] << 8);
        n++;
    }
    return n;
}

/* A stream stopped at the 0x04 that follows the first one seen: the first one's pair is the last that carries it (with,
 * for the 0x05, a pulse at offset 60, msg[61]); it is not sent afterwards. The motor() is removed: the position stays
 * still. */
static struct { unsigned k; uint64_t t04; uint8_t type; } OS;

static void one_stream_hook(const bsk_frame_t *f, uint64_t t)
{
    if (f->cls != 1 || f->msg[0] != 0x04) return;
    if (OS.k++ == 0) {
        if (OS.type == 0x05) g_ps.m05[61] = 0x01;
        OS.t04 = t;
        return;
    }
    if (OS.type == 0x05) g_ps.n05 = 0;
    else g_ps.n06 = 0;
}

static void stop_stream(uint8_t type)
{
    memset(&OS, 0, sizeof OS);
    OS.type = type;
    g_ps.on_send = one_stream_hook;
    run_for(40 * MS);
    g_ps.on_send = NULL;
}

/* The 0x05 stopped in READY, offset 60 of the last one non-zero and the ring on focus (continuation of
 * t_one_stream). The 135 of the traces, its offset 62 set to 03 (MF: mf=1, the ring on focus, ring.c SW_MF). Expected,
 * by hand: 2 s plus 1 µs after the last 0x05 (2 ms after its 0x04, FLOW_05_US), mf unknown, the ring kept on focus; a
 * goto to the position (14623) reaches rest, 300 ms and ten 0x06 (still.c): the pulse of the stopped 0x05 is forgotten
 * with it (an offset 60 kept non-zero, still() never finds rest, resend at 1 s). Then a 40-byte 0x05 comes back,
 * readable (29 at least) without offset 62: the ring's role does not change (ring.c changes it only on an offset 62
 * read; the forgotten offset 62 is 0, which would be the aperture), mf stays unknown. */
static void t_one_stream_05(void)
{
    uint64_t tl, t0, tf = 0;
    bsk_status_t st;
    uint32_t q;
    printf("the 0x05 stopped: its offset 60 forgotten (a goto in place arrives), its unknown offset 62 does not change the ring\n");
    boot();
    lens_135();
    ps_presence(true);
    run_for(3000 * MS);
    g_ps.m05[63] = 0x03;
    run_for(50 * MS);
    st = status();
    CHECK(st.session_state == SESSION_READY && st.focus_position == 14623 && st.ring == RING_FOCUS && st.mf == BSK_YES,
          "READY at 14623, offset 62 at 03: the ring at focus, mf=1");
    stop_stream(0x05);
    tl = OS.t04 + 2 * MS;
    CHECK(OS.k >= 2, "the 0x05 stopped after a pulse");
    run_to(tl + 2000 * MS + 1);
    st = status();
    CHECK(st.session_state == SESSION_READY && st.mf == BSK_UNKNOWN && st.ring == RING_FOCUS,
          "2 s plus 1 µs after the last 0x05: READY, mf unknown, the ring kept at focus (%u, %u, %u)",
          st.session_state, st.mf, st.ring);
    t0 = ps_now();
    q = cmd(CMD_FOCUS_GOTO, 14623);
    run_for(500 * MS);
    CHECK(final_is(q, ACK_COMPLETED, E_OK, &tf) && tf > t0 + 300 * MS && tf < t0 + 400 * MS,
          "a goto in place: ARRIVED on standstill, the pulse of the stopped 0x05 forgotten (%lld µs)",
          (long long)(tf ? tf - t0 : 0));
    g_ps.n05 = 40;
    run_for(50 * MS);
    st = status();
    CHECK(st.aperture_current == 0x11B2 && st.mf == BSK_UNKNOWN && st.ring == RING_FOCUS,
          "a 40-byte 0x05 comes back: the aperture read again, mf unknown, the ring still at focus (0x%04X, %u, %u)",
          st.aperture_current, st.mf, st.ring);
}

/* The 0x05 stopped, the ring in aperture role (the 135 of the traces, offset 62 at 01, its range BF 11 / 00 19): the
 * aperture it publishes (offsets 17-19) stays the last one, like the role (PROTOCOL.md § 7); when the 0x05 returns, a
 * different published aperture is a change, taken (t_ring_aperture). Codes, by hand: f/4 -> 0x1400; f/4.5 -> 0x1457;
 * the initial setpoint, f/1.8 (B2 11) clamped to the range: BF 11. The 0x05 stopped without a pulse, like
 * t_one_stream. */
static void t_one_stream_ring(void)
{
    uint64_t tl;
    printf("the 0x05 stopped: the aperture published by the ring kept, a change on its return is taken\n");
    boot();
    lens_135();
    ps_presence(true);
    run_for(3000 * MS);
    g_ps.m05[20] = 0x01;                             /* offset 19, bit 0: the lens publishes its aperture, offsets 17-18 */
    g_ps.m05[18] = 0x00;
    g_ps.m05[19] = 0x14;
    run_for(20 * MS);
    CHECK(status().session_state == SESSION_READY && status().ring == RING_APERTURE && setpoint(0x11BF),
          "READY, ring in aperture, 0x1400 published: the first one, not taken, BF 11");
    tl = last_04_at(ps_now()) + 2 * MS;             /* the last 0x05 */
    g_ps.n05 = 0;
    run_to(tl + 2000 * MS + 1);
    CHECK(status().session_state == SESSION_READY && status().aperture_current == 0 && setpoint(0x11BF),
          "2 s plus 1 µs after the last 0x05: READY, the aperture unknown, the setpoint BF 11");
    g_ps.n05 = (uint16_t)sources135_msg(SRC_T05, g_ps.m05, sizeof g_ps.m05);
    g_ps.m05[20] = 0x01;
    g_ps.m05[18] = 0x57;
    g_ps.m05[19] = 0x14;
    run_for(20 * MS);
    CHECK(status().ring == RING_APERTURE && setpoint(0x1457),
          "the 0x05 back, 0x1457 published: a change from 0x1400, taken");
}

/* A stream stopped in RESTORING (the detector is the same as in READY). The mark 20000 increasing, the scripted
 * motor frozen: the return's goto does not leave, resent at 1 s and 2 s, STALLED at 3 s (t_restore_loss of
 * test_session135.c). A stream is stopped on entering RESTORING. Expected, by hand: 2 s after its last message (2 ms
 * after its 0x04 for the 0x05, 3 ms for the 0x06), its data valid; 1 µs later, invalid, still RESTORING (the other
 * stream runs: no loss); never RECOVERING. position_valid is true only in READY (the snapshot): in RESTORING, the 0x06
 * is read at the published position and limits (0 without 0x06) and at CAP_LIMITS_REPORTED. */
static void t_one_stream_restoring(void)
{
    uint64_t tl;
    bsk_status_t st;
    printf("a stream stopped in RESTORING: its data invalid after the loss duration, without a loss\n");
    for (int k = 0; k < 2; k++) {
        uint8_t type = k ? 0x05 : 0x06;
        restore_script(KEY135, 20000 | 1u << 16, NULL, 0);
        M.frozen = true;
        while (status().session_state != SESSION_RESTORING && ps_now() < T0 + 5000 * MS) run_for(1 * MS);
        stop_stream(type);
        tl = OS.t04 + (type == 0x05 ? 2 : 3) * MS;
        run_to(tl + 2000 * MS);
        st = status();
        CHECK(st.session_state == SESSION_RESTORING &&
                  (type == 0x06 ? st.focus_position == 14623 && st.focus_max != 0 && (st.capabilities & CAP_LIMITS_REPORTED)
                                : st.aperture_current == 0x11B2 && st.mf == BSK_NO),
              "0x%02X stopped in RESTORING: its data valid 2 s after its last one", type);
        run_to(tl + 2000 * MS + 1);
        st = status();
        CHECK(st.session_state == SESSION_RESTORING &&
                  (type == 0x06 ? st.focus_position == 0 && st.focus_max == 0 && !(st.capabilities & CAP_LIMITS_REPORTED)
                                : st.focus_max != 0 && st.aperture_current == 0 && st.mf == BSK_UNKNOWN &&
                                      st.oss == BSK_UNKNOWN),
              "0x%02X stopped in RESTORING: 1 µs later invalid, still RESTORING (%u, %ld, %ld, 0x%04X, %u)", type,
              st.session_state, (long)st.focus_position, (long)st.focus_max, st.aperture_current, st.mf);
        run_for(2000 * MS);
        CHECK(entered(SESSION_RECOVERING, 0) == 0, "0x%02X stopped in RESTORING, the other stream current: no loss", type);
    }
}

/* FAULT on the failed homing of a recognised Samyang, both streams running: the 135 of the traces, its loop started
 * during the init's 0x10 (init.c, loop_start), the 0x10 answered 10 01 after 700 ms. A mark of 15000 is stored under its
 * key, and its stream published. Expected, by hand, from the traces: the aperture B2 11, f/1.8; the 0x06 limits 13873 /
 * 30738 less the 5-step margin; offset 62 at 01 (mf=0, ring on aperture), offset 64 at 00 (oss=0). `t` is checked
 * whole: last_op stays that of the homing, and only mf and oss follow the stream. */
#define FAULT_T(mf_oss)                                                                                    \
    "ext=1 present=1 boot_state=fault busy=- power_off=0 last_op=boot:er:\"home_failed\" " mf_oss " ring=ap"
#define FAULT_KNOWN FAULT_T("mf=0 oss=0")
#define FAULT_UNKNOWN FAULT_T("mf=- oss=-")

static void fault_streaming(void)
{
    char r[BSK_HOST_REPLY_MAX];
    boot();
    store_sim_poke(KEY135, 15000);
    lens_135();
    ps_answer(0x10, TAMRON10, sizeof TAMRON10, 700 * MS);
    g_ps.flow = true;
    bsk_host_init("2.0.0-dev", "poweron", ps_now);
    ps_presence(true);
    run_for(3000 * MS);
    bsk_host_observe();
    CHECK(status().session_state == SESSION_FAULT && status().last_error == E_HOME_FAILED, "FAULT, E_HOME_FAILED");
    HOST("t", FAULT_KNOWN);
    HOST("o", "1.8");
    HOST("j", "15000");
}

/* What the 0x05 carries: published, or unknown as if never received. The ring is the role held, kept either way. */
static void check_05(bool known, const char *when)
{
    char r[BSK_HOST_REPLY_MAX];
    bsk_status_t st = status();
    CHECK(known ? st.aperture_current == 0x11B2 && st.mf == BSK_NO && st.oss == BSK_NO && st.mark_valid &&
                      st.mark_position == 15000
                : st.aperture_current == 0 && st.mf == BSK_UNKNOWN && st.oss == BSK_UNKNOWN && !st.mark_valid,
          "%s: the 0x05 %s (0x%04X, %u, %u, %d)", when, known ? "published" : "unknown", st.aperture_current, st.mf, st.oss,
          st.mark_valid);
    CHECK(st.session_state == SESSION_FAULT && st.last_error == E_HOME_FAILED && st.ring == RING_APERTURE,
          "%s: still FAULT, E_HOME_FAILED, the ring kept (%u, %u, %u)", when, st.session_state, st.last_error, st.ring);
    HOST("o", known ? "1.8" : "er link aperture");
    HOST("j", known ? "15000" : "-");
}

/* What the 0x06 carries: the limits and their capability, published or unknown. The position is not published in FAULT
 * (position_valid), its field follows the 0x06: 14623 from the traces. */
static void check_06(bool known, const char *when)
{
    bsk_status_t st = status();
    CHECK(known ? st.limits_valid && st.focus_min == 13878 && st.focus_max == 30733 &&
                      (st.capabilities & CAP_LIMITS_REPORTED) && st.focus_position == 14623
                : !st.limits_valid && st.focus_min == 0 && st.focus_max == 0 && !(st.capabilities & CAP_LIMITS_REPORTED) &&
                      st.focus_position == 0,
          "%s: the 0x06 %s (%d, %ld, %ld, 0x%lx, %ld)", when, known ? "published" : "unknown", st.limits_valid,
          (long)st.focus_min, (long)st.focus_max, (unsigned long)st.capabilities, (long)st.focus_position);
    CHECK(st.session_state == SESSION_FAULT && !st.position_valid, "%s: still FAULT, no position (%u, %d)", when,
          st.session_state, st.position_valid);
}

/* Nothing but the cyclic 0x03 and 0x04 left the board since log index `from`, and no rail, line, BODY_CS or VD moved;
 * the state did not change since change `chg0`, so nothing was counted as a failure either. */
static void check_quiet(size_t from, size_t chg0, const char *when)
{
    bool quiet = true;
    for (size_t i = from; i < g_ps_n && i < PS_LOG_CAP; i++)
        if (g_ps_log[i].kind != PS_SEND || (g_ps_log[i].frame.msg[0] != 0x03 && g_ps_log[i].frame.msg[0] != 0x04)) quiet = false;
    CHECK(quiet, "%s: only the loop on the wire, no rail, no line, no BODY_CS, no VD", when);
    CHECK(n_chg == chg0, "%s: no transition (%zu, %zu)", when, n_chg, chg0);
    CHECK(bsk_bench_refused() == refused0, "%s: no frame refused by bench_core", when);
}

/* Both streams stop in FAULT, the session entered long before: each is published up to 2 s after its last frame, the
 * 0x05 2 ms after its 0x04 and the 0x06 3 ms after it (FLOW_05_US, FLOW_06_US of phy_script.c), and unknown 1 µs later.
 * It stays FAULT: PROTOCOL.md § 7, FAULT has no link loss and no automatic way out. */
static void t_fault_streams(void)
{
    char r[BSK_HOST_REPLY_MAX];
    uint64_t t04;
    size_t log0, chg0;
    printf("FAULT, both streams stopped: unknown 2 s after their last frame, without a transition\n");
    fault_streaming();
    log0 = g_ps_n;
    chg0 = n_chg;
    t04 = last_04_at(ps_now());
    g_ps.n05 = g_ps.n06 = 0;
    run_to(t04 + 2 * MS + 2000 * MS);
    check_05(true, "2 s after the last 0x05");
    check_06(true, "2 s after the last 0x05");
    run_to(t04 + 2 * MS + 2000 * MS + 1);
    check_05(false, "1 µs later");
    check_06(true, "1 µs later, the 0x06 1 ms younger");
    run_to(t04 + 3 * MS + 2000 * MS);
    check_06(true, "2 s after the last 0x06");
    run_to(t04 + 3 * MS + 2000 * MS + 1);
    check_06(false, "1 µs later");
    check_05(false, "1 µs later");
    bsk_host_observe();
    HOST("t", FAULT_UNKNOWN);
    run_for(10000 * MS);
    check_05(false, "10 s of silence");
    check_06(false, "10 s of silence");
    HOST("t", FAULT_UNKNOWN);
    check_quiet(log0, chg0, "10 s of silence");
}

/* The streams stopped before FAULT is entered, here while the 0x10 is pending, the reply 700 ms after it: lost_ms
 * counts from the entry, the later of the two, as in READY (watch). Both expire at the same instant: neither is
 * invalidated by the expiry of the other. */
static void t_fault_streams_entry(void)
{
    char r[BSK_HOST_REPLY_MAX];
    uint64_t t10, te;
    printf("FAULT entered after the last frames: unknown 2 s after the entry, not before\n");
    boot();
    store_sim_poke(KEY135, 15000);
    lens_135();
    ps_answer(0x10, TAMRON10, sizeof TAMRON10, 700 * MS);
    g_ps.flow = true;
    bsk_host_init("2.0.0-dev", "poweron", ps_now);
    ps_presence(true);
    while (sent(0, 2, 0x10) < 0 && ps_now() < T0 + 3000 * MS) run_for(1 * MS);
    t10 = t_of(sent(0, 2, 0x10));
    run_for(400 * MS);
    g_ps.n05 = g_ps.n06 = 0;
    run_for(1000 * MS);
    te = entered(SESSION_FAULT, 0);
    CHECK(te == t10 + 700 * MS, "FAULT at the reply to the 0x10, about 300 ms after the last frames");
    run_to(te + 2000 * MS);
    check_05(true, "2 s after the entry");
    check_06(true, "2 s after the entry");
    run_to(te + 2000 * MS + 1);
    check_05(false, "1 µs later");
    check_06(false, "1 µs later");
    bsk_host_observe();
    HOST("t", FAULT_UNKNOWN);
}

/* One stream stops in FAULT, the other running: only what it carries becomes unknown (PROTOCOL.md § 7, the same fields
 * as in READY), and the running stream stays published for as long as it runs. A stream that comes back is published at
 * its next message, the mark read back with the 0x05, and a second stop invalidates it again. */
static void t_fault_stream_one(void)
{
    for (int k = 0; k < 2; k++) {
        uint8_t type = k ? 0x06 : 0x05;
        uint16_t n;
        uint64_t t04;
        size_t log0, chg0;
        printf("FAULT, the 0x%02X stopped, the other running: only its data unknown; it comes back, it stops again\n", type);
        fault_streaming();
        n = k ? g_ps.n06 : g_ps.n05;
        log0 = g_ps_n;
        chg0 = n_chg;
        for (int round = 0; round < 2; round++) {
            t04 = last_04_at(ps_now());
            if (k) g_ps.n06 = 0;
            else g_ps.n05 = 0;
            run_to(t04 + (k ? 3 : 2) * MS + 2000 * MS);
            check_05(true, "2 s after its last frame");
            check_06(true, "2 s after its last frame");
            run_to(t04 + (k ? 3 : 2) * MS + 2000 * MS + 1);
            check_05(k, "1 µs later");
            check_06(!k, "1 µs later");
            run_for(3000 * MS);
            check_05(k, "3 s more");
            check_06(!k, "3 s more");
            if (k) g_ps.n06 = n;
            else g_ps.n05 = n;
            run_for(30 * MS);
            check_05(true, "back at its next message");
            check_06(true, "back at its next message");
        }
        check_quiet(log0, chg0, "stopped and back twice");
    }
}

/* Both streams stopped and invalidated, so no deadline is pending: a stream that comes back arms a new one. Back alone,
 * it is published at its next message and the other stays unknown; stopped again, it goes unknown 2 s after its last
 * frame, and the session is still FAULT. */
static void t_fault_streams_back(void)
{
    for (int k = 0; k < 2; k++) {
        uint16_t n05, n06;
        uint64_t t04;
        size_t log0, chg0;
        printf("FAULT, both streams unknown, the 0x%02X back then stopped again: unknown again 2 s after its last frame\n",
               k ? 0x06 : 0x05);
        fault_streaming();
        n05 = g_ps.n05;
        n06 = g_ps.n06;
        log0 = g_ps_n;
        chg0 = n_chg;
        g_ps.n05 = g_ps.n06 = 0;
        run_for(3000 * MS);
        check_05(false, "both stopped");
        check_06(false, "both stopped");
        if (k) g_ps.n06 = n06;
        else g_ps.n05 = n05;
        run_for(30 * MS);
        check_05(!k, "one back");
        check_06(k, "one back");
        t04 = last_04_at(ps_now());
        g_ps.n05 = g_ps.n06 = 0;
        run_to(t04 + (k ? 3 : 2) * MS + 2000 * MS);
        check_05(!k, "stopped again, 2 s after its last frame");
        check_06(k, "stopped again, 2 s after its last frame");
        run_to(t04 + (k ? 3 : 2) * MS + 2000 * MS + 1);
        check_05(false, "1 µs later");
        check_06(false, "1 µs later");
        check_quiet(log0, chg0, "both unknown");
    }
}

/* The ways out of FAULT do not depend on what the streams did: with both unknown, D2 dropping, CMD_DETACH (p0) and
 * CMD_CLEAR_FAULT (b) go to OFF, the rails cut, and CMD_ATTACH (p1) to POWERING, then each behaves as without the
 * streams stopped (t_clear_fault_now, t_counter). */
static void t_fault_streams_exit(void)
{
    printf("FAULT, both streams unknown: D2, p0, b and p1 leave it as usual\n");
    for (int k = 0; k < 4; k++) {
        uint32_t q = 0;
        uint64_t tc;
        fault_streaming();
        g_ps.n05 = g_ps.n06 = 0;
        run_for(3000 * MS);
        check_06(false, "before leaving FAULT");
        tc = ps_now();
        switch (k) {
        case 0: ps_presence(false); break;
        case 1: q = cmd(CMD_DETACH, 0); break;
        case 2: q = cmd(CMD_CLEAR_FAULT, 0); break;
        default: q = cmd(CMD_ATTACH, 0); break;
        }
        if (k) CHECK(final_is(q, ACK_COMPLETED, E_OK, NULL), "way out %d: ACK_COMPLETED", k);
        run_for(10 * MS);
        CHECK(k <= 1 ? status().session_state == SESSION_OFF
                     : status().session_state == SESSION_POWERING && entered(SESSION_POWERING, chg_index_after(tc)) == tc,
              "way out %d: %s (%u)", k, k <= 1 ? "OFF" : "POWERING at the same instant", status().session_state);
        CHECK(status().last_error == E_OK, "way out %d: the error forgotten", k);
        run_for(2000 * MS);
        CHECK(k <= 1 ? status().session_state == SESSION_OFF : entered(SESSION_RECOVERING, chg_index_after(tc)) == 0,
              "way out %d: 2 s later, no deadline of FAULT left to fire", k);
    }
}

/* A FAULT counted, E_LOST, whose streams are alive: the fourth homing that does not come to rest, the motion byte of
 * the 0x05 nonzero (t_still_fails). The session is not forgotten, so the loop still runs and the same deadlines apply:
 * unknown 2 s after the streams stop, and still FAULT, E_LOST. */
static void t_fault_lost_streaming(void)
{
    char r[BSK_HOST_REPLY_MAX];
    bsk_status_t st;
    uint64_t t04;
    printf("FAULT by the fourth failure, the streams running: unknown 2 s after they stop, still FAULT\n");
    boot();
    lens_135();
    no_answer(0x0B);
    g_ps.flow = true;
    g_ps.m05[61] = 0x01;
    bsk_host_init("2.0.0-dev", "poweron", ps_now);
    ps_presence(true);
    run_for(40000 * MS);
    bsk_host_observe();
    st = status();
    CHECK(st.session_state == SESSION_FAULT && st.last_error == E_LOST && st.aperture_current == 0x11B2 && st.limits_valid,
          "FAULT, E_LOST, the streams published (%u, %u, 0x%04X, %d)", st.session_state, st.last_error, st.aperture_current,
          st.limits_valid);
    t04 = last_04_at(ps_now());
    g_ps.n05 = g_ps.n06 = 0;
    run_to(t04 + 3 * MS + 2000 * MS + 1);
    st = status();
    CHECK(st.session_state == SESSION_FAULT && st.last_error == E_LOST && st.aperture_current == 0 && !st.limits_valid &&
              st.mf == BSK_UNKNOWN && st.oss == BSK_UNKNOWN,
          "2 s after they stop: still FAULT, E_LOST, the streams unknown (%u, %u, 0x%04X, %d, %u, %u)", st.session_state,
          st.last_error, st.aperture_current, st.limits_valid, st.mf, st.oss);
    HOST("o", "er link aperture");
}

/* The driver's homing (the init stopped before the 0x0B, then 0x1C, 0x10 08) also ends in RESTORING: rest after the
 * reply to the 0x10 (700 ms), found on the frames, then the mark 20000 increasing, from 14623: a goto, READY on it.
 * Then the same rest found at the very deadline of the homing (3 s after the reply, home_still_at_due); the end of
 * startup too, not a failure counted instead: RESTORING, then the loss, a failure counted by it,
 * `* restore … end=recovering`. The loss is found 2 s after entry (plus 1 µs, watch), not since the last
 * telemetry. */
static void t_restore_homing(void)
{
    uint16_t t[4] = {0};
    size_t n, ih, ir;
    long i10;
    uint64_t tr;
    printf("RESTORING after the driver's homing: standstill on the frames, then at the deadline itself\n");
    restore_script(KEY135, 20000 | 1u << 16, NULL, 0);
    no_answer(0x0B);
    run_for(6000 * MS);
    n = targets_1d(0, t, 4);
    for (ih = 0; ih < n_chg && chg[ih].state != SESSION_HOMING; ih++) {}
    for (ir = ih; ir < n_chg && chg[ir].state != SESSION_RESTORING; ir++) {}
    CHECK(ih < n_chg && ir == ih + 1 && ir + 1 < n_chg && chg[ir + 1].state == SESSION_READY,
          "HOMING, RESTORING, READY (%zu changes)", n_chg);
    CHECK(n == 1 && t[0] == 20000 && status().session_state == SESSION_READY && status().focus_position == 20000,
          "one 0x1D, 20000; READY on the mark (%zu: %u)", n, t[0]);

    restore_script(KEY135, 20000 | 1u << 16, NULL, 0);
    no_answer(0x0B);
    for (i10 = -1; i10 < 0 && ps_now() < T0 + 5000 * MS; i10 = sent(0, 2, 0x10)) run_for(1 * MS);
    bsk_journal_set(true, false);
    jdrain();
    tr = t_of(i10) + 700 * MS;                      /* the reply to the 0x10 08 */
    home_still_at_due(tr);
    run_to(tr + 5100 * MS);
    jdrain();
    CHECK(i10 >= 0 && entered(SESSION_RESTORING, 0) == tr + 3000 * MS &&
              entered(SESSION_RECOVERING, 0) == tr + 5000 * MS + 1 && jcount(" path=direct") == 1 &&
              jcount(" end=recovering") == 1,
          "at rest at the deadline: RESTORING ('path=direct'), lost 2 s after entry ('end=recovering'), RECOVERING "
          "(%lld µs after entry, %zu)", (long long)(entered(SESSION_RECOVERING, 0) - tr - 3000 * MS), n_jl);
    bsk_journal_set(false, false);
}

/* The mark read is asynchronous (bsk_store.h): "not read back yet" is not "absent". The end of startup waits for it, in
 * whatever state it is (IDENTIFYING here), nothing sent; returned, RESTORING. Never returned: READY 500 ms after the
 * end of startup (MARK_WAIT_MS), no move, `skip=timeout`. A read the full queue refuses is not read back either: the end
 * of startup waits for it the same way, and it is submitted as soon as the queue takes it. */
static void t_restore_wait(void)
{
    uint16_t t[4] = {0};
    uint64_t tf, tr, tend;
    long i0a;
    size_t n;
    printf("RESTORING: the read of the mark awaited, returned, never returned, refused by the queue\n");
    restore_script(KEY135, 20000, NULL, 0);
    g_store_sim.hold = true;
    i0a = until_0a();
    tend = t_of(i0a) + 5 * MS;                      /* the reply to the 0x0A: the end of startup */
    run_to(tend + 300 * MS);
    CHECK(i0a >= 0 && status().session_state == SESSION_IDENTIFYING && entered(SESSION_RESTORING, 0) == 0 &&
              entered(SESSION_READY, 0) == 0 && targets_1d(0, t, 4) == 0,
          "the read pending, 300 ms: still IDENTIFYING, no 0x1D");
    tf = ps_now();
    store_sim_flush();
    run_for(20 * MS);
    tr = entered(SESSION_RESTORING, 0);
    CHECK(tr > tf && tr <= tf + 20 * MS, "the read returned: RESTORING at the next step (%lld µs)", (long long)(tr - tf));
    run_for(3000 * MS);
    n = targets_1d(0, t, 4);
    CHECK(n == 2 && t[0] == 20200 && t[1] == 20000 && status().session_state == SESSION_READY && status().focus_position == 20000,
          "then 20200, 20000, READY on the mark (%zu: %u, %u)", n, t[0], t[1]);
    g_store_sim.hold = false;

    restore_script(KEY135, 20000, NULL, 0);
    g_store_sim.hold = true;
    i0a = until_0a();
    tend = t_of(i0a) + 5 * MS;
    run_to(tend + 1000 * MS);
    jdrain();
    CHECK(entered(SESSION_READY, 0) == tend + 500 * MS && entered(SESSION_RESTORING, 0) == 0,
          "never returned: READY 500 ms after the end of startup, without RESTORING (%lld µs)",
          (long long)(entered(SESSION_READY, 0) - tend));
    CHECK(targets_1d(0, t, 4) == 0 && status().focus_position == 14623 && status().motion_state == MOTION_IDLE,
          "no 0x1D, at 14623, motion at rest");
    CHECK(jcount("* restore ") == 1 && jcount(" skip=timeout") == 1, "'* restore <t> skip=timeout' (%zu: '%s')", n_jl,
          n_jl ? JL[0] : "");
    bsk_journal_set(false, false);
    g_store_sim.hold = false;

    restore_script(KEY135, 20000, NULL, 0);
    g_store_sim.refuse = true;
    i0a = until_0a();
    tend = t_of(i0a) + 5 * MS;
    run_to(tend + 300 * MS);
    CHECK(i0a >= 0 && status().session_state == SESSION_IDENTIFYING && entered(SESSION_RESTORING, 0) == 0 &&
              entered(SESSION_READY, 0) == 0 && targets_1d(0, t, 4) == 0,
          "the read refused by the queue, 300 ms: still IDENTIFYING, no 0x1D");
    tf = ps_now();
    g_store_sim.refuse = false;
    run_for(20 * MS);
    tr = entered(SESSION_RESTORING, 0);
    CHECK(tr > tf && tr <= tf + 20 * MS, "the queue free: the read submitted, RESTORING at the next step (%lld µs)",
          (long long)(tr - tf));
    bsk_journal_set(false, false);
}

/* The five waits counted on the historical clock (session.c, wait_for: S_FIRST05, S_PROBE05, S_STILL, S_MARK,
 * S_REC_WAIT): set by a step 200 ms late, the deadline runs from the date of the event that sets it, not from the step
 * that reads it, and the lens does not answer. The late step reads the event; the following ones are on time. The
 * delays, written by hand (PROTOCOL.md § 7, t_nocap, t_still_fails, t_restore_wait, t_loss): the first 0x05 expected
 * 500 ms after the reply to the 0x0A, then the probe 300 ms; the driver's homing rest 3 s after the reply to the 0x10
 * 08; the mark read 500 ms after the end of startup; the retry 3 s after the failure. Counted from the late step, each
 * would expire 200 ms later. */
static void t_lag_wait_dues(void)
{
    long i;
    uint64_t tr;
    printf("lens waits under delay: each one counted from the event that sets it, not from the step that reads it\n");

    boot();                                         /* S_FIRST05: the reply to the 0x0A read 200 ms late */
    lens_135();
    g_ps.flow_on_0a = false;                        /* no 0x05, ever (t_nocap) */
    ps_presence(true);
    while ((i = sent(0, 2, 0x0A)) < 0 && ps_now() < T0 + 3000 * MS) run_for(1 * MS);
    tr = t_of(i) + 5 * MS;                          /* the reply to the 0x0A */
    lag(tr + 200 * MS);
    run_for(2000 * MS);
    CHECK(i >= 0 && entered(SESSION_RECOVERING, 0) == tr + 500 * MS + 300 * MS,
          "S_FIRST05: the reply to the 0x0A read 200 ms late, RECOVERING 500 + 300 ms after it (%lld µs)",
          (long long)(entered(SESSION_RECOVERING, 0) - tr));

    boot();                                         /* S_PROBE05: the first 0x05's deadline read 200 ms late */
    lens_135();
    g_ps.flow_on_0a = false;
    ps_presence(true);
    while ((i = sent(0, 2, 0x0A)) < 0 && ps_now() < T0 + 3000 * MS) run_for(1 * MS);
    tr = t_of(i) + 5 * MS;
    run_to(tr + 500 * MS - 1);
    lag(tr + 700 * MS);
    run_for(2000 * MS);
    CHECK(i >= 0 && entered(SESSION_RECOVERING, 0) == tr + 500 * MS + 300 * MS,
          "S_PROBE05: the deadline of the first 0x05 read 200 ms late, RECOVERING 300 ms after it (%lld µs)",
          (long long)(entered(SESSION_RECOVERING, 0) - tr));

    boot();                                         /* S_STILL: the reply to the 0x10 08 read 200 ms late */
    lens_135();
    no_answer(0x0B);                                /* the driver's homing (t_still_fails) */
    g_ps.flow = true;
    g_ps.m05[61] = 0x01;                            /* the lens says it is moving: never at rest */
    ps_presence(true);
    tr = until_sent10(0x08) + 700 * MS;             /* the reply to the 0x10 08 */
    lag(tr + 200 * MS);
    run_for(4000 * MS);
    CHECK(tr > 700 * MS && entered(SESSION_RECOVERING, 0) == tr + 3000 * MS,
          "S_STILL: the reply to the 0x10 08 read 200 ms late, RECOVERING 3 s after it (%lld µs)",
          (long long)(entered(SESSION_RECOVERING, 0) - tr));

    restore_script(KEY135, 20000, NULL, 0);         /* S_MARK: the end of startup read 200 ms late */
    g_store_sim.hold = true;                        /* the mark read never returned (t_restore_wait) */
    while ((i = sent(0, 2, 0x0A)) < 0 && ps_now() < T0 + 3000 * MS) run_for(1 * MS);
    tr = t_of(i) + 5 * MS;                          /* reply to the 0x0A, stream already there: the end of startup */
    lag(tr + 200 * MS);
    run_to(tr + 1000 * MS);
    CHECK(i >= 0 && entered(SESSION_READY, 0) == tr + 500 * MS && entered(SESSION_RESTORING, 0) == 0,
          "S_MARK: the end of startup read 200 ms late, READY 500 ms after it, without RESTORING (%lld µs)",
          (long long)(entered(SESSION_READY, 0) - tr));
    g_store_sim.hold = false;

    boot();                                         /* S_REC_WAIT: the failure counted by a step 200 ms late */
    lens_135();
    g_ps.flow_on_0a = false;
    ps_presence(true);
    while ((i = sent(0, 2, 0x0A)) < 0 && ps_now() < T0 + 3000 * MS) run_for(1 * MS);
    tr = t_of(i) + 5 * MS + 500 * MS + 300 * MS;    /* the probe's deadline: the failure */
    run_to(tr - 1);
    lag(tr + 200 * MS);
    run_for(4000 * MS);
    CHECK(i >= 0 && entered(SESSION_RECOVERING, 0) == tr + 200 * MS &&
              entered(SESSION_POWERING, chg_index_after(tr + 200 * MS)) == tr + 3000 * MS,
          "S_REC_WAIT: the failure read 200 ms late, POWERING 3 s after it (%lld µs)",
          (long long)(entered(SESSION_POWERING, chg_index_after(tr + 200 * MS)) - tr));
}

/* A stall during the return (the motor does not move: neither start nor ack within 1 s, three times, STALLED) leads to
 * READY, position valid, read from the lens. */
static void t_restore_stall(void)
{
    uint64_t tr, ts;
    printf("RESTORING: blocked (STALLED), READY, position valid\n");
    restore_script(KEY135, 20000 | 1u << 16, NULL, 0);
    M.frozen = true;
    until_0a();
    run_for(5000 * MS);
    jdrain();
    tr = entered(SESSION_RESTORING, 0);
    ts = mv_entered(MOTION_STALLED, 0);
    CHECK(tr != 0 && ts == tr + 3000 * MS && entered(SESSION_READY, 0) == ts,
          "STALLED 3 s after entering RESTORING (the 0x1D sent three times), READY at the same instant");
    CHECK(count_sent(ts, ts + 1, 0x1C) == 1, "STALLED during the return: a 0x1C at its time, as for a host goto");
    CHECK(status().session_state == SESSION_READY && status().position_valid && status().focus_position == 14623,
          "READY, position valid, 14623");
    CHECK(jcount(" end=stall") == 1 && jcount(" path=direct") == 1, "'* restore <t> … path=direct', then 'end=stall' (%zu)", n_jl);
    CHECK(n_acks == 0 && g_store_sim.writes == 0, "no ack, nothing written to the store (the mark is written only on a gesture)");
    bsk_journal_set(false, false);
}

/* X: 1 % of the 0x06 travel, at least 1, for a lens that is not the 135; 200 for the 135. The 0x06 limits set to
 * 14600 / 14690: 14605 / 14685 applied, 80 steps of travel. The mark 14650, direction unknown: decreasing, and 14623 is
 * below. The F051 (TAMRON07, LensType2 0xC134, its key 010334c1bf087: 01 03, 34 C1, then BF from the 135's 0x08): X =
 * 80 / 100 = 0, hence 1: 14651 then 14650. The 135: X = 200, 14850 beyond 14685: 14685 then 14650. */
static void t_restore_x(void)
{
    uint16_t t[4] = {0};
    size_t n;
    printf("RESTORING: X = 1 %% of the travel, at least 1; X = 200 for the 135\n");
    restore_script("010334c1bf087", 14650, TAMRON07, sizeof TAMRON07);
    set_limits(14600, 14690);
    run_for(4000 * MS);
    n = targets_1d(0, t, 4);
    CHECK(n == 2 && t[0] == 14651 && t[1] == 14650 && status().focus_position == 14650,
          "the F051, 80 steps of travel: X = 1, 14651 then 14650 (%zu: %u, %u)", n, t[0], t[1]);
    restore_script(KEY135, 14650, NULL, 0);
    set_limits(14600, 14690);
    run_for(4000 * MS);
    n = targets_1d(0, t, 4);
    CHECK(n == 2 && t[0] == 14685 && t[1] == 14650 && status().focus_position == 14650,
          "the 135, the same limits: X = 200, clamped to 14685, then 14650 (%zu: %u, %u)", n, t[0], t[1]);
}

/* The barrel button in RESTORING: a press born and released during the return is ignored (it acts only in READY),
 * journaled; the return continues to the mark. */
static void t_restore_button(void)
{
    bool in_rs;
    printf("RESTORING: the button ignored, logged; the return continues\n");
    restore_script(KEY135, 30000 | 1u << 16, NULL, 0);
    until_0a();
    while (status().session_state != SESSION_RESTORING && ps_now() < T0 + 5000 * MS) run_for(1 * MS);
    run_for(100 * MS);
    btn(true);
    run_for(300 * MS);
    btn(false);
    run_for(20 * MS);
    in_rs = status().session_state == SESSION_RESTORING;
    jdrain();
    CHECK(in_rs && jcount("press=short result=ignore why=restoring") == 1 && board_acks() == 0,
          "'* btn <t> press=short result=ignore why=restoring', no button goto");
    run_for(3000 * MS);
    CHECK(status().session_state == SESSION_READY && status().focus_position == 30000 && status().mark_position == 30000 &&
              g_store_sim.writes == 0,
          "READY on the mark, 30000, nothing written");
    bsk_journal_set(false, false);
}

/* The return to the mark 20000, direction unknown, from 14623 (20200 then 20000, 250 steps per frame), LOG ON: until
 * `n` 0x1D sent and the published position beyond `beyond`; returns the instant. */
static uint64_t rekey_until(size_t n, int32_t beyond)
{
    uint16_t t[4];
    restore_script(KEY135, 20000, NULL, 0);
    until_0a();
    while (!(status().session_state == SESSION_RESTORING && targets_1d(0, t, 4) >= n && M.pos > beyond) &&
           ps_now() < T0 + 8000 * MS)
        run_for(1 * MS);
    return ps_now();
}

/* The return abandoned after the change set at `tz`: READY at the frame that carries it (two VD periods at most), the
 * 0x1C at that instant and not before, `n` 0x1D in all, the position read from the lens. */
static void rekey_abandoned(uint64_t tz, size_t n, const char *what)
{
    uint16_t t[4] = {0};
    uint64_t ty;
    bsk_status_t st;
    run_for(3000 * MS);
    jdrain();
    ty = entered(SESSION_READY, 0);
    st = status();
    CHECK(ty > tz && ty <= tz + 40 * MS, "%s: READY at the frame that carries the change (%lld µs after)", what,
          (long long)(ty - tz));
    CHECK(count_sent(tz, ty, 0x1C) == 0 && count_sent(ty, ty + 1, 0x1C) == 1, "%s: the 0x1C on entering READY, like q", what);
    CHECK(targets_1d(0, t, 4) == n, "%s: %zu 0x1D instead of %zu, none after the change (%u, %u)", what,
          targets_1d(0, t, 4), n, t[0], t[1]);
    CHECK(st.session_state == SESSION_READY && st.motion_state == MOTION_ABORTED && st.position_valid &&
              st.focus_position == M.pos,
          "%s: READY, ABORTED, the position read from the lens (%ld)", what, (long)st.focus_position);
    CHECK(jcount(" end=changed") == 1 && jcount(" end=") == 1, "%s: '* restore <t> end=changed' (%zu)", what, n_jl);
    bsk_journal_set(false, false);
}

/* The mark key (its nominal focal length, key_of in mark.c) or the 0x06 limits, read different during the return,
 * abandon it (PROTOCOL.md § 7). Expected, by hand:
 *   - a nominal focal length of 1000 (100 mm, key 01030800bf064) during the first goto, beyond 16000: one 0x1D, 20200;
 *   - the limits read 13873 / 30000 (30733 becomes 29995) during the rest of the second goto (20200 -> 20000, one
 *     frame): two 0x1D, 20200 then 20000;
 *   - the limits read 14000 / 30738 (13878 becomes 14005) during the first goto: one 0x1D, 20200;
 *   - a nominal focal length of 1352 during the first goto: 135 mm, the same key (087), not a change; 20200 then 20000,
 *     READY on the mark, `end=arrived`.
 * A key emptied or limits at 0 by a stream stopping are not a change: t_one_stream_restoring. */
static void t_restore_rekey(void)
{
    uint16_t t[4] = {0};
    uint64_t tz;
    printf("RESTORING: the nominal focal length or the limits read different during the return abandon it, like q\n");
    tz = rekey_until(1, 16000);
    g_ps.m05[27] = (uint8_t)1000;
    g_ps.m05[28] = (uint8_t)(1000 >> 8);
    rekey_abandoned(tz, 1, "another nominal focal length at the first goto");

    rekey_until(2, 0);
    run_for(50 * MS);
    CHECK(status().session_state == SESSION_RESTORING && M.pos == 20000, "control: the second goto at 20000, still RESTORING");
    tz = ps_now();
    set_limits(13873, 30000);
    rekey_abandoned(tz, 2, "other limits at the second goto");

    tz = rekey_until(1, 16000);
    set_limits(14000, 30738);
    rekey_abandoned(tz, 1, "another lower limit at the first goto");

    rekey_until(1, 16000);
    g_ps.m05[27] = (uint8_t)1352;
    g_ps.m05[28] = (uint8_t)(1352 >> 8);
    run_for(3000 * MS);
    jdrain();
    CHECK(targets_1d(0, t, 4) == 2 && t[0] == 20200 && t[1] == 20000 && status().session_state == SESSION_READY &&
              status().focus_position == 20000 && jcount(" end=arrived") == 1,
          "focal length 1352, the same key: 20200 then 20000, READY on the mark, 'end=arrived' (%u, %u)", t[0], t[1]);
    bsk_journal_set(false, false);
}

/* A 0x08 no request of the init waits for (lens_rx.h, lens_rx_08), written by hand, its identity byte 99 where the 135
 * of the traces has BF, its range 0x1899 / 0x1C00 where it has 0x11BF / 0x1900 (SRC_R08, full:15), `n` bytes: 3 gives only
 * the identity byte, 6 and more also the range, 202 being the length of a real reply (7_Docs/E-Mount/protocol.md § 7.8). */
static void stray_08(uint16_t n, uint64_t at)
{
    uint8_t m[202] = {0x08, 0x99, 0x18, 0x00, 0x1C};
    ps_frame(2, m, n, at);
}

/* The rule of lens_rx.h: in READY a 0x08 that answers no request, at any length, is not read. Expected, by hand: the
 * key stays KEY135, so no read goes to the store and `j` still gives the stored mark; the 135 stays recognized; the
 * range stays 0x11BF / 0x1900 and the setpoint BF 11. A range that is itself inverted does not make it unknown. A mark
 * set after them all, by CMD_SET_MARK, is stored under KEY135. */
static void t_stray_08(void)
{
    static const uint8_t INVERTED[] = {0x08, 0x99, 0x1C, 0x00, 0x18, 0x00};
    char r[BSK_HOST_REPLY_MAX];
    uint32_t v = 0, q0;
    bsk_status_t st;
    printf("an unrequested 0x08, in READY: neither the mark key nor the recognition nor the aperture range changes\n");
    ready_motor();
    bsk_host_init("2.0.0-dev", "poweron", ps_now);
    HOST("js", "ok");
    q0 = g_store_sim.requests;
    for (int k = 0; k < 4; k++) {
        if (k == 3) ps_frame(2, INVERTED, sizeof INVERTED, ps_now() + 1 * MS);
        else stray_08(k == 0 ? 3 : k == 1 ? 6 : 202, ps_now() + 1 * MS);
        run_for(50 * MS);                           /* several 0x05: the key is computed again on each */
        st = status();
        CHECK(st.session_state == SESSION_READY && !strcmp(mark_key(), KEY135) && !mark_loading(),
              "0x08 %d: READY, the key still " KEY135 " ('%s')", k, mark_key());
        CHECK(g_store_sim.requests == q0, "0x08 %d: no read of a mark (%lu requests, %lu before)", k,
              (unsigned long)g_store_sim.requests, (unsigned long)q0);
        HOST("j", "14623");
        CHECK(st.lens_id_product == 8 && init_lens() == BSK_BENCH_SAMYANG135, "0x08 %d: the 135 still recognized (%u, %d)", k,
              st.lens_id_product, (int)init_lens());
        CHECK((st.capabilities & CAP_APERTURE) && st.aperture_min == 0x11BF && st.aperture_max == 0x1900 && setpoint(0x11BF),
              "0x08 %d: the range still 0x11BF / 0x1900, the setpoint BF 11 (%04X, %04X)", k, st.aperture_min, st.aperture_max);
    }
    MARK_AT(16000, E_OK);
    CHECK(store_sim_peek(KEY135, &v) && v == 16000, "a mark set afterwards: under " KEY135 " (0x%X)", v);
}

/* The rule of lens_rx.h during a return to the mark, where a changed key abandons it (t_restore_rekey). An unrequested
 * 0x08 of 3 bytes, then of 202, in the first goto (the mark 20000, by hand as t_restore_rekey): 20200 then 20000, READY on
 * the mark, `end=arrived`, no read of a mark. */
static void t_stray_08_restoring(void)
{
    uint16_t t[4] = {0};
    uint32_t q0;
    printf("an unrequested 0x08, in RESTORING: the return to the mark goes on\n");
    for (int k = 0; k < 2; k++) {
        rekey_until(1, 16000);
        q0 = g_store_sim.requests;
        stray_08(k == 0 ? 3 : 202, ps_now() + 1 * MS);
        run_for(3000 * MS);
        jdrain();
        CHECK(targets_1d(0, t, 4) == 2 && t[0] == 20200 && t[1] == 20000 && status().session_state == SESSION_READY &&
                  status().focus_position == 20000 && jcount(" end=arrived") == 1 && g_store_sim.requests == q0,
              "0x08 %d: 20200 then 20000, READY on the mark, 'end=arrived', no read (%u, %u)", k, t[0], t[1]);
        bsk_journal_set(false, false);
    }
}

/* What a failed request leaves in TRANSACTION is not a reply. Session one: its 0x08 read, the lens removed while its
 * 0x0B goes unanswered, so the 0x08 is the last reply TRANSACTION holds. Session two: a 0x01 that times out reads
 * nothing from it: no range, in IDENTIFYING, and no identity byte. */
static void t_08_of_last_session(void)
{
    bsk_status_t st;
    size_t from;
    long i01;
    printf("the 0x08 of the previous session is not read at a failed request of the next\n");
    boot();
    lens_135();
    no_answer(0x0B);
    ps_presence(true);
    while (sent(0, 2, 0x0B) < 0 && ps_now() < T0 + 3000 * MS) run_for(1 * MS);
    CHECK(status().capabilities & CAP_APERTURE, "session one: the range read");
    no_answer(0x01);
    ps_presence(false);
    run_for(50 * MS);
    from = g_ps_n;
    ps_presence(true);
    do {                                            /* the second 0x01 goes out once the first has timed out */
        run_for(1 * MS);
        i01 = sent(from, 2, 0x01);
    } while ((i01 < 0 || sent((size_t)i01 + 1, 2, 0x01) < 0) && ps_now() < T0 + 6000 * MS);
    st = status();
    CHECK(st.session_state == SESSION_IDENTIFYING && !(st.capabilities & CAP_APERTURE) && lens_rx()->id[4] == 0,
          "session two, its first 0x01 timed out: IDENTIFYING, no range, no identity byte (%u, 0x%lX, %02X)", st.session_state,
          (unsigned long)st.capabilities, lens_rx()->id[4]);
}

/* The scripted motor, and at the first 0x04 sent after arming: the nominal focal length `focal` set in the 0x05 of its
 * pair (2 ms later, FLOW_05_US), the next transmission failed (fail_sends: nothing on the wire); with no other frame
 * from the board until then, it is the abandon's 0x1C. */
static struct { bool armed; uint16_t focal; uint64_t t04; } RK;

static void rekey_hook(const bsk_frame_t *f, uint64_t t)
{
    motor(f, t);
    if (!RK.armed || f->cls != 1 || f->msg[0] != 0x04) return;
    RK.armed = false;
    RK.t04 = t;
    g_ps.m05[27] = (uint8_t)RK.focal;
    g_ps.m05[28] = (uint8_t)(RK.focal >> 8);
    g_ps.fail_sends = 1;
}

/* The abandon is a q all the way (stop in cmd.c, t_stop_link, t_stop_watch):
 *   - the 0x1C that does not leave: READY anyway, at the 0x05 carrying the focal length 1000 (2 ms after its 0x04), the
 *     failed transmission being the 0x1C's; no 0x1C on the wire, nor afterwards (not sent, not watched), no further
 *     0x1D, ABORTED, `end=changed`; the scripted motor, which saw nothing, goes on alone to the end of its goto
 *     (20200): the position read from it;
 *   - the 0x1C sent, with neither ack nor rest (`jitter`, set with the focal length): watched like q's, resent at 1.5 s
 *     and at 3 s, three in all. */
static void t_restore_rekey_stop(void)
{
    uint16_t t[4] = {0};
    uint64_t ty, tz;
    bsk_status_t st;
    printf("RESTORING: abandonment on change, like q: READY if the 0x1C does not go out; once out, it is watched\n");
    rekey_until(1, 16000);
    RK.armed = true;
    RK.focal = 1000;
    g_ps.on_send = rekey_hook;
    run_for(3000 * MS);
    jdrain();
    ty = entered(SESSION_READY, 0);
    st = status();
    CHECK(RK.t04 != 0 && ty == RK.t04 + 2 * MS && g_ps.fail_sends == 0,
          "the 0x1C failed: READY at the 0x05 that carries the focal length, 2 ms after its 0x04 (%lld µs)", (long long)(ty - RK.t04));
    CHECK(count_sent(RK.t04, ps_now(), 0x1C) == 0, "no 0x1C on the wire, nor resent: not gone out, not watched");
    CHECK(targets_1d(0, t, 4) == 1 && t[0] == 20200, "a single 0x1D, 20200: no goto after the change");
    CHECK(st.session_state == SESSION_READY && st.motion_state == MOTION_ABORTED && st.position_valid &&
              st.focus_position == 20200 && M.pos == 20200,
          "READY, ABORTED, the position read from the lens, gone to the end on its own (%ld)", (long)st.focus_position);
    CHECK(jcount(" end=changed") == 1 && jcount(" end=") == 1, "'* restore <t> end=changed' (%zu)", n_jl);
    bsk_journal_set(false, false);
    g_ps.on_send = motor;

    tz = rekey_until(1, 16000);
    M.jitter = true;
    g_ps.m05[27] = (uint8_t)1000;
    g_ps.m05[28] = (uint8_t)(1000 >> 8);
    run_for(6000 * MS);
    ty = entered(SESSION_READY, 0);
    CHECK(ty > tz && ty <= tz + 40 * MS && count_sent(ty, ty + 1, 0x1C) == 1 &&
              count_sent(ty + 1500 * MS, ty + 1500 * MS + 1, 0x1C) == 1 &&
              count_sent(ty + 3000 * MS, ty + 3000 * MS + 1, 0x1C) == 1 && count_sent(tz, ps_now(), 0x1C) == 3,
          "the 0x1C gone out, without ack or standstill: at abandonment, then at 1.5 and 3 s, three in all (%zu)",
          count_sent(tz, ps_now(), 0x1C));
    bsk_journal_set(false, false);
}

/* On the mark at the end of startup, the backlash is taken up in the arrival direction (stored with the mark;
 * unknown: decreasing) only if the last direction seen in the 0x06 (mark.c) is that one; another one, or unknown: by
 * overshooting, as from the wrong side. The mark 14623, the start position; the last direction set during the init's
 * homing (the loop started at the 0x10): 14500 then 14623, increasing; 14700 then 14623, decreasing; 14623 alone,
 * unknown. Targets, by hand, X = 200: increasing 14423, decreasing 14823, then 14623. Then from the wrong side, the
 * last direction being the arrival's: the overshoot anyway, the mark 14400 increasing, 14200 then 14400. */
static void t_restore_equal(void)
{
    static const struct {
        uint32_t v;
        int32_t pre;
        const char *what;
        uint16_t t[2];
        size_t n;
    } C[] = {
        {14623 | 1u << 16, 14500, "increasing, last direction increasing: straight to it", {14623}, 1},
        {14623 | 1u << 16, 14700, "increasing, last direction decreasing: 14423 then 14623", {14423, 14623}, 2},
        {14623 | 1u << 16, 14623, "increasing, last direction unknown: 14423 then 14623", {14423, 14623}, 2},
        {14623 | 2u << 16, 14700, "decreasing, last direction decreasing: straight to it", {14623}, 1},
        {14623 | 2u << 16, 14500, "decreasing, last direction increasing: 14823 then 14623", {14823, 14623}, 2},
        {14623, 14700, "direction unknown (as decreasing), last direction decreasing: straight to it", {14623}, 1},
        {14623, 14500, "direction unknown, last direction increasing: 14823 then 14623", {14823, 14623}, 2},
        {14623, 14623, "direction unknown, last direction unknown: 14823 then 14623", {14823, 14623}, 2},
        {14400 | 1u << 16, 14500, "14400 increasing, from 14623 above, last direction increasing: 14200 then 14400",
         {14200, 14400}, 2},
    };
    printf("RESTORING: on the mark, the backlash taken up by the overshoot unless the last direction is that of the arrival\n");
    for (size_t k = 0; k < sizeof C / sizeof C[0]; k++) {
        uint16_t t[4] = {0};
        size_t n;
        long i10;
        restore_script(KEY135, C[k].v, NULL, 0);
        for (i10 = -1; i10 < 0 && ps_now() < T0 + 3000 * MS; i10 = sent(0, 2, 0x10)) run_for(1 * MS);
        run_for(100 * MS);
        M.pos = C[k].pre;
        run_for(100 * MS);
        M.pos = 14623;
        run_for(100 * MS);
        CHECK(i10 >= 0 && entered(SESSION_RESTORING, 0) == 0 && status().session_state == SESSION_IDENTIFYING,
              "%s: control, the direction set during the init homing", C[k].what);
        run_for(5000 * MS);
        n = targets_1d(0, t, 4);
        CHECK(entered(SESSION_RESTORING, 0) != 0 && n == C[k].n && t[0] == C[k].t[0] && (n < 2 || t[1] == C[k].t[1]),
              "%s: %zu 0x1D, %u %u", C[k].what, n, t[0], t[1]);
        CHECK(status().session_state == SESSION_READY && status().motion_state == MOTION_ARRIVED &&
                  status().focus_position == (int32_t)(C[k].v & 0xFFFF),
              "%s: READY, ARRIVED on the mark", C[k].what);
    }
}

/* Only the 1C ack turns off the stop watch. The ring turned by hand after q (`jitter`: the position changes at every
 * 0x06, never at rest): the 0x1C acked (1C 00, samyang.md § 4.4), never resent; without an ack, resent at 1.5 s and at
 * 3 s. A 0x1C that did not leave (q says so) is not watched. */
static void t_stop_watch(void)
{
    size_t from;
    uint64_t tq;
    long a;
    printf("q: only the 1C ack ends the watch on the stop; a 0x1C that did not go out is not watched\n");
    ready_motor();
    M.jitter = true;
    M.ack1c = true;
    from = g_ps_n;
    (void)cmd(CMD_FOCUS_STOP, 0);
    run_for(5000 * MS);
    a = sent(from, 1, 0x1C);
    CHECK(a >= 0 && sent((size_t)a + 1, 1, 0x1C) < 0, "ack, the position still moving: a single 0x1C");

    ready_motor();
    M.jitter = true;
    from = g_ps_n;
    tq = ps_now();
    (void)cmd(CMD_FOCUS_STOP, 0);
    run_for(6000 * MS);
    CHECK(count_sent(tq, tq + 1, 0x1C) == 1 && count_sent(tq + 1500 * MS, tq + 1500 * MS + 1, 0x1C) == 1 &&
              count_sent(tq + 3000 * MS, tq + 3000 * MS + 1, 0x1C) == 1 && count_sent(tq, tq + 6000 * MS, 0x1C) == 3,
          "control, without ack or standstill: three 0x1C, at 0, 1.5 and 3 s");

    ready_motor();
    M.jitter = true;
    g_ps.fail_sends = 1;
    tq = ps_now();
    (void)cmd(CMD_FOCUS_STOP, 0);
    run_for(5000 * MS);
    CHECK(count_sent(tq, tq + 5000 * MS, 0x1C) == 0, "the 0x1C not gone out: nothing to watch, no 0x1C afterwards");
}

/* q returns the result of the 0x1C transmission (PROTOCOL.md, line q: `er link …`). The failed transmission
 * (fail_sends: E_BUS, nothing on the wire, the scripted motor does not see the 0x1C and keeps going): ACK_FAILED,
 * E_BUS, `er link bus`; the goto in flight is ABORTED anyway (the setpoint is withdrawn); in RESTORING, READY anyway.
 * Sent: ACK_COMPLETED, `ok`. */
static void t_stop_link(void)
{
    char r[BSK_HOST_REPLY_MAX];
    uint32_t g, q;
    size_t from;
    long i1c;
    printf("q: the 0x1C that does not go out, ACK_FAILED E_BUS, 'er link bus'; ABORTED; READY from RESTORING\n");
    boot();                                         /* OFF, D2 absent: no 0x1C attempted, ok */
    bsk_host_init("2.0.0-dev", "poweron", ps_now);
    g_ps.fail_sends = 1;
    from = g_ps_n;
    HOST("q", "ok");
    CHECK(status().session_state == SESSION_OFF && g_ps.fail_sends == 1 && g_ps_n == from, "OFF: q, ok, no transmission attempted");
    g_ps.fail_sends = 0;
    ready_motor();
    bsk_host_init("2.0.0-dev", "poweron", ps_now);
    g = cmd(CMD_FOCUS_GOTO, 16623);
    run_for(100 * MS);
    CHECK(status().motion_state == MOTION_MOVING, "a goto in progress");
    from = g_ps_n;
    g_ps.fail_sends = 1;
    q = cmd(CMD_FOCUS_STOP, 0);
    CHECK(final_is(q, ACK_FAILED, E_BUS, NULL), "q, the 0x1C not sent: ACK_ACCEPTED then ACK_FAILED, E_BUS");
    CHECK(final_is(g, ACK_FAILED, E_ABORTED, NULL) && status().motion_state == MOTION_ABORTED &&
              status().session_state == SESSION_READY && g_ps_n == from,
          "the goto: ACK_FAILED, E_ABORTED; ABORTED, READY, nothing on the wire");
    run_for(100 * MS);
    CHECK(targets_1d(from, NULL, 0) == 0, "the setpoint withdrawn: no more 0x1D");
    g_ps.fail_sends = 1;
    HOST("q", "er link bus");
    from = g_ps_n;
    HOST("q", "ok");
    i1c = sent(from, 1, 0x1C);
    CHECK(i1c >= 0 && status().session_state == SESSION_READY, "sent: the 0x1C goes out, 'ok'");

    restore_script(KEY135, 20000 | 1u << 16, NULL, 0);
    bsk_host_init("2.0.0-dev", "poweron", ps_now);
    while (status().session_state != SESSION_RESTORING && ps_now() < T0 + 5000 * MS) run_for(1 * MS);
    run_for(100 * MS);
    CHECK(status().session_state == SESSION_RESTORING && status().motion_state == MOTION_MOVING, "RESTORING, moving");
    from = g_ps_n;
    g_ps.fail_sends = 1;
    HOST("q", "er link bus");
    CHECK(status().session_state == SESSION_READY && status().motion_state == MOTION_ABORTED && g_ps_n == from,
          "RESTORING, the 0x1C not sent: 'er link bus', READY, ABORTED, nothing on the wire");
    run_for(100 * MS);
    CHECK(targets_1d(from, NULL, 0) == 0 && status().session_state == SESSION_READY, "no more 0x1D, still READY");
    bsk_journal_set(false, false);
}

/* ───────────── transmission order is acceptance order: a stop never leaves behind a goto ───────────── */

/* The first VD edge after the current instant: that of the last 0x04 sent, 10100 µs before it, plus k times 16666 µs
 * (the period of bsk_phy_vd(60) in the scripted PHY), like t_pair_late. */
static uint64_t next_vd(void)
{
    uint64_t v = 0;
    for (size_t j = 0; j < g_ps_n && j < PS_LOG_CAP; j++)
        if (g_ps_log[j].kind == PS_SEND && g_ps_log[j].frame.msg[0] == 0x04) v = g_ps_log[j].t - 10100;
    while (v <= ps_now()) v += 16666;
    return v;
}

/* From entry `from`: the entry of the first 0x04 carrying a 0x1D toward the target `lo` `hi` if a 0x1C leaves before it
 * and none after it; -1 otherwise. */
static long goto_after_stop(size_t from, uint8_t lo, uint8_t hi)
{
    long i1c = sent(from, 1, 0x1C);
    for (size_t i = from; i < g_ps_n && i < PS_LOG_CAP; i++) {
        const bsk_frame_t *f = &g_ps_log[i].frame;
        if (g_ps_log[i].kind != PS_SEND || f->msg[0] != 0x04 || f->len != 19 || f->msg[14] != 0x1D || f->msg[15] != lo ||
            f->msg[16] != hi)
            continue;
        return i1c >= 0 && (long)i > i1c && sent(i + 1, 1, 0x1C) < 0 ? (long)i : -1;
    }
    return -1;
}

/* q accepted between the 0x03 and the 0x04 of a pair (edge W), its 0x1C held behind the 0x04 (txn.c); a goto toward
 * C = 16623 accepted right after, before that 0x04. The hazard: that 0x04 leaving with the 0x1D toward C, then the
 * 0x1C, the scripted motor makes one step and stops at 14873, and the goto ends ARRIVED, ACK_COMPLETED, short of C.
 * Acceptance order holds: at W + 10100 µs the 0x04 alone, then the 0x1C; the 0x1D toward C (1D EF 40, 16623 computed
 * by hand) after the end of the stop, no 0x1C after it; the goto ARRIVED at C. The q finished, ACK_COMPLETED: its 0x1C
 * left.
 * The instant of the 0x1D (STOP_1D_W, below): the scripted motor does not ack the 0x1C (M.ack1c false), the end of the
 * stop is read at rest, the same position over more than 300 ms and at least ten 0x06 (still.c), tracked from the first
 * frame following the 0x1C. The responder publishes the 0x05 2 ms and the 0x06 3 ms after each 0x04 sent, at
 * W + k × 16666 + 12100 and + 13100 µs for pair k. W's 0x04 sent, the motor at rest: tracked from W's 0x05 (W + 12100),
 * at rest at the 0x06 of pair 18 (18 × 16666 + 1000 = 300 988 µs > 300 ms later, the 19th 0x06), the 0x1D at the 0x04
 * of pair 19: W + 19 × 16666 + 10100 = W + 326 754 µs. */
#define STOP_1D_W (19u * 16666u + 10100u)
/* Pair W with no 0x04 sent (dropped, failed, or without a 0x03), or the position changed by its 0x04 (a goto under way
 * at the q): tracked from the first frame of pair 1, or from W's 0x06 (W + 13100); at rest 300 988 µs after the 0x05 of
 * pair 1 (at the 0x06 of pair 19), or 19 × 16666 = 316 654 µs after W's 0x06 (at the 0x05 of pair 19, the 18th 0x06
 * since it; at the 0x05 of pair 18, 299 988 µs, not yet): the 0x1D at the 0x04 of pair 20, W + 20 × 16666 + 10100 =
 * W + 343 420 µs. */
#define STOP_1D_W1 (20u * 16666u + 10100u)
static void t_stop_goto_order(void)
{
    uint32_t q, g;
    uint64_t w;
    size_t from;
    long i1d;
    printf("q then goto between the 0x03 and the 0x04: the 0x1C goes out before the 0x1D, the goto reaches its target\n");
    ready_motor();
    w = next_vd();
    run_to(w + 9000);
    CHECK(count_sent(w, w + 9001, 0x03) == 1 && count_sent(w, w + 9001, 0x04) == 0, "the 0x03 of W gone out, its 0x04 to come");
    from = g_ps_n;
    q = cmd(CMD_FOCUS_STOP, 0);
    g = cmd(CMD_FOCUS_GOTO, 16623);
    CHECK(n_acks > 0 && ACKS[n_acks - 1].a.seq == g && ACKS[n_acks - 1].a.result == ACK_ACCEPTED && g_ps_n == from,
          "the goto accepted; nothing sent between the 0x03 and the 0x04");
    run_to(w + 10100);
    CHECK(g_ps_n == from + 2 && o4_alone(from) && o1c(from + 1) && t_of((long)from + 1) == w + 10100,
          "at W + 10100 µs: the 0x04 alone, then the 0x1C of the q");
    CHECK(final_is(q, ACK_COMPLETED, E_OK, NULL), "q finished at W + 10100 µs, its 0x1C gone out");
    run_for(2000 * MS);
    i1d = goto_after_stop(from, 0xEF, 0x40);
    CHECK(i1d >= 0 && t_of(i1d) == w + STOP_1D_W, "the 0x1D toward 16623 at the end of the stop, W + 326 754 µs, no 0x1C after it");
    CHECK(final_is(g, ACK_COMPLETED, E_OK, NULL) && status().focus_position == 16623 && M.pos == 16623,
          "the goto ARRIVED at 16623, ACK_COMPLETED (%d)", (int)status().focus_position);
}

/* The variants of the same order, each a q (or the stop of STALLED) then a goto submitted between the 0x03 and the 0x04
 * of edge W, or in their place when the 0x03 does not leave. Each time, the stop leaves (the motor stops, the previous
 * move is ABORTED or STALLED), the goto's 0x1D leaves after the end of the stop (at W + STOP_1D_W, or at W + STOP_1D_W1
 * when pair W does not leave or changes the position, computed at the top of t_stop_goto_order) and no 0x1C follows it,
 * the goto reaches its target:
 *   - a goto toward 20000 under way at the q, the second toward 15500 (1D 8C 3C): the first ACK_FAILED, E_ABORTED;
 *   - W's 0x04 dropped outside its window (the step at W + 12101 µs, 2001 µs after its deadline): the 0x1C leaves in
 *     its place;
 *   - W's 0x04 failed (E_BUS): the 0x1C leaves behind it; that 0x04 did not carry the 0x1D, nothing is recorded
 *     (drive_goto_failed);
 *   - W's 0x03 failed: no interval, the 0x1C leaves at the q, the 0x1D with the next pair;
 *   - the stop of STALLED (motion_expire, the motor frozen, 3 s after a goto toward 20000 placed to fall at
 *     W + 9000 µs), then a goto from the host, the motor unfrozen;
 *   - q, then the barrel button's goto (short press, 0.3 s, its release read on a 0x05 received at W + 9500 µs) toward
 *     the mark 16623.
 * The return-to-mark goto is not played: no watched stop precedes it (RESTORING is born of the init, the forgotten
 * session turns off the watch, and q, STALLED and the focal change end the return); it goes through the same submission
 * path (mv_start, drive_goto, bsk_txn_attach) as the other two. */
static void t_stop_goto_variants(void)
{
    uint32_t q, g, g1;
    uint64_t w, ts = 0;
    size_t from;
    long i1d;
    printf("q or STALLED then goto: the 0x1C before the 0x1D during a goto, pair dropped, failed transmission, button\n");

    ready_motor();                                  /* a goto under way at the q */
    g1 = cmd(CMD_FOCUS_GOTO, 20000);
    run_for(100 * MS);
    CHECK(status().motion_state == MOTION_MOVING, "a goto toward 20000 in progress");
    w = next_vd();
    run_to(w + 9000);
    from = g_ps_n;
    q = cmd(CMD_FOCUS_STOP, 0);
    g = cmd(CMD_FOCUS_GOTO, 15500);
    run_for(3000 * MS);
    i1d = goto_after_stop(from, 0x8C, 0x3C);
    CHECK(final_is(g1, ACK_FAILED, E_ABORTED, NULL) && final_is(q, ACK_COMPLETED, E_OK, NULL),
          "in progress: the first goto ACK_FAILED, E_ABORTED; q finished");
    CHECK(i1d >= 0 && t_of(i1d) == w + STOP_1D_W1, "in progress: the 0x1C, then the 0x1D toward 15500 at W + 343 420 µs");
    CHECK(final_is(g, ACK_COMPLETED, E_OK, NULL) && status().focus_position == 15500 && M.pos == 15500,
          "in progress: the second goto ARRIVED at 15500 (%d)", (int)status().focus_position);

    ready_motor();                                  /* W's 0x04 dropped */
    w = next_vd();
    run_to(w + 9000);
    from = g_ps_n;
    q = cmd(CMD_FOCUS_STOP, 0);
    g = cmd(CMD_FOCUS_GOTO, 16623);
    ps_run(w + 12101);
    bsk_session_step(w + 12101);
    note_state(w + 12101);
    CHECK(g_ps_n == from + 1 && o1c(from), "dropped: the 0x1C goes out in place of the 0x04");
    run_for(2000 * MS);
    i1d = goto_after_stop(from, 0xEF, 0x40);
    CHECK(i1d >= 0 && t_of(i1d) == w + STOP_1D_W1 && final_is(q, ACK_COMPLETED, E_OK, NULL),
          "dropped: the 0x1D toward 16623 at W + 343 420 µs, no 0x1C after it");
    CHECK(final_is(g, ACK_COMPLETED, E_OK, NULL) && status().focus_position == 16623 && M.pos == 16623,
          "dropped: the goto ARRIVED at 16623 (%d)", (int)status().focus_position);

    ready_motor();                                  /* W's 0x04 failed */
    w = next_vd();
    run_to(w + 9000);
    from = g_ps_n;
    q = cmd(CMD_FOCUS_STOP, 0);
    g = cmd(CMD_FOCUS_GOTO, 16623);
    g_ps.fail_sends = 1;
    run_to(w + 10100);
    CHECK(g_ps.fail_sends == 0 && g_ps_n == from + 1 && o1c(from) && !drive_goto_failed(),
          "0x04 failed: the 0x1C goes out behind it; it did not carry the 0x1D, nothing noted");
    run_for(2000 * MS);
    i1d = goto_after_stop(from, 0xEF, 0x40);
    CHECK(i1d >= 0 && t_of(i1d) == w + STOP_1D_W1 && final_is(q, ACK_COMPLETED, E_OK, NULL),
          "0x04 failed: the 0x1D toward 16623 at W + 343 420 µs, no 0x1C after it");
    CHECK(final_is(g, ACK_COMPLETED, E_OK, NULL) && status().focus_position == 16623 && M.pos == 16623,
          "0x04 failed: the goto ARRIVED at 16623 (%d)", (int)status().focus_position);

    ready_motor();                                  /* W's 0x03 failed */
    w = next_vd();
    run_to(w + 8599);
    g_ps.fail_sends = 1;
    run_to(w + 9000);
    CHECK(g_ps.fail_sends == 0 && count_sent(w, w + 9001, 0x03) == 0, "the 0x03 of W failed");
    from = g_ps_n;
    q = cmd(CMD_FOCUS_STOP, 0);
    g = cmd(CMD_FOCUS_GOTO, 16623);
    CHECK(g_ps_n == from + 1 && o1c(from) && final_is(q, ACK_COMPLETED, E_OK, NULL), "0x03 failed: the 0x1C goes out at the q");
    run_for(2000 * MS);
    i1d = goto_after_stop(from, 0xEF, 0x40);
    CHECK(i1d >= 0 && t_of(i1d) == w + STOP_1D_W1 && count_sent(w, w + 16666, 0x04) == 0,
          "0x03 failed: no 0x04 for W, the 0x1D toward 16623 at W + 343 420 µs, no 0x1C after it");
    CHECK(final_is(g, ACK_COMPLETED, E_OK, NULL) && status().focus_position == 16623 && M.pos == 16623,
          "0x03 failed: the goto ARRIVED at 16623 (%d)", (int)status().focus_position);

    ready_motor();                                  /* the stop of STALLED */
    M.frozen = true;
    w = next_vd();
    while (w + 9000 < ps_now() + 3000 * MS) w += 16666;
    run_to(w + 9000 - 3000 * MS);
    g1 = cmd(CMD_FOCUS_GOTO, 20000);
    run_to(w + 9000);
    CHECK(final_is(g1, ACK_FAILED, E_STALL, &ts) && ts == w + 9000 && count_sent(w, w + 9001, 0x1C) == 0,
          "STALLED at W + 9000 µs, between the 0x03 and the 0x04: its 0x1C held");
    from = g_ps_n;
    M.frozen = false;
    g = cmd(CMD_FOCUS_GOTO, 16623);
    run_for(2000 * MS);
    i1d = goto_after_stop(from, 0xEF, 0x40);
    CHECK(o4_alone(from) && o1c(from + 1) && i1d >= 0 && t_of(i1d) == w + STOP_1D_W,
          "STALLED: the 0x04 alone, the 0x1C, then the 0x1D toward 16623 at W + 326 754 µs, no 0x1C after it");
    CHECK(final_is(g, ACK_COMPLETED, E_OK, NULL) && status().focus_position == 16623 && M.pos == 16623,
          "STALLED: the host's goto ARRIVED at 16623 (%d)", (int)status().focus_position);

    ready_motor();                                  /* the barrel button's goto */
    CHECK(acks_are(cmd(CMD_SET_MARK, 16623), 2, ACK_COMPLETED, E_OK), "the mark at 16623");
    btn(true);
    run_for(300 * MS);
    w = next_vd();
    run_to(w + 9000);
    from = g_ps_n;
    q = cmd(CMD_FOCUS_STOP, 0);
    btn(false);
    ps_frame(1, g_ps.m05, g_ps.n05, w + 9500);
    run_to(w + 9500);
    CHECK(board_acks() == 1 && g_ps_n == from,
          "button: released at W + 9500 µs, its goto accepted after q, nothing sent between the 0x03 and the 0x04");
    run_to(w + 10100);
    CHECK(final_is(q, ACK_COMPLETED, E_OK, NULL), "button: q finished at W + 10100 µs, its 0x1C gone out");
    run_for(2000 * MS);
    i1d = goto_after_stop(from, 0xEF, 0x40);
    CHECK(i1d >= 0 && t_of(i1d) == w + STOP_1D_W, "button: the 0x1C, then the 0x1D toward 16623 at W + 326 754 µs");
    CHECK(final_is(BSK_SEQ_BOARD, ACK_COMPLETED, E_OK, NULL) && status().focus_position == 16623 && M.pos == 16623,
          "button: its goto ARRIVED at 16623 (%d)", (int)status().focus_position);
}

/* From entry `from`: the entry of the first 0x04 carrying a 0x1D, -1 without one. */
static long sent_1d(size_t from)
{
    for (size_t i = from; i < g_ps_n && i < PS_LOG_CAP; i++)
        if (g_ps_log[i].kind == PS_SEND && g_ps_log[i].frame.msg[0] == 0x04 && g_ps_log[i].frame.len == 19 &&
            g_ps_log[i].frame.msg[14] == 0x1D)
            return (long)i;
    return -1;
}

/* q submitted between the 0x03 and the 0x04 of edge W: its 0x1C is held behind the 0x04 (txn.c), and its final ack
 * follows its transmission: an ack at submission would report the stop done whether its 0x1C left or not. The scripted
 * motor in `jitter` (the position moves at every 0x06, never at rest, no 1C ack): only the stop watch can resend the
 * 0x1C.
 *   - sent: nothing at W + 10099 µs; at W + 10100 µs, the 0x04 alone then the 0x1C, and ACK_COMPLETED at that instant;
 *     the stop watched from there, the same 0x1C resent 1.5 s later;
 *   - failed (the transmission following the 0x04: E_BUS): the goto under way ABORTED when q is submitted (ACK_FAILED,
 *     E_ABORTED); at W + 10100 µs, ACK_FAILED, E_BUS; nothing watched, no 0x1C afterwards, and no more 0x1D (the
 *     setpoint withdrawn);
 *   - a goto submitted after q, before the 0x04 (the case of t_stop_goto_order): the 0x1C leaves, ACK_COMPLETED at
 *     W + 10100 µs; the 0x1D waits for the end of the stop, which does not come (neither ack nor rest): the 0x1C resent
 *     at W + 10100 µs + 1.5 s and + 3 s, watched from its departure; 4.5 s of waiting, more than the 3 s in which a
 *     goto that had left would be resent twice then STALLED, with no 0x1D, no resend, no STALLED, the goto COMMANDED;
 *     the 0x1C abandoned at W + 10100 µs + 4.5 s = W + 4 510 100 µs, the 0x1D leaves at the next 0x04, that of pair 271
 *     (270 × 16666 + 10100 = 4 509 920 µs, before; 271 × 16666 + 10100 = 4 526 586 µs), and no 0x1C after it;
 *   - a goto submitted after q, and the 0x1C failed: q ACK_FAILED, E_BUS, at W + 10100 µs, nothing to watch; the 0x1D
 *     leaves at the next pair, W + 16666 + 10100 µs, no 0x1C on the wire;
 *   - a goto submitted after q, and a 1C ack received during the hold (injected at W + 9500 µs: the late one of an
 *     earlier stop; the board cannot tell them apart): the stop confirmed, the goto leaves, its 0x1D behind the held
 *     0x1C (att_late, txn.c), at W + 16666 + 10100 µs; when the 0x1C leaves, the watch is not turned back on (q_sent):
 *     no 0x1C after the 0x1D. */
static void t_stop_held(void)
{
    uint32_t q, g;
    uint64_t w, ts = 0;
    size_t from;
    long i1d;
    uint8_t m06[sizeof g_ps.m06 + 2];
    printf("q between the 0x03 and the 0x04: its final ack at the departure of the held 0x1C, gone out or failed\n");

    ready_motor();                                  /* sent */
    M.jitter = true;
    w = next_vd();
    run_to(w + 9000);
    from = g_ps_n;
    q = cmd(CMD_FOCUS_STOP, 0);
    CHECK(acks_are(q, 1, ACK_ACCEPTED, E_OK) && g_ps_n == from, "gone out: q accepted, not finished, nothing sent");
    run_to(w + 10099);
    CHECK(acks_are(q, 1, ACK_ACCEPTED, E_OK) && g_ps_n == from, "gone out: at W + 10099 µs, still not finished, nothing sent");
    run_to(w + 10100);
    CHECK(g_ps_n == from + 2 && o4_alone(from) && o1c(from + 1) && t_of((long)from + 1) == w + 10100,
          "gone out: at W + 10100 µs, the 0x04 alone, then the 0x1C");
    CHECK(final_is(q, ACK_COMPLETED, E_OK, &ts) && ts == w + 10100, "gone out: ACK_COMPLETED at W + 10100 µs, at the departure of the 0x1C");
    run_for(1600 * MS);
    CHECK(count_sent(w + 10101, w + 10100 + 1500 * MS, 0x1C) == 0 &&
              count_sent(w + 10100 + 1500 * MS, w + 10100 + 1500 * MS + 1, 0x1C) == 1,
          "gone out: watched from its departure, the same 0x1C resent at W + 10100 µs + 1.5 s");

    ready_motor();                                  /* failed */
    M.jitter = true;
    g = cmd(CMD_FOCUS_GOTO, 20000);
    run_for(100 * MS);
    CHECK(status().motion_state == MOTION_MOVING, "failed: a goto in progress");
    w = next_vd();
    run_to(w + 9000);
    from = g_ps_n;
    q = cmd(CMD_FOCUS_STOP, 0);
    CHECK(final_is(g, ACK_FAILED, E_ABORTED, NULL) && status().motion_state == MOTION_ABORTED &&
              acks_are(q, 1, ACK_ACCEPTED, E_OK) && g_ps_n == from,
          "failed: the goto ABORTED at the submission of q (ACK_FAILED, E_ABORTED), q not finished, nothing sent");
    fail_next_04();
    run_to(w + 10100);
    CHECK(g_ps.fail_sends == 0 && g_ps_n == from + 1 && o4_alone(from) && final_is(q, ACK_FAILED, E_BUS, &ts) &&
              ts == w + 10100,
          "failed: at W + 10100 µs, the 0x04 alone on the wire, q ACK_FAILED, E_BUS");
    run_for(5000 * MS);
    CHECK(sent(from, 1, 0x1C) < 0 && targets_1d(from, NULL, 0) == 0 && status().session_state == SESSION_READY,
          "failed: nothing watched, no 0x1C afterwards; the setpoint withdrawn, no more 0x1D; READY");

    ready_motor();                                  /* a goto after q */
    M.jitter = true;
    w = next_vd();
    run_to(w + 9000);
    from = g_ps_n;
    q = cmd(CMD_FOCUS_STOP, 0);
    g = cmd(CMD_FOCUS_GOTO, 16623);
    run_to(w + 10100);
    CHECK(o1c(from + 1) && final_is(q, ACK_COMPLETED, E_OK, &ts) && ts == w + 10100 && acks_are(g, 1, ACK_ACCEPTED, E_OK),
          "a goto after q: the 0x1C gone out, q ACK_COMPLETED at W + 10100 µs, the goto in flight");
    run_to(w + 4510099);
    CHECK(count_sent(w + 10100, w + 10101, 0x1C) == 1 && count_sent(w + 1510100, w + 1510101, 0x1C) == 1 &&
              count_sent(w + 3010100, w + 3010101, 0x1C) == 1 && count_sent(w, w + 4510100, 0x1C) == 3,
          "a goto after q: the 0x1C at W + 10100 µs, resent 1.5 s and 3 s later, watched from its departure");
    CHECK(targets_1d(from, NULL, 0) == 0 && acks_are(g, 1, ACK_ACCEPTED, E_OK) &&
              status().motion_state == MOTION_COMMANDED,
          "a goto after q: 4.5 s without 0x1D, resend or STALLED; the goto COMMANDED, in flight");
    run_to(w + 4526586 + 1600 * MS);
    i1d = sent_1d(from);
    CHECK(i1d >= 0 && t_of(i1d) == w + 4526586 && targets_1d(from, NULL, 0) >= 1 && count_sent(w, ps_now(), 0x1C) == 3,
          "a goto after q: the 0x1C abandoned at W + 4 510 100 µs, the 0x1D at the next 0x04, W + 4 526 586 µs; no 0x1C"
          " after it");

    ready_motor();                                  /* a goto after q, the 0x1C failed */
    M.jitter = true;
    w = next_vd();
    run_to(w + 9000);
    from = g_ps_n;
    q = cmd(CMD_FOCUS_STOP, 0);
    g = cmd(CMD_FOCUS_GOTO, 16623);
    fail_next_04();
    run_to(w + 10100);
    CHECK(g_ps.fail_sends == 0 && o4_alone(from) && final_is(q, ACK_FAILED, E_BUS, &ts) && ts == w + 10100 &&
              acks_are(g, 1, ACK_ACCEPTED, E_OK),
          "0x1C failed: q ACK_FAILED, E_BUS, at W + 10100 µs, the goto in flight");
    run_for(1600 * MS);
    i1d = sent_1d(from);
    CHECK(i1d >= 0 && t_of(i1d) == w + 16666 + 10100 && sent(from, 1, 0x1C) < 0,
          "0x1C failed: nothing to watch, the 0x1D at the next pair, W + 26 766 µs; no 0x1C on the wire");

    ready_motor();                                  /* a goto after q, a 1C ack during the hold */
    M.jitter = true;
    w = next_vd();
    run_to(w + 9000);
    from = g_ps_n;
    q = cmd(CMD_FOCUS_STOP, 0);
    g = cmd(CMD_FOCUS_GOTO, 16623);
    memcpy(m06, g_ps.m06, g_ps.n06);
    m06[g_ps.n06] = 0x1C;
    m06[g_ps.n06 + 1] = 0x00;
    ps_frame(1, m06, g_ps.n06 + 2u, w + 9500);
    run_to(w + 10100);
    CHECK(o4_alone(from) && o1c(from + 1) && final_is(q, ACK_COMPLETED, E_OK, &ts) && ts == w + 10100,
          "1C ack during the hold: at W + 10100 µs, the 0x04 alone, then the 0x1C, q ACK_COMPLETED");
    run_for(1600 * MS);
    i1d = sent_1d(from);
    CHECK(i1d >= 0 && t_of(i1d) == w + 16666 + 10100 && count_sent(w, ps_now(), 0x1C) == 1,
          "1C ack during the hold: the 0x1D at the next pair, W + 26 766 µs; no 0x1C after it");
}

/* A goto submitted during the stop watch waits for its end; a second q, during that wait, stops it as it
 * stops any move: ACK_FAILED, E_ABORTED, ABORTED, and its 0x1D never leaves, not even once the stop is over. The
 * scripted motor stops at the 0x1C without acking it: the end of the stop is read at rest, in about 0.35 s
 * (t_stop_goto_order), and nothing is sent afterwards but the two 0x1C. */
static void t_stop_wait_q(void)
{
    uint32_t g1, g, q2;
    size_t from;
    printf("a second q while waiting for the end of the stop: the goto ABORTED, its 0x1D never sent\n");
    ready_motor();
    g1 = cmd(CMD_FOCUS_GOTO, 20000);
    run_for(100 * MS);
    CHECK(status().motion_state == MOTION_MOVING, "a goto toward 20000 in progress");
    from = g_ps_n;
    (void)cmd(CMD_FOCUS_STOP, 0);
    g = cmd(CMD_FOCUS_GOTO, 16623);
    run_for(100 * MS);
    CHECK(final_is(g1, ACK_FAILED, E_ABORTED, NULL) && acks_are(g, 1, ACK_ACCEPTED, E_OK) &&
              status().motion_state == MOTION_COMMANDED && targets_1d(from, NULL, 0) == 0,
          "q then a goto: the first ABORTED, the second COMMANDED, its 0x1D not sent");
    q2 = cmd(CMD_FOCUS_STOP, 0);
    CHECK(final_is(g, ACK_FAILED, E_ABORTED, NULL) && status().motion_state == MOTION_ABORTED,
          "the second q: the waiting goto ACK_FAILED, E_ABORTED, ABORTED");
    run_for(2000 * MS);
    CHECK(final_is(q2, ACK_COMPLETED, E_OK, NULL) && targets_1d(from, NULL, 0) == 0 &&
              count_sent(t_of((long)from), ps_now(), 0x1C) == 2 && status().motion_state == MOTION_ABORTED,
          "2 s later, the stop finished: no 0x1D, only the two 0x1C; ABORTED");
}

/* The board's transport (host_usb.c, served by the main.c loop) for a deferred reply: after each session step,
 * bsk_host_observe then bsk_host_later, until t_end. True: the reply in `r`, returned at instant `*t`; false, still
 * awaited at t_end. The acks go to HOST, not to ACKS. */
static bool later_by(uint64_t t_end, char *r, size_t cap, uint64_t *t)
{
    for (;;) {
        uint64_t n = ps_next(), ns = bsk_session_next();
        if (ns < n) n = ns;
        if (n > t_end) n = t_end;
        ps_run(n);
        bsk_session_step(n);
        bsk_host_observe();
        if (bsk_host_later(r, cap) != BSK_HOST_LATER) {
            *t = n;
            return true;
        }
        if (n >= t_end) return false;
    }
}

/* A line whose reply is deferred: BSK_HOST_LATER, nothing written. */
static bool host_later(const char *line, char *r, size_t cap) { return bsk_host_line(line, r, cap) == BSK_HOST_LATER && !r[0]; }

/* `q` through HOST, submitted between the 0x03 and the 0x04 of edge W (PROTOCOL.md, line q): the reply waits for the
 * held 0x1C to leave (BSK_HOST_LATER), and HOST passes no other line until then (bsk_host.h).
 *   - sent: `ok` at W + 10100 µs, the instant the scripted PHY sends the 0x1C, after the 0x04;
 *   - failed: `er link bus` at W + 10100 µs; `g`, the goto it stops: `aborted`;
 *   - the loop stopped before the 0x04: `er link aborted`, nothing sent, by a lens removal (D2 drops at W + 9500 µs), a
 *     `p0` submitted directly to the session (CMD_DETACH, at W + 9500 µs) and a loss (the stream stopped, its last 0x05
 *     and 0x06 at W + 9500 µs - 2 s - 1 µs: the loss found 2 s + 1 µs later, at W + 9500 µs);
 *   - the hold queue full (four q submitted to the session before it): `er busy` at once, nothing sent for it; the four
 *     ACK_COMPLETED at W + 10100 µs, their four 0x1C behind the 0x04. */
static void t_stop_held_host(void)
{
    char r[BSK_HOST_REPLY_MAX];
    uint32_t q4[4];
    uint64_t w, ts = 0, tr = 0;
    size_t from;
    bsk_cmd_t c;
    printf("q through HOST between the 0x03 and the 0x04: ok at the departure of the 0x1C, er link bus, er link aborted, er busy\n");

    ready_motor();                                  /* sent */
    bsk_host_init("2.0.0-dev", "poweron", ps_now);
    w = next_vd();
    run_to(w + 9000);
    from = g_ps_n;
    CHECK(host_later("q", r, sizeof r) && g_ps_n == from, "gone out: q -> BSK_HOST_LATER, nothing sent");
    CHECK(!later_by(w + 10099, r, sizeof r, &tr), "gone out: still awaited at W + 10099 µs");
    CHECK(later_by(w + 10100, r, sizeof r, &tr) && !strcmp(r, "ok") && tr == w + 10100 && o4_alone(from) && o1c(from + 1) &&
              t_of((long)from + 1) == w + 10100,
          "gone out: 'ok' at W + 10100 µs, the instant of the 0x1C sent behind the 0x04 ('%s')", r);

    ready_motor();                                  /* failed */
    M.jitter = true;
    bsk_host_init("2.0.0-dev", "poweron", ps_now);
    HOST("f20000", "ok");
    run_for(100 * MS);
    w = next_vd();
    run_to(w + 9000);
    from = g_ps_n;
    CHECK(host_later("q", r, sizeof r) && status().motion_state == MOTION_ABORTED, "failed: q -> BSK_HOST_LATER, the goto ABORTED");
    fail_next_04();
    CHECK(later_by(w + 10100, r, sizeof r, &tr) && !strcmp(r, "er link bus") && tr == w + 10100 && g_ps_n == from + 1 &&
              o4_alone(from),
          "failed: 'er link bus' at W + 10100 µs, the 0x04 alone on the wire ('%s')", r);
    HOST("g", "aborted");

    for (int k = 0; k < 3; k++) {                   /* the loop stopped before the 0x04 */
        static const char *const HOW[] = {"removal", "p0", "loss"};
        ready_motor();
        bsk_host_init("2.0.0-dev", "poweron", ps_now);
        if (k == 2) {
            g_ps.flow = false;
            run_for(20 * MS);                       /* the 0x05 and 0x06 of the last 0x04 received */
        }
        w = next_vd();
        while (w + 9500 <= ps_now() + 2000 * MS + 1) w += 16666;
        if (k == 2) {
            ps_frame(1, g_ps.m05, g_ps.n05, w + 9500 - 2000 * MS - 1);
            ps_frame(1, g_ps.m06, g_ps.n06, w + 9500 - 2000 * MS - 1);
        }
        run_to(w + 9000);
        CHECK(status().session_state == SESSION_READY, "%s: READY at W + 9000 µs", HOW[k]);
        from = g_ps_n;
        CHECK(host_later("q", r, sizeof r), "%s: q -> BSK_HOST_LATER", HOW[k]);
        if (k < 2) {
            CHECK(!later_by(w + 9500, r, sizeof r, &tr), "%s: still awaited at W + 9500 µs", HOW[k]);
            if (k == 0) {
                ps_presence(false);
            } else {                                /* submitted between two steps, read as after a step */
                c = (bsk_cmd_t){.seq = 0x7FFFFFF0u, .op = CMD_DETACH};
                bsk_session_command(&c);
                bsk_host_observe();
            }
        }
        if (k == 1) tr = bsk_host_later(r, sizeof r) != BSK_HOST_LATER ? ps_now() : 0;
        CHECK((k == 1 || later_by(w + 10100, r, sizeof r, &tr)) && !strcmp(r, "er link aborted") && tr == w + 9500 &&
                  status().session_state != SESSION_READY,
              "%s: 'er link aborted' at W + 9500 µs, the session left ('%s', %llu)", HOW[k], r,
              (unsigned long long)(tr - w));
        run_for(20 * MS);
        CHECK(sent(from, 1, 0x04) < 0 && sent(from, 1, 0x1C) < 0, "%s: neither the 0x04 nor the 0x1C went out", HOW[k]);
    }

    ready_motor();                                  /* the queue full */
    bsk_host_init("2.0.0-dev", "poweron", ps_now);
    w = next_vd();
    run_to(w + 9000);
    from = g_ps_n;
    for (int k = 0; k < 4; k++) q4[k] = cmd(CMD_FOCUS_STOP, 0);
    HOST("q", "er busy");
    CHECK(g_ps_n == from, "queue full: nothing sent");
    run_to(w + 10100);
    CHECK(g_ps_n == from + 5 && o4_alone(from) && o1c(from + 1) && o1c(from + 4), "queue full: the 0x04, then four 0x1C");
    for (int k = 0; k < 4; k++)
        CHECK(final_is(q4[k], ACK_COMPLETED, E_OK, &ts) && ts == w + 10100, "queue full: q %d held, ACK_COMPLETED at W + 10100 µs", k);
}

/* The init's 0x10 is a homing (init.c, S_Q10; its reply arrives only at the end of the move): q is refused there as in
 * HOMING, E_BUSY, `er busy home`, nothing sent, and startup continues to READY. Elsewhere in IDENTIFYING (the 0x01 in
 * flight; the 0x10 left unanswered for 8 s, the first 0x05 awaited, no stream) and in OFF after D2 drops during that
 * 0x10: `ok`, nothing sent. The 135 of the traces answers the 0x10 in 700 ms (lens_135). */
static void t_stop_init_home(void)
{
    char r[BSK_HOST_REPLY_MAX];
    size_t from;
    uint32_t q;
    uint64_t t10;
    printf("q during the init 0x10: E_BUSY, 'er busy home', nothing sent; elsewhere in IDENTIFYING, ok\n");
    boot();
    bsk_host_init("2.0.0-dev", "poweron", ps_now);
    lens_135();
    g_ps.flow = true;
    ps_presence(true);
    while (status().session_state != SESSION_IDENTIFYING && ps_now() < T0 + 5000 * MS) run_for(1 * MS);
    from = g_ps_n;
    q = cmd(CMD_FOCUS_STOP, 0);
    CHECK(status().session_state == SESSION_IDENTIFYING && sent(0, 2, 0x10) < 0 && final_is(q, ACK_COMPLETED, E_OK, NULL) &&
              g_ps_n == from,
          "IDENTIFYING, the 0x01 in flight: q accepted, finished, nothing sent");
    while (sent(0, 2, 0x10) < 0 && ps_now() < T0 + 5000 * MS) run_for(1 * MS);
    t10 = t_of(sent(0, 2, 0x10));
    run_for(100 * MS);
    from = g_ps_n;
    q = cmd(CMD_FOCUS_STOP, 0);
    CHECK(status().session_state == SESSION_IDENTIFYING && n_acks > 0 && ACKS[n_acks - 1].a.seq == q &&
              ACKS[n_acks - 1].a.result == ACK_REJECTED && ACKS[n_acks - 1].a.reason == E_BUSY && g_ps_n == from,
          "the init 0x10 in flight, 100 ms: q refused, E_BUSY, nothing sent");
    HOST("q", "er busy home");
    CHECK(g_ps_n == from, "'er busy home', nothing sent");
    run_for(3000 * MS);
    CHECK(status().session_state == SESSION_READY && count_sent(t10, ps_now(), 0x1C) == 0,
          "the homing is not interrupted: READY, no 0x1C");

    boot();                                         /* the 0x10 unanswered, no stream: IDENTIFYING, the 0x05 awaited */
    bsk_host_init("2.0.0-dev", "poweron", ps_now);
    lens_135();
    g_ps.skip[0x10] = 1;
    ps_presence(true);
    while (sent(0, 2, 0x10) < 0 && ps_now() < T0 + 5000 * MS) run_for(1 * MS);
    run_for(8000 * MS + 10 * MS);
    from = g_ps_n;
    HOST("q", "ok");
    CHECK(status().session_state == SESSION_IDENTIFYING && g_ps_n == from,
          "the 0x10 expired at 8 s, the first 0x05 expected: IDENTIFYING, q -> ok, nothing sent");

    boot();                                         /* D2 drops during the init's 0x10: OFF */
    bsk_host_init("2.0.0-dev", "poweron", ps_now);
    lens_135();
    g_ps.flow = true;
    ps_presence(true);
    while (sent(0, 2, 0x10) < 0 && ps_now() < T0 + 5000 * MS) run_for(1 * MS);
    run_for(100 * MS);
    ps_presence(false);
    run_for(10 * MS);
    from = g_ps_n;
    HOST("q", "ok");
    CHECK(status().session_state == SESSION_OFF && g_ps_n == from, "D2 dropped during the init 0x10: OFF, q -> ok, nothing sent");
}

/* The unconfirmed stop of a tracked move (stop_unconfirmed, counted when the 0x1C is abandoned, 4.5 s after the first
 * send: three 1.5 s windows): after q stopping a goto, and after STALLED of a goto; not after q with no goto in flight,
 * nor after STALLED of the return to mark (neither is tracked). A second q during the stop watch of a goto stays that
 * goto's. The unstable motor (jitter) never comes to rest and does not ack the 0x1C. */
static void t_stop_unconfirmed(void)
{
    uint64_t tq, ts;
    uint32_t g;
    size_t m0;
    printf("unconfirmed stop: counted after q or STALLED of a tracked move, at 4.5 s; not without one\n");
    ready_motor();                                  /* q stops a goto */
    M.jitter = true;
    (void)cmd(CMD_FOCUS_GOTO, 16623);
    run_for(100 * MS);
    tq = ps_now();
    (void)cmd(CMD_FOCUS_STOP, 0);
    run_to(tq + 4500 * MS - 1);
    CHECK(status().stop_unconfirmed == 0, "q, 4.5 s minus 1 µs: nothing");
    run_to(tq + 4500 * MS);
    CHECK(status().stop_unconfirmed == 1, "q, the third 0x1C without ack or standstill: counted at 4.5 s (%u)",
          status().stop_unconfirmed);
    run_for(5000 * MS);
    CHECK(status().stop_unconfirmed == 1 && count_sent(tq + 4500 * MS, ps_now(), 0x1C) == 0, "once, no more 0x1C");

    ready_motor();                                  /* STALLED of a goto */
    M.jitter = true;
    m0 = n_mchg;
    g = cmd(CMD_FOCUS_GOTO, 16623);
    run_for(16000 * MS);
    CHECK(final_is(g, ACK_FAILED, E_STALL, &ts) && mv_entered(MOTION_STALLED, m0) == ts, "STALLED");
    CHECK(status().stop_unconfirmed == 1 && count_sent(ts, ps_now(), 0x1C) == 3, "STALLED, its 0x1C three times, abandoned: counted");

    ready_motor();                                  /* q with no goto in flight */
    M.jitter = true;
    (void)cmd(CMD_FOCUS_STOP, 0);
    run_for(6000 * MS);
    CHECK(status().stop_unconfirmed == 0, "q in READY without a goto in flight, abandoned: not counted (%u)", status().stop_unconfirmed);

    ready_motor();                                  /* q stops a goto, then a second q 1 s later */
    M.jitter = true;
    (void)cmd(CMD_FOCUS_GOTO, 16623);
    run_for(100 * MS);
    (void)cmd(CMD_FOCUS_STOP, 0);
    run_for(1000 * MS);
    tq = ps_now();
    (void)cmd(CMD_FOCUS_STOP, 0);
    run_to(tq + 4500 * MS);
    CHECK(status().stop_unconfirmed == 1, "a second q during the watch: the stop of the goto, counted (%u)",
          status().stop_unconfirmed);

    restore_script(KEY135, 20000 | 1u << 16, NULL, 0);   /* STALLED of the return to mark */
    until_0a();
    M.jitter = true;
    run_for(20000 * MS);
    jdrain();
    CHECK(mv_entered(MOTION_STALLED, 0) != 0 && status().session_state == SESSION_READY && n_acks == 0,
          "the return, unstable: STALLED, READY, no ack");
    CHECK(status().stop_unconfirmed == 0 && count_sent(mv_entered(MOTION_STALLED, 0), ps_now(), 0x1C) == 3,
          "its 0x1C three times, abandoned: not counted (%u)", status().stop_unconfirmed);
    bsk_journal_set(false, false);
}

/* ─────────────────────────── the resumption: the resume position ─────────────────────────── */

/* The loss in READY: the stream stopped, RECOVERING 2 s after its last frame; `during`, if any, changes what the lens
 * will return (NULL: nothing); then the resumption, the stream back at the new init's 0x0A (flow_on_0a, lens_135),
 * LOG ON from that 0x0A (the first second of a startup is full: until_0a), 5 s afterwards. Returns the scripted PHY's
 * journal entry where the resumption begins. */
static size_t resume_after_loss(void (*during)(void))
{
    size_t from;
    uint64_t t0 = ps_now();
    bsk_journal_init(ps_now);
    g_ps.flow = false;
    while (status().session_state != SESSION_RECOVERING && ps_now() < t0 + 5000 * MS) run_for(1 * MS);
    from = g_ps_n;
    if (during) during();
    while (sent(from, 2, 0x0A) < 0 && ps_now() < t0 + 15000 * MS) run_for(1 * MS);
    bsk_journal_set(true, false);
    jdrain();
    run_for(5000 * MS);
    jdrain();
    bsk_journal_set(false, false);
    return from;
}

/* The 0x06 returned again, by the scripted motor: after stop_stream(0x06). */
static void back_06(void) { g_ps.on_send = motor; }

static void unfreeze(void) { M.frozen = false; }

/* A loss in READY, nothing in flight: the last position read, set by the ring (the scripted motor publishes 18000
 * without a 0x1D), is the resumption's target, not the mark 20000 increasing. Expected, by hand: the arrival direction,
 * increasing (14623 then 18000); the scripted motor does not move during the init: already on the position, the last
 * direction unknown in the new session, the backlash taken up by overshooting (X = 200, the 135): 17800 then 18000. In
 * the loss, the 0x05 stops first (2 ms after its 0x04, before the 0x06): its emptied key does not erase the position.
 * Then the 0x06 stopped alone before the loss: its forgotten position (0, lens_rx_stale) is not a position read, the
 * resumption still targets 18000. */
static void t_resume_ring(void)
{
    printf("resume: the last position read (the ring) targeted after a loss, not the mark; a stopped 0x06 does not count there\n");
    for (int k = 0; k < 2; k++) {
        uint16_t t[4] = {0};
        size_t from, n;
        const char *what = k ? "the 0x06 stopped before the loss" : "the loss";
        ready_motor();
        store_sim_poke(KEY135, 20000 | 1u << 16);   /* read back at the next startup */
        M.pos = 18000;
        run_for(100 * MS);
        CHECK(status().session_state == SESSION_READY && status().focus_position == 18000, "%s: READY, the ring at 18000", what);
        if (k) {
            stop_stream(0x06);
            run_for(2100 * MS);
            CHECK(status().session_state == SESSION_READY && !(status().capabilities & CAP_LIMITS_REPORTED) &&
                      status().focus_position == 0,
                  "%s: READY, the position unknown", what);
        }
        from = resume_after_loss(k ? back_06 : NULL);
        n = targets_1d(from, t, 4);
        CHECK(n == 2 && t[0] == 17800 && t[1] == 18000, "%s: 17800 then 18000 (%zu: %u, %u)", what, n, t[0], t[1]);
        CHECK(status().session_state == SESSION_READY && status().focus_position == 18000 && status().mark_valid &&
                  status().mark_position == 20000,
              "%s: READY at 18000, the mark 20000 read back, not targeted (%ld)", what, (long)status().focus_position);
        CHECK(jcount(" pos=18000 dir=inc x=200 path=overshoot via=17800") == 1 && jcount(" mark=") == 0 &&
                  jcount(" end=arrived") == 1,
              "%s: '* restore <t> pos=18000 dir=inc x=200 path=overshoot via=17800', then 'end=arrived' (%zu)", what, n_jl);
    }
}

/* A loss during a relative move: from 18000 (the ring), m-1000, the computed target 17000, the scripted motor frozen
 * and the stream stopped at once: the loss before arrival (2 s, before the 3 s STALLED), the move ACK_FAILED E_LOST.
 * The motor freed during the resumption, still at 18000: the resumption targets 17000, decreasing (from 18000 toward
 * 17000, the move's direction, not the ring's): from the right side, a single goto. The absolute goto in flight:
 * t_power_loss_restore of test_session135.c. */
static void t_resume_move(void)
{
    uint16_t t[4] = {0};
    size_t from, n;
    uint32_t q;
    printf("resume: the target of a relative move in flight, lost before arrival\n");
    ready_motor();
    M.pos = 18000;
    run_for(100 * MS);
    M.frozen = true;
    q = cmd(CMD_FOCUS_MOVE, -1000);
    from = resume_after_loss(unfreeze);
    CHECK(final_is(q, ACK_FAILED, E_LOST, NULL), "m-1000: ACK_FAILED, E_LOST");
    n = targets_1d(from, t, 4);
    CHECK(n == 1 && t[0] == 17000 && status().session_state == SESSION_READY && status().focus_position == 17000,
          "one 0x1D, 17000; READY at 17000 (%zu: %u, position %ld)", n, t[0], (long)status().focus_position);
    CHECK(jcount(" pos=17000 dir=dec x=200 path=direct") == 1, "'* restore <t> pos=17000 dir=dec x=200 path=direct' (%zu)", n_jl);
}

static void to_f051(void)
{
    ps_answer(0x07, TAMRON07, sizeof TAMRON07, 5 * MS);
    store_sim_poke("010334c1bf087", 15000);
}

static void to_100mm(void)
{
    g_ps.m05[27] = 1000 & 0xFF;                    /* the nominal focal length, offsets 26-27: 1000 tenths */
    g_ps.m05[28] = 1000 >> 8;
    store_sim_poke("01030800bf064", 15000);
}

static void narrow(void) { set_limits(14000, 17000); }

/* A loss, then another lens or another nominal focal length at the next startup: the resume position is that of the
 * lost session's key (KEY135, 18000); the resumption follows the new key's mark, like a startup. The F051 (TAMRON07,
 * its key 010334c1bf087), the mark 15000 without direction stored under it: decreasing, from 18000 above, a single
 * goto; X = (30733 - 13878) / 100 = 168. The 100 mm focal length (the key 01030800bf064: 0x064), the same mark under
 * it; X = 200, the 135. Then the resumption's key, but 0x06 limits read different at the resumption (14000 / 17000,
 * applied 14005 / 16995; by design): 18000 outside them, no return, and not the mark either (15000 increasing, within
 * the limits): `skip=limit pos=18000`. */
static void t_resume_other(void)
{
    static const struct {
        void (*during)(void);
        uint32_t mark135;
        const char *what, *line;
        int32_t at;
    } C[] = {
        {to_f051, 20000 | 1u << 16, "another lens", " mark=15000 dir=unknown x=168 path=direct", 15000},
        {to_100mm, 20000 | 1u << 16, "another focal length", " mark=15000 dir=unknown x=200 path=direct", 15000},
        {narrow, 15000 | 1u << 16, "other limits", " skip=limit pos=18000", 18000},
    };
    printf("resume: another lens, another focal length: the mark of the new key; the position outside the limits: nothing\n");
    for (size_t k = 0; k < sizeof C / sizeof C[0]; k++) {
        uint16_t t[4] = {0};
        size_t from, n;
        ready_motor();
        store_sim_poke(KEY135, C[k].mark135);
        M.pos = 18000;
        run_for(100 * MS);
        from = resume_after_loss(C[k].during);
        n = targets_1d(from, t, 4);
        CHECK(C[k].at == 18000 ? n == 0 : n == 1 && t[0] == 15000, "%s: %zu 0x1D (%u)", C[k].what, n, t[0]);
        CHECK(status().session_state == SESSION_READY && status().focus_position == C[k].at,
              "%s: READY at %ld (%ld)", C[k].what, (long)C[k].at, (long)status().focus_position);
        CHECK(jcount(C[k].line) == 1 && jcount(" pos=") == (C[k].at == 18000 ? 1u : 0u), "%s: '* restore <t>%s' (%zu)",
              C[k].what, C[k].line, n_jl);
    }
}

/* A startup that is not a resumption goes to the mark, whatever the previous position: the lens removed then put back
 * (D2, to_off), `b` (CMD_ATTACH) in READY. The resume position 18000 (the ring), the mark 20000 increasing: from 18000
 * below, a single goto. The board's power-on: t_resume_reboot. */
static void t_resume_cold(void)
{
    printf("resume: D2 dropped, `b`: the mark, not the last position\n");
    for (int k = 0; k < 2; k++) {
        uint16_t t[4] = {0};
        size_t from, n;
        const char *what = k ? "CMD_ATTACH" : "D2 dropped then back";
        ready_motor();
        store_sim_poke(KEY135, 20000 | 1u << 16);
        M.pos = 18000;
        run_for(100 * MS);
        from = g_ps_n;
        if (k) {
            (void)cmd(CMD_ATTACH, 0);
        } else {
            ps_presence(false);
            run_for(500 * MS);
            ps_presence(true);
        }
        run_for(5000 * MS);
        n = targets_1d(from, t, 4);
        CHECK(n == 1 && t[0] == 20000 && status().session_state == SESSION_READY && status().focus_position == 20000,
              "%s: one 0x1D, 20000; READY on the mark (%zu: %u)", what, n, t[0]);
    }
}

/* The resume position memory given by the test (p->keep), kept across bsk_session_init like the board's RTC memory
 * (main/main.c); 32-bit FNV-1a per its definition (h = 2166136261, then h = (h ^ byte) * 16777619 for each byte), over
 * the key (its 16 bytes), the position (low byte first) and the direction: the sum restore.c sets, computed here
 * without it. */
static bsk_session_keep_t K;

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

/* A board startup (warm: by watchdog or panic; false: power-on): the scripted PHY and the SESSION anew, K kept; the
 * scripted motor and the stored marks (the NVS) remain. The journal off: a direction outside bsk_approach_t read back
 * by mistake is not formatted (the mutant shows it by the path). */
static void board_start(bool warm)
{
    ps_init(T0);
    bsk_session_params_default(&P);
    P.keep = &K;
    P.warm = warm;
    bsk_journal_set(false, false);
    bsk_session_init(&P);
    n_chg = 0;
    n_mchg = 0;
    n_acks = 0;
    last_state = SESSION_OFF;
    last_mv = MOTION_IDLE;
    lens_135();
    g_ps.on_send = motor;
    g_ps.flow = true;
}

/* D2 present, 5 s: READY, `nt` 0x1D sent since the board's startup, `a` then `b`, the position published on the
 * last one. */
static bool board_runs_to(uint16_t a, uint16_t b, size_t nt)
{
    uint16_t t[4] = {0};
    size_t n;
    ps_presence(true);
    run_for(5000 * MS);
    n = targets_1d(0, t, 4);
    return status().session_state == SESSION_READY && n == nt && t[0] == a && (nt < 2 || t[1] == b) &&
           (nt == 0 || status().focus_position == (nt < 2 ? a : b));
}

/* The board's reboot. Power-on, K full of what the RAM holds (0xA5): erased without being read; READY at
 * 14623, nothing to target. The ring at 18000: K held (KEY135, 18000, increasing, its sum). A reboot by watchdog or
 * panic (warm): the resumption targets 18000, not the mark 20000 (17800 then 18000, like t_resume_ring). A power-on
 * with K as is: K erased without being read, the mark (from 18000 below, 20000). Then warm, K damaged: its position
 * changed without its sum (an interrupted write); then K passing its sum with a direction outside bsk_approach_t (3):
 * neither is read back, the mark, on which the motor already is (the last direction unknown: 19800 then 20000). */
static void t_resume_reboot(void)
{
    static const bsk_session_keep_t ZERO;
    bsk_session_keep_t kept;
    printf("resume: after a watchdog or panic restart, the position kept; at power-on, never read\n");
    memset(&K, 0xA5, sizeof K);
    store_sim_reset();
    memset(&M, 0, sizeof M);
    M.pos = 14623;
    board_start(false);
    CHECK(!memcmp(&K, &ZERO, sizeof K), "power-on: K cleared at bsk_session_init");
    CHECK(board_runs_to(0, 0, 0) && status().focus_position == 14623, "READY at 14623, without motion");
    store_sim_poke(KEY135, 20000 | 1u << 16);
    M.pos = 18000;
    run_for(100 * MS);
    CHECK(!strcmp(K.key, KEY135) && K.pos == 18000 && K.dir == BSK_APPROACH_INCREASING && K.sum == fnv(&K),
          "K held: " KEY135 ", 18000, increasing, its checksum (%s, %u, %u)", K.key, K.pos, K.dir);
    kept = K;

    board_start(true);
    CHECK(!memcmp(&K, &kept, sizeof K), "warm: K read back as is");
    CHECK(board_runs_to(17800, 18000, 2), "watchdog or panic restart: 17800 then 18000, READY at 18000");

    K = kept;
    board_start(false);
    CHECK(!memcmp(&K, &ZERO, sizeof K), "power-on, K as is: cleared without being read");
    CHECK(board_runs_to(20000, 0, 1), "the mark: a goto, 20000");

    K = kept;
    K.pos = 18001;
    board_start(true);
    CHECK(!memcmp(&K, &ZERO, sizeof K) && board_runs_to(19800, 20000, 2),
          "warm, the position changed without its checksum: cleared, the mark (19800 then 20000)");

    K = kept;
    K.dir = 3;
    K.sum = fnv(&K);
    board_start(true);
    CHECK(!memcmp(&K, &ZERO, sizeof K) && board_runs_to(19800, 20000, 2),
          "warm, its checksum right and an invalid direction (3): cleared, the mark (19800 then 20000)");
}

/* A loss during the return toward the resume position (not the mark): after a loss in READY, then after a warm reboot
 * (K given, read back). The ring at 18000 (K: KEY135, 18000, increasing), the mark 20000 increasing; the scripted motor
 * frozen: the return targets 18000, already on it, the last direction unknown in the new session, by overshooting
 * (X = 200, the 135): 17800, which does not leave (STALLED at 3 s). 100 ms after entering RESTORING, both streams
 * stopped (g_ps.flow): a loss during the return is a counted failure (PROTOCOL.md § 7): RECOVERING 2 s after the last
 * 0x06 (3 ms after its 0x04, plus 1 µs, like t_loss), `* restore … end=recovering`. The resume position is written only
 * in READY (restore.c, header): K unchanged during the resumption. The motor freed, the resumption targets the same
 * target, 18000, not the mark: 17800 then 18000, READY at 18000, the mark read back, not targeted. A single stream
 * stopped in RESTORING is not a loss: t_one_stream_restoring. */
static void t_resume_restoring_loss(void)
{
    printf("resume: a loss during the return toward the last position, the same target aimed at afterwards, not the mark\n");
    for (int k = 0; k < 2; k++) {
        const char *what = k ? "warm restart" : "loss in READY";
        bsk_session_keep_t kept;
        uint16_t t[4] = {0};
        uint64_t tc, tl = 0, tr;
        size_t ir, from, n;
        if (k) {
            memset(&K, 0, sizeof K);
            memcpy(K.key, KEY135, strlen(KEY135));
            K.pos = 18000;
            K.dir = BSK_APPROACH_INCREASING;
            K.sum = fnv(&K);
            store_sim_reset();
            store_sim_poke(KEY135, 20000 | 1u << 16);
            memset(&M, 0, sizeof M);
            M.pos = 18000;
            M.frozen = true;
            board_start(true);
            bsk_journal_init(ps_now);
            ps_presence(true);
        } else {
            ready_motor();
            store_sim_poke(KEY135, 20000 | 1u << 16);
            M.pos = 18000;
            run_for(100 * MS);
            CHECK(status().session_state == SESSION_READY && status().focus_position == 18000, "%s: READY, the ring at 18000",
                  what);
            bsk_journal_init(ps_now);
            M.frozen = true;
            g_ps.flow = false;
            tc = ps_now();
            while (status().session_state != SESSION_RECOVERING && ps_now() < tc + 5000 * MS) run_for(1 * MS);
        }
        kept = K;
        from = g_ps_n;
        while (sent(from, 2, 0x0A) < 0 && ps_now() < T0 + 20000 * MS) run_for(1 * MS);
        bsk_journal_set(true, false);
        jdrain();
        while (status().session_state != SESSION_RESTORING && ps_now() < T0 + 20000 * MS) run_for(1 * MS);
        for (ir = 0; ir < n_chg && !(chg[ir].state == SESSION_RESTORING && chg[ir].t >= t_of((long)from)); ir++) {}
        run_for(100 * MS);
        n = targets_1d(from, t, 4);
        CHECK(status().session_state == SESSION_RESTORING && n >= 1 && t[0] == 17800,
              "%s: RESTORING toward 18000 via 17800, the motor frozen (%u, %zu: %u)", what, status().session_state, n, t[0]);
        g_ps.flow = false;
        tc = ps_now();
        for (size_t j = 0; j < g_ps_n; j++)
            if (g_ps_log[j].kind == PS_SEND && g_ps_log[j].frame.msg[0] == 0x04) tl = g_ps_log[j].t + 3 * MS;   /* 0x06 */
        while (status().session_state != SESSION_RECOVERING && ps_now() < tc + 5000 * MS) run_for(1 * MS);
        jdrain();
        tr = entered(SESSION_RECOVERING, ir);
        CHECK(tr == tl + 2000 * MS + 1 && mv_entered(MOTION_STALLED, 0) == 0,
              "%s: both streams stopped in RESTORING, RECOVERING 2 s after the last 0x06, before the STALLED (gap %lld µs)",
              what, (long long)(tr - tl));
        CHECK(jcount(" pos=18000 dir=inc x=200 path=overshoot via=17800") == 1 && jcount(" mark=") == 0 &&
                  jcount(" end=recovering") == 1,
              "%s: '* restore <t> pos=18000 dir=inc x=200 path=overshoot via=17800', then 'end=recovering' (%zu)", what,
              n_jl);
        CHECK(!memcmp(&K, &kept, sizeof K), "%s: the resume position as is during the resume", what);
        M.frozen = false;
        from = g_ps_n;
        while (sent(from, 2, 0x0A) < 0 && ps_now() < tr + 15000 * MS) run_for(1 * MS);
        bsk_journal_set(true, false);
        jdrain();
        run_for(5000 * MS);
        jdrain();
        bsk_journal_set(false, false);
        n = targets_1d(from, t, 4);
        CHECK(n == 2 && t[0] == 17800 && t[1] == 18000, "%s, then the resume: 17800 then 18000 (%zu: %u, %u)", what, n, t[0],
              t[1]);
        CHECK(status().session_state == SESSION_READY && status().focus_position == 18000 && status().mark_valid &&
                  status().mark_position == 20000,
              "%s, then the resume: READY at 18000, the mark 20000 read back, not targeted (%ld)", what,
              (long)status().focus_position);
        CHECK(jcount(" pos=18000 dir=inc x=200 path=overshoot via=17800") == 1 && jcount(" mark=") == 0 &&
                  jcount(" end=arrived") == 1,
              "%s, then the resume: '* restore <t> pos=18000 … via=17800', then 'end=arrived' (%zu)", what, n_jl);
    }
}

/* ─────────────────────────── CMD_LENS_CUSTOM ─────────────────────────── */

/* The 135's reply on channel 0x40: 19 bytes, the echo of MainCmd and SubCmd, then 16 data bytes (samyang.md § 6.1;
 * 'P' FA: § 6.3, the configuration at data byte 7). Test data, all different, to see that they are returned as is and
 * in order. */
static const uint8_t RPFA[19] = {0x40, 'P', 0xFA, 1, 2, 3, 4, 5, 6, 7, 0x21, 9, 10, 11, 12, 13, 14, 15, 16};
static const uint8_t RP38[19] = {0x40, 'P', 0x38};

/* The 0x40 frame sent since journal entry `from`: the only one, class 2, its 19 bytes, `0x40 'P' sub d` then zeros
 * (written by hand). */
static bool custom_sent(size_t from, uint8_t sub, uint8_t d)
{
    uint8_t want[19] = {0x40, 'P', sub, d};
    long i = sent(from, 2, 0x40);
    return i >= 0 && sent((size_t)i + 1, 2, 0x40) < 0 && sent(from, 1, 0x40) < 0 && g_ps_log[i].frame.len == 19 &&
           !memcmp(g_ps_log[i].frame.msg, want, 19);
}

/* The 135 of the traces in READY, answering `r` to the 0x40 after 60 ms (the 135's reply leaves at least 50 ms later,
 * 7_Docs/E-Mount/samyang.md § 6.1). */
static void ready135_custom(const uint8_t *r)
{
    boot();
    lens_135();
    ps_answer(0x40, r, 19, 60 * MS);
    ps_presence(true);
    run_for(4000 * MS);
}

/* ─────────────────────────── the stored mark ─────────────────────────── */

/* The session at rest at 16000 with the mark 14623 stored under KEY135 (js, stored within the call), HOST and the
 * journal ready, under LOG ON, the journal drained. */
static void mark_bench(char *r, size_t cap)
{
    uint32_t v = 0;
    ready_motor();
    bsk_host_init("2.0.0-dev", "poweron", ps_now);
    bsk_journal_init(ps_now);
    bsk_journal_set(true, false);
    CHECK(host_is("js", "ok", r, cap) && store_sim_peek(KEY135, &v) && v == 14623, "the mark 14623 stored (0x%X)", v);
    (void)cmd(CMD_FOCUS_GOTO, 16000);
    run_for(2000 * MS);
    CHECK(status().motion_state == MOTION_ARRIVED && status().focus_position == 16000 && status().mark_sets == 1,
          "at rest at 16000, one set counted");
    jdrain();
}

/* `js`, `jx`, CMD_SET_MARK and the long press, the write held by the store (`hold`, like the board's task): no `ok` nor
 * final ack before its result; during the wait, what the session publishes (j, the snapshot's mark) is the mark stored
 * before, or nothing after a stored clear, and the gestures counted for the LED do not move; nothing in the
 * journal. The result collected: `ok`, ACK_COMPLETED, or `* btn … result=ok`, the new mark published, the gesture
 * counted once, `* mark … set` or `clear`. */
static void t_mark_stored(void)
{
    char r[BSK_HOST_REPLY_MAX];
    uint64_t t;
    uint32_t v = 0, q;
    bsk_status_t s;
    printf("mark: js, jx, CMD_SET_MARK and the long press finished when the write is stored; before, the previous mark, nothing counted\n");
    mark_bench(r, sizeof r);
    g_store_sim.hold = true;
    CHECK(host_later("js", r, sizeof r), "js, the write held: the reply waits");
    CHECK(!later_by(ps_now() + 1000 * MS, r, sizeof r, &t), "1 s held: still no reply");
    s = status();
    CHECK(s.mark_valid && s.mark_position == 14623 && s.mark_sets == 1 && s.mark_clears == 0,
          "js pending: the previously stored mark, 14623, nothing counted (%d %ld, %u)", s.mark_valid, (long)s.mark_position,
          s.mark_sets);
    jdrain();
    CHECK(n_jl == 0, "js pending: nothing in the log (%zu: '%s')", n_jl, n_jl ? JL[0] : "");
    store_sim_flush();
    CHECK(later_by(ps_now() + 100 * MS, r, sizeof r, &t) && !strcmp(r, "ok"), "js stored: ok ('%s')", r);
    s = status();
    CHECK(s.mark_valid && s.mark_position == 16000 && s.mark_sets == 2 && store_sim_peek(KEY135, &v) && v == (16000u | 1u << 16),
          "js stored: the mark 16000, one more set (%ld, %u, 0x%X)", (long)s.mark_position, s.mark_sets, v);
    HOST("j", "16000");
    jdrain();
    CHECK(n_jl == 1 && strstr(JL[0], " set key=" KEY135 " pos=16000 dir=inc"), "* mark <t> set key=… pos=16000 dir=inc, "
          "once (%zu)", n_jl);

    CHECK(host_later("jx", r, sizeof r), "jx, the write held: the reply waits");
    CHECK(!later_by(ps_now() + 500 * MS, r, sizeof r, &t), "500 ms held: still no reply");
    s = status();
    CHECK(s.mark_valid && s.mark_position == 16000 && s.mark_clears == 0, "jx pending: the mark stored, 16000, nothing "
          "counted (%u)", s.mark_clears);
    store_sim_flush();
    CHECK(later_by(ps_now() + 100 * MS, r, sizeof r, &t) && !strcmp(r, "ok"), "jx stored: ok ('%s')", r);
    s = status();
    CHECK(!s.mark_valid && s.mark_sets == 2 && s.mark_clears == 1 && !store_sim_peek(KEY135, &v), "jx stored: no more "
          "mark, one clear (%u)", s.mark_clears);
    HOST("j", "-");
    jdrain();
    CHECK(n_jl == 1 && strstr(JL[0], " clear key=" KEY135), "* mark <t> clear key=…, once (%zu)", n_jl);

    q = cmd(CMD_SET_MARK, 17000);
    CHECK(acks_are(q, 1, ACK_ACCEPTED, E_OK), "CMD_SET_MARK 17000 held: accepted, in flight");
    run_for(500 * MS);
    HOST("j", "-");
    CHECK(acks_are(q, 1, ACK_ACCEPTED, E_OK) && status().mark_sets == 2, "500 ms held: neither final ack nor counted set");
    store_sim_flush();
    run_for(20 * MS);
    CHECK(final_is(q, ACK_COMPLETED, E_OK, NULL) && status().mark_sets == 3, "stored: ACK_COMPLETED, one more set");
    HOST("j", "17000");

    q = cmd(CMD_SET_MARK, 15000);                   /* the key left during the write: 134 mm */
    focal(1340);
    store_sim_flush();
    run_for(20 * MS);
    CHECK(final_is(q, ACK_COMPLETED, E_OK, NULL) && status().mark_sets == 4, "stored with the key left: ACK_COMPLETED, counted");
    store_sim_flush();
    run_for(20 * MS);
    HOST("j", "-");                                 /* 134 mm: nothing stored there */
    focal(1350);
    store_sim_flush();
    run_for(20 * MS);
    HOST("j", "15000");                             /* 135 mm, read back: what is stored there */

    jdrain();
    press_for(1500);
    jdrain();
    s = status();
    CHECK(!jcount("* btn ") && !jcount("* mark ") && s.mark_position == 15000 && s.mark_sets == 4, "the long press held: "
          "neither * btn nor * mark, the previous mark, 15000, nothing counted (%s, %ld, %u)", n_jl ? JL[n_jl - 1] : "-",
          (long)s.mark_position, s.mark_sets);
    store_sim_flush();
    run_for(20 * MS);
    jdrain();
    s = status();
    CHECK(jcount(" press=long result=ok") == 1 && jcount(" set key=" KEY135 " pos=16000") == 1 && s.mark_position == 16000 &&
              s.mark_sets == 5,
          "the long press stored: * btn … press=long result=ok, the mark 16000, one more set (%zu, %u)", n_jl, s.mark_sets);
    g_store_sim.hold = false;
    bsk_journal_set(false, false);
}

/* The failed write (`fail`), returned within the call or held: `js`, `jx` answer `er store`, CMD_SET_MARK ACK_FAILED
 * E_STORE, the long press `* btn … result=er why=store`; never `ok`. `j` returns the mark stored before;
 * `* mark … store=er` in the journal, no `set` nor `clear`; nothing counted. */
static void t_mark_store_fail(void)
{
    char r[BSK_HOST_REPLY_MAX];
    uint64_t t;
    uint32_t q;
    bsk_status_t s;
    printf("mark: the failed write, er store, the previous mark read back, store=er, nothing counted\n");
    mark_bench(r, sizeof r);
    g_store_sim.fail = true;
    HOST("js", "er store");
    HOST("j", "14623");
    HOST("jx", "er store");
    HOST("j", "14623");
    q = cmd(CMD_SET_MARK, 17000);
    CHECK(final_is(q, ACK_FAILED, E_STORE, NULL), "CMD_SET_MARK 17000 failed: ACK_FAILED, E_STORE");
    press_for(1500);
    jdrain();
    s = status();
    CHECK(jcount(" store=er key=" KEY135) == 4 && jcount(" press=long result=er why=store") == 1 && !jcount(" set key=") &&
              !jcount(" clear key="),
          "four * mark <t> store=er key=…, * btn … press=long result=er why=store, no set or clear (%zu)", n_jl);
    CHECK(s.mark_valid && s.mark_position == 14623 && s.mark_sets == 1 && s.mark_clears == 0, "the previous mark, 14623, "
          "nothing counted (%u, %u)", s.mark_sets, s.mark_clears);

    g_store_sim.hold = true;
    CHECK(host_later("js", r, sizeof r), "js held: the reply waits");
    store_sim_flush();
    CHECK(later_by(ps_now() + 100 * MS, r, sizeof r, &t) && !strcmp(r, "er store"), "js held then failed: er store ('%s')",
          r);
    CHECK(host_later("jx", r, sizeof r), "jx held: the reply waits");
    store_sim_flush();
    CHECK(later_by(ps_now() + 100 * MS, r, sizeof r, &t) && !strcmp(r, "er store"), "jx held then failed: er store ('%s')",
          r);
    HOST("j", "14623");
    jdrain();
    s = status();
    CHECK(jcount(" store=er key=" KEY135) == 2 && !jcount(" set key=") && !jcount(" clear key=") && s.mark_sets == 1 &&
              s.mark_clears == 0,
          "two more store=er, nothing counted (%zu, %u, %u)", n_jl, s.mark_sets, s.mark_clears);
    g_store_sim.fail = g_store_sim.hold = false;
    bsk_journal_set(false, false);
}

/* The store wait bounded: with a mark gesture's write pending, CMD_SET_MARK, CMD_CLEAR_MARK, `js`, `jx` and the long
 * press get E_BUSY (`er busy`, `* btn … press=long result=er why=busy`), nothing is submitted; the unreturned write
 * ends ACK_FAILED E_STORE at BSK_STORE_WRITE_MS from its submission, 2 s written by hand, and `js` answers `er store`
 * at 2 s, under the INDI driver's 3 s (CEF_TIMEOUT). The write still in the queue, a gesture still gets E_BUSY;
 * returned later, stored, it is published and counted. Returned after the session is left (the lens removed), it ends
 * at its result. */
static void t_mark_deadline(void)
{
    char r[BSK_HOST_REPLY_MAX];
    uint64_t t0, t;
    uint32_t q, w0;
    bsk_status_t s;
    printf("mark: the store wait capped at 2 s, gestures during it E_BUSY, the result returned afterwards\n");
    mark_bench(r, sizeof r);
    g_store_sim.hold = true;
    q = cmd(CMD_SET_MARK, BSK_MARK_HERE);
    t0 = ps_now();
    w0 = g_store_sim.writes;
    CHECK(acks_are(cmd(CMD_SET_MARK, 17000), 1, ACK_REJECTED, E_BUSY) && acks_are(cmd(CMD_CLEAR_MARK, 0), 1, ACK_REJECTED, E_BUSY),
          "in flight: CMD_SET_MARK and CMD_CLEAR_MARK E_BUSY");
    HOST("js", "er busy");
    HOST("jx", "er busy");
    press_for(1500);
    jdrain();
    CHECK(jcount(" press=long result=er why=busy") == 1 && g_store_sim.writes == w0, "the long press refused, busy; nothing "
          "submitted (%u)", (unsigned)(g_store_sim.writes - w0));
    run_to(t0 + 2000 * MS - 1);
    CHECK(acks_are(q, 1, ACK_ACCEPTED, E_OK), "2 s minus 1 µs: still in flight");
    run_to(t0 + 2000 * MS);
    CHECK(final_is(q, ACK_FAILED, E_STORE, &t) && t == t0 + 2000 * MS, "at 2 s: ACK_FAILED, E_STORE (%lld µs)",
          (long long)(t - t0));
    HOST("js", "er busy");                          /* the write still in the queue */
    HOST("j", "14623");
    store_sim_flush();
    run_for(20 * MS);
    s = status();
    CHECK(s.mark_valid && s.mark_position == 16000 && s.mark_sets == 2, "returned afterwards, stored: 16000 published, counted (%u)",
          s.mark_sets);

    t0 = ps_now();
    CHECK(host_later("js", r, sizeof r), "js held: the reply waits");
    CHECK(later_by(t0 + 3000 * MS, r, sizeof r, &t) && !strcmp(r, "er store") && t == t0 + 2000 * MS,
          "js never returned: er store at 2 s ('%s', %lld µs)", r, (long long)(t - t0));
    store_sim_flush();
    run_for(20 * MS);

    q = cmd(CMD_SET_MARK, 17000);
    ps_presence(false);
    run_for(50 * MS);
    CHECK(status().session_state == SESSION_OFF && acks_are(q, 1, ACK_ACCEPTED, E_OK), "the lens removed: OFF, the write "
          "still in flight");
    store_sim_flush();
    run_for(20 * MS);
    CHECK(final_is(q, ACK_COMPLETED, E_OK, NULL) && status().mark_sets == 4, "returned, stored: ACK_COMPLETED, counted (%u)",
          status().mark_sets);
    g_store_sim.hold = false;
    bsk_journal_set(false, false);
}

/* CMD_LENS_CUSTOM to the 135 (PROTOCOL.md § 3.1): a read sends 40 50 FA 00, a write 40 50 38 30+arg, each a class
 * 2 frame padded with zeros, COMPLETED with the 16 reply bytes returned as is. One command in flight at a time (a goto
 * meanwhile, E_BUSY); an arg outside its range refused by the session, E_LIMIT, before bench_core; D2 dropping ends it
 * E_ABORTED, with no ack afterwards; unanswered, E_TIMEOUT 1 s after the send, and the next one refused E_DESYNC. */
static void t_custom(void)
{
    uint8_t d[BSK_CUSTOM_DATA];
    uint32_t q, g;
    size_t from;
    uint32_t r0;
    bsk_ack_t a;
    printf("CMD_LENS_CUSTOM to the 135: 'P' FA 00 and 'P' 38 30+arg, the reply returned, one command in flight at a time, bench_core, leaving READY, deadline\n");
    ready135_custom(RPFA);
    CHECK(status().session_state == SESSION_READY, "READY");
    from = g_ps_n;
    q = cmd(CMD_LENS_CUSTOM, -1);
    CHECK(acks_are(q, 1, ACK_ACCEPTED, E_OK), "read: accepted, in flight");
    g = cmd(CMD_FOCUS_GOTO, 20000);
    CHECK(acks_are(g, 1, ACK_REJECTED, E_BUSY), "one command in flight at a time: a goto during CMD_LENS_CUSTOM, E_BUSY");
    run_for(15 * MS);
    CHECK(custom_sent(from, 0xFA, 0x00), "read: a class 2 frame, 40 50 FA 00 and fifteen 00");
    run_for(200 * MS);
    bsk_session_custom_data(d);
    CHECK(final_is(q, ACK_COMPLETED, E_OK, NULL) && !memcmp(d, RPFA + 3, sizeof d), "read: COMPLETED, the 16 bytes of "
          "reply data returned as is");
    ps_answer(0x40, RP38, sizeof RP38, 60 * MS);
    from = g_ps_n;
    q = cmd(CMD_LENS_CUSTOM, 0x21);
    run_for(200 * MS);
    bsk_session_custom_data(d);
    CHECK(custom_sent(from, 0x38, 0x51) && final_is(q, ACK_COMPLETED, E_OK, NULL) && !memcmp(d, RP38 + 3, sizeof d),
          "write 21: 40 50 38 51 and fifteen 00, COMPLETED, the echo returned");
    from = g_ps_n;
    q = cmd(CMD_LENS_CUSTOM, 0x02);
    run_for(200 * MS);
    bsk_session_custom_data(d);
    CHECK(custom_sent(from, 0x38, 0x32) && final_is(q, ACK_COMPLETED, E_OK, NULL) && !memcmp(d, RP38 + 3, sizeof d),
          "write 02: 40 50 38 32, COMPLETED, the echo returned (data at zero)");
    for (int k = 0; k < 2; k++) {
        static const int32_t BAD[] = {0x03, 0x30};   /* the low nibble at 3, the high nibble at 3 */
        r0 = bsk_bench_refused();
        from = g_ps_n;
        q = cmd(CMD_LENS_CUSTOM, BAD[k]);
        run_for(50 * MS);
        CHECK(acks_are(q, 1, ACK_REJECTED, E_LIMIT) && sent(from, 2, 0x40) < 0 && bsk_bench_refused() == r0,
              "write %02X: refused by the session (E_LIMIT, the arg outside its range), nothing sent, no refusal by "
              "bench_core", (unsigned)BAD[k]);
    }
    ps_answer(0x40, RPFA, sizeof RPFA, 60 * MS);
    q = cmd(CMD_LENS_CUSTOM, -1);
    run_for(15 * MS);
    ps_presence(false);
    run_for(10 * MS);
    CHECK(final_is(q, ACK_FAILED, E_ABORTED, NULL) && status().session_state == SESSION_OFF,
          "D2 drops during CMD_LENS_CUSTOM: OFF, FAILED, E_ABORTED");
    run_for(200 * MS);
    CHECK(!bsk_session_ack(&a), "no ack at all afterwards");
    ps_presence(true);
    run_for(4000 * MS);
    CHECK(status().session_state == SESSION_READY, "D2 returns: READY");
    no_answer(0x40);
    from = g_ps_n;
    q = cmd(CMD_LENS_CUSTOM, -1);
    run_for(995 * MS);
    CHECK(acks_are(q, 1, ACK_ACCEPTED, E_OK), "no reply: in flight at 995 ms");
    run_for(30 * MS);
    CHECK(final_is(q, ACK_FAILED, E_TIMEOUT, NULL), "no reply: FAILED, E_TIMEOUT, 1 s after transmission");
    CHECK(acks_are(cmd(CMD_LENS_CUSTOM, -1), 1, ACK_REJECTED, E_DESYNC), "then refused, E_DESYNC (t_custom_late)");
    run_for(200 * MS);
    CHECK(sent(from, 2, 0x40) >= 0 && sent((size_t)sent(from, 2, 0x40) + 1, 2, 0x40) < 0,
          "refused: nothing sent, the only 0x40 frame is the one that expired");
}

/* CMD_LENS_CUSTOM only for the declared model: the 24 mm (LensType2 C93A, in the Samyang list), a lens named like the
 * 135 under another LensType2, and a Tamron are refused E_NOCAP, with no 0x40 frame and no bench_core refusal; outside
 * READY (OFF, POWERING), E_BUSY. The LensType2 decides, never the name. */
static void t_custom_others(void)
{
    uint8_t m07[BSK_MSG_MAX], m3f[66] = {0x3F, 0x00};
    size_t n07 = sources135_msg(SRC_R07, m07, sizeof m07);
    uint32_t r0;
    printf("CMD_LENS_CUSTOM refused, nothing sent: the 24 mm (LensType2 C93A), a Samyang by its name alone, a Tamron, outside READY\n");
    m07[10] = 0x3A;                                   /* the LensType2, offsets 9-10 of the 0x07: 0xC93A, the 24 mm */
    m07[11] = 0xC9;                                   /* in the Samyang list */
    boot();
    lens_135();
    ps_answer(0x07, m07, n07, 5 * MS);
    ps_answer(0x40, RPFA, sizeof RPFA, 60 * MS);
    ps_presence(true);
    run_for(4000 * MS);
    r0 = bsk_bench_refused();
    CHECK(status().session_state == SESSION_READY && status().lens_id_product == 0xC93A, "24 mm: READY, LensType2 C93A");
    CHECK(acks_are(cmd(CMD_LENS_CUSTOM, -1), 1, ACK_REJECTED, E_NOCAP) && acks_are(cmd(CMD_LENS_CUSTOM, 0x21), 1, ACK_REJECTED, E_NOCAP),
          "24 mm: read and write refused, E_NOCAP");
    run_for(200 * MS);
    CHECK(sent(0, 2, 0x40) < 0 && sent(0, 1, 0x40) < 0 && bsk_bench_refused() == r0, "24 mm: no 0x40 frame, no refusal");
    boot();
    lens_135();
    memcpy(m3f + 2, NAME135, sizeof NAME135 - 1);
    ps_answer(0x07, TAMRON07, sizeof TAMRON07, 5 * MS);
    ps_answer(0x3F, m3f, sizeof m3f, 6 * MS);
    ps_answer(0x40, RPFA, sizeof RPFA, 60 * MS);
    ps_presence(true);
    run_for(4000 * MS);
    CHECK(status().session_state == SESSION_READY && !strcmp(status().lens_name, NAME135) &&
              acks_are(cmd(CMD_LENS_CUSTOM, -1), 1, ACK_REJECTED, E_NOCAP),
          "named 'SAMYANG AF 135mm F1.8', LensType2 C134: refused, E_NOCAP (the LensType2 decides)");
    boot();
    lens_135();
    ps_answer(0x07, TAMRON07, sizeof TAMRON07, 5 * MS);
    ps_answer(0x40, RPFA, sizeof RPFA, 60 * MS);
    ps_presence(true);
    run_for(4000 * MS);
    CHECK(status().session_state == SESSION_READY && acks_are(cmd(CMD_LENS_CUSTOM, -1), 1, ACK_REJECTED, E_NOCAP),
          "Tamron: refused, E_NOCAP");
    run_for(200 * MS);
    CHECK(sent(0, 2, 0x40) < 0, "Tamron, named: no 0x40 frame");
    boot();
    CHECK(acks_are(cmd(CMD_LENS_CUSTOM, -1), 1, ACK_REJECTED, E_BUSY), "OFF: refused, E_BUSY (like f<n>)");
    lens_135();
    ps_presence(true);
    run_for(30 * MS);
    CHECK(status().session_state == SESSION_POWERING && acks_are(cmd(CMD_LENS_CUSTOM, -1), 1, ACK_REJECTED, E_BUSY),
          "POWERING: refused, E_BUSY");
}

/* CMD_LENS_CUSTOM submitted between the 0x03 and the 0x04 of the loop: held until the 0x04 (bsk_txn.h). D2 drops before
 * it: the session is forgotten, the loop stopped, and the held write does not leave; the command ends in E_ABORTED,
 * without having been sent. */
static void t_custom_held_abort(void)
{
    uint32_t q, r0;
    size_t from;
    int k = 0;
    printf("CMD_LENS_CUSTOM held between the 0x03 and the 0x04, then D2 drops: nothing sent, FAILED, E_ABORTED\n");
    ready135_custom(RP38);
    CHECK(status().session_state == SESSION_READY, "READY");
    while (k++ < 400 && !(g_ps_n && g_ps_log[g_ps_n - 1].kind == PS_SEND && g_ps_log[g_ps_n - 1].frame.msg[0] == 0x03))
        run_for(100);                                /* until a 0x03 is sent, its 0x04 1.5 ms later */
    CHECK(g_ps_n && g_ps_log[g_ps_n - 1].frame.msg[0] == 0x03, "a 0x03 gone out, its 0x04 not yet");
    from = g_ps_n;
    r0 = bsk_bench_refused();
    q = cmd(CMD_LENS_CUSTOM, 0x21);
    CHECK(acks_are(q, 1, ACK_ACCEPTED, E_OK) && g_ps_n == from, "write 21: accepted, held, nothing sent");
    ps_presence(false);
    run_for(200 * MS);
    CHECK(status().session_state == SESSION_OFF && final_is(q, ACK_FAILED, E_ABORTED, NULL),
          "D2 drops before the 0x04: OFF, FAILED, E_ABORTED");
    CHECK(sent(from, 2, 0x40) < 0 && sent(from, 1, 0x40) < 0 && sent(from, 1, 0x04) < 0 && bsk_bench_refused() == r0,
          "neither the held write nor the 0x04 went out, no refusal");
}

/* ─────────────────────────── a reply that is not the current request's ─────────────────────────── */

/* The frames the 135 puts on the wire during a request, injected one by one, 1 ms after the sending of the request of
 * type `inj_type`, then 1 ms after the previous one; only once. */
static const uint8_t *inj_msg[4];
static size_t inj_len[4], n_inj;
static uint8_t inj_type;

static void inject(const bsk_frame_t *f, uint64_t t)
{
    if (f->cls != 2 || f->msg[0] != inj_type) return;
    for (size_t k = 0; k < n_inj; k++) ps_frame(2, inj_msg[k], inj_len[k], t + (k + 1) * MS);
    n_inj = 0;
}

/* On 0x40: during a CUSTOM read ('P' FA), a 'W' 02 (astro-normal:38, 40 57 00 02 and fifteen 00), an 'L' from the
 * trace (astro-normal:28, 40 4C FB 35 3A) under the request's subcommand, FA, as the 135 echoes it (an 'F' FB first
 * receives an 'L' FB there: astro-normal:25, 28, 32), an 'H' of the same form (samyang.md § 6.4), and the reply to the
 * write 'P' 38: none ends the request; the real reply, 60 ms after the sending, is served with its data. A
 * notification that ended it would fail the read, E_FRAMING, on a frame the lens sends of its own accord. */
static void t_custom_other_40(void)
{
    static const uint8_t W02[19] = {0x40, 'W', 0x00, 0x02};
    static const uint8_t LFA[19] = {0x40, 'L', 0xFA, 0x35, 0x3A};
    static const uint8_t HFA[19] = {0x40, 'H', 0xFA, 0x35, 0x3A};
    uint8_t d[BSK_CUSTOM_DATA];
    uint32_t q;
    size_t from;
    printf("(B) 0x40: 'W', 'L', 'H' and the reply to 'P' 38 during a CUSTOM read do not end it; its reply served\n");
    ready135_custom(RPFA);
    inj_type = 0x40;
    inj_msg[0] = W02, inj_msg[1] = LFA, inj_msg[2] = HFA, inj_msg[3] = RP38;
    inj_len[0] = inj_len[1] = inj_len[2] = inj_len[3] = 19;
    n_inj = 4;
    g_ps.on_send = inject;
    from = g_ps_n;
    q = cmd(CMD_LENS_CUSTOM, -1);
    run_for(40 * MS);
    CHECK(n_inj == 0 && acks_are(q, 1, ACK_ACCEPTED, E_OK), "the four frames received: still in flight");
    run_for(200 * MS);
    bsk_session_custom_data(d);
    CHECK(custom_sent(from, 0xFA, 0x00) && final_is(q, ACK_COMPLETED, E_OK, NULL) && !memcmp(d, RPFA + 3, sizeof d),
          "the 'P' FA reply: COMPLETED, its 16 bytes of data returned");
    g_ps.on_send = NULL;
}

/* A CUSTOM read times out; a second one, submitted afterwards, is refused, E_DESYNC, nothing sent; the late reply of
 * the first, injected 1 ms later, is returned to no one: neither ack nor data. Accepted, the second would end
 * COMPLETED on the late reply of the first, with its data. */
static void t_custom_late(void)
{
    static const uint8_t LATE[19] = {0x40, 'P', 0xFA, 0x11};   /* the first read's late response, data 11 00 … */
    uint8_t d[BSK_CUSTOM_DATA], d0[BSK_CUSTOM_DATA];
    uint32_t first, second;
    size_t from, n0;
    printf("(C2 a) an expired CUSTOM read: the next one refused, E_DESYNC, nothing sent; the late reply returned to nobody\n");
    ready135_custom(RPFA);
    no_answer(0x40);
    bsk_session_custom_data(d0);
    first = cmd(CMD_LENS_CUSTOM, -1);
    run_for(1200 * MS);
    CHECK(final_is(first, ACK_FAILED, E_TIMEOUT, NULL), "the first one: FAILED, E_TIMEOUT");
    from = g_ps_n;
    second = cmd(CMD_LENS_CUSTOM, -1);
    CHECK(acks_are(second, 1, ACK_REJECTED, E_DESYNC), "the second one: refused, E_DESYNC");
    n0 = n_acks;
    ps_frame(2, LATE, sizeof LATE, ps_now() + 1 * MS);
    run_for(500 * MS);
    bsk_session_custom_data(d);
    CHECK(sent(from, 2, 0x40) < 0 && sent(from, 1, 0x40) < 0, "nothing sent to the lens");
    CHECK(n_acks == n0 && !memcmp(d, d0, sizeof d), "the late reply: neither ack nor data returned");
}

/* Until READY, in steps of 100 ms, 30 s at most. */
static bool until_ready(void)
{
    for (int k = 0; k < 300 && status().session_state != SESSION_READY; k++) run_for(100 * MS);
    return status().session_state == SESSION_READY;
}

/* Rails cut since journal entry `from`: a rail command to off. */
static bool rails_cut(size_t from)
{
    for (long i = act(from, PS_RAIL); i >= 0; i = act((size_t)i + 1, PS_RAIL))
        if (!g_ps_log[i].on) return true;
    return false;
}

/* The boundary of the refusal: a session that starts without the rails being cut does not lift it, since the lens,
 * never powered down, may still hold the late reply. Recovery after a loss (stream stopped, RECOVERING, POWERING
 * without a cut, by design), then `b` (CMD_ATTACH in READY, a new session without a cut): CUSTOM still refused,
 * E_DESYNC, nothing sent, the 135 ready to respond. */
static void t_custom_desync_kept(void)
{
    uint32_t q;
    size_t from;
    printf("(C2 a) after a resume, and after b, the rails kept: CUSTOM still refused, E_DESYNC\n");
    ready135_custom(RPFA);
    no_answer(0x40);
    q = cmd(CMD_LENS_CUSTOM, -1);
    run_for(1200 * MS);
    CHECK(final_is(q, ACK_FAILED, E_TIMEOUT, NULL), "the read: FAILED, E_TIMEOUT");
    ps_answer(0x40, RPFA, sizeof RPFA, 60 * MS);
    from = g_ps_n;
    g_ps.flow = false;                                /* turned back on by the recovery's 0x0A (flow_on_0a) */
    run_for(2500 * MS);
    CHECK(status().session_state == SESSION_RECOVERING, "the stream stopped: the loss, RECOVERING");
    CHECK(until_ready() && entered(SESSION_POWERING, chg_index_after(t_of((long)from))) && !rails_cut(from),
          "the resume: POWERING, READY, the rails never cut");
    q = cmd(CMD_LENS_CUSTOM, -1);
    run_for(200 * MS);
    CHECK(acks_are(q, 1, ACK_REJECTED, E_DESYNC) && sent(from, 2, 0x40) < 0, "after the resume: refused, E_DESYNC, nothing sent");
    (void)cmd(CMD_ATTACH, 0);
    CHECK(until_ready() && !rails_cut(from), "b: a new session, READY, the rails never cut");
    q = cmd(CMD_LENS_CUSTOM, -1);
    run_for(200 * MS);
    CHECK(acks_are(q, 1, ACK_REJECTED, E_DESYNC) && sent(from, 2, 0x40) < 0, "after b: refused, E_DESYNC, nothing sent");
}

/* The boundary of the refusal: a session that starts with the rails cut lifts it. D2 dropped then back, then `p0` and
 * `p1` (CMD_DETACH, CMD_ATTACH): rails cut, READY, a CUSTOM read on time is sent and acknowledged COMPLETED. */
static void t_custom_desync_lifted(void)
{
    static const char *const HOW[] = {"D2 dropped then back", "p0 then p1"};
    uint8_t d[BSK_CUSTOM_DATA];
    uint32_t q;
    size_t from;
    printf("(C2 a) after a cut of the rails (D2, p0 then p1): CUSTOM served again\n");
    for (int k = 0; k < 2; k++) {
        ready135_custom(RPFA);
        no_answer(0x40);
        q = cmd(CMD_LENS_CUSTOM, -1);
        run_for(1200 * MS);
        CHECK(final_is(q, ACK_FAILED, E_TIMEOUT, NULL) && acks_are(cmd(CMD_LENS_CUSTOM, -1), 1, ACK_REJECTED, E_DESYNC),
              "%s: the read expired, the next one refused, E_DESYNC", HOW[k]);
        ps_answer(0x40, RPFA, sizeof RPFA, 60 * MS);
        from = g_ps_n;
        if (k == 0) {
            ps_presence(false);
            run_for(50 * MS);
            ps_presence(true);
        } else {
            (void)cmd(CMD_DETACH, 0);
            run_for(50 * MS);
            (void)cmd(CMD_ATTACH, 0);
        }
        CHECK(until_ready() && rails_cut(from), "%s: the rails cut, READY", HOW[k]);
        from = g_ps_n;
        q = cmd(CMD_LENS_CUSTOM, -1);
        run_for(200 * MS);
        bsk_session_custom_data(d);
        CHECK(custom_sent(from, 0xFA, 0x00) && final_is(q, ACK_COMPLETED, E_OK, NULL) && !memcmp(d, RPFA + 3, sizeof d),
              "%s: the read sent, COMPLETED, its data returned", HOW[k]);
    }
}

/* A CUSTOM read sent, unanswered, still in flight when the loss forgets the session (the stream stopped 1.5 s before
 * the submission: the loss 2 s after the last 0x05/0x06, before the read's 1 s deadline). The loss does not cut the
 * rails, the lens keeps its pending response: the read ends E_ABORTED, the next one is refused, E_DESYNC, nothing sent,
 * and the first one's response, injected afterwards, is handed to no one. Sent, the next one would be completed by the
 * late response of the first. */
static void t_custom_lost(void)
{
    static const uint8_t LATE[19] = {0x40, 'P', 0xFA, 0x11};   /* the first one's response, data 11 00 … */
    uint8_t d[BSK_CUSTOM_DATA], d0[BSK_CUSTOM_DATA];
    uint32_t q;
    size_t from, n0;
    printf("(C2 a) a CUSTOM read in flight at the loss: E_ABORTED, the next one refused after the resume, E_DESYNC\n");
    ready135_custom(RPFA);
    no_answer(0x40);
    g_ps.flow = false;                                /* turned back on by the recovery's 0x0A (flow_on_0a) */
    run_for(1500 * MS);
    CHECK(status().session_state == SESSION_READY, "the stream stopped for 1.5 s: still READY");
    from = g_ps_n;
    q = cmd(CMD_LENS_CUSTOM, -1);
    run_for(15 * MS);
    CHECK(acks_are(q, 1, ACK_ACCEPTED, E_OK) && custom_sent(from, 0xFA, 0x00), "the read: sent, in flight");
    run_for(600 * MS);
    CHECK(status().session_state == SESSION_RECOVERING && final_is(q, ACK_FAILED, E_ABORTED, NULL),
          "the loss, the read in flight: RECOVERING, FAILED, E_ABORTED");
    ps_answer(0x40, RPFA, sizeof RPFA, 60 * MS);
    CHECK(until_ready() && !rails_cut(from), "the resume: READY, the rails never cut");
    bsk_session_custom_data(d0);
    from = g_ps_n;
    q = cmd(CMD_LENS_CUSTOM, -1);
    CHECK(acks_are(q, 1, ACK_REJECTED, E_DESYNC), "the next one: refused, E_DESYNC");
    n0 = n_acks;
    ps_frame(2, LATE, sizeof LATE, ps_now() + 1 * MS);
    run_for(500 * MS);
    bsk_session_custom_data(d);
    CHECK(sent(from, 2, 0x40) < 0 && sent(from, 1, 0x40) < 0, "nothing sent to the lens");
    CHECK(n_acks == n0 && !memcmp(d, d0, sizeof d), "the reply of the first one: neither ack nor data returned");
}

/* A CUSTOM read held until the 0x04 (submitted between the 0x03 and the 0x04) when the loss forgets the session, before
 * that 0x04: never sent, no response can come back to it, nothing is desynchronized. The last 0x05 and the last 0x06
 * are injected, the stream stopped, at the instant the loss falls 2 s later (lost_ms), 500 µs after a 0x03; the 0x03
 * period is read on the wire. The read ends E_ABORTED, nothing sent, and after recovery (rails never cut) a read is
 * sent and acknowledged COMPLETED. */
static void t_custom_held_lost(void)
{
    uint8_t d[BSK_CUSTOM_DATA];
    uint64_t t3 = 0, per = 0, l3;
    uint32_t q;
    size_t from;
    long i;
    printf("(C2 a) a CUSTOM read held until the 0x04 at the loss: never sent, nothing desynchronized\n");
    ready135_custom(RPFA);
    g_ps.flow = false;                                /* turned back on by the recovery's 0x0A (flow_on_0a) */
    for (i = (long)g_ps_n - 1; i >= 0 && !per; i--)   /* the last two 0x03 sent: the period */
        if (g_ps_log[i].kind == PS_SEND && g_ps_log[i].frame.msg[0] == 0x03) {
            if (t3) per = t3 - g_ps_log[i].t;
            else t3 = g_ps_log[i].t;
        }
    CHECK(per > 0, "two 0x03 sent: their period, %llu µs", (unsigned long long)per);
    l3 = t3;
    while (l3 < ps_now() + 2100 * MS) l3 += per;      /* the 0x03 after which the loss falls */
    ps_frame(1, g_ps.m05, g_ps.n05, l3 + 500 - 2000 * MS - 1);   /* the loss: 2000 ms and 1 µs after it, at l3 + 500 */
    ps_frame(1, g_ps.m06, g_ps.n06, l3 + 500 - 2000 * MS - 1);
    run_to(l3 + 100);
    CHECK(status().session_state == SESSION_READY && g_ps_n && g_ps_log[g_ps_n - 1].kind == PS_SEND &&
              g_ps_log[g_ps_n - 1].frame.msg[0] == 0x03 && g_ps_log[g_ps_n - 1].t == l3,
          "READY, the 0x03 gone out, its 0x04 not yet");
    from = g_ps_n;
    q = cmd(CMD_LENS_CUSTOM, -1);
    CHECK(acks_are(q, 1, ACK_ACCEPTED, E_OK) && g_ps_n == from, "the read: accepted, held, nothing sent");
    run_to(l3 + 1000);
    CHECK(status().session_state == SESSION_RECOVERING && final_is(q, ACK_FAILED, E_ABORTED, NULL),
          "the loss before the 0x04: RECOVERING, FAILED, E_ABORTED");
    CHECK(sent(from, 2, 0x40) < 0 && sent(from, 1, 0x40) < 0 && sent(from, 1, 0x04) < 0,
          "neither the held read nor the 0x04 went out");
    CHECK(until_ready() && !rails_cut(from), "the resume: READY, the rails never cut");
    from = g_ps_n;
    q = cmd(CMD_LENS_CUSTOM, -1);
    run_for(200 * MS);
    bsk_session_custom_data(d);
    CHECK(custom_sent(from, 0xFA, 0x00) && final_is(q, ACK_COMPLETED, E_OK, NULL) && !memcmp(d, RPFA + 3, sizeof d),
          "after the resume: the read sent, COMPLETED, its data returned");
}

/* With no CUSTOM in flight, forgetting the session desynchronizes nothing. `b` in READY (a new session, rails kept),
 * `p0` then `p1`, a loss then recovery (rails kept): back in READY, a CUSTOM read is sent and acknowledged COMPLETED,
 * its data returned. */
static void t_custom_forget_free(void)
{
    static const char *const HOW[] = {"b in READY", "p0 then p1", "a loss then the resume"};
    uint8_t d[BSK_CUSTOM_DATA];
    uint32_t q;
    size_t from;
    printf("(C2 a) with no CUSTOM in flight, b, p0 then p1, and a loss desynchronize nothing\n");
    for (int k = 0; k < 3; k++) {
        ready135_custom(RPFA);
        CHECK(status().session_state == SESSION_READY, "%s: READY", HOW[k]);
        from = g_ps_n;
        if (k == 0) {
            (void)cmd(CMD_ATTACH, 0);
        } else if (k == 1) {
            (void)cmd(CMD_DETACH, 0);
            run_for(50 * MS);
            (void)cmd(CMD_ATTACH, 0);
        } else {
            g_ps.flow = false;                        /* turned back on by the recovery's 0x0A (flow_on_0a) */
            run_for(2500 * MS);
            CHECK(status().session_state == SESSION_RECOVERING, "%s: RECOVERING", HOW[k]);
        }
        CHECK(until_ready() && entered(SESSION_POWERING, chg_index_after(t_of((long)from))) && rails_cut(from) == (k == 1),
              "%s: POWERING, READY, the rails %s", HOW[k], k == 1 ? "cut" : "never cut");
        from = g_ps_n;
        q = cmd(CMD_LENS_CUSTOM, -1);
        run_for(200 * MS);
        bsk_session_custom_data(d);
        CHECK(custom_sent(from, 0xFA, 0x00) && final_is(q, ACK_COMPLETED, E_OK, NULL) && !memcmp(d, RPFA + 3, sizeof d),
              "%s: the read sent, COMPLETED, its data returned", HOW[k]);
    }
}

/* A CUSTOM read sent, in flight, then the lens removed (D2 drops: the session forgotten, then the rails cut, to_off)
 * and plugged back in: the read ends E_ABORTED; back in READY, a read is sent and acknowledged COMPLETED. */
static void t_custom_d2_free(void)
{
    uint8_t d[BSK_CUSTOM_DATA];
    uint32_t q;
    size_t from;
    printf("(C2 a) a CUSTOM read in flight, the lens removed then reconnected: E_ABORTED, then CUSTOM served\n");
    ready135_custom(RPFA);
    no_answer(0x40);
    from = g_ps_n;
    q = cmd(CMD_LENS_CUSTOM, -1);
    run_for(15 * MS);
    CHECK(acks_are(q, 1, ACK_ACCEPTED, E_OK) && custom_sent(from, 0xFA, 0x00), "the read: sent, in flight");
    ps_presence(false);
    run_for(50 * MS);
    CHECK(status().session_state == SESSION_OFF && final_is(q, ACK_FAILED, E_ABORTED, NULL) && rails_cut(from),
          "D2 drops: OFF, the rails cut, FAILED, E_ABORTED");
    ps_answer(0x40, RPFA, sizeof RPFA, 60 * MS);
    ps_presence(true);
    CHECK(until_ready(), "D2 returns: READY");
    from = g_ps_n;
    q = cmd(CMD_LENS_CUSTOM, -1);
    run_for(200 * MS);
    bsk_session_custom_data(d);
    CHECK(custom_sent(from, 0xFA, 0x00) && final_is(q, ACK_COMPLETED, E_OK, NULL) && !memcmp(d, RPFA + 3, sizeof d),
          "reconnected: the read sent, COMPLETED, its data returned");
}

/* bsk_session_init keeps nothing of CMD_LENS_CUSTOM. A read left sent and in flight by one bench (nothing resets
 * TRANSACTION from one bench to the next); then a new bench starts: a read is sent and acknowledged COMPLETED. On the
 * board, everything is zero at reset. */
static void t_custom_boot_free(void)
{
    uint8_t d[BSK_CUSTOM_DATA];
    uint32_t q;
    size_t from;
    printf("(C2 a) a CUSTOM read left in flight, then bsk_session_init: CUSTOM served\n");
    ready135_custom(RPFA);
    no_answer(0x40);
    from = g_ps_n;
    q = cmd(CMD_LENS_CUSTOM, -1);
    run_for(15 * MS);
    CHECK(acks_are(q, 1, ACK_ACCEPTED, E_OK) && custom_sent(from, 0xFA, 0x00), "the read: sent, left in flight");
    ready135_custom(RPFA);
    CHECK(status().session_state == SESSION_READY, "the new bench: READY");
    from = g_ps_n;
    q = cmd(CMD_LENS_CUSTOM, -1);
    run_for(200 * MS);
    bsk_session_custom_data(d);
    CHECK(custom_sent(from, 0xFA, 0x00) && final_is(q, ACK_COMPLETED, E_OK, NULL) && !memcmp(d, RPFA + 3, sizeof d),
          "the new bench: the read sent, COMPLETED, its data returned");
}

/* ─────────────────────────── a command outside its contract ─────────────────────────── */

/* The box refuses a command outside its contract before anything else, whatever the state and the command in flight,
 * nothing done or sent (bsk_session.h). The ops the session does not serve: CMD_HOME and CMD_RING_SET (2 and 10, their
 * values in bsk_contract.h, written by hand), and outside the enumeration 12 (the first), 255, 0xFFFF: E_NOCAP. The arg
 * of CMD_LENS_CUSTOM outside its domain (bsk_contract.h: < 0, or high << 4 | low, each 0 to 2): low at 3 (0x13), high
 * at 3 (0x32), 0x2F, 0x40, 20000 (truncated, 0x30 + arg would give 0x50, WRITE 20), INT32_MAX − 0x2F and INT32_MAX
 * (0x30 + arg overflows an int): E_LIMIT, nothing sent, no bench_core refusal. Judged in READY, during a goto in flight
 * (not E_BUSY) and in OFF (not E_BUSY). At the edges of the domain, served: 00 (40 50 38 30), 22 (40 50 38 52), and -2
 * and INT32_MIN, reads (40 50 FA 00). Not refused there, an op outside the enumeration would get no ack (HOST replying
 * `ok`), and an arg outside the domain would reach bench_core or, truncated, fall onto another configuration. */
static void t_cmd_malformed(void)
{
    static const uint32_t OPS[] = {2, 10, 12, 255, 0xFFFF};
    static const int32_t ARGS[] = {0x13, 0x32, 0x2F, 0x40, 20000, INT32_MAX - 0x2F, INT32_MAX};
    static const struct { int32_t arg; uint8_t sub, d; } EDGE[] = {{0x00, 0x38, 0x30}, {0x22, 0x38, 0x52}, {-2, 0xFA, 0x00}, {INT32_MIN, 0xFA, 0x00}};
    static const char *const WHEN[] = {"READY", "a goto in flight", "OFF"};
    uint32_t q, g = 0, r0;
    size_t from;
    printf("a command outside its contract: op not served, E_NOCAP; CUSTOM arg outside its range, E_LIMIT; "
           "in every state, nothing sent\n");
    for (int w = 0; w < 3; w++) {
        ready135_custom(RP38);
        if (w == 1) {
            g = cmd(CMD_FOCUS_GOTO, 20000);
            CHECK(acks_are(g, 1, ACK_ACCEPTED, E_OK), "%s: the goto accepted, in flight", WHEN[w]);
        } else if (w == 2) {
            ps_presence(false);
            run_for(100 * MS);
            CHECK(status().session_state == SESSION_OFF, "%s: the session in OFF", WHEN[w]);
        }
        r0 = bsk_bench_refused();
        from = g_ps_n;
        for (size_t k = 0; k < sizeof OPS / sizeof OPS[0]; k++) {
            bsk_cmd_t c = {.seq = ++seq_n, .op = (bsk_cmd_op_t)OPS[k], .arg = 0};
            bsk_session_command(&c);
            note_state(ps_now());
            CHECK(acks_are(c.seq, 1, ACK_REJECTED, E_NOCAP), "%s: op %lu refused, E_NOCAP", WHEN[w], (unsigned long)OPS[k]);
        }
        for (size_t k = 0; k < sizeof ARGS / sizeof ARGS[0]; k++) {
            q = cmd(CMD_LENS_CUSTOM, ARGS[k]);
            CHECK(acks_are(q, 1, ACK_REJECTED, E_LIMIT), "%s: CUSTOM with arg %ld refused, E_LIMIT", WHEN[w], (long)ARGS[k]);
        }
        if (w == 1) CHECK(acks_are(g, 1, ACK_ACCEPTED, E_OK), "%s: the goto still in flight", WHEN[w]);
        run_for(50 * MS);
        CHECK(sent(from, 2, 0x40) < 0 && sent(from, 1, 0x40) < 0 && bsk_bench_refused() == r0,
              "%s: no 0x40 frame, no bench_core refusal", WHEN[w]);
    }
    for (size_t k = 0; k < sizeof EDGE / sizeof EDGE[0]; k++) {
        ready135_custom(EDGE[k].sub == 0xFA ? RPFA : RP38);
        from = g_ps_n;
        q = cmd(CMD_LENS_CUSTOM, EDGE[k].arg);
        run_for(200 * MS);
        CHECK(custom_sent(from, EDGE[k].sub, EDGE[k].d) && final_is(q, ACK_COMPLETED, E_OK, NULL),
              "CUSTOM with arg %ld: 40 50 %02X %02X sent, COMPLETED", (long)EDGE[k].arg, EDGE[k].sub, EDGE[k].d);
    }
}

/* ─────────────────────────── the failed CUSTOM transmission ─────────────────────────── */

/* Until a 0x04 has gone out: the next request, submitted now, goes out at once (the next 0x03 is far away). */
static void after04(void)
{
    for (int k = 0; k < 400 && !(g_ps_n && g_ps_log[g_ps_n - 1].kind == PS_SEND && g_ps_log[g_ps_n - 1].frame.msg[0] == 0x04);
         k++)
        run_for(100);
}

/* Until a 0x03 has gone out, its 0x04 1.5 ms later: the request submitted now is held until the 0x04. */
static void after03(void)
{
    for (int k = 0; k < 400 && !(g_ps_n && g_ps_log[g_ps_n - 1].kind == PS_SEND && g_ps_log[g_ps_n - 1].frame.msg[0] == 0x03);
         k++)
        run_for(100);
}

/* Once the 0x04 is seen, the transmission that follows it (the held request) fails: without writing anything
 * (fail_sends), or after writing (written_sends). Once. */
static bool behind04_written;
static void fail_behind04(const bsk_frame_t *f, uint64_t t)
{
    (void)t;
    if (f->msg[0] != 0x04) return;
    if (behind04_written) g_ps.written_sends = 1;
    else g_ps.fail_sends = 1;
    g_ps.on_send = NULL;
}

/* A CUSTOM read served: sent, COMPLETED, its data returned. */
static void custom_served(const char *what)
{
    uint8_t d[BSK_CUSTOM_DATA];
    size_t from = g_ps_n;
    uint32_t q = cmd(CMD_LENS_CUSTOM, -1);
    run_for(200 * MS);
    bsk_session_custom_data(d);
    CHECK(custom_sent(from, 0xFA, 0x00) && final_is(q, ACK_COMPLETED, E_OK, NULL) && !memcmp(d, RPFA + 3, sizeof d),
          "%s: the next read sent, COMPLETED, its data returned", what);
}

/* A CUSTOM read whose transmission fails, sent at once (outside the pair). Without writing anything (E_BUS: the
 * previous frame did not go out, phy.c): refused E_BUS, nothing sent, nothing locked, the next one served. After
 * writing (E_BUS_WRITTEN: the end of the send not seen): refused E_BUS_WRITTEN, the frame gone out; the next one
 * refused E_DESYNC, nothing sent; the first one's response, 60 ms after its transmission, is handed to no one: neither
 * ack nor data. The bench_core refusal (the 135's declaration withdrawn from TRANSACTION by the test, since the
 * session does not submit a CUSTOM that bench_core refuses): refused E_FORBIDDEN, one refusal counted, nothing sent,
 * nothing locked. Accepted, the next one after a write would be completed by the first one's response. */
static void t_custom_bus_now(void)
{
    uint8_t d[BSK_CUSTOM_DATA], d0[BSK_CUSTOM_DATA];
    uint32_t q, r0;
    size_t from, n0;
    printf("C01: CUSTOM sent at once, failed without writing (no lock), after the write (E_DESYNC afterwards), "
           "refused by bench_core (no lock)\n");
    ready135_custom(RPFA);
    after04();
    from = g_ps_n;
    g_ps.fail_sends = 1;
    q = cmd(CMD_LENS_CUSTOM, -1);
    CHECK(acks_are(q, 1, ACK_REJECTED, E_BUS) && g_ps.fail_sends == 0 && sent(from, 2, 0x40) < 0,
          "failed without writing: refused, E_BUS, nothing sent");
    custom_served("failed without writing");
    after04();
    bsk_session_custom_data(d0);
    from = g_ps_n;
    g_ps.written_sends = 1;
    q = cmd(CMD_LENS_CUSTOM, -1);
    CHECK(acks_are(q, 1, ACK_REJECTED, E_BUS_WRITTEN) && g_ps.written_sends == 0 && custom_sent(from, 0xFA, 0x00),
          "failed after the write: refused, E_BUS_WRITTEN, the frame gone out");
    from = g_ps_n;
    q = cmd(CMD_LENS_CUSTOM, -1);
    CHECK(acks_are(q, 1, ACK_REJECTED, E_DESYNC), "the next one: refused, E_DESYNC");
    n0 = n_acks;
    run_for(500 * MS);
    bsk_session_custom_data(d);
    CHECK(sent(from, 2, 0x40) < 0 && sent(from, 1, 0x40) < 0, "refused: nothing sent");
    CHECK(n_acks == n0 && !memcmp(d, d0, sizeof d), "the reply to the first one, arriving afterwards: neither ack nor data");
    ready135_custom(RPFA);
    after04();
    r0 = bsk_bench_refused();
    from = g_ps_n;
    bsk_txn_samyang(BSK_BENCH_SAMYANG);
    q = cmd(CMD_LENS_CUSTOM, -1);
    bsk_txn_samyang(BSK_BENCH_SAMYANG135);
    CHECK(acks_are(q, 1, ACK_REJECTED, E_FORBIDDEN) && bsk_bench_refused() == r0 + 1 && sent(from, 2, 0x40) < 0,
          "refused by bench_core: E_FORBIDDEN, one refusal counted, nothing sent");
    custom_served("refused by bench_core");
}

/* A CUSTOM read submitted between the 0x03 and the 0x04, held, whose transmission behind the 0x04 fails. Without
 * writing anything: FAILED E_BUS, nothing sent, the next one served. After writing: FAILED E_BUS_WRITTEN, the frame
 * gone out; the next one refused E_DESYNC, nothing sent, the first one's response handed to no one: accepted, the next
 * one would be completed by it. The held read abandoned before going out (E_ABORTED, nothing locked):
 * t_custom_held_lost. */
static void t_custom_bus_held(void)
{
    uint8_t d[BSK_CUSTOM_DATA], d0[BSK_CUSTOM_DATA];
    uint32_t q;
    size_t from, n0;
    printf("C01: CUSTOM held until the 0x04, failed without writing (no lock), after the write (E_DESYNC afterwards)\n");
    for (int k = 0; k < 2; k++) {
        ready135_custom(RPFA);
        after03();
        bsk_session_custom_data(d0);
        from = g_ps_n;
        q = cmd(CMD_LENS_CUSTOM, -1);
        CHECK(acks_are(q, 1, ACK_ACCEPTED, E_OK) && g_ps_n == from, "%s: accepted, held, nothing sent",
              k ? "after the write" : "without writing");
        behind04_written = k;
        g_ps.on_send = fail_behind04;
        run_for(15 * MS);
        CHECK(g_ps.on_send == NULL && sent(from, 1, 0x04) >= 0, "the 0x04 gone out");
        if (!k) {
            CHECK(final_is(q, ACK_FAILED, E_BUS, NULL) && sent(from, 2, 0x40) < 0, "without writing: FAILED, E_BUS, nothing sent");
            custom_served("held, failed without writing");
            continue;
        }
        CHECK(final_is(q, ACK_FAILED, E_BUS_WRITTEN, NULL) && custom_sent(from, 0xFA, 0x00),
              "after the write: FAILED, E_BUS_WRITTEN, the frame gone out");
        from = g_ps_n;
        q = cmd(CMD_LENS_CUSTOM, -1);
        CHECK(acks_are(q, 1, ACK_REJECTED, E_DESYNC), "the next one: refused, E_DESYNC");
        n0 = n_acks;
        run_for(500 * MS);
        bsk_session_custom_data(d);
        CHECK(sent(from, 2, 0x40) < 0 && n_acks == n0 && !memcmp(d, d0, sizeof d),
              "nothing sent; the reply to the first one, arriving afterwards: neither ack nor data");
    }
}

/* On 0x0B and 0x0A, during the init of the captures' Sony: a 0x0B response that is not the echo of the request
 * (0B 42 00, the echo of another request, samyang.md § 1.3), 1 ms after the transmission, does not complete it: the
 * 0x09 goes out on the real response, which the Sony returns here 100 ms after the transmission, a single 0x0B sent. A
 * 0x0A carrying a bit absent from the request (offset 2, bit 0), 1 ms after: it does not complete it, the loop only
 * starts on the real response, returned 200 ms after (the Sony is not a Samyang: the loop starts at the end of the
 * init, init.c). A false response that completed them would be read as the lens's answer. */
static void t_init_not_echo(void)
{
    static const uint8_t B0B[3] = {0x0B, 0x42, 0x00};
    uint8_t b0a[17];
    long i, j;
    printf("(B) 0x0B and 0x0A of the init: a reply that is not the one to the request does not end it (the Sony)\n");
    for (int k = 0; k < 2; k++) {
        boot();
        sony(true);
        inj_type = k ? 0x0A : 0x0B;
        if (k) {
            g_ps.reply[0x0A].delay_us = 200 * MS;
            memcpy(b0a, g_ps.reply[0x0A].msg, sizeof b0a);
            b0a[3] = 0x01;
            inj_msg[0] = b0a;
        } else {
            g_ps.reply[0x0B].delay_us = 100 * MS;
            inj_msg[0] = B0B;
        }
        inj_len[0] = k ? sizeof b0a : sizeof B0B;
        n_inj = 1;
        g_ps.on_send = inject;
        ps_presence(true);
        run_for(3000 * MS);
        i = sent(0, 2, inj_type);
        if (k) {
            j = i >= 0 ? sent((size_t)i, 1, 0x03) : -1;
            CHECK(n_inj == 0 && j >= 0 && t_of(j) >= t_of(i) + 200 * MS,
                  "0x0A, a bit outside the request: the loop starts after the real reply, at 200 ms (%lld µs)",
                  (long long)(t_of(j) - t_of(i)));
        } else {
            j = i >= 0 ? sent((size_t)i, 2, 0x09) : -1;
            CHECK(n_inj == 0 && j >= 0 && t_of(j) == t_of(i) + 100 * MS && count_sent(0, ps_now() + 1, 0x0B) == 1,
                  "0B 42 00: the 0x09 at the real reply, 100 ms after the 0x0B, a single 0x0B (%lld µs)",
                  (long long)(t_of(j) - t_of(i)));
        }
        CHECK(status().session_state == SESSION_READY, "%s: READY", k ? "0x0A" : "0x0B");
        g_ps.on_send = NULL;
    }
}

/* The button respects the exclusion of the USB command: while CMD_LENS_CUSTOM is in flight (the 135 responds in 980 ms,
 * under its 1 s deadline), a long press and a short press are ignored and journaled as during a goto (t_btn_busy): no
 * mark set, nothing written to NVS, no goto. Each press is released less than 980 ms after the command is submitted,
 * which is therefore still in flight. */
static void t_btn_custom(void)
{
    uint32_t w0;
    bool ok;
    printf("button: while CMD_LENS_CUSTOM is in flight, short and long ignored, logged\n");
    ready135_custom(RPFA);
    ps_answer(0x40, RPFA, sizeof RPFA, 980 * MS);
    bsk_journal_init(ps_now);
    bsk_journal_set(true, false);
    CHECK(status().session_state == SESSION_READY && !mark_now(&ok).position && !ok, "READY, no mark");
    w0 = g_store_sim.writes;
    jdrain();
    btn(true);
    run_for(300 * MS);
    CHECK(acks_are(cmd(CMD_LENS_CUSTOM, -1), 1, ACK_ACCEPTED, E_OK), "read: accepted, in flight, the button held");
    run_for(900 * MS);
    btn(false);
    run_for(50 * MS);                                /* 1.2 s press: long; released 0.95 s after the submission */
    run_for(1100 * MS);                              /* the read completed at its response */
    CHECK(acks_are(cmd(CMD_LENS_CUSTOM, -1), 1, ACK_ACCEPTED, E_OK), "read again: accepted, in flight");
    press_for(300);
    jdrain();
    CHECK(jcount("press=long result=ignore why=busy") == 1 && jcount("press=short result=ignore why=busy") == 1 &&
              jcount("* btn ") == 2,
          "'* btn <t> press=long|short result=ignore why=busy' (%zu: '%s', '%s')", n_jl, n_jl ? JL[0] : "",
          n_jl > 1 ? JL[1] : "");
    CHECK(!mark_now(&ok).position && !ok && g_store_sim.writes == w0 && board_acks() == 0,
          "no mark set, nothing written to NVS, no button goto");
    bsk_journal_set(false, false);
}

/* Every bench_core refusal is visible: returned to the caller when it is sent at once, in the journal (`* refused`, one
 * line per refused frame) and counted (bsk_bench_refused), whether sent at once or held between the 0x03 and the 0x04
 * and refused when it leaves behind the 0x04, where no one awaits its outcome. The exact form of the line:
 * test_journal. */
static void t_txn_refused(void)
{
    static const uint8_t m0c[] = {0x0C, 0x00};      /* not on the list (bsk_bench_core.h) */
    uint32_t r0;
    printf("TRANSACTION: a bench_core refusal logged and counted, sent at once or held\n");
    txn_boot();
    bsk_journal_init(ps_now);
    bsk_journal_set(true, false);
    jdrain();
    r0 = bsk_bench_refused();
    CHECK(bsk_txn_send(m0c, sizeof m0c) == E_FORBIDDEN && g_ps_n == 0 && bsk_bench_refused() == r0 + 1,
          "0C 00 alone: E_FORBIDDEN, nothing sent, counted");
    jdrain();
    CHECK(n_jl == 1 && jcount("* refused ") == 1 && jcount(" 0C 00 ") == 1, "a line '* refused <t> … 0C 00 …' (%zu: '%s')",
          n_jl, n_jl ? JL[0] : "");
    bsk_phy_vd(60);
    bsk_txn_loop(true);
    g_ps_n = 0;
    pump(VD1 + 9000);
    CHECK(g_ps_n == 1 && g_ps_log[0].frame.msg[0] == 0x03, "+9000 µs: the 0x03 has gone out");
    r0 = bsk_bench_refused();
    CHECK(bsk_txn_send(m0c, sizeof m0c) == E_OK && bsk_bench_refused() == r0, "0C 00 between the 0x03 and the 0x04: held, E_OK");
    jdrain();
    CHECK(n_jl == 0, "held: no line yet");
    pump(VD1 + 10100);
    jdrain();
    CHECK(g_ps_n == 2 && g_ps_log[1].frame.msg[0] == 0x04 && bsk_bench_refused() == r0 + 1,
          "behind the 0x04: the 0C 00 refused when it leaves, nothing sent but the 0x04, counted");
    CHECK(n_jl == 1 && jcount("* refused ") == 1 && jcount(" 0C 00 ") == 1,
          "the refusal of a held send logged too (%zu: '%s')", n_jl, n_jl ? JL[0] : "");
    bsk_txn_loop(false);
    bsk_phy_vd(0);
    bsk_journal_set(false, false);
}

/* The identity and the declaration to bench_core are made in the init (the 0x07 and the 0x3F it requests) and when the
 * session is forgotten, nowhere else: a 0x07 that the lens sends in READY, unrequested, changes neither. The 24 mm that
 * receives the 135's 0x07 (LensType2 8, sources135.c) is not armed for writing; the 135 that receives the Tamron's
 * (LensType2 C134) is not disarmed. */
static void t_custom_identity(void)
{
    uint8_t m07[BSK_MSG_MAX], r07[BSK_MSG_MAX];
    size_t n07 = sources135_msg(SRC_R07, m07, sizeof m07);
    uint32_t r0, q;
    size_t from;
    printf("an unrequested 0x07, in READY: neither the identity nor the declaration to bench_core changes\n");
    memcpy(r07, m07, n07);
    m07[10] = 0x3A;                                   /* the 24 mm, LensType2 0xC93A */
    m07[11] = 0xC9;
    boot();
    lens_135();
    ps_answer(0x07, m07, n07, 5 * MS);
    ps_answer(0x40, RP38, sizeof RP38, 60 * MS);
    ps_presence(true);
    run_for(4000 * MS);
    CHECK(status().session_state == SESSION_READY && status().lens_id_product == 0xC93A, "24 mm: READY, LensType2 C93A");
    ps_frame(2, r07, n07, ps_now() + 1 * MS);         /* the 135's 0x07, unrequested */
    run_for(50 * MS);
    r0 = bsk_bench_refused();
    from = g_ps_n;
    CHECK(status().lens_id_product == 0xC93A, "24 mm, then the 135's 0x07: LensType2 still C93A (0x%X)",
          status().lens_id_product);
    CHECK(acks_are(cmd(CMD_LENS_CUSTOM, 0x21), 1, ACK_REJECTED, E_NOCAP), "24 mm, then the 135's 0x07: write refused, E_NOCAP");
    run_for(200 * MS);
    CHECK(sent(from, 2, 0x40) < 0 && bsk_bench_refused() == r0, "24 mm: no 0x40 frame, no refusal");

    boot();
    lens_135();
    ps_answer(0x40, RP38, sizeof RP38, 60 * MS);
    ps_presence(true);
    run_for(4000 * MS);
    CHECK(status().session_state == SESSION_READY && status().lens_id_product == 8, "135: READY, LensType2 8");
    ps_frame(2, TAMRON07, sizeof TAMRON07, ps_now() + 1 * MS);   /* the Tamron's 0x07, unrequested */
    run_for(50 * MS);
    r0 = bsk_bench_refused();
    from = g_ps_n;
    CHECK(status().lens_id_product == 8, "135, then the Tamron's 0x07: LensType2 still 8 (0x%X)", status().lens_id_product);
    q = cmd(CMD_LENS_CUSTOM, 0x21);
    run_for(200 * MS);
    CHECK(custom_sent(from, 0x38, 0x51) && final_is(q, ACK_COMPLETED, E_OK, NULL) && bsk_bench_refused() == r0,
          "135, then the Tamron's 0x07: write 21 sent (40 50 38 51), COMPLETED, no refusal");
}

/* The ack queue (bsk_session.h): in order, and, outside the contract, the oldest lost. The acks are the refusals of a
 * goto in OFF (E_BUSY), one per submission. */
static void t_acks(void)
{
    bsk_ack_t a;
    bool order = true;
    uint32_t first = seq_n + 1;
    printf("acks: in order, in batches; queue full, the oldest lost\n");
    boot();
    for (int k = 0; k < 7; k++) {
        for (int j = 0; j < 3; j++) {
            bsk_cmd_t c = {.seq = ++seq_n, .op = CMD_FOCUS_GOTO, .arg = 20000};
            bsk_session_command(&c);
        }
        for (int j = 0; j < 3; j++) order = order && bsk_session_ack(&a) && a.seq == first++ && a.result == ACK_REJECTED &&
                                           a.reason == E_BUSY;
    }
    CHECK(order && !bsk_session_ack(&a), "21 refusals read three at a time: in order, nothing more");
    for (int j = 0; j < 10; j++) {
        bsk_cmd_t c = {.seq = ++seq_n, .op = CMD_FOCUS_GOTO, .arg = 20000};
        bsk_session_command(&c);
    }
    first = seq_n - 7;
    order = true;
    for (int j = 0; j < 8; j++) order = order && bsk_session_ack(&a) && a.seq == first++;
    CHECK(order && !bsk_session_ack(&a), "ten unread: the eight most recent remain");
}

/* ─────────────────────────── DEBUG: measuring real time ─────────────────────────── */

/* A VD edge dated `at`, pushed at the back of the scripted PHY's queue, unsorted. */
static void vd_back(uint64_t at)
{
    bsk_phy_event_t e = {.kind = BSK_PHY_VD, .t_us = at};
    ps_push_back(&e);
}

/* A PHY event dated before the previous one, counted by the SESSION with the largest gap (bsk_session_debug).
 * The board's PHY can push a frame dated at its processing before an edge dated earlier, at its interrupt; the scripted
 * PHY sorts its queue, ps_push_back puts the event at the back, unsorted. The session in OFF, D2 absent: VD edges,
 * which nothing reads in OFF (the loop stopped). Returned in the order 120, 110, 115 then 100 ms after T0: 110 before
 * 120, one, 10 ms; 115 after 110, nothing; 100 before 115, two, the largest gap 15 ms. Gaps computed by hand. */
static void t_ev_back(void)
{
    bsk_session_debug_t d;
    printf("DEBUG, L01-01: a PHY event dated before the previous one, counted, the largest gap\n");
    boot();
    vd_back(T0 + 120 * MS);
    vd_back(T0 + 110 * MS);
    ps_run(T0 + 130 * MS);
    bsk_session_step(T0 + 130 * MS);
    bsk_session_debug(&d);
    CHECK(d.ev_back == 1 && d.ev_back_us == 10000, "120 then 110 ms: one, 10000 µs (%lu, %lu µs)", (unsigned long)d.ev_back,
          (unsigned long)d.ev_back_us);
    vd_back(T0 + 115 * MS);                          /* step to step: the previous one is the previous step's */
    ps_run(T0 + 140 * MS);
    bsk_session_step(T0 + 140 * MS);
    bsk_session_debug(&d);
    CHECK(d.ev_back == 1 && d.ev_back_us == 10000, "115 after 110: nothing more (%lu, %lu µs)", (unsigned long)d.ev_back,
          (unsigned long)d.ev_back_us);
    vd_back(T0 + 100 * MS);
    ps_run(T0 + 150 * MS);
    bsk_session_step(T0 + 150 * MS);
    bsk_session_debug(&d);
    CHECK(d.ev_back == 2 && d.ev_back_us == 15000, "100 after 115: two, 15000 µs (%lu, %lu µs)", (unsigned long)d.ev_back,
          (unsigned long)d.ev_back_us);
    CHECK(status().session_state == SESSION_OFF && g_ps_n == 0, "nothing else: OFF, nothing on the wire");
    boot();
    bsk_session_debug(&d);
    CHECK(d.ev_back == 0 && d.ev_back_us == 0, "the board start (bsk_session_init): at zero");
}

/* At most 64 PHY events per step. The session in POWERING (D2 present at T0: the logic rail, the motor rail
 * expected at T0 + 50 ms); 70 backdated VD edges (ps_push_back), from T0 + 40 ms going back by 1 µs, each counted in
 * ev_back except the first: the stopped loop does nothing with them. The step at T0 + 100 ms processes 64 (63 counted)
 * and leaves the motor rail's deadline to the next one, behind the 6 that remain (69 counted). */
static void t_step_bound(void)
{
    bsk_session_debug_t d;
    long i;
    printf("M10: at most 64 PHY events per step, the rest and the deadlines at the next step\n");
    boot();
    ps_presence(true);
    bsk_session_step(T0);
    CHECK(status().session_state == SESSION_POWERING && act(0, PS_RAIL) >= 0, "POWERING, the logic rail");
    for (unsigned k = 0; k < 70; k++) vd_back(T0 + 40 * MS - k);
    ps_run(T0 + 100 * MS);
    bsk_session_step(T0 + 100 * MS);
    bsk_session_debug(&d);
    i = act((size_t)act(0, PS_RAIL) + 1, PS_RAIL);
    CHECK(d.ev_back == 63 && i < 0, "one step: 64 events (63 counted, %lu), the motor rail not yet", (unsigned long)d.ev_back);
    bsk_session_step(T0 + 100 * MS);
    bsk_session_debug(&d);
    i = act((size_t)act(0, PS_RAIL) + 1, PS_RAIL);
    CHECK(d.ev_back == 69 && i >= 0 && g_ps_log[i].rail == BSK_RAIL_MOTOR && g_ps_log[i].on,
          "the next step: the 6 remaining (69 counted, %lu), then the motor rail", (unsigned long)d.ev_back);
}

/* A frame of the pair only goes out in its window, at most 2 ms after its deadline, judged against the step's real
 * instant (bsk_session_step), not against the deadline that the SESSION sets when catching it up (run); outside its
 * window, the pair is dropped, without catch-up, and counted (pair_late, pair_late_us: the largest lateness when
 * dropping it). The 135 in READY, the loop at 60 Hz: V, the edge of the last 0x04 gone out (at V + 10100 µs); W, the
 * first edge after the current instant (V plus k times 16666 µs, the period of bsk_phy_vd(60) in the scripted PHY),
 * then W2, W3… every 16666 µs. The steps of run_to fall on each deadline: no lateness. Lateness computed by hand:
 *   - W served at the step of W + 10600: the 0x03 2000 µs after its deadline, in its window, the 0x04 500 µs: gone out;
 *   - W2 served at the step of W2 + 10601: the 0x03 2001 µs after, outside its window: neither 0x03 nor 0x04, a pair
 *     dropped;
 *   - W3: the 0x03 on time (run_to), the 0x04 at the step of W3 + 12500, 2400 µs after: the 0x03 gone out alone,
 *     dropped;
 *   - W4 and W5 pending at the step of W5 + 9000: the pair of W4, 17066 µs after (16666 + 9000 − 8600), dropped; only
 *     the 0x03 of W5 goes out, 400 µs after, and its 0x04 at its deadline;
 *   - W6 served at the step of W6 + 11100: the 0x03 2500 µs after, dropped; the largest lateness stays 17066 µs;
 *   - a step held back several periods: W7, W8, W9 and W10 pending at the step of W10 + 9000; the pairs of W7, W8 and
 *     W9 dropped (W7's 50398 µs after, 3 × 16666 + 9000 − 8600), no burst: only the 0x03 of W10 goes out, 400 µs after,
 *     and its 0x04 at its deadline. */
static void t_pair_late(void)
{
    bsk_session_debug_t d;
    uint64_t v = 0, w;
    size_t from;
    long i3, i4;
    printf("R2: the pair within its window (2 ms) or dropped, no catching up; only the most recent edge; pair_late\n");
    boot();
    lens_135();
    ps_presence(true);
    run_for(3000 * MS);
    CHECK(status().session_state == SESSION_READY, "READY");
    bsk_session_debug(&d);
    CHECK(d.pair_late == 0 && d.pair_late_us == 0, "one step at each deadline: no pair dropped (%lu, %lu µs)",
          (unsigned long)d.pair_late, (unsigned long)d.pair_late_us);
    for (size_t j = 0; j < g_ps_n && j < PS_LOG_CAP; j++)
        if (g_ps_log[j].kind == PS_SEND && g_ps_log[j].frame.msg[0] == 0x04) v = g_ps_log[j].t - 10100;
    for (w = v; w <= ps_now(); w += 16666) {}
    run_to(w - 1);                                   /* the previous edge's pair, on time */
    bsk_session_debug(&d);
    CHECK(v && d.pair_late == 0 && d.pair_late_us == 0, "up to edge W: no pair dropped");

    from = g_ps_n;
    ps_run(w + 10600);
    bsk_session_step(w + 10600);
    note_state(w + 10600);
    i3 = sent(from, 1, 0x03);
    i4 = sent(from, 1, 0x04);
    bsk_session_debug(&d);
    CHECK(i3 >= 0 && i4 > i3 && t_of(i4) == w + 10600 && d.pair_late == 0,
          "W, the 0x03 2000 µs after its deadline: within its window, the 0x03 and the 0x04 go out");

    w += 16666;
    from = g_ps_n;
    ps_run(w + 10601);
    bsk_session_step(w + 10601);
    note_state(w + 10601);
    bsk_session_debug(&d);
    CHECK(sent(from, 1, 0x03) < 0 && sent(from, 1, 0x04) < 0 && d.pair_late == 1 && d.pair_late_us == 2001,
          "W2, the 0x03 2001 µs after: outside its window, neither 0x03 nor 0x04; one pair dropped, 2001 µs (%lu, %lu µs)",
          (unsigned long)d.pair_late, (unsigned long)d.pair_late_us);

    w += 16666;
    from = g_ps_n;
    run_to(w + 8600);
    CHECK(sent(from, 1, 0x03) >= 0 && t_of(sent(from, 1, 0x03)) == w + 8600, "W3: the 0x03 at its deadline");
    from = g_ps_n;
    ps_run(w + 12500);
    bsk_session_step(w + 12500);
    note_state(w + 12500);
    bsk_session_debug(&d);
    CHECK(sent(from, 1, 0x04) < 0 && d.pair_late == 2 && d.pair_late_us == 2400,
          "W3, the 0x04 2400 µs after: dropped, the 0x03 gone out alone; two pairs dropped, 2400 µs (%lu, %lu µs)",
          (unsigned long)d.pair_late, (unsigned long)d.pair_late_us);

    w += 2 * 16666;
    from = g_ps_n;
    ps_run(w + 9000);
    bsk_session_step(w + 9000);
    note_state(w + 9000);
    bsk_session_debug(&d);
    i3 = sent(from, 1, 0x03);
    CHECK(i3 >= 0 && t_of(i3) == w + 9000 && sent((size_t)i3 + 1, 1, 0x03) < 0 && sent(from, 1, 0x04) < 0 &&
              d.pair_late == 3 && d.pair_late_us == 17066,
          "W4 and W5 pending: the pair of W4 dropped (17066 µs), a single 0x03, that of W5 (%lu, %lu µs)",
          (unsigned long)d.pair_late, (unsigned long)d.pair_late_us);
    run_to(w + 10100);
    i4 = sent(from, 1, 0x04);
    CHECK(i4 > i3 && t_of(i4) == w + 10100 && g_ps_log[i4].frame.seq == g_ps_log[i3].frame.seq,
          "then the 0x04 of W5 at its deadline, under the number of its 0x03");

    w += 16666;
    from = g_ps_n;
    ps_run(w + 11100);
    bsk_session_step(w + 11100);
    note_state(w + 11100);
    bsk_session_debug(&d);
    CHECK(sent(from, 1, 0x03) < 0 && d.pair_late == 4 && d.pair_late_us == 17066,
          "W6, the 0x03 2500 µs after: dropped; four pairs, the largest lateness still 17066 µs (%lu, %lu µs)",
          (unsigned long)d.pair_late, (unsigned long)d.pair_late_us);

    w += 4 * 16666;
    from = g_ps_n;
    ps_run(w + 9000);
    bsk_session_step(w + 9000);
    note_state(w + 9000);
    bsk_session_debug(&d);
    i3 = sent(from, 1, 0x03);
    CHECK(i3 >= 0 && t_of(i3) == w + 9000 && sent((size_t)i3 + 1, 1, 0x03) < 0 && sent(from, 1, 0x04) < 0 &&
              d.pair_late == 7 && d.pair_late_us == 50398,
          "W7 to W10 pending: three pairs dropped (50398 µs at most), a single 0x03, that of W10 (%lu, %lu µs)",
          (unsigned long)d.pair_late, (unsigned long)d.pair_late_us);
    run_to(w + 10100);
    i4 = sent(from, 1, 0x04);
    CHECK(i4 > i3 && t_of(i4) == w + 10100 && sent((size_t)i4 + 1, 1, 0x04) < 0, "then the 0x04 of W10 alone, at its deadline");
    boot();
    bsk_session_debug(&d);
    CHECK(d.pair_late == 0 && d.pair_late_us == 0, "the board start (bsk_session_init): at zero");
}

/* ─────────────────────────── the rails' FAULTs: the journal only ───────────────────────────
 * By design, the board reads FAULT and says so (one journal line per change, two counters in DEBUG), the
 * session does nothing with it. Two start-ups of the scripted 135, played at the same steps, one without FAULT, the
 * other with FAULTs raised with rails cut (OFF), during POWERING (both rails on: logic at T0, motor 50 ms after), in
 * READY: what the board does on the wire (frames, BODY_CS, rails, VD, lines) and its states are the same, instant for
 * instant — except the frame sequence, whose counter runs from the start of the program, not from the start-up. The
 * `* rail` lines and the expected counters are written by hand. */
static ps_act_t fault_ref[PS_LOG_CAP];
static size_t n_fault_ref;
static chg_t fault_chg[512];
static size_t n_fault_chg;

static bool same_act(const ps_act_t *a, const ps_act_t *b)
{
    if (a->kind != b->kind || a->t != b->t) return false;
    switch (a->kind) {
    case PS_SEND:
        return a->frame.cls == b->frame.cls && a->frame.len == b->frame.len && !memcmp(a->frame.msg, b->frame.msg, a->frame.len);
    case PS_RAIL:
        return a->rail == b->rail && a->on == b->on;
    case PS_VD:
        return a->hz == b->hz;
    default:
        return a->on == b->on;
    }
}

/* The start-up, at the same steps with or without FAULT; the journal's `* rail` lines in `rl` (at most 8, each under
 * 80 bytes), their count returned. */
static size_t fault_boot(bool faults, char rl[8][80])
{
    char b[400];
    uint32_t g;
    size_t n, k = 0;
    boot();
    lens_135();
    bsk_journal_init(ps_now);
    bsk_journal_set(false, false);
    bsk_journal_set(true, false);
    if (faults) {                                  /* OFF, rails never on: a brief assertion, then a drop */
        ps_rail_fault(BSK_RAIL_LOGIC, true);
        ps_rail_fault(BSK_RAIL_LOGIC, false);
    }
    ps_presence(true);
    run_for(70 * MS);                              /* POWERING, both rails on */
    if (faults) ps_rail_fault(BSK_RAIL_MOTOR, true);
    run_for(30 * MS);
    if (faults) ps_rail_fault(BSK_RAIL_MOTOR, false);
    run_for(2900 * MS);                            /* READY */
    if (faults) {
        ps_rail_fault(BSK_RAIL_MOTOR, true);
        ps_rail_fault(BSK_RAIL_MOTOR, false);
    }
    run_for(1000 * MS);
    while ((n = bsk_journal_take(b, sizeof b - 1, &g)) > 0) {
        b[n] = 0;
        if (g != bsk_journal_gen() || strncmp(b, "* rail ", 7)) continue;
        if (k < 8 && n < sizeof rl[k]) memcpy(rl[k], b, n + 1);
        k++;
    }
    bsk_journal_set(false, false);
    return k;
}

/* The two start-ups of this section, without and with FAULTs: the same wire and the same states, instant for instant;
 * the `* rail` lines and the DEBUG counters as written by hand. */
static void t_rail_fault_ignored(void)
{
    char rl[8][80], R[BSK_HOST_REPLY_MAX];
    size_t k, i, diff = 0;
    printf("rail FAULT: in the log and in DEBUG, nothing else; the session does the same without them\n");
    (void)fault_boot(false, rl);
    n_fault_ref = g_ps_n < PS_LOG_CAP ? g_ps_n : PS_LOG_CAP;
    memcpy(fault_ref, g_ps_log, n_fault_ref * sizeof fault_ref[0]);
    n_fault_chg = n_chg;
    memcpy(fault_chg, chg, n_chg * sizeof chg[0]);
    CHECK(status().session_state == SESSION_READY, "without FAULT: READY");

    k = fault_boot(true, rl);
    CHECK(g_ps_n == n_fault_ref, "with FAULT: as many actions on the wire (%zu, %zu without)", g_ps_n, n_fault_ref);
    for (i = 0; i < n_fault_ref && i < g_ps_n; i++) diff += !same_act(&g_ps_log[i], &fault_ref[i]);
    CHECK(diff == 0, "with FAULT: each action on the wire identical, at the same instant (%zu different)", diff);
    CHECK(n_chg == n_fault_chg && !memcmp(chg, fault_chg, n_chg * sizeof chg[0]),
          "with FAULT: the same states, at the same instants");
    CHECK(status().session_state == SESSION_READY && status().last_error == E_OK, "with FAULT: READY, no error");
    CHECK(k == 6, "six `* rail` lines (%zu)", k);
    if (k == 6) {
        CHECK(!strcmp(rl[0], "* rail 1000 logic fault cmd=off") && !strcmp(rl[1], "* rail 1000 logic ok cmd=off"),
              "OFF: the activation and the drop, rail cut: '%s', '%s'", rl[0], rl[1]);
        CHECK(!strcmp(rl[2], "* rail 1070 motor fault cmd=on") && !strcmp(rl[3], "* rail 1100 motor ok cmd=on"),
              "POWERING: rail on: '%s', '%s'", rl[2], rl[3]);
        CHECK(!strcmp(rl[4], "* rail 4000 motor fault cmd=on") && !strcmp(rl[5], "* rail 4000 motor ok cmd=on"),
              "READY: '%s', '%s'", rl[4], rl[5]);
    }
    bsk_host_init("2.0.0-dev", "poweron", ps_now);
    if (!bsk_host_line("DEBUG", R, sizeof R)) R[0] = 0;
    {
        static const char tail[] = " fault_motor=2 fault_logic=1 stack_sensor=0 nvs=ok heap_free=200000 heap_min=150000";
        /* then the sensor's stack, without it, the NVS healthy, and the heap of sim/stacks_sim.c */
        CHECK(strlen(R) > sizeof tail - 1 && !strcmp(R + strlen(R) - (sizeof tail - 1), tail),
              "DEBUG: two activations of the motor rail, one of the logic rail, before the sensor's stack: '%s'", R);
    }
}

/* ─────────────────────────── the handshake windows and the command under lag ───────────────────────────
 * The two windows that the handshake leaves the lens (handshake_ms, 500 ms, after BODY_CS raised then lowered again)
 * are counted from the real movement of BODY_CS, not from the historical time of the deadline that caused it; they
 * remain windows: a LENS_CS edge dated before their deadline is on time (t_lag_waits). A command submitted between two
 * steps (`p1` after `p0`, `b`) acts at its real instant, given by bsk_session_real as main.c does before HOST. The
 * responder does not do the handshake: LENS_CS is set by the test. The instants are written by hand: BODY_CS low at
 * T0 + 100 ms, its raise due at T0 + 115 ms; a step held back by 600 ms raises it at T0 + 715 ms (the journal counts in
 * ms from 0: T0 = 1000 ms). Counted from the deadline, a window opened by a step more than 500 ms late would fall due
 * within that step: `never_high` or `stuck_high` without the lens having had any time at all. */

/* The scripted PHY's journal entry of the `k`-th BODY_CS to `on` (k = 0: the first), -1 otherwise. */
static long body_cs(bool on, unsigned k)
{
    for (long i = act(0, PS_BODY_CS); i >= 0; i = act((size_t)i + 1, PS_BODY_CS))
        if (g_ps_log[i].on == on && k-- == 0) return i;
    return -1;
}

/* The 135, LENS_CS set by the test; the handshake open, the lines and BODY_CS low at T0 + 100 ms. */
static void hs_manual(void)
{
    hs_boot();
    lens_135();
    g_ps.handshake = false;
    ps_presence(true);
}

/* BODY_CS raised by a step held back by 600 ms, LENS_CS raised `x` after it (in µs, under 500 ms) then dropped 1.1 ms
 * after BODY_CS lowered again: the handshake succeeds, `lens_cs_up_us` equals `x`, and the line is dated at LENS_CS's
 * drop, `want`. */
static void hs_late_up(uint64_t x, const char *want)
{
    const char *l;
    size_t n;
    uint64_t up = T0 + 715 * MS;
    hs_manual();
    run_to(T0 + 115 * MS - 1);
    lag(up);
    ps_lens_cs(true, up + x);
    run_to(up + x + 3 * MS);
    ps_lens_cs(false, up + x + 3 * MS + 1100);
    run_for(1000 * MS);
    l = std_line(&n);
    CHECK(t_of(body_cs(true, 0)) == up && t_of(body_cs(false, 1)) == up + x + 3 * MS,
          "BODY_CS raised at the late step, T0 + 715 ms, lowered 3 ms after LENS_CS high (%llu µs after the raise)",
          (unsigned long long)(t_of(body_cs(false, 1)) - t_of(body_cs(true, 0))));
    CHECK(n == 1 && !strcmp(l, want), "LENS_CS raised %llu µs after BODY_CS raised by a step 600 ms late: '%s', "
          "expected '%s' (%zu)", (unsigned long long)x, l, want, n);
    CHECK(sent(0, 2, 0x01) >= 0 && t_of(sent(0, 2, 0x01)) >= up + x + 3 * MS + 1100, "the 0x01 after the drop of LENS_CS");
    bsk_journal_set(false, false);
}

/* The window for the rise of LENS_CS counted from BODY_CS actually raised: raised by a step 600 ms late, a LENS_CS up
 * 1.1 ms or 490 ms after it is on time (hs_late_up). LENS_CS never raised; BODY_CS raised on time (T0 + 115 ms), then
 * by a step held back by 600 ms (T0 + 715 ms), the following steps on time: lowered again 500 real ms after its raise,
 * `never_high` at that instant, then the 0x01. */
static void t_lag_hs_up(void)
{
    const char *l;
    size_t n;
    printf("handshake under lateness: the window for the LENS_CS raise counted from BODY_CS actually raised\n");
    hs_late_up(1100, "* std 1720 step=handshake result=ok lens_cs_up_us=1100");
    hs_late_up(490 * MS, "* std 2209 step=handshake result=ok lens_cs_up_us=490000");

    hs_manual();
    run_for(1000 * MS);
    l = std_line(&n);
    CHECK(t_of(body_cs(true, 0)) == T0 + 115 * MS && t_of(body_cs(false, 1)) == T0 + 615 * MS,
          "on time: BODY_CS raised at T0 + 115 ms, lowered 500 ms after (%llu µs)",
          (unsigned long long)(t_of(body_cs(false, 1)) - t_of(body_cs(true, 0))));
    CHECK(n == 1 && !strcmp(l, "* std 1615 step=handshake result=LENS_CS_never_high"), "on time: never_high ('%s', %zu)",
          l, n);
    CHECK(count_sent(0, T0 + 615 * MS, 0x01) == 0 && sent(0, 2, 0x01) >= 0, "on time: the 0x01 after the window");
    bsk_journal_set(false, false);

    hs_manual();
    run_to(T0 + 115 * MS - 1);
    lag(T0 + 715 * MS);
    run_for(1000 * MS);
    l = std_line(&n);
    CHECK(t_of(body_cs(true, 0)) == T0 + 715 * MS && t_of(body_cs(false, 1)) == T0 + 1215 * MS,
          "late: BODY_CS raised at T0 + 715 ms, lowered 500 real ms after (%llu µs)",
          (unsigned long long)(t_of(body_cs(false, 1)) - t_of(body_cs(true, 0))));
    CHECK(n == 1 && !strcmp(l, "* std 2215 step=handshake result=LENS_CS_never_high"),
          "late: never_high 500 ms after the actual raise ('%s', %zu)", l, n);
    CHECK(count_sent(0, T0 + 1215 * MS, 0x01) == 0 && sent(0, 2, 0x01) >= 0, "late: the 0x01 after the window");
    bsk_journal_set(false, false);
}

/* LENS_CS raised 1.1 ms after BODY_CS high (T0 + 116.1 ms); BODY_CS lowered again, on time, 3 ms after (T0 + 119.1 ms),
 * or by a step held back by 600 ms (T0 + 719.1 ms). LENS_CS dropped `y` after (in µs, under 500 ms): ok at its drop;
 * `y` zero: stayed high, `stuck_high` 500 real ms after BODY_CS lowered again. */
static void hs_late_down(uint64_t late, uint64_t y, const char *want)
{
    const char *l;
    size_t n;
    uint64_t down = T0 + 119 * MS + 100 + late;
    hs_manual();
    ps_lens_cs(true, T0 + 115 * MS + 1100);
    run_to(T0 + 119 * MS + 100 - 1);
    lag(down);
    if (y) ps_lens_cs(false, down + y);
    run_for(1000 * MS);
    l = std_line(&n);
    CHECK(t_of(body_cs(false, 1)) == down, "BODY_CS lowered at T0 + %llu µs", (unsigned long long)(down - T0));
    CHECK(n == 1 && !strcmp(l, want), "BODY_CS lowered %llu µs late, LENS_CS dropped %llu µs after (0: never): "
          "'%s', expected '%s' (%zu)", (unsigned long long)late, (unsigned long long)y, l, want, n);
    CHECK(count_sent(0, down + (y ? y : 500 * MS), 0x01) == 0 && sent(0, 2, 0x01) >= 0, "the 0x01 after the window");
    bsk_journal_set(false, false);
}

/* The window for the drop of LENS_CS counted from BODY_CS actually lowered (hs_late_down): lowered 600 ms late, a drop
 * 1.1 ms or 490 ms after it is on time; never dropped, `stuck_high` 500 real ms after BODY_CS lowered, on time or
 * late. */
static void t_lag_hs_down(void)
{
    printf("handshake under lateness: the window for the LENS_CS drop counted from BODY_CS actually lowered\n");
    hs_late_down(600 * MS, 1100, "* std 1720 step=handshake result=ok lens_cs_up_us=1100");
    hs_late_down(600 * MS, 490 * MS, "* std 2209 step=handshake result=ok lens_cs_up_us=1100");
    hs_late_down(0, 0, "* std 1619 step=handshake result=LENS_CS_stuck_high lens_cs_up_us=1100");
    hs_late_down(600 * MS, 0, "* std 2219 step=handshake result=LENS_CS_stuck_high lens_cs_up_us=1100");
}

/* `p1` after `p0` (OFF held, rails cut) and `b` in READY, through HOST, submitted 40 ms after the start of
 * the last step, the real instant given to the session as main.c does (bsk_session_real): the logic rail at that
 * instant, the motor rail 50 ms after it, the lines 50 ms after the motor rail, then the responder's handshake and
 * READY. Counted from the last step, the motor rail would follow the logic rail by only 10 ms. */
static void t_lag_attach(void)
{
    char r[BSK_HOST_REPLY_MAX];
    printf("delays under lateness: p1 after p0, and b, deposited 40 ms after the last step, 50 ms counted from the command\n");
    for (int k = 0; k < 2; k++) {
        const char *what = k ? "b in READY" : "p1 after p0";
        uint64_t t;
        boot();
        lens_135();
        bsk_host_init("2.0.0-dev", "poweron", ps_now);
        ps_presence(true);
        run_for(3000 * MS);
        CHECK(status().session_state == SESSION_READY, "%s: READY", what);
        if (!k) {
            HOST("p0", "ok");
            run_for(100 * MS);
            CHECK(status().session_state == SESSION_OFF, "p0: OFF");
        }
        t = ps_now() + 40 * MS;
        g_ps_n = 0;                                  /* the PHY's journal: this start-up only (gaps_hold) */
        g_ps.handshake = true;
        ps_run(t);
        bsk_session_real(t);
        HOST(k ? "b" : "p1", "ok");
        run_for(3000 * MS);
        gaps_hold(what, 1100);
        CHECK(t_of(rail_on(BSK_RAIL_LOGIC)) == t && t_of(rail_on(BSK_RAIL_MOTOR)) == t + 50 * MS &&
                  t_of(act(0, PS_LINES)) == t + 100 * MS,
              "%s: logic rail at the command, motor rail 50 ms after, lines 50 ms after it", what);
        CHECK(status().session_state == SESSION_READY, "%s: READY", what);
    }
}

/* ─────────────────────────── lens_rx only publishes valid values ─────────────────────────── */

/* The aperture read back in the 0x05, offsets 0-1. */
static void ap05(uint16_t code)
{
    g_ps.m05[1] = (uint8_t)code;
    g_ps.m05[2] = (uint8_t)(code >> 8);
}

/* The USB link the LED reads: present, as this suite plays no warning. */
static bool link_up(void) { return true; }

/* The LED's highest intensity during `us`, evaluated every 10 ms (the board's rate) on the session's snapshot. */
static uint16_t led_peak(uint64_t us)
{
    uint16_t peak = 0, v;
    uint64_t end = ps_now() + us;
    bsk_status_t st;
    while (ps_now() < end) {
        run_for(10 * MS);
        st = status();
        v = bsk_led_eval(&st, ps_now());
        if (v > peak) peak = v;
    }
    return peak;
}

/* An aperture read back in the 0x05 outside the domain the board converts, 0x0E00 to 0x2000 inclusive (bsk_contract.h),
 * is unknown: aperture_current at 0, `o` -> `er link aperture`, `a+1` -> `er nocap ap`, and the LED sees no
 * aperture change. Test codes: 0x0DFF (the domain - 1), 0x2001 (+ 1), 0xFFFF; at the bounds, 0x0E00 and 0x2000, known,
 * `o` clamps them to the 135's range, BF 11 / 00 19: f/1.8 and f/22 (t_aperture_unknown of test_host). The traces' 135
 * reads back B2 11 (dump05:7). The LED (led.c, at the top): in READY, the breathing does not exceed 5000; the pattern
 * of an aperture change is at 10000 for 80 ms, the only one at 10000 here (position still, no mark gesture); the steady
 * "ON" of its start-up lasts 990 ms. An aperture change seen therefore reads as a peak of 10000. */
static void t_aperture_domain(void)
{
    char r[BSK_HOST_REPLY_MAX];
    uint16_t peak;
    printf("an aperture read back outside the range: unknown, o -> er link aperture, the LED sees no change in it\n");
    boot();
    lens_135();
    ps_presence(true);
    run_for(3000 * MS);
    bsk_host_init("2.0.0-dev", "poweron", ps_now);
    CHECK(status().session_state == SESSION_READY && status().aperture_current == 0x11B2, "READY, read back B2 11 (0x%04X)",
          status().aperture_current);
    bsk_led_init(ps_now(), link_up);
    (void)led_peak(1100 * MS);
    ap05(0x14F9);
    peak = led_peak(300 * MS);
    CHECK(peak == 10000 && status().aperture_current == 0x14F9, "read back 0x14F9, a change: the pattern, 10000 (%u)", peak);
    for (const uint16_t *c = (const uint16_t[]){0x0DFF, 0x2001, 0xFFFF, 1}; *c != 1; c++) {
        ap05(0x11B2);
        (void)led_peak(300 * MS);
        ap05(*c);
        peak = led_peak(300 * MS);
        CHECK(status().aperture_current == 0, "read back 0x%04X: unknown, published 0 (0x%04X)", *c, status().aperture_current);
        CHECK(peak < 10000, "read back 0x%04X: no aperture pattern (%u)", *c, peak);
        HOST("o", "er link aperture");
        HOST("a+1", "er nocap ap");
    }
    ap05(0x0E00);
    run_for(50 * MS);
    CHECK(status().aperture_current == 0x0E00, "read back 0x0E00: known (0x%04X)", status().aperture_current);
    HOST("o", "1.8");
    ap05(0x2000);
    run_for(50 * MS);
    CHECK(status().aperture_current == 0x2000, "read back 0x2000: known (0x%04X)", status().aperture_current);
    HOST("o", "22.0");
}

/* The aperture the ring publishes (offsets 17-19 of the 0x05) outside the domain is unknown: not taken as a
 * setpoint, the 0x03 keeps the last one taken, 0x1457; back at 0x1457, it is not a change; at the domain's bounds,
 * taken, clamped to the 135's range, BF 11 / 00 19. Test codes, as in t_aperture_domain; the gesture, as in
 * t_ring_aperture. */
static void t_ring_domain(void)
{
    printf("ring in aperture role: an aperture published outside the range is not a setpoint\n");
    boot();
    lens_135();
    ps_presence(true);
    run_for(3000 * MS);
    CHECK(status().session_state == SESSION_READY && status().ring == RING_APERTURE, "READY, ring on aperture");
    g_ps.m05[20] = 0x01;
    g_ps.m05[18] = 0x00;
    g_ps.m05[19] = 0x14;
    run_for(20 * MS);
    g_ps.m05[18] = 0x57;
    run_for(20 * MS);
    CHECK(setpoint(0x1457), "published 0x1457: taken");
    for (const uint16_t *c = (const uint16_t[]){0x0DFF, 0x2001, 0xFFFF, 1}; *c != 1; c++) {
        g_ps.m05[18] = (uint8_t)*c;
        g_ps.m05[19] = (uint8_t)(*c >> 8);
        run_for(20 * MS);
        CHECK(setpoint(0x1457), "published 0x%04X: not taken, the setpoint stays 57 14", *c);
    }
    g_ps.m05[18] = 0x57;
    g_ps.m05[19] = 0x14;
    run_for(20 * MS);
    CHECK(setpoint(0x1457), "back to 0x1457: the same, nothing");
    g_ps.m05[18] = 0x00;
    g_ps.m05[19] = 0x0E;
    run_for(20 * MS);
    CHECK(setpoint(0x11BF), "published 0x0E00: taken, clamped to the minimum of the span, BF 11");
    g_ps.m05[18] = 0x00;
    g_ps.m05[19] = 0x20;
    run_for(20 * MS);
    CHECK(setpoint(0x1900), "published 0x2000: taken, clamped to the maximum of the span, 00 19");
}

/* A 0x08 range whose minimum exceeds its maximum is unknown, like a range outside the domain (t_aperture_absurd):
 * the traces' 135 whose response to the 0x08 carries 00 19 / BF 11 (0x1900, 0x11BF: its range, inverted). Expected:
 * neither range nor CAP_APERTURE; the starting setpoint stays f/1.8, B2 11 (clamped to it, it would be BF 11); `a`,
 * `a5.6`, `o` -> `er nocap ap`; CMD_APERTURE_SET, E_NOCAP. Likewise, through HOST, a range that an out-of-domain code
 * makes unknown (the case of t_aperture_unknown of test_host): 00 00 / BF 11,
 * FF 0D / 00 19, BF 11 / 01 20, BF 11 / FF FF. A single-code range, 00 14 / 00 14 (f/4), is a range: `a` -> 4.0-4, the
 * starting setpoint 00 14. The domain's bounds, 00 0E / 00 20: `a` -> 0.5-256. */
static void t_aperture_inverted(void)
{
    static const uint8_t bad[][6] = {{0x08, 0x00, 0x19, 0xBF, 0x11, 0x00}, {0x08, 0x00, 0x00, 0xBF, 0x11, 0x00},
                                     {0x08, 0xFF, 0x0D, 0x00, 0x19, 0x00}, {0x08, 0xBF, 0x11, 0x01, 0x20, 0x00},
                                     {0x08, 0xBF, 0x11, 0xFF, 0xFF, 0x00}};
    char r[BSK_HOST_REPLY_MAX];
    bsk_status_t st;
    uint32_t q;
    size_t from;
    printf("a 0x08 span inverted, or outside the range: unknown, through HOST; a span of a single code, known\n");
    for (size_t k = 0; k < sizeof bad / sizeof bad[0]; k++) {
        boot();
        lens_135();
        ps_answer(0x08, bad[k], sizeof bad[k], 5 * MS);
        ps_presence(true);
        run_for(3000 * MS);
        bsk_host_init("2.0.0-dev", "poweron", ps_now);
        st = status();
        CHECK(st.session_state == SESSION_READY && count_sent(0, UINT64_MAX, 0x08) == 1 &&
                  !(st.capabilities & CAP_APERTURE) && st.aperture_min == 0 && st.aperture_max == 0,
              "span 0x%02X%02X-0x%02X%02X: READY, the 0x08 sent once, no span (0x%04X, 0x%04X)", bad[k][2],
              bad[k][1], bad[k][4], bad[k][3], st.aperture_min, st.aperture_max);
        CHECK(ap03_all(0, 0x11B2), "span 0x%02X%02X-0x%02X%02X: the initial setpoint, B2 11", bad[k][2], bad[k][1],
              bad[k][4], bad[k][3]);
        from = g_ps_n;
        HOST("a", "er nocap ap");
        HOST("a5.6", "er nocap ap");
        HOST("o", "er nocap ap");
        q = cmd(CMD_APERTURE_SET, 0x14F9);
        CHECK(acks_are(q, 1, ACK_REJECTED, E_NOCAP) && setpoint(0x11B2) && g_ps_n > from,
              "CMD_APERTURE_SET: E_NOCAP, the setpoint unchanged");
    }
    boot();
    lens_135();
    ps_answer(0x08, (const uint8_t[]){0x08, 0x00, 0x14, 0x00, 0x14, 0x00}, 6, 5 * MS);
    ps_presence(true);
    run_for(3000 * MS);
    bsk_host_init("2.0.0-dev", "poweron", ps_now);
    st = status();
    CHECK(st.session_state == SESSION_READY && (st.capabilities & CAP_APERTURE) && st.aperture_min == 0x1400 &&
              st.aperture_max == 0x1400 && ap03_all(0, 0x1400),
          "span 0x1400-0x1400: a span, the initial setpoint 00 14 (0x%04X, 0x%04X)", st.aperture_min, st.aperture_max);
    HOST("a", "4.0-4");
    ps_answer(0x08, (const uint8_t[]){0x08, 0x00, 0x0E, 0x00, 0x20, 0x00}, 6, 5 * MS);
    (void)cmd(CMD_ATTACH, 0);
    run_for(3000 * MS);
    CHECK(status().session_state == SESSION_READY && status().aperture_min == 0x0E00 && status().aperture_max == 0x2000,
          "range 0x0E00-0x2000: known (0x%04X, 0x%04X)", status().aperture_min, status().aperture_max);
    HOST("a", "0.5-256");
}

/* 0x06 limits that, narrowed by 5 steps, do not form a non-empty interval in 0..65535 are unknown, as without a
 * 0x06, and the position stays published: limits_valid false, focus_min and focus_max at 0; position_valid, 20000;
 * CAP_LIMITS_REPORTED kept (a 0x06 read: the LED reads the measured position from it). `r` -> `er link limits`; `f` and
 * `:GP#` return the position (20000 = 0x4E20, `4E20#`); `f0`, `f20000`, `m20000`, `js` -> `er range limits`;
 * CMD_SET_MARK 0 -> E_LIMIT (0 and 0, the published unknown limits, are not limits). Test published limits: 100 / 105
 * (105 / 100, inverted), 0 / 3 (the high one at -2, below 0), 65533 / 65535 (the low one at 65538, beyond 65535).
 * 100 / 110: 105 / 105, a single step, valid. Then the 0x06 stopped (2 s, the loss duration, the 0x05 running): unknown
 * too. */
static void t_limits_invalid(void)
{
    static const uint16_t C[][2] = {{100, 105}, {0, 3}, {65533, 65535}};
    char r[BSK_HOST_REPLY_MAX];
    bsk_status_t st;
    printf("limits invalid after the margin: unknown, r -> er link limits, the position published, every target refused\n");
    boot();
    lens_135();
    ps_presence(true);
    run_for(3000 * MS);
    bsk_host_init("2.0.0-dev", "poweron", ps_now);
    HOST("r", "13878-30733");
    for (size_t k = 0; k < sizeof C / sizeof C[0]; k++) {
        set_limits(C[k][0], C[k][1]);
        set_pos(20000);
        run_for(100 * MS);
        st = status();
        CHECK(st.session_state == SESSION_READY && st.position_valid && st.focus_position == 20000 && !st.limits_valid &&
                  st.focus_min == 0 && st.focus_max == 0 && (st.capabilities & CAP_LIMITS_REPORTED),
              "limits published %u / %u: unknown, at 0 (%d / %d), the position 20000 published (%d)", C[k][0], C[k][1],
              (int)st.focus_min, (int)st.focus_max, (int)st.focus_position);
        HOST("r", "er link limits");
        HOST("f", "20000");
        HOST(":GP", "4E20#");
        HOST("f0", "er range limits");
        HOST("f20000", "er range limits");
        HOST("m20000", "er range limits");
        HOST("js", "er range limits");
        MARK_AT(0, E_LIMIT);
        CHECK(status().motion_state == MOTION_IDLE && !status().mark_valid, "limits published %u / %u: nothing in flight, no mark",
              C[k][0], C[k][1]);
    }
    set_limits(100, 110);
    run_for(100 * MS);
    CHECK(status().limits_valid && status().focus_min == 105 && status().focus_max == 105, "limits published 100 / 110: 105 / 105");
    HOST("r", "105-105");
    set_limits(13873, 30738);
    run_for(100 * MS);
    HOST("r", "13878-30733");
    g_ps.n06 = 0;
    run_for(2500 * MS);
    st = status();
    CHECK(st.session_state == SESSION_READY && !st.position_valid && !st.limits_valid, "0x06 stopped: neither position nor limits");
    HOST("r", "er link limits");
    MARK_AT(0, E_LIMIT);
}

/* The end-of-start-up return, the barrel button and `jg` on invalid limits: refused, as without a 0x06. Mark 0,
 * direction unknown, stored under the 135's key (KEY135); the 0x06 limits published as 100 / 105 (105 / 100 narrowed)
 * from the first 0x06. Expected: READY, mark 0 read back, no 0x1D sent (the return does not start); a short press: the
 * button's goto refused, E_LIMIT, no 0x1D; `jg` -> `er range limits` (PROTOCOL.md: the limits apply to every goto, `jg`
 * included; unknown, none is admitted), no 0x1D. */
static void t_limits_invalid_boot(void)
{
    char r[BSK_HOST_REPLY_MAX];
    uint16_t t[4];
    printf("limits invalid at start: no return to the mark, no button goto, no jg\n");
    boot();
    store_sim_poke(KEY135, 0);
    lens_135();
    set_limits(100, 105);
    g_ps.flow = true;
    ps_presence(true);
    run_for(2000 * MS);
    CHECK(status().session_state == SESSION_READY && status().mark_valid && status().mark_position == 0 &&
              !status().limits_valid && targets_1d(0, t, 4) == 0,
          "READY, the mark 0 read back, limits unknown, no 0x1D: the return does not start");
    press_for(300);
    CHECK(board_acks() == 1 && ACKS[n_acks - 1].a.seq == BSK_SEQ_BOARD && ACKS[n_acks - 1].a.result == ACK_REJECTED &&
              ACKS[n_acks - 1].a.reason == E_LIMIT && targets_1d(0, t, 4) == 0,
          "the button goto: ACK_REJECTED, E_LIMIT, no 0x1D");
    bsk_host_init("2.0.0-dev", "poweron", ps_now);
    /* `jg` judged in READY, nothing in flight: its refusal then comes only from the limits' admission. The code this
     * check holds is already reached there; an admission that let mark 0 through (a mutant of motion_admit that reads
     * l->have06 for l->lim) also lets the return start, and `jg` would reply `er busy boot` during that return instead
     * of stating its admission. */
    for (uint64_t t0 = ps_now(); !(status().session_state == SESSION_READY && status().motion_state == MOTION_IDLE) &&
                                 ps_now() < t0 + 60000 * MS;)
        run_for(100 * MS);
    HOST("jg", "er range limits");
    run_for(100 * MS);
    CHECK(status().motion_state == MOTION_IDLE && targets_1d(0, t, 4) == 0, "jg: nothing in flight, no 0x1D");
}

/* ─────────────────────────── the button and the mark across a short or lost 0x05 ─────────────────────────── */

/* A press of `press_ms`, observation interrupted `at_ms` after the press for `len_ms`, in the manner `br`:
 *   (i) the 0x05 lost, the 0x06 running (n05 at 0);
 *   (ii) 40-byte 0x05s, read without offset 64;
 *   (iii) the 0x05 lost, as in (i), long enough (len_ms ≥ 2 s) for it to go stale.
 * The release falls within the interruption or after the recovery, depending on the durations; then 100 ms. */
static void btn_cut(int br, uint32_t press_ms, uint32_t at_ms, uint32_t len_ms)
{
    uint16_t full = g_ps.n05;
    uint64_t t0 = ps_now();
    btn(true);
    run_to(t0 + (uint64_t)at_ms * MS);
    g_ps.n05 = br == 2 ? 40 : 0;
    if (press_ms < at_ms + len_ms) {
        run_to(t0 + (uint64_t)press_ms * MS);
        btn(false);
        run_to(t0 + (uint64_t)(at_ms + len_ms) * MS);
        g_ps.n05 = full;
    } else {
        run_to(t0 + (uint64_t)(at_ms + len_ms) * MS);
        g_ps.n05 = full;
        run_to(t0 + (uint64_t)press_ms * MS);
        btn(false);
    }
    run_for(100 * MS);
}

/* A 1.5 s press whose 0x05s of `k` pairs, 0.3 s after the press, are `len` bytes long (0: lost); then 100 ms. The
 * responder sends the 0x05 at each 0x04 received: k pairs counted on the 0x04s sent. */
static void btn_cut_n(uint16_t len, size_t k)
{
    uint16_t full = g_ps.n05;
    uint64_t t0 = ps_now(), t1;
    btn(true);
    run_to(t0 + 300 * MS);
    t1 = ps_now();
    g_ps.n05 = len;
    while (count_sent(t1 + 1, ps_now() + 1, 0x04) < k) run_for(1 * MS);
    g_ps.n05 = full;
    run_to(t0 + 1500 * MS);
    btn(false);
    run_for(100 * MS);
}

/* A press whose observation is interrupted — a 0x05 read without offset 64, or more than 100 ms between two 0x05s
 * that carry it (PROTOCOL.md § 2, line `j`) — is forgotten until its release: no NVS write, no button goto, and its
 * release in the journal, `* btn … result=ignore why=lost`. The threshold, on the responder's stream (one pair per VD,
 * 16 666 µs): five 0x05s lost in a row leave 99 996 µs between two 0x05s, not an interruption, the 1.5 s press served;
 * six leave 116 662, it is forgotten; a single 40-byte 0x05 interrupts it (btn_cut_n). Three branches (btn_cut), each
 * with three presses, expected values written by hand:
 *   a. 0.2 s, released during the interruption, which starts 0.1 s after the press and lasts 1.5 s (2.5 s for iii): the
 *      release is only seen at the recovery, 1.6 s (2.6 s) after the press; measured across the interruption, it is a
 *      long press, the mark rewritten instead of going to it (the hazard: 0.2 s read as 1 to 3 s);
 *   b. 1.5 s (3.5 s for iii), interrupted 0.3 s after the press for 0.3 s (2.5 s), held across and released after the
 *      recovery: its seen duration would be that of a long press, and the button still down at the recovery is not a
 *      new press;
 *   c. 5 s, interrupted likewise: `why=lost`, not `press=held`;
 * then a long 1.5 s press without interruption: served, `press=long result=ok`, the mark stored (pressed again). The
 * session stays READY: the 0x06 runs, and the short 0x05s re-arm the loss. Mark 14623 stored, at rest at 16000
 * (mark_bench). */
static void t_btn_lost(void)
{
    static const struct {
        int         br;
        uint32_t    press_ms, at_ms, len_ms;
        const char *subject;
    } C[] = {
        {1, 200, 100, 1500, "(i) 0.2 s, released for 1.5 s without 0x05"},
        {1, 1500, 300, 300, "(i) 1.5 s, 0.3 s without 0x05 at 0.3 s"},
        {1, 5000, 300, 300, "(i) 5 s, 0.3 s without 0x05 at 0.3 s"},
        {2, 200, 100, 1500, "(ii) 0.2 s, released for 1.5 s of 40-byte 0x05"},
        {2, 1500, 300, 300, "(ii) 1.5 s, 0.3 s of 40-byte 0x05 at 0.3 s"},
        {2, 5000, 300, 300, "(ii) 5 s, 0.3 s of 40-byte 0x05 at 0.3 s"},
        {3, 200, 100, 2500, "(iii) 0.2 s, released for 2.5 s without 0x05 (expiry)"},
        {3, 3500, 300, 2500, "(iii) 3.5 s, 2.5 s without 0x05 at 0.3 s (expiry)"},
        {3, 5000, 300, 2500, "(iii) 5 s, 2.5 s without 0x05 at 0.3 s (expiry)"},
    };
    char r[BSK_HOST_REPLY_MAX];
    printf("button: a press whose observation is interrupted is forgotten, why=lost; nothing written, nothing moves\n");
    for (size_t i = 0; i < sizeof C / sizeof C[0]; i++) {
        uint32_t w0;
        size_t b0;
        uint64_t t0;
        mark_bench(r, sizeof r);
        jdrain();
        w0 = g_store_sim.writes;
        b0 = board_acks();
        t0 = ps_now();
        btn_cut(C[i].br, C[i].press_ms, C[i].at_ms, C[i].len_ms);
        jdrain();
        CHECK(status().session_state == SESSION_READY && g_store_sim.writes == w0 && board_acks() == b0 &&
                  count_sent(t0, ps_now() + 1, 0x1D) == 0 && status().mark_position == 14623,
              "%s: READY, nothing written (%u), no button goto, no 0x1D, the mark 14623 (%ld)", C[i].subject,
              (unsigned)(g_store_sim.writes - w0), (long)status().mark_position);
        CHECK(jcount("* btn ") == 1 && jcount(" result=ignore why=lost") == 1, "%s: '* btn <t> press=… result=ignore "
              "why=lost', alone (%zu: '%s')", C[i].subject, jcount("* btn "), n_jl ? JL[n_jl - 1] : "");
        press_for(1500);
        jdrain();
        CHECK(jcount("* btn ") == 1 && jcount(" press=long result=ok") == 1 && g_store_sim.writes == w0 + 1 &&
                  status().mark_position == 16000,
              "%s, then a 1.5 s press: served, the mark 16000 (%zu, %ld)", C[i].subject, jcount("* btn "),
              (long)status().mark_position);
        bsk_journal_set(false, false);
    }
    {
        static const struct {
            uint16_t    len;
            size_t      k;
            bool        lost;
            const char *subject;
        } B[] = {
            {0, 5, false, "1.5 s, five 0x05 lost at 0.3 s (99 996 µs)"},
            {0, 6, true, "1.5 s, six 0x05 lost at 0.3 s (116 662 µs)"},
            {40, 1, true, "1.5 s, one 40-byte 0x05 at 0.3 s"},
        };
        for (size_t i = 0; i < sizeof B / sizeof B[0]; i++) {
            uint32_t w0;
            mark_bench(r, sizeof r);
            jdrain();
            w0 = g_store_sim.writes;
            btn_cut_n(B[i].len, B[i].k);
            jdrain();
            if (B[i].lost)
                CHECK(jcount("* btn ") == 1 && jcount(" result=ignore why=lost") == 1 && g_store_sim.writes == w0 &&
                          status().mark_position == 14623,
                      "%s: forgotten, why=lost, nothing written (%zu: '%s')", B[i].subject, jcount("* btn "), n_jl ? JL[n_jl - 1] : "");
            else
                CHECK(jcount("* btn ") == 1 && jcount(" press=long result=ok") == 1 && g_store_sim.writes == w0 + 1 &&
                          status().mark_position == 16000,
                      "%s: served, the mark 16000 (%zu: '%s')", B[i].subject, jcount("* btn "), n_jl ? JL[n_jl - 1] : "");
            bsk_journal_set(false, false);
        }
    }
}

/* Regular short 0x05s do not refresh what they do not carry. The traces' 135 (SRC_T05): offset 62 at 01 (mf=0),
 * offset 64 at 00 (oss=0), the ring on aperture (ring=ap). Expected, by hand, read in `t` (PROTOCOL.md § 5: `-` not
 * published by the last 0x05 read): 64-byte 0x05s (offset 62, not offset 64) -> mf=0 oss=-; 40-byte -> mf=- oss=-; the
 * ring's role kept (§ 7: the last one), ring=ap; the session READY (the short 0x05s are read: the loss is not
 * detected); the full 0x05 back -> mf=0 oss=0. */
static void t_05_short_fields(void)
{
    char r[BSK_HOST_REPLY_MAX];
    uint16_t full;
    printf("regular short 0x05: mf and oss not published when the 0x05 read no longer carries them; the ring's role kept\n");
    ready_motor();
    bsk_host_init("2.0.0-dev", "poweron", ps_now);
    full = g_ps.n05;
    CHECK(bsk_host_line("t", r, sizeof r) && strstr(r, " mf=0 oss=0 ring=ap"), "full 0x05: mf=0 oss=0 ring=ap ('%s')", r);
    g_ps.n05 = 64;
    run_for(500 * MS);
    CHECK(bsk_host_line("t", r, sizeof r) && strstr(r, " mf=0 oss=- ring=ap"), "64-byte 0x05: mf=0 oss=- ring=ap ('%s')",
          r);
    g_ps.n05 = 40;
    run_for(3000 * MS);
    CHECK(status().session_state == SESSION_READY && bsk_host_line("t", r, sizeof r) && strstr(r, " mf=- oss=- ring=ap"),
          "40-byte 0x05, 3 s: READY, mf=- oss=- ring=ap ('%s')", r);
    g_ps.n05 = full;
    run_for(50 * MS);
    CHECK(bsk_host_line("t", r, sizeof r) && strstr(r, " mf=0 oss=0 ring=ap"), "full 0x05 back: mf=0 oss=0 ring=ap "
          "('%s')", r);
}

/* `js` awaits its write (the store held, `hold`) during a press; the result is returned just before the 0x05 that
 * carries both the press's release, 1.5 s (long), and a nominal focal length of 1550, 155 mm: in that step, mark_frame
 * sees the key change and collects the result of `js`, then the long release is handled. Expected, by hand: `js`
 * replies `ok`, at most 2 s after its line (PROTOCOL.md § 2, line `j`); the long press refused, `* btn … press=long
 * result=er why=busy`, nothing it submits; the write of `js` stored under the 135's key (KEY135), 16000 increasing, one
 * set counted, and read back on the return to 135 mm (A -> B -> A). Then: a following long press served; CMD_SET_MARK
 * at its deadline, ACK_FAILED E_STORE, then its late result stored, published and counted without a second ack; a long
 * press afterwards served (the result read with no requester). */
static void t_mark_c02(void)
{
    char r[BSK_HOST_REPLY_MAX];
    uint64_t t = 0, t_js;
    uint32_t w0, v = 0, q;
    size_t from;
    bsk_status_t s;
    printf("mark: js pending, its reply collected with a key change in the step of a long-press release: js ok, "
           "the long press er busy\n");
    mark_bench(r, sizeof r);
    jdrain();
    btn(true);
    run_for(500 * MS);
    g_store_sim.hold = true;
    w0 = g_store_sim.writes;
    t_js = ps_now();
    CHECK(host_later("js", r, sizeof r), "js, the write held: the reply waits");
    CHECK(!later_by(t_js + 1000 * MS, r, sizeof r, &t), "1 s: still no reply");
    btn(false);
    g_ps.m05[27] = (uint8_t)1550;
    g_ps.m05[28] = (uint8_t)(1550 >> 8);
    from = g_ps_n;
    while (sent(from, 1, 0x04) < 0 && ps_now() < t_js + 1100 * MS) CHECK(!later_by(ps_now() + 1 * MS, r, sizeof r, &t),
                                                                          "no reply before the 0x04");
    CHECK(sent(from, 1, 0x04) >= 0, "the 0x04 whose 0x05 carries the release and the focal length 1550 has gone out");
    store_sim_flush();                              /* the result of js, returned before this 0x05 */
    CHECK(later_by(t_js + 2000 * MS, r, sizeof r, &t) && !strcmp(r, "ok"), "js: ok, %lld µs after its line ('%s')",
          (long long)(t - t_js), r);
    jdrain();
    CHECK(jcount("* btn ") == 1 && jcount(" press=long result=er why=busy") == 1 && g_store_sim.writes == w0 + 1,
          "the long press, released in this step: '* btn <t> press=long result=er why=busy', nothing deposited (%zu, %u)",
          jcount("* btn "), (unsigned)(g_store_sim.writes - w0));
    CHECK(store_sim_peek(KEY135, &v) && v == (16000u | 1u << 16) && status().mark_sets == 2,
          "the write of js stored under the 135's key: 16000 increasing, one more write (0x%X, %u)", v, status().mark_sets);
    store_sim_flush();                              /* the read of the 155 mm key */
    run_for(20 * MS);
    HOST("j", "-");
    focal(1350);
    store_sim_flush();
    run_for(20 * MS);
    HOST("j", "16000");
    g_store_sim.hold = false;

    press_for(1500);
    jdrain();
    CHECK(jcount(" press=long result=ok") == 1 && g_store_sim.writes == w0 + 2 && status().mark_sets == 3,
          "the next long press: served, one more write (%u)", status().mark_sets);

    g_store_sim.hold = true;
    q = cmd(CMD_SET_MARK, 17000);
    run_for(2020 * MS);
    CHECK(final_is(q, ACK_FAILED, E_STORE, NULL), "CMD_SET_MARK 17000 held: at 2 s, ACK_FAILED E_STORE");
    store_sim_flush();
    run_for(20 * MS);
    s = status();
    CHECK(final_is(q, ACK_FAILED, E_STORE, NULL) && s.mark_valid && s.mark_position == 17000 && s.mark_sets == 4,
          "its late result: stored, 17000 published, counted, without a second ack (%ld, %u)", (long)s.mark_position,
          s.mark_sets);
    g_store_sim.hold = false;
    press_for(1500);
    jdrain();
    CHECK(jcount(" press=long result=ok") == 1 && status().mark_position == 16000 && status().mark_sets == 5,
          "a long press afterwards: served, the mark 16000 (%ld, %u)", (long)status().mark_position, status().mark_sets);
    bsk_journal_set(false, false);
}

/* ─────────────────────────── stillness observed without a gap ─────────────────────────── */

/* The scripted motor, and a gap in the stream from `from` to `to`: at the 0x04s of that interval, the lens is silent
 * (`only06` false: neither 0x05 nor 0x06, still is not called during it) or returns only its 0x05s (`only06`: still is
 * called, with no new 0x06). `t_back`: the instant of the first 0x06 returned after it (3 ms after its 0x04,
 * FLOW_06_US). */
static struct { bool only06; uint64_t from, to, t_back; } GAP;

static void gap_hook(const bsk_frame_t *f, uint64_t t)
{
    bool in = t >= GAP.from && t < GAP.to;
    motor(f, t);
    if (f->cls != 1 || f->msg[0] != 0x04) return;
    g_ps.flow = !in || GAP.only06;
    if (in && GAP.only06) g_ps.n06 = 0;
    if (!in && t >= GAP.to && !GAP.t_back) GAP.t_back = t + 3 * MS;
}

/* The scripted motor placed on the lens at `pos`, the gap set later (none until then). */
static void gap_motor(int32_t pos)
{
    memset(&M, 0, sizeof M);
    M.pos = pos;
    memset(&GAP, 0, sizeof GAP);
    GAP.from = GAP.to = UINT64_MAX;
    g_ps.on_send = gap_hook;
}

/* The gap, from `from` to `from` + 500 ms: more than the 100 ms that make it one (still.c, six periods of the 0x06 of
 * 195_samyang.txt), less than the 2 s of a stream loss (lost_ms). */
static void gap_for(uint64_t from, uint64_t us, bool only06)
{
    GAP.only06 = only06;
    GAP.from = from;
    GAP.to = from + us;
    GAP.t_back = 0;
}

static void gap_at(uint64_t from, bool only06) { gap_for(from, 500 * MS, only06); }

/* The first 0x1D sent (in a 0x04) from `t` on, 0 otherwise. */
static uint64_t t_1d_after(uint64_t t)
{
    for (size_t i = 0; i < g_ps_n && i < PS_LOG_CAP; i++) {
        const bsk_frame_t *f = &g_ps_log[i].frame;
        if (g_ps_log[i].kind == PS_SEND && g_ps_log[i].t >= t && f->msg[0] == 0x04 && f->len == 19 && f->msg[14] == 0x1D)
            return g_ps_log[i].t;
    }
    return 0;
}

/* The stillness of the driver's homing (the init stopped at the 0x0B), its window opened at the response to 0x10 08
 * (tr, 700 ms, lens_135) on the still stream, at 14623. A 500 ms gap at tr + 200 ms (twelve 0x06s already seen, under
 * 300 ms): READY more than 300 ms after the first 0x06 that ends it, at most one frame (16.7 ms) beyond, never at its
 * return, whether the gap silences both streams or the 0x06 alone. The control, without a gap: READY more than 300 ms
 * after tr. Expected values by hand (still.h: 300 ms and ten 0x06s). */
static void t_still_gap_home(void)
{
    printf("C05, homing: a 0x06 gap within the window resets it; without it, 300 ms suffice\n");
    for (int v = 0; v < 3; v++) {
        long i10;
        uint64_t tr, ty;
        boot();
        lens_135();
        no_answer(0x0B);
        gap_motor(14623);
        g_ps.flow = true;
        ps_presence(true);
        for (i10 = -1; i10 < 0 && ps_now() < T0 + 5000 * MS; i10 = sent(0, 2, 0x10)) run_for(1 * MS);
        tr = t_of(i10) + 700 * MS;                  /* the response to 0x10 08 */
        if (v) gap_at(tr + 200 * MS, v == 2);
        run_to(tr + 2000 * MS);
        ty = entered(SESSION_READY, 0);
        if (!v) {
            CHECK(i10 >= 0 && ty > tr + 300 * MS && ty <= tr + 320 * MS, "control, no gap: READY 300 ms after the "
                  "reply to the 0x10 (%lld µs)", (long long)(ty - tr));
            continue;
        }
        CHECK(i10 >= 0 && GAP.t_back && ty > GAP.t_back + 300 * MS && ty <= GAP.t_back + 320 * MS,
              "gap (%s): READY 300 ms after the 0x06 that ends it, not at its return (%lld µs after it)",
              v == 2 ? "0x06 alone" : "both streams", (long long)(ty - GAP.t_back));
    }
}

/* The arrival: a goto from 14623 to 16623, acknowledged 1D 00 on arrival (SETTLING at the 0x06 that carries it,
 * t_mv_ack); the arrival's stillness tracked from the next frame. A 500 ms gap 200 ms after the ack: ARRIVED,
 * ACK_COMPLETED, more than 300 ms after the first 0x06 that ends it, at most one frame beyond. The control:
 * t_mv_ack. */
static void t_still_gap_arrive(void)
{
    printf("C05, arrival: a 0x06 gap during SETTLING resets the window\n");
    for (int v = 1; v < 3; v++) {
        uint64_t tf = 0;
        uint32_t q;
        ready_motor();
        gap_motor(14623);
        M.ack = true;
        q = cmd(CMD_FOCUS_GOTO, 16623);
        while (!M.t_ack06 && ps_now() < T0 + 6000 * MS) run_for(1 * MS);
        gap_at(M.t_ack06 + 200 * MS, v == 2);
        run_for(2000 * MS);
        CHECK(M.t_ack06 && GAP.t_back && final_is(q, ACK_COMPLETED, E_OK, &tf) && tf > GAP.t_back + 300 * MS &&
                  tf <= GAP.t_back + 320 * MS && status().focus_position == 16623,
              "gap (%s): ARRIVED 300 ms after the 0x06 that ends it, not at its return (%lld µs after it)",
              v == 2 ? "0x06 alone" : "both streams", (long long)(tf - GAP.t_back));
    }
}

/* The monitored stop: q at rest (14623, the scripted motor does not acknowledge the 0x1C: the stop is confirmed by
 * stillness), then a goto to 16623, which waits for the end of the stop: its 0x1D goes out at the first 0x04 that
 * follows it. A 500 ms gap 200 ms after q: the 0x1D more than 300 ms after the first 0x06 that ends it, at most two
 * frames beyond (stillness detected, then the next 0x04), never at its return. The control, without a gap: the 0x1D
 * more than 300 ms after q, at most two frames beyond; before the 1.5 s of the stop's window, no 0x1C resent. */
static void t_still_gap_stop(void)
{
    printf("C05, watched stop: a 0x06 gap resets the stillness that confirms it\n");
    for (int v = 0; v < 3; v++) {
        uint64_t tq, t1d;
        ready_motor();
        gap_motor(14623);
        tq = ps_now();
        (void)cmd(CMD_FOCUS_STOP, 0);
        (void)cmd(CMD_FOCUS_GOTO, 16623);
        if (v) gap_at(tq + 200 * MS, v == 2);
        run_for(2000 * MS);
        t1d = t_1d_after(tq);
        if (!v) {
            CHECK(t1d > tq + 300 * MS && t1d <= tq + 340 * MS && count_sent(tq, t1d, 0x1C) == 1,
                  "control, no gap: the stop confirmed by stillness, the 0x1D 300 ms after q (%lld µs), a single 0x1C",
                  (long long)(t1d - tq));
            continue;
        }
        CHECK(GAP.t_back && t1d > GAP.t_back + 300 * MS && t1d <= GAP.t_back + 340 * MS && count_sent(tq, t1d, 0x1C) == 1,
              "gap (%s): the 0x1D 300 ms after the 0x06 that ends it, not at its return (%lld µs after it), a single 0x1C",
              v == 2 ? "0x06 alone" : "both streams", (long long)(t1d - GAP.t_back));
    }
}

/* ─────────────────────── the target of a tracked goto rejudged at each transmission ─────────────────────── */

/* The session steps, HOST served after each one (bsk_host_observe, as main.c does): the acks go to HOST, which writes
 * `g` and DEBUG's move_rc. */
static void run_host_to(uint64_t t_end)
{
    for (;;) {
        uint64_t n = ps_next(), ns = bsk_session_next();
        if (ns < n) n = ns;
        if (n > t_end) n = t_end;
        ps_run(n);
        bsk_session_step(n);
        bsk_host_observe();
        if (n >= t_end) break;
    }
}

static void run_host_for(uint64_t us) { run_host_to(ps_now() + us); }

/* A command submitted to the session, outside HOST (its seq outside HOST's: its acks do not concern it). */
static uint32_t c03_seq;
static void cmd_session(bsk_cmd_op_t op, int32_t arg)
{
    bsk_cmd_t c = {.seq = 0x70000000u + ++c03_seq, .op = op, .arg = arg};
    bsk_session_command(&c);
}

/* DEBUG's move_rc (PROTOCOL.md § 3). */
static bool move_rc_is(const char *want)
{
    char r[BSK_HOST_REPLY_MAX], k[32];
    snprintf(k, sizeof k, " move_rc=%s ", want);
    return bsk_host_line("DEBUG", r, sizeof r) && strstr(r, k) != NULL;
}

/* The traces' 135 in READY at 14623, its 0x06 limits 13873 / 30738 (13878 / 30733 applied), the scripted motor set up
 * for the gap (gap_motor, none until then), HOST fresh. The scenarios' narrowed limits: 13873 / 19005 in the 0x06,
 * 13878 / 19000 applied, the target 20000 outside them. */
static void c03_ready(void)
{
    ready_motor();
    gap_motor(14623);
    bsk_host_init("2.0.0-dev", "poweron", ps_now);
}

/* The deferred start: q at rest (the scripted motor does not acknowledge the 0x1C, the stop confirmed by
 * stillness, 300 ms), then f20000, which waits for it. Control, limits unchanged: its 0x1D goes out, ARRIVED at 20000,
 * `g` = ok. The limits narrowed during the wait (the next 0x06, 17 ms at most): at the end of the stop, neither 0x1D
 * nor any 0x1C other than q's, STALLED, the lens stayed at 14623, `g` and move_rc = stall. */
static void t_c03_wait(void)
{
    char r[BSK_HOST_REPLY_MAX];
    printf("C03, deferred start: the target judged again at the end of the stop; outside the limits, nothing sent, stall\n");
    for (int v = 0; v < 2; v++) {
        uint64_t tq;
        size_t from;
        c03_ready();
        tq = ps_now();
        from = g_ps_n;
        cmd_session(CMD_FOCUS_STOP, 0);
        HOST("f20000", "ok");
        if (v) set_limits(13873, 19005);
        run_host_for(2000 * MS);
        if (!v) {
            CHECK(targets_1d(from, NULL, 0) == 1 && M.pos == 20000 && status().motion_state == MOTION_ARRIVED,
                  "control, limits unchanged: one 0x1D, ARRIVED at 20000 (%ld)", (long)M.pos);
            HOST("g", "ok");
            continue;
        }
        CHECK(targets_1d(from, NULL, 0) == 0 && count_sent(tq, UINT64_MAX, 0x1C) == 1 &&
                  status().motion_state == MOTION_STALLED && M.pos == 14623,
              "limits tightened: no 0x1D, the only 0x1C of q, STALLED, the lens at 14623 (%zu 0x1D, %zu 0x1C)",
              targets_1d(from, NULL, 0), count_sent(tq, UINT64_MAX, 0x1C));
        HOST("g", "stall");
        CHECK(move_rc_is("stall"), "limits tightened: move_rc=stall");
    }
}

/* The deferred start behind the stop of a tracked goto (f20000 in flight, the position unstable: never still, never
 * acknowledged), stopped by q (`g` = aborted), then f20000 again, which waits; the limits narrowed during the wait.
 * The stop abandoned after its third send (0, 1.5, 3 s; abandoned at 4.5 s): no 0x1D, three 0x1C, STALLED;
 * `g` = unconfirmed, the rule of host.c (an unconfirmed stop prevails), move_rc = stall, the final ack's token. */
static void t_c03_wait_unconfirmed(void)
{
    char r[BSK_HOST_REPLY_MAX];
    uint64_t tq;
    size_t from;
    printf("C03, deferred start, the expected stop not confirmed: nothing sent, g = unconfirmed, move_rc = stall\n");
    c03_ready();
    M.jitter = true;
    HOST("f20000", "ok");
    run_host_for(100 * MS);
    tq = ps_now();
    from = g_ps_n;
    cmd_session(CMD_FOCUS_STOP, 0);
    run_host_for(1 * MS);
    HOST("g", "aborted");
    HOST("f20000", "ok");
    set_limits(13873, 19005);
    run_host_for(6000 * MS);
    CHECK(targets_1d(from, NULL, 0) == 0 && count_sent(tq, UINT64_MAX, 0x1C) == 3 && status().motion_state == MOTION_STALLED,
          "no 0x1D, three 0x1C, STALLED (%zu 0x1D, %zu 0x1C)", targets_1d(from, NULL, 0), count_sent(tq, UINT64_MAX, 0x1C));
    HOST("g", "unconfirmed");
    CHECK(move_rc_is("stall"), "move_rc=stall");
}

/* The whole journal since the last call (jall_drain), all lines; jall counts those that carry `a` and `b` (b NULL:
 * `a` alone). */
static char JA[256][160];
static size_t n_ja;

static void jall_drain(void)
{
    char l[400];
    uint32_t g;
    size_t n;
    n_ja = 0;
    while ((n = bsk_journal_take(l, sizeof l - 1, &g)) > 0) {
        l[n] = 0;
        if (n_ja < sizeof JA / sizeof JA[0]) snprintf(JA[n_ja++], sizeof JA[0], "%.150s", l);
    }
}

static size_t jall(const char *a, const char *b)
{
    size_t k = 0;
    for (size_t i = 0; i < n_ja; i++) k += strstr(JA[i], a) && (!b || strstr(JA[i], b));
    return k;
}

/* The resend: f20000, the lens frozen (neither start nor ack: the 0x1D resent 1 s after the submission).
 *   - control: the lens unblocked 500 ms after the submission, limits unchanged: the resend goes out (two 0x1D),
 *     ARRIVED at 20000, `g` = ok;
 *   - the limits narrowed 500 ms after the submission: no resend (one 0x1D), STALLED at 1 s, its 0x1C, the stop
 *     confirmed by stillness (a single 0x1C), `g` and move_rc = stall;
 *   - the same, the position unstable from STALLED on (the stop never confirmed): three 0x1C, `g` = unconfirmed,
 *     move_rc = stall.
 * Under LOG ON, the refused resend is not a give-up after three sends: no `* resend … msg=1D giveup` line
 * (PROTOCOL.md § 3), the give-up stated by `* motion <t> stalled`, once. */
static void t_c03_resend(void)
{
    char r[BSK_HOST_REPLY_MAX];
    printf("C03, resend: the target judged again before the resend of the 0x1D; outside the limits, the lens stopped by STALLED\n");
    for (int v = 0; v < 3; v++) {
        uint64_t tg, ts;
        size_t from;
        c03_ready();
        M.frozen = true;
        bsk_journal_init(ps_now);
        bsk_journal_set(true, false);
        jall_drain();
        from = g_ps_n;
        tg = ps_now();
        HOST("f20000", "ok");
        run_host_to(tg + 500 * MS);
        if (!v) M.frozen = false;
        else set_limits(13873, 19005);
        while (v && status().motion_state != MOTION_STALLED && ps_now() < tg + 2000 * MS) run_host_for(1 * MS);
        ts = ps_now();
        if (v == 2) M.jitter = true;
        run_host_to(tg + 7000 * MS);
        if (!v) {
            CHECK(targets_1d(from, NULL, 0) == 2 && M.pos == 20000 && status().motion_state == MOTION_ARRIVED,
                  "control: the resend goes out, ARRIVED at 20000 (%zu 0x1D, %ld)", targets_1d(from, NULL, 0), (long)M.pos);
            HOST("g", "ok");
            continue;
        }
        CHECK(targets_1d(from, NULL, 0) == 1 && ts >= tg + 1000 * MS && ts <= tg + 1001 * MS && count_sent(tg, ts, 0x1C) == 0 &&
                  count_sent(ts, ts + 2 * MS, 0x1C) == 1 && count_sent(tg, UINT64_MAX, 0x1C) == (v == 1 ? 1u : 3u),
              "limits tightened%s: one 0x1D, STALLED at the resend (%lld µs after the deposit), its 0x1C, %zu in all",
              v == 2 ? ", the stop never confirmed" : "", (long long)(ts - tg), count_sent(tg, UINT64_MAX, 0x1C));
        HOST("g", v == 1 ? "stall" : "unconfirmed");
        CHECK(move_rc_is("stall"), "limits tightened: move_rc=stall");
        jall_drain();
        CHECK(jall("* resend ", "msg=1D giveup") == 0 && jall("* motion ", " stalled") == 1 && n_ja < sizeof JA / sizeof JA[0],
              "limits tightened: no 'msg=1D giveup' line, '* motion … stalled' once (%zu lines)", n_ja);
    }
    bsk_journal_set(false, false);
}

/* Unknown limits: the 0x06 stopped (the 0x05 running), lost 2 s after the last one (lens_rx_stale: `r` -> er link
 * limits), without loss of the session.
 *   - the resend: the 0x06 stopped just before f20000 (admitted, the last 0x06 under 17 ms old), the lens frozen. The
 *     first resend (1 s) goes out, the limits still known; at the second (2 s), the 0x06 has been lost for under 17 ms:
 *     no resend, STALLED, its 0x1C. The 0x06 returned at 2.5 s: the stop confirmed by stillness, a single 0x1C. Two
 *     0x1D, `g` and move_rc = stall;
 *   - the deferred start: q at rest, f20000 waiting for it, the 0x06 stopped at once: the stop cannot be confirmed, its
 *     0x1C resent at 1.5 and 3 s, abandoned at 4.5 s; the limits lost for 2 s: no 0x1D, three 0x1C, `g` and move_rc =
 *     stall (q at rest: the abandonment is not that of a tracked move). */
static void t_c03_unknown(void)
{
    char r[BSK_HOST_REPLY_MAX];
    uint64_t tg, tq;
    size_t from;
    printf("C03, limits unknown (the 0x06 stopped 2 s): the 0x1D does not go out, at the resend as at the deferred start\n");
    c03_ready();
    M.frozen = true;
    gap_for(ps_now(), 2500 * MS, true);
    from = g_ps_n;
    tg = ps_now();
    HOST("f20000", "ok");
    run_host_to(tg + 2100 * MS);
    HOST("r", "er link limits");
    run_host_to(tg + 7000 * MS);
    CHECK(targets_1d(from, NULL, 0) == 2 && count_sent(tg, tg + 1999 * MS, 0x1C) == 0 &&
              count_sent(tg + 1999 * MS, tg + 2002 * MS, 0x1C) == 1 && count_sent(tg, UINT64_MAX, 0x1C) == 1 &&
              status().motion_state == MOTION_STALLED,
          "the resend: two 0x1D, STALLED at the second resend, one 0x1C (%zu 0x1D, %zu 0x1C)", targets_1d(from, NULL, 0),
          count_sent(tg, UINT64_MAX, 0x1C));
    HOST("g", "stall");
    CHECK(move_rc_is("stall"), "the resend: move_rc=stall");

    c03_ready();
    tq = ps_now();
    from = g_ps_n;
    cmd_session(CMD_FOCUS_STOP, 0);
    HOST("f20000", "ok");
    gap_for(ps_now(), 5000 * MS, true);
    run_host_to(tq + 2100 * MS);
    HOST("r", "er link limits");
    run_host_to(tq + 7000 * MS);
    CHECK(targets_1d(from, NULL, 0) == 0 && count_sent(tq, UINT64_MAX, 0x1C) == 3 && status().motion_state == MOTION_STALLED &&
              M.pos == 14623,
          "the deferred start: no 0x1D, three 0x1C, STALLED (%zu 0x1D, %zu 0x1C)", targets_1d(from, NULL, 0),
          count_sent(tq, UINT64_MAX, 0x1C));
    HOST("g", "stall");
    CHECK(move_rc_is("stall"), "the deferred start: move_rc=stall");
}

/* The return to mark keeps its rule (restore.c, changed). Mark 20000 increasing, from 14623: a direct goto, the lens
 * frozen (the 0x1D resent 1 s after the submission). The limits narrowed 500 ms after its 0x1D (13873 / 19005): the
 * return abandoned at the frame that carries them ("* restore … end=changed"), like q, READY; a single 0x1D, none
 * after. */
static void t_c03_restore_changed(void)
{
    uint64_t t1, tz;
    size_t from;
    printf("C03, return to the mark: limits tightened between its 0x1D and a resend abandon it by its rule\n");
    restore_script(KEY135, 20000 | 1u << 16, NULL, 0);
    M.frozen = true;
    from = g_ps_n;
    until_0a();
    while (!(status().session_state == SESSION_RESTORING && targets_1d(from, NULL, 0) == 1) && ps_now() < T0 + 6000 * MS)
        run_for(1 * MS);
    t1 = ps_now();
    run_to(t1 + 500 * MS);
    tz = ps_now();
    set_limits(13873, 19005);
    run_for(3000 * MS);
    jdrain();
    CHECK(targets_1d(from, NULL, 0) == 1 && entered(SESSION_READY, 0) > tz && entered(SESSION_READY, 0) <= tz + 40 * MS &&
              count_sent(tz, UINT64_MAX, 0x1C) == 1 && jcount(" end=changed") == 1 && status().motion_state == MOTION_ABORTED,
          "one 0x1D, no resend; READY at the limits frame, its 0x1C, 'end=changed', ABORTED (%zu)", n_jl);
    bsk_journal_set(false, false);
}

static struct { unsigned k; bool on; } RX;

/* on_send: at the 20th 0x04 after the arrival at 20200, the lens frozen and its 0x06 silenced for 10 s (gap_for). */
static void restore_exempt_hook(const bsk_frame_t *f, uint64_t t)
{
    if (f->cls == 1 && f->msg[0] == 0x04 && M.t_arrive06 && !RX.on && ++RX.k == 20) {
        RX.on = true;
        M.frozen = true;
        gap_for(t, 10000 * MS, true);
    }
    gap_hook(f, t);
}

/* The return to mark is not rejudged: forgotten limits (the 0x06 stopped) are not a change for it, and its resends go
 * out. Mark 20000, direction unknown, from 14623: 20200 then 20000 (t_restore_rekey). The scripted motor with the
 * motion byte: SETTLING at the 0x05 that resets it to 0, one pair after the arrival at 20200 (Pa); stillness tracked
 * from that pair's 0x06, detected at the 0x05 of pair Pa + 20 (the first instant beyond 300 ms: 19 periods of 16.666 ms
 * minus 1 ms). The second goto submitted there; the 0x06 of Pa + 20 and the following ones silenced, the lens frozen:
 * the last 0x06 read 15.7 ms before the submission, lost 2 s after it, before the second resend (2 s after the
 * submission). That resend goes out anyway: three 0x1D of 20000, STALLED at 3 s ("end=stall"). */
static void t_c03_restore_exempt(void)
{
    uint16_t t[5] = {0};
    size_t n;
    printf("C03, return to the mark: its resends go out without known limits (the 0x06 lost), its rule alone\n");
    restore_script(KEY135, 20000, NULL, 0);
    gap_motor(14623);
    M.move_byte = true;
    memset(&RX, 0, sizeof RX);
    g_ps.on_send = restore_exempt_hook;
    until_0a();
    run_for(6000 * MS);
    jdrain();
    n = targets_1d(0, t, 5);
    CHECK(RX.on && n == 4 && t[0] == 20200 && t[1] == 20000 && t[2] == 20000 && t[3] == 20000 && jcount(" end=stall") == 1 &&
              status().session_state == SESSION_READY,
          "20200, then three 0x1D of 20000 (the second resend without known limits), 'end=stall' (%zu: %u %u %u %u)", n, t[0],
          t[1], t[2], t[3]);
    bsk_journal_set(false, false);
}

int main(int argc, char **argv)
{
    if (argc != 2) {
        fprintf(stderr, "usage: test_session_script <7_Docs/PROTOCOL.md>\n");
        return 2;
    }
    duration_guard_arm();
    t_txn_done();
    t_txn_answers();
    t_txn_timeout();
    t_txn_phy_error();
    t_txn_no_retry();
    t_txn_forbidden();
    t_txn_loop();
    t_txn_loop04();
    t_txn_phase();
    t_txn_held();
    t_txn_cancel();
    t_txn_window();
    t_txn_after_held();
    t_txn_held_end();
    t_txn_goto();
    t_txn_goto_between();
    t_txn_seq();
    t_off();
    t_cold_start();
    t_limits_06();
    t_not_samyang();
    t_samyang_list();
    t_samyang_doc(argv[1]);
    t_home_failed_init();
    t_10_late();
    t_01_once();
    t_01_reset();
    t_01_silent();
    t_nocap();
    t_required_missing();
    t_optional_missing();
    t_10_missing();
    t_short_replies();
    t_resend_bus();
    t_name_3f();
    t_home_timeout();
    t_home_rx_error();
    t_home_failed_std();
    t_still_fails();
    t_still_stale();
    t_still_sparse();
    t_no_loss_in_homing();
    t_d2_homing();
    t_d2_handshake();
    t_d2_ready();
    t_d2_recovering();
    t_hs_stuck();
    t_sony_cs_high();
    t_sony_edges_only();
    t_hs_journal();
    t_lag_audit();
    t_lag_steps();
    t_lag_edge_in_step();
    t_lag_home();
    t_lag_waits();
    t_lag_wait_dues();
    t_lag_hs_up();
    t_lag_hs_down();
    t_lag_attach();
    t_loss();
    t_stale_telemetry();
    t_loss_from_entry();
    t_stale_05();
    t_short_05_06();
    t_unread_acks();
    t_one_stream();
    t_one_stream_05();
    t_one_stream_ring();
    t_counter();
    t_mv_ack();
    t_mv_fallback();
    t_mv_move_byte();
    t_mv_same();
    t_mv_stall_start();
    t_mv_resent_by_txn();
    t_mv_stall_still();
    t_mv_stall_stop();
    t_mv_loss();
    t_mv_forgotten();
    t_aperture();
    t_aperture_08();
    t_aperture_start();
    t_aperture_absurd();
    t_aperture_sony();
    t_ring_role();
    t_ring_nocap();
    t_ring_aperture();
    t_thirds();
    t_ring_no_range();
    t_ring_motion();
    t_ring_after_goto();
    t_ring_motion_tail();
    t_ring_journal();
    t_ring_gesture();
    t_ring_sum();
    t_ring_cap();
    t_ring_bound();
    t_ring_bound_rest();
    t_ring_sony06();
    t_body08_journal();
    t_mark_letters();
    t_mark_key();
    t_mark_v1();
    t_mark_focal();
    t_mark_dir();
    t_mark_async();
    t_mark_gestures();
    t_mark_stored();
    t_mark_store_fail();
    t_mark_deadline();
    t_mark_homing();
    t_btn_busy();
    t_btn_homing();
    t_btn_nomark_limit();
    t_restore_homing();
    t_one_stream_restoring();
    t_fault_streams();
    t_fault_streams_entry();
    t_fault_stream_one();
    t_fault_streams_back();
    t_fault_streams_exit();
    t_fault_lost_streaming();
    t_restore_wait();
    t_restore_stall();
    t_restore_x();
    t_restore_button();
    t_restore_rekey();
    t_restore_rekey_stop();
    t_restore_equal();
    t_resume_ring();
    t_resume_move();
    t_resume_other();
    t_resume_cold();
    t_resume_reboot();
    t_resume_restoring_loss();
    t_stop_link();
    t_stop_goto_order();
    t_stop_goto_variants();
    t_stop_held();
    t_stop_wait_q();
    t_stop_held_host();
    t_stop_watch();
    t_stop_init_home();
    t_stop_unconfirmed();
    t_clear_fault_now();
    t_acks();
    t_custom();
    t_custom_others();
    t_custom_identity();
    t_stray_08();
    t_stray_08_restoring();
    t_08_of_last_session();
    t_custom_held_abort();
    t_custom_other_40();
    t_custom_late();
    t_custom_desync_kept();
    t_custom_desync_lifted();
    t_custom_lost();
    t_custom_held_lost();
    t_custom_forget_free();
    t_custom_d2_free();
    t_custom_boot_free();
    t_custom_bus_now();
    t_custom_bus_held();
    t_cmd_malformed();
    t_init_not_echo();
    t_txn_refused();
    t_btn_custom();
    t_ev_back();
    t_pair_late();
    t_step_bound();
    t_rail_fault_ignored();
    t_aperture_domain();
    t_ring_domain();
    t_aperture_inverted();
    t_limits_invalid();
    t_limits_invalid_boot();
    t_btn_lost();
    t_05_short_fields();
    t_mark_c02();
    t_still_gap_home();
    t_still_gap_arrive();
    t_still_gap_stop();
    t_c03_wait();
    t_c03_wait_unconfirmed();
    t_c03_resend();
    t_c03_unknown();
    t_c03_restore_changed();
    t_c03_restore_exempt();
    printf("scripted session: %d checks, %d failure(s)\n", checks, fails);
    return fails ? 1 : 0;
}
