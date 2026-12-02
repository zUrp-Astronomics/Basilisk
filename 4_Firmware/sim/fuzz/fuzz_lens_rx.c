/* The reading of replies, components/session/lens_rx.c: lens_rx_frame, lens_rx_loop, lens_rx_stale, lens_rx_forget, and
 * the init reads (lens_rx_08, lens_rx_full, then lens_rx_id, lens_rx_name, lens_rx_home_failed). Properties P1 (the
 * sanitizers, and the counter-oracle of the bytes beyond len) and P4.
 *
 * The callers' contract is kept: a frame comes from PHY, len from 1 to BSK_MSG_MAX (bsk_phy.h, bsk_frame_t);
 * lens_rx_id, lens_rx_name and lens_rx_home_failed only read a reply of their type that lens_rx_full judged complete
 * (components/session/init.c, init_reply; session.c, the reply to the driver's 0x10), lens_rx_08 a reply of its type at
 * any length (session.c, on_reply): the type of the reply is that of the request, TRANSACTION ends it on its first byte.
 *
 * A case: a sequence of operations, each [op][len][bytes]. op % 8: 0 to 2 a frame (lens_rx_frame), 3 lens_rx_loop,
 * 4 lens_rx_stale(0x05), 5 lens_rx_stale(0x06), 6 an init reply (bits 3-4 of op both set: 0x08; otherwise len % 3:
 * 0x07, 0x3F, 0x10; its type set), 7 lens_rx_forget. For a frame or a reply, the byte after op is its length minus one,
 * taken modulo BSK_MSG_MAX, and its bytes follow, type included (missing bytes: 0).
 *
 * The P1 counter-oracle: ASan does not see a read beyond len in msg[], an array inside the struct (bsk_phy.h). So the
 * case is played three times, the bytes of msg[] beyond len at 0x00, at 0xFF, then drawn: the published state and every
 * returned value must be the same after each operation. */
#define _POSIX_C_SOURCE 200809L

#include <string.h>

#include "../../components/session/lens_rx.h"
#include "fuzz.h"
#include "sources135.h"

const char   FZ_TARGET[] = "lens_rx";
const size_t FZ_CAP = 32768;

enum { C_AP, C_RANGE, C_LIM, C_POS, C_FLAGS05, C_OFF05, C_ID, C_NAME, C_BEFORE_LOOP, C_OUTSIDE_INIT, C_BEYOND, C_N };

const fz_check_t FZ_CHECKS[] = {
    [C_AP] = {"P4", "aperture", "lens_rx.h, lens_rx_t: a published aperture code is within BSK_AP_CODE_MIN..MAX "
                                 "(0x0E00..0x2000, bsk_contract.h, written here by hand) or is 0, unknown; an "
                                 "out-of-domain code is published unknown, never clamped"},
    [C_RANGE] = {"P4", "range", "lens_rx.h: have08, its two codes in the range, the min at most the max; ap_min, ap_max "
                                "at 0 without have08"},
    [C_LIM] = {"P4", "limits", "lens_rx.h: lim implies have06 and a non-empty interval (fmin ≤ fmax); fmin, fmax at 0 "
                               "without lim"},
    [C_POS] = {"P4", "position", "lens_rx.h: pos at 0 without 0x06 (have06); lens_rx_stale(0x06): have06 and lim false"},
    [C_FLAGS05] = {"P4", "flags05", "lens_rx.h: have62 and have64 forgotten with have05; without a 0x05 read, the aperture and "
                                      "offset 60 at 0 (lens_rx_stale); a non-zero lens_type2 implies have_id"},
    [C_OFF05] = {"P4", "offsets05", "lens_rx.h: have62, have64 and have66 say the last 0x05 read carries the offset (64, "
                                    "66 and 68 bytes at least, type included): a shorter 0x05 clears it (V1-defauts-contrats.md, FZ1 and C04)"},
    [C_ID] = {"P4", "identity", "lens_rx.h: a 0x07 or a 0x08 received outside the init reply is not read, it changes "
                                "neither the published identity nor the mark key (have_id, id, lens_type2), nor the "
                                "aperture range (have08, ap_min, ap_max)"},
    [C_NAME] = {"P4", "name", "lens_rx.c, name_3f: the published name is empty or made of 1 to 64 bytes 0x20..0x7E without `\"`, "
                            "without trailing space; lens_rx_name returns true if and only if it is not empty"},
    [C_BEFORE_LOOP] = {"P4", "before_loop", "lens_rx.h, lens_rx_loop and lens_rx_frame: a 0x05 or a 0x06 before "
                                       "lens_rx_loop, or too short to be read (29 bytes, 12; PROTOCOL.md § 7), returns "
                                       "0 and changes no published field"},
    [C_OUTSIDE_INIT] = {"P4", "result", "lens_rx.h: lens_rx_frame returns the type of its first message, or 0 for a 0x05 or a "
                                    "0x06 that is not read"},
    [C_BEYOND] = {"P1", "beyond", "the P1 counter-oracle, for a read beyond len that ASan does not see (bsk_phy.h, "
                                    "bsk_frame_t: msg[] is an array of the structure): the same frame, bytes beyond len "
                                    "changed, gives the same publication"},
};
const size_t FZ_N_CHECKS = C_N;

int fz_cmd(int argc, char **argv)
{
    (void)argc;
    (void)argv;
    return -1;
}

#define AP_MIN 0x0E00u   /* bsk_contract.h, BSK_AP_CODE_MIN, written by hand */
#define AP_MAX 0x2000u   /* BSK_AP_CODE_MAX */

static bool ap_ok(uint16_t v) { return v == 0 || (v >= AP_MIN && v <= AP_MAX); }

/* The invariants of the published state (P4). */
static void invariants(fz_ctx_t *c, const lens_rx_t *l, size_t op)
{
    size_t k;
    if (!ap_ok(l->ap) || !ap_ok(l->ap_ring) || !ap_ok(l->ap_min) || !ap_ok(l->ap_max)) {
        fz_fail(c, C_AP, "op %zu: ap=%04X ap_ring=%04X ap_min=%04X ap_max=%04X", op, l->ap, l->ap_ring, l->ap_min, l->ap_max);
        return;
    }
    if (l->have08 ? !l->ap_min || !l->ap_max || l->ap_min > l->ap_max : l->ap_min || l->ap_max) {
        fz_fail(c, C_RANGE, "op %zu: have08=%d ap_min=%04X ap_max=%04X", op, l->have08, l->ap_min, l->ap_max);
        return;
    }
    if (l->lim ? !l->have06 || l->fmin > l->fmax : l->fmin || l->fmax) {
        fz_fail(c, C_LIM, "op %zu: lim=%d have06=%d fmin=%ld fmax=%ld", op, l->lim, l->have06, (long)l->fmin, (long)l->fmax);
        return;
    }
    if (!l->have06 && (l->pos || l->lim)) {
        fz_fail(c, C_POS, "op %zu: without have06, pos=%u lim=%d", op, l->pos, l->lim);
        return;
    }
    if ((!l->have05 && (l->have62 || l->have64 || l->ap || l->move)) || (l->lens_type2 && !l->have_id)) {
        fz_fail(c, C_FLAGS05, "op %zu: have05=%d have62=%d have64=%d ap=%04X move=%u have_id=%d type2=%u", op, l->have05,
                l->have62, l->have64, l->ap, l->move, l->have_id, l->lens_type2);
        return;
    }
    k = strnlen(l->name, sizeof l->name);
    if (k > 64 || (k && l->name[k - 1] == ' ')) {
        fz_fail(c, C_NAME, "op %zu: name of %zu bytes, or ending with a space", op, k);
        return;
    }
    for (size_t i = 0; i < k; i++)
        if (l->name[i] < 0x20 || l->name[i] > 0x7E || l->name[i] == '"') {
            fz_fail(c, C_NAME, "op %zu: byte %02X at position %zu of the name", op, (unsigned)(uint8_t)l->name[i], i);
            return;
        }
}

/* ─────────────────────────── the case played ─────────────────────────── */

#define OPS_MAX 4096u
static lens_rx_t obs[3][OPS_MAX];
static int       ret[3][OPS_MAX];

static uint8_t at(const uint8_t *d, size_t n, size_t i) { return i < n ? d[i] : 0; }

/* The published fields, ack1d and ack1c included; only the name is compared up to its zero. */
static bool same(const lens_rx_t *a, const lens_rx_t *b)
{
    lens_rx_t x = *a, y = *b;
    memset(x.name, 0, sizeof x.name);
    memset(y.name, 0, sizeof y.name);
    memcpy(x.name, a->name, strnlen(a->name, sizeof a->name));
    memcpy(y.name, b->name, strnlen(b->name, sizeof b->name));
    return !memcmp(&x, &y, sizeof x);
}

static void play(fz_ctx_t *c, const uint8_t *d, size_t n, int trial)
{
    fz_rng_t rr = {0x5EEDu};
    size_t i = 0, op = 0;
    lens_rx_forget();
    while (i < n && op < OPS_MAX && c->check < 0) {
        uint8_t code = d[i++], o = code & 7u;
        lens_rx_t before = *lens_rx();
        int r = -1;
        if (o <= 2 || o == 6) {
            bsk_frame_t f;
            size_t len = 1u + at(d, n, i) % BSK_MSG_MAX;
            uint8_t sub = at(d, n, i) % 3u;
            i++;
            f.cls = 1;
            f.seq = 0;
            f.len = (uint16_t)len;
            for (size_t k = 0; k < len; k++) f.msg[k] = at(d, n, i + k);
            for (size_t k = len; k < BSK_MSG_MAX; k++) f.msg[k] = trial == 0 ? 0x00 : trial == 1 ? 0xFF : (uint8_t)fz_next(&rr);
            i += len;
            if (o <= 2) {
                r = lens_rx_frame(&f);
                if (trial == 0) fz_tr(c, "op %zu frame type=%02X len=%zu -> %d", op, f.msg[0], len, r);
                if (r != 0 && r != f.msg[0])
                    fz_fail(c, C_OUTSIDE_INIT, "op %zu: the frame of type %02X returns %d", op, f.msg[0], r);
                else if (r == 0 && f.msg[0] != 0x05 && f.msg[0] != 0x06 && f.msg[0] != 0)
                    fz_fail(c, C_OUTSIDE_INIT, "op %zu: a frame of type %02X returns 0", op, f.msg[0]);
                else if (r == 0 && (f.msg[0] == 0x05 || f.msg[0] == 0x06) && !same(&before, lens_rx()))
                    fz_fail(c, C_BEFORE_LOOP, "op %zu: a %02X of %zu bytes not read (returned 0) changes the published state (ack1d %d -> "
                                        "%d, ack1c %d -> %d)",
                            op, f.msg[0], len, before.ack1d, lens_rx()->ack1d, before.ack1c, lens_rx()->ack1c);
                else if (r == 0x05 &&
                         (lens_rx()->have62 != (len >= 64) || lens_rx()->have64 != (len >= 66) || lens_rx()->have66 != (len >= 68)))
                    fz_fail(c, C_OFF05, "op %zu: a 0x05 read of %zu bytes publishes have62=%d have64=%d have66=%d", op, len,
                            lens_rx()->have62, lens_rx()->have64, lens_rx()->have66);
                else if ((f.msg[0] == 0x07 || f.msg[0] == 0x08) &&
                         (before.have_id != lens_rx()->have_id || memcmp(before.id, lens_rx()->id, sizeof before.id) ||
                          before.lens_type2 != lens_rx()->lens_type2 || before.have08 != lens_rx()->have08 ||
                          before.ap_min != lens_rx()->ap_min || before.ap_max != lens_rx()->ap_max))
                    fz_fail(c, C_ID, "op %zu: a %02X of %zu bytes outside the init changes the identity or the range", op,
                            f.msg[0], len);
            } else if ((code >> 3 & 3u) == 3u) {
                f.msg[0] = 0x08;
                lens_rx_08(&f);
                r = lens_rx_full(&f);
                if (trial == 0) fz_tr(c, "op %zu init reply type=08 len=%zu -> %d", op, len, r);
            } else {
                static const uint8_t TYPE[3] = {0x07, 0x3F, 0x10};
                f.msg[0] = TYPE[sub];
                if (lens_rx_full(&f)) {
                    if (sub == 0) lens_rx_id(&f);
                    else if (sub == 1) r = lens_rx_name(&f);
                    else r = lens_rx_home_failed(&f);
                    if (sub == 1 && (r != 0) != (lens_rx()->name[0] != '\0'))
                        fz_fail(c, C_NAME, "op %zu: lens_rx_name returns %d, name of %zu bytes", op, r, strlen(lens_rx()->name));
                } else {
                    r = -2;
                }
                if (trial == 0) fz_tr(c, "op %zu init reply type=%02X len=%zu -> %d", op, f.msg[0], len, r);
            }
        } else if (o == 3) {
            lens_rx_loop();
            if (trial == 0) fz_tr(c, "op %zu lens_rx_loop", op);
        } else if (o == 4 || o == 5) {
            lens_rx_stale(o == 4 ? 0x05 : 0x06);
            if (trial == 0) fz_tr(c, "op %zu lens_rx_stale(%s)", op, o == 4 ? "0x05" : "0x06");
        } else {
            lens_rx_forget();
            if (trial == 0) fz_tr(c, "op %zu lens_rx_forget", op);
        }
        if (c->check < 0) invariants(c, lens_rx(), op);
        obs[trial][op] = *lens_rx();
        ret[trial][op] = r;
        if (trial > 0 && c->check < 0 && (!same(&obs[0][op], &obs[trial][op]) || ret[0][op] != ret[trial][op]))
            fz_fail(c, C_BEYOND, "op %zu: bytes beyond len at %s: publication or returned value differs (%d, %d)", op,
                    trial == 1 ? "0xFF" : "random", ret[0][op], ret[trial][op]);
        op++;
    }
    if (trial == 0 && c->check < 0) {
        const lens_rx_t *l = lens_rx();
        fz_tr(c, "end: have05=%d have06=%d have08=%d ap=%04X ap_ring=%04X range=%04X..%04X pos=%u lim=%d "
                 "fmin=%ld fmax=%ld rx06=%lu ack1d=%d ack1c=%d id=%02X%02X%02X%02X%02X name=\"%s\"",
              l->have05, l->have06, l->have08, l->ap, l->ap_ring, l->ap_min, l->ap_max, l->pos, l->lim,
              (long)l->fmin, (long)l->fmax, (unsigned long)l->rx06, l->ack1d, l->ack1c, l->id[0], l->id[1], l->id[2],
              l->id[3], l->id[4], l->name);
    }
}

void fz_run(fz_ctx_t *c, const uint8_t *d, size_t n)
{
    for (int trial = 0; trial < 3 && c->check < 0; trial++) play(c, d, n, trial);
}

/* ─────────────────────────── the generator ─────────────────────────── */

static size_t pick(fz_rng_t *r, const uint16_t *v, size_t nv) { return v[fz_below(r, (uint32_t)nv)]; }

static void put16(uint8_t *m, size_t off, uint16_t v)
{
    m[off] = (uint8_t)v;
    m[off + 1] = (uint8_t)(v >> 8);
}

static uint16_t edge16(fz_rng_t *r)
{
    static const uint16_t B[] = {0, 1, 4, 5, 6, 0x0DFF, 0x0E00, 0x0E01, 0x1FFF, 0x2000, 0x2001, 13873, 30738,
                                 65529, 65530, 65531, 65535};
    return fz_chance(r, 3, 4) ? B[fz_below(r, sizeof B / sizeof B[0])] : (uint16_t)fz_next(r);
}

/* The message of a frame into m (type included); returns its length. */
static size_t message(fz_rng_t *r, uint8_t *m)
{
    static const uint16_t L05[] = {1, 2, 28, 29, 30, 61, 62, 63, 64, 65, 66, 67, 68, 70, BSK_MSG_MAX};
    static const uint16_t L06[] = {1, 11, 12, 13, 39, 40, 41, 42, 43, 44, 46, BSK_MSG_MAX};
    static const uint16_t L08[] = {1, 2, 3, 5, 6, 7, 202};
    static const uint16_t L07[] = {1, 2, 3, 4, 5, 11, 12, 13, 35};
    static const uint16_t L3F[] = {1, 2, 3, 10, 65, 66, 67, BSK_MSG_MAX};
    static const uint8_t TYPES[] = {0x05, 0x06, 0x08, 0x07, 0x3F, 0x10, 0x02, 0x40};
    uint8_t t = fz_chance(r, 9, 10) ? TYPES[fz_below(r, sizeof TYPES)] : (uint8_t)fz_next(r);
    size_t n;
    if (fz_chance(r, 1, 5)) {                                   /* a message from the 135 traces (sim/sources135.c) */
        static const src_id_t S[] = {SRC_T05, SRC_T06, SRC_R07, SRC_R08, SRC_R10, SRC_R01, SRC_R40_V};
        n = sources135_msg(S[fz_below(r, sizeof S / sizeof S[0])], m, BSK_MSG_MAX);
        if (n) {
            if (fz_chance(r, 1, 2)) n = 1 + fz_below(r, (uint32_t)n);
            for (uint32_t k = fz_below(r, 4); k; k--) m[fz_below(r, (uint32_t)n)] = (uint8_t)fz_next(r);
            return n;
        }
    }
    n = t == 0x05 ? pick(r, L05, sizeof L05 / 2) : t == 0x06 ? pick(r, L06, sizeof L06 / 2) : t == 0x08 ? pick(r, L08, sizeof L08 / 2)
      : t == 0x07 ? pick(r, L07, sizeof L07 / 2) : t == 0x3F ? pick(r, L3F, sizeof L3F / 2) : 1 + fz_below(r, BSK_MSG_MAX);
    if (fz_chance(r, 1, 6)) n = 1 + fz_below(r, BSK_MSG_MAX);
    for (size_t k = 0; k < n; k++) m[k] = (uint8_t)fz_next(r);
    m[0] = t;
    if (t == 0x05 && n >= 21) {
        put16(m, 1, edge16(r));
        put16(m, 18, edge16(r));
        m[20] = (uint8_t)fz_below(r, 4);
    }
    if (t == 0x06 && n >= 12) {
        put16(m, 3, edge16(r));
        put16(m, 8, edge16(r));
        put16(m, 10, edge16(r));
        if (fz_chance(r, 1, 4)) {                               /* limits that, narrowed by 5 and 5, cross or not */
            uint16_t lo = (uint16_t)fz_next(r);
            put16(m, 8, lo);
            put16(m, 10, (uint16_t)(lo + 8 + fz_below(r, 5)));
        }
        for (size_t k = 40; k + 1 < n; k += 2) {
            uint32_t q = fz_below(r, 4);
            m[k] = q == 0 ? 0x1D : q == 1 ? 0x1C : m[k];
        }
    }
    if (t == 0x08 && n >= 5) {
        put16(m, 1, edge16(r));
        put16(m, 3, edge16(r));
    }
    if (t == 0x3F) {
        for (size_t k = 2; k < n; k++) {
            uint32_t q = fz_below(r, 40);
            m[k] = q == 0 ? '"' : q == 1 ? 0x7F : q == 2 ? 0x1F : q == 3 ? 0 : q < 10 ? ' ' : (uint8_t)(0x20 + fz_below(r, 0x5F));
        }
    }
    return n;
}

size_t fz_gen(fz_rng_t *r, uint8_t *out, size_t cap)
{
    size_t n = 0;
    uint32_t nops = 1 + fz_below(r, 48);
    for (uint32_t k = 0; k < nops && n + 2 + BSK_MSG_MAX <= cap; k++) {
        uint32_t q = fz_below(r, 100);
        uint8_t o = q < 55 ? (uint8_t)fz_below(r, 3) : q < 70 ? 3 : q < 76 ? 4 : q < 82 ? 5 : q < 96 ? 6 : 7;
        uint8_t code = (uint8_t)(o | (uint8_t)fz_below(r, 32) << 3);
        out[n++] = code;
        if (o <= 2 || o == 6) {
            uint8_t m[BSK_MSG_MAX] = {0};
            size_t len = message(r, m);
            if (o == 6 && (code >> 3 & 3u) == 3u) {             /* the 0x08: at the edges of what lens_rx_08 reads */
                static const uint16_t L08[] = {1, 2, 3, 5, 6, 7, 202};
                len = L08[fz_below(r, sizeof L08 / sizeof L08[0])];
                put16(m, 1, edge16(r));
                put16(m, 3, edge16(r));
            } else if (o == 6) {                                /* the sub-operation: len % 3 */
                uint32_t sub = fz_below(r, 3);
                static const uint16_t LI[3][6] = {{1, 3, 4, 5, 11, 12}, {1, 2, 3, 10, 66, 67}, {1, 2, 3, 2, 2, 5}};
                len = LI[sub][fz_below(r, 6)];
                while ((len - 1) % 3 != sub) len++;
            }
            out[n++] = (uint8_t)(len - 1);
            memcpy(out + n, m, len);
            n += len;
        }
    }
    return n;
}
