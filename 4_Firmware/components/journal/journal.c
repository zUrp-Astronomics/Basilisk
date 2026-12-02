/* The debug journal: LOG's ring and the RAM recording (CAPTURE), line formats in 7_Docs/PROTOCOL.md
 * § 3. The ring has a single producer (SESSION) and a
 * single consumer (USB journal task); entries are [16-bit length][32-bit generation][bytes],
 * published with release/acquire ordering, no lock. LOG OFF changes the generation; USB must
 * check it under the output mutex to discard records already taken from an older generation.
 * The recording receives LOG ALL's lines without the rate limit or the ring. */
#include "bsk_journal.h"

#include <stdarg.h>
#include <stdatomic.h>
#include <stdio.h>
#include <string.h>

#include "bsk_contract.h"
#include "bsk_flow.h"
#include "phy_common.h"

#define RING     8192u
#define PER_S    30u
#define TR_PER_S 30u     /* Transitions have a separate quota within the same window. */
#define CHUNK    64u
/* Longest +<offset>/<length>#<id> marker: off and n (16-bit) on 5 digits, id (32-bit) on 10. */
#define MARK_MAX 24u
#define LOST_N   0xFFFFFFu   /* Consumer loss count packed with its generation. */
#define HDR      6u      /* Entry header: two length bytes and four generation bytes. */

/* hex_chunk appends its snprintf results into a BSK_JOURNAL_LINE buffer: a prefix that fits a
 * size-byte buffer, the marker and 64 hex bytes must fit with the terminator, so its append
 * offsets never exceed the line and no later size goes negative. Every prefix buffer passed to
 * hex_lines or frame_all asserts this at its declaration. Marker fields come from fr_encode (at
 * most BSK_FRAME_MAX) or a bsk_phy_raw_t (uint16_t), and a uint32_t counter. */
#define PRE_FITS(size) ((size) - 1u + MARK_MAX + 3u * CHUNK < BSK_JOURNAL_LINE)

/* Only these periodic direction/type pairs use delta encoding under LOG ALL, whatever their
 * length, including frames with appended messages; other frames are emitted in full. */
static const struct { bool rx; uint8_t type; } KEYS[] = {{false, 0x03}, {false, 0x04}, {true, 0x02}, {true, 0x05},
                                                        {true, 0x06}};
#define N_REF (sizeof KEYS / sizeof KEYS[0])   /* One delta reference per direction/type pair. */

/* Last emitted frame and inferred sequence increment for one direction/type pair. */
typedef struct {
    bool     have;
    uint8_t  cls, seq, step;
    uint16_t len;
    uint8_t  msg[BSK_MSG_MAX];
} ref_t;

static struct {
    uint64_t (*clock)(void);
    bool     on;
    _Atomic bool all;            /* Producer writes; bsk_journal_lost also reads. */
    uint8_t  ring[RING];
    _Atomic uint32_t head;       /* Producer-owned index. */
    _Atomic uint32_t tail;       /* Consumer-owned index. */
    _Atomic uint32_t gen;
    uint32_t dropped;            /* Producer losses: quota suppression and ring overflow. */
    _Atomic uint32_t lost;       /* Consumer output failures. */
    bool     win;
    uint64_t win_ms;
    uint32_t win_n, win_rx;
    uint32_t win_tr;
    uint32_t frames;
    ref_t    ref[N_REF];
    uint32_t seen;
    uint32_t unsaid;             /* Pending producer loss report under LOG ALL. */
    /* Pending consumer loss report: generation in the high 32 bits, count in the low 32 bits. */
    _Atomic uint64_t lost_unsaid;
} j;

/* The recording (CAPTURE): its delta references and frame number (#<id>) are its own, reset at
 * each start, so it depends neither on LOG nor on LOG's losses. Written by the producer only;
 * read by the unloading task once stopped (bsk_journal.h). */
static struct {
    char    *buf;
    size_t   size, used;
    uint32_t lines, frames;
    bool     run, full, have;
    ref_t    ref[N_REF];
} rec;

static uint64_t now_us(void) { return j.clock ? j.clock() : 0; }

/* Append a line and its terminator to the recording; false if it is not running or has just
 * stopped full. */
static bool rec_put(const char *b, size_t n)
{
    if (!rec.run) return false;
    if (rec.size - rec.used < n + 1) {
        rec.run = false;
        rec.full = true;
        return false;
    }
    memcpy(rec.buf + rec.used, b, n);
    rec.buf[rec.used + n] = '\n';
    rec.used += n + 1;
    rec.lines++;
    return true;
}

static void rec_vline(const char *fmt, va_list ap) __attribute__((format(printf, 1, 0)));
static void rec_vline(const char *fmt, va_list ap)
{
    char s[BSK_JOURNAL_LINE];
    int n = vsnprintf(s, sizeof s, fmt, ap);
    rec_put(s, (size_t)n);
}


static bool room(size_t n)
{
    uint32_t h = atomic_load_explicit(&j.head, memory_order_relaxed);
    uint32_t t = atomic_load_explicit(&j.tail, memory_order_acquire);
    uint32_t used = (h - t + RING) % RING;
    return RING - 1 - used >= n + HDR;
}

static void put_raw(const char *b, size_t n)
{
    uint32_t h = atomic_load_explicit(&j.head, memory_order_relaxed);
    uint32_t g = atomic_load_explicit(&j.gen, memory_order_relaxed);
    j.ring[h] = (uint8_t)(n & 0xFF);
    h = (h + 1) % RING;
    j.ring[h] = (uint8_t)(n >> 8);
    h = (h + 1) % RING;
    for (unsigned k = 0; k < 4; k++, h = (h + 1) % RING) j.ring[h] = (uint8_t)(g >> 8 * k);
    for (size_t i = 0; i < n; i++, h = (h + 1) % RING) j.ring[h] = (uint8_t)b[i];
    atomic_store_explicit(&j.head, h, memory_order_release);
}

/* Reserve room for both the pending loss marker and the next line, or enqueue neither. The next
 * visible record must not precede its loss report. */
static bool put(const char *b, size_t n)
{
    char m[24];
    int k = j.unsaid ? snprintf(m, sizeof m, "* lost %lu", (unsigned long)j.unsaid) : 0;
    if (!room(n + (k ? (size_t)k + HDR : 0))) {
        j.dropped++;
        if (atomic_load_explicit(&j.all, memory_order_relaxed)) j.unsaid++;
        return false;
    }
    if (k) put_raw(m, (size_t)k);
    j.unsaid = 0;
    put_raw(b, n);
    return true;
}

static size_t lost_line(char *buf, size_t cap, uint32_t *gen)
{
    char m[24];
    uint64_t v = atomic_exchange_explicit(&j.lost_unsaid, 0, memory_order_acq_rel);
    int n;
    if (!(v & LOST_N)) return 0;
    n = snprintf(m, sizeof m, "* lost %lu", (unsigned long)(v & LOST_N));
    *gen = (uint32_t)(v >> 32);
    if ((size_t)n > cap) n = (int)cap;
    memcpy(buf, m, (size_t)n);
    return (size_t)n;
}

size_t bsk_journal_take(char *buf, size_t cap, uint32_t *gen)
{
    uint32_t t = atomic_load_explicit(&j.tail, memory_order_relaxed);
    uint32_t h = atomic_load_explicit(&j.head, memory_order_acquire);
    size_t n = lost_line(buf, cap, gen);
    if (n) return n;
    if (h == t) return 0;
    n = j.ring[t];
    t = (t + 1) % RING;
    n |= (size_t)j.ring[t] << 8;
    t = (t + 1) % RING;
    *gen = 0;
    for (unsigned k = 0; k < 4; k++, t = (t + 1) % RING) *gen |= (uint32_t)j.ring[t] << 8 * k;
    for (size_t i = 0; i < n; i++, t = (t + 1) % RING)
        if (i < cap) buf[i] = (char)j.ring[t];
    atomic_store_explicit(&j.tail, t, memory_order_release);
    return n > cap ? cap : n;
}

uint32_t bsk_journal_gen(void) { return atomic_load_explicit(&j.gen, memory_order_acquire); }

/* Read generation before LOG ALL: bsk_journal_set disables ALL before advancing generation. A
 * concurrent loss is therefore either tagged with the old generation or not reported as an ALL
 * loss. */
void bsk_journal_lost(void)
{
    uint32_t g = atomic_load_explicit(&j.gen, memory_order_seq_cst);
    uint64_t v, w;
    atomic_fetch_add_explicit(&j.lost, 1, memory_order_relaxed);
    if (!atomic_load_explicit(&j.all, memory_order_seq_cst)) return;
    v = atomic_load_explicit(&j.lost_unsaid, memory_order_relaxed);
    do {
        uint64_t k = (uint32_t)(v >> 32) == g ? v & LOST_N : 0;
        w = (uint64_t)g << 32 | (k < LOST_N ? k + 1 : k);
    } while (!atomic_compare_exchange_weak_explicit(&j.lost_unsaid, &v, w, memory_order_acq_rel, memory_order_relaxed));
}

uint32_t bsk_journal_dropped(void) { return j.dropped + atomic_load_explicit(&j.lost, memory_order_relaxed); }


/* Traffic and state transitions have separate quotas so a noisy bus cannot consume all lifecycle
 * diagnostics. LOG ALL frames bypass the traffic quota; local exceptions preserve sparse
 * user/configuration events. Ring overflow remains possible on every path. */

static void window(uint64_t t_us)
{
    uint64_t ms = t_us / 1000;
    if (!j.win || ms >= j.win_ms + 1000) {
        uint32_t supp = j.win ? j.win_rx : 0;
        j.win = true;
        j.win_ms = ms;
        j.win_n = j.win_rx = j.win_tr = 0;
        if (supp) {
            char b[40];
            int n = snprintf(b, sizeof b, "* rxflood %lu", (unsigned long)supp);
            j.win_n = 1;
            put(b, (size_t)n);
        }
    }
}

/* Admit all requested lines together; count a suppressed RX frame or error once in rxflood,
 * regardless of its chunk count. */
static bool admit(uint32_t lines, bool rx, uint64_t t_us)
{
    window(t_us);
    if (j.win_n + lines > PER_S) {
        j.dropped += lines;
        if (rx) j.win_rx++;
        return false;
    }
    j.win_n += lines;
    return true;
}

static bool admit_tr(uint64_t t_us)
{
    window(t_us);
    if (j.win_tr >= TR_PER_S) {
        j.dropped++;
        return false;
    }
    j.win_tr++;
    return true;
}

/* Every format in this file, with its fields at their longest, fits BSK_JOURNAL_LINE (the longest,
 * restore with via=, is under 130 bytes): the snprintf return value is passed on without
 * truncation handling. */
static void vline(const char *fmt, va_list ap) __attribute__((format(printf, 1, 0)));
static void vline(const char *fmt, va_list ap)
{
    char b[BSK_JOURNAL_LINE];
    int n = vsnprintf(b, sizeof b, fmt, ap);
    put(b, (size_t)n);
}

/* A quota-limited line; the recording takes it without quota. */
static void line(bool rx, uint64_t t_us, const char *fmt, ...) __attribute__((format(printf, 3, 4)));
static void line(bool rx, uint64_t t_us, const char *fmt, ...)
{
    va_list ap;
    if (rec.run) {
        va_start(ap, fmt);
        rec_vline(fmt, ap);
        va_end(ap);
    }
    if (!j.on || !admit(1, rx, t_us)) return;
    va_start(ap, fmt);
    vline(fmt, ap);
    va_end(ap);
}

/* Session, motion and restore lines bypass the traffic quota under their own count (admit_tr);
 * the recording takes them like any line. */
static void transition(uint64_t t_us, const char *fmt, ...) __attribute__((format(printf, 2, 3)));
static void transition(uint64_t t_us, const char *fmt, ...)
{
    va_list ap;
    if (rec.run) {
        va_start(ap, fmt);
        rec_vline(fmt, ap);
        va_end(ap);
    }
    if (!j.on || !admit_tr(t_us)) return;
    va_start(ap, fmt);
    vline(fmt, ap);
    va_end(ap);
}


/* Do not suppress a periodic 0x04 carrying 0x1D or a 0x06 carrying an acknowledgement: otherwise
 * a goto would leave no TX/RX record under LOG ON. */
static bool periodic_rx(const bsk_frame_t *f)
{
    uint8_t t = f->msg[0];
    return t == 0x02 || t == 0x05 || (t == 0x06 && f->len <= BSK_FLOW_LEN06);
}

static bool periodic_tx(const bsk_frame_t *f)
{
    uint8_t t = f->msg[0];
    return t == 0x03 || (t == 0x04 && f->len <= BSK_FLOW_LEN04);
}

/* Format into s (BSK_JOURNAL_LINE bytes) the chunk of b starting at off, at most CHUNK bytes:
 * pre, the +<off>/<n>#<id> marker when n exceeds one chunk (PROTOCOL.md § 3), then hex
 * bytes; return its length. Formatting only: quota, losses and references stay with the
 * callers. PRE_FITS guarantees the fit. */
static size_t hex_chunk(char *s, const char *pre, const uint8_t *b, size_t off, size_t n, uint32_t id)
{
    size_t k = off + CHUNK < n ? CHUNK : n - off;
    int w = n > CHUNK ? snprintf(s, BSK_JOURNAL_LINE, "%s +%u/%u#%lu", pre, (unsigned)off, (unsigned)n, (unsigned long)id)
                      : snprintf(s, BSK_JOURNAL_LINE, "%s", pre);
    for (size_t i = 0; i < k; i++) w += snprintf(s + w, BSK_JOURNAL_LINE - (size_t)w, " %02X", b[off + i]);
    return (size_t)w;
}

/* n >= 1 bytes after pre, in 64-byte chunks with +<off>/<n>#<id> markers beyond one chunk.
 * Quota admission covers the whole frame, but ring overflow can lose individual chunks, and a
 * shorter last chunk may fit where an earlier one did not. LOG ALL already reports every
 * overflow in put(). Under LOG ON, report this line's lost chunks only if some chunk was
 * emitted, before the next chunk or line that fits, so the consumer can invalidate a partial
 * reconstruction; a wholly lost line is silent. put() counts each lost chunk in dropped. */
static void hex_lines(const char *pre, bool rx, const uint8_t *b, size_t n, uint64_t t_us)
{
    /* LOG ON losses before the first emitted chunk. */
    uint32_t id = ++j.frames, before = 0;
    bool out = false;                              /* At least one chunk has been emitted. */
    if (!admit((uint32_t)((n + CHUNK - 1) / CHUNK), rx, t_us)) return;
    for (size_t off = 0; off < n; off += CHUNK) {
        char s[BSK_JOURNAL_LINE];
        size_t w = hex_chunk(s, pre, b, off, n, id);
        if (j.all) {
            put(s, w);
            continue;
        }
        j.unsaid += before;                        /* Reported ahead of this chunk if it fits. */
        if (put(s, w)) {
            out = true;
            before = 0;
        } else {
            j.unsaid -= before;
            if (out) j.unsaid++;
            else before++;
        }
    }
}


/* ref is one reader's delta references: live LOG (j.ref) or the recording (rec.ref). */
static ref_t *ref_of(ref_t *ref, bool rx, uint8_t type)
{
    for (size_t i = 0; i < N_REF; i++)
        if (KEYS[i].rx == rx && KEYS[i].type == type) return &ref[i];
    return NULL;
}

static void forget(ref_t *ref)
{
    for (size_t i = 0; i < N_REF; i++) ref[i].have = false;
}

/* Requires a reference with matching class and length. If the delta does not fit, the caller
 * writes the full frame. */
static bool diff_line(char *s, size_t cap, const char *pre, const ref_t *r, const bsk_frame_t *f)
{
    size_t w = (size_t)snprintf(s, cap, "%s ~%02X", pre, f->msg[0]);
    if (f->seq != (uint8_t)(r->seq + r->step)) w += (size_t)snprintf(s + w, cap - w, " s%02X", f->seq);
    for (size_t i = 1; i < f->len; i++) {
        if (f->msg[i] == r->msg[i]) continue;
        /* Reserve room for an offset marker, one byte and the terminator. */
        if (w + 8 >= cap) return false;
        if (i == 1 || f->msg[i - 1] == r->msg[i - 1]) w += (size_t)snprintf(s + w, cap - w, " %u=", (unsigned)(i - 1));
        w += (size_t)snprintf(s + w, cap - w, "%02X", f->msg[i]);
    }
    return true;
}

/* LOG ALL form of a frame against one reader's references: true when its delta against the
 * previous frame of its direction and type (same class and length) is in s (BSK_JOURNAL_LINE
 * bytes); false when it must be written in full. The frame becomes the reference for its
 * direction and type; 0x0A forgets them all because it changes the 0x05/0x06 layout. */
static bool against(ref_t *ref, char *s, const char *pre, bool rx, const bsk_frame_t *f)
{
    ref_t *r = ref_of(ref, rx, f->msg[0]);
    bool diff = r && r->have && r->cls == f->cls && r->len == f->len && diff_line(s, BSK_JOURNAL_LINE, pre, r, f);
    /* An omitted sequence number preserves the inferred increment; a full reference resets it to zero. */
    if (diff) r->step = (uint8_t)(f->seq - r->seq);
    else if (r) *r = (ref_t){.have = true, .cls = f->cls, .len = f->len};
    if (r) {
        r->seq = f->seq;
        memcpy(r->msg, f->msg, f->len);
    }
    if (f->msg[0] == 0x0A) forget(ref);
    return diff;
}

/* Under LOG ALL every frame bypasses the quota. A decoder can reconstruct deltas only from an
 * intact reference: references are also reset on logging configuration (bsk_journal_set) and
 * on any change in dropped. */
static void frame_all(const char *pre, bool rx, const bsk_frame_t *f, const uint8_t *b, size_t n)
{
    char s[BSK_JOURNAL_LINE];
    uint32_t d = bsk_journal_dropped();
    if (d != j.seen) {
        forget(j.ref);
        j.seen = d;
    }
    j.frames++;
    if (against(j.ref, s, pre, rx, f)) put(s, strlen(s));
    else for (size_t off = 0; off < n; off += CHUNK) put(s, hex_chunk(s, pre, b, off, n, j.frames));
}

/* Re-encode valid PHY frames with the shared codec to recover their wire representation; raw
 * malformed input is logged through bsk_journal_error instead. */
static void frame(const char *dir, bool rx, const bsk_frame_t *f, uint64_t t_us)
{
    uint8_t b[BSK_FRAME_MAX];
    char pre[40];
    size_t n = fr_encode(f->cls, f->seq, f->msg, f->len, b);
    _Static_assert(PRE_FITS(sizeof pre), "a frame's prefix, the marker and 64 bytes fit in BSK_JOURNAL_LINE");
    snprintf(pre, sizeof pre, "* %s %llu", dir, (unsigned long long)(t_us / 1000));
    if (j.all) frame_all(pre, rx, f, b, n);
    else hex_lines(pre, rx, b, n, t_us);
}

/* Record all chunks under id, or none: if the recording fills midway, the chunks already
 * written are withdrawn. */
static void rec_chunks(const char *pre, const uint8_t *b, size_t n, uint32_t id)
{
    char s[BSK_JOURNAL_LINE];
    size_t used = rec.used;
    uint32_t lines = rec.lines;
    for (size_t off = 0; off < n; off += CHUNK)
        if (!rec_put(s, hex_chunk(s, pre, b, off, n, id))) {
            rec.used = used;
            rec.lines = lines;
            return;
        }
}

/* Bytes that are not a frame seen on the wire (receive error, refusal): chunks, never deltas,
 * as under LOG ALL. */
static void rec_hex(const char *pre, const uint8_t *b, size_t n)
{
    if (rec.run) rec_chunks(pre, b, n, ++rec.frames);
}

/* LOG ALL form of a frame, against the recording's own references. */
static void rec_frame(const char *dir, bool rx, const bsk_frame_t *f, uint64_t t_us)
{
    uint8_t b[BSK_FRAME_MAX];
    char pre[40], s[BSK_JOURNAL_LINE];
    size_t n = fr_encode(f->cls, f->seq, f->msg, f->len, b);
    _Static_assert(PRE_FITS(sizeof pre), "a frame's prefix, the marker and 64 bytes fit in BSK_JOURNAL_LINE");
    snprintf(pre, sizeof pre, "* %s %llu", dir, (unsigned long long)(t_us / 1000));
    rec.frames++;
    if (against(rec.ref, s, pre, rx, f)) rec_put(s, strlen(s));
    else rec_chunks(pre, b, n, rec.frames);
}

/* The recording takes every frame; LOG ON mutes periodic ones. */
void bsk_journal_rx(const bsk_frame_t *f, uint64_t t_us)
{
    if (rec.run) rec_frame("rx", true, f, t_us);
    if (j.on && (j.all || !periodic_rx(f))) frame("rx", true, f, t_us);
}

void bsk_journal_tx(const bsk_frame_t *f)
{
    if (rec.run) rec_frame("tx", false, f, now_us());
    if (j.on && (j.all || !periodic_tx(f))) frame("tx", false, f, now_us());
}

void bsk_journal_error(bsk_err_t e, const bsk_phy_raw_t *raw, uint64_t t_us)
{
    char pre[96];
    int w;
    _Static_assert(PRE_FITS(sizeof pre), "an error's prefix, the marker and 64 bytes fit in BSK_JOURNAL_LINE");
    if (!raw->len) {
        line(true, t_us, "* rx %llu err=%s", (unsigned long long)(t_us / 1000), bsk_err_token(e));
        return;
    }
    w = snprintf(pre, sizeof pre, "* rx %llu err=%s n=%u", (unsigned long long)(t_us / 1000), bsk_err_token(e),
                 (unsigned)raw->n);
    if (raw->n > raw->len)
        (void)snprintf(pre + w, sizeof pre - (size_t)w, " omitted=%u", (unsigned)(raw->n - raw->len));
    rec_hex(pre, raw->b, raw->len);
    if (!j.on) return;
    hex_lines(pre, true, raw->b, raw->len, t_us);
}

/* Refusals remain rate-limited even under LOG ALL: they are not transmitted frames and can recur
 * on every pair. bench_core's refused counter survives suppression. */
void bsk_journal_refused(const bsk_frame_t *f)
{
    uint8_t b[BSK_FRAME_MAX];
    char pre[40];
    uint64_t t = now_us();
    size_t n;
    _Static_assert(PRE_FITS(sizeof pre), "a refusal's prefix, the marker and 64 bytes fit in BSK_JOURNAL_LINE");
    n = fr_encode(f->cls, f->seq, f->msg, f->len, b);
    snprintf(pre, sizeof pre, "* refused %llu", (unsigned long long)(t / 1000));
    rec_hex(pre, b, n);
    if (!j.on) return;
    hex_lines(pre, false, b, n, t);
}

void bsk_journal_session(uint8_t state, bsk_err_t last_error)
{
    uint64_t t = now_us();
    if (state == SESSION_FAULT)
        transition(t, "* session %llu %s %s", (unsigned long long)(t / 1000), bsk_state_name(state), bsk_err_token(last_error));
    else
        transition(t, "* session %llu %s", (unsigned long long)(t / 1000), bsk_state_name(state));
}

void bsk_journal_handshake(bsk_hs_t r, uint64_t up_us)
{
    static const char *const n[] = {"ok", "LENS_CS_never_high", "LENS_CS_stuck_high"};
    uint64_t t = now_us();
    if (r == BSK_HS_NEVER_HIGH)
        line(false, t, "* std %llu step=handshake result=%s", (unsigned long long)(t / 1000), n[r]);
    else
        line(false, t, "* std %llu step=handshake result=%s lens_cs_up_us=%llu", (unsigned long long)(t / 1000), n[r],
             (unsigned long long)up_us);
}

void bsk_journal_motion(uint8_t state)
{
    uint64_t t = now_us();
    transition(t, "* motion %llu %s", (unsigned long long)(t / 1000), bsk_motion_name(state));
}

void bsk_journal_lens(uint8_t off, uint8_t v)
{
    uint64_t t = now_us();
    line(false, t, "* lens %llu 0x05[%u]=%02X", (unsigned long long)(t / 1000), (unsigned)off, (unsigned)v);
}

void bsk_journal_ring(bool aperture)
{
    uint64_t t = now_us();
    line(false, t, "* ring %llu mode=%s source=0x05", (unsigned long long)(t / 1000), aperture ? "aperture" : "focus");
}

void bsk_journal_btn(bsk_btn_t press, bsk_btn_result_t r, const char *why)
{
    static const char *const p[] = {"short", "long", "held"};
    static const char *const n[] = {"ok", "er", "ignore"};
    uint64_t t = now_us();
    line(false, t, "* btn %llu press=%s result=%s%s%s", (unsigned long long)(t / 1000), p[press], n[r], why ? " why=" : "",
         why ? why : "");
}

/* dir= of mark and restore lines, indexed by approach_dir: mark.c (decode) and restore.c
 * (restore_init) only hold values 0..2. */
static const char *const DIR[] = {[BSK_APPROACH_UNKNOWN] = "unknown", [BSK_APPROACH_INCREASING] = "inc",
                                  [BSK_APPROACH_DECREASING] = "dec"};

void bsk_journal_mark(bsk_mark_ev_t ev, const char *key, const bsk_mark_t *m)
{
    static const char *const o[] = {"set", "clear", "store=er", "load=er"};
    uint64_t t = now_us();
    if (m)
        line(false, t, "* mark %llu %s key=%s pos=%ld dir=%s", (unsigned long long)(t / 1000), o[ev], key, (long)m->position,
             DIR[m->approach_dir]);
    else
        line(false, t, "* mark %llu %s key=%s", (unsigned long long)(t / 1000), o[ev], key);
}

void bsk_journal_restore(const bsk_mark_t *m, bool last, int32_t x, int32_t via)
{
    uint64_t t = now_us();
    if (via < 0)
        transition(t, "* restore %llu %s=%ld dir=%s x=%ld path=direct", (unsigned long long)(t / 1000),
                   last ? "pos" : "mark", (long)m->position, DIR[m->approach_dir], (long)x);
    else
        transition(t, "* restore %llu %s=%ld dir=%s x=%ld path=overshoot via=%ld", (unsigned long long)(t / 1000),
                   last ? "pos" : "mark", (long)m->position, DIR[m->approach_dir], (long)x, (long)via);
}

void bsk_journal_restore_skip(const char *why, bool last, const bsk_mark_t *m)
{
    uint64_t t = now_us();
    if (m) transition(t, "* restore %llu skip=%s %s=%ld", (unsigned long long)(t / 1000), why, last ? "pos" : "mark",
                      (long)m->position);
    else transition(t, "* restore %llu skip=%s", (unsigned long long)(t / 1000), why);
}

void bsk_journal_restore_end(const char *why)
{
    uint64_t t = now_us();
    transition(t, "* restore %llu end=%s", (unsigned long long)(t / 1000), why);
}

/* Bypass the general quota so LOG ALL traffic cannot hide a gesture summary. The fully expanded
 * line fits in b, including its terminator. */
void bsk_journal_gesture(int32_t pulses, uint32_t thirds, uint32_t frames, uint32_t capped)
{
    char b[112];
    uint64_t t = now_us();
    if (j.on || rec.run) {
        int n = snprintf(b, sizeof b, "* ring %llu gesture pulses=%ld thirds=%lu frames=%lu capped=%lu",
                         (unsigned long long)(t / 1000), (long)pulses, (unsigned long)thirds, (unsigned long)frames,
                         (unsigned long)capped);
        rec_put(b, (size_t)n);
        if (j.on) put(b, (size_t)n);
    }
}

/* Bypass the quota so the initialization configuration record survives startup traffic. */
void bsk_journal_body08(uint8_t flags, bool samyang)
{
    char b[80];
    uint64_t t = now_us();
    if (j.on || rec.run) {
        int n = snprintf(b, sizeof b, "* std %llu step=08 body_flags=%02X samyang=%s", (unsigned long long)(t / 1000),
                         (unsigned)flags, samyang ? "yes" : "no");
        rec_put(b, (size_t)n);
        if (j.on) put(b, (size_t)n);
    }
}

/* Use the PHY event timestamp, not observation time: absence records the cut time. Presence
 * changes bypass the general quota. */
void bsk_journal_xdetect(bool present, uint64_t t_us)
{
    char b[48];
    int n = snprintf(b, sizeof b, "* xdetect %llu %s", (unsigned long long)(t_us / 1000), present ? "present" : "absent");
    rec_put(b, (size_t)n);
    if (j.on) put(b, (size_t)n);
}

/* Rate-limit bounce records, unlike confirmed presence: contact chatter can generate one every
 * debounce interval. */
void bsk_journal_xdetect_bounce(uint64_t t_us)
{
    line(false, t_us, "* xdetect %llu bounce", (unsigned long long)(t_us / 1000));
}

/* Rate-limit thermal fault cycling. PHY activation counters remain available in DEBUG even when
 * these lines are lost. */
void bsk_journal_rail_fault(bsk_rail_t rail, bool active, bool on, uint64_t t_us)
{
    line(false, t_us, "* rail %llu %s %s cmd=%s", (unsigned long long)(t_us / 1000),
         rail == BSK_RAIL_MOTOR ? "motor" : "logic", active ? "fault" : "ok", on ? "on" : "off");
}

void bsk_journal_sht40(const char *why)
{
    uint64_t t = now_us();
    line(false, t, "* sht40 %llu %s%s", (unsigned long long)(t / 1000), why ? "lost why=" : "ok", why ? why : "");
}

void bsk_journal_resend(uint8_t type, uint8_t n, bsk_err_t why)
{
    uint64_t t = now_us();
    line(false, t, "* resend %llu msg=%02X n=%u why=%s", (unsigned long long)(t / 1000), (unsigned)type, (unsigned)n,
         bsk_err_token(why));
}

void bsk_journal_giveup(uint8_t type, bsk_err_t why)
{
    uint64_t t = now_us();
    line(false, t, "* resend %llu msg=%02X giveup why=%s", (unsigned long long)(t / 1000), (unsigned)type, bsk_err_token(why));
}


void bsk_journal_init(uint64_t (*clock_us)(void)) { j.clock = clock_us; }

/* Disable ALL before changing generation (bsk_journal_lost depends on this order). Reset delta
 * references on every logging configuration change. */
void bsk_journal_set(bool on, bool all)
{
    j.all = on && all;
    if (!on) atomic_fetch_add_explicit(&j.gen, 1, memory_order_release);
    j.on = on;
    j.win = false;
    j.unsaid = 0;
    forget(j.ref);
}

bool bsk_journal_on(void) { return j.on; }
bool bsk_journal_all(void) { return j.all; }

void bsk_journal_capture_init(char *buf, size_t size)
{
    rec.buf = buf;
    rec.size = size;
}

/* A start forgets the previous recording, references included: the first frame of each type is
 * written in full. */
void bsk_journal_capture_start(void)
{
    rec.used = 0;
    rec.lines = rec.frames = 0;
    rec.full = false;
    rec.have = rec.run = true;
    forget(rec.ref);
}

void bsk_journal_capture_stop(void) { rec.run = false; }

void bsk_journal_capture(bsk_journal_capture_t *s)
{
    *s = (bsk_journal_capture_t){.have = rec.have, .run = rec.run, .full = rec.full, .lines = rec.lines,
                                 .bytes = rec.used, .size = rec.size};
}

const char *bsk_journal_capture_data(void) { return rec.buf; }


const char *bsk_state_name(uint8_t state)
{
    static const char *const n[] = {"off", "powering", "identifying", "homing", "restoring", "ready", "recovering", "fault"};
    _Static_assert(sizeof n / sizeof n[0] == SESSION_FAULT + 1, "one name per SESSION state");
    return n[state];
}

const char *bsk_motion_name(uint8_t state)
{
    static const char *const n[] = {"idle", "planning", "commanded", "moving", "settling", "arrived", "stalled", "aborted"};
    _Static_assert(sizeof n / sizeof n[0] == MOTION_ABORTED + 1, "one name per MOTION state");
    return n[state];
}

const char *bsk_err_token(bsk_err_t e)
{
    static const char *const n[] = {"ok",       "timeout",     "framing",  "rejected",  "bus",  "stall",   "limit",
                                    "home_failed", "identity", "forbidden", "busy", "lost", "aborted", "nocap", "store",
                                    "desync", "bus"};   /* E_BUS_WRITTEN shares E_BUS's token. */
    _Static_assert(sizeof n / sizeof n[0] == E_BUS_WRITTEN + 1, "one token per error");
    return n[e];
}
