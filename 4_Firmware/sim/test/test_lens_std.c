/* Tests of the standard fake lens, the Tamron F051 (sim/lens_std.c), against its reference, 7_Docs/E-Mount/tamron.md
 * and protocol.md, driven directly. Run by 4_Firmware/run.sh (CI job `firmware`) and by the mutants of
 * sim/test/mutations_std.txt.
 *
 * Each test drives sim/lens_std.c without a simulated PHY: it sets BODY_CS, the bytes and the VD edges
 * itself, and concludes only on what comes out of the model (bytes and LENS_CS, timestamped) and on its declared
 * signals (unmodelled, blocked, out of model, frames replaced or dropped, position for the faults).
 * The expected value of each test is written by hand and cites tamron.md ("§ n") or protocol.md ("protocol.md
 * § n"); what only the static analysis of the F051 firmware establishes (tamron.md § 0: the source of every Tamron
 * behaviour, not itself published) is said as such. The constant replies are those tamron.md § 1.2 publishes, every
 * unpublished byte at zero. Each parameter of lens_std.h that no source establishes is exercised on at least two
 * values; [I] marks a value inferred from the analysis (the marking of sim/lens_std.c). */
#include <stdio.h>
#include <string.h>

#include "lens_std.h"

#define MS 1000u
#define T0 (1000u * MS)

static lstd_t L;
static lstd_params_t P;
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

/* ─────────────────────────── the wire, seen from the board ─────────────────────────── */

/* One transmission of the lens: from LENS_CS high to LENS_CS low. */
typedef struct {
    uint64_t t_up, t_first, t_last, t_down;   /* t_first / t_last: end of the first / last byte */
    uint16_t n;
    uint8_t  b[600];
} wire_t;

static wire_t W[1024];
static size_t nW;
static bool open_w;
static uint64_t now, vd_period, vd_next;

static void drain(void)
{
    lstd_out_t o;
    while (lstd_out(&L, &o)) {
        if (o.kind == LSTD_OUT_LENS_CS) {
            if (o.v) {
                if (nW < sizeof W / sizeof W[0]) {
                    memset(&W[nW], 0, sizeof W[nW]);
                    W[nW].t_up = o.t;
                    nW++;
                }
                open_w = true;
            } else {
                if (nW) W[nW - 1].t_down = o.t;
                open_w = false;
            }
        } else if (open_w && nW) {
            wire_t *w = &W[nW - 1];
            if (w->n == 0) w->t_first = o.t;
            w->t_last = o.t;
            if (w->n < sizeof w->b) w->b[w->n++] = o.v;
        } else {
            CHECK(0, "byte sent with LENS_CS low (t=%llu)", (unsigned long long)o.t);
        }
    }
}

/* Lets time pass up to t, with the board's VD edges. */
static void until(uint64_t t)
{
    while (vd_period && vd_next <= t) {
        lstd_vd(&L, vd_next);
        now = vd_next;
        vd_next += vd_period;
    }
    lstd_advance(&L, t);
    now = t;
    drain();
}

static void run_for(uint64_t us) { until(now + us); }

static void vd(uint64_t period)
{
    vd_period = period;
    vd_next = now + (period ? period : 0);
}

static void body_cs(bool high)
{
    lstd_body_cs(&L, now, high);
    drain();
}

/* A frame from the board: F0 | length | class | sequence | message | checksum | 55, BODY_CS high
 * around the bytes, one byte every 14 µs. `raw`: the frame as is (corrupted). */
static void send_raw(const uint8_t *f, size_t n)
{
    until(now + 1);
    body_cs(true);
    for (size_t i = 0; i < n; i++) {
        until(now + 14);
        lstd_byte(&L, now, f[i]);
    }
    until(now + 20);
    body_cs(false);
}

static size_t encode(uint8_t cls, uint8_t seq, const uint8_t *m, size_t n, uint8_t *f)
{
    uint16_t len = (uint16_t)(n + 8), sum = 0;
    f[0] = 0xF0; f[1] = (uint8_t)len; f[2] = (uint8_t)(len >> 8); f[3] = cls; f[4] = seq;
    memcpy(f + 5, m, n);
    for (size_t i = 1; i + 3 < len; i++) sum = (uint16_t)(sum + f[i]);
    f[len - 3] = (uint8_t)sum; f[len - 2] = (uint8_t)(sum >> 8); f[len - 1] = 0x55;
    return len;
}

static void send(uint8_t cls, uint8_t seq, const uint8_t *m, size_t n)
{
    uint8_t f[1200];
    send_raw(f, encode(cls, seq, m, n, f));
}

static void send2(const uint8_t *m, size_t n) { send(2, 0, m, n); }

/* Is the frame received in W[i] well formed, of this class, and does it carry exactly this message? */
static bool is_frame(long i, uint8_t cls, const uint8_t *m, size_t n)
{
    uint16_t sum = 0;
    const wire_t *w;
    if (i < 0) return false;
    w = &W[i];
    if (w->n != n + 8 || w->b[0] != 0xF0 || (w->b[1] | w->b[2] << 8) != w->n || w->b[3] != cls ||
        w->b[w->n - 1] != 0x55)
        return false;
    for (size_t k = 1; k + 3 < w->n; k++) sum = (uint16_t)(sum + w->b[k]);
    if ((w->b[w->n - 3] | w->b[w->n - 2] << 8) != sum) return false;
    return memcmp(w->b + 5, m, n) == 0;
}

static bool same_wire(long i, const uint8_t *f, size_t n)
{
    return i >= 0 && W[i].n == n && memcmp(W[i].b, f, n) == 0;
}

/* First transmission since `from` whose message starts with `type` (0: any one with bytes). */
static long find(size_t from, uint8_t type)
{
    for (size_t i = from; i < nW; i++)
        if (W[i].n > 5 && (type == 0 || W[i].b[5] == type)) return (long)i;
    return -1;
}

static size_t count(size_t from, uint8_t type)
{
    size_t c = 0;
    for (size_t i = from; i < nW; i++)
        if (W[i].n > 5 && W[i].b[5] == type) c++;
    return c;
}

static size_t count_bytes(size_t from)
{
    size_t c = 0;
    for (size_t i = from; i < nW; i++) c += W[i].n;
    return c;
}

/* ─────────────────────────── setup ─────────────────────────── */

static void params(void)
{
    lstd_params_default(&P);
}

static void fresh(void)
{
    lstd_init(&L, &P);
    nW = 0;
    open_w = false;
    now = 0;
    vd_period = 0;
    until(T0);
}

/* Power-on, handshake (BODY_CS high then low) and entry into service. */
static void power_up(void)
{
    fresh();
    lstd_power(&L, now, true);
    run_for(P.boot_us + 1 * MS);
    body_cs(true);
    run_for(P.hs_us + 1 * MS);
    body_cs(false);
    run_for(P.service_us + 5 * MS);
}

/* Init replies, written by hand from tamron.md § 1.2; every unpublished byte is zero */
/* 0x01: the list of types of § 1.2, as a bitmap by the rule of protocol.md § 7.1 */
static const uint8_t E01[33] = {0x01, 0xFF, 0x9F, 0x78, 0x5D, 0x82, 0x60, 0x18, 0x5E};
/* 0x07: 01, 03 70 (protocol.md § 7.7), 01 03 = 3.01, A0, 34 C1 = 0xC134, 60 92 86 5E (protocol.md § 7.7) */
static const uint8_t E07[35] = {0x07, 0x01, 0x03, 0x70, 0x00, 0x00, 0x01, 0x03, 0x00, 0xA0, 0x34, 0xC1,
                                0x00, 0x00, 0x00, 0x00, 0x60, 0x92, 0x86, 0x5E};
static const uint8_t E09[12] = {0x09};
static const uint8_t E0D[2] = {0x0D, 0x00};

static const uint8_t Q01[33] = {0x01, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0x01};
static const uint8_t Q07[2] = {0x07, 0x00};
static const uint8_t Q08[9] = {0x08, 0x02};
static const uint8_t Q09[5] = {0x09};
static const uint8_t Q0B[3] = {0x0B, 0x42, 0x00};
static const uint8_t Q0D[2] = {0x0D, 0x00};
static const uint8_t Q3F[2] = {0x3F, 0x00};
static const uint8_t Q0A[17] = {0x0A, 0xFF, 0x7F, 0, 0, 0, 0, 0, 0, 0x3F};   /* the board's mask (INIT0A, init.c) */
static const uint8_t Q04[14] = {0x04};
static const uint8_t Q03[21] = {0x03};
static const uint8_t Q1C[1] = {0x1C};

/* The 0x02s, whole frames written by hand (§ 2.3: class 3, sequence 0). */
static const uint8_t ERR1[16] = {0xF0, 0x10, 0x00, 0x03, 0x00, 0x02, 0xFF, 0xFF, 0x01, 0, 0, 0, 0, 0x14, 0x02, 0x55};
static const uint8_t ERR2[16] = {0xF0, 0x10, 0x00, 0x03, 0x00, 0x02, 0xFF, 0xFF, 0x02, 0, 0, 0, 0, 0x15, 0x02, 0x55};
static const uint8_t ERR3[16] = {0xF0, 0x10, 0x00, 0x03, 0x00, 0x02, 0xFF, 0xFF, 0x03, 0, 0, 0, 0, 0x16, 0x02, 0x55};
/* code 4, class 2 frame whose first sub-message is the faulty one: 02 02 FF 04 */
static const uint8_t ERR4[16] = {0xF0, 0x10, 0x00, 0x03, 0x00, 0x02, 0x02, 0xFF, 0x04, 0, 0, 0, 0, 0x1A, 0x01, 0x55};
/* 0x08: offsets 0-3, f/2.9 (0x1312) to f/22.6 (0x1900); 27-30 the serial number; 85 bit 7 (§ 1.2) */
static const uint8_t E08[202] = {0x08, 0x12, 0x13, 0x00, 0x19};

/* Waits for the quiet after a VD edge: the flow (VD + q05_us .. VD + q06_us + one frame) is over, a
 * request sent now gets its reply before the next edge. */
static void quiet(void)
{
    if (vd_period) until(vd_next + 7 * MS);
}

/* The board's 0x0A mask: 0x05 of 97 bytes, 0x06 of 40 (protocol.md § 7.10). */
static void to_flow(void)
{
    vd(16667);
    quiet();
    send2(Q0A, 17);
    run_for(40 * MS);
    quiet();
}

/* ─────────────────────────── § 2.1, § 2.8 power-on ─────────────────────────── */

/* Power-up starts in the init phase with the reply state free, so an init message is served first (§ 2.1). The
 * link opens by the two-step handshake of the physical layer at the head of sim/lens_std.c (§ 2.8): LENS_CS rises on
 * BODY_CS high and falls at the second step once BODY_CS is low; reception is armed only then, so a frame sent
 * before is never answered. */
static void t_power_on(void)
{
    uint64_t t_on, t_low;
    size_t from;
    long i;
    printf("§ 2.1, § 2.8 power-on: handshake, then init phase and free state\n");
    for (int v = 0; v < 2; v++) {             /* boot_us and hs_us [ASSUMED]: two values */
        params();
        P.boot_us = v ? 80 * MS : 20 * MS;
        P.hs_us = v ? 7 * MS : 2 * MS;
        fresh();
        lstd_power(&L, now, true);
        t_on = now;
        body_cs(true);
        run_for(P.boot_us + P.hs_us + 5 * MS);
        CHECK(nW == 1 && W[0].n == 0 && W[0].t_up == t_on + P.boot_us && W[0].t_down == 0,
              "BODY_CS high: LENS_CS raised boot_us after power-on, and held (§ 2.8)");
        body_cs(false);
        t_low = now;
        run_for(1 * MS);
        CHECK(W[0].t_down == t_low, "BODY_CS low after the second step: LENS_CS lowered again at once (§ 2.8)");
        run_for(P.service_us);
        from = nW;
        send2(Q01, sizeof Q01);
        run_for(10 * MS);
        i = find(from, 0x01);
        CHECK(is_frame(i, 2, E01, sizeof E01) && W[i].b[4] == 0,
              "the 0x01 is accepted as first message: init phase, free state (§ 2.1)");
    }
    /* BODY_CS low: it waits (simplification S2 of sim/lens_std.c); BODY_CS low before the second step: LENS_CS
     * falls at the second step */
    params();
    fresh();
    lstd_power(&L, now, true);
    run_for(P.boot_us + 30 * MS);
    CHECK(nW == 0, "BODY_CS low: LENS_CS does not rise (§ 2.8)");
    body_cs(true);
    t_on = now;
    run_for(100);
    body_cs(false);
    run_for(P.hs_us + 1 * MS);
    CHECK(nW == 1 && W[0].t_up == t_on && W[0].t_down == t_on + P.hs_us,
          "BODY_CS lowered early: LENS_CS drops at the second step, hs_us after its rise");
    /* nothing is received before the link opens */
    params();
    fresh();
    lstd_power(&L, now, true);
    run_for(5 * MS);
    send2(Q07, sizeof Q07);
    run_for(P.boot_us + 5 * MS);
    body_cs(true);
    run_for(P.hs_us + 1 * MS);
    body_cs(false);
    run_for(20 * MS);
    CHECK(count(0, 0x07) == 0 && count_bytes(0) == 0, "a frame received before the link is not stored: no reply");
}

/* ─────────────────────────── § 1.2, § 2.2 init replies ─────────────────────────── */

/* The constant init replies carry exactly the fields and sizes § 1.2 publishes, every unpublished byte zero, in
 * class 2 (§ 2.2). The board identifies the lens from 0x07 offsets 0-1 and 9-10 and takes 0x08 offsets 0-3 as its
 * aperture range (§ 1.2); 0x3F offset 0 is whatever the previous transmission left in the send buffer (§ 1.2). */
static void t_init_replies(void)
{
    uint8_t e08[202], e3f[66] = {0x3F, 0x00, 'E', ' ', '2', '4', 'm', 'm', ' ', 'F', '2', '.', '8', ' ', 'F', '0', '5', '1'};
    uint8_t q08b[9] = {0x08, 0x82};
    uint8_t e0b[3] = {0x0B, 0x42, 0x00};
    size_t from;
    long i;
    printf("§ 1.2 init replies: published fields and sizes of the F051\n");
    for (int v = 0; v < 2; v++) {             /* serial [ASSUMED]: two values */
        params();
        P.serial = v ? 12345678u : 0;
        power_up();
        from = nW;
        send2(Q01, sizeof Q01); run_for(10 * MS);
        send2(Q07, sizeof Q07); run_for(10 * MS);
        send2(Q08, sizeof Q08); run_for(10 * MS);
        send2(Q09, sizeof Q09); run_for(10 * MS);
        send2(Q0D, sizeof Q0D); run_for(10 * MS);
        send2(Q3F, sizeof Q3F); run_for(10 * MS);
        CHECK(is_frame(find(from, 0x01), 2, E01, 33), "0x01: 33 bytes, the type map, class 2 (§ 1.2)");
        CHECK(is_frame(find(from, 0x07), 2, E07, 35), "0x07: 35 bytes, version 3.01, LensType2 0xC134 (§ 1.2)");
        memcpy(e08, E08, sizeof e08);
        e08[28] = (uint8_t)P.serial; e08[29] = (uint8_t)(P.serial >> 8);
        e08[30] = (uint8_t)(P.serial >> 16); e08[31] = (uint8_t)(P.serial >> 24);
        CHECK(is_frame(find(from, 0x08), 2, e08, 202),
              "0x08: 202 bytes, f/2.9 to f/22.6, offsets 27-30 = the serial number, offset 85 bit 7 = 0 (§ 1.2)");
        CHECK(is_frame(find(from, 0x09), 2, E09, 12), "0x09: 09 and eleven zeros (§ 1.2: nothing published)");
        CHECK(is_frame(find(from, 0x0D), 2, E0D, 2), "0x0D: 0D 00 (§ 1.2)");
        CHECK(is_frame(find(from, 0x3F), 2, e3f, 66),
              "0x3F: 66 bytes, 'E 24mm F2.8 F051' at offset 1, offset 0 left by the 0D 00 (§ 1.2)");
        for (size_t k = from; k < nW; k++) CHECK(W[k].b[4] == 0, "class 2: sequence 0 (§ 2.2)");
    }
    from = nW;
    send2(q08b, sizeof q08b); run_for(10 * MS);
    memcpy(e08, E08, sizeof e08);
    e08[28] = 0x4E; e08[29] = 0x61; e08[30] = 0xBC; e08[31] = 0x00;   /* 12345678 */
    e08[86] = 0x80;
    CHECK(is_frame(find(from, 0x08), 2, e08, 202), "0x08 whose offset 0 has bit 7: offset 85 at 0x80 (§ 1.2, § 2.7)");
    from = nW;
    send2(Q0B, sizeof Q0B); run_for(10 * MS);
    send2(Q3F, sizeof Q3F); run_for(10 * MS);
    e3f[1] = 0x42;
    CHECK(is_frame(find(from, 0x0B), 2, e0b, 3), "0x0B: 0B <offset 0> 00 (§ 1.2)");
    CHECK(is_frame(find(from, 0x3F), 2, e3f, 66), "0x3F after 0B 42 00: offset 0 is the 42 left in the buffer (§ 1.2)");
    i = find(from, 0x3F);
    CHECK(i >= 0 && W[i].b[3] == 2, "0x3F: class 2");
}

/* One frame, two replies: the second message overwrites the first in the buffer and in the single
 * queued frame (§ 2.8); only one goes out. */
static void t_one_pointer(void)
{
    static const uint8_t two[] = {0x07, 0x00, 0x09, 0x00, 0x00, 0x00, 0x00};
    size_t from;
    printf("transmission: a single frame pointer queued\n");
    params();
    power_up();
    from = nW;
    send2(two, sizeof two);
    run_for(20 * MS);
    CHECK(count(from, 0x07) == 0 && is_frame(find(from, 0x09), 2, E09, 12) && L.replaced == 1,
          "07 then 09 in one frame: only the reply to the 09 goes out, the 07's is replaced");
}

/* ─────────────────────────── § 2.4, § 2.5 the 0x0A, the phases, the layout ─────────────────────────── */

/* The expected 0x05 with the board's mask (blocks 1 to 15, 97 bytes): all zero (RAM cleared, simplification S4 of
 * sim/lens_std.c) except the type and offset 22 (bit 6 moving, bit 7 in service, § 2.5). The constant byte of
 * block 15 (§ 9) is not published: zero. */
static void e05(uint8_t *m, bool moving, bool service)
{
    memset(m, 0, 97);
    m[0] = 0x05;
    m[23] = (uint8_t)((moving ? 0x40 : 0) | (service ? 0x80 : 0));
}

/* The expected 0x06 with the board's mask (blocks 1 to 6, 40 bytes): block 1 = offsets 0-1, block 2 =
 * offsets 2-12 (position, 0, 0x10, software limits) (§ 2.5). */
static void e06(uint8_t *m, uint8_t st0, uint8_t st1, uint16_t pos)
{
    memset(m, 0, 40);
    m[0] = 0x06;
    m[1] = st0;
    m[2] = st1;
    m[3] = (uint8_t)pos; m[4] = (uint8_t)(pos >> 8);
    m[7] = 0x10;
    m[8] = (uint8_t)P.soft_low; m[9] = (uint8_t)(P.soft_low >> 8);
    m[10] = (uint8_t)P.soft_high; m[11] = (uint8_t)(P.soft_high >> 8);
}

/* The 0x0A toggles the phase, init to stream and stream back to init with the stream stopped; its reply is the
 * request ANDed with the capability mask, and the block layout is set by the first 0x0A and never laid out again
 * (§ 1.2, § 2.4; block sizes protocol.md § 7.5, § 7.6). A second 0x0A silently returns the lens to init, which is
 * why the board sends it once per session (§ 2.4, § 8). */
static void t_0a(void)
{
    static const uint8_t R0A[17] = {0x0A, 0xFF, 0x7F, 0, 0, 0, 0, 0, 0, 0x3F};
    static const uint8_t QALL[17] = {0x0A, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF,
                                     0xFF, 0xFF, 0xFF, 0xFF, 0xFF};
    static const uint8_t RALL[17] = {0x0A, 0xFF, 0xFF, 0x03, 0, 0, 0, 0, 0, 0xFF};   /* AND the mask of § 1.2 */
    uint8_t m05[97], m06[40];
    size_t from;
    long i;
    printf("§ 2.4 the 0x0A: init phase -> flow, layout frozen at the first 0x0A\n");
    params();
    power_up();
    vd(16667);
    run_for(200 * MS);
    CHECK(count(0, 0x05) == 0 && count(0, 0x06) == 0, "init phase: no flow before the 0x0A (§ 2.5)");
    quiet();
    from = nW;
    send2(Q0A, sizeof Q0A);
    run_for(100 * MS);
    CHECK(is_frame(find(from, 0x0A), 2, R0A, 17), "reply: 0A + request AND the capability mask, class 2 (§ 1.2)");
    e05(m05, false, true);
    e06(m06, 0x11, 0x00, 16384);
    i = find(from, 0x05);
    CHECK(is_frame(i, 1, m05, 97), "flow: class 1 0x05, blocks 1 to 15 end to end, 97 bytes (§ 2.4, § 2.5)");
    i = find(from, 0x06);
    CHECK(is_frame(i, 1, m06, 40),
          "class 1 0x06, 40 bytes: in service not referenced (1), low software limit (bit 4, 16384 <= 16384)");
    quiet();
    from = nW;
    send2(Q0A, sizeof Q0A);
    run_for(100 * MS);
    CHECK(count(from, 0x0A) == 1 && count(from, 0x05) <= 1 && count(from, 0x06) <= 1,
          "a second 0x0A: flow -> init phase, the flow stops (§ 2.4)");
    from = nW;
    run_for(100 * MS);
    CHECK(count(from, 0x05) == 0 && count(from, 0x06) == 0, "init phase: no more flow");
    quiet();
    from = nW;
    send2(QALL, sizeof QALL);
    run_for(100 * MS);
    CHECK(is_frame(find(from, 0x0A), 2, RALL, 17), "the reply announces the new mask, AND the capability mask");
    i = find(from, 0x05);
    CHECK(is_frame(i, 1, m05, 97) && is_frame(find(from, 0x06), 1, m06, 40),
          "but the layout is not redrawn: still 97 and 40 bytes (§ 2.4)");
    /* a first 0x0A with a full mask: all blocks (109 and 89 bytes, protocol.md § 7.5, § 7.6) */
    params();
    power_up();
    vd(16667);
    quiet();
    from = nW;
    send2(QALL, sizeof QALL);
    run_for(100 * MS);
    i = find(from, 0x05);
    CHECK(i >= 0 && W[i].n == 109 + 8 && W[i].b[5 + 1 + 8 + 1 + 8 + 3 + 2] == 0x80,
          "full mask at the first 0x0A: 109-byte 0x05, block 5 at the same offset");
    i = find(from, 0x06);
    CHECK(i >= 0 && W[i].n == 89 + 8, "full mask: 89-byte 0x06");
}

/* § 2.5: the flow is emitted by the lens itself, clocked by the frame routine and its two interrupts,
 * without 0x03 or 0x04. */
static void t_flow(void)
{
    size_t from;
    long i, j;
    uint64_t t_vd;
    printf("§ 2.5 the flow: sent by the lens, clocked by its timers\n");
    for (int v = 0; v < 2; v++) {             /* q05_us, q06_us [ASSUMED]: two values */
        params();
        P.q05_us = v ? 2 * MS : 1 * MS;
        P.q06_us = v ? 6 * MS : 3 * MS;
        power_up();
        to_flow();
        from = nW;
        run_for(500 * MS);
        CHECK(count(from, 0x05) >= 29 && count(from, 0x05) <= 31 && count(from, 0x06) >= 29 && count(from, 0x06) <= 31,
              "without 0x03 or 0x04: one 0x05 and one 0x06 per VD edge (%zu, %zu in 500 ms)", count(from, 0x05), count(from, 0x06));
        until(vd_next - 1);
        t_vd = vd_next;
        from = nW;
        run_for(10 * MS);
        i = find(from, 0x05);
        j = find(from, 0x06);
        CHECK(i >= 0 && W[i].t_up == t_vd + P.q05_us, "0x05: LENS_CS raised q05_us after the VD edge");
        CHECK(j >= 0 && W[j].t_up == t_vd + P.q06_us, "0x06: LENS_CS raised q06_us after the VD edge");
        CHECK(i >= 0 && j >= 0 && W[i].b[4] == W[j].b[4], "0x05 and 0x06 of the same frame: same sequence");
    }
    /* the sequence (§ 2.5): 0xffff at start, +1 per frame routine in flow, taken over from a class 1 frame */
    params();
    power_up();
    to_flow();
    i = find(0, 0x05);
    CHECK(i >= 0 && W[i].b[4] == 0x00, "first 0x05: sequence 00 (0xffff, +1)");
    j = find((size_t)i + 1, 0x05);
    CHECK(j >= 0 && W[j].b[4] == 0x01, "next 0x05: sequence 01");
    quiet();
    send(1, 0x40, Q04, sizeof Q04);
    from = nW;
    run_for(20 * MS);
    i = find(from, 0x05);
    CHECK(i >= 0 && W[i].b[4] == 0x41, "after a class 1 frame of sequence 40: 41");
    /* the internal clock [ASSUMED]: without VD, nothing; with a period, a flow at that period */
    for (int v = 0; v < 2; v++) {             /* frame_period_us [ASSUMED]: 0 and 20 ms */
        params();
        P.frame_period_us = v ? 20 * MS : 0;
        power_up();
        send2(Q0A, sizeof Q0A);
        run_for(10 * MS);
        from = nW;
        run_for(200 * MS);
        if (!v) {
            CHECK(count(from, 0x05) == 0, "without VD edge or internal clock: no frame routine, no flow");
        } else {
            i = find(from, 0x05);
            j = i >= 0 ? find((size_t)i + 1, 0x05) : -1;
            CHECK(count(from, 0x05) >= 9 && count(from, 0x05) <= 11 && j >= 0 && W[j].t_up - W[i].t_up == 20 * MS,
                  "20 ms internal clock: one 0x05 every 20 ms, without VD");
        }
    }
}

/* ─────────────────────────── § 2.3 the 0x02 refusal ─────────────────────────── */

/* A message its guard refuses (§ 2.2) gets one 0x02 code 4, class 3 sequence 0, naming the received class and the
 * frame's first type, FF when the refused one is first; the sub-messages before it have run (§ 2.3). Every 0x02
 * sets the reply state back to free, so a pending deferred reply is lost (§ 2.3, § 2.6). */
static void t_refusal(void)
{
    static const uint8_t Q1D[5] = {0x1D, 0x20, 0x4E, 0x00, 0x00};
    static const uint8_t q07_1d[] = {0x07, 0x00, 0x1D, 0x20, 0x4E, 0x00, 0x00};
    static const uint8_t q10_1d[] = {0x10, 0x08, 0x1D, 0x20, 0x4E, 0x00, 0x00};
    static const uint8_t err07[16] = {0xF0, 0x10, 0x00, 0x03, 0x00, 0x02, 0x02, 0x07, 0x04, 0, 0, 0, 0, 0x22, 0x00, 0x55};
    static const uint8_t err10[16] = {0xF0, 0x10, 0x00, 0x03, 0x00, 0x02, 0x02, 0x10, 0x04, 0, 0, 0, 0, 0x2B, 0x00, 0x55};
    static const uint8_t errc1[16] = {0xF0, 0x10, 0x00, 0x03, 0x00, 0x02, 0x01, 0xFF, 0x04, 0, 0, 0, 0, 0x19, 0x01, 0x55};
    static const uint8_t q40[19] = {0x40, 'V', 0x00};
    static const uint8_t q00[2] = {0x00, 0x00};
    static const uint8_t q05[2] = {0x05, 0x00};
    static const uint8_t R10[2] = {0x10, 0x00};
    static const uint8_t Q19[2] = {0x19, 0x00};
    size_t from;
    printf("§ 2.3 the 0x02 refusal, a message outside its phase\n");
    params();
    power_up();
    from = nW; send2(Q1D, sizeof Q1D); run_for(10 * MS);
    CHECK(same_wire(find(from, 0x02), ERR4, 16), "0x1D in init phase: 02 02 FF 04, class 3 (§ 2.3)");
    from = nW; send(1, 0x05, Q1D, sizeof Q1D); run_for(10 * MS);
    CHECK(same_wire(find(from, 0x02), errc1, 16), "class 1 frame: 02 01 FF 04, the received class (§ 2.3)");
    from = nW; send2(q40, sizeof q40); run_for(10 * MS);
    CHECK(same_wire(find(from, 0x02), ERR4, 16), "type 0x40: code 4, beyond the bound (§ 2.2)");
    from = nW; send2(q00, sizeof q00); run_for(10 * MS);
    CHECK(same_wire(find(from, 0x02), ERR4, 16), "type 0: code 4 (§ 2.3)");
    from = nW; send2(q05, sizeof q05); run_for(10 * MS);
    CHECK(same_wire(find(from, 0x02), ERR4, 16), "type 0x05, always refused: code 4 (§ 2.2)");
    from = nW; send2(q07_1d, sizeof q07_1d); run_for(10 * MS);
    CHECK(same_wire(find(from, 0x02), err07, 16) && count(from, 0x07) == 0,
          "07 then 1D: the 0x02 names the first, 07 (§ 2.3); the 07's reply is replaced by the 0x02 (§ 2.8)");
    params();
    P.homing_ref_us = 100 * MS;
    power_up();
    from = nW; send2(q10_1d, sizeof q10_1d); run_for(400 * MS);
    CHECK(same_wire(find(from, 0x02), err10, 16) && is_frame(find(from, 0x10), 2, R10, 2),
          "10 then 1D in init phase: 0x02 of type 10, and the started homing replies 10 00 (§ 2.2: the preceding sub-messages are executed)");
    /* the 0x02 resets the reply state to free: the deferred reply is lost (§ 2.3) */
    params();
    P.defer_us = 20 * MS;
    power_up();
    from = nW;
    send2(Q19, sizeof Q19);
    run_for(2 * MS);
    send2(Q07, sizeof Q07);
    run_for(200 * MS);
    CHECK(same_wire(find(from, 0x02), ERR4, 16) && count(from, 0x19) == 0,
          "0x19 pending, then a refused message: 0x02, and 19 00 never comes (§ 2.3)");
    from = nW; send2(Q07, sizeof Q07); run_for(10 * MS);
    CHECK(is_frame(find(from, 0x07), 2, E07, 35), "then the state is free: 0x07 served");
}

/* ─────────────────────────── § 2.6, § 5.4 the reply states ─────────────────────────── */

/* 0x19 and 0x1B reply late, from the lens's background task: 0x19 is ready at once, 0x1B waits for an iris
 * condition the fake replaces by iris_1b_us, and its reply keeps only bits 0-2 of offset 9 (§ 2.6, § 5.4; S5 of
 * sim/lens_std.c). While a reply is pending, 0x04 passes, init messages and the 0x0A are refused, and a refusal is
 * the only way out of a wait that never ends (§ 2.3, § 2.6). */
static void t_substates(void)
{
    static const uint8_t Q19[2] = {0x19, 0x00};
    static const uint8_t R19[2] = {0x19, 0x00};
    static const uint8_t Q1B[6] = {0x1B, 0x00, 0x20, 0x00, 0x20, 0x00};
    uint8_t r1b[11];
    uint64_t t_f;
    size_t from;
    long i;
    printf("§ 2.6, § 5.4 the reply states: ready (0x19), pending (0x1B)\n");
    for (int v = 0; v < 2; v++) {             /* defer_us [ASSUMED]: two values */
        params();
        P.defer_us = v ? 5 * MS : 500;
        power_up();
        from = nW;
        send2(Q19, sizeof Q19);
        t_f = now;
        run_for(30 * MS);
        i = find(from, 0x19);
        CHECK(is_frame(i, 2, R19, 2) && W[i].t_up == t_f + P.loop_us + P.defer_us,
              "0x19: reply ready, 19 00 from the background task, defer_us later (§ 2.6, § 5.4)");
        from = nW; send2(Q07, sizeof Q07); run_for(10 * MS);
        CHECK(is_frame(find(from, 0x07), 2, E07, 35), "the deferred reply sent, the state is free: the init is accepted");
    }
    params();
    P.defer_us = 20 * MS;
    power_up();
    vd(16667);
    quiet();
    from = nW;
    send2(Q19, sizeof Q19);
    run_for(1 * MS);
    send2(Q04, sizeof Q04);
    run_for(40 * MS);
    CHECK(count(from, 0x02) == 0 && is_frame(find(from, 0x19), 2, R19, 2), "reply ready: the 0x04, unguarded, passes; 19 00 comes (§ 2.6)");
    quiet();
    from = nW;
    send2(Q19, sizeof Q19);
    run_for(1 * MS);
    send2(Q0A, sizeof Q0A);
    run_for(100 * MS);
    CHECK(same_wire(find(from, 0x02), ERR4, 16) && count(from, 0x0A) == 0 && count(from, 0x05) == 0,
          "reply ready: the 0x0A is refused, no switch to flow (§ 2.6)");
    for (int v = 0; v < 2; v++) {             /* iris_1b_us and r1b [ASSUMED]: two values each, both observed */
        static const uint8_t R1B[2][10] = {
            {1, 2, 3, 4, 5, 6, 7, 8, 9, 10},
            {0xA0, 0x0F, 0x55, 0x00, 0x7E, 0x81, 0x33, 0xC4, 0x02, 0xFD},
        };
        params();
        P.iris_1b_us = v ? 80 * MS : 30 * MS;
        memcpy(P.r1b, R1B[v], 10);
        power_up();
        from = nW;
        send2(Q1B, sizeof Q1B);
        t_f = now;
        run_for(v ? 110 * MS : 60 * MS);
        memset(r1b, 0, sizeof r1b);
        r1b[0] = 0x1B;
        memcpy(r1b + 1, R1B[v], 10);
        r1b[10] = v ? 0xFD & 7 : 10 & 7;      /* offset 9: bits 0-2 only (§ 5.4): 05, 02 */
        i = find(from, 0x1B);
        CHECK(is_frame(i, 2, r1b, 11) && W[i].t_up == t_f + P.loop_us + P.iris_1b_us + P.defer_us,
              "0x1B: pending, then ready when the condition comes, then 11 bytes (§ 5.4)");
    }
    params();
    P.iris_1b_us = UINT64_MAX;
    power_up();
    from = nW;
    send2(Q1B, sizeof Q1B);
    run_for(1000 * MS);
    CHECK(count(from, 0x1B) == 0, "0x1B whose condition never arrives: the wait lasts");
    from = nW; send2(Q07, sizeof Q07); run_for(10 * MS);
    CHECK(same_wire(find(from, 0x02), ERR4, 16), "pending: the init is refused (§ 2.6)");
    from = nW; send2(Q07, sizeof Q07); run_for(10 * MS);
    CHECK(is_frame(find(from, 0x07), 2, E07, 35), "the 0x02 reset the state to free: it is the way out of the wait (§ 2.3)");
}

/* ─────────────────────────── § 3 homing ─────────────────────────── */

static long first06(size_t from) { return find(from, 0x06); }
static uint16_t pos06(long i) { return (uint16_t)(W[i].b[8] | W[i].b[9] << 8); }

/* The 0x10 has no immediate reply: the reply state stays free until the end of the homing sets 10 00, or 10 01 on
 * failure, ready, and a 0x0A meanwhile starts the stream before that end (§ 2.6, § 3). The fake moves nothing: the
 * position jumps to home_pos when focus is part of the homing (S8 of sim/lens_std.c). A second 0x10 starts the
 * homing over; the busy wait and the wait for service follow homing_task() of sim/lens_std.c and its parameters. */
static void t_homing(void)
{
    static const uint8_t Q10[2] = {0x10, 0x1F};
    static const uint8_t Q10i[2] = {0x10, 0x04};
    uint8_t r10[2] = {0x10, 0x00};
    uint64_t t_f, t_f2, t_link;
    size_t from;
    long i;
    printf("§ 3 the homing: 10 00 / 10 01 deferred, restart, 0x0A accepted meanwhile\n");
    for (int v = 0; v < 2; v++) {             /* homing_ref_us, homing_fails, home_pos [ASSUMED]: two values */
        params();
        P.homing_ref_us = v ? 800 * MS : 300 * MS;
        P.homing_fails = v;
        P.home_pos = v ? 20000 : 17000;
        power_up();
        from = nW;
        send2(Q10, sizeof Q10);
        t_f = now;
        run_for(50 * MS);
        CHECK(count(from, 0x10) == 0 && count(from, 0x02) == 0, "0x10: no immediate reply (§ 3)");
        send2(Q07, sizeof Q07);
        run_for(20 * MS);
        CHECK(is_frame(find(from, 0x07), 2, E07, 35), "during the homing the state stays free: the 0x07 is served (§ 3)");
        run_for(P.homing_ref_us + 50 * MS);
        r10[1] = v ? 0x01 : 0x00;
        i = find(from, 0x10);
        CHECK(is_frame(i, 2, r10, 2) && W[i].t_up == t_f + P.loop_us + P.homing_ref_us + P.defer_us,
              "end of the homing: 0x10 reply ready, then 10 %02X (§ 3)", r10[1]);
        to_flow();
        i = first06(nW > 4 ? nW - 4 : 0);
        CHECK(i >= 0 && pos06(i) == P.home_pos && (W[i].b[6] & 7) == 2,
              "after the homing: position home_pos, module referenced, 0x06 offset 0 bits 0-2 = 2 (§ 2.5)");
    }
    /* homing of the iris alone (bit 2): the focus does not move */
    params();
    P.homing_ref_us = 100 * MS;
    P.home_pos = 20000;
    power_up();
    send2(Q10i, sizeof Q10i);
    run_for(300 * MS);
    to_flow();
    i = first06(nW > 4 ? nW - 4 : 0);
    CHECK(i >= 0 && pos06(i) == 16384 && (W[i].b[6] & 7) == 2, "0x10 04: homing of the iris alone, position unchanged");
    /* 0x0A during homing: the flow before the end, 10 00 in the middle of the flow */
    params();
    P.homing_ref_us = 400 * MS;
    power_up();
    vd(16667);
    quiet();
    from = nW;
    send2(Q10, sizeof Q10);
    run_for(50 * MS);
    quiet();
    send2(Q0A, sizeof Q0A);
    run_for(100 * MS);
    CHECK(count(from, 0x0A) == 1 && count(from, 0x05) >= 3 && count(from, 0x10) == 0,
          "0x0A during the homing: accepted, the flow starts before the end (§ 3)");
    run_for(400 * MS);
    CHECK(count(from, 0x10) == 1, "then 10 00 arrives in flow");
    /* a 0x10 during a homing restarts it from its first step (§ 3) */
    params();
    P.homing_ref_us = 300 * MS;
    power_up();
    from = nW;
    send2(Q10, sizeof Q10);
    run_for(200 * MS);
    send2(Q10, sizeof Q10);
    t_f2 = now;
    run_for(500 * MS);
    i = find(from, 0x10);
    CHECK(count(from, 0x10) == 1 && i >= 0 && W[i].t_up == t_f2 + P.loop_us + P.homing_ref_us + P.defer_us,
          "0x10 restarted: a single reply, homing_ref_us after the second");
    /* step 3 blocks the background loop: nothing is processed meanwhile */
    for (int v = 0; v < 2; v++) {             /* homing_busy_us [ASSUMED]: two values */
        params();
        P.homing_busy_us = v ? 40 * MS : 5 * MS;
        power_up();
        send2(Q10, sizeof Q10);
        t_f = now;
        run_for(1 * MS);
        from = nW;
        send2(Q07, sizeof Q07);
        run_for(100 * MS);
        i = find(from, 0x07);
        CHECK(is_frame(i, 2, E07, 35) && W[i].t_up == t_f + P.loop_us + P.homing_busy_us,
              "a 0x07 received during the busy wait is handled only at its end (§ 3)");
    }
    /* the first step waits for entry into service (§ 3) */
    for (int v = 0; v < 2; v++) {             /* service_us [ASSUMED]: two values */
        params();
        P.service_us = v ? 200 * MS : 20 * MS;
        P.homing_ref_us = 100 * MS;
        fresh();
        lstd_power(&L, now, true);
        run_for(P.boot_us + 1 * MS);
        body_cs(true);
        run_for(P.hs_us + 1 * MS);
        body_cs(false);
        t_link = now;
        from = nW;
        send2(Q10, sizeof Q10);
        run_for(P.service_us + 300 * MS);
        i = find(from, 0x10);
        CHECK(i >= 0 && W[i].t_up == t_link + P.service_us + P.homing_ref_us + P.defer_us,
              "0x10 before entering service: the homing waits service_us (step 0)");
    }
}

/* ─────────────────────────── § 4 focus ─────────────────────────── */

static void send1d(uint16_t value, uint8_t flags)
{
    uint8_t m[5] = {0x1D, (uint8_t)value, (uint8_t)(value >> 8), 0x00, flags};
    quiet();
    send2(m, sizeof m);
}

/* The acks that follow the 40-byte 0x06 in frame W[i] (§ 4.4): their byte count. */
static size_t tail06(long i) { return i >= 0 && W[i].n > 48 ? W[i].n - 48u : 0; }

/* The first 0x06 since `from` carrying the ack `type`, -1 otherwise; *nack = the number of such 0x06. */
static long ack06(size_t from, uint8_t type, size_t *nack)
{
    long first = -1;
    size_t n = 0;
    for (size_t i = from; i < nW; i++) {
        if (W[i].n <= 5 || W[i].b[5] != 0x06) continue;
        for (size_t k = 0; k + 1 < tail06((long)i); k += 2) {
            if (W[i].b[5 + 40 + k] == type) {
                if (first < 0) first = (long)i;
                n++;
            }
        }
    }
    if (nack) *nack = n;
    return first;
}

static uint8_t ackval(long i, uint8_t type)
{
    for (size_t k = 0; k + 1 < tail06(i); k += 2)
        if (W[i].b[5 + 40 + k] == type) return W[i].b[5 + 40 + k + 1];
    return 0xEE;
}

static void focus_setup(void)
{
    power_up();
    to_flow();
}

/* Lens left powered, in flow (board's mask), initial position given. */
static void powered_flow(int32_t pos)
{
    P.initial_position = pos;
    fresh();
    lstd_start_powered(&L, now, true, Q0A + 1);
    vd(16667);
    run_for(100 * MS);
    quiet();
}

/* The board drives focus with 1D lo hi 00 00, absolute steps (§ 8). The job runs to a target clamped silently into
 * the lens's bounds, ends without moving at a hard stop or a soft limit, and is acknowledged once after a 0x06, the
 * last 0x1D's ack replacing earlier ones and a 0x1C erasing it (§ 4.2 to § 4.5), so 1D 00 alone does not prove
 * arrival (§ 4.3). What the fake does not model is counted or out of model (S3, S6, S8 of sim/lens_std.c). */
static void t_focus(void)
{
    uint8_t m[42];
    size_t from, n;
    long i, j;
    printf("§ 4 focus by 0x1D: motion, clamping, units, acks, evictions, end stops\n");
    for (int v = 0; v < 2; v++) {             /* steps_per_s [ASSUMED]: two values */
        params();
        P.steps_per_s = v ? 5000 : 20000;
        focus_setup();
        from = nW;
        send1d(20000, 0x00);
        run_for(1500 * MS);
        i = ack06(from, 0x1D, &n);
        e06(m, 0x01, 0x00, 20000);
        m[40] = 0x1D; m[41] = 0x00;
        CHECK(n == 1 && is_frame(i, 1, m, 42),
              "1D absolute 20000: a single ack, 1D 00 after the 0x06 in the same frame, position 20000 (§ 4.4)");
        {
            size_t moving06 = 0, moving05 = 0;
            for (size_t k = from; k < nW; k++) {
                if (W[k].n > 7 && W[k].b[5] == 0x06 && W[k].b[7] == 0x02) moving06++;
                if (W[k].n > 28 && W[k].b[5] == 0x05 && W[k].b[28] == 0xC0) moving05++;
            }
            /* 3616 steps: 181 ms at 20 000 steps/s (10 to 12 frames), 723 ms at 5000 (43 to 45) */
            CHECK(v ? (moving06 >= 42 && moving06 <= 45) : (moving06 >= 10 && moving06 <= 12),
                  "moving: 0x06 offset 1 bit 1 (increasing direction) over %zu frames (§ 2.5)", moving06);
            CHECK(moving05 == moving06, "0x05 offset 22: bits 6 (moving) and 7 (in service) on the same frames (§ 2.5)");
        }
        j = i - 2 >= 0 ? find((size_t)(i - 2), 0x06) : -1;
        CHECK(j >= 0 && j < i && pos06(j) < 20000 && W[j].b[7] == 0x02, "the 0x06 before the ack: still moving");
    }
    /* clamping of the target into [lim_low, lim_high], silently (§ 4.3) */
    for (int v = 0; v < 2; v++) {             /* lim_high [I]: two values */
        params();
        P.lim_high = v ? 21000 : 22743;
        focus_setup();
        from = nW;
        send1d(30000, 0x00);
        run_for(800 * MS);
        i = ack06(from, 0x1D, &n);
        CHECK(n == 1 && ackval(i, 0x1D) == 0x00 && pos06(i) == P.lim_high,
              "target 30000: clamped to the bound %u, 1D 00 (§ 4.3)", P.lim_high);
        CHECK(i >= 0 && (W[i].b[6] & 0x08) == (v ? 0 : 0x08),
              "0x06 offset 0 bit 3: high software limit reached only if the bound reaches it");
    }
    for (int v = 0; v < 2; v++) {             /* lim_low [I]: two values; low software limit below the bound */
        params();
        P.lim_low = v ? 16000 : 15500;
        P.soft_low = 15100;
        focus_setup();
        from = nW;
        send1d(10000, 0x00);
        run_for(800 * MS);
        i = ack06(from, 0x1D, &n);
        CHECK(n == 1 && ackval(i, 0x1D) == 0x00 && pos06(i) == P.lim_low && (W[i].b[6] & 0x10) == 0,
              "target 10000: clamped to the low bound %u, 1D 00, outside the software limit (§ 4.3)", P.lim_low);
    }
    /* refused units: 1D 01, no motion (§ 4.2) */
    {
        static const struct { uint16_t value; uint8_t flags; uint8_t ack; const char *why; } U[] = {
            {20000, 0x01, 0x01, "absolute, unit 1: refused"},
            {20000, 0x02, 0x01, "absolute, unit 2: refused"},
            {100, 0x05, 0x01, "relative, unit 1: refused"},
            {100, 0x07, 0x01, "relative, unit 3: refused"},
            {0, 0x05, 0x00, "zero relative, unit 1: no decoding, no error (§ 4.2)"},
        };
        for (size_t u = 0; u < sizeof U / sizeof U[0]; u++) {
            params();
            focus_setup();
            from = nW;
            send1d(U[u].value, U[u].flags);
            run_for(200 * MS);
            i = ack06(from, 0x1D, &n);
            CHECK(n == 1 && ackval(i, 0x1D) == U[u].ack && pos06(i) == 16384, "%s: 1D %02X, position unchanged", U[u].why, U[u].ack);
        }
    }
    /* relative in steps, signed (§ 4.2) */
    params();
    focus_setup();
    send1d(1000, 0x04);
    run_for(300 * MS);
    from = nW;
    send1d(0xFE0C, 0x04);                     /* -500 */
    run_for(300 * MS);
    i = ack06(from, 0x1D, &n);
    CHECK(n == 1 && pos06(i) == 16884, "relative +1000 then -500: 16884 (%u)", i >= 0 ? pos06(i) : 0);
    /* evictions (§ 4.4) */
    params();
    focus_setup();
    from = nW;
    send1d(20000, 0x00);
    run_for(30 * MS);
    send1d(18000, 0x00);
    run_for(500 * MS);
    i = ack06(from, 0x1D, &n);
    CHECK(n == 1 && ackval(i, 0x1D) == 0x00 && pos06(i) == 18000, "1D then 1D: a single ack, the last one's (§ 4.4)");
    params();
    focus_setup();
    from = nW;
    send1d(20000, 0x00);
    run_for(40 * MS);
    quiet();
    send2(Q1C, sizeof Q1C);
    run_for(300 * MS);
    ack06(from, 0x1D, &n);
    i = ack06(from, 0x1C, NULL);
    CHECK(n == 0 && i >= 0 && ackval(i, 0x1C) == 0x01, "1D then 1C: the 1D has no ack, the 1C has 1C 01 (§ 4.4, § 4.5)");
    CHECK(i >= 0 && pos06(i) > 16384 && pos06(i) < 20000 && lstd_position(&L) == pos06(i),
          "the 1C stops the motor on the way (§ 4.1, § 4.5)");
    {
        static const uint8_t c1d[] = {0x1C, 0x1D, 0x20, 0x4E, 0x00, 0x00};
        size_t n1c;
        params();
        focus_setup();
        from = nW;
        quiet();
        send2(c1d, sizeof c1d);
        run_for(500 * MS);
        i = ack06(from, 0x1D, &n);
        ack06(from, 0x1C, &n1c);
        CHECK(n == 1 && n1c == 0 && pos06(i) == 20000, "1C then 1D in one frame: the 1C's ack is erased by the 1D (§ 4.4)");
    }
    params();
    focus_setup();
    from = nW;
    quiet();
    send2(Q1C, sizeof Q1C);
    run_for(100 * MS);
    i = ack06(from, 0x1C, &n);
    e06(m, 0x11, 0x00, 16384);
    m[40] = 0x1C; m[41] = 0x01;
    CHECK(n == 1 && is_frame(i, 1, m, 42), "0x1C at rest: 1C 01 after the 0x06 (§ 4.4)");
    /* hard end stops: inside the zone, a 0x1D finishes without moving, whatever the direction (§ 4.3) */
    for (int v = 0; v < 2; v++) {             /* hard_low, hard_high [I]: two values each */
        params();
        P.hard_low = v ? 15500 : 15027;
        P.hard_high = v ? 24000 : 24216;
        powered_flow(15300);                  /* in the low zone if hard_low = 15500 */
        from = nW;
        send1d(20000, 0x00);
        run_for(800 * MS);
        i = ack06(from, 0x1D, &n);
        CHECK(n == 1 && ackval(i, 0x1D) == 0x00 && pos06(i) == (v ? 15300 : 20000),
              "position 15300, low end stop %u: %s", P.hard_low, v ? "1D 00 without moving" : "outside the zone, the job runs");
        CHECK(i >= 0 && (W[i].b[6] & 0x40) == (v ? 0x40 : 0), "0x06 offset 0 bit 6: low hard end-stop zone (§ 2.5)");
        powered_flow(24100);                  /* in the high zone if hard_high = 24000 */
        from = nW;
        send1d(17000, 0x00);
        run_for(800 * MS);
        i = ack06(from, 0x1D, &n);
        CHECK(n == 1 && ackval(i, 0x1D) == 0x00 && pos06(i) == (v ? 24100 : 17000),
              "position 24100, high end stop %u, target inward: %s", P.hard_high, v ? "1D 00 without moving" : "runs");
        CHECK(i >= 0 && (W[i].b[6] & 0x20) == (v ? 0x20 : 0), "0x06 offset 0 bit 5: high hard end-stop zone (§ 2.5)");
    }
    /* software limit: already at the limit, target beyond -> finished without motion (§ 4.3) */
    for (int v = 0; v < 2; v++) {             /* soft_margin [ASSUMED]: two values */
        params();
        P.lim_high = 30000;
        P.soft_margin = v ? 100 : 0;
        powered_flow(22643);
        from = nW;
        send1d(24000, 0x00);
        run_for(800 * MS);
        i = ack06(from, 0x1D, &n);
        CHECK(n == 1 && (v ? pos06(i) == 22643 : pos06(i) > 22643),
              "position 22643, limit 22743, margin %u: %s", P.soft_margin, v ? "at the limit, finished without moving" : "the job advances");
    }
    /* the same on the low side: already at the low limit, target below -> finished without motion (§ 4.3) */
    for (int v = 0; v < 2; v++) {             /* soft_margin [ASSUMED]: two values */
        params();
        P.lim_low = 10000;
        P.soft_margin = v ? 100 : 0;
        powered_flow(16484);
        from = nW;
        send1d(15500, 0x00);
        run_for(800 * MS);
        i = ack06(from, 0x1D, &n);
        CHECK(n == 1 && ackval(i, 0x1D) == 0x00 && (v ? pos06(i) == 16484 : pos06(i) < 16484),
              "position 16484, low limit 16384, margin %u: %s", P.soft_margin, v ? "at the limit, finished without moving" : "the job goes down");
    }
    /* soft_low / soft_high [ASSUMED], two values: published in the 0x06, offsets 7-10 (§ 2.5) */
    for (int v = 0; v < 2; v++) {
        params();
        P.soft_low = v ? 16000 : 16384;
        P.soft_high = v ? 23000 : 22743;
        powered_flow(18000);
        i = find(nW > 3 ? nW - 3 : 0, 0x06);
        e06(m, 0x02, 0x00, 18000);
        CHECK(is_frame(i, 1, m, 40), "0x06: software limits %u / %u at offsets 7-10", P.soft_low, P.soft_high);
    }
    /* initial_position [ASSUMED], two values: the position published before any motion */
    for (int v = 0; v < 2; v++) {
        params();
        powered_flow(v ? 21000 : 18000);
        i = find(nW > 3 ? nW - 3 : 0, 0x06);
        CHECK(i >= 0 && pos06(i) == (v ? 21000 : 18000), "initial position published");
    }
    /* § 2.4, § 4.4: a 0x0A during motion does not cancel the work; the ack waits for the flow */
    params();
    focus_setup();
    from = nW;
    send1d(20000, 0x00);
    run_for(40 * MS);
    quiet();
    send2(Q0A, sizeof Q0A);
    run_for(600 * MS);
    ack06(from, 0x1D, &n);
    CHECK(n == 0, "0x0A during the 1D: init phase, no more 0x06, the ack does not go out");
    quiet();
    send2(Q0A, sizeof Q0A);
    run_for(100 * MS);
    i = ack06(from, 0x1D, &n);
    CHECK(n == 1 && pos06(i) == 20000, "back in flow: the first 0x06 carries 1D 00 (§ 4.4 [I])");
    /* what the model does not follow: counted or out of model */
    params();
    focus_setup();
    from = nW;
    send1d(0x0700, 0x03);                     /* absolute, unit 3 (Sony distance, § 4.2) */
    run_for(300 * MS);
    ack06(from, 0x1D, &n);
    CHECK(lstd_unmodelled(&L, 0x1D) == 1 && n == 0 && lstd_position(&L) == 16384, "1D in unit 3: not modelled (S6)");
    params();
    P.homing_ref_us = 500 * MS;
    power_up();
    vd(16667);
    send2((const uint8_t[]){0x10, 0x1F}, 2);
    run_for(20 * MS);
    quiet();
    send2(Q0A, sizeof Q0A);
    run_for(50 * MS);
    send1d(20000, 0x00);
    run_for(50 * MS);
    CHECK(lstd_out_of_model(&L), "1D during a homing: out of model (§ 3, not established)");
}

/* ─────────────────────────── § 8 the lens left powered ─────────────────────────── */

/* A lens left powered in stream while the board restarts refuses the init with a 0x02 and keeps streaming; a lone
 * 0x0A, the board's soft reset, returns it to init, where the init is served, and the stream layout of the first
 * 0x0A stays (§ 2.2, § 2.4, § 8). A lens left powered in init serves the init at once. */
static void t_stayed_powered(void)
{
    static const uint8_t R0A[17] = {0x0A, 0xFF, 0x7F, 0, 0, 0, 0, 0, 0, 0x3F};
    static const uint8_t Q0Ab[17] = {0x0A, 0xFF, 0xFF, 0x03, 0, 0, 0, 0, 0, 0xFF};
    static const uint8_t errc1[16] = {0xF0, 0x10, 0x00, 0x03, 0x00, 0x02, 0x01, 0xFF, 0x04, 0, 0, 0, 0, 0x19, 0x01, 0x55};
    uint8_t m05[97], m06[40];
    size_t from;
    printf("§ 8 the lens left powered, in flow\n");
    params();
    powered_flow(16384);
    from = nW;
    run_for(100 * MS);
    CHECK(count(from, 0x05) >= 5 && count(from, 0x06) >= 5, "left in flow: the flow continues");
    quiet();
    from = nW;
    send2(Q01, sizeof Q01);
    run_for(50 * MS);
    CHECK(same_wire(find(from, 0x02), ERR4, 16) && count(from, 0x01) == 0 && count(from, 0x05) >= 2,
          "0x01: 02 02 FF 04, and the flow continues (§ 8, § 2.3)");
    quiet();
    from = nW;
    send2(Q0A, sizeof Q0A);
    run_for(100 * MS);
    CHECK(is_frame(find(from, 0x0A), 2, R0A, 17) && count(from, 0x05) <= 1, "end-of-init 0x0A: init phase, the flow stops (§ 8, § 2.4)");
    from = nW;
    send(1, 0x07, Q03, sizeof Q03);
    run_for(10 * MS);
    send(1, 0x07, Q04, sizeof Q04);
    run_for(10 * MS);
    CHECK(same_wire(find(from, 0x02), errc1, 16) && count(from, 0x02) == 1,
          "then the 0x03 gets a 0x02, the 0x04 passes (§ 2.2)");
    from = nW;
    send2(Q01, sizeof Q01);
    run_for(10 * MS);
    CHECK(is_frame(find(from, 0x01), 2, E01, 33), "in init phase: the init is accepted (§ 8, back to nominal)");
    quiet();
    from = nW;
    send2(Q0Ab, sizeof Q0Ab);
    run_for(100 * MS);
    e05(m05, false, true);
    e06(m06, 0x12, 0x00, 16384);
    CHECK(count(from, 0x0A) == 1 && is_frame(find(from, 0x05), 1, m05, 97) && is_frame(find(from, 0x06), 1, m06, 40),
          "second 0x0A: flow, layout kept from the first 0x0A (97 and 40 bytes), despite the new mask");
    /* left powered in init phase: the init passes from the first message */
    params();
    fresh();
    lstd_start_powered(&L, now, false, Q0A + 1);
    run_for(10 * MS);
    from = nW;
    send2(Q07, sizeof Q07);
    run_for(10 * MS);
    CHECK(is_frame(find(from, 0x07), 2, E07, 35), "left powered in init phase: 0x07 served");
}

/* ─────────────────────────── § 2.3 the corrupted frame ─────────────────────────── */

/* A frame with a bad end byte, start byte or checksum gets a 0x02 of code 1, 2 or 3, class and type FF, and loses a
 * pending deferred reply; the next frame is served without resynchronisation (§ 2.3). The lens takes a frame's
 * length from its length field, not from the bytes received (physical layer at the head of sim/lens_std.c). */
static void t_corrupt(void)
{
    uint8_t f[64];
    size_t n, from;
    static const uint8_t Q19[2] = {0x19, 0x00};
    static const uint8_t short07[10] = {0xF0, 0x0C, 0x00, 0x02, 0x00, 0x07, 0x00, 0x15, 0x00, 0x55};
    static const uint8_t len5[5] = {0xF0, 0x05, 0x00, 0x02, 0x00};
    printf("§ 2.3 the corrupted frame\n");
    params();
    power_up();
    n = encode(2, 0, Q07, sizeof Q07, f);
    f[n - 1] = 0x54;
    from = nW; send_raw(f, n); run_for(10 * MS);
    CHECK(same_wire(find(from, 0x02), ERR1, 16) && count(from, 0x07) == 0, "end ≠ 55: 02 FF FF 01 (§ 2.3)");
    n = encode(2, 0, Q07, sizeof Q07, f);
    f[0] = 0xF1;
    from = nW; send_raw(f, n); run_for(10 * MS);
    CHECK(same_wire(find(from, 0x02), ERR2, 16), "start ≠ F0: 02 FF FF 02 (§ 2.3)");
    n = encode(2, 0, Q07, sizeof Q07, f);
    f[n - 3] ^= 0x01;
    from = nW; send_raw(f, n); run_for(10 * MS);
    CHECK(same_wire(find(from, 0x02), ERR3, 16), "bad checksum: 02 FF FF 03 (§ 2.3)");
    from = nW; send2(Q07, sizeof Q07); run_for(10 * MS);
    CHECK(is_frame(find(from, 0x07), 2, E07, 35), "the next frame is processed normally, without resynchronisation");
    /* a frame shorter than its length field: its end is read from the ring buffer (§ 2.8) */
    from = nW; send_raw(short07, sizeof short07); run_for(10 * MS);
    CHECK(same_wire(find(from, 0x02), ERR1, 16), "10 bytes received, length 12: the last 2 are the ring buffer's zeros, code 1");
    /* a deferred reply lost (§ 2.3) */
    params();
    P.defer_us = 20 * MS;
    power_up();
    from = nW;
    send2(Q19, sizeof Q19);
    run_for(1 * MS);
    n = encode(2, 0, Q07, sizeof Q07, f);
    f[n - 3] ^= 0x01;
    send_raw(f, n);
    run_for(100 * MS);
    CHECK(same_wire(find(from, 0x02), ERR3, 16) && count(from, 0x19) == 0, "0x19 pending then a corrupted frame: 19 00 lost");
    /* a length shorter than the envelope: the dispatcher would read outside the frame */
    params();
    power_up();
    send_raw(len5, sizeof len5);
    run_for(10 * MS);
    CHECK(lstd_out_of_model(&L), "length 5: out of model");
}

/* ─────────────────────────── physical layer ─────────────────────────── */

/* The transmit rules of § 2.8 and of the physical layer at the head of sim/lens_std.c: a queued frame leaves only
 * once LENS_CS has been low for more than 500 µs and BODY_CS for more than 50 µs; the queue holds one frame, which a
 * later one replaces; every received byte is stored whatever BODY_CS, and the BODY_CS falling edge closes the frame. */
static void t_phy(void)
{
    uint64_t t_f, t_l;
    size_t from;
    long i, j;
    printf("physical layer: LENS_CS, BODY_CS, transmit delays\n");
    for (int v = 0; v < 2; v++) {             /* lens_cs_lead_us, lens_cs_tail_us [ASSUMED]: two values */
        params();
        P.lens_cs_lead_us = v ? 20 : 60;
        P.lens_cs_tail_us = v ? 300 : 0;
        power_up();
        from = nW;
        send2(Q07, sizeof Q07);
        run_for(10 * MS);
        i = find(from, 0x07);
        CHECK(i >= 0 && W[i].t_first - W[i].t_up == P.lens_cs_lead_us + P.byte_us,
              "LENS_CS raised, lead_us, then the first byte (§ 2.8)");
        CHECK(i >= 0 && W[i].t_last - W[i].t_first == 42 * P.byte_us, "43 bytes, one every byte_us");
        CHECK(i >= 0 && W[i].t_down - W[i].t_last == P.lens_cs_tail_us, "LENS_CS lowered again tail_us after the last byte (§ 2.8)");
    }
    for (int v = 0; v < 2; v++) {             /* loop_us, tx_poll_us [ASSUMED]: two values */
        params();
        P.loop_us = v ? 3000 : 500;
        P.tx_poll_us = v ? 100 : 0;
        power_up();
        from = nW;
        send2(Q07, sizeof Q07);
        t_f = now;
        run_for(10 * MS);
        i = find(from, 0x07);
        CHECK(i >= 0 && W[i].t_up == t_f + P.loop_us + P.tx_poll_us, "reply: loop_us after BODY_CS low, plus tx_poll_us");
    }
    params();
    P.loop_us = 10;
    power_up();
    from = nW;
    send2(Q07, sizeof Q07);
    t_f = now;
    run_for(10 * MS);
    i = find(from, 0x07);
    CHECK(i >= 0 && W[i].t_up == t_f + 51, "BODY_CS low for more than 50 µs before transmitting (§ 2.8)");
    /* BODY_CS held high: the reply waits */
    params();
    power_up();
    from = nW;
    send2(Q07, sizeof Q07);
    body_cs(true);
    run_for(5 * MS);
    CHECK(count(from, 0x07) == 0 && nW == from, "BODY_CS high: LENS_CS does not rise");
    body_cs(false);
    t_l = now;
    run_for(5 * MS);
    i = find(from, 0x07);
    CHECK(i >= 0 && W[i].t_up == t_l + 51, "BODY_CS lowered again: the reply goes out 51 µs later");
    /* LENS_CS low for more than 500 µs between two frames (§ 2.8) */
    params();
    P.q06_us = P.q05_us + 100;
    power_up();
    to_flow();
    from = nW;
    run_for(40 * MS);
    i = find(from, 0x05);
    j = i >= 0 ? find((size_t)i, 0x06) : -1;
    CHECK(i >= 0 && j == i + 1 && W[j].t_up == W[i].t_down + 501,
          "0x06 queued during the transmission of the 0x05: it goes out 501 µs after LENS_CS drops");
    /* a single queued frame: BODY_CS high across both enqueues, the 0x05 is replaced by the 0x06 */
    params();
    power_up();
    to_flow();
    until(vd_next);
    body_cs(true);
    from = nW;
    {
        uint32_t before = L.replaced;
        run_for(P.q06_us + 1 * MS);
        body_cs(false);
        run_for(5 * MS);
        CHECK(count(from, 0x05) == 0 && count(from, 0x06) == 1 && L.replaced == before + 1,
              "BODY_CS high during both queuings: the 0x05 is replaced, only the 0x06 goes out (§ 2.8)");
    }
    /* bytes received with BODY_CS low: stored anyway, the frame is closed at the next falling edge */
    params();
    power_up();
    {
        uint8_t f[16];
        size_t n = encode(2, 0, Q07, sizeof Q07, f);
        for (size_t k = 0; k < n; k++) {
            run_for(14);
            lstd_byte(&L, now, f[k]);
        }
        run_for(1 * MS);
        from = nW;
        CHECK(count(from, 0x07) == 0, "BODY_CS low: nothing is dispatched without a falling edge");
        run_for(20);
        body_cs(true);
        run_for(20);
        body_cs(false);
        run_for(10 * MS);
        CHECK(is_frame(find(from, 0x07), 2, E07, 35), "the bytes are stored; the falling edge closes the frame (§ 2.8)");
    }
}

/* ─────────────────────────── faults ─────────────────────────── */

/* Each fault of lstd_faults_t (sim/lens_std.h) acts exactly as declared and on nothing else: silent removes every
 * frame, delay_us and truncate_after touch only class 2 and 3 frames and leave the stream whole, and frozen_position
 * keeps the motor driven and published moving without ever arriving, so the 0x1D gets no ack. */
static void t_faults(void)
{
    uint64_t t_f;
    size_t from;
    long i;
    printf("faults sent: mute, delay, truncated frame, frozen position\n");
    params();
    power_up();
    L.f.silent = true;
    from = nW;
    send2(Q07, sizeof Q07);
    run_for(20 * MS);
    CHECK(nW == from && L.silenced == 1, "mute: neither LENS_CS nor byte");
    params();
    power_up();
    L.f.delay_us = 10 * MS;
    from = nW;
    send2(Q07, sizeof Q07);
    t_f = now;
    run_for(30 * MS);
    i = find(from, 0x07);
    CHECK(is_frame(i, 2, E07, 35) && W[i].t_up == t_f + P.loop_us + 10 * MS, "delay: the reply goes out 10 ms later");
    to_flow();
    until(vd_next);
    t_f = now;
    from = nW;
    run_for(10 * MS);
    i = find(from, 0x05);
    CHECK(i >= 0 && W[i].t_up == t_f + P.q05_us, "delay: the flow (class 1) is not delayed");
    params();
    power_up();
    L.f.truncate_after = 10;
    from = nW;
    send2(Q07, sizeof Q07);
    run_for(20 * MS);
    {
        static const uint8_t cut[10] = {0xF0, 0x2B, 0x00, 0x02, 0x00, 0x07, 0x01, 0x03, 0x70, 0x00};
        CHECK(same_wire((long)from, cut, 10), "truncated frame: the first 10 bytes of the reply, then LENS_CS low");
    }
    to_flow();
    i = find(nW > 4 ? nW - 4 : 0, 0x05);
    CHECK(i >= 0 && W[i].n == 105, "truncated frame: the flow (class 1) stays whole");
    params();
    focus_setup();
    L.f.frozen_position = true;
    from = nW;
    send1d(20000, 0x00);
    run_for(500 * MS);
    {
        size_t n;
        ack06(from, 0x1D, &n);
        i = find(nW > 4 ? nW - 4 : 0, 0x05);
        CHECK(n == 0 && lstd_position(&L) == 16384 && i >= 0 && W[i].b[28] == 0xC0,
              "frozen position: the motor is commanded, published moving, never arrives: no ack");
    }
}

/* ─────────────────────────── what the model does not follow ─────────────────────────── */

/* What the fake does not serve must show, never pass for lens behaviour (head of sim/lens_std.h): a type accepted
 * but not served is counted unmodelled when it changes nothing the body sees, out of model otherwise (0x0C, § 5.3;
 * a message read past the frame end, § 2.2), and 0x14 leaves the application until power is cut (§ 6.1). */
static void t_unmodelled(void)
{
    static const uint8_t Q26[2] = {0x26, 0x00};
    static const uint8_t Q0C[2] = {0x0C, 0x00};
    static const uint8_t Q14[16] = {0x14};
    static const uint8_t Q10b[2] = {0x10, 0x01};
    static const uint8_t half07[1] = {0x07};
    size_t from;
    printf("not modelled, blocked, out of model\n");
    params();
    power_up();
    from = nW;
    send2(Q26, sizeof Q26);
    run_for(20 * MS);
    CHECK(lstd_unmodelled(&L, 0x26) == 1 && nW == from, "0x26 accepted in init phase: not modelled, no reply or 0x02");
    send2(Q10b, sizeof Q10b);
    run_for(20 * MS);
    CHECK(lstd_unmodelled(&L, 0x10) == 1, "0x10 bit 0: the method of module 3 is not modelled");
    params();
    power_up();
    send2(Q0C, sizeof Q0C);
    run_for(20 * MS);
    CHECK(lstd_out_of_model(&L), "0x0C: baud rate change, out of model");
    params();
    power_up();
    send2(half07, sizeof half07);
    run_for(20 * MS);
    CHECK(lstd_out_of_model(&L), "single-byte 0x07: the tiling overflows, out of model");
    params();
    power_up();
    send2(Q14, sizeof Q14);
    run_for(20 * MS);
    from = nW;
    send2(Q07, sizeof Q07);
    run_for(20 * MS);
    CHECK(lstd_blocked(&L) && nW == from, "0x14: the lens leaves the application and no longer replies (§ 6.1)");
    lstd_power(&L, now, false);
    run_for(10 * MS);
    lstd_power(&L, now, true);
    run_for(P.boot_us + 1 * MS);
    body_cs(true);
    run_for(P.hs_us + 1 * MS);
    body_cs(false);
    run_for(10 * MS);
    from = nW;
    send2(Q07, sizeof Q07);
    run_for(20 * MS);
    CHECK(!lstd_blocked(&L) && is_frame(find(from, 0x07), 2, E07, 35), "cut and power-on again: served again");
}

int main(void)
{
    t_power_on();
    t_init_replies();
    t_one_pointer();
    t_0a();
    t_flow();
    t_refusal();
    t_substates();
    t_homing();
    t_focus();
    t_stayed_powered();
    t_corrupt();
    t_phy();
    t_faults();
    t_unmodelled();
    printf("fake standard lens: %d checks, %d failure(s)\n", checks, fails);
    return fails ? 1 : 0;
}
