/* The test of the transmit interlock: the real components/bench_core/bench_core.c, on top of a PHY that records what
 * it is made to send. Run by 4_Firmware/run.sh (CI job `firmware`); each check is held by a mutation.
 *
 * The expected list is written here by hand, not read from the code under judgement: the types from
 * 7_Docs/PROTOCOL.md § 1 (rule 7) and 7_Docs/E-Mount/samyang.md § 7.4, their sizes from the body's messages,
 * 7_Docs/E-Mount/protocol.md § 4.1; the subcommands of channel 0x40 from samyang.md § 6.3 and § 6.6; the Custom switch
 * exception, for the declared Samyang AF 135 only, from samyang.md § 6.3 and § 7.4, judged by t_custom135. The writes
 * the list keeps from the lens are mapped in samyang.md § 7.2.
 * Each type passes at its size, and at no other; each type outside the list is refused at every size; the 65536
 * subcommands of channel 0x40 are judged, Samyang recognised or not; each refusal returns E_FORBIDDEN, sends nothing
 * and increments the counter (bsk_bench_core.h, bsk_bench_send). */
#include <stdio.h>
#include <string.h>

#include "bsk_bench_core.h"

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

/* ─────────────────── the PHY under bench_core: it records, it returns what it is told ─────────────────── */

static unsigned sent;
static bsk_frame_t last;
static bsk_err_t phy_rc = E_OK;

bsk_err_t bsk_phy_send(const bsk_frame_t *f)
{
    sent++;
    last = *f;
    return phy_rc;
}

/* ─────────────────────────── the list, by hand ─────────────────────────── */

static const struct { uint8_t type, size; } LISTED[] = {
    {0x01, 33}, {0x03, 21}, {0x04, 14}, {0x07, 2}, {0x08, 9}, {0x09, 5}, {0x0A, 17},
    {0x0B, 3},  {0x0D, 2},  {0x10, 2},  {0x1C, 1}, {0x1D, 5}, {0x3F, 2},
};
#define N_LISTED (sizeof LISTED / sizeof LISTED[0])
#define SVC_LEN 19

static int listed_size(uint8_t t)
{
    for (size_t i = 0; i < N_LISTED; i++)
        if (LISTED[i].type == t) return LISTED[i].size;
    return 0;
}

static bool svc_listed(uint8_t main, uint8_t sub)
{
    return (main == 'V' && sub == 0x00) || (main == 'F' && (sub == 0xFA || sub == 0xFB || sub == 0x32)) ||
           (main == 'M' && (sub == 0x00 || sub == 0x31));
}

/* A class 2 frame: `n` message bytes, `msg` at the head, zeros after. */
static bsk_frame_t frame(const uint8_t *msg, size_t k, size_t n)
{
    bsk_frame_t f = {.cls = 2, .seq = 0x3D, .len = (uint16_t)n};
    memset(f.msg, 0, sizeof f.msg);
    memcpy(f.msg, msg, k);
    return f;
}

/* Submits `f` for the declared lens `lens`; true if the verdict is the expected one, transmission and counter
 * included. */
static bool judged_lens(const bsk_frame_t *f, bsk_bench_lens_t lens, bool pass)
{
    unsigned s0 = sent;
    uint32_t r0 = bsk_bench_refused();
    bsk_err_t rc = bsk_bench_send(f, lens);
    if (pass)
        return rc == E_OK && sent == s0 + 1 && memcmp(&last, f, sizeof *f) == 0 && bsk_bench_refused() == r0;
    return rc == E_FORBIDDEN && sent == s0 && bsk_bench_refused() == r0 + 1;
}

/* Samyang recognised (BSK_BENCH_SAMYANG) or not (BSK_BENCH_OTHER), apart from the declared 135. */
static bool judged(const bsk_frame_t *f, bool samyang, bool pass)
{
    return judged_lens(f, samyang ? BSK_BENCH_SAMYANG : BSK_BENCH_OTHER, pass);
}

/* ─────────────────────────── the tests ─────────────────────────── */

/* Each listed type passes at its exact size only, and every other type is refused at every size, Samyang recognised
 * or not: a message of the wrong size shifts the lens's paving of the frame, and a type it has no size for blocks a
 * Samyang until its power is cut (7_Docs/E-Mount/protocol.md § 4, § 4.1; 7_Docs/PROTOCOL.md § 1 rule 7). */
static void t_types(void)
{
    printf("§ 7.1.3 each type: at its size, and at no other\n");
    for (int sy = 0; sy <= 1; sy++) {
        for (unsigned t = 0; t <= 255; t++) {
            uint8_t m = (uint8_t)t;
            int size = listed_size(m);
            unsigned bad = 0, first = 0;
            if (t == 0x40) continue;                      /* the service channel: t_service */
            for (size_t n = 1; n <= BSK_MSG_MAX; n++) {
                bsk_frame_t f = frame(&m, 1, n);
                if (!judged(&f, sy, size && (int)n == size) && bad++ == 0) first = (unsigned)n;
            }
            if (size)
                CHECK(bad == 0, "0x%02X (%d bytes), Samyang %s: %u wrong verdict(s), the first at %u bytes", t, size,
                      sy ? "recognised" : "not recognised", bad, first);
            else
                CHECK(bad == 0, "0x%02X outside the list, Samyang %s: %u size(s) pass, the first %u", t,
                      sy ? "recognised" : "not recognised", bad, first);
        }
    }
}

/* Channel 0x40 opens to a recognised Samyang only, in 19-byte messages, for 'V' 00, 'F' FA/FB/32 and 'M' 00/31, the
 * subcommands with no non-volatile write found; every other subcommand is refused, since adjustment, reset and update
 * paths can write flash or EEPROM (7_Docs/E-Mount/samyang.md § 6.1, § 6.6, § 7.2; bench_core.c, svc_allowed). */
static void t_service(void)
{
    unsigned bad_sy = 0, bad_other = 0, passed = 0;
    printf("§ 7.1.3 channel 0x40: 'V' 00, 'F' FA/FB/32, 'M' 00/31, recognised Samyang only\n");
    for (unsigned mc = 0; mc <= 255; mc++) {
        for (unsigned sc = 0; sc <= 255; sc++) {
            uint8_t m[3] = {0x40, (uint8_t)mc, (uint8_t)sc};
            bsk_frame_t f = frame(m, sizeof m, SVC_LEN);
            bool in = svc_listed((uint8_t)mc, (uint8_t)sc);
            if (!judged(&f, true, in)) {
                if (bad_sy++ == 0) printf("    Samyang recognized: %02X %02X misjudged\n", mc, sc);
            } else if (in) {
                passed++;
            }
            if (!judged(&f, false, false) && bad_other++ == 0)
                printf("    Samyang not recognized: %02X %02X passes\n", mc, sc);
        }
    }
    CHECK(bad_sy == 0 && passed == 6, "Samyang recognized: the 6 subcommands pass, the 65530 others are refused (%u wrong)",
          bad_sy);
    CHECK(bad_other == 0, "Samyang not recognized: the 65536 subcommands are refused (%u pass)", bad_other);
    {
        uint8_t v[3] = {0x40, 'V', 0x00};
        bsk_frame_t f = frame(v, sizeof v, SVC_LEN - 1);
        CHECK(judged(&f, true, false), "'V' 00 of 18 bytes: truncated, refused");
    }
}

/* A frame passes only if every one of its messages is listed: one unlisted message after listed ones (0x2F, 0x14,
 * 'X' 34) refuses the whole frame, and so do an empty frame and a length beyond msg[], which would make the barrier
 * judge bytes outside the frame (7_Docs/E-Mount/samyang.md § 7.4; protocol.md § 4, § 7.20; bsk_bench_core.h). */
static void t_frames(void)
{
    /* full:68 (0x04) followed by a 0x1D: the focus setpoint travels in the 0x04's frame (7_Docs/E-Mount/protocol.md
     * § 7.4, appended messages) */
    static const uint8_t M0401D[] = {0x04, 0x00, 0x00, 0x19, 0x83, 0x00, 0x00, 0x3D, 0x00, 0x00, 0x00, 0x01, 0x00, 0x00,
                                     0x1D, 0x00, 0x00, 0x00, 0x00};
    /* full:67: the trace carries a 0x2F after the 0x03, which is not in the list */
    static const uint8_t M032F[] = {0x03, 0xC2, 0x2E, 0x00, 0xB2, 0x11, 0xB2, 0x11, 0x1C, 0x00, 0x00, 0x06, 0x00, 0x00,
                                    0x02, 0x00, 0x02, 0x01, 0x00, 0x00, 0x00, 0x2F, 0x5F, 0x5F};
    static const uint8_t M0414[] = {0x07, 0x00, 0x14, 0x00};
    static const uint8_t M4040[] = {0x40, 'V', 0x00, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
                                    0x40, 'X', 0x34};
    bsk_frame_t f;
    printf("§ 7 frames of several messages: each type is judged\n");
    f = frame(M0401D, sizeof M0401D, sizeof M0401D);
    CHECK(judged(&f, false, true), "0x04 then 0x1D in the same frame: passes");
    f = frame(M032F, sizeof M032F, sizeof M032F);
    CHECK(judged(&f, false, false), "0x03 then 0x2F (full:67): refused");
    f = frame(M0414, sizeof M0414, sizeof M0414);
    CHECK(judged(&f, true, false), "0x07 then 0x14: refused");
    f = frame(M4040, sizeof M4040, 2 * SVC_LEN);
    CHECK(judged(&f, true, false), "'V' 00 then 'X' 34: refused");
    f = frame(M0414, 0, 0);
    CHECK(judged(&f, true, false), "frame without a message: refused");
    {
        /* a length beyond msg[]: the memory that follows holds only 0x1C (stop, 1 byte, listed), so that a
         * barrier reading beyond BSK_MSG_MAX would let it through */
        struct { bsk_frame_t f; uint8_t after[64]; } big;
        memset(&big, 0x1C, sizeof big);
        big.f.cls = 2;
        big.f.len = BSK_MSG_MAX;
        CHECK(judged(&big.f, false, true), "control: BSK_MSG_MAX 0x1C stops pass");
        big.f.len = BSK_MSG_MAX + 1;
        CHECK(judged(&big.f, false, false), "length BSK_MSG_MAX + 1, beyond msg[]: refused, counted, nothing sent");
    }
}

/* The Custom switch exception, written here by hand from 7_Docs/E-Mount/samyang.md § 6.3 and § 7.4: 'P' 0x38 with
 * a data byte 0x30 + (high << 4 | low), each position 0, 1 or 2 — the nine values below —, and 'P' 0xFA with any
 * byte except 0x53; for the declared 135 (BSK_BENCH_SAMYANG135) only. */
static const uint8_t WRITE_OK[] = {0x30, 0x31, 0x32, 0x40, 0x41, 0x42, 0x50, 0x51, 0x52};

static bool write_ok(uint8_t d)
{
    for (size_t i = 0; i < sizeof WRITE_OK; i++)
        if (WRITE_OK[i] == d) return true;
    return false;
}

/* The Custom switch exception is the only lens write the barrier admits: 'P' 0x38 with the nine valid assignments and
 * 'P' 0xFA except 0x53 (MTF mode, which alters 'F' FB replies) pass to the declared 135 alone; any other 'P'
 * subcommand, and both to any other lens, where they write with an unreviewed meaning, are refused
 * (7_Docs/PROTOCOL.md § 1 rule 7, § 3.1; samyang.md § 6.3, § 7.4; bench_core.c, svc135_allowed). */
static void t_custom135(void)
{
    static const bsk_bench_lens_t OTHERS[] = {BSK_BENCH_OTHER, BSK_BENCH_SAMYANG};
    unsigned bad = 0, passed = 0, bad38 = 0, badfa = 0, bad_other = 0;
    printf("'P' 38 (9 values) and 'P' FA (except 53) to the 135 declared alone; the list unchanged for the other lenses\n");
    for (unsigned mc = 0; mc <= 255; mc++) {
        for (unsigned sc = 0; sc <= 255; sc++) {
            uint8_t m[3] = {0x40, (uint8_t)mc, (uint8_t)sc};
            bsk_frame_t f = frame(m, sizeof m, SVC_LEN);   /* data byte 00 */
            bool in = svc_listed((uint8_t)mc, (uint8_t)sc) || (mc == 'P' && sc == 0xFA);
            if (!judged_lens(&f, BSK_BENCH_SAMYANG135, in)) {
                if (bad++ == 0) printf("    135: %02X %02X 00 misjudged\n", mc, sc);
            } else if (in) {
                passed++;
            }
        }
    }
    CHECK(bad == 0 && passed == 7, "135, data byte 00: the list (6) and 'P' FA pass, the 65529 others are refused "
          "(%u wrong, %u pass)", bad, passed);
    for (unsigned d = 0; d <= 255; d++) {
        uint8_t w[4] = {0x40, 'P', 0x38, (uint8_t)d}, r[4] = {0x40, 'P', 0xFA, (uint8_t)d};
        bsk_frame_t fw = frame(w, sizeof w, SVC_LEN), fr = frame(r, sizeof r, SVC_LEN);
        if (!judged_lens(&fw, BSK_BENCH_SAMYANG135, write_ok((uint8_t)d)) && bad38++ == 0) printf("    135: 'P' 38 %02X misjudged\n", d);
        if (!judged_lens(&fr, BSK_BENCH_SAMYANG135, d != 0x53) && badfa++ == 0) printf("    135: 'P' FA %02X misjudged\n", d);
        for (size_t k = 0; k < sizeof OTHERS / sizeof OTHERS[0]; k++) {
            if (!judged_lens(&fw, OTHERS[k], false) && bad_other++ == 0) printf("    declaration %d: 'P' 38 %02X passes\n", OTHERS[k], d);
            if (!judged_lens(&fr, OTHERS[k], false) && bad_other++ == 0) printf("    declaration %d: 'P' FA %02X passes\n", OTHERS[k], d);
        }
    }
    CHECK(bad38 == 0, "135: 'P' 38 passes with 30-32, 40-42, 50-52, and no other data (%u wrong)", bad38);
    {
        static const uint8_t DATA[] = {0x00, 0x30, 0x41, 0x52, 0x53};   /* refused and accepted by 'P' 38, the MTF value */
        unsigned badp = 0;
        for (unsigned sc = 0; sc <= 255; sc++)
            for (size_t k = 0; k < sizeof DATA; k++) {
                uint8_t m[4] = {0x40, 'P', (uint8_t)sc, DATA[k]};
                bsk_frame_t f = frame(m, sizeof m, SVC_LEN);
                bool in = (sc == 0x38 && write_ok(DATA[k])) || (sc == 0xFA && DATA[k] != 0x53);
                if (!judged_lens(&f, BSK_BENCH_SAMYANG135, in) && badp++ == 0) printf("    135: 'P' %02X %02X misjudged\n", sc, DATA[k]);
            }
        CHECK(badp == 0, "135: any other subcommand of 'P' refused, with a data byte that 'P' 38 also accepts (%u wrong)", badp);
    }
    CHECK(badfa == 0, "135: 'P' FA passes with any data except 53 (%u wrong)", badfa);
    CHECK(bad_other == 0, "another recognized Samyang (the 24 mm) and an unrecognized lens: 'P' 38 and 'P' FA refused with any "
          "data (%u pass)", bad_other);
    {
        uint8_t w[4] = {0x40, 'P', 0x38, 0x41};
        bsk_frame_t f = frame(w, sizeof w, SVC_LEN - 1);
        CHECK(judged_lens(&f, BSK_BENCH_SAMYANG135, false), "'P' 38 41 of 18 bytes: truncated, refused");
        f = frame(w, sizeof w, SVC_LEN);
        f.msg[SVC_LEN] = 0x14;                         /* followed by a 0x14 (16 bytes, not listed) */
        f.len = SVC_LEN + 16;
        CHECK(judged_lens(&f, BSK_BENCH_SAMYANG135, false), "'P' 38 41 followed by a 0x14: refused");
    }
}

/* A declaration outside the enumeration (bsk_bench_core.h: OTHER 0, SAMYANG 1, SAMYANG135 2): the barrier does not
 * know which lens is declared, it closes channel 0x40, list and 135 exception included; the rest of the list does
 * not depend on the declaration and passes. Values written by hand: the first one beyond, the high bit of a byte, a
 * full byte, and -1. */
static void t_out_of_domain(void)
{
    static const unsigned BAD[] = {3, 0x80, 0xFF, (unsigned)-1};
    static const uint8_t DATA[] = {0x00, 0x41};       /* 'P' FA 00 and 'P' 38 41: the 135 exception */
    static const uint8_t M07[] = {0x07, 0x00};
    printf("declaration out of range (3, 0x80, 0xFF, -1): the 0x40 channel closed, the rest of the list passes\n");
    for (size_t b = 0; b < sizeof BAD / sizeof BAD[0]; b++) {
        bsk_bench_lens_t lens = (bsk_bench_lens_t)BAD[b];
        unsigned passed = 0;
        bsk_frame_t f = frame(M07, sizeof M07, sizeof M07);
        for (unsigned mc = 0; mc <= 255; mc++)
            for (unsigned sc = 0; sc <= 255; sc++)
                for (size_t k = 0; k < sizeof DATA; k++) {
                    uint8_t m[4] = {0x40, (uint8_t)mc, (uint8_t)sc, DATA[k]};
                    bsk_frame_t g = frame(m, sizeof m, SVC_LEN);
                    if (!judged_lens(&g, lens, false) && passed++ == 0)
                        printf("    declaration %u: %02X %02X %02X passes\n", BAD[b], mc, sc, DATA[k]);
                }
        CHECK(passed == 0, "declaration %u: the 131072 0x40 messages refused, 'V' 00 and 'P' 38 41 included (%u pass)", BAD[b],
              passed);
        CHECK(judged_lens(&f, lens, true), "declaration %u: 07 00 passes (outside the 0x40 channel)", BAD[b]);
    }
}

/* A frame that passes returns the PHY's outcome unchanged and is not counted as a refusal: E_BUS is a link failure
 * the caller handles, not a verdict of the barrier (bsk_bench_core.h, bsk_bench_send). */
static void t_phy_result(void)
{
    static const uint8_t M07[] = {0x07, 0x00};
    bsk_frame_t f = frame(M07, sizeof M07, sizeof M07);
    uint32_t r0 = bsk_bench_refused();
    printf("§ 7 what passes returns the PHY outcome\n");
    phy_rc = E_BUS;
    CHECK(bsk_bench_send(&f, false) == E_BUS && bsk_bench_refused() == r0, "E_BUS from PHY returned as is, not a refusal");
    phy_rc = E_OK;
}

int main(void)
{
    CHECK(bsk_bench_refused() == 0, "no refusal at start");
    t_types();
    t_service();
    t_frames();
    t_custom135();
    t_out_of_domain();
    t_phy_result();
    printf("test_bench_core: %d checks, %d failure(s); %u transmissions, %lu refusals\n", checks, fails, sent,
           (unsigned long)bsk_bench_refused());
    return fails ? 1 : 0;
}
