/* Tests of what PHY lets through, against the contract at the head of include/bsk_phy.h: the codec, the stream (rx_t,
 * fr_scan) and the presence (pres_t) of components/phy/phy_common.c, shared by the board and the simulated PHY; and
 * the simulated PHY: injected E_BUS, injected lens transmissions, lost or corrupt frame, released lines, XDETECT lock,
 * rail FAULTs (fault_t). Run by 4_Firmware/run.sh (CI job `firmware`); each check is held by a mutant.
 *
 * Only a syntactically valid frame or a named error gets through (bsk_phy.h). E_BUS, the hardware error that the
 * board's UART driver signals, is injected into the simulated PHY. D2: insertion after 300 ms of debounce, the drop
 * decided 2 ms after its first edge, which cuts rails and lines if D2 is still absent. */
#define _POSIX_C_SOURCE 200809L   /* setitimer, the duration guard */

#include <stdio.h>
#include <string.h>

#include "bench.h"
#include "frame.h"
#include "lens_sim_135.h"
#include "phy_common.h"
#include "phy_sim.h"

#define MS 1000u
#define DROP (2 * MS)   /* the 2 ms of the drop, written by hand (a mutant of D2_DROP_US turns red) */
#define T0 (1000u * MS)

static l135_t L;
static l135_params_t P;
static int checks, fails;

/* A reception that never returns (bytes re-judged endlessly) is a failure, not a crash: the duration guard reports
 * it like a check (exit 1), and mutants.sh counts it killed. */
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

/* full:12, the 135's reply to the 0x07: 43 bytes, class 2 */
static const char R07[] = "F0 2B 00 02 00 07 01 03 70 01 00 01 05 00 00 08 00 00 00 00 00 60 92 86 5E 00 00 00 "
                          "00 00 00 00 00 00 00 00 00 00 00 00 8D 02 55";

/* Recomputes the checksum of an `n`-byte frame: only the intended defect makes it wrong. */
static void resum(uint8_t *b, size_t n)
{
    uint16_t s = fr_sum(b, n);
    b[n - 3] = (uint8_t)s;
    b[n - 2] = (uint8_t)(s >> 8);
}

/* The Sony FE 24-105 G's reply to the 0x01, 41 bytes: 7_Docs/E-Mount/traces/sony.txt line 11.
 * The Sony lowers LENS_CS before the UART has delivered its last byte: 40 of 41 received at the fall (an
 * unpublished capture of the board facing the Sony: 7_Docs/E-Mount/provenance.md § What this edition publishes). */
static const char SONY01[] = "F0 29 00 02 00 01 FF 9F FF 5D EE 60 18 DE FF 0F F8 01 00 00 00 00 00 00 00 00 00 00 00 00 "
                             "00 00 00 00 00 00 00 00 71 07 55";

static size_t r07(uint8_t *b) { return fr_hex(R07, b, 64); }

static fr_scan_t scan(const uint8_t *b, size_t n)
{
    bsk_frame_t f;
    size_t len;
    return fr_scan(b, n, &f, &len);
}

/* A frame with the wire layout of the head of include/bsk_phy.h (F0, little-endian total length, class, sequence,
 * messages, checksum of bytes 1 to length - 4, 55) is accepted in each class 1 to 3; the reference frame is the
 * 135's 0x07 reply of the frozen trace full:12. */
static void t_valid(void)
{
    uint8_t b[64];
    size_t n = r07(b), len = 0;
    bsk_frame_t f;
    printf("valid frame (full:12)\n");
    CHECK(n == 43 && fr_scan(b, n, &f, &len) == FR_OK && len == 43 && f.cls == 2 && f.seq == 0 && f.len == 35 &&
              f.msg[0] == 0x07 && f.msg[34] == 0x00,
          "the 135's 0x07 reply decodes: class 2, sequence 0, 35 message bytes");
    for (uint8_t cls = 1; cls <= 3; cls++) {
        uint8_t m[] = {0x07, 0x00}, t[16];
        size_t k = fr_encode(cls, 0x3D, m, sizeof m, t);
        CHECK(fr_decode(t, k, &f) == E_OK && f.cls == cls, "class %u admitted", cls);
    }
}

/* Only a frame that meets every rule at the head of include/bsk_phy.h passes: consistent length within
 * BSK_FRAME_MAX, class 1 to 3, valid checksum, F0 and 55. fr_scan (components/phy/phy_common.h) rejects at once a
 * start that can never become such a frame (FR_BAD) and keeps one the received bytes do not yet complete
 * (FR_SHORT), so a reply split across UART blocks is not lost. */
static void t_malformed(void)
{
    uint8_t b[64], two[128], big[300];
    size_t n, len;
    bsk_frame_t f;
    printf("malformed frames: FR_BAD, or FR_SHORT for a frame start the received bytes do not complete\n");

    n = r07(b);
    CHECK(scan(b, n - 1) == FR_SHORT && fr_decode(b, n - 1, &f) == E_FRAMING, "truncated by one byte: the rest expected");
    CHECK(scan(b, 12) == FR_SHORT, "truncated after 12 bytes: the rest expected");
    CHECK(scan(b, 2) == FR_SHORT && scan(b, 1) == FR_SHORT, "F0 and fewer than 3 bytes: length unreadable, the rest expected");

    n = r07(b);
    b[1] = 0x2C;                       /* announces 44 bytes, carries 43 */
    resum(b, n);
    CHECK(scan(b, n) == FR_SHORT && fr_decode(b, n, &f) == E_FRAMING, "announced length too large: the rest expected");
    n = r07(b);
    b[1] = 0x2A;                       /* announces 42 bytes, carries 43 */
    resum(b, n);
    CHECK(fr_decode(b, n, &f) == E_FRAMING && scan(b, n) == FR_BAD, "announced length too small");
    /* beyond BSK_FRAME_MAX: 299 bytes announced, and 300 received, so that only the bound refuses */
    memset(big, 0, sizeof big);
    (void)r07(big);
    big[2] = 0x01;
    CHECK(scan(big, sizeof big) == FR_BAD && scan(big, 3) == FR_BAD,
          "length beyond BSK_FRAME_MAX: discarded, even without the rest (emount.c:355-363)");

    n = r07(b);
    b[n - 3] ^= 0x01;
    CHECK(scan(b, n) == FR_BAD, "bad checksum (low byte)");
    n = r07(b);
    b[n - 2] ^= 0x01;
    CHECK(scan(b, n) == FR_BAD, "bad checksum (high byte)");

    n = r07(b);
    b[n - 1] = 0x54;
    CHECK(scan(b, n) == FR_BAD, "55 absent");

    n = r07(b);
    b[0] = 0xF1;
    CHECK(fr_decode(b, n, &f) == E_FRAMING && scan(b, n) == FR_BAD && scan(b, 1) == FR_BAD, "F0 absent");

    {
        unsigned admitted = 0, first = 0;
        for (unsigned cls = 0; cls <= 255; cls++) {
            if (cls >= 1 && cls <= 3) continue;
            n = r07(b);
            b[3] = (uint8_t)cls;
            resum(b, n);
            if (scan(b, n) != FR_BAD && admitted++ == 0) first = cls;
        }
        CHECK(admitted == 0, "class outside 1 to 3: %u accepted, among them %u", admitted, first);
    }

    /* two frames in a row: the first passes, then what follows is examined on its own */
    n = r07(b);
    memcpy(two, b, n);
    memcpy(two + n, b, n);
    len = 0;
    CHECK(fr_scan(two, 2 * n, &f, &len) == FR_OK && len == n && scan(two + n, n) == FR_OK, "two frames in a row");
    two[n + 1] = 0x05;                 /* the second announces 5 bytes, less than the shortest (9) */
    two[n + 2] = 0x00;
    CHECK(scan(two + n, n) == FR_BAD && scan(two + n, 3) == FR_BAD, "a 5-byte header: discarded");
    two[n + 1] = 0x09;                 /* 9 bytes, the shortest allowed: a plausible start */
    CHECK(scan(two + n, 3) == FR_SHORT, "a 9-byte header, 3 received: the rest expected");
}

/* ─────────────────────────── the stream ───────────────────────────
 * The stream of the board and of the simulator (rx_t), fed here by hand: blocks of bytes as
 * the UART delivers them, judged at the stated times. */

static rx_t R;

#define STALE_US 20000u   /* the 20 ms of silence, written here by hand: RX_STALE_US is under test */

/* `n` bytes received in one block, at time t; a block that does not fit in the buffer is a failure, not an overflow. */
static void got(const uint8_t *b, size_t n, uint64_t t)
{
    CHECK(n <= RX_CAP - R.n, "the %zu-byte block fits in the buffer (%zu bytes already)", n, R.n);
    if (n > RX_CAP - R.n) return;
    memcpy(R.b + R.n, b, n);
    rx_got(&R, n, t);
}

/* The stream's next event at time `now`: its kind, or -1 if there is none. */
static int next_ev(uint64_t now, bsk_phy_event_t *e)
{
    memset(e, 0, sizeof *e);
    return rx_next(&R, now, e) ? (int)e->kind : -1;
}

static bool rejected_is(const bsk_phy_event_t *e, uint64_t t, const uint8_t *b, unsigned n)
{
    unsigned len = n < BSK_PHY_RAW_MAX ? n : BSK_PHY_RAW_MAX;
    bool ok = e->kind == BSK_PHY_ERROR && e->u.err == E_FRAMING && e->t_us == t && e->u.raw.n == n && e->u.raw.len == len &&
              !memcmp(e->u.raw.b, b, len);
    if (!ok)
        printf("  event: kind %d, t = %llu, err %d, n=%u len=%u\n", (int)e->kind, (unsigned long long)e->t_us,
               (int)e->u.err, e->u.raw.n, e->u.raw.len);
    return ok;
}

/* The receive stream (rx_t, components/phy/phy_common.h) cuts frames by their encoded length, never by LENS_CS, as
 * the Sony FE 24-105 G lowers LENS_CS before its last byte arrives; it keeps an incomplete start until the rest or
 * more than RX_STALE_US of silence, and reports discarded bytes before the next frame, after that silence, or at
 * RX_CAP bytes. */
static void t_stream(void)
{
    static uint8_t b[RX_CAP];
    uint8_t r07b[64], sony[64];
    size_t n = r07(r07b), ns = fr_hex(SONY01, sony, sizeof sony);
    bsk_phy_event_t e;
    const uint64_t t = 5000;
    printf("the stream: frames extracted by their length, bytes discarded, stale frame start\n");

    memset(&R, 0, sizeof R);
    memcpy(b, r07b, n);
    memcpy(b + n, r07b, n);
    got(b, 2 * n, t);
    CHECK(next_ev(t, &e) == BSK_PHY_FRAME && e.t_us == t && e.u.frame.msg[0] == 0x07 && e.u.frame.len == 35 &&
              next_ev(t, &e) == BSK_PHY_FRAME && e.u.frame.msg[0] == 0x07 && next_ev(t, &e) < 0 && R.n == 0,
          "two frames stuck together in one UART block: two frames, nothing else");

    b[0] = 0x00;                        /* a stray byte, then an F0 that does not open a frame (length 5) */
    memcpy(b + 1, (const uint8_t[]){0xF0, 0x05, 0x00}, 3);
    memcpy(b + 4, r07b, n);
    got(b, 4 + n, t);
    CHECK(next_ev(t, &e) == BSK_PHY_ERROR && rejected_is(&e, t, b, 4), "00 F0 05 00: four bytes discarded, reported");
    CHECK(next_ev(t, &e) == BSK_PHY_FRAME && e.u.frame.msg[0] == 0x07 && next_ev(t, &e) < 0 && R.n == 0,
          "then the frame that follows them");

    CHECK(ns == 41 && scan(sony, ns) == FR_OK, "the Sony's reply to the 0x01 (capture v1): 41 bytes, a valid frame");
    got(sony, 40, t);
    CHECK(next_ev(t, &e) < 0 && R.n == 40, "the Sony, 40 bytes of 41: nothing comes up, the rest is expected");
    CHECK(next_ev(t + STALE_US, &e) < 0 && rx_deadline(&R) == t + STALE_US + 1,
          "20 ms without the rest: still expected (more than 20 ms, link.c:260)");
    got(sony + 40, 1, t + STALE_US);
    CHECK(next_ev(t + STALE_US, &e) == BSK_PHY_FRAME && e.u.frame.msg[0] == 0x01 && e.u.frame.len == 33 &&
              next_ev(t + STALE_US, &e) < 0 && R.n == 0,
          "the 55 received: the reply to the 0x01 comes up whole (33 message bytes)");

    got(sony, 40, t);
    CHECK(next_ev(t + STALE_US + 1, &e) == BSK_PHY_ERROR && rejected_is(&e, t + STALE_US + 1, sony, 40),
          "a frame start without the rest for more than 20 ms: discarded, its 40 bytes reported");
    CHECK(next_ev(t + STALE_US + 1, &e) < 0 && R.n == 0 && rx_deadline(&R) == UINT64_MAX, "then nothing more");

    memcpy(b, (const uint8_t[]){0xF0, 0xFF, 0x00}, 3);   /* a plausible start, 255 bytes announced, then a frame */
    memcpy(b + 3, r07b, n);
    got(b, 3 + n, t);
    CHECK(next_ev(t + STALE_US, &e) < 0 && R.n == 3 + n,
          "F0 FF 00 then a frame: the plausible start waits for its rest, the frame behind it too (emount.c:364-367)");
    CHECK(next_ev(t + STALE_US + 1, &e) == BSK_PHY_ERROR && rejected_is(&e, t + STALE_US + 1, b, 3) &&
              next_ev(t + STALE_US + 1, &e) == BSK_PHY_FRAME && e.u.frame.msg[0] == 0x07 && next_ev(t + STALE_US + 1, &e) < 0,
          "… until more than 20 ms: F0 FF 00 discarded, then the frame");

    got((const uint8_t[]){0x01, 0x02, 0x03}, 3, t);
    CHECK(next_ev(t + 100, &e) < 0 && R.n == 0 && R.junk.n == 3,
          "three bytes without F0: discarded, out of the buffer as soon as judged, reported only with the next frame");
    got(r07b, n, t + 100);
    CHECK(next_ev(t + 100, &e) == BSK_PHY_ERROR && rejected_is(&e, t + 100, (const uint8_t[]){0x01, 0x02, 0x03}, 3) &&
              next_ev(t + 100, &e) == BSK_PHY_FRAME && next_ev(t + 100, &e) < 0,
          "… which follows them: the three bytes, then the frame");
    got((const uint8_t[]){0x01, 0x02, 0x03}, 3, t);
    CHECK(next_ev(t + STALE_US + 1, &e) == BSK_PHY_ERROR && rejected_is(&e, t + STALE_US + 1, (const uint8_t[]){0x01, 0x02, 0x03}, 3),
          "… or when the stream has been silent for more than 20 ms");

    for (size_t i = 0; i < sizeof b; i++) b[i] = (uint8_t)(i * 7);
    got(b, 100, t);
    CHECK(next_ev(t, &e) < 0 && R.n == 0, "100 bytes without a frame: discarded, out of the buffer, waiting to be reported");
    got(b + 100, sizeof b - 100, t);
    CHECK(next_ev(t, &e) == BSK_PHY_ERROR && rejected_is(&e, t, b, RX_CAP) && R.n == 0,
          "4096 bytes discarded: reported without waiting, 4096 bytes (the first 256 retained)");
}

/* Noise goes to the void (a design decision): a discarded byte leaves the buffer as soon as it is judged, never
 * re-judged; the buffer keeps only a frame start awaiting the rest. 4100 bytes of noise received
 * one by one and judged at each byte, like the simulated PHY: the only F0 (i = 144, 144 × 7 = 1008 = 0x3F0) waits for
 * two bytes, then its length F7 FE (65271) discards it; the buffer never holds more than two bytes; one E_FRAMING at
 * the 4096th byte, of 4096 bytes; the last 4 reported after 20 ms of silence. */
static void t_stream_void(void)
{
    static uint8_t b[4100];
    bsk_phy_event_t e;
    size_t most = 0, errs = 0, at = 0;
    const uint64_t t = 5000;
    bool first = false;
    printf("the stream: noise into the void, judged once, reported per 4096\n");
    memset(&R, 0, sizeof R);
    for (size_t i = 0; i < sizeof b; i++) b[i] = (uint8_t)(i * 7);
    for (size_t i = 0; i < sizeof b; i++) {
        got(b + i, 1, t);
        while (next_ev(t, &e) >= 0) {
            errs++;
            at = i;
            first = rejected_is(&e, t, b, 4096);
        }
        if (R.n > most) most = R.n;
    }
    CHECK(most == 2, "the buffer keeps two bytes at most, the F0 and its incomplete length (%zu)", most);
    CHECK(errs == 1 && at == 4095 && first, "one E_FRAMING, at the 4096th byte, of 4096 bytes (%zu, at %zu)", errs, at + 1);
    CHECK(R.n == 0 && R.junk.n == 4 && next_ev(t + STALE_US + 1, &e) == BSK_PHY_ERROR &&
              rejected_is(&e, t + STALE_US + 1, b + 4096, 4),
          "the last 4, discarded, reported when the stream has been silent for more than 20 ms");

    /* the same noise read in blocks, like the board's UART: 4000 bytes, then 100; one E_FRAMING of 4096, no more, the
     * next 4 pending */
    got(b, 4000, t);
    CHECK(next_ev(t, &e) < 0 && R.junk.n == 4000, "4000 bytes: discarded, waiting");
    got(b + 4000, 100, t);
    CHECK(next_ev(t, &e) == BSK_PHY_ERROR && rejected_is(&e, t, b, 4096) && next_ev(t, &e) < 0 && R.n == 0 && R.junk.n == 4,
          "100 more: an E_FRAMING of exactly 4096 bytes, the next 4 waiting");
    memset(&R, 0, sizeof R);

    /* the E_BUS empties the reception (rx_flush): the discarded bytes still waiting for their E_FRAMING, then the
     * pending frame start (F0 2B 00 02 00, 43 bytes announced), in the order received; nothing is reported twice */
    {
        static const uint8_t in[] = {0x01, 0x02, 0x03, 0xF0, 0x2B, 0x00, 0x02, 0x00};
        bsk_phy_raw_t raw;
        got(in, sizeof in, t);
        CHECK(next_ev(t, &e) < 0 && R.n == 5 && R.junk.n == 3, "01 02 03 discarded, F0 2B 00 02 00 waiting");
        rx_flush(&R, &raw);
        CHECK(raw.n == 8 && raw.len == 8 && !memcmp(raw.b, in, sizeof in) && R.n == 0 && R.junk.n == 0 &&
                  rx_deadline(&R) == UINT64_MAX,
              "rx_flush: the 8 bytes, the discarded ones then the frame start; the reception empty");
        CHECK(next_ev(t + STALE_US + 1, &e) < 0, "more than 20 ms later: no E_FRAMING, nothing is reported twice");
    }
}

/* ─────────────────────────── injected E_BUS ─────────────────────────── */

static const uint8_t Q07[] = {0x07, 0x00};  /* full:11 */

/* Power-on and handshake by the board (protocol.md § 2), like test_lens135. */
static void power_and_handshake(void)
{
    l135_init(&L, &P);
    bench_init(lens_sim_135(&L), T0);
    phy_sim_mounted();
    (void)bsk_phy_lines(true);         /* released, BODY_CS and the transmission do not reach the lens */
    l135_power(&L, phy_sim_now(), true);
    bench_run_for(30 * MS);
    bsk_phy_body_cs(true);
    bench_run_for(3 * MS);
    bsk_phy_body_cs(false);
    bench_run_for(3 * MS);
}

/* Requests the 0x07 and advances until the lens raises LENS_CS to reply (50 ms at most). */
static bool until_reply_starts(void)
{
    size_t from = g_bench.n;
    bench_send(2, Q07, sizeof Q07);
    for (int i = 0; i < 500; i++) {
        bench_run_for(100);
        for (size_t k = from; k < g_bench.n; k++)
            if (BENCH_EV(k).kind == BSK_PHY_LENS_CS && BENCH_EV(k).level) return true;
    }
    return false;
}

/* The record of the last error (bsk_phy_raw_t): its fields, and its `len` bytes, from `want` (NULL:
 * not judged). */
static bool raw_is(unsigned n, unsigned len, const uint8_t *want)
{
    const bsk_phy_raw_t *r = &g_bench.raw;
    bool ok = r->n == n && r->len == len && (!want || !memcmp(r->b, want, len));
    if (!ok) printf("  retained: n=%u len=%u\n", r->n, r->len);
    return ok;
}

/* A UART E_BUS empties the receive stream and carries, once, the bytes it held, discarded ones first; on transmit,
 * E_BUS means nothing left, and E_BUS_WRITTEN that the frame may have left and been answered (include/bsk_phy.h,
 * bsk_phy_raw_t and bsk_phy_send; rx_flush, components/phy/phy_common.h). The next reception or transmission is
 * whole. */
static void t_bus_error(void)
{
    size_t from;
    uint64_t t;
    bsk_frame_t f = {.cls = 2, .seq = 0x3D, .len = sizeof Q07};
    printf("E_BUS injected into the simulated PHY\n");

    power_and_handshake();
    from = g_bench.n;
    CHECK(until_reply_starts(), "control: the 135 replies to the 0x07");
    bench_run_for(100);                /* a few bytes of the reply already received */
    t = phy_sim_now();
    phy_sim_bus_error();
    {
        size_t k = g_bench.n;
        uint8_t r[64];
        size_t nr = r07(r);
        uint64_t tc = 0;
        unsigned got;
        for (size_t i = from; i < k; i++)
            if (BENCH_EV(i).kind == BSK_PHY_LENS_CS && BENCH_EV(i).level) tc = BENCH_EV(i).t;
        got = tc ? (unsigned)((t - tc) / 13) : 0;  /* the fake 135: one byte every 13 µs after LENS_CS rises */
        bench_run_for(1);
        CHECK(g_bench.n == k + 1 && BENCH_EV(k).kind == BSK_PHY_ERROR && BENCH_EV(k).err == E_BUS && BENCH_EV(k).t == t &&
                  got >= 1 && got < nr && raw_is(got, got, r),
              "the error reported is E_BUS, at the instant of the injection, and carries the %u bytes of the reply received before it, "
              "those of the stream it empties", got);
    }
    bench_run_for(50 * MS);
    CHECK(bench_count_kind(from, BSK_PHY_ERROR) == 2 && bench_count(from, 0x07) == 0 &&
              BENCH_EV(g_bench.n - 1).kind == BSK_PHY_ERROR && BENCH_EV(g_bench.n - 1).err == E_FRAMING,
          "E_BUS during the reply: the buffer emptied, the rest of the reply discarded (E_FRAMING), no frame");
    from = g_bench.n;
    bench_send(2, Q07, sizeof Q07);
    bench_run_for(50 * MS);
    CHECK(bench_count(from, 0x07) == 1 && bench_count_kind(from, BSK_PHY_ERROR) == 0,
          "the next reply, after LENS_CS rises, comes up whole");
    from = g_bench.n;
    phy_sim_bus_error();
    bench_run_for(1);
    CHECK(g_bench.n == from + 1 && BENCH_EV(from).kind == BSK_PHY_ERROR && BENCH_EV(from).err == E_BUS && raw_is(0, 0, NULL),
          "the stream empty: the E_BUS carries no byte");

    /* discarded bytes waiting for their E_FRAMING (01 02 03, the stream not yet silent for 20 ms), then a frame start
     * awaiting the rest (F0 2B 00 02 00: 43 bytes announced): the E_BUS carries the 8, in the order received; no
     * E_FRAMING afterwards, no byte reported twice */
    {
        static const uint8_t in[] = {0x01, 0x02, 0x03, 0xF0, 0x2B, 0x00, 0x02, 0x00};
        size_t from0 = g_bench.n;
        phy_sim_lens_raw(in, sizeof in);
        bench_run_for(1 * MS);
        from = g_bench.n;
        CHECK(bench_count_kind(from0, BSK_PHY_ERROR) == 0, "the 8 bytes received: nothing reported yet");
        phy_sim_bus_error();
        bench_run_for(50 * MS);
        CHECK(bench_count_kind(from, BSK_PHY_ERROR) == 1 && BENCH_EV(from).kind == BSK_PHY_ERROR && BENCH_EV(from).err == E_BUS &&
                  raw_is(8, 8, in),
              "E_BUS: the 3 discarded bytes then the frame start, 8 bytes, and no E_FRAMING afterwards");
    }

    power_and_handshake();
    from = g_bench.n;
    phy_sim_send_bus_error();
    f.msg[0] = Q07[0];
    f.msg[1] = Q07[1];
    CHECK(bsk_phy_send(&f) == E_BUS, "transmission: E_BUS injected, returned to the caller");
    bench_run_for(50 * MS);
    CHECK(g_bench.n == from, "transmission in E_BUS: nothing went out, the lens does not reply");
    CHECK(bsk_phy_send(&f) == E_OK, "the next transmission passes");
    bench_run_for(50 * MS);
    CHECK(bench_count(from, 0x07) == 1, "the next transmission gets its reply");

    /* the transmission written, the end of its sending not seen (components/phy/phy.c): armed for type 0x40, a 0x07
     * passes, E_OK; armed for 0x07, the 0x07 goes out, the lens replies, and E_BUS_WRITTEN is returned; once */
    from = g_bench.n;
    phy_sim_send_bus_written(0x40);
    CHECK(bsk_phy_send(&f) == E_OK, "written transmission armed for 0x40: a 0x07 passes, E_OK");
    bench_run_for(50 * MS);
    phy_sim_send_bus_written(0x07);
    CHECK(bsk_phy_send(&f) == E_BUS_WRITTEN, "written transmission armed for 0x07: E_BUS_WRITTEN returned to the caller");
    bench_run_for(50 * MS);
    CHECK(bench_count(from, 0x07) == 2, "both 0x07 went out, the lens replied to each");
    CHECK(bsk_phy_send(&f) == E_OK, "the next transmission: E_OK");
    bench_run_for(50 * MS);
    CHECK(bench_count(from, 0x07) == 3, "the next transmission gets its reply");
}

/* ─────────────────────────── released lines ─────────────────────────── */

/* On the board, lines released, the BODY_CS output is cut and TXD is not routed to the UART (bsk_phy.h,
 * bsk_phy_lines): neither BODY_CS nor a transmission reaches the lens. The 135 raises LENS_CS only after BODY_CS high
 * for more than 1 ms (protocol.md § 2) and replies to the 0x07 (full:12). */
static void t_lines_rest(void)
{
    bsk_frame_t f = {.cls = 2, .seq = 0x3D, .len = sizeof Q07};
    size_t from;
    printf("lines released: BODY_CS and the transmission do not reach the fake lens\n");
    f.msg[0] = Q07[0];
    f.msg[1] = Q07[1];
    l135_init(&L, &P);
    bench_init(lens_sim_135(&L), T0);
    phy_sim_mounted();
    l135_power(&L, phy_sim_now(), true);
    bench_run_for(30 * MS);
    from = g_bench.n;
    bsk_phy_body_cs(true);
    bench_run_for(3 * MS);
    CHECK(bench_count_kind(from, BSK_PHY_LENS_CS) == 0 && phy_sim_wires()->body_cs == PHY_SIM_REST,
          "lines released, BODY_CS commanded high 3 ms: nothing is driven, LENS_CS does not rise");
    bsk_phy_body_cs(false);
    CHECK(bsk_phy_lines(true), "the lines driven");
    from = g_bench.n;
    bsk_phy_body_cs(true);
    bench_run_for(3 * MS);
    CHECK(bench_count_kind(from, BSK_PHY_LENS_CS) == 1 && BENCH_EV(g_bench.n - 1).level,
          "control, lines driven: BODY_CS high 3 ms, LENS_CS raised");
    bsk_phy_body_cs(false);
    bench_run_for(3 * MS);
    CHECK(bsk_phy_lines(false), "the handshake done, the lines released");
    from = g_bench.n;
    CHECK(bsk_phy_send(&f) == E_OK, "the 0x07 sent with lines released: E_OK, the board does not know nothing goes out");
    bench_run_for(50 * MS);
    CHECK(g_bench.n == from, "nothing reaches the 135: neither LENS_CS raised, nor reply");
    CHECK(bsk_phy_lines(true) && bsk_phy_send(&f) == E_OK, "the lines driven again, the same 0x07");
    bench_run_for(50 * MS);
    CHECK(bench_count(from, 0x07) == 1, "the 0x07 is served (full:12)");
}

/* ─────────────────────────── a lost or corrupt frame ─────────────────────────── */

static phy_sim_fate_t fate_07;          /* what happens to the 0x07 frames in the `fate_to_lens` direction */
static bool fate_to_lens;
static unsigned fate_asked;             /* 0x07 frames presented to the hook in that direction */

static phy_sim_fate_t fault_07(bool to_lens, const bsk_frame_t *f)
{
    if (to_lens != fate_to_lens || f->msg[0] != 0x07) return PHY_SIM_PASS;
    fate_asked++;
    return fate_07;
}

/* The 0x07 requested, 50 ms played: the time of the returned reply (0 without one) and the reply, in `r`. */
static uint64_t ask_07(bsk_frame_t *r, size_t *from)
{
    *from = g_bench.n;
    bench_send(2, Q07, sizeof Q07);
    bench_run_for(50 * MS);
    for (size_t k = *from; k < g_bench.n; k++)
        if (BENCH_EV(k).kind == BSK_PHY_FRAME && BENCH_EV(k).frame.msg[0] == 0x07) {
            *r = BENCH_EV(k).frame;
            return BENCH_EV(k).t;
        }
    return 0;
}

/* A frame lost or corrupted on the wire reaches the layer above only as the board's reception shows it: lost toward
 * the lens, bsk_phy_send still returns E_OK and no reply comes; a lost reply leaves only its LENS_CS edges; a
 * corrupt reply comes up as an E_FRAMING carrying its bytes, never as a frame (phy_sim_fault, sim/phy_sim.h). */
static void t_fault(void)
{
    /* r is re-encoded below whatever the control found: empty, not undefined, when the reply never came up. */
    bsk_frame_t r = {0}, r2;
    size_t from;
    uint64_t t;
    uint8_t b[BSK_FRAME_MAX];
    size_t n;
    printf("a frame lost on the wire, or received wrong (phy_sim_fault)\n");

    power_and_handshake();
    t = ask_07(&r, &from);
    CHECK(t > 0 && bench_count_kind(from, BSK_PHY_ERROR) == 0, "control, without hook: the reply to the 0x07 comes up");

    power_and_handshake();                  /* to the lens: lost, the board knows nothing of it */
    phy_sim_fault(fault_07);
    fate_to_lens = true;
    fate_07 = PHY_SIM_LOSE;
    fate_asked = 0;
    {
        bsk_frame_t f = {.cls = 2, .seq = 0, .len = sizeof Q07};
        memcpy(f.msg, Q07, sizeof Q07);
        from = g_bench.n;
        CHECK(bsk_phy_send(&f) == E_OK, "toward the lens, lost: bsk_phy_send returns E_OK");
        bench_run_for(50 * MS);
        CHECK(fate_asked == 1 && g_bench.n == from, "… nothing reaches the lens: neither LENS_CS, nor reply, nor error");
    }
    fate_07 = PHY_SIM_GARBLE;
    bench_run_for(50 * MS);
    from = g_bench.n;
    bench_send(2, Q07, sizeof Q07);
    bench_run_for(50 * MS);
    CHECK(fate_asked == 2 && bench_count(from, 0x07) == 0 && bench_count_kind(from, BSK_PHY_ERROR) == 0,
          "toward the lens, wrong: taken as lost");
    fate_07 = PHY_SIM_PASS;
    CHECK(ask_07(&r2, &from) > 0 && fate_asked == 3, "toward the lens: the next one passes, and gets its reply");

    power_and_handshake();                  /* from the lens: lost, nothing comes up */
    phy_sim_fault(fault_07);
    fate_to_lens = false;
    fate_07 = PHY_SIM_LOSE;
    fate_asked = 0;
    CHECK(ask_07(&r2, &from) == 0 && fate_asked == 1 && bench_count_kind(from, BSK_PHY_ERROR) == 0 &&
              bench_count_kind(from, BSK_PHY_LENS_CS) == 2,
          "from the lens, lost: neither frame nor error, the lens did send (LENS_CS raised then lowered again)");

    power_and_handshake();                  /* from the lens: corrupt, an E_FRAMING in its place, its bytes */
    phy_sim_fault(fault_07);
    fate_07 = PHY_SIM_GARBLE;
    fate_asked = 0;
    CHECK(ask_07(&r2, &from) == 0 && fate_asked == 1, "from the lens, wrong: the frame does not come up");
    n = fr_encode(r.cls, r.seq, r.msg, r.len, b);
    {
        size_t k;
        for (k = from; k < g_bench.n && BENCH_EV(k).kind != BSK_PHY_ERROR; k++) {}
        CHECK(bench_count_kind(from, BSK_PHY_ERROR) == 1 && k < g_bench.n && BENCH_EV(k).err == E_FRAMING &&
                  BENCH_EV(k).t == t && raw_is((unsigned)n, (unsigned)n, b),
              "… an E_FRAMING in its place, at the instant it would have come up (%llu µs), carrying its %zu bytes",
              (unsigned long long)t, n);
    }
    phy_sim_fault(NULL);
    CHECK(ask_07(&r2, &from) > 0, "without hook: the next reply comes up");
}

/* ─────────────────────────── injected transmissions ─────────────────────────── */

/* An expected event: `v` is the frame type (FRAME), the error (ERROR) or the level (LENS_CS). */
typedef struct { bsk_phy_event_kind_t kind; uint64_t t; unsigned v; } want_t;

/* The events recorded since `from` are exactly `w`, in order, at the stated times. */
static bool events_are(size_t from, const want_t *w, size_t n, const char *what)
{
    bool ok = g_bench.n - from == n;
    for (size_t i = 0; ok && i < n; i++) {
        const bench_ev_t *e = &BENCH_EV(from + i);
        unsigned v = e->kind == BSK_PHY_FRAME ? e->frame.msg[0] : e->kind == BSK_PHY_ERROR ? (unsigned)e->err : e->level;
        ok = e->kind == w[i].kind && e->t == w[i].t && v == w[i].v;
    }
    if (!ok) {
        printf("  %s: %zu event(s) noted, %zu expected\n", what, g_bench.n - from, n);
        for (size_t i = from; i < g_bench.n; i++)
            printf("    kind %d, t = %llu, err %d, level %d\n", (int)BENCH_EV(i).kind, (unsigned long long)BENCH_EV(i).t,
                   (int)BENCH_EV(i).err, (int)BENCH_EV(i).level);
    }
    return ok;
}

/* A lens transmission, injected at the current time (the fake 135 unpowered); returns that time. */
static uint64_t emit(const uint8_t *b, size_t n)
{
    uint64_t t = phy_sim_now();
    phy_sim_lens_raw(b, n);
    bench_run_for(100 * MS);
    return t;
}

/* Whatever the lens transmits, the reception (rx_t, components/phy/phy_common.h) returns only valid frames, at their
 * last byte, and E_FRAMING reports of what it discards, the first BSK_PHY_RAW_MAX bytes kept: a frame longer than
 * BSK_FRAME_MAX, RX_CAP bytes without a frame, bytes followed by more than RX_STALE_US of silence. LENS_CS delimits
 * nothing: the Sony's final 55, received after LENS_CS falls, still completes its frame (include/bsk_phy.h). */
static void t_lens_emission(void)
{
    static uint8_t b[4100];
    size_t from, n;
    uint64_t t;
    printf("lens transmissions injected: discarded bytes, frame too long, 4096 discarded, the Sony's 55 after LENS_CS\n");
    l135_init(&L, &P);
    bench_init(lens_sim_135(&L), T0);
    phy_sim_mounted();                       /* without it, the XDETECT lock refuses the lines */
    CHECK(bsk_phy_lines(true), "the lines driven: the reception open (released, nothing comes up: t_rx_window)");

    /* the reply to the 0x07 (full:12), then 5 bytes without F0: 48 bytes, one every 13 µs, LENS_CS fallen
     * 200 µs after the last (byte_us and lens_cs_tail_us of the fake 135); the 5 bytes reported once the stream
     * has been silent for more than 20 ms (STALE_US) */
    n = r07(b);
    memcpy(b + n, (const uint8_t[]){0x01, 0x02, 0x03, 0x04, 0x05}, 5);
    from = g_bench.n;
    t = emit(b, n + 5);
    {
        const want_t w[] = {{BSK_PHY_LENS_CS, t, 1},
                            {BSK_PHY_FRAME, t + 43 * 13, 0x07},
                            {BSK_PHY_LENS_CS, t + 48 * 13 + 200, 0},
                            {BSK_PHY_ERROR, t + 48 * 13 + STALE_US + 1, E_FRAMING}};
        CHECK(events_are(from, w, 4, "frame then invalid bytes"),
              "valid frame then 5 invalid bytes: LENS_CS raised, the frame at its last byte, LENS_CS dropped, "
              "E_FRAMING 20 ms after the last byte");
    }
    CHECK(raw_is(5, 5, (const uint8_t[]){0x01, 0x02, 0x03, 0x04, 0x05}), "E_FRAMING: the 5 discarded bytes");

    /* F0, length 300 (2C 01): more than BSK_FRAME_MAX, in 300 bytes */
    for (size_t i = 0; i < 300; i++) b[i] = (uint8_t)i;
    memcpy(b, (const uint8_t[]){0xF0, 0x2C, 0x01, 0x02, 0x00}, 5);
    from = g_bench.n;
    t = emit(b, 300);
    {
        const want_t w[] = {{BSK_PHY_LENS_CS, t, 1}, {BSK_PHY_LENS_CS, t + 300 * 13 + 200, 0},
                            {BSK_PHY_ERROR, t + 300 * 13 + STALE_US + 1, E_FRAMING}};
        CHECK(events_are(from, w, 3, "frame too long"), "300-byte frame: discarded, E_FRAMING 20 ms later, nothing else");
    }
    CHECK(raw_is(300, 256, b), "frame too long: 300 bytes discarded, the first 256 retained (44 omitted)");

    /* 4100 bytes without a frame: discarded, reported at the 4096th (4096 bytes discarded); the last 4 20 ms later */
    for (size_t i = 0; i < sizeof b; i++) b[i] = (uint8_t)(i * 7);
    from = g_bench.n;
    t = emit(b, sizeof b);
    {
        const want_t w[] = {{BSK_PHY_LENS_CS, t, 1}, {BSK_PHY_ERROR, t + 4096 * 13, E_FRAMING},
                            {BSK_PHY_LENS_CS, t + 4100 * 13 + 200, 0}, {BSK_PHY_ERROR, t + 4100 * 13 + STALE_US + 1, E_FRAMING}};
        CHECK(events_are(from, w, 4, "4096 discarded"),
              "4100 bytes: E_FRAMING at the 4096th (4096 bytes discarded), then the last 4 20 ms later");
    }
    CHECK(raw_is(4, 4, b + 4096), "the last 4 bytes");

    n = r07(b);
    from = g_bench.n;
    t = emit(b, n);
    {
        const want_t w[] = {{BSK_PHY_LENS_CS, t, 1}, {BSK_PHY_FRAME, t + 43 * 13, 0x07}, {BSK_PHY_LENS_CS, t + 43 * 13 + 200, 0}};
        CHECK(events_are(from, w, 3, "after the 4096 discarded"), "the next transmission comes up whole");
    }

    /* The Sony: LENS_CS fallen with its 40th byte, the final 55 after it */
    n = fr_hex(SONY01, b, 64);
    from = g_bench.n;
    t = phy_sim_now();
    phy_sim_lens_raw_late(b, n, 1);
    bench_run_for(100 * MS);
    {
        const want_t w[] = {{BSK_PHY_LENS_CS, t, 1}, {BSK_PHY_LENS_CS, t + 40 * 13, 0}, {BSK_PHY_FRAME, t + 41 * 13, 0x01}};
        CHECK(events_are(from, w, 3, "the Sony"),
              "the Sony's reply to the 0x01, its 55 received after LENS_CS drops: the frame comes up whole, at its 55");
        CHECK(g_bench.n - from == 3 && BENCH_EV(from + 2).frame.len == 33 && BENCH_EV(from + 2).frame.msg[32] == 0x00,
              "its 33 message bytes");
    }
}

/* ─────────────────────────── the listening window ─────────────────────────── */

/* Reception is open only with lines driven (bsk_phy.h, bsk_phy_lines): outside them, a received byte is lost and a
 * UART driver error is not reported; LENS_CS stays published. What the reception holds when the lines are released,
 * or when the D2 drop cuts them, is never returned, nor taken into a frame of the next window. The expected times:
 * one byte every 13 µs, LENS_CS fallen 200 µs after the last (byte_us and lens_cs_tail_us of the fake 135,
 * unpowered). */
static void t_rx_window(void)
{
    static const uint8_t junk[] = {0x01, 0x02, 0x03};
    uint8_t b[64], c[16];
    size_t n = r07(b), from;
    uint64_t t, t2;
    long k;
    printf("listening window: the reception open with lines driven only, emptied when they are released\n");
    l135_init(&L, &P);
    bench_init(lens_sim_135(&L), T0);
    phy_sim_mounted();

    from = g_bench.n;
    t = emit(b, n);
    phy_sim_bus_error();
    bench_run_for(100 * MS);
    {
        const want_t w[] = {{BSK_PHY_LENS_CS, t, 1}, {BSK_PHY_LENS_CS, t + 43 * 13 + 200, 0}};
        CHECK(events_are(from, w, 2, "lines idle"),
              "lines idle: the reply to the 0x07 lost, the E_BUS not reported, LENS_CS published");
    }

    /* the first 8 bytes of a frame with lines idle, its last 35 with lines driven: no frame made of both;
     * the 35 discarded, then the same frame whole, read alone and correct */
    from = g_bench.n;
    t = phy_sim_now();
    phy_sim_lens_raw(b, 8);
    bench_run_for(1 * MS);
    CHECK(bsk_phy_lines(true), "the lines driven, 8 bytes received before");
    t2 = phy_sim_now();
    phy_sim_lens_raw(b + 8, n - 8);
    phy_sim_lens_raw(b, n);
    bench_run_for(100 * MS);
    {
        uint64_t t3 = t2 + 35 * 13 + 200;
        const want_t w[] = {{BSK_PHY_LENS_CS, t, 1},       {BSK_PHY_LENS_CS, t + 8 * 13 + 200, 0},
                            {BSK_PHY_LENS_CS, t2, 1},      {BSK_PHY_LENS_CS, t2 + 35 * 13 + 200, 0},
                            {BSK_PHY_LENS_CS, t3, 1},      {BSK_PHY_ERROR, t3 + 43 * 13, E_FRAMING},
                            {BSK_PHY_FRAME, t3 + 43 * 13, 0x07}, {BSK_PHY_LENS_CS, t3 + 43 * 13 + 200, 0}};
        CHECK(events_are(from, w, 8, "the start before, the rest after"),
              "8 bytes before the lines driven, 35 after, the whole frame: the 35 discarded, then the whole frame, "
              "at its last byte");
    }
    CHECK(raw_is(35, 35, b + 8), "the E_FRAMING: the 35 bytes received with lines driven, none from before");
    k = (long)g_bench.n - 2;
    CHECK(bench_count_kind(from, BSK_PHY_FRAME) == 1 && BENCH_EV(k).kind == BSK_PHY_FRAME && BENCH_EV(k).frame.len == 35 &&
              !memcmp(BENCH_EV(k).frame.msg, b + 5, 35),
          "a single frame, the reply to the 0x07 as sent");

    /* released, what the reception held (3 discarded bytes not yet reported, a frame start) is not returned */
    memcpy(c, junk, sizeof junk);
    memcpy(c + sizeof junk, b, 8);
    phy_sim_lens_raw(c, sizeof junk + 8);
    bench_run_for(1 * MS);
    from = g_bench.n;
    CHECK(bsk_phy_lines(false), "the lines released, 3 bytes discarded and a frame start pending");
    bench_run_for(100 * MS);
    CHECK(g_bench.n == from, "100 ms later: nothing is returned (%zu event(s))", g_bench.n - from);

    /* likewise at the cut of the D2 drop */
    CHECK(bsk_phy_lines(true), "the lines driven again");
    phy_sim_lens_raw(c, sizeof junk + 8);
    bench_run_for(1 * MS);
    from = g_bench.n;
    t = phy_sim_now() + DROP;
    phy_sim_d2(false);
    bench_run_for(100 * MS);
    CHECK(g_bench.n == from + 1 && BENCH_EV(from).kind == BSK_PHY_PRESENCE && !BENCH_EV(from).level && BENCH_EV(from).t == t,
          "D2 dropped, the same wait: the absence alone, nothing from the reception (%zu event(s))", g_bench.n - from);
}

/* ─────────────────────────── D2 and the lock ─────────────────────────── */

/* The BSK_PHY_PRESENCE events recorded since `from`: their count, and the last one. */
static size_t presence(size_t from, long *last)
{
    size_t n = 0;
    *last = -1;
    for (size_t k = from; k < g_bench.n; k++)
        if (BENCH_EV(k).kind == BSK_PHY_PRESENCE) { n++; *last = (long)k; }
    return n;
}

/* The BSK_PHY_BOUNCE events recorded since `from`: their count, and the last one. */
static size_t bounces(size_t from, long *last)
{
    size_t n = 0;
    *last = -1;
    for (size_t k = from; k < g_bench.n; k++)
        if (BENCH_EV(k).kind == BSK_PHY_BOUNCE) { n++; *last = (long)k; }
    return n;
}

static bool all_rest(void)
{
    const phy_sim_wires_t *w = phy_sim_wires();
    return !w->rail[BSK_RAIL_LOGIC] && !w->rail[BSK_RAIL_MOTOR] && w->txd == PHY_SIM_REST && w->body_cs == PHY_SIM_REST &&
           w->vd == PHY_SIM_REST;
}

/* Everything on, as SESSION does it: both rails, the VD, the lines. true: each command accepted. */
static bool power_up(void)
{
    bool ok = bsk_phy_rail(BSK_RAIL_LOGIC, true);
    ok = bsk_phy_rail(BSK_RAIL_MOTOR, true) && ok;
    ok = bsk_phy_vd(60) && ok;
    return bsk_phy_lines(true) && ok;
}

/* Each command that turns on refused, and nothing changed. */
static void refused_all(const char *when)
{
    CHECK(!bsk_phy_rail(BSK_RAIL_LOGIC, true) && all_rest(), "%s: bsk_phy_rail(logic, on) refused, nothing switched on", when);
    CHECK(!bsk_phy_rail(BSK_RAIL_MOTOR, true) && all_rest(), "%s: bsk_phy_rail(motor, on) refused, nothing switched on", when);
    CHECK(!bsk_phy_lines(true) && all_rest(), "%s: bsk_phy_lines(true) refused, lines at rest", when);
    CHECK(!bsk_phy_vd(60) && all_rest(), "%s: bsk_phy_vd(60) refused, VD at rest", when);
    CHECK(bsk_phy_rail(BSK_RAIL_LOGIC, false) && bsk_phy_rail(BSK_RAIL_MOTOR, false) && bsk_phy_lines(false) && bsk_phy_vd(0),
          "%s: cut, release, stop go through", when);
}

/* The lens inserted and confirmed, presence read; everything on. */
static void inserted(void)
{
    l135_init(&L, &P);
    bench_init(lens_sim_135(&L), T0);
    phy_sim_d2(true);
    bench_run_for(300 * MS);
    CHECK(power_up(), "insertion confirmed: rails, VD and lines accepted");
}

/* XDETECT (D2) is the last contact made: while the lens slides in, the other contacts touch the neighbouring pads.
 * The lock therefore refuses rails, driven lines and VD until D2 has held 300 ms with no edge, the wait restarting
 * at each bounce (7_Docs/E-Mount/protocol.md § 1.5; head of include/bsk_phy.h; D2_DEBOUNCE_US in
 * components/phy/phy_common.h). */
static void t_presence(void)
{
    size_t from;
    long last;
    uint64_t t;
    printf("D2: insertion after 300 ms of debounce (v1, control.c:256); before, the lock refuses everything\n");
    l135_init(&L, &P);
    bench_init(lens_sim_135(&L), T0);
    bench_run_for(1000 * MS);
    CHECK(presence(0, &last) == 0, "D2 absent since boot: nothing is reported");
    refused_all("absent since boot");

    t = phy_sim_now();
    phy_sim_d2(true);
    bench_run(t + 300 * MS - 1);
    CHECK(presence(0, &last) == 0, "present for 300 ms minus 1 µs: nothing yet");
    refused_all("present for 300 ms minus 1 µs");
    bench_run_for(1000 * MS);
    CHECK(presence(0, &last) == 1 && BENCH_EV(last).level && BENCH_EV(last).t == t + 300 * MS,
          "present held 300 ms: a presence, at 300 ms");
    CHECK(power_up() && !all_rest(), "insertion confirmed: the lock is lifted, everything switches on");

    l135_init(&L, &P);
    bench_init(lens_sim_135(&L), T0);
    phy_sim_d2(true);
    bench_run_for(100 * MS);
    phy_sim_d2(false);
    bench_run_for(50 * MS);
    t = phy_sim_now();
    phy_sim_d2(true);
    bench_run(t + 300 * MS - 1);
    CHECK(presence(0, &last) == 0, "bouncing plug-in: nothing, 300 ms minus 1 µs after the last bounce");
    refused_all("bouncing plug-in, 300 ms minus 1 µs after the last bounce");
    bench_run_for(1000 * MS);
    CHECK(presence(0, &last) == 1 && BENCH_EV(last).level && BENCH_EV(last).t == t + 300 * MS,
          "bouncing plug-in: a presence, 300 ms after the last bounce, no absence");

    from = g_bench.n;
    phy_sim_d2(false);
    bench_run_for(100 * MS);
    phy_sim_d2(true);
    bench_run_for(100 * MS);
    CHECK(presence(from, &last) == 1 && !BENCH_EV(last).level, "a brief drop after the insertion: an absence");
    refused_all("100 ms after the contact returns");
    t = phy_sim_now() - 100 * MS;
    bench_run_for(1000 * MS);
    CHECK(presence(from, &last) == 2 && BENCH_EV(last).level && BENCH_EV(last).t == t + 300 * MS,
          "then a presence 300 ms after the contact returns");
}

/* The sustained drop cuts everything 2 ms after its first edge, not before, in the PHY itself, and comes up at that
 * time, outside the queue. */
static void t_drop(void)
{
    size_t from, sent0;
    long last;
    uint64_t t;
    printf("D2 drops and stays absent: cut 2 ms later, not before; the absence at that instant\n");
    inserted();
    bench_loop(true);                                /* the 0x03/0x04 pair goes out at each VD edge: it counts them */
    bench_run_for(100 * MS);
    CHECK(!all_rest() && g_bench.n_sent > 0, "before: everything on, the VD running");
    t = phy_sim_now();
    from = g_bench.n;
    phy_sim_d2(false);
    CHECK(!all_rest(), "within the call itself: nothing cut, the 2 ms deadline is armed");
    bench_run(t + DROP - 1);
    CHECK(!all_rest() && presence(from, &last) == 0, "2 ms minus 1 µs after the drop: nothing cut, no absence");
    phy_sim_run(t + DROP);
    CHECK(all_rest(), "at 2 ms, within the PHY itself, before any bsk_phy_poll: rails cut, TXD, BODY_CS and VD at rest");
    bench_run(t + DROP);
    CHECK(presence(from, &last) == 1 && !BENCH_EV(last).level && BENCH_EV(last).t == t + DROP,
          "the absence is reported, one, at the instant of the cut: 2 ms after the drop");
    CHECK(bounces(from, &last) == 0, "no bounce reported");
    from = g_bench.n;
    sent0 = g_bench.n_sent;
    bench_run_for(1000 * MS);
    CHECK(presence(from, &last) == 0, "nothing else in 1 s");
    CHECK(g_bench.n_sent == sent0, "no VD edge any more");
    refused_all("1 s after the drop");
}

/* 2 ms counted from the first drop edge; D2 back at the deadline, nothing; an edge during the 2 ms does not
 * restart the deadline. Exact times, on the simulated clock. */
static void t_debounce(void)
{
    size_t from;
    long last;
    uint64_t t;
    printf("D2: 2 ms of debounce on the drop, counted from the first edge\n");
    inserted();
    from = g_bench.n;
    t = phy_sim_now();
    phy_sim_d2(false);
    bench_run(t + 1 * MS);
    phy_sim_d2(true);
    bench_run(t + DROP);
    CHECK(!all_rest() && presence(from, &last) == 0, "absent 1 ms then back: at the deadline, nothing cut, no presence");
    CHECK(bounces(from, &last) == 1 && BENCH_EV(last).t == t + DROP, "a bounce reported, at the deadline, 2 ms after the drop");
    bench_run_for(1000 * MS);
    CHECK(!all_rest() && presence(from, &last) == 0 && bounces(from, &last) == 1,
          "1 s after this bounce: nothing cut, no presence, a single bounce");
    CHECK(power_up(), "the lock was not set: every command is accepted");

    inserted();
    from = g_bench.n;
    t = phy_sim_now();
    phy_sim_d2(false);                               /* drop edges at 0, 600, 1100 and 1600 µs */
    for (unsigned k = 1; k <= 3; k++) {
        bench_run(t + k * 500u);
        phy_sim_d2(true);
        bench_run(t + k * 500u + 100u);
        phy_sim_d2(false);
    }
    bench_run(t + DROP - 1);
    CHECK(!all_rest() && presence(from, &last) == 0, "four edges, absent: 2 ms minus 1 µs after the first, nothing");
    bench_run(t + DROP);
    CHECK(all_rest() && presence(from, &last) == 1 && !BENCH_EV(last).level && BENCH_EV(last).t == t + DROP,
          "at 2 ms from the first edge, not the last: cut, the absence at that instant");
    CHECK(bounces(from, &last) == 0, "absent at the deadline: no bounce reported");
    refused_all("after multiple edges, absent at the deadline");

    inserted();
    from = g_bench.n;
    t = phy_sim_now();
    phy_sim_d2(false);                               /* 0: absent; 500: back; 800: absent; 1200: back */
    bench_run(t + 500);
    phy_sim_d2(true);
    bench_run(t + 800);
    phy_sim_d2(false);
    bench_run(t + 1200);
    phy_sim_d2(true);
    bench_run(t + 3 * MS);
    CHECK(!all_rest() && presence(from, &last) == 0, "multiple edges, back at the deadline: nothing cut, no presence");
    CHECK(bounces(from, &last) == 1 && BENCH_EV(last).t == t + DROP, "a bounce, a single one, at 2 ms from the first edge");
    phy_sim_d2(false);                               /* after the deadline: a new drop, a new deadline */
    bench_run(t + 3 * MS + DROP - 1);
    CHECK(!all_rest() && presence(from, &last) == 0, "a drop after the deadline: 2 ms minus 1 µs after it, nothing");
    bench_run(t + 3 * MS + DROP);
    CHECK(all_rest() && presence(from, &last) == 1 && !BENCH_EV(last).level && BENCH_EV(last).t == t + 3 * MS + DROP,
          "at 2 ms from it: cut, the absence");
    CHECK(bounces(from, &last) == 1, "and no other bounce");
}

/* No power back on without a new confirmed insertion. */
static void t_lock(void)
{
    size_t from;
    long last;
    printf("lock: no command switches on while D2 is absent, nor before the confirmed insertion\n");
    inserted();
    phy_sim_d2(false);
    from = g_bench.n;
    bench_run_for(5000 * MS);
    refused_all("5 s after the drop");
    phy_sim_d2(true);
    bench_run_for(299 * MS);
    refused_all("D2 back for 299 ms");
    phy_sim_d2(false);
    bench_run_for(1000 * MS);
    CHECK(presence(from, &last) == 1 && !BENCH_EV(last).level, "a 299 ms return: no presence, a single absence");
    refused_all("after a 299 ms return");
    phy_sim_d2(true);
    bench_run_for(300 * MS);
    CHECK(presence(from, &last) == 2 && BENCH_EV(last).level, "an insertion held 300 ms: the presence");
    CHECK(power_up() && !all_rest(), "then everything switches on again");
}

/* The board's presence (components/phy/phy.c), played on pres_t alone: the task reads D2 every 5 ms, the interrupt
 * catches the drop. A bounce read by the task just after the drop does not lift the lock: the debounce restarts. */
static void t_pres_task(void)
{
    pres_t p = {0};
    bsk_phy_event_t e;
    uint64_t t;
    bool open = false;
    printf("presence on the board: 5 ms reads, the drop by interrupt, a bounce after it\n");
    for (t = 0; t < 300 * MS; t += 5 * MS) (void)pres_sample(&p, true, t);
    CHECK(!p.present, "present read from 0 to 295 ms: not yet");
    CHECK(pres_sample(&p, true, 300 * MS) && p.present, "the 300 ms read confirms the insertion");
    CHECK(pres_next(&p, UINT64_MAX, &e) && e.kind == BSK_PHY_PRESENCE && e.u.present && e.t_us == 300 * MS, "returned, at 300 ms");
    pres_drop(&p, 1000 * MS + 1);
    CHECK(!p.present, "the drop sets the lock");
    for (t = 1005 * MS; t < 1305 * MS; t += 5 * MS) open = pres_sample(&p, true, t) || open || p.present;
    CHECK(!open, "present read again from 4 ms after the drop (a bounce), for 295 ms: the lock holds");
    CHECK(pres_sample(&p, true, 1305 * MS) && p.present, "300 ms of 'present' reads: the insertion");
    CHECK(pres_next(&p, UINT64_MAX, &e) && !e.u.present && e.t_us == 1000 * MS + 1, "returned: the absence, at the instant of the decided drop");
    CHECK(pres_next(&p, UINT64_MAX, &e) && e.u.present && e.t_us == 1305 * MS && !pres_next(&p, UINT64_MAX, &e),
          "then the presence, and nothing else");

    /* The steps of detect_isr and drop_expire: a drop edge with the lens present arms the deadline,
     * the following ones do not; it rereads D2. */
    CHECK(pres_edge(&p, 2000 * MS) == PRES_ARM && p.present, "present, a drop edge: the deadline armed, nothing else");
    CHECK(pres_edge(&p, 2000 * MS + 700) == PRES_WAIT && p.present, "another edge before it: nothing, it is not restarted");
    (void)pres_sample(&p, false, 2000 * MS + 1000);   /* the task reads "absent" during the 2 ms */
    (void)pres_sample(&p, true, 2000 * MS + 1500);
    CHECK(!pres_expire(&p, false, 2000 * MS + DROP) && p.present && !pres_next(&p, UINT64_MAX, &e),
          "at the deadline, D2 back: a bounce, the lock lifted, nothing to return");
    CHECK(pres_edge(&p, 2100 * MS) == PRES_ARM, "an edge after the deadline: a new deadline armed");
    CHECK(pres_expire(&p, true, 2100 * MS + DROP) && !p.present, "at it, D2 absent: the cut, the lock set");
    CHECK(pres_next(&p, UINT64_MAX, &e) && !e.u.present && e.t_us == 2100 * MS + DROP && !pres_next(&p, UINT64_MAX, &e),
          "the absence returned, at the instant of the deadline, a single one");
    (void)pres_sample(&p, true, 2150 * MS);          /* an insertion begins */
    CHECK(pres_edge(&p, 2200 * MS) == PRES_CUT && !p.present && !pres_next(&p, UINT64_MAX, &e),
          "lens absent, a drop edge: the cut at once, without deadline, nothing more to return");
    CHECK(!pres_sample(&p, true, 2450 * MS) && !pres_sample(&p, true, 2749 * MS) && pres_sample(&p, true, 2750 * MS),
          "the insertion debounce restarts from this edge: 300 ms from the 'present' read that follows it");
}

/* Presence is never lost: neither through a full queue, nor through a layer that does not read. */
static void t_presence_kept(void)
{
    bsk_phy_event_t e;
    size_t n_bus = 0, n_fault = 0, n_pres = 0;
    bool first = false, alt = true, last = true;
    uint64_t t1, t2;
    printf("presence: never lost to a full queue, returned in its place, alternating\n");
    /* The queue filled behind the drop by the changes of a rail's FAULT, which pass through it at any time: the
     * cut closes the reception (bsk_phy.h, bsk_phy_lines), and an E_BUS after it does not enter it. The one before,
     * lines driven, is in it. */
    l135_init(&L, &P);
    bench_init(lens_sim_135(&L), T0);
    phy_sim_mounted();
    (void)bsk_phy_lines(true);
    t1 = phy_sim_now();
    phy_sim_bus_error();                             /* queued, before the drop */
    phy_sim_run(t1 + 1 * MS);
    t2 = phy_sim_now() + DROP;
    phy_sim_d2(false);
    phy_sim_run(t2);                                 /* the drop decided */
    for (int i = 0; i < 1100; i++) phy_sim_rail_fault(BSK_RAIL_MOTOR, i % 2 == 0);   /* EV_CAP = 1024: queue overflows */
    while (bsk_phy_poll(&e)) {
        if (e.kind == BSK_PHY_ERROR) n_bus++;
        if (e.kind == BSK_PHY_FAULT) n_fault++;
        if (e.kind == BSK_PHY_PRESENCE) {
            if (!n_pres) first = n_bus + n_fault == 0 && e.t_us == t2 && !e.u.present;
            n_pres++;
        }
    }
    CHECK(n_pres == 1 && first, "queue overflowed behind the drop: the absence is returned, once, at its instant");
    CHECK(n_bus == 0 && n_fault == 1024,
          "the queue dropped the oldest events, including the E_BUS from before the drop (%zu E_BUS, %zu FAULT)", n_bus, n_fault);

    l135_init(&L, &P);
    bench_init(lens_sim_135(&L), T0);
    phy_sim_mounted();
    (void)bsk_phy_lines(true);
    t1 = phy_sim_now();
    phy_sim_bus_error();
    phy_sim_run(t1 + 1 * MS);
    phy_sim_d2(false);
    phy_sim_run(t1 + 4 * MS);                        /* the drop decided at 3 ms */
    phy_sim_rail_fault(BSK_RAIL_MOTOR, true);
    CHECK(bsk_phy_poll(&e) && e.kind == BSK_PHY_ERROR && e.t_us == t1, "in time order: the E_BUS from before");
    CHECK(bsk_phy_poll(&e) && e.kind == BSK_PHY_PRESENCE && !e.u.present && e.t_us == t1 + 1 * MS + DROP,
          "then the absence");
    CHECK(bsk_phy_poll(&e) && e.kind == BSK_PHY_FAULT && e.t_us == t1 + 4 * MS, "then the FAULT from after");

    /* Nothing is read: present read, drop, insertion confirmed, drop, insertion confirmed, drop. */
    l135_init(&L, &P);
    bench_init(lens_sim_135(&L), T0);
    phy_sim_mounted();
    t1 = phy_sim_now();
    phy_sim_d2(false);
    for (int k = 0; k < 2; k++) {
        phy_sim_run(phy_sim_now() + DROP);     /* each drop decided */
        phy_sim_d2(true);
        phy_sim_run(phy_sim_now() + 300 * MS);
        phy_sim_d2(false);
    }
    phy_sim_run(phy_sim_now() + DROP);
    n_pres = 0;
    while (bsk_phy_poll(&e))
        if (e.kind == BSK_PHY_PRESENCE) { n_pres++; last = e.u.present; if (n_pres == 1) first = e.t_us == t1 + DROP; }
    CHECK(n_pres == 1 && !last && first, "three drops and two insertions never read: one absence, the first");

    l135_init(&L, &P);
    bench_init(lens_sim_135(&L), T0);
    phy_sim_mounted();
    phy_sim_d2(false);
    phy_sim_run(phy_sim_now() + DROP);         /* the drop decided */
    phy_sim_d2(true);
    phy_sim_run(phy_sim_now() + 300 * MS);
    n_pres = 0;
    last = false;
    while (bsk_phy_poll(&e))
        if (e.kind == BSK_PHY_PRESENCE) { alt = alt && e.u.present == (n_pres % 2 == 1); n_pres++; last = e.u.present; }
    CHECK(n_pres == 2 && alt && last, "a drop then an insertion never read: the absence, then the presence");
}

/* The rail FAULTs (bsk_phy.h, BSK_PHY_FAULT): fault_edge (phy_common.h), the board's interrupt catch, on the four
 * parity cases; then the simulated PHY that plays it (phy_sim_rail_fault): the events, their time, the commanded
 * state of the rail (on, off, cut by the XDETECT lock), the counters. Expected values written by hand. */
static bool next_fault(bsk_rail_t rail, bool active, bool on, uint64_t t)
{
    bsk_phy_event_t e;
    return bsk_phy_poll(&e) && e.kind == BSK_PHY_FAULT && e.u.fault.rail == rail && e.u.fault.active == active &&
           e.u.fault.on == on && e.t_us == t;
}

/* A rail FAULT# is a diagnostic, never a cut: each activation is counted even when it ends before the catch reads
 * it, and each report carries the commanded state of its rail at that instant (include/bsk_phy.h, BSK_PHY_FAULT;
 * fault_edge, components/phy/phy_common.h). */
static void t_rail_fault(void)
{
    fault_t f = {0};
    bsk_phy_event_t e;
    bsk_phy_stats_t st;
    uint64_t t;
    printf("rail FAULT: the interrupt catch (fault_edge), then the simulated PHY\n");
    CHECK(fault_edge(&f, true) == FAULT_ON && f.active && f.n == 1, "inactive, reread active: activated, counted (1)");
    CHECK(fault_edge(&f, false) == FAULT_OFF && !f.active && f.n == 1, "active, reread inactive: dropped, not counted (1)");
    CHECK(fault_edge(&f, false) == FAULT_PULSE && !f.active && f.n == 2,
          "inactive, reread inactive: an activation ended before being read, counted (2)");
    CHECK(fault_edge(&f, true) == FAULT_ON && f.active && f.n == 3, "then activated (3)");
    CHECK(fault_edge(&f, true) == FAULT_REON && f.active && f.n == 4,
          "active, reread active: dropped then activated again, counted (4)");

    l135_init(&L, &P);                               /* unpowered: nothing else comes up */
    phy_sim_init(lens_sim_135(&L), T0);
    phy_sim_rail_fault(BSK_RAIL_MOTOR, true);
    CHECK(next_fault(BSK_RAIL_MOTOR, true, false, T0) && !bsk_phy_poll(&e),
          "rails cut: the motor activated, rail cut, at the instant, alone");
    bsk_phy_stats(&st);
    CHECK(st.fault_motor == 1 && st.fault_logic == 0, "counted: motor 1, logic 0 (%lu, %lu)", (unsigned long)st.fault_motor,
          (unsigned long)st.fault_logic);
    phy_sim_mounted();
    CHECK(bsk_phy_rail(BSK_RAIL_MOTOR, true), "the motor rail on");
    phy_sim_run(T0 + 1 * MS);
    phy_sim_rail_fault(BSK_RAIL_MOTOR, false);
    CHECK(next_fault(BSK_RAIL_MOTOR, false, true, T0 + 1 * MS) && !bsk_phy_poll(&e), "motor rail on: dropped, rail on");
    phy_sim_run(T0 + 2 * MS);
    phy_sim_rail_fault(BSK_RAIL_MOTOR, false);       /* reread inactive: activated and cleared before the catch */
    CHECK(next_fault(BSK_RAIL_MOTOR, true, true, T0 + 2 * MS) && next_fault(BSK_RAIL_MOTOR, false, true, T0 + 2 * MS) &&
              !bsk_phy_poll(&e),
          "a brief activation: activated then dropped, at the same instant");
    phy_sim_rail_fault(BSK_RAIL_LOGIC, true);
    phy_sim_rail_fault(BSK_RAIL_LOGIC, true);        /* reread active: cleared then activated again */
    CHECK(next_fault(BSK_RAIL_LOGIC, true, false, T0 + 2 * MS) && next_fault(BSK_RAIL_LOGIC, false, false, T0 + 2 * MS) &&
              next_fault(BSK_RAIL_LOGIC, true, false, T0 + 2 * MS) && !bsk_phy_poll(&e),
          "the logic rail, cut (the motor on): activated, then dropped and activated again");
    bsk_phy_stats(&st);
    CHECK(st.fault_motor == 2 && st.fault_logic == 2, "counted: motor 2, logic 2 (%lu, %lu)", (unsigned long)st.fault_motor,
          (unsigned long)st.fault_logic);
    t = phy_sim_now();
    phy_sim_d2(false);                               /* the XDETECT lock cuts the rails */
    phy_sim_run(t + DROP);
    CHECK(bsk_phy_poll(&e) && e.kind == BSK_PHY_PRESENCE && !e.u.present && e.t_us == t + DROP, "the D2 drop: cut");
    phy_sim_rail_fault(BSK_RAIL_MOTOR, false);
    CHECK(next_fault(BSK_RAIL_MOTOR, true, false, t + DROP) && next_fault(BSK_RAIL_MOTOR, false, false, t + DROP) &&
              !bsk_phy_poll(&e),
          "after the lock's cut: the motor rail cut");
    bsk_phy_stats(&st);
    CHECK(st.fault_motor == 3 && st.fault_logic == 2 && st.evq_drop == 0 && st.tx_wait_us == 0 && st.tx_timeout == 0,
          "motor 3, logic 2, the other counters at zero (%lu, %lu)", (unsigned long)st.fault_motor,
          (unsigned long)st.fault_logic);
}

/* The board's FAULT# pin as seen by fault_settle (phy_common.h), in place of its registers (fault_isr of phy.c): its
 * level, its edge status, set by each edge and cleared on entry to the catch and by `again`, and edges placed before
 * the n-th access of the catch (a reread of the level or of the status), counted from the first edge. The catch is
 * that of the ESP-IDF GPIO interrupt service: while the status is set, it clears it, then calls the interrupt
 * (pin_isr). */
static struct {
    bool     low, status;     /* low: FAULT# at 0, active */
    unsigned k;               /* the accesses made since the first edge */
    unsigned at;              /* a second edge, before access `at`; ~0u: none */
} pin;

static void pin_access(void)
{
    if (pin.k++ == pin.at) {
        pin.low = !pin.low;
        pin.status = true;
    }
}

static bool pin_level(bsk_rail_t rail)
{
    (void)rail;
    pin_access();
    return pin.low;
}

static bool pin_again(bsk_rail_t rail)
{
    (void)rail;
    pin_access();
    if (!pin.status) return false;
    pin.status = false;
    return true;
}

/* An edge outside any catch (the second, if there is one, before access `at`), then the catches it causes: their
 * count. */
static unsigned pin_front(fault_t *f, unsigned at)
{
    unsigned n = 0;
    pin.low = !pin.low;
    pin.status = true;
    pin.k = 0;
    pin.at = at;
    while (pin.status) {
        pin.status = false;
        (void)fault_edge(f, fault_settle(pin_level, pin_again, BSK_RAIL_MOTOR));
        n++;
    }
    return n;
}

/* A second edge after the status is cleared on entry to the catch, before the level is reread, is seen in that level;
 * its status must not trigger one more catch, where the level would not have changed and fault_edge would count a
 * phantom activation. Expected values written by hand: one activation, each time. */
static void t_fault_settle(void)
{
    fault_t f = {0};
    unsigned n;
    printf("rail FAULT: the board's catch rereads the level as long as an edge arrives during it (fault_settle)\n");
    pin.low = false;
    n = pin_front(&f, 0);
    CHECK(n == 1 && f.n == 1 && !f.active,
          "activated, dropped before the level reread: one catch, one activation (%u catches, %lu)", n, (unsigned long)f.n);
    n = pin_front(&f, 1);
    CHECK(n == 1 && f.n == 2 && !f.active,
          "activated, dropped between the level reread and the status reread: one catch, one more activation, inactive "
          "(%u catches, %lu)", n, (unsigned long)f.n);
    n = pin_front(&f, ~0u);
    CHECK(n == 1 && f.n == 3 && f.active, "activated alone: one catch, one activation, active (%u catches, %lu)", n,
          (unsigned long)f.n);
    n = pin_front(&f, ~0u);
    CHECK(n == 1 && f.n == 3 && !f.active, "then dropped: one catch, nothing counted, inactive (%u catches, %lu)", n,
          (unsigned long)f.n);
}

int main(void)
{
    duration_guard_arm();
    l135_params_default(&P);
    t_valid();
    t_malformed();
    t_stream();
    t_stream_void();
    t_bus_error();
    t_lines_rest();
    t_fault();
    t_lens_emission();
    t_rx_window();
    t_presence();
    t_drop();
    t_debounce();
    t_lock();
    t_presence_kept();
    t_pres_task();
    t_rail_fault();
    t_fault_settle();
    printf("test_phy: %d checks, %d failure(s)\n", checks, fails);
    return fails ? 1 : 0;
}
