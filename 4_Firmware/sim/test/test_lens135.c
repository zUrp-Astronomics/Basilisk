/* Tests of the fake Samyang AF 135 (sim/lens135.c) against what 7_Docs/E-Mount/samyang.md and protocol.md describe:
 * its behaviours, the faults it receives and emits, and its adapter to sim/lens_sim.h. Run by 4_Firmware/run.sh (CI
 * job `firmware`), with the directory of the lens traces as its only argument.
 *
 * Each test defends a behaviour that samyang.md or protocol.md describes ("samyang.md § n", "protocol.md § n":
 * sections of 7_Docs/E-Mount/), that the static analysis of firmware 1.06 establishes (said as such; samyang.md
 * publishes its results, marked "static analysis, not observed"), or that a capture shows: "full:n", "dump05:n",
 * "astro:n", "reboots:n" are lines of 4_Firmware/traces/sy135-2026-09-20-*.txt, captured on an AF 135 running
 * firmware 1.05. A test concludes only on what comes out of the PHY boundary (bsk_phy.h): frames, errors, LENS_CS.
 * The only looks inside the model are its declared signals (blocked, out of model, unmodelled, replies discarded),
 * visible to a test. */
#include <stdio.h>
#include <string.h>

#include "bench.h"
#include "frame.h"
#include "lens_sim_135.h"
#include "phy_sim.h"
#include "sources135.h"

#define MS 1000u
#define T0 (1000u * MS)

static l135_t L;
static l135_params_t P;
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

/* ─────────────────────────── setup ─────────────────────────── */

static void fresh(void)
{
    l135_init(&L, &P);
    bench_init(lens_sim_135(&L), T0);
    phy_sim_mounted();                       /* without it, the XDETECT lock refuses the VD */
    (void)bsk_phy_lines(true);               /* released, BODY_CS and the transmission do not reach the lens */
}

/* Power-on and handshake by the board (protocol.md § 2). */
static void power_and_handshake(void)
{
    fresh();
    l135_power(&L, phy_sim_now(), true);
    bench_run_for(30 * MS);
    bsk_phy_body_cs(true);
    bench_run_for(3 * MS);
    bsk_phy_body_cs(false);
    bench_run_for(3 * MS);
}

/* Lens left powered (samyang.md § 2.7): link established, in flow or not, VD at 60 Hz, loop or not. */
static void powered(bool flow, bool service, bool vd, bool loop)
{
    fresh();
    l135_start_powered(&L, phy_sim_now(), flow, service);
    bsk_phy_vd(vd ? 60 : 0);
    bench_loop(loop);
    bench_run_for(100 * MS);
}

static long request(const uint8_t *m, size_t n, uint64_t wait_us)
{
    size_t from = g_bench.n;
    bench_send(2, m, n);
    bench_run_for(wait_us);
    return bench_find(from, m[0], m[0] == 0x40 ? m[1] : 0, m[0] == 0x40 ? m[2] : 0);
}

static bool same_msg(long i, const uint8_t *m, size_t n)
{
    return i >= 0 && BENCH_EV(i).frame.len == n && memcmp(BENCH_EV(i).frame.msg, m, n) == 0;
}

static bool same_as_source(long i, src_id_t id)
{
    uint8_t m[BSK_MSG_MAX];
    size_t n = sources135_msg(id, m, sizeof m);
    return n && same_msg(i, m, n);
}

static int32_t pos06(long i) { return BENCH_EV(i).frame.msg[3] | BENCH_EV(i).frame.msg[4] << 8; }

static const uint8_t Q01[33] = {0x01, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0x01}; /* full:8 */
static const uint8_t Q07[] = {0x07, 0x00};                                             /* full:11 */
static const uint8_t Q08[] = {0x08, 0x02, 0, 0, 0, 0, 0, 0, 0};                         /* full:14 */
static const uint8_t Q0B[] = {0x0B, 0x60, 0x00};                                       /* full:20 */
static const uint8_t Q09[] = {0x09, 0x00, 0x00, 0x00, 0x00};                           /* full:22 */
static const uint8_t Q0D[] = {0x0D, 0x00};                                             /* full:24 */
static const uint8_t Q10[] = {0x10, 0x1F};                                             /* full:27 */
static const uint8_t Q0A[17] = {0x0A, 0xFF, 0x7F, 0, 0, 0, 0, 0, 0, 0x3F};              /* full:38 */
static const uint8_t Q0A_OFF[17] = {0x0A};
static const uint8_t Q3F[] = {0x3F, 0x00};
static const uint8_t QV[19] = {0x40, 'V', 0x00};                                       /* full:42 */
static const uint8_t QM[19] = {0x40, 'M', 0x00};                                       /* full:52 */
static const uint8_t QM31[19] = {0x40, 'M', 0x31};
static const uint8_t QFA[19] = {0x40, 'F', 0xFA};                                      /* full:167 */
static const uint8_t QF32[19] = {0x40, 'F', 0x32};                                     /* reboots:141 */

/* ─────────────────────────── protocol.md § 2 power-on ─────────────────────────── */

/* protocol.md § 2: a freshly powered lens hears nothing before the handshake; BODY_CS held high more than 1 ms raises
 * LENS_CS, BODY_CS low more than 1 ms lowers it again, and only then are the known messages served (full:12). */
static void t_power_on(void)
{
    long i;
    size_t from;
    printf("protocol.md § 2 power-on handshake\n");
    fresh();
    l135_power(&L, phy_sim_now(), true);
    bench_run_for(30 * MS);
    i = request(Q07, sizeof Q07, 50 * MS);
    CHECK(i < 0, "before the handshake, the UART is closed: no reply");
    from = g_bench.n;
    bsk_phy_body_cs(true);
    bench_run_for(3 * MS);
    CHECK(bench_count_kind(from, BSK_PHY_LENS_CS) == 1 && BENCH_EV(g_bench.n - 1).level,
          "BODY_CS high for more than a millisecond: LENS_CS raised");
    bsk_phy_body_cs(false);
    bench_run_for(3 * MS);
    CHECK(!BENCH_EV(g_bench.n - 1).level, "BODY_CS low for more than a millisecond: LENS_CS lowered again");
    i = request(Q07, sizeof Q07, 50 * MS);
    CHECK(same_as_source(i, SRC_R07), "link established: the 0x07 is served (full:12)");
}

/* protocol.md § 2 step 3: the UART opens only once the input line has been high for more than a millisecond after
 * LENS_CS rose. A frame received within that millisecond is lost. */
static void t_handshake_uart(void)
{
    uint8_t q07[16];
    size_t n07 = fr_encode(2, 0x3D, Q07, sizeof Q07, q07);
    size_t from;
    long up = -1;
    printf("protocol.md § 2 the UART opens only one millisecond after LENS_CS\n");
    fresh();
    l135_power(&L, phy_sim_now(), true);
    bench_run_for(30 * MS);
    from = g_bench.n;
    bsk_phy_body_cs(true);
    bench_run_for(1300);
    for (size_t k = from; k < g_bench.n; k++)
        if (BENCH_EV(k).kind == BSK_PHY_LENS_CS && BENCH_EV(k).level) up = (long)k;
    CHECK(up >= 0 && phy_sim_now() - BENCH_EV(up).t < 1000, "LENS_CS raised less than a millisecond ago");
    from = g_bench.n;
    phy_sim_raw(q07, n07);                         /* finished less than a millisecond after LENS_CS */
    bench_run_for(100 * MS);
    CHECK(bench_count(from, 0x07) == 0, "0x07 received before the UART opens: lost, no reply");
    CHECK(bench_count_kind(from, BSK_PHY_LENS_CS) >= 1 && !BENCH_EV(g_bench.n - 1).level,
          "the handshake completes: LENS_CS lowered again");
    from = g_bench.n;
    phy_sim_raw(q07, n07);
    bench_run_for(30 * MS);
    CHECK(bench_count(from, 0x07) == 1, "UART open: the next 0x07 is served");
}

/* ─────────────────────────── samyang.md § 2.7 lens left powered ─────────────────────────── */

/* samyang.md § 2.7, protocol.md § 2: a lens left powered while the body restarted does not shake hands again
 * (LENS_CS stays low), yet serves the init messages in mid-stream (full:9) and may still be streaming; this is why
 * the board sends its 0x01 even when LENS_CS never rises. */
static void t_stayed_powered(void)
{
    long i;
    size_t from;
    printf("samyang.md § 2.7 lens left powered\n");
    powered(true, true, true, false);
    from = g_bench.n;
    bsk_phy_body_cs(true);
    bench_run_for(20 * MS);
    bsk_phy_body_cs(false);
    bench_run_for(5 * MS);
    CHECK(bench_count_kind(from, BSK_PHY_LENS_CS) == 0, "the handshake receives nothing: LENS_CS does not rise");
    i = request(Q01, sizeof Q01, 30 * MS);
    CHECK(same_as_source(i, SRC_R01), "the init messages are served in mid-flow (full:9)");
    from = g_bench.n;
    bench_loop(true);
    bench_run_for(100 * MS);
    CHECK(bench_count(from, 0x05) >= 5 && bench_count(from, 0x06) >= 5, "it may still be in flow: 0x05/0x06");
}

/* ─────────────────────────── samyang.md § 1.3 init replies ─────────────────────────── */

/* samyang.md § 1.1, § 1.3: the init messages get the constant replies of the capture, byte for byte (full:9-25), the
 * 0x0B echoing offset 0 of its request and the 0x3F carrying the model name; the board recognises the lens by the
 * LensType2 of the 0x07 (offsets 9-10) and reads its name from the 0x3F (lens_rx.c). */
static void t_init_replies(void)
{
    static const uint8_t NAME[66] = {0x3F, 0x00, 'S', 'A', 'M', 'Y', 'A', 'N', 'G', ' ', 'A', 'F', ' ', '1', '3', '5', 'm', 'm', ' ', 'F', '1', '.', '8'};
    uint8_t q0b[3] = {0x0B, 0x42, 0x00};
    uint8_t r0b[3] = {0x0B, 0x42, 0x00};
    long i;
    printf("samyang.md § 1.3 immediate init replies\n");
    power_and_handshake();
    i = request(Q01, sizeof Q01, 30 * MS);
    CHECK(same_as_source(i, SRC_R01) && BENCH_EV(i).frame.cls == 2 && BENCH_EV(i).frame.seq == 0, "0x01: full:9, class 2, sequence 0");
    CHECK(same_as_source(request(Q07, sizeof Q07, 30 * MS), SRC_R07), "0x07: full:12");
    CHECK(same_as_source(request(Q08, sizeof Q08, 30 * MS), SRC_R08), "0x08: full:15-18");
    CHECK(same_as_source(request(Q0B, sizeof Q0B, 30 * MS), SRC_R0B), "0x0B: full:21");
    CHECK(same_msg(request(q0b, sizeof q0b, 30 * MS), r0b, sizeof r0b), "0x0B: offset 0 of the reply is that of the request (samyang.md § 1.3)");
    CHECK(same_as_source(request(Q09, sizeof Q09, 30 * MS), SRC_R09), "0x09: full:23");
    CHECK(same_as_source(request(Q0D, sizeof Q0D, 30 * MS), SRC_R0D), "0x0D: full:25");
    CHECK(same_msg(request(Q3F, sizeof Q3F, 30 * MS), NAME, sizeof NAME), "0x3F: 'SAMYANG AF 135mm F1.8', 66 bytes (samyang.md § 1.1, § 1.3)");
}

/* ─────────────────────────── samyang.md § 2.5 a single class 2/3 reply at a time ─────────────────────────── */

/* samyang.md § 2.5: one class 2/3 reply at a time; of two init messages packed in one frame only the first is
 * answered, the other reply is dropped by the transmit lock for good, and BODY_CS held high withholds every reply
 * until it falls. A body that packs or overlaps its requests loses replies. */
static void t_one_reply(void)
{
    uint8_t two[] = {0x07, 0x00, 0x09, 0x00, 0x00, 0x00, 0x00};
    size_t from;
    printf("samyang.md § 2.5 a single class 2/3 reply at a time\n");
    power_and_handshake();
    from = g_bench.n;
    bench_send(2, two, sizeof two);
    bench_run_for(100 * MS);
    CHECK(bench_count(from, 0x07) == 1 && bench_count(from, 0x09) == 0 && L.dropped == 1,
          "two init messages in one frame: only the reply to the first goes out");
    /* the transmission waits for BODY_CS low; as long as it is not, nothing goes out (samyang.md § 2.5) */
    from = g_bench.n;
    bench_send(2, Q07, sizeof Q07);
    bsk_phy_body_cs(true);
    bench_run_for(200 * MS);
    CHECK(bench_count(from, 0x07) == 0 && bench_count_kind(from, BSK_PHY_LENS_CS) == 0,
          "BODY_CS held high: the reply waits, LENS_CS does not rise");
    bsk_phy_body_cs(false);
    bench_run_for(100 * MS);
    CHECK(bench_count(from, 0x07) == 1, "BODY_CS lowered again: the pending reply goes out");
}

/* ─────────────────────────── samyang.md § 2.3, § 2.4 the flow ─────────────────────────── */

/* samyang.md § 2.3, § 2.4, § 4.8: the 0x0A is echoed (full:39) and its nonzero masks start the stream, one 0x05 per
 * 0x03 and one 0x06 per 0x04 at the captured sizes (dump05), each 0x06 with the sequence of the last 0x03
 * (full:71-73); without the pair the stream sends nothing, and null masks stop it. */
static void t_flow(void)
{
    size_t from;
    long i, j;
    printf("samyang.md § 2.3 out of flow, in flow, and the 0x0A\n");
    power_and_handshake();
    bsk_phy_vd(60);
    bench_loop(true);
    bench_run_for(200 * MS);          /* out of flow before any 0x0A: proven by t_flow_guard */
    from = g_bench.n;
    i = request(Q0A, sizeof Q0A, 100 * MS);
    j = bench_find(from, 0x06, 0, 0);
    CHECK(j >= 0 && BENCH_EV(j).frame.len == 40 && pos06(j) == 14623 && BENCH_EV(j).frame.msg[1] == 0x12 &&
              BENCH_EV(j).frame.msg[2] == 0x00,
          "first 0x06 of the session, at rest at 14623: 06 12 00 1F 39, no direction for lack of a previous 0x06 (dump05:10-11, samyang.md § 4.8)");
    CHECK(same_as_source(i, SRC_R0A), "0x0A: the reply is the echo of the request (full:39)");
    from = g_bench.n;
    bench_run_for(500 * MS);
    CHECK(bench_count(from, 0x05) >= 28 && bench_count(from, 0x05) <= 31, "in flow: one 0x05 per 0x03 (%zu in 500 ms)", bench_count(from, 0x05));
    CHECK(bench_count(from, 0x06) >= 28 && bench_count(from, 0x06) <= 31, "in flow: one 0x06 per 0x04 (%zu in 500 ms)", bench_count(from, 0x06));
    i = bench_find(from, 0x05, 0, 0);
    CHECK(i >= 0 && BENCH_EV(i).frame.cls == 1 && BENCH_EV(i).frame.len == 97, "0x05: class 1, 97 bytes for this mask (dump05:1-7)");
    j = bench_find(from, 0x06, 0, 0);
    CHECK(j >= 0 && BENCH_EV(j).frame.len == 40 && pos06(j) == 14623 && BENCH_EV(j).frame.msg[1] == 0x12,
          "0x06 at rest at 14623: 06 12 00 1F 39 (dump05:10-11)");
    {
        size_t bad = 0, n06 = 0;
        for (size_t k = from; k < g_bench.n; k++) {
            const bench_ev_t *b = &BENCH_EV(k);
            const bsk_frame_t *s03 = NULL;
            if (b->kind != BSK_PHY_FRAME || b->frame.msg[0] != 0x06) continue;
            for (size_t s = 0; s < g_bench.n_sent && BENCH_SENT(s).t < b->t; s++)
                if (BENCH_SENT(s).frame.msg[0] == 0x03) s03 = &BENCH_SENT(s).frame;
            n06++;
            if (!s03 || s03->seq != b->frame.seq) bad++;
        }
        CHECK(n06 > 0 && bad == 0, "each 0x06 carries the sequence of the last 0x03 sent before it (full:71-73): %zu mismatch(es)", bad);
    }
    bench_loop(false);
    bench_run_for(50 * MS);                     /* what is already received still goes out */
    from = g_bench.n;
    bench_run_for(200 * MS);
    CHECK(bench_count(from, 0x05) == 0, "the flow replies: without 0x03, no 0x05");
    bench_loop(true);
    i = request(Q0A_OFF, sizeof Q0A_OFF, 100 * MS);
    CHECK(same_msg(i, Q0A_OFF, sizeof Q0A_OFF), "0x0A with null masks: echo");
    {
        /* the null layout is not the one of the traces: without the "unmodelled" signal, a flow
         * left on would not be seen */
        uint32_t u05 = l135_unmodelled(&L, 0x05), u06 = l135_unmodelled(&L, 0x06);
        from = g_bench.n;
        bench_run_for(200 * MS);
        CHECK(bench_count(from, 0x05) == 0 && bench_count(from, 0x06) == 0 &&
                  l135_unmodelled(&L, 0x05) == u05 && l135_unmodelled(&L, 0x06) == u06,
              "null masks: out of flow, no 0x05/0x06 is even built (samyang.md § 2.3)");
    }
}

/* Offset 60 of the 0x05 (simplification S12 of sim/lens135.c). The flow of the 135 left powered, the VD started at
 * T0 (powered): its edges at T0 + 16666 k; slot 0, where the 0x05 is built, 2083 µs later (one eighth of the frame
 * at 60 Hz, samyang.md § 2.4). The board itself emits its 0x03 (the next 0x05, samyang.md § 2.4) and its 0x04, at
 * VD + 5 ms, when the slot 0 0x05 (105 bytes) is received; the fake processes them 5 ms after their last byte
 * (loop_us), before the next slot 0. */
#define VDK(k) (T0 + 16666u * (k))

/* Offset 60 of the first 0x05 received since `from`; 0xEE if there is none. */
static uint8_t o60_from(size_t from)
{
    long i = bench_find(from, 0x05, 0, 0);
    return i >= 0 && BENCH_EV(i).frame.len > 61 ? BENCH_EV(i).frame.msg[61] : 0xEE;
}

/* samyang.md § 5.4, § 2.4, as set by simplification S12 of sim/lens135.c: a ring edge sets 0x05 offset 60 to 01 or
 * FF by its direction when the switch position is configured AF, the value holds until a received 0x04 clears it,
 * and a 0x05 carries only the edges made before slot 0 builds it. The board reads ring motion from this offset
 * (lens_rx.c). */
static void t_ring_o60(void)
{
    size_t from;
    printf("S12: a ring edge sets offset 60 (01, FF) in AF position, the received 0x04 resets it to 0, the slot 0 0x05 publishes it\n");
    powered(true, false, true, false);
    bench_run(VDK(7) + 5 * MS);
    l135_ring_edge(&L, phy_sim_now(), true);
    bench_send(1, g_bench.m03, g_bench.n03);
    from = g_bench.n;
    bench_run(VDK(8) + 5 * MS);
    CHECK(o60_from(from) == 0x01, "factory state, M1 configured AF by the flash (10, samyang.md § 5.2), without 0x01 or 0x08: a rising edge, 01 "
          "(samyang.md § 5.4) (%02X)", o60_from(from));
    bench_send(1, g_bench.m03, g_bench.n03);
    from = g_bench.n;
    bench_run(VDK(9) + 5 * MS);
    CHECK(o60_from(from) == 0x01, "without a 0x04 received, still 01: a flag, not a pulse (%02X)", o60_from(from));
    bench_send(1, g_bench.m04, g_bench.n04);
    bench_send(1, g_bench.m03, g_bench.n03);
    from = g_bench.n;
    bench_run(VDK(10) + 5 * MS);
    CHECK(o60_from(from) == 0x00, "the received 0x04 resets it to 0 (samyang.md § 5.4) (%02X)", o60_from(from));
    l135_ring_edge(&L, phy_sim_now(), false);
    bench_send(1, g_bench.m03, g_bench.n03);
    from = g_bench.n;
    bench_run(VDK(11) + 5 * MS);
    CHECK(o60_from(from) == 0xFF, "a falling edge: FF (samyang.md § 5.4) (%02X)", o60_from(from));
    bench_run(VDK(15) + 5 * MS);
    bench_send(1, g_bench.m04, g_bench.n04);
    bench_send(1, g_bench.m03, g_bench.n03);
    bench_run(VDK(16) + 2000);
    from = g_bench.n;
    l135_ring_edge(&L, phy_sim_now(), true);
    bench_run(VDK(16) + 5 * MS);
    CHECK(o60_from(from) == 0x01, "an edge 83 µs before slot 0: in its 0x05 (%02X)", o60_from(from));
    bench_send(1, g_bench.m04, g_bench.n04);
    bench_send(1, g_bench.m03, g_bench.n03);
    bench_run(VDK(17) + 2100);
    l135_ring_edge(&L, phy_sim_now(), false);
    from = g_bench.n;
    bench_run(VDK(17) + 5 * MS);
    bench_send(1, g_bench.m03, g_bench.n03);
    CHECK(o60_from(from) == 0x00, "an edge 17 µs after slot 0: not in its 0x05, built before it (%02X)",
          o60_from(from));
    from = g_bench.n;
    bench_run(VDK(18) + 5 * MS);
    CHECK(o60_from(from) == 0xFF, "... but in the next one (%02X)", o60_from(from));
    CHECK(!l135_out_of_model(&L) && l135_unmodelled(&L, 0x05) == 0, "nothing out of model");
}

/* samyang.md § 2.4: the guard "0x05/0x06 only in flow", proven with a layout that the
 * model can build: the traces' mask, set by l135_start_powered, and the pair at each VD. */
static void t_flow_guard(void)
{
    size_t from;
    long i;
    printf("samyang.md § 2.4 out of flow, valid layout: no 0x05/0x06\n");
    powered(false, false, true, true);
    from = g_bench.n;
    bench_run_for(500 * MS);
    CHECK(bench_count(from, 0x05) == 0 && bench_count(from, 0x06) == 0 &&
              l135_unmodelled(&L, 0x05) == 0 && l135_unmodelled(&L, 0x06) == 0,
          "out of flow, the traces' mask, 0x03/0x04 at each VD: no 0x05/0x06, and none is built");
    i = request(Q0A, sizeof Q0A, 100 * MS);
    from = g_bench.n;
    bench_run_for(200 * MS);
    CHECK(same_as_source(i, SRC_R0A) && bench_count(from, 0x05) >= 5 && bench_count(from, 0x06) >= 5,
          "control: the same mask, in flow, sends its 0x05/0x06");
}

/* samyang.md § 2.3 step 2: a 0x0A with null masks forgets the pending 0x05/0x06, a 0x0A
 * with a non-null mask keeps them. Out of flow at the start, traces' mask: the 0x03/0x04
 * arrive without VD, no slot has converted them yet when the 0x0A with null masks is processed;
 * the following slots can emit nothing, out of flow, before the 0x0A that turns the flow back on. */
static void t_zero_mask_forgets(void)
{
    size_t from;
    printf("samyang.md § 2.3 null masks: the pending 0x05/0x06 are forgotten\n");
    for (int zero = 1; zero >= 0; zero--) {
        powered(false, false, false, false);
        bench_send(1, g_bench.m03, g_bench.n03);
        bench_send(1, g_bench.m04, g_bench.n04);
        bench_run_for(30 * MS);
        /* the 0x03 changed the iris setpoint (samyang.md § 4.9): step 1 stops the motors, and the echo waits
         * for them to stop, 200 ms at most (samyang.md § 2.3) */
        if (zero) CHECK(same_msg(request(Q0A_OFF, sizeof Q0A_OFF, 300 * MS), Q0A_OFF, sizeof Q0A_OFF), "0x0A with null masks: echo");
        bsk_phy_vd(60);
        bench_run_for(100 * MS);
        from = g_bench.n;
        CHECK(same_as_source(request(Q0A, sizeof Q0A, 300 * MS), SRC_R0A), "0x0A with the traces' mask: echo");
        bench_run_for(200 * MS);
        if (zero)
            CHECK(bench_count(from, 0x05) == 0 && bench_count(from, 0x06) == 0,
                  "0x03/0x04 received, then null masks: switched back on without a new 0x03/0x04, the flow sends nothing");
        else
            CHECK(bench_count(from, 0x05) == 1 && bench_count(from, 0x06) == 1,
                  "control, without the null masks: the pending 0x05 and 0x06 go out once the flow is on");
    }
}

/* samyang.md § 2.3, 0x0A with a layout the traces do not show: echo, then 0x05/0x06 flagged "unmodelled",
 * with no fabricated reply. */
static void t_other_mask(void)
{
    static const uint8_t Q0A_OTHER[17] = {0x0A, 0x01, 0, 0, 0, 0, 0, 0, 0, 0x01};
    uint32_t u05, u06;
    size_t from;
    printf("samyang.md § 2.3 layout other than the traces': not modelled\n");
    powered(true, false, true, true);
    CHECK(same_msg(request(Q0A_OTHER, sizeof Q0A_OTHER, 300 * MS), Q0A_OTHER, sizeof Q0A_OTHER),
          "0x0A with another mask: echo (samyang.md § 2.3)");
    u05 = l135_unmodelled(&L, 0x05);
    u06 = l135_unmodelled(&L, 0x06);
    from = g_bench.n;
    bench_run_for(300 * MS);
    CHECK(bench_count(from, 0x05) == 0 && bench_count(from, 0x06) == 0 &&
              l135_unmodelled(&L, 0x05) > u05 && l135_unmodelled(&L, 0x06) > u06,
          "in flow, another mask: no 0x05/0x06 made, each counted not modelled");
}

/* ─────────────────────────── samyang.md § 2.4 and § 3.1 the cadence, homing ─────────────────────────── */

static size_t homing_replies(bool flow, bool vd, bool loop, uint64_t wait)
{
    size_t from;
    powered(flow, true, vd, loop);
    from = g_bench.n;
    bench_send(2, Q10, sizeof Q10);
    bench_run_for(wait);
    return bench_count(from, 0x10);
}

/* samyang.md § 2.4, § 3.1: out of stream VD paces the homing; in stream it advances only while the body supplies the
 * pair, the iris path on the 0x03 and the focus path on the 0x04, and otherwise stalls without 10 00 until the pair
 * resumes. Without VD, even with the pair, no motion starts and the fake ends with a 0x17, not 10 00. A body that
 * stops its pair during a homing never gets its reply. */
static void t_cadence(void)
{
    size_t from;
    long i;
    printf("samyang.md § 2.4, § 3.1 what clocks the homing\n");
    CHECK(homing_replies(false, true, false, 2000 * MS) == 1, "out of flow, VD present: the homing advances, 10 00");
    CHECK(homing_replies(true, true, true, 2000 * MS) == 1, "in flow, 0x03 and 0x04 at each frame: 10 00");
    i = bench_find(0, 0x10, 0, 0);
    CHECK(i >= 0 && BENCH_EV(i).frame.msg[1] == 0x00 && BENCH_EV(i).frame.len == 2, "the reply is 10 00 (full:35)");
    CHECK(homing_replies(true, true, false, 8000 * MS) == 0, "in flow, without 0x03/0x04: the homing stalls, no 10 00 in 8 s");
    from = g_bench.n;
    bench_loop(true);
    bench_run_for(2000 * MS);
    CHECK(bench_count(from, 0x10) == 1, "the loop resumes: the stalled homing restarts and replies");
    CHECK(homing_replies(false, false, false, 8000 * MS) == 0, "out of flow, without VD or 0x03/0x04: nothing runs, no 10 00");
    /* each processing has its gate: in flow, slot 3 does not run the iris, nor slot 4 the frame */
    {
        uint8_t iris_only[] = {0x10, 0x04};
        uint8_t m03[64], m04[64];
        size_t n03 = g_bench.n03, n04 = g_bench.n04;
        memcpy(m03, g_bench.m03, n03);
        memcpy(m04, g_bench.m04, n04);
        powered(true, true, true, false);
        bench_loop_msgs(m03, 0, m04, n04);             /* the 0x04 alone, at each VD */
        bench_loop(true);
        from = g_bench.n;
        bench_send(2, iris_only, sizeof iris_only);
        bench_run_for(4000 * MS);
        CHECK(bench_count(from, 0x10) == 0, "in flow, 0x04 without 0x03: the iris homing stalls (slot 3 does not count in flow)");
        powered(true, true, true, false);
        bench_loop_msgs(m03, n03, m04, 0);             /* the 0x03 alone, at each VD */
        bench_loop(true);
        from = g_bench.n;
        bench_send(2, QF32, sizeof QF32);
        bench_run_for(4000 * MS);
        CHECK(bench_count(from, 0x10) == 0, "in flow, 0x03 without 0x04: the focus homing ('F' 0x32) stalls (slot 4 does not count in flow)");
        powered(false, true, true, false);
        from = g_bench.n;
        bench_send(2, iris_only, sizeof iris_only);
        bench_run_for(2000 * MS);
        CHECK(bench_count(from, 0x10) == 1, "out of flow, VD present: the iris homing alone replies (slot 3)");
    }
    /* out of flow, without VD, with 0x03/0x04: the processing runs, but no motion starts */
    powered(false, true, false, false);
    from = g_bench.n;
    bench_send(2, Q10, sizeof Q10);
    for (int k = 0; k < 600; k++) {
        bench_send(1, g_bench.m03, g_bench.n03);
        bench_send(1, g_bench.m04, g_bench.n04);
        bench_run_for(16667);
    }
    CHECK(bench_count(from, 0x10) == 0 && bench_count(from, 0x17) == 1,
          "without VD, no motion starts: deadlines, resends, then 0x17 without 10 00 (samyang.md § 3.1)");
}

/* samyang.md § 3.1, § 2.5: a 0x10 with neither bit 2 nor bit 3 does nothing and never replies, a 0x10 during a
 * homing restarts it with a single 10 00, and a failed focus path still ends with 10 00, its 0x17 lost to the
 * transmit lock. A body must not read 10 00 as a successful reference. */
static void t_homing(void)
{
    uint8_t q10_none[] = {0x10, 0x03};
    size_t from;
    printf("samyang.md § 3.1 the homing\n");
    CHECK(homing_replies(true, true, true, 3000 * MS) == 1, "reference");
    powered(true, true, true, true);
    from = g_bench.n;
    bench_send(2, q10_none, sizeof q10_none);
    bench_run_for(3000 * MS);
    CHECK(bench_count(from, 0x10) == 0, "neither bit 2 nor bit 3: nothing, and no reply will come");
    powered(true, true, true, true);
    from = g_bench.n;
    bench_send(2, Q10, sizeof Q10);
    bench_run_for(300 * MS);
    bench_send(2, Q10, sizeof Q10);
    bench_run_for(3000 * MS);
    CHECK(bench_count(from, 0x10) == 1, "a 0x10 during a homing restarts it: a single reply");
    /* "frozen position" fault: each focus step fails; at the second failure, 10 00 anyway */
    powered(true, true, true, true);
    L.f.frozen_position = true;
    from = g_bench.n;
    bench_send(2, Q10, sizeof Q10);
    bench_run_for(8000 * MS);
    CHECK(bench_count(from, 0x10) == 1 && bench_count(from, 0x17) == 0 && L.dropped >= 1,
          "focus homing missed twice: 10 00, and the following 0x17 is dropped by the lock");
}

/* ─────────────────────────── samyang.md § 4 focus ─────────────────────────── */

/* A 0x1D target appended to the 0x04 in its frame (protocol.md § 7.4, § 7.4.2). */
static void focus_cmd(uint16_t value, uint8_t flags)
{
    uint8_t m[64];
    size_t n = g_bench.n04;
    memcpy(m, g_bench.m04, n);
    m[n++] = 0x1D;
    m[n++] = (uint8_t)value;
    m[n++] = (uint8_t)(value >> 8);
    m[n++] = 0x00;
    m[n++] = flags;
    bench_send(1, m, n);
}

static long first_ack(size_t from, uint8_t type)
{
    for (size_t i = from; i < g_bench.n; i++) {
        const bench_ev_t *b = &BENCH_EV(i);
        if (b->kind != BSK_PHY_FRAME || b->frame.msg[0] != 0x06) continue;
        for (size_t o = 40; o + 1 < b->frame.len; o += 2)
            if (b->frame.msg[o] == type) return (long)i;
    }
    return -1;
}

static long last_06(void)
{
    for (size_t i = g_bench.n; i-- > 0;)
        if (BENCH_EV(i).kind == BSK_PHY_FRAME && BENCH_EV(i).frame.msg[0] == 0x06) return (long)i;
    return -1;
}

static int32_t last_pos06(void)
{
    long i = last_06();
    return i >= 0 ? pos06(i) : -1;
}

/* samyang.md § 4.1 to § 4.4, § 2.3: a 0x1D in steps moves to its target, silently clamped to the limit, and is
 * acknowledged 1D 00 after the 0x06 in the same frame, a refused unit included; a 0x1C evicts it and stops the motor
 * on the way; a 0x0A cancels it without acknowledgement. A 1D 00 proves neither arrival nor success. */
static void t_focus(void)
{
    size_t from;
    long i;
    uint8_t stop[] = {0x1C};
    printf("samyang.md § 4 focus\n");
    powered(true, true, true, true);
    from = g_bench.n;
    focus_cmd(20000, 0x00);
    bench_run_for(1500 * MS);
    i = first_ack(from, 0x1D);
    CHECK(i >= 0 && pos06(i) == 20000, "0x1D in steps: the position goes to the target, then 1D 00 after the 0x06");
    CHECK(i >= 0 && BENCH_EV(i).frame.msg[40] == 0x1D && BENCH_EV(i).frame.msg[41] == 0x00 && BENCH_EV(i).frame.len == 42,
          "the ack follows the 0x06 in the same class 1 frame (samyang.md § 4.4)");
    from = g_bench.n;
    focus_cmd(40000, 0x00);
    bench_run_for(3000 * MS);
    i = first_ack(from, 0x1D);
    CHECK(i >= 0 && pos06(i) == 0x790C, "target beyond the limit: clamped to 30988 silently, then 1D 00 (samyang.md § 4.3)");
    from = g_bench.n;
    focus_cmd(40000, 0x00);
    bench_run_for(200 * MS);
    i = first_ack(from, 0x1D);
    CHECK(i >= 0 && last_pos06() == 0x790C, "already at the limit, target beyond: no motion, then 1D 00 (samyang.md § 4.3)");
    from = g_bench.n;
    focus_cmd(15000, 0x01);
    bench_run_for(200 * MS);
    CHECK(first_ack(from, 0x1D) >= 0 && last_pos06() == 0x790C, "unit 1 refused: 1D 00, without motion");
    from = g_bench.n;
    focus_cmd((uint16_t)-1000, 0x04);
    bench_run_for(1000 * MS);
    CHECK(first_ack(from, 0x1D) >= 0 && last_pos06() == 0x790C - 1000, "bit 2: signed relative move");
    /* eviction and stop */
    from = g_bench.n;
    focus_cmd(15000, 0x00);
    bench_run_for(300 * MS);
    bench_send(1, stop, sizeof stop);
    bench_run_for(500 * MS);
    i = first_ack(from, 0x1D);
    CHECK(i >= 0 && first_ack(from, 0x1C) >= i, "0x1C during a 0x1D: the old one gets 1D 00, then 1C 00 at the stop (samyang.md § 4.4)");
    CHECK(last_pos06() > 15000 && last_pos06() < 0x790C - 1000, "0x1C: the motor stops on the way");
    /* the 0x0A cancels the 0x1D without ack */
    from = g_bench.n;
    focus_cmd(20000, 0x00);
    bench_run_for(100 * MS);
    CHECK(same_as_source(request(Q0A, sizeof Q0A, 300 * MS), SRC_R0A), "0x0A during a 0x1D: echo");
    bench_run_for(2000 * MS);
    CHECK(first_ack(from, 0x1D) < 0 && last_pos06() != 20000, "0x0A: motors stopped, 0x1D cancelled without ack (samyang.md § 2.3)");
    /* "frozen position" fault */
    powered(true, true, true, true);
    L.f.frozen_position = true;
    from = g_bench.n;
    focus_cmd(20000, 0x00);
    bench_run_for(2000 * MS);
    CHECK(first_ack(from, 0x1D) < 0 && last_pos06() == 14623, "frozen position: the 0x06 no longer moves, no ack");
}

/* A class 1 frame: the 0x04 of the pair, then `x` (like focus_cmd). */
static void send_after_04(const uint8_t *x, size_t nx)
{
    uint8_t m[64];
    size_t n = g_bench.n04;
    memcpy(m, g_bench.m04, n);
    if (nx) memcpy(m + n, x, nx);              /* send_after_04(NULL, 0): memcpy is not passed NULL, even for 0 bytes */
    bench_send(1, m, n + nx);
}

/* samyang.md § 4.4: two completions before the same 0x06; the acks follow it in the same frame, 1D then 1C
 * (simplification S11 of sim/lens135.c). Without VD or loop, each 0x04 runs the frame processing (samyang.md
 * § 2.4), and the 0x06 goes out only at slot 1 of the VD edge the test sets. */
static void t_acks_order(void)
{
    static const uint8_t go[] = {0x1D, 0x20, 0x4E, 0x00, 0x00};       /* 20000, in steps */
    static const uint8_t stop[] = {0x1C};
    size_t from;
    long i;
    printf("samyang.md § 4.4 the order of the acks in the 0x06 frame\n");
    powered(true, false, false, false);
    send_after_04(go, sizeof go);
    bench_run_for(10 * MS);
    phy_sim_vd_edge();                          /* the motion starts; a 0x06 without ack goes out */
    bench_run_for(50 * MS);
    send_after_04(stop, sizeof stop);           /* 0x1D evicted: 1D 00 pending; stop requested */
    bench_run_for(10 * MS);
    send_after_04(NULL, 0);                     /* motor stopped: 1C 00 pending */
    bench_run_for(10 * MS);
    from = g_bench.n;
    phy_sim_vd_edge();
    bench_run_for(30 * MS);
    i = bench_find(from, 0x06, 0, 0);
    CHECK(i >= 0 && BENCH_EV(i).frame.len == 44 && BENCH_EV(i).frame.msg[40] == 0x1D && BENCH_EV(i).frame.msg[41] == 0x00 &&
              BENCH_EV(i).frame.msg[42] == 0x1C && BENCH_EV(i).frame.msg[43] == 0x00,
          "1D 00 then 1C 00, in the 0x06 frame that follows both ends (samyang.md § 4.4)");
}

/* For each 0x06 from `from` on, the expected direction from the position of the previous 0x06. */
static void check_direction(size_t from, size_t *up, size_t *down, size_t *still, size_t *bad)
{
    long prev = -1;
    for (size_t k = g_bench.n > BENCH_LOG_CAP ? g_bench.n - BENCH_LOG_CAP : 0; k < g_bench.n; k++) {
        const bench_ev_t *b = &BENCH_EV(k);
        if (b->kind != BSK_PHY_FRAME || b->frame.msg[0] != 0x06) continue;
        if (prev >= 0 && k >= from) {
            int32_t p0 = pos06(prev), p1 = pos06((long)k);
            uint8_t want = p1 > p0 ? 0x02 : p1 < p0 ? 0x04 : 0x00;
            if (want == 0x02) (*up)++;
            else if (want == 0x04) (*down)++;
            else (*still)++;
            if ((b->frame.msg[2] & 0x06) != want) (*bad)++;
        }
        prev = (long)k;
    }
}

/* samyang.md § 4.8, the 0x06: offset 1 bits 1-2, direction of change of the position between two 0x06
 * (bit 1 if it increased, bit 2 if it decreased); offset 0, bits 0-2 = 2, bit 3
 * position >= 29988 (0x7524), bit 5 position >= high limit 30988 (0x790C, samyang.md § 4.3). */
static void t_06_fields(void)
{
    size_t from, up = 0, down = 0, still = 0, bad = 0;
    long i;
    printf("samyang.md § 4.8 the computed fields of the 0x06\n");
    powered(true, false, true, true);
    from = g_bench.n;
    focus_cmd(20000, 0x00);
    bench_run_for(1500 * MS);
    focus_cmd(15000, 0x00);
    bench_run_for(1500 * MS);
    check_direction(from, &up, &down, &still, &bad);
    CHECK(up > 0 && down > 0 && still > 0 && bad == 0,
          "direction between two 0x06: 02 going up (%zu), 04 going down (%zu), 00 still (%zu): %zu mismatch(es)",
          up, down, still, bad);
    focus_cmd(40000, 0x00);
    bench_run_for(3000 * MS);
    i = last_06();
    CHECK(last_pos06() == 0x790C && i >= 0 && BENCH_EV(i).frame.msg[1] == 0x2A,
          "at the high limit 30988: offset 0 = 2A (bits 0-2 = 2, bit 3, bit 5)");
    focus_cmd((uint16_t)-1, 0x04);
    bench_run_for(300 * MS);
    i = last_06();
    CHECK(last_pos06() == 0x790B && i >= 0 && BENCH_EV(i).frame.msg[1] == 0x0A,
          "one step below the high limit: offset 0 = 0A, bit 5 cleared");
}

/* samyang.md § 4.5: the 0x1C does not get the stop within 1.2 s -> forced stop, 0x17, 1C 00. The 0x1D that follows
 * the 0x1C does not touch its work (samyang.md § 4.1: one flag per order) and restarts the motor towards 30000, more
 * than 1.2 s away. The 0x17: 3 bytes, class 3 (protocol.md § 4.2, § 7.16); its last two are not published
 * (taken from the firmware, meaning unknown), the fake sets them to zero (lens135.c, tx_msg()). */
static void t_stop_deadline(void)
{
    static const uint8_t stop[] = {0x1C};
    static const uint8_t go[] = {0x1D, 0x30, 0x75, 0x00, 0x00};       /* 30000, in steps */
    static const uint8_t fail[] = {0x17, 0x00, 0x00};
    uint64_t t0, dt;
    size_t from;
    long i;
    printf("samyang.md § 4.5 the 1.2 s deadline of the 0x1C\n");
    powered(true, false, true, true);
    from = g_bench.n;
    t0 = phy_sim_now();
    send_after_04(stop, sizeof stop);
    send_after_04(go, sizeof go);
    bench_run_for(2500 * MS);
    i = bench_find(from, 0x17, 0, 0);
    dt = i >= 0 ? BENCH_EV(i).t - t0 : 0;
    CHECK(same_msg(i, fail, sizeof fail) && BENCH_EV(i).frame.cls == 3 && dt > 1200 * MS && dt < 1250 * MS,
          "stop not obtained within 1.2 s: 17 00 00, class 3 (%llu ms after the 0x1C)", (unsigned long long)(dt / MS));
    CHECK(bench_count(from, 0x17) == 1 && first_ack(from, 0x1C) >= 0 && first_ack(from, 0x1D) >= 0,
          "then 1C 00, and 1D 00 when the motor stops");
    CHECK(last_pos06() > 14623 && last_pos06() < 30000, "forced stop: the motor stops before the target (%d)", last_pos06());
}

/* samyang.md § 4.9: each 0x03 stores the aperture setpoint; the iris moves only if it changes (simplification S4
 * of sim/lens135.c). Observable through samyang.md § 2.3 step 1: a 0x0A cancels the pending 0x1D if a motor is
 * moving, and leaves it otherwise. The changed byte, offset 3 of the 0x03, is in the setpoint. */
static void t_iris(void)
{
    static const uint8_t go[] = {0x1D, 0x20, 0x4E, 0x00, 0x00};       /* 20000, in steps */
    uint8_t m03[64];
    size_t n03, from;
    printf("samyang.md § 4.9 the iris follows the 0x03 setpoint\n");
    for (int moved = 0; moved < 2; moved++) {
        powered(true, false, true, true);       /* the pair has set its setpoint; the iris has arrived */
        bench_loop(false);
        bench_run_for(50 * MS);
        n03 = g_bench.n03;
        memcpy(m03, g_bench.m03, n03);
        if (moved) m03[4] ^= 0x10;
        from = g_bench.n;
        bench_send(1, m03, n03);
        bench_send(1, go, sizeof go);            /* without 0x04: the 0x1D waits for the frame processing */
        bench_send(2, Q0A, sizeof Q0A);
        bench_run_for(300 * MS);
        CHECK(same_as_source(bench_find(from, 0x0A, 0, 0), SRC_R0A), "0x0A: echo");
        bench_loop(true);
        bench_run_for(1500 * MS);
        if (moved)
            CHECK(first_ack(from, 0x1D) < 0 && last_pos06() == 14623,
                  "aperture setpoint changed: the iris moves, the 0x0A cancels the 0x1D without ack");
        else
            CHECK(first_ack(from, 0x1D) >= 0 && last_pos06() == 20000,
                  "same setpoint: the iris does not move, the 0x0A lets the 0x1D run to the end");
    }
}

/* ─────────────────────────── samyang.md § 6 the 0x40 channel ─────────────────────────── */

/* samyang.md § 6.3, § 6.4, § 2.5: service replies are deferred ('F' FB after the motor stops), the fork notifications
 * 'H'/'L' come only in service mode, outside homing, until an 'M' 0x31, and 'F' 0x32 ends with a standard 10 00 and
 * no 0x40 reply; the expected bytes are the captured ones. A subcommand the fake does not model is consumed and
 * flagged, never answered with a fabricated reply. */
static void t_service(void)
{
    uint8_t qfb[19] = {0x40, 'F', 0xFB, 0xF3, 0x44};           /* astro:25: go to 17651 */
    uint8_t rm31[19] = {0x40, 'M', 0x31, 0x26};
    uint8_t qf20[19] = {0x40, 'F', 0x20};
    size_t from;
    long i;
    printf("samyang.md § 6 the 0x40 channel\n");
    powered(true, false, true, true);
    from = g_bench.n;
    bench_send(2, QV, sizeof QV);
    bench_run_for(40 * MS);
    CHECK(bench_find(from, 0x40, 'V', 0) < 0, "0x40 reply: not before 50 ms");
    bench_run_for(100 * MS);
    i = bench_find(from, 0x40, 'V', 0);
    CHECK(same_as_source(i, SRC_R40_V), "'V': 01 05, the version of the human's lens (full:43)");
    CHECK(same_as_source(request(QFA, sizeof QFA, 150 * MS), SRC_R40_FA), "'F' FA: the position, 14623 (full:187)");
    /* before 'M', no service mode: no fork notification */
    from = g_bench.n;
    bench_send(2, qfb, sizeof qfb);
    bench_run_for(600 * MS);
    CHECK(same_as_source(bench_find(from, 0x40, 'F', 0xFB), SRC_R40_FB), "'F' FB: reply after the motor stops (full:393)");
    CHECK(bench_find(from, 0x40, 'L', 0xFB) < 0, "outside service mode: no fork notification");
    CHECK(same_as_source(request(QM, sizeof QM, 150 * MS), SRC_R40_M), "'M' 00: 26 (full:55)");
    /* service mode, without return: the fork crossed outside homing is notified ('L' going up, astro:28) */
    qfb[3] = 0x1F; qfb[4] = 0x39;                              /* back to 14623 */
    from = g_bench.n;
    bench_send(2, qfb, sizeof qfb);
    bench_run_for(600 * MS);
    i = bench_find(from, 0x40, 'H', 0xFB);
    CHECK(i >= 0 && (BENCH_EV(i).frame.msg[3] | BENCH_EV(i).frame.msg[4] << 8) == 14835,
          "service mode: going down, 'H' at the edge position (astro:323, astro:403)");
    from = g_bench.n;
    bench_send(2, QF32, sizeof QF32);
    bench_run_for(2000 * MS);
    CHECK(bench_count(from, 0x10) == 1 && bench_count(from, 0x40) == 0,
          "service mode: a homing crosses the fork without notification (samyang.md § 6.4: outside homing)");
    CHECK(same_msg(request(QM31, sizeof QM31, 150 * MS), rm31, sizeof rm31), "'M' 31: 4D 31 26 (samyang.md § 6.3)");
    qfb[3] = 0xF3; qfb[4] = 0x44;
    from = g_bench.n;
    bench_send(2, qfb, sizeof qfb);
    bench_run_for(600 * MS);
    CHECK(bench_find(from, 0x40, 'L', 0xFB) < 0, "after 'M' 31: no more fork notification (samyang.md § 6.4)");
    from = g_bench.n;
    bench_send(2, QF32, sizeof QF32);
    bench_run_for(2000 * MS);
    CHECK(bench_count(from, 0x10) == 1 && bench_find(from, 0x40, 'F', 0x32) < 0,
          "'F' 0x32: focus homing only, ended by a standard 10 00, without 0x40 reply (reboots:547-549)");
    from = g_bench.n;
    bench_send(2, qf20, sizeof qf20);
    bench_run_for(200 * MS);
    CHECK(bench_find(from, 0x40, 'F', 0x20) < 0 && l135_unmodelled(&L, 0x40) == 1,
          "subcommand outside the list: consumed, not modelled, no reply");
}

/* The configuration of the Custom switch (simplification S13 of sim/lens135.c; samyang.md § 5.2, § 6.3): 'P' 0x38
 * stores it if each nibble of d - 0x30 is below 3, 'P' 0xFA returns it at data byte 7, factory value 10, and the
 * seven bytes before it at 0; a power cut keeps it (the flash, reloaded at start-up). The expected replies are
 * written here by hand from those sections. */
static bool custom_is(uint8_t cfg)
{
    static const uint8_t QPFA[19] = {0x40, 'P', 0xFA};
    uint8_t r[19] = {0x40, 'P', 0xFA};
    r[10] = cfg;
    return same_msg(request(QPFA, sizeof QPFA, 150 * MS), r, sizeof r);
}

/* samyang.md § 5.2, § 6.3, simplification S13 of sim/lens135.c: 'P' 0x38 stores the Custom switch configuration only
 * for the nine valid values and answers an echo with zero data, 'P' 0xFA returns it at data byte 7, 10 from the
 * factory, and a power cut keeps it. The echo does not prove the write; only a read back does. */
static void t_custom(void)
{
    static const uint8_t R38[19] = {0x40, 'P', 0x38};
    static const uint8_t BAD[] = {0x33, 0x60, 0x2F, 0x00, 0xFF};   /* v = 03, 30, FF, D0, CF: a nibble at 3 or more */
    uint8_t q38[19] = {0x40, 'P', 0x38, 0x51};                      /* high 2 (MF), low 1 (AF) */
    uint8_t q[19] = {0x40, 'P', 0xFA, 0x53};
    size_t from;
    printf("'P' 0x38 stores the configuration of the Custom switch, 'P' 0xFA returns it, a cut keeps it\n");
    powered(true, false, true, true);
    CHECK(custom_is(0x10), "'P' FA: 40 50 FA, seven 00, 10 from the factory, then 00 (samyang.md § 5.2, § 6.3)");
    CHECK(same_msg(request(q38, sizeof q38, 150 * MS), R38, sizeof R38), "'P' 38 51: the echo, data at zero (samyang.md § 6.3)");
    CHECK(custom_is(0x21), "'P' FA: 21 stored by 'P' 38 51");
    for (size_t i = 0; i < sizeof BAD; i++) {
        q38[3] = BAD[i];
        CHECK(same_msg(request(q38, sizeof q38, 150 * MS), R38, sizeof R38) && custom_is(0x21),
              "'P' 38 %02X: the echo, nothing stored (samyang.md § 6.3)", BAD[i]);
    }
    q38[3] = 0x30;
    CHECK(same_msg(request(q38, sizeof q38, 150 * MS), R38, sizeof R38) && custom_is(0x00), "'P' 38 30: 00 stored");
    q38[3] = 0x52;
    CHECK(same_msg(request(q38, sizeof q38, 150 * MS), R38, sizeof R38) && custom_is(0x22), "'P' 38 52: 22 stored");
    l135_power(&L, phy_sim_now(), false);
    bench_run_for(500 * MS);
    l135_start_powered(&L, phy_sim_now(), true, false);
    bench_run_for(100 * MS);
    CHECK(custom_is(0x22), "after a cut: 22, kept (samyang.md § 5.2)");
    from = g_bench.n;
    bench_send(2, q, sizeof q);
    q[2] = 0x11;                                                   /* 'P' 11: writes the flash (samyang.md § 7.2) */
    q[3] = 0x00;
    bench_send(2, q, sizeof q);
    bench_run_for(200 * MS);
    CHECK(bench_count(from, 0x40) == 0 && l135_unmodelled(&L, 0x40) == 2,
          "'P' FA 53 and 'P' 11, outside the list: consumed, not modelled, no reply");
    CHECK(custom_is(0x22), "... and nothing has changed");
    fresh();
    l135_start_powered(&L, phy_sim_now(), true, false);
    bsk_phy_vd(60);
    bench_loop(true);
    bench_run_for(100 * MS);
    CHECK(custom_is(0x10), "another 135 (l135_init): 10 from the factory");
}

/* ─────────────────── the Custom switch (S14), the native aperture (S15) ─────────────────── */

/* the board's 0x08 to a recognised Samyang (body08_flags, components/session/init.c) */
static const uint8_t Q08_06[] = {0x08, 0x06, 0, 0, 0, 0, 0, 0, 0};
static const uint8_t Q08_00[] = {0x08, 0x00, 0, 0, 0, 0, 0, 0, 0};

/* The fake 135 left powered (normal mode), `cfg` in flash, the switch at M2 if `m2`; the traced pair (setpoint
 * 11B2, offset 3 of the 0x04 at 83: the body's AF bit set) goes out at each VD edge, the first with number `seq`. */
static void powered_cfg(uint8_t cfg, bool m2, uint8_t seq)
{
    fresh();
    L.custom = cfg;
    L.in.m2 = m2;
    g_bench.seq = seq;
    l135_start_powered(&L, phy_sim_now(), true, false);
    bsk_phy_vd(60);
    bench_loop(true);
}

/* The VD frame that follows the present instant (VDK). */
static unsigned vd_next(void) { return (unsigned)((phy_sim_now() - T0) / 16666u) + 1; }

/* The 0x05 received in [VDK(k), VDK(k) + 8 ms): the one from slot 0 of this frame; -1 if there is none. */
static long at05(unsigned k)
{
    size_t from;
    bench_run(VDK(k));
    from = g_bench.n;
    bench_run(VDK(k) + 8 * MS);
    return bench_find(from, 0x05, 0, 0);
}

static uint8_t off05(long i, unsigned off)
{
    return i >= 0 && BENCH_EV(i).frame.len > off + 1 ? BENCH_EV(i).frame.msg[off + 1] : 0xEE;
}

/* Offsets 19, 18 and 17 of 0x05 i, in this order: 0x011200 = valid, 1200; EEEEEE without a 0x05. */
static uint32_t ap05(long i)
{
    return (uint32_t)off05(i, 19) << 16 | (uint32_t)off05(i, 18) << 8 | off05(i, 17);
}

/* n edges (falling if n < 0) at VDK(k) + 12 ms, k the next frame: after the 0x03 of VDK(k), processed 5 ms after
 * it (loop_us), and its 0x04, 5 ms later. The offset 60 they set is in the 0x05 of VDK(k + 1), built in
 * slot 0; the 0x03 of VDK(k + 1) counts them, and the 0x05 of VDK(k + 2) publishes the native aperture. Returns k. */
static unsigned turn(int n)
{
    unsigned k = vd_next();
    bench_run(VDK(k) + 12 * MS);
    for (int e = 0; e < (n < 0 ? -n : n); e++) l135_ring_edge(&L, phy_sim_now(), n > 0);
    return k;
}

/* The native aperture published after n edges. */
static uint32_t turn_ap(int n) { return ap05(at05(turn(n) + 2)); }

/* Offset 62 of the 0x05 of the next frame. */
static uint8_t o62_next(void) { return off05(at05(vd_next() + 1), 62); }

/* samyang.md § 5.2 to § 5.4, simplification S14 of sim/lens135.c: in normal mode 0x05 offset 62 bit 1 says whether the
 * current switch position is configured MF, and a ring edge sets offset 60 only in an AF position. A 0x08 with
 * neither bit 0x02 nor 0x04, or an uncleared 0x01 FF 01 00, forces M1 = AF and M2 = MF in RAM: the board's 08 06
 * avoids it, and once forced only a power cut or a 'P' 0x38 restores the positions. */
static void t_switch(void)
{
    static const uint8_t q38_30[19] = {0x40, 'P', 0x38, 0x30};
    static const uint8_t q38_02[19] = {0x40, 'P', 0x38, 0x32};
    unsigned k;
    long i;
    printf("S14: the Custom switch — offset 62 and offset 60 follow the configuration of the current position; the "
           "old body's forcing, in RAM\n");
    /* 02: M1 = APERTURE, M2 = MF */
    powered_cfg(0x02, true, 0);
    bench_run_for(100 * MS);
    CHECK(o62_next() == 0x01, "M2 configured MF, before any 0x08: 01, offset 62 at startup, unchanged (S14 of lens135.c)");
    (void)request(Q08_06, sizeof Q08_06, 30 * MS);
    CHECK(o62_next() == 0x03, "... after the 0x08 with bit 0x04, in normal mode: 03 (samyang.md § 5.2)");
    k = turn(1);
    CHECK(off05(at05(k + 1), 60) == 0x00, "M2 in MF: an edge does not set offset 60 (samyang.md § 5.4)");
    L.in.m2 = false;
    CHECK(o62_next() == 0x01, "the switch at M1, configured APERTURE: 01 (samyang.md § 5.2)");
    k = turn(1);
    CHECK(off05(at05(k + 1), 60) == 0x00, "M1 in APERTURE: an edge does not set offset 60");
    CHECK(!l135_out_of_model(&L), "nothing out of model");

    /* normal mode: before homing, offset 62 is cleared (samyang.md § 5.2) */
    power_and_handshake();
    (void)request(q38_02, sizeof q38_02, 150 * MS);
    L.in.m2 = true;
    (void)request(Q08_06, sizeof Q08_06, 30 * MS);
    (void)request(Q0A, sizeof Q0A, 100 * MS);
    bsk_phy_vd(60);
    bench_loop(true);
    bench_run_for(100 * MS);
    CHECK(o62_next() == 0x01, "02 stored by 'P' 38 32, M2 = MF, before the homing (mode 0): 01 (samyang.md § 5.2)");
    (void)request(Q10, sizeof Q10, 1500 * MS);
    CHECK(o62_next() == 0x03, "... after the homing (normal mode, samyang.md § 5.2): 03");

    /* the forcing: 00 in flash, M1 and M2 at APERTURE */
    powered_cfg(0x00, false, 0);
    bench_run_for(100 * MS);
    (void)request(Q01, sizeof Q01, 30 * MS);
    (void)request(Q08_06, sizeof Q08_06, 30 * MS);
    k = turn(1);
    i = at05(k + 1);
    CHECK(off05(i, 60) == 0x00 && off05(i, 62) == 0x01,
          "0x01 with FF 01 00 then 0x08 with bit 0x04 (the board's init): no forcing, M1 in APERTURE (%02X, %02X)", off05(i, 60),
          off05(i, 62));
    L.in.m2 = true;
    CHECK(o62_next() == 0x01, "... M2 in APERTURE: 01");
    L.in.m2 = false;
    (void)request(Q01, sizeof Q01, 30 * MS);
    (void)request(Q08, sizeof Q08, 30 * MS);
    k = turn(1);
    i = at05(k + 1);
    CHECK(off05(i, 60) == 0x01 && off05(i, 62) == 0x01,
          "0x01 with FF 01 00 then 0x08 without bit 0x04 (full:14): M1 forced to AF, the edge sets 01 (samyang.md § 5.2, § 5.3) "
          "(%02X, %02X)", off05(i, 60), off05(i, 62));
    L.in.m2 = true;
    CHECK(o62_next() == 0x03, "... M2 forced to MF: 03");
    (void)request(Q08_06, sizeof Q08_06, 30 * MS);
    CHECK(o62_next() == 0x03, "a 0x08 with bit 0x04 clears the flag (samyang.md § 5.3) but does not restore the flash: M2 still MF, 03");
    (void)request(q38_30, sizeof q38_30, 150 * MS);
    CHECK(o62_next() == 0x01, "'P' 38 30 also sets the positions in RAM (samyang.md § 6.3): M2 in APERTURE, 01");
    powered_cfg(0x00, true, 0);
    bench_run_for(100 * MS);
    (void)request(Q08_00, sizeof Q08_00, 30 * MS);
    CHECK(o62_next() == 0x03, "a 0x08 with neither bit 0x02 nor 0x04, without 0x01 (samyang.md § 5.2): M2 forced to MF, 03");
    CHECK(!l135_out_of_model(&L), "nothing out of model");
}

/* The native aperture against table 0, written here by hand: each aperture six times, 4543 (11BF) at indexes 0-5,
 * 4608 (1200) at indexes 6-11, 4693 (1255) at indexes 12-17, ..., 6314 (18AA) at indexes 126-131, 6400 (1900) at
 * index 132. */
static void t_native(void)
{
    uint8_t m03[64], m04[64];
    size_t n03, n04, from, none = 0;
    unsigned k;
    uint32_t v;
    long i, first = -1;
    printf("S15: native aperture — in APERTURE position, the body's AF bit set, the lens counts the edges and publishes "
           "the aperture at offsets 17-19\n");
    /* the entry: 01 in flash (M1 = APERTURE, M2 = AF), the 0x03 numbered from 0 */
    powered_cfg(0x01, false, 0);
    from = g_bench.n;
    bench_run_for(200 * MS);
    for (i = bench_find(from, 0x05, 0, 0); i >= 0 && first < 0; i = bench_find((size_t)i + 1, 0x05, 0, 0)) {
        if (ap05(i) == 0) none++;
        else first = i;
    }
    CHECK(none == 3 && ap05(first) == 0x0111BF,
          "the 0x05 of the 0x03 numbered 0, 1 and 2 without aperture (fewer than 3 numbers since 0, samyang.md § 5.5), then 11BF valid: "
          "the setpoint 11B2 below the first entry, index 0 (S15 of lens135.c) (%zu, %06X)", none, (unsigned)ap05(first));
    powered_cfg(0x01, false, 0x10);
    from = g_bench.n;
    bench_run_for(60 * MS);
    CHECK(ap05(bench_find(from, 0x05, 0, 0)) == 0x0111BF,
          "the first 0x03, numbered 10: the body's AF bit taken as set before any 0x04 (samyang.md § 5.5), the aperture at once");

    /* the exit: the switch at M2 (AF) */
    k = turn(0);
    L.in.m2 = true;
    CHECK(ap05(at05(k + 2)) == 0x0111BF && ap05(at05(k + 3)) == 0,
          "M2 in AF: the first 0x03 outside the mode keeps the publication, the second clears it (samyang.md § 5.5)");
    n03 = g_bench.n03;
    memcpy(m03, g_bench.m03, n03);
    n04 = g_bench.n04;
    memcpy(m04, g_bench.m04, n04);
    m03[4] = m03[6] = 0x00;                       /* the setpoint 1200, f/2 (4608) */
    m03[5] = m03[7] = 0x12;
    bench_loop_msgs(m03, n03, m04, n04);
    k = turn(6);
    CHECK(off05(at05(k + 1), 60) == 0x01, "M2 in AF: the edge sets offset 60 (samyang.md § 5.4)");
    /* the entry again, resynchronised on the setpoint; the edges turned outside the mode forgotten */
    k = turn(0);
    L.in.m2 = false;
    v = ap05(at05(k + 2));
    CHECK(v == 0x011200,
          "back at M1: the index restarts from the setpoint 1200, index 6, the counter reset to 0 "
          "(samyang.md § 5.5): the six edges of M2 do not count (%06X)", (unsigned)v);

    /* the ring */
    CHECK(turn_ap(-2) == 0x011200, "two edges toward open: nothing, the dead zone (samyang.md § 5.5)");
    CHECK(turn_ap(-1) == 0x0111BF, "the third: three indices at once, index 3, 11BF");
    CHECK(turn_ap(3) == 0x011200, "three edges toward closed: index 6, 1200 (samyang.md § 5.5)");
    CHECK(turn_ap(6) == 0x011255, "six edges: one third, index 12, 1255");
    CHECK(turn_ap(-15) == 0x0111BF && turn_ap(6) == 0x011200, "fifteen edges toward open: index clamped to 0 (samyang.md § 5.5), "
          "then six toward closed: index 6, 1200");
    (void)turn_ap(65);
    CHECK(turn_ap(65) == 0x011900 && turn_ap(-1) == 0x0118AA,
          "136 indices: clamped to 132 (samyang.md § 5.5), 1900; one edge toward open: index 131, 18AA");
    m03[4] = m03[6] = 0x00;                       /* the setpoint 1400, like an a<f> from the board */
    m03[5] = m03[7] = 0x14;
    bench_loop_msgs(m03, n03, m04, n04);
    bench_run_for(100 * MS);
    CHECK(ap05(at05(vd_next())) == 0x0118AA, "a new setpoint within the mode: the publication does not move, no "
          "resynchronisation (samyang.md § 5.5)");
    CHECK(turn_ap(-6) == 0x011855, "six edges toward open: the index restarts from its own, 125, 1855 — not from the setpoint");

    /* bit 0x10 of offset 12 (the board, around a focus motion) delays the resynchronisation */
    k = turn(0);
    L.in.m2 = true;
    m03[4] = m03[6] = 0x00;
    m03[5] = m03[7] = 0x12;
    m03[13] = 0x10;
    bench_loop_msgs(m03, n03, m04, n04);
    bench_run_for(100 * MS);
    k = turn(0);
    L.in.m2 = false;
    bench_run_for(100 * MS);
    CHECK(ap05(at05(vd_next())) == 0x011855, "back at M1, bit 0x10 set: no resynchronisation, the previous index "
          "published (samyang.md § 5.5)");
    k = turn(0);
    m03[13] = 0x00;
    bench_loop_msgs(m03, n03, m04, n04);
    CHECK(ap05(at05(k + 4)) == 0x011855 && ap05(at05(k + 5)) == 0x011200,
          "the bit dropped: three 0x03 wait (history entries 3 and 4 made unequal, S15 of lens135.c), the "
          "fourth resynchronises, 1200");

    /* the body's AF bit cleared */
    m04[4] = 0x81;
    bench_loop_msgs(m03, n03, m04, n04);
    bench_run_for(100 * MS);
    CHECK(ap05(at05(vd_next())) == 0, "a 0x04 without the body's AF bit (offset 3 at 81): outside the mode (samyang.md § 5.5)");
    m04[4] = 0x83;
    bench_loop_msgs(m03, n03, m04, n04);
    bench_run_for(100 * MS);
    CHECK(ap05(at05(vd_next())) == 0x011200, "... the bit set again: the mode, resynchronised on 1200");
    CHECK(!l135_out_of_model(&L), "nothing out of model");
    m03[13] = 0x08;
    bench_loop_msgs(m03, n03, m04, n04);
    bench_run_for(50 * MS);
    CHECK(l135_out_of_model(&L), "bit 3 of offset 12 (table 1, S15 of lens135.c): out of model");
}

/* ─────────────────────────── faults received ─────────────────────────── */

static size_t raw_then(const uint8_t *b, size_t n, uint64_t wait)
{
    size_t from = g_bench.n;
    phy_sim_raw(b, n);
    bench_run_for(wait);
    return g_bench.n - from;
}

/* samyang.md § 2.6, protocol.md § 3.2: bytes received with BODY_CS low, a bad checksum, end byte or length are dropped
 * in silence and change no state, a truncated frame swallows the next one, and a type the lens has no size for
 * blocks it until a power cut. A body must pave its frames exactly and bound every wait. */
static void t_received_faults(void)
{
    uint8_t q07[16], bad[16], q0a[32];
    size_t n07 = fr_encode(2, 0x3D, Q07, sizeof Q07, q07);
    size_t from;
    printf("samyang.md § 2.6 faulty frames received\n");
    power_and_handshake();
    bsk_phy_vd(60);
    CHECK(raw_then(q07, n07, 30 * MS) > 0, "reference: the well-formed 0x07 is served");
    /* bytes received with BODY_CS low: never stored (samyang.md § 2.6) */
    from = g_bench.n;
    phy_sim_raw_cs_low(q07, n07);
    bench_run_for(30 * MS);
    CHECK(bench_count(from, 0x07) == 0, "0x07 received with BODY_CS low: never stored, no reply");
    CHECK(raw_then(q07, n07, 30 * MS) > 0, "the next frame, BODY_CS high, is served");
    /* truncated frame: the parser counts the announced length and swallows the next one (samyang.md § 2.6,
     * protocol.md § 3.2) */
    from = g_bench.n;
    phy_sim_raw(q07, 5);
    phy_sim_raw(q07, n07);
    bench_run_for(30 * MS);
    CHECK(bench_count(from, 0x07) == 0, "truncated frame: dropped silently, the next one is swallowed then rejected");
    CHECK(raw_then(q07, n07, 30 * MS) > 0, "back to nominal: the frame after is served");
    /* wrong checksum, wrong end byte: silently discarded, without shifting the parser */
    memcpy(bad, q07, n07); bad[n07 - 3] ^= 0x01;
    CHECK(raw_then(bad, n07, 30 * MS) == 0, "wrong checksum: dropped silently");
    memcpy(bad, q07, n07); bad[n07 - 1] = 0x54;
    CHECK(raw_then(bad, n07, 30 * MS) == 0, "wrong end byte: dropped silently");
    CHECK(raw_then(q07, n07, 30 * MS) > 0, "the next frame is served");
    /* wrong length */
    memcpy(bad, q07, n07); bad[1] = 8;
    CHECK(raw_then(bad, n07, 30 * MS) == 0, "length < 9: frame abandoned");
    memcpy(bad, q07, n07); bad[2] = 0x01;
    CHECK(raw_then(bad, n07, 30 * MS) == 0, "nonzero length high byte: frame abandoned (samyang.md § 2.6)");
    CHECK(raw_then(q07, n07, 30 * MS) > 0, "the next frame is served");
    memcpy(bad, q07, n07); bad[1] = 11;
    from = g_bench.n;
    phy_sim_raw(bad, n07);
    phy_sim_raw(q07, n07);
    bench_run_for(30 * MS);
    CHECK(bench_count(from, 0x07) == 0, "length one byte too large: the end of the next frame is taken as its own");
    CHECK(raw_then(q07, n07, 30 * MS) > 0, "then back to nominal");
    /* no state changes: a 0x0A with a wrong checksum does not start the flow */
    fr_encode(2, 0x6B, Q0A, sizeof Q0A, q0a);
    q0a[sizeof Q0A + 5] ^= 0x10;
    bench_loop(true);
    from = g_bench.n;
    raw_then(q0a, sizeof Q0A + 8, 300 * MS);
    CHECK(bench_count(from, 0x0A) == 0 && bench_count(from, 0x05) == 0, "0x0A with wrong checksum: no echo, no flow");
    /* known type outside the list: consumed according to its descriptor, flagged, what follows is served */
    {
        uint8_t m[] = {0x19, 0x00, 0x07, 0x00};
        uint8_t f[16];
        size_t n = fr_encode(2, 0x01, m, sizeof m, f);
        from = g_bench.n;
        raw_then(f, n, 30 * MS);
        CHECK(bench_count(from, 0x19) == 0 && bench_count(from, 0x07) == 1 && l135_unmodelled(&L, 0x19) == 1,
              "0x19 (outside the list): consumed, counted not modelled, no reply; the following 0x07 is served");
    }
    /* type without a size: blocked until power cut (samyang.md § 2.6) */
    {
        uint8_t m[] = {0x02, 0x00};
        uint8_t f[16];
        size_t n = fr_encode(2, 0x01, m, sizeof m, f);
        raw_then(f, n, 30 * MS);
        CHECK(l135_blocked(&L), "0x02 (without descriptor): the dispatcher loops");
        from = g_bench.n;
        CHECK(raw_then(q07, n07, 2000 * MS) == 0, "blocked: nothing goes out any more, even for a 0x07");
        l135_power(&L, phy_sim_now(), false);
        bench_run_for(100 * MS);
        l135_power(&L, phy_sim_now(), true);
        bench_run_for(30 * MS);
        bsk_phy_body_cs(true);
        bench_run_for(3 * MS);
        bsk_phy_body_cs(false);
        bench_run_for(3 * MS);
        CHECK(!l135_blocked(&L) && raw_then(q07, n07, 30 * MS) > 0, "the power cut, the only way out: served again");
    }
    /* out of model: a type outside the table has no established effect */
    {
        uint8_t m[] = {0x00, 0x00};
        uint8_t f[16];
        size_t n = fr_encode(2, 0x01, m, sizeof m, f);
        raw_then(f, n, 30 * MS);
        CHECK(l135_out_of_model(&L), "type 0: out of model, reported");
    }
}

/* ─────────────────────────── faults emitted ─────────────────────────── */

/* The settable faults of l135_faults_t (sim/lens135.h): silence, a delayed reply, a reply truncated after k bytes. */

/* The settable faults of the fake (l135_faults_t, sim/lens135.h) do what they declare at the PHY boundary: silence
 * emits neither frame nor LENS_CS, a delay shifts the same reply by exactly that much, and a truncated reply surfaces
 * as one E_FRAMING and no frame (protocol.md § 3.2). The session tests drive the board's error paths with them. */
static void t_emitted_faults(void)
{
    uint64_t t_ref, t_late;
    size_t from;
    long i;
    printf("spec § 11 faults sent by the fake 135\n");
    power_and_handshake();
    L.f.silent = true;
    from = g_bench.n;
    bench_send(2, Q07, sizeof Q07);
    bench_run_for(100 * MS);
    CHECK(g_bench.n == from && L.silenced == 1, "silence: neither frame nor LENS_CS");

    power_and_handshake();
    from = g_bench.n;
    bench_send(2, Q07, sizeof Q07);
    t_ref = phy_sim_now();
    bench_run_for(100 * MS);
    i = bench_find(from, 0x07, 0, 0);
    t_ref = i >= 0 ? BENCH_EV(i).t - t_ref : 0;
    L.f.delay_us = 40 * MS;
    from = g_bench.n;
    bench_send(2, Q07, sizeof Q07);
    t_late = phy_sim_now();
    bench_run_for(200 * MS);
    i = bench_find(from, 0x07, 0, 0);
    t_late = i >= 0 ? BENCH_EV(i).t - t_late : 0;
    CHECK(i >= 0 && t_late == t_ref + 40 * MS && same_as_source(i, SRC_R07), "delayed reply: the same, 40 ms later");

    power_and_handshake();
    L.f.truncate_after = 12;
    from = g_bench.n;
    bench_send(2, Q07, sizeof Q07);
    bench_run_for(100 * MS);
    CHECK(bench_count(from, 0x07) == 0 && bench_count_kind(from, BSK_PHY_ERROR) == 1 &&
              BENCH_EV(g_bench.n - 1).kind == BSK_PHY_ERROR && BENCH_EV(g_bench.n - 1).err == E_FRAMING,
          "reply truncated after 12 bytes: PHY reports an E_FRAMING (stale frame start), no frame");
}

/* The adapter of the fake 135 to the common interface (lens_sim_135.c): the "left powered" state passes
 * `flow` and `service` as is; a layout (`grant`, the one of the standard fake) is not a datum of the 135,
 * whose flow follows the traces' mask: refused, nothing is started. */
static void t_adapter(void)
{
    static const uint8_t grant[16] = {0xFF, 0x7F};
    lens_sim_powered_t with_grant = {.flow = true, .service = true, .grant = grant};
    lens_sim_powered_t svc = {.flow = true, .service = true};
    lens_sim_t l;
    printf("the fake 135 adapter: a layout refused, the service mode passed\n");
    fresh();
    l = lens_sim_135(&L);
    CHECK(!lens_sim_start_powered(l, phy_sim_now(), &with_grant) && !L.powered, "a layout: refused, nothing started");
    CHECK(lens_sim_start_powered(l, phy_sim_now(), &svc) && L.powered && L.service && L.flow, "flow and service mode: passed");
    CHECK(lens_sim_byte_us(l) == P.byte_us && lens_sim_lens_cs_tail_us(l) == P.lens_cs_tail_us,
          "byte_us and lens_cs_tail_us: those of the model");
    CHECK(!strcmp(l.ops->name, "fake Samyang AF 135"), "name: %s", l.ops->name);
}

int main(int argc, char **argv)
{
    const char *traces;
    int gaps;
    if (argc != 2) {
        fprintf(stderr, "usage: test_lens135 <directory of the lens traces>\n");
        return 2;
    }
    traces = argv[1];
    l135_params_default(&P);
    printf("provenance: templates re-read on their lines (%s)\n", traces);
    gaps = sources135_verify(traces);
    CHECK(gaps == 0, "%d template(s) are not on their line", gaps);
    t_power_on();
    t_handshake_uart();
    t_stayed_powered();
    t_init_replies();
    t_one_reply();
    t_flow();
    t_ring_o60();
    t_flow_guard();
    t_zero_mask_forgets();
    t_other_mask();
    t_cadence();
    t_homing();
    t_focus();
    t_acks_order();
    t_06_fields();
    t_stop_deadline();
    t_iris();
    t_service();
    t_custom();
    t_switch();
    t_native();
    t_received_faults();
    t_emitted_faults();
    t_adapter();
    printf("test_lens135: %d checks, %d failure(s)\n", checks, fails);
    return fails ? 1 : 0;
}
