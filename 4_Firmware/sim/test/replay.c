/* The fake 135 replayed against the traces of a real Samyang AF 135 F1.8 FE, request by request: the reply the model
 * gives to each traced request is compared with the traced reply. Run by 4_Firmware/run.sh, with the directory of the
 * lens traces as its argument.
 *
 * The traces are the three files of 4_Firmware/traces named FULL, ASTRO and REBOOTS below; a line of them is cited as
 * `full:<line>`, `astro:<line>`, `reboots:<line>`. They are frozen captured data: the session table addresses them by
 * the same line numbers.
 *
 * What is compared: each pair board request -> lens reply present in the traces. The fake 135's reply equals the traced
 * reply byte for byte (class, sequence, sub-messages), except for the variable field declared below. Expected: 100 %. A
 * request with no traced reply is replayed to keep the state up to date; we only check that it is accepted without a
 * hang (the lens is neither stuck nor outside the model at the end of the session).
 *
 * Pairing. A traced reply of type T answers the last traced request of type T not yet paired;
 * a 10 00 answers the last request that starts a homing (0x10, or 0x40 'F' 0x32,
 * 7_Docs/E-Mount/samyang.md § 6.3); a 0x40 reply the last 0x40 request with the same command and sub-command;
 * a 0x06 the 0x04 with the same sequence (full:71-73). The 0x40 notifications 'W', 'H', 'L' answer
 * nothing: spontaneous transmissions, counted, not compared ('W' comes from the switch and the button, which
 * the model does not have; 'H' and 'L' from the fork, which the model emits but not at the times of the
 * user's ring). The model's reply is the first frame of the same type (same 0x40 command, same
 * sequence for a 0x06) emitted after the request.
 *
 * The variable field, the only one: 0x40 'F' FA, data 0-1, the lens position. After a homing, it depends on the real
 * edge of the fork and on the overshoot at stop (samyang.md § 3.1: the position is recomputed from the edge, then set),
 * and, between two requests, on the user's ring, which the model does not have. The traces read 14735, 14610 and 14673
 * after three similar homings (reboots:281, reboots:523, reboots:558). The 0x06 is compared whole.
 *
 * Clock. Each tx/rx line carries the board's clock, in ms (7_Docs/E-Mount/traces.md § 0, "Clocks"); any
 * other line takes that of the nearest tx/rx line, shifted by the gap between their journal
 * timestamps. The replay is aligned on the replies: when the model's reply arrives dt earlier or
 * later than the traced reply, everything the board emitted afterwards is shifted by dt (a board
 * waits for its reply before going on). The 0x06 does not realign the clock: the loop follows the VD.
 *
 * Replay assumptions (what the traces do not contain and must still be replayed):
 *   R1 — the VD, at 60 Hz, throughout: the 0x0D of each init asks for 60 Hz (0D 00, full:24),
 *        and the traced loop falls every 16-17 ms (full:67-181).
 *        Where the loop is traced (LOG ALL), each traced 0x03 marks a VD edge: the board emits
 *        its pair in its VD callback.
 *   R2 — the board's 0x03/0x04 loop, where the journal does not show it (LOG ON hides it): the pair
 *        of full:67-68, as the traced board emitted it at each VD (0x03 followed by a 0x2F, which
 *        the whitelist does not have: the model counts it as unmodelled). When it runs, session by
 *        session, is in the table below, with its trace. The board of the traces starts it at the 0x10
 *        for an init that succeeds, after the failure for an init that fails (line "boot step=init
 *        done=0 loop=1"), and 300 ms after an unanswered 0x01 (kept if a 0x05 comes,
 *        trace line "muet_mais_parle", stopped otherwise, trace line "muet").
 *   R3 — each session starts from a lens that stayed powered (samyang.md § 2.7: every traced session
 *        starts with LENS_CS_never_high), link established, at rest at 14623, in service mode
 *        (the board sends 'M' at each start, full:52-55; samyang.md § 6.5), streaming with
 *        the board's mask, except where the table says not streaming. The sessions are each replayed
 *        from this state: what the lens was between two sessions is not traced.
 *   R4 — "0x10 unanswered for 8 s" (reboots:128-129, 259-260, 500-501): no 0x03/0x04 during
 *        the init, lens streaming. We check that the model stalls: no 10 00
 *        between the 0x10 and the start of the loop.
 *   R5 — the "silent 0x01" (astro:123-134, reboots:537-538) is not replayable: samyang.md (§ 2.7)
 *        sees two transient causes for it (reply discarded by the lock, desynchronised analyser)
 *        without retaining either, and the replay does not choose. The 0x01 is replayed
 *        like any request with no traced reply; the model, for its part, replies to it.
 *   R6 — reboots:534-827 starts not streaming: the previous session ends on "no_telemetry_2s"
 *        (reboots:530) and this one finds a lens that emits no 0x05 during 300 ms of
 *        loop (trace line "muet", reboots:538), which is what a non-streaming lens does
 *        (samyang.md § 2.4). Its 'F' 0x32 completes without a loop (reboots:547-549): not streaming, the VD
 *        is enough (samyang.md § 2.4). */
#include <stdio.h>
#include <string.h>

#include "bench.h"
#include "frame.h"
#include "lens_sim_135.h"
#include "phy_sim.h"

#define MS 1000u
#define MAX_LINES 1200
#define WAIT_MAX_US (10000u * MS)   /* longest wait for a reply (the board of the traces: 8 s at the 0x10) */

/* ─────────────────────────── the session table ─────────────────────────── */

typedef struct { int from, to; } span_t;  /* lines; from = 0: from the start; to = 0: up to the end */

typedef struct {
    const char *file;
    int         first, last;
    bool        flow;         /* R3, R6 */
    span_t      loop[2];      /* R2: the loop runs after line from, up to line to */
    span_t      traced;       /* R1: window where the loop is traced (LOG ALL) */
    int         stall_tx;     /* R4: line of the 0x10 that must stall */
    int         stall_until;  /*      line where the loop starts */
    int         mute01;       /* R5: line of the silent 0x01 */
} session_t;

#define FULL "sy135-2026-09-20-full.txt"
#define ASTRO "sy135-2026-09-20-astro-normal.txt"
#define REBOOTS "sy135-2026-09-20-reboots-0x10-stall.txt"

static const session_t SESSIONS[] = {
    /* full init; loop from the 0x10 (full:27; "rx05=29", full:41); LOG ALL from
     * full:65 to full:198, where the loop is traced */
    {FULL, 1, 395, true, {{27, 65}, {198, 0}}, {65, 198}, 0, 0, 0},
    /* the board runs before the start of the journal (LOG ON): loop from the start */
    {ASTRO, 1, 115, true, {{0, 0}}, {0, 0}, 0, 0, 0},
    /* silent 0x01 (astro:123); trace line "muet_mais_parle": the loop runs (astro:134) */
    {ASTRO, 116, 214, true, {{134, 0}}, {0, 0}, 0, 0, 123},
    /* full init; loop from the 0x10 (astro:241; "rx05=29", astro:257) */
    {ASTRO, 215, 425, true, {{241, 0}}, {0, 0}, 0, 0, 0},
    /* 0x10 unanswered for 8 s: loop after the failure (reboots:132) */
    {REBOOTS, 102, 232, true, {{132, 0}}, {0, 0}, 128, 132, 0},
    {REBOOTS, 233, 307, true, {{263, 0}}, {0, 0}, 259, 263, 0},
    /* full init; loop from the 0x10 (reboots:332) */
    {REBOOTS, 308, 473, true, {{332, 0}}, {0, 0}, 0, 0, 0},
    /* the reply to the 'F' FA of reboots:529 arrives at reboots:532, after "no_telemetry_2s" */
    {REBOOTS, 474, 533, true, {{504, 0}}, {0, 0}, 500, 504, 0},
    /* silent 0x01 (reboots:537), trace line "muet": loop for 300 ms then stopped (reboots:538); not streaming (R6) */
    {REBOOTS, 534, 827, false, {{537, 538}}, {0, 0}, 0, 0, 537},
    /* full init; loop from the 0x10 (reboots:854) */
    {REBOOTS, 828, 951, true, {{854, 0}}, {0, 0}, 0, 0, 0},
};
/* reboots:1-101: no frame (the board is in LOG ON, nothing is sent or received); not replayed. */

/* ─────────────────────────── reading the traces ─────────────────────────── */

enum { LN_OTHER, LN_TX, LN_RX };

typedef struct {
    int      kind;
    int64_t  wall_ms, board_ms;
    uint8_t  b[512];
    size_t   n;
} tline_t;

static tline_t T[MAX_LINES + 1];
static int n_lines;
static int trace_errors;

static int load(const char *dir, const char *file)
{
    char path[1024], line[8192];
    FILE *fp;
    int frag_line = 0;
    size_t frag_len = 0;
    snprintf(path, sizeof path, "%s/%s", dir, file);
    fp = fopen(path, "r");
    if (!fp) {
        printf("  unreadable trace: %s\n", path);
        return -1;
    }
    memset(T, 0, sizeof T);
    n_lines = 0;
    while (fgets(line, sizeof line, fp) && n_lines < MAX_LINES) {
        tline_t *t = &T[++n_lines];
        int h, m, s, ms;
        long long bms;
        char *p;
        line[strcspn(line, "\r\n")] = 0;
        if (sscanf(line, "%d:%d:%d.%d", &h, &m, &s, &ms) == 4) t->wall_ms = ((h * 60LL + m) * 60 + s) * 1000 + ms;
        if ((p = strstr(line, " * tx ")) && sscanf(p + 6, "%lld", &bms) == 1) {
            p = strchr(p + 6, ' ');
            t->kind = LN_TX;
            t->board_ms = bms;
            t->n = p ? fr_hex(p + 1, t->b, sizeof t->b) : 0;
            if (t->n == 0) { printf("  %s:%d: unreadable tx frame\n", file, n_lines); trace_errors++; }
        } else if ((p = strstr(line, " * rx ")) && sscanf(p + 6, "%lld", &bms) == 1 && !strstr(p, "untiled")) {
            int off, len, id;
            uint8_t frag[256];
            size_t k;
            p = strchr(p + 6, ' ');
            if (!p) continue;
            if (sscanf(p + 1, "+%d/%d#%d", &off, &len, &id) == 3) {      /* long reply, in fragments */
                p = strchr(p + 1, ' ');
                k = p ? fr_hex(p + 1, frag, sizeof frag) : 0;
                if (off == 0) { frag_line = n_lines; frag_len = 0; }
                if (!frag_line || (size_t)off != frag_len || k == 0) { printf("  %s:%d: out-of-order fragment\n", file, n_lines); trace_errors++; continue; }
                memcpy(T[frag_line].b + frag_len, frag, k);
                frag_len += k;
                T[frag_line].n = frag_len;
                if ((int)frag_len == len) { T[frag_line].kind = LN_RX; T[frag_line].board_ms = bms; frag_line = 0; }
            } else {
                t->kind = LN_RX;
                t->board_ms = bms;
                t->n = fr_hex(p + 1, t->b, sizeof t->b);
                if (t->n == 0) { printf("  %s:%d: unreadable rx frame\n", file, n_lines); trace_errors++; }
            }
        }
    }
    fclose(fp);
    /* board clock for the lines that do not carry one */
    for (int i = 1; i <= n_lines; i++) {
        int j;
        if (T[i].kind != LN_OTHER) continue;
        for (j = i + 1; j <= n_lines && T[j].kind == LN_OTHER; j++) {}
        if (j <= n_lines) T[i].board_ms = T[j].board_ms - (T[j].wall_ms - T[i].wall_ms);
        else {
            for (j = i - 1; j >= 1 && T[j].kind == LN_OTHER; j--) {}
            T[i].board_ms = j >= 1 ? T[j].board_ms + (T[i].wall_ms - T[j].wall_ms) : 0;
        }
    }
    return 0;
}

/* ─────────────────────────── replaying a session ─────────────────────────── */

typedef struct {
    int         line;
    bsk_frame_t f;
    size_t      log_from;     /* bench journal entry at the time of the transmission */
    bool        answered;
} req_t;

static req_t R[MAX_LINES];
static int n_req;
static bool consumed[BENCH_LOG_CAP];

static struct {
    int pairs, equal, spontaneous, no_reply, unpaired, stalls, stall_ok, failures;
    int by_kind[256];            /* equal pairs, per type; 0x40 per command (byte 1) */
} tot;

static l135_t L;

static bool is_homing_start(const bsk_frame_t *f)
{
    return f->msg[0] == 0x10 || (f->msg[0] == 0x40 && f->msg[1] == 'F' && f->msg[2] == 0x32);
}

static int find_request(const bsk_frame_t *x)
{
    for (int i = n_req - 1; i >= 0; i--) {
        const bsk_frame_t *q = &R[i].f;
        if (R[i].answered) continue;
        if (x->msg[0] == 0x10 && is_homing_start(q)) return i;
        if (x->msg[0] == 0x06 && q->msg[0] == 0x04 && q->seq == x->seq) return i;
        if (x->msg[0] == 0x40 && q->msg[0] == 0x40 && q->msg[1] == x->msg[1] && q->msg[2] == x->msg[2]) return i;
        if (x->msg[0] != 0x10 && x->msg[0] != 0x06 && x->msg[0] != 0x40 && q->msg[0] == x->msg[0]) return i;
    }
    return -1;
}

static long find_model_reply(const req_t *r, const bsk_frame_t *x)
{
    for (size_t i = r->log_from; i < g_bench.n; i++) {
        const bench_ev_t *b = &BENCH_EV(i);
        const bsk_frame_t *m = &b->frame;
        if (b->kind != BSK_PHY_FRAME || consumed[i % BENCH_LOG_CAP] || m->msg[0] != x->msg[0]) continue;
        if (x->msg[0] == 0x40 && (m->msg[1] != x->msg[1] || m->msg[2] != x->msg[2])) continue;
        if (x->msg[0] == 0x06 && m->seq != x->seq) continue;
        return (long)i;
    }
    return -1;
}

static bool variable(const bsk_frame_t *x, size_t i)   /* the variable field (head of file) */
{
    return x->msg[0] == 0x40 && x->msg[1] == 'F' && x->msg[2] == 0xFA && (i == 3 || i == 4);
}

static bool same(const bsk_frame_t *m, const bsk_frame_t *x)
{
    if (m->cls != x->cls || m->seq != x->seq || m->len != x->len) return false;
    for (size_t i = 0; i < x->len; i++)
        if (m->msg[i] != x->msg[i] && !variable(x, i)) return false;
    return true;
}

static void dump(const char *what, const bsk_frame_t *f)
{
    printf("      %s: cls %02X seq %02X |", what, f->cls, f->seq);
    for (size_t i = 0; i < f->len && i < 48; i++) printf(" %02X", f->msg[i]);
    printf("%s\n", f->len > 48 ? " …" : "");
}

static void replay(const char *dir, const session_t *s)
{
    int64_t delta = 0;
    bool loop_on = false, traced = false, blocked_seen = false;
    int s_pairs = tot.pairs, s_equal = tot.equal, s_noreply = 0;
    l135_params_t p;
    uint8_t m03[64], m04[64];
    size_t n03, n04;
    size_t stall_log = 0;
    printf("%s:%d-%d%s\n", s->file, s->first, s->last, s->flow ? "" : " (outside the stream at start, R6)");
    if (load(dir, s->file) != 0) { tot.failures++; return; }
    l135_params_default(&p);
    l135_init(&L, &p);
    bench_init(lens_sim_135(&L), (uint64_t)(T[s->first].board_ms - 200) * MS);
    phy_sim_mounted();                           /* without it, the XDETECT lock refuses the VD */
    (void)bsk_phy_lines(true);                   /* released, BODY_CS and the transmission do not get through */
    n03 = fr_hex("03 C2 2E 00 B2 11 B2 11 1C 00 00 06 00 00 02 00 02 01 00 00 00 2F 5F 5F", m03, sizeof m03); /* full:67 */
    n04 = fr_hex("04 00 00 19 83 00 00 3D 00 00 00 01 00 00", m04, sizeof m04);                           /* full:68 */
    bench_loop_msgs(m03, n03, m04, n04);
    l135_start_powered(&L, phy_sim_now(), s->flow, true);
    bsk_phy_vd(60);
    memset(consumed, 0, sizeof consumed);
    n_req = 0;
    if (s->loop[0].from == 0) {                  /* loop from the start of the session */
        loop_on = true;
        bench_loop(true);
    }
    for (int ln = s->first; ln <= s->last; ln++) {
        tline_t *t = &T[ln];
        uint64_t when = (uint64_t)((t->board_ms + delta) * (int64_t)MS);
        if (when < phy_sim_now()) when = phy_sim_now();
        bench_run(when);
        for (int k = 0; k < 2; k++)              /* R2: the loop stops at line `to` */
            if (loop_on && s->loop[k].to == ln) { loop_on = false; bench_loop(false); }
        if (s->traced.from == ln) { traced = true; bsk_phy_vd(0); }   /* R1: the VD follows the traced 0x03s */
        if (s->traced.to == ln) { traced = false; bsk_phy_vd(60); }
        if (s->stall_until && ln == s->stall_until) {   /* R4 */
            bool stalled = true;
            for (size_t i = stall_log; i < g_bench.n; i++)
                if (BENCH_EV(i).kind == BSK_PHY_FRAME && BENCH_EV(i).frame.msg[0] == 0x10) stalled = false;
            tot.stalls++;
            if (stalled) tot.stall_ok++;
            else tot.failures++;
            printf("  %s R4: 0x10 of line %d, no cadence until line %d: %s\n", stalled ? "ok  " : "FAILURE",
                   s->stall_tx, s->stall_until, stalled ? "the model stalls, no 10 00" : "the model replied 10 00");
        }
        if (t->kind == LN_TX) {
            bsk_frame_t f;
            uint8_t re[BSK_FRAME_MAX];
            if (fr_decode(t->b, t->n, &f) != E_OK) { printf("  %s:%d: invalid tx frame\n", s->file, ln); trace_errors++; continue; }
            if (fr_encode(f.cls, f.seq, f.msg, f.len, re) != t->n || memcmp(re, t->b, t->n) != 0) {
                printf("  %s:%d: the frame does not re-encode identically\n", s->file, ln);
                trace_errors++;
            }
            if (traced && f.msg[0] == 0x03) phy_sim_vd_edge();
            if (ln == s->stall_tx) stall_log = g_bench.n;
            R[n_req].line = ln;
            R[n_req].f = f;
            R[n_req].log_from = g_bench.n;
            R[n_req].answered = false;
            n_req++;
            bsk_phy_send(&f);
        } else if (t->kind == LN_RX) {
            bsk_frame_t x;
            int q;
            long mi;
            uint64_t deadline;
            if (fr_decode(t->b, t->n, &x) != E_OK) { printf("  %s:%d: invalid rx frame\n", s->file, ln); trace_errors++; continue; }
            if (x.msg[0] == 0x40 && (x.msg[1] == 'W' || x.msg[1] == 'H' || x.msg[1] == 'L')) { tot.spontaneous++; continue; }
            q = find_request(&x);
            if (q < 0) {
                printf("  FAILURE %s:%d: traced reply without a request to pair it with\n", s->file, ln);
                tot.unpaired++;
                tot.failures++;
                continue;
            }
            R[q].answered = true;
            deadline = phy_sim_now() + WAIT_MAX_US;
            while ((mi = find_model_reply(&R[q], &x)) < 0 && phy_sim_now() < deadline) bench_run_for(1 * MS);
            tot.pairs++;
            if (mi < 0) {
                printf("  FAILURE %s:%d -> %d: the model does not reply\n", s->file, R[q].line, ln);
                dump("traced ", &x);
                tot.failures++;
                continue;
            }
            consumed[mi % BENCH_LOG_CAP] = true;
            if (same(&BENCH_EV(mi).frame, &x)) {
                tot.equal++;
                tot.by_kind[x.msg[0] == 0x40 ? x.msg[1] : x.msg[0]]++;
            }
            else {
                printf("  FAILURE %s:%d -> %d: different reply\n", s->file, R[q].line, ln);
                dump("traced ", &x);
                dump("model", &BENCH_EV(mi).frame);
                tot.failures++;
            }
            if (x.cls != 1) delta = (int64_t)(BENCH_EV(mi).t / MS) - t->board_ms;
        }
        for (int k = 0; k < 2; k++)              /* R2: the loop starts after line `from` */
            if (!loop_on && s->loop[k].from == ln) { loop_on = true; bench_loop(true); }
        if (l135_blocked(&L) || l135_out_of_model(&L)) blocked_seen = true;
    }
    for (int i = 0; i < n_req; i++) {
        uint8_t ty = R[i].f.msg[0];
        if (R[i].answered || ty == 0x03 || ty == 0x04 || ty == 0x1C) continue;
        s_noreply++;
        printf("  no traced reply: line %d (%02X", R[i].line, ty);
        if (ty == 0x40) printf(" '%c' %02X", R[i].f.msg[1], R[i].f.msg[2]);
        printf(")%s\n", R[i].line == s->mute01 ? " — 0x01 silent, not replayable (R5)" : R[i].line == s->stall_tx ? " — stalled (R4)" : "");
    }
    tot.no_reply += s_noreply;
    if (blocked_seen) {
        printf("  FAILURE: the model blocked or went out of model (%s)\n", L.oom_why ? L.oom_why : "type without descriptor");
        tot.failures++;
    }
    printf("  pairs: %d, equal: %d; unmodelled received: 0x2F x%u; blocked: %s\n", tot.pairs - s_pairs,
           tot.equal - s_equal, l135_unmodelled(&L, 0x2F), blocked_seen ? "yes" : "non");
}

int main(int argc, char **argv)
{
    const char *dir;
    if (argc != 2) {
        fprintf(stderr, "usage: replay <directory of the lens traces>\n");
        return 2;
    }
    dir = argv[1];
    for (size_t i = 0; i < sizeof SESSIONS / sizeof SESSIONS[0]; i++) replay(dir, &SESSIONS[i]);
    printf("equal pairs by type:");
    for (int k = 0; k < 0x40; k++)
        if (tot.by_kind[k]) printf(" %02X x%d", k, tot.by_kind[k]);
    for (int k = 'A'; k <= 'Z'; k++)
        if (tot.by_kind[k]) printf(" 40 '%c' x%d", k, tot.by_kind[k]);
    printf("\n");
    printf("replay: %d pairs compared, %d equal (%s); %d spontaneous transmissions not compared; "
           "%d requests without traced reply; %d/%d R4 stalls; %d trace error(s)\n",
           tot.pairs, tot.equal, tot.pairs && tot.pairs == tot.equal ? "100 %" : "NOT 100 %", tot.spontaneous,
           tot.no_reply, tot.stall_ok, tot.stalls, trace_errors);
    return tot.failures || trace_errors || tot.pairs == 0 || tot.pairs != tot.equal ? 1 : 0;
}
