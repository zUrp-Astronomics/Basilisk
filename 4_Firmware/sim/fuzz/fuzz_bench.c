/* The bench_core whitelist, P5 (fuzz.h): bsk_bench_send, on arbitrary frames and declarations, compared with a model of
 * the whitelist written by hand (whitelist.h, shared with fuzz_session.c). Properties P1 (the sanitizers) and P5.
 *
 * The model calls nothing from components/bench_core/bench_core.c (none of its static functions): it is written from
 *   - include/bsk_bench_core.h (bsk_bench_send: unknown messages and oversized payloads refused, the Custom-switch
 *     exception for the declared 135 only; bsk_bench_lens_t: a declaration outside the enumeration closes the 0x40
 *     channel, like OTHER);
 *   - 7_Docs/PROTOCOL.md § 1, rule 7 (the types, the 0x40 channel of 19 complete bytes towards a recognised Samyang, "a
 *     frame whose messages do not tile exactly by their sizes is refused") and § 3.1, "The bench_core exception" ('P'
 *     0x38 with nine values, 'P' 0xFA other than 0x53, for the declared 135 only);
 *   - 7_Docs/E-Mount/protocol.md § 4.1, the body-to-lens sizes, type byte included (0x01 33, 0x03 21, 0x04 14, 0x07 2,
 *     0x08 9, 0x09 5, 0x0A 17, 0x0B 3, 0x0D 2, 0x10 2, 0x1C 1, 0x1D 5, 0x3F 2, 0x40 19).
 * A frame without a message (len 0) is refused: none of its messages is in the list (PROTOCOL.md § 1 rule 7, "what it
 * does not list is refused"), which the model reads as: an admitted frame has at least one message.
 *
 * Transmissions are observed through -Wl,--wrap=bsk_phy_send (sim/test/programs.sh), like test_session135: bench_core
 * gets no bypass. The outcome of the transmission by PHY is the case's (E_OK or E_BUS).
 *
 * A case: a sequence of frames, each [declaration][PHY outcome][class][sequence][len on 2 bytes][len message bytes, at
 * most BSK_MSG_MAX]; the declaration is any byte, converted to bsk_bench_lens_t. */
#define _POSIX_C_SOURCE 200809L

#include <string.h>

#include "bsk_bench_core.h"
#include "fuzz.h"
#include "whitelist.h"

const char   FZ_TARGET[] = "bench";
const size_t FZ_CAP = 65536;

enum { C_ADMITTED, C_REFUSED, C_EMITTED, C_OUTCOME, C_COUNT, C_N };

const fz_check_t FZ_CHECKS[] = {
    [C_ADMITTED] = {"P5", "admitted", "the hand-written model (whitelist.h) admits the frame: bench_core sends it "
                                  "(bsk_bench_core.h, bsk_bench_send: sent if every message passes the gate for the "
                                  "declared lens)"},
    [C_REFUSED] = {"P5", "refused", "the model refuses the frame: bench_core must return E_FORBIDDEN without sending anything "
                                    "(CLAUDE.md § Prohibitions; bsk_bench_core.h, bsk_bench_send; PROTOCOL.md § 1, rule 7)"},
    [C_EMITTED] = {"P5", "emitted", "bsk_bench_core.h: the frame sent is the one it is given, once"},
    [C_OUTCOME] = {"P5", "outcome", "bsk_bench_core.h: returns the outcome of the send by PHY (E_OK, E_BUS), or E_FORBIDDEN"},
    [C_COUNT] = {"P5", "count", "bsk_bench_core.h: each refusal increments the counter by one (bsk_bench_refused), and "
                                  "nothing else"},
};
const size_t FZ_N_CHECKS = C_N;

int fz_cmd(int argc, char **argv)
{
    (void)argc;
    (void)argv;
    return -1;
}

/* ─────────────────────────── the observed transmission ─────────────────────────── */

static unsigned      emitted;
static bsk_frame_t   last_frame;
static bsk_err_t     issue_phy;

bsk_err_t __wrap_bsk_phy_send(const bsk_frame_t *f);
bsk_err_t __wrap_bsk_phy_send(const bsk_frame_t *f)
{
    emitted++;
    last_frame = *f;
    return issue_phy;
}

static uint8_t at(const uint8_t *d, size_t n, size_t i) { return i < n ? d[i] : 0; }

void fz_run(fz_ctx_t *c, const uint8_t *d, size_t n)
{
    size_t i = 0, k = 0;
    while (i < n && c->check < 0) {
        static bsk_frame_t f;
        int decl = at(d, n, i);
        size_t len;
        bool expected;
        uint32_t refused_n;
        bsk_err_t rc;
        issue_phy = at(d, n, i + 1) & 1u ? E_BUS : E_OK;
        memset(&f, 0, sizeof f);
        f.cls = at(d, n, i + 2);
        f.seq = at(d, n, i + 3);
        f.len = (uint16_t)(at(d, n, i + 4) | at(d, n, i + 5) << 8);
        i += 6;
        len = f.len < BSK_MSG_MAX ? f.len : BSK_MSG_MAX;
        for (size_t j = 0; j < len; j++) f.msg[j] = at(d, n, i + j);
        i += len;
        expected = admitted(&f, decl);
        emitted = 0;
        refused_n = bsk_bench_refused();
        rc = bsk_bench_send(&f, (bsk_bench_lens_t)decl);
        fz_tr(c, "frame %zu: declaration %d, len %u, type %02X: %s, returned %d, %u sent", k, decl, f.len, f.msg[0],
              expected ? "admitted" : "refused", (int)rc, emitted);
        if (expected && emitted == 0) fz_fail(c, C_ADMITTED, "frame %zu (declaration %d, len %u, type %02X): refused, the model "
                                                         "admits it", k, decl, f.len, f.msg[0]);
        else if (!expected && (emitted || rc != E_FORBIDDEN))
            fz_fail(c, C_REFUSED, "frame %zu (declaration %d, len %u, type %02X): sent or not refused (returned %d), the "
                                  "model refuses it", k, decl, f.len, f.msg[0], (int)rc);
        else if (expected && (emitted != 1 || last_frame.cls != f.cls || last_frame.seq != f.seq || last_frame.len != f.len ||
                              memcmp(last_frame.msg, f.msg, f.len)))
            fz_fail(c, C_EMITTED, "frame %zu: %u send(s), or another frame than the one given", k, emitted);
        else if (expected && rc != issue_phy) fz_fail(c, C_OUTCOME, "frame %zu: returned %d, PHY returned %d", k, (int)rc, (int)issue_phy);
        else if (bsk_bench_refused() != refused_n + (expected ? 0u : 1u))
            fz_fail(c, C_COUNT, "frame %zu: the refusal counter goes from %lu to %lu", k, (unsigned long)refused_n,
                    (unsigned long)bsk_bench_refused());
        k++;
    }
}

/* ─────────────────────────── the generator ─────────────────────────── */

/* The messages of the list, at their size; a 0x40 drawn among commands close to the list. */
static size_t message(fz_rng_t *r, uint8_t *m)
{
    static const uint8_t TYPES[] = {0x01, 0x03, 0x04, 0x07, 0x08, 0x09, 0x0A, 0x0B, 0x0D, 0x10, 0x1C, 0x1D, 0x3F, 0x40,
                                    0x40, 0x40, 0x40, 0x0C, 0x14, 0x15, 0x16, 0x02, 0x05, 0x00, 0xFF};
    static const uint8_t MAIN_CMDS[] = {'V', 'F', 'M', 'P', 'X', 'Z', 'I', 'J', 'K', 'W', 'H', 'L', 'v', 0};
    static const uint8_t SUBS[] = {0x00, 0xFA, 0xFB, 0x32, 0x31, 0x38, 0x34, 0x11, 0x33, 0x37, 0x39, 0x01, 0xFF};
    static const uint8_t DATA[] = {0x30, 0x31, 0x32, 0x33, 0x40, 0x41, 0x42, 0x43, 0x50, 0x51, 0x52, 0x53, 0x60, 0x2F,
                                   0x00, 0xFF, 0x3F, 0x4F, 0x5F, 0x20};
    uint8_t t = TYPES[fz_below(r, sizeof TYPES)];
    size_t n = msg_size(t);
    if (!n || fz_chance(r, 1, 30)) n = 1 + fz_below(r, 40);              /* off the list, or a wrong size */
    for (size_t k = 0; k < n; k++) m[k] = (uint8_t)fz_next(r);
    m[0] = t;
    if (t == 0x40 && n >= 4 && fz_chance(r, 1, 2)) {                   /* a command of the list or of the exception */
        static const uint8_t PAIRS[][2] = {{'V', 0x00}, {'F', 0xFA}, {'F', 0xFB}, {'F', 0x32}, {'M', 0x00}, {'M', 0x31},
                                           {'P', 0xFA}, {'P', 0x38}, {'P', 0x38}, {'P', 0x38}};
        uint32_t q = fz_below(r, sizeof PAIRS / sizeof PAIRS[0]);
        m[1] = PAIRS[q][0];
        m[2] = PAIRS[q][1];
        m[3] = fz_chance(r, 3, 4) ? DATA[fz_below(r, sizeof DATA)] : (uint8_t)fz_next(r);
    } else if (t == 0x40 && n >= 4) {
        m[1] = MAIN_CMDS[fz_below(r, sizeof MAIN_CMDS)];
        m[2] = SUBS[fz_below(r, sizeof SUBS)];
        m[3] = fz_chance(r, 3, 4) ? DATA[fz_below(r, sizeof DATA)] : (uint8_t)fz_next(r);
    }
    return n;
}

size_t fz_gen(fz_rng_t *r, uint8_t *out, size_t cap)
{
    static const uint8_t DECL[] = {0, 1, 2, 2, 2, 1, 3, 255, 255, 255};   /* OTHER, SAMYANG, SAMYANG135, outside the enumeration */
    size_t n = 0;
    uint32_t nf = 1 + fz_below(r, 24);
    for (uint32_t k = 0; k < nf && n + 6 + 300 <= cap; k++) {
        uint8_t m[400] = {0};
        size_t len = 0, w;
        uint32_t nm = fz_chance(r, 4, 5) ? 1 + fz_below(r, 3) : 1 + fz_below(r, 12);
        uint8_t decl = DECL[fz_below(r, sizeof DECL)];
        uint16_t lf;
        out[n] = fz_chance(r, 1, 8) ? (uint8_t)fz_next(r) : decl;
        out[n + 1] = (uint8_t)fz_below(r, 4);
        out[n + 2] = (uint8_t)fz_below(r, 4);
        out[n + 3] = (uint8_t)fz_next(r);
        for (uint32_t j = 0; j < nm && len + 40 <= sizeof m; j++) len += message(r, m + len);
        if (fz_chance(r, 1, 10)) len = fz_below(r, (uint32_t)len + 1);   /* truncated */
        if (len > BSK_MSG_MAX && fz_chance(r, 3, 4)) len = BSK_MSG_MAX - fz_below(r, 3);
        lf = (uint16_t)len;
        if (fz_chance(r, 1, 20)) lf = (uint16_t)(BSK_MSG_MAX + 1 + fz_below(r, 0xFF00));   /* announced length out of bounds */
        out[n + 4] = (uint8_t)lf;
        out[n + 5] = (uint8_t)(lf >> 8);
        n += 6;
        w = lf < BSK_MSG_MAX ? lf : BSK_MSG_MAX;                         /* what fz_run reads */
        memcpy(out + n, m, w);
        n += w;
    }
    return n;
}
