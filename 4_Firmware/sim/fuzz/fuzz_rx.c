/* Stream reception in components/phy/phy_common.c: rx_got, rx_next, rx_deadline, rx_flush, rx_clear, and through them
 * fr_scan and fr_decode. Properties P1 (sanitizers), P2 and P9.
 *
 * The caller's contract (components/phy/phy.c, on_uart, drain, bus_error) is held:
 *   - bytes arrive in blocks, `k <= RX_CAP - n`, written at r->b + r->n then rx_got, at the instant they are read;
 *     after each block, rx_next is called again while it returns true, at that same instant;
 *   - the stale-frame-start timer judges at rx_deadline (phy.c, the task's deadline);
 *   - an E_BUS empties the stream (rx_flush), closing the listening window empties it reporting nothing (rx_clear);
 *   - instants never decrease.
 *
 * A case: 8 bytes, the seed of split B; then records, each [tag][dt on 18 bits (3 bytes)] and, for a burst,
 * [length on 13 bits (2 bytes)][bytes]. tag % 4: 0 a burst of bytes received at instant t + dt, 1 an E_BUS
 * (rx_flush), 2 the window closed (rx_clear), 3 one more judgement (a deadline firing). Missing bytes at the end of the
 * case are 0.
 *
 * The same case is played three times: A, each burst in one block (room permitting); B, in blocks of sizes drawn from
 * the case's seed; C, byte by byte (sim/phy_sim.c). Each play is judged alone (P9: each byte reported once, each frame
 * re-read by hand), then the three are compared (P9: the split changes nothing). */
#define _POSIX_C_SOURCE 200809L

#include <string.h>

#include "fuzz.h"
#include "phy_common.h"
#include "sources135.h"

const char   FZ_TARGET[] = "rx";
const size_t FZ_CAP = 65536;

enum { C_KIND, C_FRAME, C_DISCARD, C_RECORD, C_BUS, C_END, C_LOOP, C_ROOM, C_SPLIT, C_N };

const fz_check_t FZ_CHECKS[] = {
    [C_KIND] = {"P9", "kind", "bsk_phy.h, bsk_phy_event_kind_t, and phy_common.h, rx_next: above PHY only a frame or "
                                "a named error comes up; the stream returns only BSK_PHY_FRAME or BSK_PHY_ERROR E_FRAMING"},
    [C_FRAME] = {"P9", "frame", "bsk_phy.h, at the top: F0, u16 length of the whole frame (9 to 255), class 1 to 3, sum of "
                                "bytes 1 to length - 4, 55; these are the bytes received at this place in the stream"},
    [C_DISCARD] = {"P9", "discard", "bsk_phy.h, bsk_phy_raw_t, and phy_common.h: an E_FRAMING carries a run of discarded "
                                "bytes in one piece, in stream order, never rescanned; no byte is reported twice"},
    [C_RECORD] = {"P9", "record", "bsk_phy.h, bsk_phy_raw_t: b carries the first len of the n bytes, at most 256; an "
                                  "E_FRAMING carries at least one"},
    [C_BUS] = {"P9", "bus", "phy_common.h, rx_flush: the E_BUS carries the received bytes not yet reported, in order, and "
                            "empties the reception"},
    [C_END] = {"P9", "end", "bsk_phy.h and phy_common.h (rx_flush, rx_clear): each received byte is reported once, by "
                            "a frame, an E_FRAMING or an E_BUS, except those a rx_clear empties"},
    [C_LOOP] = {"P2", "loop", "phy_common.h, rx_next: 'Call until false'; that loop ends, its cost linear in a noise "
                                  "stream: at most 2 RX_CAP + 4 events per judgement"},
    [C_ROOM] = {"P2", "room", "phy_common.h, rx_got: draining rx_next until false guarantees free space; RX_CAP − n is "
                                "never zero after a rx_next that returned false"},
    [C_SPLIT] = {"P9", "split", "phy_common.h, the streaming receiver: frame boundaries follow the encoded length and a "
                                    "rejected byte is never rescanned, so the same stream at the same instants, split "
                                    "differently, returns the same events"},
};
const size_t FZ_N_CHECKS = C_N;

int fz_cmd(int argc, char **argv)
{
    (void)argc;
    (void)argv;
    return -1;
}

/* ─────────────────────────── the case, parsed ─────────────────────────── */

typedef struct {
    uint8_t        kind;   /* 0 burst, 1 E_BUS, 2 rx_clear, 3 judgement */
    uint32_t       dt;
    const uint8_t *b;
    size_t         n;
} rec_t;

#define REC_MAX 8192u
static rec_t recs[REC_MAX];

static uint8_t at(const uint8_t *d, size_t n, size_t i) { return i < n ? d[i] : 0; }

static size_t parse(const uint8_t *d, size_t n, uint64_t *split)
{
    size_t i = 8, k = 0;
    *split = 0;
    for (size_t j = 0; j < 8; j++) *split |= (uint64_t)at(d, n, j) << 8 * j;
    while (i < n && k < REC_MAX) {
        rec_t *r = &recs[k++];
        r->kind = d[i] & 3u;
        r->dt = at(d, n, i + 1) | (uint32_t)at(d, n, i + 2) << 8 | (uint32_t)(at(d, n, i + 3) & 3u) << 16;
        r->b = NULL;
        r->n = 0;
        i += 4;
        if (r->kind == 0) {
            size_t len = at(d, n, i) | (size_t)(at(d, n, i + 1) & 0x1Fu) << 8;
            i += 2;
            r->b = i < n ? d + i : d;
            r->n = i < n ? (len < n - i ? len : n - i) : 0;
            i += r->n;
        }
    }
    return k;
}

/* ─────────────────────────── one play ─────────────────────────── */

typedef struct {
    uint8_t  kind;          /* 0 frame, 1 E_FRAMING, 2 E_BUS */
    uint64_t t;
    uint16_t a, b;          /* frame: length, class << 8 | sequence; error: n, len */
    uint32_t h;             /* FNV-1a of the content */
} ev_t;

#define EV_MAX 32768u
static ev_t     evs[3][EV_MAX];
static size_t   nev[3];
static rx_t     rx;
static uint8_t  flux[1u << 17];   /* received bytes, in order */
static size_t   received, reported; /* received; reported or cleared (start of the stream still to report) */
static fz_ctx_t *C;
static int      trial;
static fz_rng_t splitter;

static uint32_t fnv(const uint8_t *b, size_t n)
{
    uint32_t h = 2166136261u;
    for (size_t i = 0; i < n; i++) h = (h ^ b[i]) * 16777619u;
    return h;
}

static void note(uint8_t kind, uint64_t t, uint16_t a, uint16_t b, uint32_t h)
{
    if (nev[trial] < EV_MAX) evs[trial][nev[trial]] = (ev_t){kind, t, a, b, h};
    nev[trial]++;
}

/* Re-reads the frame by hand against the stream bytes at its place (bsk_phy.h, header). */
static void check_frame(const bsk_phy_event_t *e)
{
    const bsk_frame_t *f = &e->u.frame;
    size_t L = (size_t)f->len + 8u;
    const uint8_t *b = flux + reported;
    uint32_t s = 0;
    if (reported + L > received) {
        fz_fail(C, C_FRAME, "set %c: a frame of %zu bytes, %zu received bytes not yet reported", 'A' + trial, L, received - reported);
        return;
    }
    for (size_t i = 1; i + 3 < L; i++) s += b[i];
    if (b[0] != 0xF0 || (size_t)(b[1] | b[2] << 8) != L || L < 9 || L > 255 || b[3] < 1 || b[3] > 3 || b[3] != f->cls ||
        b[4] != f->seq || memcmp(b + 5, f->msg, f->len) || b[L - 3] != (uint8_t)s || b[L - 2] != (uint8_t)(s >> 8) ||
        b[L - 1] != 0x55) {
        fz_fail(C, C_FRAME, "set %c: the returned frame (class %u, sequence %u, %u message bytes) is not a "
                            "valid frame made of bytes %zu to %zu of the stream",
                'A' + trial, f->cls, f->seq, f->len, reported, reported + L - 1);
        return;
    }
    note(0, e->t_us, f->len, (uint16_t)(f->cls << 8 | f->seq), fnv(f->msg, f->len));
    fz_tr(C, "  %c t=%llu frame class=%u seq=%u len=%u type=%02X", 'A' + trial, (unsigned long long)e->t_us, f->cls, f->seq,
          f->len, f->msg[0]);
    reported += L;
}

/* An error: its bytes re-read against the stream at their place. */
static void on_discard(const bsk_phy_raw_t *r, uint64_t t, bool bus)
{
    size_t len = r->n < 256u ? r->n : 256u;
    if (r->len != len || (!bus && r->n == 0)) {
        fz_fail(C, C_RECORD, "trial %c: %s n=%u len=%u", 'A' + trial, bus ? "E_BUS" : "E_FRAMING", r->n, r->len);
        return;
    }
    if (reported + r->n > received || memcmp(r->b, flux + reported, r->len)) {
        fz_fail(C, bus ? C_BUS : C_DISCARD, "set %c: %s of %u bytes, not bytes %zu to %zu of the stream (%zu received)", 'A' + trial,
                bus ? "E_BUS" : "E_FRAMING", r->n, reported, reported + r->n - 1, received);
        return;
    }
    note(bus ? 2 : 1, t, r->n, r->len, fnv(r->b, r->len));
    fz_tr(C, "  %c t=%llu %s n=%u", 'A' + trial, (unsigned long long)t, bus ? "e_bus" : "e_framing", r->n);
    reported += r->n;
}

static void judge(uint64_t now)
{
    bsk_phy_event_t e;
    unsigned k = 0;
    while (C->check < 0 && rx_next(&rx, now, &e)) {
        if (++k > 2u * RX_CAP + 4u) {
            fz_fail(C, C_LOOP, "set %c: rx_next still returns true after %u events at t=%llu", 'A' + trial, k - 1,
                    (unsigned long long)now);
            return;
        }
        if (e.t_us != now) fz_fail(C, C_KIND, "set %c: an event dated %llu, judged at %llu", 'A' + trial,
                                   (unsigned long long)e.t_us, (unsigned long long)now);
        else if (e.kind == BSK_PHY_FRAME) check_frame(&e);
        else if (e.kind == BSK_PHY_ERROR && e.u.err == E_FRAMING) on_discard(&e.u.raw, now, false);
        else fz_fail(C, C_KIND, "set %c: an event of kind %d (error %d)", 'A' + trial, (int)e.kind, (int)e.u.err);
    }
    if (C->check < 0 && rx.n >= RX_CAP) fz_fail(C, C_ROOM, "set %c: zero space after the judgement of t=%llu", 'A' + trial,
                                                (unsigned long long)now);
}

/* Stale-frame-start deadlines firing up to and including `t`. */
static void deadlines(uint64_t t)
{
    for (unsigned k = 0; C->check < 0 && rx_deadline(&rx) <= t; k++) {
        uint64_t dl = rx_deadline(&rx);
        if (k > 4) {
            fz_fail(C, C_LOOP, "set %c: deadline %llu still due after %u judgements", 'A' + trial, (unsigned long long)dl, k);
            return;
        }
        judge(dl);
    }
}

static void burst(const uint8_t *b, size_t n, uint64_t t)
{
    while (n && C->check < 0) {
        size_t room = RX_CAP - rx.n, k = n < room ? n : room;
        if (!room) {
            fz_fail(C, C_ROOM, "set %c: no space for a block at t=%llu", 'A' + trial, (unsigned long long)t);
            return;
        }
        if (trial == 1) k = 1 + fz_below(&splitter, (uint32_t)k);
        else if (trial == 2) k = 1;
        memcpy(rx.b + rx.n, b, k);
        memcpy(flux + received, b, k);
        received += k;
        rx_got(&rx, k, t);
        judge(t);
        b += k;
        n -= k;
    }
}

static void play_one(size_t nrec, uint64_t split)
{
    uint64_t t = 1000000u;
    memset(&rx, 0, sizeof rx);
    received = reported = 0;
    nev[trial] = 0;
    splitter.s = split;
    for (size_t i = 0; i < nrec && C->check < 0; i++) {
        const rec_t *r = &recs[i];
        t += r->dt;
        deadlines(t);
        if (C->check >= 0) return;
        if (r->kind == 0) {
            fz_tr(C, "%c t=%llu burst of %zu bytes", 'A' + trial, (unsigned long long)t, r->n);
            burst(r->b, r->n, t);
        } else if (r->kind == 1) {
            bsk_phy_raw_t raw;
            fz_tr(C, "%c t=%llu rx_flush (E_BUS)", 'A' + trial, (unsigned long long)t);
            rx_flush(&rx, &raw);
            on_discard(&raw, t, true);
            if (C->check < 0 && reported != received)
                fz_fail(C, C_BUS, "set %c: after rx_flush, %zu received bytes never reported", 'A' + trial, received - reported);
        } else if (r->kind == 2) {
            fz_tr(C, "%c t=%llu rx_clear (%zu bytes emptied)", 'A' + trial, (unsigned long long)t, received - reported);
            rx_clear(&rx);
            reported = received;
        } else {
            fz_tr(C, "%c t=%llu judgement", 'A' + trial, (unsigned long long)t);
            judge(t);
        }
    }
    if (C->check >= 0) return;
    deadlines(UINT64_MAX - 1);
    if (C->check < 0 && reported != received)
        fz_fail(C, C_END, "set %c: %zu received bytes never reported (reported up to %zu of %zu)", 'A' + trial, received - reported,
                reported, received);
}

void fz_run(fz_ctx_t *c, const uint8_t *d, size_t n)
{
    uint64_t split;
    size_t nrec = parse(d, n, &split);
    FILE *tr = c->trace;
    C = c;
    for (trial = 0; trial < 3 && c->check < 0; trial++) {
        c->trace = trial ? NULL : tr;                   /* on replay, only play A is printed */
        play_one(nrec, split);
    }
    c->trace = tr;
    if (c->check >= 0) return;
    for (int k = 1; k < 3; k++) {
        size_t m = nev[0] < nev[k] ? nev[0] : nev[k];
        if (m > EV_MAX) m = EV_MAX;
        for (size_t i = 0; i < m; i++)
            if (memcmp(&evs[0][i], &evs[k][i], sizeof(ev_t))) {
                fz_fail(c, C_SPLIT, "event %zu: A (kind %u, t=%llu, %u, %u) and %c (kind %u, t=%llu, %u, %u)", i,
                        evs[0][i].kind, (unsigned long long)evs[0][i].t, evs[0][i].a, evs[0][i].b, 'A' + k, evs[k][i].kind,
                        (unsigned long long)evs[k][i].t, evs[k][i].a, evs[k][i].b);
                return;
            }
        if (nev[0] != nev[k]) {
            fz_fail(c, C_SPLIT, "A returns %zu events, %c returns %zu", nev[0], 'A' + k, nev[k]);
            return;
        }
    }
    fz_tr(c, "three splits, %zu identical events", nev[0]);
}

/* ─────────────────────────── the generator ─────────────────────────── */

/* A frame encoded here (bsk_phy.h, header), without fr_encode: class, length and sum may be made wrong on purpose
 * below. */
static size_t encode(uint8_t *o, uint8_t cls, uint8_t seq, const uint8_t *msg, size_t n)
{
    size_t L = n + 8;
    uint16_t s = 0;
    o[0] = 0xF0;
    o[1] = (uint8_t)L;
    o[2] = (uint8_t)(L >> 8);
    o[3] = cls;
    o[4] = seq;
    memcpy(o + 5, msg, n);
    for (size_t i = 1; i + 3 < L; i++) s = (uint16_t)(s + o[i]);
    o[L - 3] = (uint8_t)s;
    o[L - 2] = (uint8_t)(s >> 8);
    o[L - 1] = 0x55;
    return L;
}

/* A burst chunk into `o` (at least 300 free bytes, 4200 for long noise). */
static size_t chunk(fz_rng_t *r, uint8_t *o, size_t room)
{
    uint8_t msg[BSK_MSG_MAX];
    size_t n, L;
    uint32_t k = fz_below(r, 100);
    if (k < 25) {                                       /* a frame from the 135 traces (sim/sources135.c) */
        n = sources135_frame((src_id_t)fz_below(r, SRC_N), o, room);
        if (n) return n;
    }
    if (k < 55) {                                       /* a valid frame, at the length limits */
        uint32_t q = fz_below(r, 6);
        n = q == 0 ? 1 : q == 1 ? BSK_MSG_MAX : q == 2 ? BSK_MSG_MAX - 1 : 1 + fz_below(r, BSK_MSG_MAX);
        for (size_t i = 0; i < n; i++) msg[i] = (uint8_t)fz_next(r);
        return encode(o, (uint8_t)(1 + fz_below(r, 3)), (uint8_t)fz_next(r), msg, n);
    }
    if (k < 75) {                                       /* a frame damaged one way */
        n = 1 + fz_below(r, 64);
        for (size_t i = 0; i < n; i++) msg[i] = (uint8_t)fz_next(r);
        L = encode(o, (uint8_t)(1 + fz_below(r, 3)), (uint8_t)fz_next(r), msg, n);
        switch (fz_below(r, 7)) {
        case 0: o[fz_below(r, (uint32_t)L)] ^= (uint8_t)(1u << fz_below(r, 8)); break;   /* one bit */
        case 1: return 1 + fz_below(r, (uint32_t)L - 1);                                  /* truncated */
        case 2:                                                                           /* class outside 1..3, correct sum */
            return encode(o, (uint8_t)(fz_chance(r, 1, 3) ? 0 : fz_chance(r, 1, 2) ? 4 : 4 + fz_below(r, 252)), o[4], msg, n);
        case 3: o[L - 1] = (uint8_t)fz_next(r); break;                                    /* end byte */
        case 4: {                                                                         /* announced length */
            static const uint16_t EDGES[] = {0, 1, 7, 8, 9, 254, 255, 256, 0x0109, 0xFFFF};
            uint16_t v = EDGES[fz_below(r, sizeof EDGES / sizeof EDGES[0])];
            o[1] = (uint8_t)v;
            o[2] = (uint8_t)(v >> 8);
            break;
        }
        case 5: o[L - 3] ^= 0x01; break;                                                  /* sum */
        default: return L;
        }
        return L;
    }
    if (k < 85) {                                       /* a frame start alone */
        o[0] = 0xF0;
        n = 1 + fz_below(r, 3);
        for (size_t i = 1; i < n; i++) o[i] = (uint8_t)(fz_chance(r, 1, 2) ? fz_below(r, 260) : fz_next(r));
        return n;
    }
    if (k < 97) {                                       /* noise, F0s and 55s */
        n = 1 + fz_below(r, 64);
        for (size_t i = 0; i < n; i++) {
            uint32_t q = fz_below(r, 4);
            o[i] = q == 0 ? 0xF0 : q == 1 ? 0x55 : (uint8_t)fz_next(r);
        }
        return n;
    }
    n = room < 4200 ? room : 4090 + fz_below(r, 110);   /* long noise, around RX_CAP */
    for (size_t i = 0; i < n; i++) o[i] = (uint8_t)(fz_chance(r, 1, 8) ? 0xF0 : fz_next(r));
    return n;
}

static uint32_t delay(fz_rng_t *r)
{
    static const uint32_t EDGES[] = {0, 1, 19999, 20000, 20001, 20002, 40002, 262143};
    switch (fz_below(r, 5)) {
    case 0: return 0;
    case 1: return fz_below(r, 2000);
    case 2: return EDGES[fz_below(r, sizeof EDGES / sizeof EDGES[0])];
    case 3: return fz_below(r, 100000);
    default: return 50 + fz_below(r, 500);
    }
}

size_t fz_gen(fz_rng_t *r, uint8_t *out, size_t cap)
{
    size_t n = 8;
    uint32_t nrec = 1 + fz_below(r, 14);
    for (size_t i = 0; i < 8; i++) out[i] = (uint8_t)fz_next(r);
    for (uint32_t k = 0; k < nrec && n + 6 + 8191 <= cap; k++) {
        uint32_t q = fz_below(r, 100), dt = delay(r);
        uint8_t kind = q < 78 ? 0 : q < 88 ? 3 : q < 94 ? 1 : 2;
        out[n] = (uint8_t)(kind | (uint8_t)fz_below(r, 64) << 2);
        out[n + 1] = (uint8_t)dt;
        out[n + 2] = (uint8_t)(dt >> 8);
        out[n + 3] = (uint8_t)(dt >> 16);
        n += 4;
        if (kind == 0) {
            size_t len = 0, h = n;
            uint32_t m = 1 + fz_below(r, 8);
            n += 2;
            for (uint32_t j = 0; j < m && len + 4200 <= 8191; j++) len += chunk(r, out + n + len, 8191 - len);
            out[h] = (uint8_t)len;
            out[h + 1] = (uint8_t)(len >> 8);
            n += len;
        }
    }
    return n;
}
