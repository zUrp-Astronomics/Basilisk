/* The stop followed by a goto, at every phase of a VD cycle, against the fake 135: whatever the instant of the stop in
 * the VD cycle, the goto that follows it reaches its target. Run by 4_Firmware/run.sh, without argument.
 *
 * One case: a stop (CMD_FOCUS_STOP) submitted at phase p of a VD cycle, then, d after it, a goto toward a target C.
 * The phase sweeps the cycle from 0 to 16 600 µs in steps of 100 µs (167 phases; the simulated PHY's VD has a period of
 * 1 000 000 / 60 = 16 666 µs). Six scenarios, both directions of motion of goto C:
 *   - R+: at rest at 16000, q, goto toward 16500; R-: at rest at 16500, q, goto toward 16000;
 *   - M+: at rest at 16000, a goto toward 15000 under way (the fake 135's motor running), q, goto toward 16500;
 *     M-: at rest at 16500, a goto toward 17500 under way, q, goto toward 16000;
 *     these four at each phase, with d = 0 (the goto in the same task, with no step between the two) and 250 µs
 *     (session steps run between the two): 1336 cases;
 *   - L+: at rest at 14000, q, goto toward 28000; L-: at rest at 28000, q, goto toward 14000: 14 000 steps, more than
 *     1.2 s of motion for the fake 135 (10 217 steps/s, lens135.c), d = 16 666 µs (one VD frame); one or the other at
 *     each phase, alternating: 167 cases.
 * Each case starts from the previous one's target (R+, R-, M+, M-, then R+ again; L+ then L-): the bench brings the
 * fake 135 back to the start, by a goto it does not judge, only if the previous case left it elsewhere.
 *
 * The oracle does not read MOTION's published state: it judges what left on the wire toward the fake 135 (the program
 * is linked with --wrap=bsk_phy_send) and the fake 135's position (l135_position, its internal state).
 *   (a) a 0x1C leaves after the stop is submitted, a 0x1D toward C leaves afterwards (1D 80 3E for 16000, 1D 74 40 for
 *       16500, 1D B0 36 for 14000, 1D 60 6D for 28000, computed by hand), and no 0x1C leaves after that 0x1D, in a
 *       frame of its own or attached to the 0x04;
 *   (b) the goto ends ACK_COMPLETED, and at that instant the fake 135 is at C, its motor at rest; 100 ms later, it is
 *       still there.
 * The goto's final ack only serves to say when the case is over, and that it is COMPLETED: a case that ends otherwise
 * or does not end within 3 s is wrong too (otherwise a goto never finished would pass (b) without proving anything).
 *
 * The hazard, and the rule it imposes. Every case must hold (a) and (b), which (a) alone does not ensure. The fake 135
 * takes up its focus orders only at frame processing, at each 0x04 received, and there does the 0x1D before the 0x1C
 * (samyang.md § 2.4, § 4.1; lens135.c, frame_processing). A 0x1D that reaches it before the frame processing that ends
 * the stop is lost, and a board that sends it as soon as the goto is submitted ends short of C:
 *   - R+, R-, M+, M-: the 0x1D leaves at the first 0x04 following the 0x1C. Both are taken up in the same frame
 *     processing: the 0x1D arms the goto, the 0x1C clears it at once, and the 0x1D is acked 1D 00 with the motor
 *     stopped (samyang.md § 4.5: "probably dropped and acknowledged 1D 00"). The board reads that ack of a goto sent
 *     once as a target clamped in place (motion.c, mv_frame): ARRIVED, ACK_COMPLETED, the fake 135 at the stop
 *     position;
 *   - L+, L-: the 0x1D leaves at the second 0x04. The 0x1C, taken up at the first, waits for rest; the goto armed at
 *     the second delays it, and 1.2 s after the 0x1C was taken up the lens forces the stop (samyang.md § 4.5): the goto
 *     ends ACK_COMPLETED at the forced stop, short of C.
 * For the fake 135 to go to C, whatever the travel, the 0x1D must reach it after the frame processing that ends the
 * stop and acks it 1C 00: at the third 0x04 following the 0x1C, at the earliest. The rule (components/session/motion.c,
 * mv_start): a goto submitted during the stop watch holds its 0x1D until the end of that watch, the 1C ack here. The
 * program is green if every case is right, red otherwise; FINDING inverts the expectation (below).
 *
 * The bench is that of test_session135: the SESSION, TRANSACTION, bench_core over the simulated PHY and the fake 135,
 * unchanged; the test runs the app_main loop (one step, the acks read) and submits the commands between two steps, at
 * the real instant it gives (bsk_session_real), like HOST. */
#define _POSIX_C_SOURCE 200809L   /* setitimer, the duration guard */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "bsk_session.h"
#include "lens_sim_135.h"
#include "phy_common.h"
#include "phy_sim.h"
#include "store_sim.h"

#define MS 1000u
#define T0 (1000u * MS)
#define VD_US 16666u       /* the period of the 60 Hz VD in the simulated PHY, 1 000 000 / 60 */
#define PHASE_STEP 100u
#define PHASE_END 16600u   /* the last phase played: 167 phases from 0 to 16 600 µs */
#define N_PHASES (PHASE_END / PHASE_STEP + 1)

/* False: every case must be right. True: the program expects the hazard of the header instead, (a) held everywhere and
 * every case ending ACK_COMPLETED away from C, and fails on any other outcome; it describes a firmware whose 0x1D can
 * leave before the end of the stop in the lens. */
static const bool FINDING = false;

#include "duration_guard.h"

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

/* ─────────────────────────── what leaves on the wire, the VD edges ─────────────────────────── */

typedef struct {
    uint64_t    t;
    bsk_frame_t f;
} sent_t;

#define SENT_CAP 4096u
static sent_t SENT[SENT_CAP];
static size_t n_sent;          /* reset at each case; beyond SENT_CAP, the case is wrong (sent_lost) */
static bool sent_lost;
static uint64_t last_vd;       /* the last VD edge reported by the PHY */

bsk_err_t __real_bsk_phy_send(const bsk_frame_t *f);
bsk_err_t __wrap_bsk_phy_send(const bsk_frame_t *f);
bool __real_bsk_phy_poll(bsk_phy_event_t *ev);
bool __wrap_bsk_phy_poll(bsk_phy_event_t *ev);

bsk_err_t __wrap_bsk_phy_send(const bsk_frame_t *f)
{
    bsk_err_t e = __real_bsk_phy_send(f);
    if (e == E_OK) {           /* left on the wire */
        if (n_sent < SENT_CAP) SENT[n_sent++] = (sent_t){phy_sim_now(), *f};
        else sent_lost = true;
    }
    return e;
}

bool __wrap_bsk_phy_poll(bsk_phy_event_t *ev)
{
    bool got = __real_bsk_phy_poll(ev);
    if (got && ev->kind == BSK_PHY_VD) last_vd = ev->t_us;
    return got;
}

/* The frame carries a stop: a 0x1C alone, or attached behind the 14 bytes of the 0x04. */
static bool has_1c(const bsk_frame_t *f)
{
    return f->msg[0] == 0x1C || (f->msg[0] == 0x04 && f->len > 14 && f->msg[14] == 0x1C);
}

/* The frame carries a 0x1D toward the target `lo` `hi`: attached to the 0x04, or alone. */
static bool has_1d(const bsk_frame_t *f, uint8_t lo, uint8_t hi)
{
    const uint8_t *m = f->msg[0] == 0x04 && f->len >= 19 ? f->msg + 14 : f->msg[0] == 0x1D && f->len >= 5 ? f->msg : NULL;
    return m && m[0] == 0x1D && m[1] == lo && m[2] == hi;
}

/* ─────────────────────────── the bench ─────────────────────────── */

static l135_t L;
static l135_params_t LP;
static bsk_session_params_t P;
static uint64_t d2_due;        /* the D2 debounce, which phy_sim_next does not count */
static uint32_t seq_n;

typedef struct {
    bsk_ack_t a;
    uint64_t  t;
    int32_t   pos;             /* the fake 135's position when the ack is read */
    bool      still;           /* its motor at rest at that instant: neither moving, nor armed, nor requested */
} ack_rec_t;

static ack_rec_t ACKS[64];
static size_t n_acks;

static bool lens_still(void) { return !L.moving && !L.armed && L.pending == 0; }

static void read_acks(void)
{
    bsk_ack_t a;
    while (bsk_session_ack(&a))
        if (n_acks < sizeof ACKS / sizeof ACKS[0])
            ACKS[n_acks++] = (ack_rec_t){a, phy_sim_now(), l135_position(&L), lens_still()};
}

static void run_to(uint64_t t_end)
{
    for (;;) {
        uint64_t t = phy_sim_next(), ts = bsk_session_next();
        if (ts < t) t = ts;
        if (d2_due > phy_sim_now() && d2_due < t) t = d2_due;
        if (t > t_end) t = t_end;
        phy_sim_run(t);
        bsk_session_step(t);
        read_acks();
        if (t >= t_end) break;
    }
}

static void run_for(uint64_t us) { run_to(phy_sim_now() + us); }

/* Submits a command at the current instant, between two steps, like HOST; returns its seq. */
static uint32_t cmd(bsk_cmd_op_t op, int32_t arg)
{
    bsk_cmd_t c = {.seq = ++seq_n, .op = op, .arg = arg};
    bsk_session_real(phy_sim_now());
    bsk_session_command(&c);
    read_acks();
    return c.seq;
}

/* The final ack of `seq` (not ACK_ACCEPTED), NULL if there is none yet. */
static const ack_rec_t *final_of(uint32_t seq)
{
    for (size_t i = 0; i < n_acks; i++)
        if (ACKS[i].a.seq == seq && ACKS[i].a.result != ACK_ACCEPTED) return &ACKS[i];
    return NULL;
}

/* The fake 135 at `pos`, at rest, the command finished: a goto, played until its final ack. Returns false if it does
 * not get there. The bench uses it to set up a case's start; it judges nothing. */
static bool settle_at(int32_t pos)
{
    uint32_t g;
    uint64_t t_end;
    if (l135_position(&L) == pos && lens_still()) return true;
    g = cmd(CMD_FOCUS_GOTO, pos);
    t_end = phy_sim_now() + 3000 * MS;
    while (!final_of(g) && phy_sim_now() < t_end) run_for(10 * MS);
    run_for(50 * MS);
    return l135_position(&L) == pos && lens_still();
}

/* The 135 mounted, cold-started, the session READY. */
static bool boot(void)
{
    bsk_status_t st;
    l135_params_default(&LP);
    l135_init(&L, &LP);
    phy_sim_init(lens_sim_135(&L), 0);
    bsk_session_params_default(&P);
    store_sim_reset();
    bsk_session_init(&P);
    run_to(T0);
    l135_power(&L, phy_sim_now(), true);
    phy_sim_d2(true);
    d2_due = phy_sim_now() + D2_DEBOUNCE_US;
    run_for(4000 * MS);
    bsk_session_status(&st);
    return st.session_state == SESSION_READY;
}

/* ─────────────────────────── the sweep ─────────────────────────── */

typedef struct {
    const char *name;
    int32_t     start;         /* the start position, at rest */
    int32_t     first;         /* 0: at rest at the q; otherwise the target of the goto under way at the q */
    int32_t     target;        /* C, the target of the goto submitted after the q */
    uint8_t     lo, hi;        /* C, little-endian, written by hand */
} scen_t;

/* In the order they follow one another: each starts from the previous one's target. */
static const scen_t SCEN[] = {
    {"R+", 16000, 0, 16500, 0x74, 0x40},
    {"R-", 16500, 0, 16000, 0x80, 0x3E},
    {"M+", 16000, 15000, 16500, 0x74, 0x40},
    {"M-", 16500, 17500, 16000, 0x80, 0x3E},
    {"L+", 14000, 0, 28000, 0x60, 0x6D},
    {"L-", 28000, 0, 14000, 0xB0, 0x36},
};

#define N_SCEN (sizeof SCEN / sizeof SCEN[0])
#define N_SHORT 4u                                  /* R+, R-, M+, M-; L+ and L- afterwards */
static const uint32_t DELAYS[] = {0, 250};          /* R+, R-, M+, M- */
#define N_DELAYS (sizeof DELAYS / sizeof DELAYS[0])
#define LONG_DELAY 16666u                           /* L+, L-: one VD frame */

/* The outcomes of a case, the first one that makes it wrong. */
typedef enum {
    C_OK,
    C_SETUP,         /* the start could not be set up, or the motor is not running at the q in M+ / M- */
    C_GOTO_REFUSED,  /* goto C was not accepted */
    C_NO_1C,         /* no 0x1C left after the stop was submitted */
    C_NO_1D,         /* no 0x1D toward C left after the stop was submitted */
    C_1C_AFTER_1D,   /* (a) a 0x1C left after the 0x1D toward C */
    C_NOT_COMPLETED, /* the goto did not end ACK_COMPLETED within 3 s */
    C_WRONG_POS,     /* (b) ACK_COMPLETED, the fake 135 somewhere other than C, or its motor not at rest */
    C_MOVED_AFTER,   /* (b) 100 ms after ACK_COMPLETED, the fake 135 away from C */
    C_N
} outcome_t;

static const char *const WHY[C_N] = {
    "correct", "start not set", "goto refused", "no 0x1C", "no 0x1D toward the target",
    "a 0x1C after the 0x1D (a)", "not ACK_COMPLETED", "ACK_COMPLETED off the target (b)", "left the target afterwards (b)",
};

typedef struct {
    outcome_t why;
    int32_t   pos;             /* the fake 135's position at the final ack, or at the end of the case */
} result_t;

static result_t one(const scen_t *s, uint32_t phase, uint32_t delay)
{
    uint32_t g;
    uint64_t t_min, v, t_end;
    long i1c = -1, i1d = -1;
    const ack_rec_t *end;
    if (!settle_at(s->start)) return (result_t){C_SETUP, l135_position(&L)};
    t_min = phy_sim_now();
    if (s->first) {
        (void)cmd(CMD_FOCUS_GOTO, s->first);
        t_min += 3 * VD_US;    /* the 0x1D at the following 0x04, the motor started at the next edge (lens135.c, S2) */
    }
    for (v = last_vd; v + phase < t_min; v += VD_US) {}
    run_to(v + phase);
    if (s->first && !L.moving) return (result_t){C_SETUP, l135_position(&L)};
    n_sent = 0;
    sent_lost = false;
    n_acks = 0;
    (void)cmd(CMD_FOCUS_STOP, 0);
    if (delay) run_to(phy_sim_now() + delay);
    g = cmd(CMD_FOCUS_GOTO, s->target);
    if (!n_acks || ACKS[n_acks - 1].a.seq != g || ACKS[n_acks - 1].a.result != ACK_ACCEPTED)
        return (result_t){C_GOTO_REFUSED, l135_position(&L)};
    t_end = phy_sim_now() + 3000 * MS;
    while (!final_of(g) && phy_sim_now() < t_end) run_for(1 * MS);
    run_for(100 * MS);
    end = final_of(g);
    for (size_t i = 0; i < n_sent; i++) {
        if (i1c < 0 && has_1c(&SENT[i].f)) i1c = (long)i;
        if (i1d < 0 && has_1d(&SENT[i].f, s->lo, s->hi)) i1d = (long)i;
    }
    if (sent_lost || i1c < 0) return (result_t){C_NO_1C, l135_position(&L)};
    if (i1d < 0) return (result_t){C_NO_1D, l135_position(&L)};
    for (size_t i = (size_t)i1d + 1; i < n_sent; i++)
        if (has_1c(&SENT[i].f)) return (result_t){C_1C_AFTER_1D, end ? end->pos : l135_position(&L)};
    if (!end || end->a.result != ACK_COMPLETED) return (result_t){C_NOT_COMPLETED, l135_position(&L)};
    if (end->pos != s->target || !end->still) return (result_t){C_WRONG_POS, end->pos};
    if (l135_position(&L) != s->target) return (result_t){C_MOVED_AFTER, l135_position(&L)};
    return (result_t){C_OK, end->pos};
}

/* The counts per scenario, and the outcomes of the whole sweep. */
static unsigned tot[N_SCEN], bad[N_SCEN], a_ok[N_SCEN], n[C_N], shown;
static outcome_t expect;

static void play(size_t k, uint32_t phase, uint32_t delay)
{
    result_t r = one(&SCEN[k], phase, delay);
    n[r.why]++;
    tot[k]++;
    a_ok[k] += r.why == C_OK || r.why >= C_NOT_COMPLETED;   /* (a) judged and held */
    bad[k] += r.why != C_OK;
    if (r.why != expect && shown++ < 20)
        printf("    %s, phase %5u µs, goto %5u µs after q: %s (the fake 135 at %d, the target %d)\n", SCEN[k].name,
               (unsigned)phase, (unsigned)delay, WHY[r.why], (int)r.pos, (int)SCEN[k].target);
}

int main(int argc, char **argv)
{
    unsigned cases = 0, want = N_PHASES * (N_SHORT * N_DELAYS + 1), i = 0;
    (void)argv;
    if (argc != 1) {
        fprintf(stderr, "usage: test_stop_goto135 (no argument)\n");
        return 2;
    }
    duration_guard_arm();
    expect = FINDING ? C_WRONG_POS : C_OK;
    printf("q then goto at each phase of the VD cycle, against the fake 135: the 0x1C never after the 0x1D, the goto finished at its target\n");
    if (FINDING)
        printf("  finding (ticket #730): the 0x1D goes out before the stop ends in the lens, each goto ends ACK_COMPLETED"
               " off its target (at the head of the program); expected failing on (b), (a) held everywhere\n");
    CHECK(boot(), "the fake 135 started, READY");
    for (uint32_t p = 0; p <= PHASE_END; p += PHASE_STEP)
        for (size_t d = 0; d < N_DELAYS; d++)
            for (size_t k = 0; k < N_SHORT; k++) play(k, p, DELAYS[d]);
    for (uint32_t p = 0; p <= PHASE_END; p += PHASE_STEP) play(N_SHORT + i++ % 2, p, LONG_DELAY);
    for (size_t k = 0; k < N_SCEN; k++) {
        cases += tot[k];
        printf("  %s (%s%d, goto toward %d): %u cases, (a) held in %u, wrong %u\n", SCEN[k].name,
               SCEN[k].first ? "goto in progress toward " : "at rest at ", (int)(SCEN[k].first ? SCEN[k].first : SCEN[k].start),
               (int)SCEN[k].target, tot[k], a_ok[k], bad[k]);
    }
    printf("  sweep: %u cases", cases);
    for (int w = 0; w < C_N; w++)
        if (n[w]) printf(", %s %u", WHY[w], n[w]);
    printf("\n");
    CHECK(cases == want, "%u cases played, %u expected", cases, want);
    CHECK(n[expect] == cases, FINDING ? "%u cases out of %u end as the finding says, (a) held and ACK_COMPLETED off the"
                                        " target; any other result is a new defect, or, a correct case, the finding"
                                        " settled (FINDING to false)"
                                      : "%u cases out of %u correct",
          n[expect], cases);
    printf("q then goto, phase sweep against the fake 135: %d checks, %d failure(s)\n", checks, fails);
    return fails ? 1 : 0;
}
