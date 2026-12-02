/* The log formats (components/journal/journal.c): every public bsk_journal_* function that writes a line, called with
 * each field at its limit, under LOG ON and under LOG ALL. Properties P1 (the sanitizers) and P6. This is an
 * enumeration (harness command `enum`), not a draw: the %s only receive internal tokens, and every product of the
 * limits is played.
 *
 * The limits: numbers at their extremes (0, 2^64 − 1 for an instant, INT32_MIN and INT32_MAX, 0 and 2^32 − 1, 0 and
 * 255); every value of every enumeration (states, errors, directions, results); the strings, each one their real
 * producer can give, the longest included:
 *   - the button `why` (components/session/cmd.c, cmd_mark_poll and cmd_button): NULL, every bsk_err_token, every
 *     bsk_state_name, "nomark", "lost";
 *   - the mark key (mark.c, key_of): 13 hex characters; 15 too, the room of BSK_STORE_KEY_MAX, beyond the producer
 *     (a margin, stated as such);
 *   - `skip=` (session.c, boot_decide; restore.c, restore_skip): nomark, storeer, timeout, limit;
 *   - `end=` (session.c, enter; restore.c, restore_track and restore_stop): arrived, stall, stop,
 *     changed, and every bsk_state_name;
 *   - `* sht40` (host.c, sensor_why): NULL, nack, crc, bus, stale.
 *
 * For each function, the report gives the longest line obtained, against BSK_JOURNAL_LINE (320, the vline buffer:
 * vsnprintf then put, journal.c) or against its own buffer (gesture 112, body08 80, xdetect 48, the `* lost <n>` line
 * of bsk_journal_lost 24, m of lost_line), and against 320, the transport line (the capacity bsk_journal.h publishes,
 * BSK_JOURNAL_LINE, on which host_usb.c sizes the journal_task buffer). A vline line of 320 bytes or more would be
 * truncated by vsnprintf and read past its buffer by put: ASan would stop it (P1).
 *
 * The campaign (fz_gen, fz_run) draws the same calls at random among these limits: a case is a sequence of calls, each
 * [function][one byte per field, the index of the limit]. */
#define _POSIX_C_SOURCE 200809L

#include <string.h>

#include "bsk_contract.h"
#include "bsk_journal.h"
#include "fuzz.h"

const char   FZ_TARGET[] = "journal";
const size_t FZ_CAP = 8192;

enum { C_LINE, C_BUFFER, C_TRANSPORT, C_N };

const fz_check_t FZ_CHECKS[] = {
    [C_LINE] = {"P1", "vline", "journal.c, vline: each format, its fields at their longest, fits in "
                                "BSK_JOURNAL_LINE (320); "
                                "otherwise vsnprintf truncates and put reads beyond the buffer"},
    [C_BUFFER] = {"P1", "buffer", "journal.c: gesture (112), body08 (80), xdetect (48), lost (24) and each chunk "
                                  "of bytes (BSK_JOURNAL_LINE, PRE_FITS) fit in their buffer"},
    [C_TRANSPORT] = {"P6", "transport", "bsk_journal.h, BSK_JOURNAL_LINE: each line taken by bsk_journal_take fits in "
                                        "320 bytes, the capacity it publishes and the buffer of journal_task (host_usb.c)"},
};
const size_t FZ_N_CHECKS = C_N;

/* ─────────────────────────── the limits ─────────────────────────── */

static const uint64_t T64[] = {0, 999, UINT64_MAX};
static const int32_t  I32[] = {INT32_MIN, -1, 0, INT32_MAX};
static const uint32_t U32[] = {0, UINT32_MAX};
static const uint8_t  U8[] = {0, 0xFF};
static const char *const KEYS[] = {"01030800bf087", "fffffffffffff", "ffffffffffffff0", ""};   /* 13, 13, 15 (margin), empty */
static const char *const SKIP[] = {"nomark", "storeer", "timeout", "limit"};
static const char *const END[] = {"arrived", "stall", "stop", "changed"};
static const char *const SHT[] = {NULL, "nack", "crc", "bus", "stale"};
/* bsk_journal_lost: one failed write, then 2^24 (the count saturates at LOST_N, 2^24 − 1, journal.c): the count of
 * `* lost <n>` at its longest. */
static const uint32_t LOSTS[] = {1, 1u << 24};

#define N(a) (sizeof(a) / sizeof((a)[0]))
#define N_STATES 8u      /* SESSION_OFF..SESSION_FAULT */
#define N_MOTIONS 8u     /* MOTION_IDLE..MOTION_ABORTED */
#define N_ERRS 16u       /* E_OK..E_DESYNC */

static uint64_t fake_clock;
static uint64_t read_clock(void) { return fake_clock; }

/* The button `why`: NULL, 16 error tokens, 8 state names, "nomark", "lost". */
static const char *why_btn(unsigned i)
{
    if (i == 0) return NULL;
    if (i <= N_ERRS) return bsk_err_token((bsk_err_t)(i - 1));
    if (i <= N_ERRS + N_STATES) return bsk_state_name((uint8_t)(i - 1 - N_ERRS));
    return i == N_ERRS + N_STATES + 1 ? "nomark" : "lost";
}
#define N_WHY_BTN (3u + N_ERRS + N_STATES)

static const char *why_end(unsigned i) { return i < N(END) ? END[i] : bsk_state_name((uint8_t)(i - N(END))); }
#define N_WHY_END (N(END) + N_STATES)

/* ─────────────────────────── the functions ─────────────────────────── */

/* Each function: its name, the number of limits of each of its fields (the first: LOG ON, LOG ALL; the second: the
 * clock or the instant), and the buffer its lines are measured against. */
typedef struct {
    const char *name;
    unsigned    count[9];
    unsigned    k;
    unsigned    buffer;   /* BSK_JOURNAL_LINE for vline and the chunks; its own buffer otherwise */
} fn_t;

enum { F_RX, F_TX, F_REFUSED, F_ERROR, F_SESSION, F_HANDSHAKE, F_MOTION, F_LENS, F_RING, F_GESTURE, F_BODY08, F_BTN, F_MARK,
       F_RESTORE, F_SKIP, F_END, F_XDETECT, F_BOUNCE, F_RAIL, F_SHT40, F_RESEND, F_GIVEUP, F_LOST, F_N };

/* For a frame: the message length, the fill, the class and the sequence, the type, a second frame that differs in
 * every other byte (the difference form of LOG ALL). */
static const uint16_t FLEN[] = {1, 64, 65, 128, BSK_MSG_MAX};
static const uint8_t  FTYPE[] = {0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x0A, 0xFF};

static const fn_t FN[F_N] = {
    [F_RX] = {"bsk_journal_rx", {2, N(T64), N(FLEN), 2, 2, N(FTYPE), 2}, 7, 320},
    [F_TX] = {"bsk_journal_tx", {2, N(T64), N(FLEN), 2, 2, N(FTYPE), 2}, 7, 320},
    [F_REFUSED] = {"bsk_journal_refused", {2, N(T64), N(FLEN), 2, 2}, 5, 320},
    [F_ERROR] = {"bsk_journal_error", {2, N(T64), N_ERRS, 5, 2}, 5, 320},
    [F_SESSION] = {"bsk_journal_session", {2, N(T64), N_STATES, N_ERRS}, 4, 320},
    [F_HANDSHAKE] = {"bsk_journal_handshake", {2, N(T64), 3, N(T64)}, 4, 320},
    [F_MOTION] = {"bsk_journal_motion", {2, N(T64), N_MOTIONS}, 3, 320},
    [F_LENS] = {"bsk_journal_lens", {2, N(T64), N(U8), N(U8)}, 4, 320},
    [F_RING] = {"bsk_journal_ring", {2, N(T64), 2}, 3, 320},
    [F_GESTURE] = {"bsk_journal_gesture", {2, N(T64), N(I32), N(U32), N(U32), N(U32)}, 6, 112},
    [F_BODY08] = {"bsk_journal_body08", {2, N(T64), N(U8), 2}, 4, 80},
    [F_BTN] = {"bsk_journal_btn", {2, N(T64), 3, 3, N_WHY_BTN}, 5, 320},
    [F_MARK] = {"bsk_journal_mark", {2, N(T64), 4, N(KEYS), 2, N(I32), 3}, 7, 320},
    [F_RESTORE] = {"bsk_journal_restore", {2, N(T64), N(I32), 3, 2, N(I32), 1 + N(I32)}, 7, 320},
    [F_SKIP] = {"bsk_journal_restore_skip", {2, N(T64), N(SKIP), 2, 2, N(I32)}, 6, 320},
    [F_END] = {"bsk_journal_restore_end", {2, N(T64), N_WHY_END}, 3, 320},
    [F_XDETECT] = {"bsk_journal_xdetect", {2, N(T64), 2}, 3, 48},
    [F_BOUNCE] = {"bsk_journal_xdetect_bounce", {2, N(T64)}, 2, 320},
    [F_RAIL] = {"bsk_journal_rail_fault", {2, N(T64), 2, 2, 2}, 5, 320},
    [F_SHT40] = {"bsk_journal_sht40", {2, N(T64), N(SHT)}, 3, 320},
    [F_RESEND] = {"bsk_journal_resend", {2, N(T64), N(U8), N(U8), N_ERRS}, 5, 320},
    [F_GIVEUP] = {"bsk_journal_giveup", {2, N(T64), N(U8), N_ERRS}, 4, 320},
    [F_LOST] = {"bsk_journal_lost", {2, 1, N(LOSTS)}, 3, 24},   /* no instant; m[24] of lost_line, journal.c */
};

static bsk_frame_t make_frame(const unsigned *v, bool other)
{
    bsk_frame_t f;
    memset(&f, 0, sizeof f);
    f.len = FLEN[v[2]];
    f.cls = v[3] ? 3 : 1;
    f.seq = v[3] ? 0xFF : 0;
    for (size_t i = 0; i < f.len; i++) f.msg[i] = v[4] ? 0xFF : 0x00;
    if (other)
        for (size_t i = 1; i < f.len; i += 2) f.msg[i] ^= 0x5A;
    return f;
}

/* The call of function `f` at limits `v` (v[0]: LOG ALL; v[1]: the clock or the instant). */
static void call(unsigned f, const unsigned *v)
{
    uint64_t t = T64[v[1]];
    bsk_mark_t m;
    fake_clock = t;
    bsk_journal_set(true, v[0] != 0);
    switch (f) {
    case F_RX:
    case F_TX: {
        bsk_frame_t a = make_frame(v, false), b;
        a.msg[0] = FTYPE[v[5]];
        b = make_frame(v, true);
        b.msg[0] = a.msg[0];
        b.seq = (uint8_t)(a.seq + 7);
        if (f == F_RX) bsk_journal_rx(&a, t);
        else bsk_journal_tx(&a);
        if (v[6] && f == F_RX) bsk_journal_rx(&b, t);
        else if (v[6]) bsk_journal_tx(&b);
        break;
    }
    case F_REFUSED: {
        bsk_frame_t a = make_frame(v, false);
        bsk_journal_refused(&a);
        break;
    }
    case F_ERROR: {
        static const uint16_t RN[] = {0, 1, 256, 257, 65535};
        bsk_phy_raw_t r;
        r.n = RN[v[3]];
        r.len = r.n < 256 ? r.n : 256;
        memset(r.b, v[4] ? 0xFF : 0, sizeof r.b);
        bsk_journal_error((bsk_err_t)v[2], &r, t);
        break;
    }
    case F_SESSION: bsk_journal_session((uint8_t)v[2], (bsk_err_t)v[3]); break;
    case F_HANDSHAKE: bsk_journal_handshake((bsk_hs_t)v[2], T64[v[3]]); break;
    case F_MOTION: bsk_journal_motion((uint8_t)v[2]); break;
    case F_LENS: bsk_journal_lens(U8[v[2]], U8[v[3]]); break;
    case F_RING: bsk_journal_ring(v[2] != 0); break;
    case F_GESTURE: bsk_journal_gesture(I32[v[2]], U32[v[3]], U32[v[4]], U32[v[5]]); break;
    case F_BODY08: bsk_journal_body08(U8[v[2]], v[3] != 0); break;
    case F_BTN: bsk_journal_btn((bsk_btn_t)v[2], (bsk_btn_result_t)v[3], why_btn(v[4])); break;
    case F_MARK:
        m = (bsk_mark_t){.position = I32[v[5]], .approach_dir = (bsk_approach_t)v[6]};
        bsk_journal_mark((bsk_mark_ev_t)v[2], KEYS[v[3]], v[4] ? &m : NULL);
        break;
    case F_RESTORE:
        m = (bsk_mark_t){.position = I32[v[2]], .approach_dir = (bsk_approach_t)v[3]};
        bsk_journal_restore(&m, v[4] != 0, I32[v[5]], v[6] ? I32[v[6] - 1] : -1);
        break;
    case F_SKIP:
        m = (bsk_mark_t){.position = I32[v[5]], .approach_dir = BSK_APPROACH_UNKNOWN};
        bsk_journal_restore_skip(SKIP[v[2]], v[3] != 0, v[4] ? &m : NULL);
        break;
    case F_END: bsk_journal_restore_end(why_end(v[2])); break;
    case F_XDETECT: bsk_journal_xdetect(v[2] != 0, t); break;
    case F_BOUNCE: bsk_journal_xdetect_bounce(t); break;
    case F_RAIL: bsk_journal_rail_fault(v[2] ? BSK_RAIL_MOTOR : BSK_RAIL_LOGIC, v[3] != 0, v[4] != 0, t); break;
    case F_SHT40: bsk_journal_sht40(SHT[v[2]]); break;
    case F_RESEND: bsk_journal_resend(U8[v[2]], U8[v[3]], (bsk_err_t)v[4]); break;
    case F_GIVEUP: bsk_journal_giveup(U8[v[2]], (bsk_err_t)v[3]); break;
    case F_LOST:                                    /* the `* lost <n>` line, under LOG ALL only (bsk_journal.h) */
        for (uint32_t k = 0; k < LOSTS[v[2]]; k++) bsk_journal_lost();
        break;
    default: break;
    }
}

/* The lines the call produced, all taken, each judged; returns the longest. */
static size_t take(fz_ctx_t *c, unsigned f, size_t *nl)
{
    static char b[4096];
    uint32_t gen;
    size_t n, max = 0;
    *nl = 0;
    while ((n = bsk_journal_take(b, sizeof b, &gen)) > 0) {
        (*nl)++;
        if (n > max) max = n;
        b[n < sizeof b ? n : sizeof b - 1] = '\0';
        fz_tr(c, "  %zu: %s", n, b);
        if (n >= 320) fz_fail(c, C_TRANSPORT, "%s: a line of %zu bytes", FN[f].name, n);
        else if (n >= FN[f].buffer) fz_fail(c, FN[f].buffer == 320 ? C_LINE : C_BUFFER, "%s: a line of %zu bytes, "
                                            "buffer of %u", FN[f].name, n, FN[f].buffer);
    }
    return max;
}

static void init_all(void)
{
    bsk_journal_init(read_clock);
    bsk_journal_set(false, false);
    {
        static char b[4096];
        uint32_t gen;
        while (bsk_journal_take(b, sizeof b, &gen)) {}
    }
}

/* ─────────────────────────── the campaign ─────────────────────────── */

void fz_run(fz_ctx_t *c, const uint8_t *d, size_t n)
{
    size_t i = 0;
    init_all();
    while (i < n && c->check < 0) {
        unsigned f = d[i++] % F_N, v[9] = {0}, k;
        size_t nl;
        for (k = 0; k < FN[f].k; k++) v[k] = (i < n ? d[i++] : 0) % FN[f].count[k];
        fz_tr(c, "%s", FN[f].name);
        call(f, v);
        (void)take(c, f, &nl);
    }
}

size_t fz_gen(fz_rng_t *r, uint8_t *out, size_t cap)
{
    uint32_t nc = 1 + fz_below(r, 40);
    size_t n = 0;
    for (uint32_t j = 0; j < nc && n + 10 <= cap; j++) {
        unsigned f = fz_below(r, F_N);
        out[n++] = (uint8_t)f;
        for (unsigned k = 0; k < FN[f].k; k++)    /* the 2^24 calls of bsk_journal_lost: the enumeration only */
            out[n++] = (uint8_t)(f == F_LOST && k == 2 ? 0 : fz_below(r, FN[f].count[k]));
    }
    return n;
}

/* ─────────────────────────── the enumeration ─────────────────────────── */

int fz_cmd(int argc, char **argv)
{
    fz_ctx_t c = {.check = -1};
    unsigned long total = 0;
    if (argc != 1 || strcmp(argv[0], "enum")) return -1;
    init_all();
    printf("%-28s %8s %7s %9s %8s\n", "function", "calls", "lines", "longest", "buffer");
    for (unsigned f = 0; f < F_N; f++) {
        unsigned v[9] = {0};
        unsigned long calls = 0, lines = 0;
        size_t max = 0;
        for (;;) {
            size_t nl, m;
            unsigned k;
            call(f, v);
            m = take(&c, f, &nl);
            if (m > max) max = m;
            lines += nl;
            calls++;
            for (k = 0; k < FN[f].k && ++v[k] == FN[f].count[k]; k++) v[k] = 0;
            if (k == FN[f].k) break;
        }
        total += calls;
        printf("%-28s %8lu %7lu %9zu %8u\n", FN[f].name, calls, lines, max, FN[f].buffer);
    }
    if (c.check >= 0) printf("FAILURE %s %s: %s\n", FZ_CHECKS[c.check].prop, FZ_CHECKS[c.check].name, c.why);
    printf("SUMMARY journal enum: %lu calls, %s\n", total, c.check < 0 ? "each line within its buffer" : "one mismatch");
    return c.check < 0 ? 0 : 1;
}
