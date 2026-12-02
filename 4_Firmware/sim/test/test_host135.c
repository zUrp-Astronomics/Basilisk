/* Tests of the lines of 7_Docs/PROTOCOL.md played end to end, through HOST, SESSION, MOTION and the fake 135
 * (sim/lens135.c): the letters, the journal, the Moonlite fallback, CUSTOM, the rail FAULTs. Run by 4_Firmware/run.sh
 * (CI job `firmware`).
 *
 * Everything is the real code: the HOST layer (components/host/host.c), the journal, SESSION, TRANSACTION,
 * bench_core, above the simulated PHY and the fake 135, unchanged (sim/phy_sim.c, sim/lens135.c). The bench does what
 * the app_main loop does: a SESSION step, then bsk_host_observe; a line is played between two steps, on the same
 * "task", like bsk_host_usb_service. The program is linked with --wrap=bsk_phy_send (sim/test/programs.sh): the
 * frames sent are recorded without touching the simulated PHY. The expected limits are the ones the fake 135
 * publishes in its 0x06, offsets 7-10: 13873 and 30738. */
#define _POSIX_C_SOURCE 200809L   /* setitimer, the duration guard */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "bsk_host.h"
#include "bsk_journal.h"
#include "bsk_session.h"
#include "lens_sim_135.h"
#include "phy_common.h"
#include "phy_sim.h"
#include "store_sim.h"

#define MS 1000u
#define DROP (2 * MS)   /* the 2 ms of the drop, written by hand (a mutant of D2_DROP_US turns red) */
#define T0 (1000u * MS)
#define MODEL_MIN "13873"
#define MODEL_MAX "30738"
#define LIM_MIN "13878"                              /* 5 steps inside the published limit */
#define LIM_MAX "30733"

static int checks, fails;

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

static l135_t L;
static l135_params_t LP;
static bsk_session_params_t P;
static uint64_t d2_due;

static void run_to(uint64_t t_end)
{
    for (;;) {
        uint64_t t = phy_sim_next(), ts = bsk_session_next();
        if (ts < t) t = ts;
        if (d2_due > phy_sim_now() && d2_due < t) t = d2_due;   /* the D2 debounce, which phy_sim_next does not count */
        if (t > t_end) t = t_end;
        phy_sim_run(t);
        bsk_session_step(t);
        bsk_host_observe();                          /* app_main: after each step */
        if (t >= t_end) break;
    }
}

static void run_for(uint64_t us) { run_to(phy_sim_now() + us); }

/* The last 0x03 sent, type and offsets 0-6 (the aperture setpoint: offsets 3-6). */
static uint8_t last03[8];

/* The frames sent outside the 0x03/0x04 loop. */
static unsigned n_once;

/* The last 0x40 frame sent, its 19 bytes. */
static uint8_t last40[19];

bsk_err_t __real_bsk_phy_send(const bsk_frame_t *f);
bsk_err_t __wrap_bsk_phy_send(const bsk_frame_t *f);

bsk_err_t __wrap_bsk_phy_send(const bsk_frame_t *f)
{
    if (f->msg[0] == 0x03 && f->len >= sizeof last03) memcpy(last03, f->msg, sizeof last03);
    if (f->msg[0] != 0x03 && f->msg[0] != 0x04) n_once++;
    if (f->msg[0] == 0x40 && f->len >= sizeof last40) memcpy(last40, f->msg, sizeof last40);
    return __real_bsk_phy_send(f);
}

/* The last 0x03 carries `code` at offsets 3-4 and 5-6, little-endian. */
static bool last03_is(uint16_t code)
{
    return last03[0] == 0x03 && last03[4] == (uint8_t)code && last03[5] == code >> 8 && last03[6] == (uint8_t)code &&
           last03[7] == code >> 8;
}

static char R[BSK_HOST_REPLY_MAX];

static const char *ask(const char *line)
{
    if (!bsk_host_line(line, R, sizeof R)) R[0] = 0;
    return R;
}

#define ASK(line, want) CHECK(!strcmp(ask(line), want), "'%s' -> '%s', expected '%s'", line, R, want)

/* The reply to `line` (`t`, `DEBUG`) contains ` key=value` (or starts with `key=value `). */
static bool has(const char *line, const char *kv)
{
    char pat[120];
    ask(line);
    snprintf(pat, sizeof pat, " %s ", kv);
    if (!strncmp(R, pat + 1, strlen(pat + 1))) return true;
    if (strstr(R, pat)) return true;
    snprintf(pat, sizeof pat, " %s", kv);
    return strlen(R) >= strlen(pat) && !strcmp(R + strlen(R) - strlen(pat), pat);
}

#define T_HAS(kv) CHECK(has("t", kv), "t carries %s: '%s'", kv, R)
#define D_HAS(kv) CHECK(has("DEBUG", kv), "DEBUG carries %s: '%s'", kv, R)   /* move_rc and dropped: in DEBUG, not in t */

/* The board at zero, the 135 powered off, D2 absent; then mounted, READY. */
static void bench(void)
{
    l135_params_default(&LP);
    l135_init(&L, &LP);
    phy_sim_init(lens_sim_135(&L), 0);
    bsk_session_params_default(&P);
    store_sim_reset();                               /* no mark stored */
    bsk_session_init(&P);
    bsk_journal_init(phy_sim_now);
    bsk_journal_set(false, false);
    bsk_host_init("1.3", "poweron", phy_sim_now);
    d2_due = 0;
    run_to(T0);
}

static void d2(bool present)
{
    phy_sim_d2(present);
    d2_due = phy_sim_now() + D2_DEBOUNCE_US;
}

static void mounted(void)
{
    bench();
    l135_power(&L, phy_sim_now(), true);
    d2(true);
    run_for(4000 * MS);
}

/* ─────────────────────────── the journal, drained like the board's task ─────────────────────────── */

static char JL[2000][400];
static size_t n_jl;

static size_t jdrain(void)
{
    char b[sizeof JL[0]];
    uint32_t g;
    size_t n;
    n_jl = 0;
    while ((n = bsk_journal_take(b, sizeof b - 1, &g)) > 0) {
        b[n] = 0;
        if (g != bsk_journal_gen()) continue;        /* stale after LOG OFF: the task does not write it (host_usb.c) */
        if (n_jl < sizeof JL / sizeof JL[0]) memcpy(JL[n_jl], b, n + 1);
        n_jl++;
    }
    return n_jl;
}

static long jfind(const char *pre, const char *in)
{
    for (size_t i = 0; i < n_jl && i < sizeof JL / sizeof JL[0]; i++)
        if (!strncmp(JL[i], pre, strlen(pre)) && (!in || strstr(JL[i], in))) return (long)i;
    return -1;
}

/* ─────────────────────────── the tests ─────────────────────────── */

/* Without a lens the stock letters answer `nc` and the others `er nolens` (PROTOCOL.md § 1 rule 5); during the
 * start-up the letters that need the lens answer `er busy boot` and `e` = `y` (§ 7); in READY, `t` says `boot:ok`, `r`
 * returns the 0x06 limits narrowed by 5 steps and `i` the name from the 0x3F (§ 2, lines `r`, `i`; § 5). */
static void t_boot(void)
{
    printf("start: v, t (present, boot_state, last_op), r (the bounds of the fake 135), i\n");
    bench();
    ASK("v", "1.3");
    T_HAS("present=0");
    T_HAS("boot_state=off");
    T_HAS("last_op=-:ok");
    ASK("f", "nc");
    ASK("c", "nc");                                  /* like f<n> */
    ASK("b", "er nolens");                           /* D2 absent, no p0 */
    l135_power(&L, phy_sim_now(), true);
    d2(true);
    run_for(400 * MS);
    T_HAS("present=1");
    T_HAS("busy=boot");
    ASK("f", "er busy boot");
    ASK("c", "er busy boot");                        /* like f<n> */
    ASK("e", "y");
    run_for(3600 * MS);
    ASK("v", "1.3");
    T_HAS("present=1");
    T_HAS("boot_state=ready");
    T_HAS("last_op=boot:ok");
    T_HAS("busy=-");
    T_HAS("ext=1");                                  /* the limits and the name are not in t: r, i */
    ASK("r", LIM_MIN "-" LIM_MAX);
    ASK("i", "SAMYANG AF 135mm F1.8");
    ASK("e", "n");
}

/* A goto is admitted only inside the limits of `r`, those of the 0x06 narrowed by 5 steps so the end stop is never
 * reached, and is refused before emission otherwise; a result outside 0..65535 is `er range 65535`; while it runs,
 * a second goto, `b` and `p0` are `er busy`, and `g` and `move_rc` give its result (PROTOCOL.md § 2, lines `f<n>`,
 * `f+n`, `r`, `g`). */
static void t_goto(void)
{
    printf("f<n> -> ok, e -> y then n, f -> the target, DEBUG -> move_rc=ok, g -> ok; outside the bounds: er range limits\n");
    mounted();
    D_HAS("move_rc=-");
    ASK("g", "-");
    ASK("f20000", "ok");
    ASK("e", "y");
    ASK("f25000", "er busy");                        /* a goto in flight */
    ASK("b", "er busy move");                        /* b during a move */
    ASK("p0", "er busy");
    run_for(3000 * MS);
    ASK("e", "n");
    ASK("f", "20000");
    D_HAS("move_rc=ok");
    ASK("g", "ok");
    T_HAS("last_op=boot:ok");

    ASK("f" MODEL_MIN, "er range limits");           /* the published low limit, refused: 5 steps inside */
    ASK("f" MODEL_MAX, "er range limits");
    ASK("f" LIM_MIN, "ok");                          /* the low limit of the 0x06 + 5 */
    run_for(3000 * MS);
    ASK("f", LIM_MIN);
    D_HAS("move_rc=ok");

    ASK("f13877", "er range limits");                /* below the low limit: E_LIMIT */
    ASK("f-1", "er range limits");
    ASK("f+60000", "er range 65535");                /* the result falls outside 0..65535 */
    ASK("f-13879", "er range 65535");                /* -1 */
    ASK("f+50000", "er range limits");               /* 63878: within 0..65535, outside the limits */
    ASK("f0", "er range limits");
    ASK("f30734", "er range limits");                /* beyond the high limit */
    ASK("f65536", "er range 65535");                 /* the text, judged by the HOST layer */
    ASK("e", "n");
    ASK("f", LIM_MIN);                               /* nothing moved */
    ASK("f+500", "ok");
    run_for(2000 * MS);
    ASK("f", "14378");
    ASK("f" LIM_MAX, "ok");
    run_for(3000 * MS);
    ASK("f", LIM_MAX);
    D_HAS("move_rc=ok");
}

/* `q` stops the move in flight and its result becomes `aborted`, a `q` with no tracked move leaves it unchanged, and a
 * lens that does not follow its setpoint ends the move as `stall`, `g` keeping the previous result meanwhile
 * (PROTOCOL.md § 2, lines `q`, `g`; § 3, the resends). The stuck lens: `frozen_position`, sim/lens135.h. */
static void t_stop(void)
{
    printf("q during a goto -> ok, then move_rc=aborted, g -> aborted; the 135 blocked: g -> stall\n");
    mounted();
    ASK("f30000", "ok");
    run_for(150 * MS);
    ASK("e", "y");
    ASK("q", "ok");
    ASK("e", "n");
    D_HAS("move_rc=aborted");
    ASK("g", "aborted");
    run_for(1000 * MS);
    D_HAS("move_rc=aborted");
    ASK("g", "aborted");
    ASK("q", "ok");                                  /* q without motion: ok */
    ASK("g", "aborted");                             /* nothing to finish: unchanged */

    mounted();
    ASK("f30000", "ok");
    run_for(3000 * MS);
    ASK("g", "ok");
    L.f.frozen_position = true;                      /* the fake 135 stuck: STALLED at 3 s (t_goto_blocked of test_session135) */
    ASK("f20000", "ok");
    run_for(2000 * MS);
    ASK("g", "ok");                                  /* in flight: the result of the previous one */
    run_for(3000 * MS);
    D_HAS("move_rc=stall");
    ASK("g", "stall");
    L.f.frozen_position = false;
}

/* Homing happens only at startup (a design decision, PROTOCOL.md § 2, lines `c` and `h`): `h` is an unknown line, and
 * `c` replies `ok` without sending anything; the Pinefeat driver sees `e` = `n` and reads `r` again. */
static void t_home(void)
{
    unsigned n0;
    printf("h -> er nocap, c -> ok without sending anything, nothing moves, still ready; cm -> er nocap\n");
    mounted();
    ASK("f20000", "ok");
    run_for(2000 * MS);
    ASK("h", "er nocap");
    ASK("e", "n");
    n0 = n_once;
    ASK("c", "ok");
    run_for(1000 * MS);                              /* the Pinefeat driver waits at least 1 s before reading e */
    CHECK(n_once == n0, "c: %u frame(s) sent outside the 0x03/0x04 loop, expected none", n_once - n0);
    ASK("e", "n");
    ASK("r", LIM_MIN "-" LIM_MAX);
    ASK("cm", "er nocap");
    run_for(2000 * MS);
    ASK("e", "n");
    ASK("f", "20000");
    T_HAS("boot_state=ready");
    T_HAS("last_op=boot:ok");
}

/* The aperture against the fake 135. Its range, reply to 0x08 in the traces, BF 11 / 00 19 (SRC_R08,
 * full:15): f/1.83 and f/22.6, i.e. 1.8-22; its 0x05 is frozen at B2 11 (SRC_T05, dump05:7), f/1.8: `o` reads back
 * the lens, not the setpoint. After a5.6, the 0x03 carries the code of f/5.6, round(256 × (2·log2(5.6) + 16)) =
 * 5369 = 0x14F9, computed by hand. */
static void t_aperture(void)
{
    printf("aperture: a -> 1.8-22, 0x03 at BF 11 BF 11; a5.6 -> ok, F9 14 F9 14; o -> 1.8 (read back); refusals; b -> f/1.8\n");
    mounted();
    CHECK(last03_is(0x11BF), "READY: the 0x03 carries BF 11 BF 11, f/1.8 (std.c:123, B2 11) bounded to the range, BF 11");
    ASK("a", "1.8-22");
    ASK("o", "1.8");
    ASK("a5.6", "ok");
    run_for(100 * MS);
    CHECK(last03_is(0x14F9), "after a5.6: the 0x03 carries F9 14 F9 14");
    ASK("o", "1.8");                                 /* the fake's 0x05, frozen: the aperture read back */
    ASK("a1.7", "er range ap");
    ASK("a22.1", "er range ap");
    ASK("anan", "er range num");
    ASK("a", "1.8-22");
    ASK("f20000", "ok");
    ASK("a4", "er busy");                            /* a goto in flight */
    run_for(3000 * MS);
    CHECK(last03_is(0x14F9), "the refused setpoint changed nothing");
    ASK("b", "ok");
    run_for(4000 * MS);
    T_HAS("boot_state=ready");
    CHECK(last03_is(0x11BF), "new session: the setpoint returns to f/1.8, bounded to the range, BF 11");
}

/* `p0` cuts the lens and holds it cut, D2 present, until `b` or `p1` lifts the hold and the start-up begins
 * (PROTOCOL.md § 2, line `p0` / `p1`). A removal cuts the rails and idles the lines 2 ms after D2 drops (§ 3,
 * `* xdetect`), and a `b` served before the session sees the drop does not power them again; without a lens, `b` is
 * `er nolens`. */
static void t_power(void)
{
    printf("p0 -> ok, t -> present=0, b -> ok (hold lifted), then ready; D2 absent: b -> er nolens\n");
    mounted();
    ASK("p0", "ok");
    T_HAS("present=0");
    T_HAS("boot_state=off");
    run_for(3000 * MS);
    T_HAS("present=0");                              /* the p0 hold holds, D2 present */
    ASK("f", "nc");
    ASK("b", "ok");                                  /* b lifts the p0 hold */
    run_for(4000 * MS);
    T_HAS("boot_state=ready");
    T_HAS("last_op=boot:ok");
    ASK("p0", "ok");
    ASK("p1", "ok");                                 /* p1 also lifts the p0 hold */
    run_for(4000 * MS);
    T_HAS("boot_state=ready");
    d2(false);
    phy_sim_run(phy_sim_now() + DROP);         /* the cut, 2 ms later, in the PHY only */
    ask("b");                                        /* before the SESSION step that sees the drop */
    {
        const phy_sim_wires_t *w = phy_sim_wires();
        CHECK(!w->rail[BSK_RAIL_LOGIC] && !w->rail[BSK_RAIL_MOTOR] && w->txd == PHY_SIM_REST && w->body_cs == PHY_SIM_REST &&
                  w->vd == PHY_SIM_REST,
              "b right after the cut: the lock refuses, rails cut, lines and VD at rest");
    }
    run_for(400 * MS);
    T_HAS("present=0");
    T_HAS("boot_state=off");
    CHECK(!phy_sim_wires()->rail[BSK_RAIL_LOGIC], "400 ms later: still cut");
    ASK("b", "er nolens");                           /* OFF without p0: D2 absent */
    ASK("p1", "ok");                                 /* ok, with nothing on the wire */
    T_HAS("present=0");
}

/* The p0 hold across a lens removal: p0, removal, reinsertion, b; p0, removal, b (the hold lifted,
 * D2 absent), reinsertion. The replies of `t` and `b` are those of PROTOCOL.md (p0/p1, § 5 power_off). */
static void t_hold_d2(void)
{
    printf("p0, removal, reinsertion, b: power_off=1 throughout, b restarts; p0, removal, b: hold lifted\n");
    mounted();
    ASK("p0", "ok");
    d2(false);
    run_for(400 * MS);
    l135_power(&L, phy_sim_now(), false);
    T_HAS("present=0");
    T_HAS("power_off=1");                            /* the hold survives the removal */
    l135_power(&L, phy_sim_now(), true);
    d2(true);
    run_for(3000 * MS);
    T_HAS("boot_state=off");                         /* put back: no startup, the hold holds */
    T_HAS("power_off=1");
    ASK("b", "ok");
    T_HAS("power_off=0");
    run_for(4000 * MS);
    T_HAS("boot_state=ready");

    mounted();
    ASK("p0", "ok");
    d2(false);
    run_for(400 * MS);
    l135_power(&L, phy_sim_now(), false);
    ASK("b", "ok");                                  /* OFF after p0, D2 absent: CMD_ATTACH, the hold lifted */
    T_HAS("boot_state=off");
    T_HAS("power_off=0");
    ASK("b", "er nolens");                           /* OFF without p0 */
    l135_power(&L, phy_sim_now(), true);
    d2(true);
    run_for(4000 * MS);
    T_HAS("boot_state=ready");                       /* put back: the startup begins by itself */
}

/* The hold set by the session without HOST: a CMD_DETACH deposited directly in the session's box, under a seq that
 * HOST did not allocate, as another requester would (a button, a safety). `t` and `b` read it in the snapshot:
 * power_off=1, b restarts as after p0; a CMD_ATTACH deposited likewise lifts the p0 hold. */
static void t_hold_session(void)
{
    bsk_cmd_t c = {.seq = 0x80000000u, .op = CMD_DETACH};
    printf("the hold set by the session outside HOST: t -> power_off=1, b -> ok and READY; p0 lifted outside HOST: power_off=0\n");
    mounted();
    bsk_session_command(&c);
    run_for(3000 * MS);
    T_HAS("boot_state=off");
    T_HAS("power_off=1");
    ASK("b", "ok");                                  /* as after p0: CMD_ATTACH, not er nolens */
    run_for(4000 * MS);
    T_HAS("boot_state=ready");
    T_HAS("power_off=0");

    ASK("p0", "ok");
    run_for(100 * MS);
    T_HAS("power_off=1");
    c.seq++;
    c.op = CMD_ATTACH;
    bsk_session_command(&c);                         /* the p0 hold lifted outside HOST */
    T_HAS("power_off=0");
    run_for(4000 * MS);
    T_HAS("boot_state=ready");
    ASK("p0", "ok");
    ASK("b", "ok");                                  /* still the session's hold: b restarts */
}

/* p1 on established supplies has no effect (a design decision, PROTOCOL.md § 2, line `p0` / `p1`): in READY at rest,
 * no frame outside the 0x03/0x04 loop (neither the init nor the homing), READY, the position, the mark and the result
 * of the move kept; during a move, `ok` and the move followed to the end. */
static void t_p1_ready(void)
{
    unsigned n0;
    printf("p1 in READY: ok, no effect; neither init nor homing, READY at the same position, the mark and the tracking kept\n");
    mounted();
    ASK("f20000", "ok");
    run_for(3000 * MS);
    ASK("js", "ok");
    ASK("g", "ok");
    n0 = n_once;
    ASK("p1", "ok");
    T_HAS("boot_state=ready");
    run_for(4000 * MS);
    CHECK(n_once == n0, "p1 in READY: %u frame(s) sent outside the 0x03/0x04 loop, expected none", n_once - n0);
    T_HAS("boot_state=ready");
    ASK("f", "20000");
    ASK("j", "20000");
    ASK("g", "ok");
    ASK("f25000", "ok");
    run_for(150 * MS);
    ASK("e", "y");
    ASK("p1", "ok");                                 /* a move in flight: ok, not er busy */
    run_for(3000 * MS);
    ASK("f", "25000");
    ASK("g", "ok");
    D_HAS("move_rc=ok");
    ASK("j", "20000");
    T_HAS("last_op=boot:ok");
}

/* A startup, a mark stored at 30000 (the return targets it), up to READY, in steps of 1 ms; `p1`: the line sent at
 * each step. Returns the duration of the startup; `frames`: the frames sent outside the 0x03/0x04 loop, `seen`: the
 * states passed through (one bit per state). */
static uint64_t boot_to_ready(bool p1, unsigned *frames, unsigned *seen)
{
    bsk_status_t st = {0};
    uint64_t t0;
    unsigned n0;
    bench();
    store_sim_poke("01030800bf087", 30000);
    l135_power(&L, phy_sim_now(), true);
    d2(true);
    t0 = phy_sim_now();
    n0 = n_once;
    *seen = 0;
    for (int k = 0; k < 20000 && st.session_state != SESSION_READY; k++) {
        run_for(1 * MS);
        bsk_session_status(&st);
        *seen |= 1u << st.session_state;
        if (p1) ASK("p1", "ok");
    }
    *frames = n_once - n0;
    return st.session_state == SESSION_READY ? phy_sim_now() - t0 : 0;
}

/* p1 during a startup and its return to mark (PROTOCOL.md § 2, line `p0` / `p1`): `ok` at each step, and the startup
 * does on the wire what it does without p1, in the same time: nothing is restarted. The 135 does its homing in the
 * init (the init's 0x10, no second homing: served); HOMING and RECOVERING, where p1 deposits nothing either:
 * test_host. */
static void t_p1_boot(void)
{
    unsigned fa, fb, sa, sb;
    uint64_t ta, tb;
    printf("p1 during a start (powering, identifying, restoring): ok, the sequence continues, nothing is restarted\n");
    ta = boot_to_ready(false, &fa, &sa);
    tb = boot_to_ready(true, &fb, &sb);
    CHECK(ta > 0 && tb == ta, "the start with p1 every ms: READY in %llu ms, expected %llu ms as without p1",
          (unsigned long long)(tb / MS), (unsigned long long)(ta / MS));
    CHECK(fb == fa, "the start with p1: %u frames outside the 0x03/0x04 loop, expected %u as without p1", fb, fa);
    CHECK((sb & (1u << SESSION_POWERING)) && (sb & (1u << SESSION_IDENTIFYING)) && (sb & (1u << SESSION_RESTORING)),
          "p1 sent in powering, identifying and restoring (states seen: 0x%x)", sb);
    ASK("f", "30000");
    ASK("j", "30000");
}

/* A silent lens ends in FAULT, `last_op=boot:er:"lost"` (PROTOCOL.md § 7): the letters that need the lens answer
 * `er fault`, `e` = `n`, an unknown line stays `er nocap`, `i` has no identity, and `b` re-arms the start-up (§ 1
 * rule 5; § 2, lines `e`, `f<n>`, `c`, `j`, `m<n>`, `b`). The silent lens: the `silent` fault, sim/lens135.h. */
static void t_fault(void)
{
    printf("FAULT: e -> n, f -> er fault, ms/mx/mg -> er fault, last_op=boot:er:\"lost\"; b -> ready\n");
    bench();
    L.f.silent = true;
    l135_power(&L, phy_sim_now(), true);
    d2(true);
    run_for(30000 * MS);
    T_HAS("boot_state=fault");
    T_HAS("last_op=boot:er:\"lost\"");
    T_HAS("present=1");
    ASK("e", "n");
    ASK("f", "er fault");
    ASK("f100", "er fault");
    ASK("h", "er nocap");                            /* an unknown line, in every state */
    ASK("c", "er fault");                            /* like f<n> */
    ASK("js", "er fault");
    ASK("jx", "er fault");
    ASK("jg", "er fault");
    ASK("m16000", "er fault");                       /* like f<n> */
    ASK("i", "er nolens");                           /* silent: no identity */
    L.f.silent = false;
    ASK("b", "ok");                                  /* CMD_CLEAR_FAULT, then the startup */
    run_for(5000 * MS);
    T_HAS("boot_state=ready");
    T_HAS("last_op=boot:ok");
}

/* The marks served by the session (PROTOCOL.md, line `j`); the barrel button's goto (a 300 ms press, which the fake
 * 135 publishes) tracked by move_rc like an f<n>: after a goto stopped by q (aborted), ok on its arrival. `m<n>` goes
 * to n like `f<n>`, without touching the mark; `m`, `ms`, `mg`, `mx` are unknown lines. */
static void t_marks(void)
{
    printf("marks in READY: j, js, jg, jx; m<n> a goto; the button's goto in move_rc\n");
    mounted();
    ASK("j", "-");
    ASK("jg", "er range nomark");
    ASK("m16340", "ok");
    run_for(3000 * MS);
    ASK("f", "16340");
    ASK("j", "-");                                   /* m<n> does not set the mark */
    ASK("m13000", "er range limits");                /* like f13000: outside the limits of r */
    ASK("js", "ok");
    ASK("j", "16340");
    ASK("f20000", "ok");
    run_for(3000 * MS);
    ASK("jg", "ok");
    run_for(3000 * MS);
    ASK("f", "16340");
    ASK("m20000", "ok");
    run_for(3000 * MS);
    ASK("f", "20000");
    ASK("js", "ok");
    ASK("j", "20000");
    ASK("jx", "ok");
    ASK("j", "-");
    for (const char *const *l = (const char *const[]){"m", "ms", "mg", "mx", "u", "ux", "uf", "ua", NULL}; *l; l++)
        ASK(*l, "er nocap");
    ASK("j", "-");
    ASK("f16340", "ok");
    run_for(3000 * MS);
    ASK("js", "ok");
    ASK("f25000", "ok");
    run_for(100 * MS);
    ASK("q", "ok");
    run_for(500 * MS);
    D_HAS("move_rc=aborted");
    L.in.button = true;
    run_for(300 * MS);
    L.in.button = false;
    run_for(3000 * MS);
    ASK("f", "16340");
    D_HAS("move_rc=ok");
}

/* The board writes `* …` lines only after `LOG ON` and none after `LOG OFF` (PROTOCOL.md § 1 rule 3); `LOG ALL` adds
 * each periodic frame outside the cap of 30 lines per second, and `dropped` of `DEBUG` is the journal's own count of
 * lost lines (§ 3, `LOG`, `DEBUG`). */
static void t_journal(void)
{
    uint32_t d0;
    unsigned n = 0;
    printf("log: LOG ON then a goto -> * tx and * rx; LOG OFF -> nothing more; LOG ALL: each frame, nothing muted, dropped\n");
    mounted();
    ASK("LOG ON", "ok log=1 all=0");
    jdrain();
    ASK("f25000", "ok");
    run_for(3000 * MS);
    jdrain();
    CHECK(jfind("* tx ", " 1D ") >= 0, "* tx: the 0x04 that carries the 0x1D setpoint");
    CHECK(jfind("* rx ", NULL) >= 0, "* rx: the ack of the 0x1D behind the 0x06");
    CHECK(jfind("* motion ", " arrived") >= 0, "* motion <t> arrived");
    ASK("LOG OFF", "ok log=0 all=0");
    ASK("f20000", "ok");
    run_for(3000 * MS);
    CHECK(jdrain() == 0, "LOG OFF: nothing more (%zu)", n_jl);

    ask("DEBUG");
    CHECK(sscanf(strstr(R, " dropped=") ? strstr(R, " dropped=") : "", " dropped=%u", &n) == 1 && n == 0, "dropped=0 (%u)", n);
    d0 = bsk_journal_dropped();
    ASK("LOG ALL", "ok log=1 all=1");
    run_for(1000 * MS);
    CHECK(jdrain() >= 240 && n_jl < 300, "LOG ALL, one second of loop (240 frames): each one, outside the cap (%zu lines)", n_jl);
    CHECK(bsk_journal_dropped() == d0, "nothing muted (%lu)", (unsigned long)(bsk_journal_dropped() - d0));
    ask("DEBUG");
    CHECK(sscanf(strstr(R, " dropped=") ? strstr(R, " dropped=") : "", " dropped=%u", &n) == 1 && n == bsk_journal_dropped(),
          "DEBUG -> dropped=%u", n);
    ASK("LOG OFF", "ok log=0 all=0");
}

/* The fake 135 started, the mark 30000 stored (direction unknown; the 135's key computed by hand):
 * in RESTORING, moving towards it (from 16384, the fake 135's pose at the end of homing, to 30200 first). */
static void restoring_135(void)
{
    bsk_status_t st = {0};
    bench();
    store_sim_poke("01030800bf087", 30000);
    l135_power(&L, phy_sim_now(), true);
    d2(true);
    for (int k = 0; k < 6000 && st.session_state != SESSION_RESTORING; k++) {
        run_for(1 * MS);
        bsk_session_status(&st);
    }
    run_for(100 * MS);
}

/* In RESTORING, the letters that need the lens reply `er busy boot`, `r` included; `e` = `y`; `t` says restoring.
 * `q` stops the return: `ok`, READY, the position read. `b` restarts the session: the return is not a command in
 * flight (the refusal of `b` during a move does not apply). The return is not a host move: `move_rc` says nothing
 * about it. */
static void t_restore(void)
{
    static const char *const busy[] = {"f", "f20000", "f+10", "r", "d", "a", "a5.6", "o", "i", "j", "js", "m16000", "jg", "jx", "p0"};
    int p;
    printf("RESTORING: letters -> er busy boot, e -> y, t -> restoring; q -> ok, ready; b -> ok\n");
    restoring_135();
    T_HAS("boot_state=restoring");
    T_HAS("busy=boot");
    ASK("e", "y");
    for (size_t k = 0; k < sizeof busy / sizeof busy[0]; k++) ASK(busy[k], "er busy boot");
    T_HAS("boot_state=restoring");
    ASK("q", "ok");
    T_HAS("boot_state=ready");
    ASK("e", "n");
    p = atoi(ask("f"));
    CHECK(p > 16384 && p < 30200, "f: stopped on the way ('%s')", R);
    T_HAS("last_op=boot:ok");
    D_HAS("move_rc=-");
    run_for(500 * MS);                               /* the fake 135 slows down after the 0x1C */
    p = atoi(ask("f"));
    run_for(2000 * MS);
    CHECK(atoi(ask("f")) == p && p < 30200, "q: the return does not resume ('%s')", R);

    restoring_135();
    ASK("b", "ok");
    T_HAS("boot_state=powering");
    run_for(15000 * MS);
    T_HAS("boot_state=ready");
    ASK("f", "30000");
    ASK("j", "30000");
    D_HAS("move_rc=-");
}

/* ─────────────────────────── Moonlite ─────────────────────────── */

/* What the transport writes, like host_usb.c: the reply and what HOST says to write after it; "": nothing. */
static char W[BSK_HOST_REPLY_MAX + 2];

static const char *wire(const char *line)
{
    const char *tail = bsk_host_line(line, R, sizeof R);
    snprintf(W, sizeof W, "%s%s", tail ? R : "", tail ? tail : "");
    return W;
}

#define WIRE(line, want) CHECK(!strcmp(wire(line), want), "'%s' -> '%s', expected '%s'", line, W, want)

/* The Moonlite fallback answers in exact bytes without an end of line; `:FG#` goes through the admission of `f<n>`
 * and a refused one moves nothing, `:FQ#` is `q`, `:GI#` is `e`; `:GP#` keeps the last valid position outside
 * READY, the restart by `b` and its partial identity included, and forgets it on removal, while the `:SN` target
 * lives as long as the board (PROTOCOL.md § 4). */
static void t_moonlite(void)
{
    bsk_status_t st;
    long p;
    size_t steps = 0, moved = 0, partial = 0;
    printf("Moonlite against the fake 135: :SN, :FG#, :GI#, :FQ#, :GP#; :GP# kept during the restart by b, 0000# on removal\n");
    mounted();
    WIRE(":GP", "4000#");                            /* 16384, the fake 135's pose after its init (POS_REST) */
    WIRE(":GN", "4000#");                            /* without :SN, the position */
    WIRE(":SN5000", "");
    WIRE(":FG", "");
    run_for(100 * MS);
    WIRE(":GI", "01#");
    run_for(3000 * MS);
    WIRE(":GI", "00#");
    WIRE(":GP", "5000#");                            /* 20480 */
    WIRE("f", "20480\n");
    WIRE(":SN3000", "");                             /* 12288: below the low limit, 13878 */
    WIRE(":FG", "");
    run_for(3000 * MS);
    WIRE(":GP", "5000#");                            /* refused: nothing moved */
    WIRE(":SN6000", "");                             /* 24576 */
    WIRE(":FG", "");
    run_for(150 * MS);
    WIRE(":FQ", "");
    run_for(2000 * MS);
    WIRE(":GI", "00#");
    p = strtol(wire(":GP"), NULL, 16);
    CHECK(p > 0x5000 && p < 0x6000 && W[4] == '#' && !W[5], ":FQ#: stopped on the way ('%s')", W);
    CHECK(!strcmp(ask("e"), "n"), "e: n after :FQ#");
    wire(":GP");
    {
        static char kept[sizeof W];
        memcpy(kept, W, sizeof W);
        ASK("b", "ok");
        for (;;) {
            run_for(1 * MS);
            bsk_session_status(&st);
            if (st.session_state == SESSION_READY || ++steps > 20000) break;
            if (st.lens_id_product && !st.lens_name[0]) partial++;
            if (strcmp(wire(":GP"), kept)) moved++;
        }
        CHECK(st.session_state == SESSION_READY && steps > 0 && !moved,
              "b: :GP# returns the last valid position during the whole restart ('%s'; %zu steps, %zu others)", kept, steps, moved);
        CHECK(partial > 0, "the restart goes through the 0x07 published before the name: not an identity change (%zu steps)", partial);
    }
    WIRE(":GP", "4000#");                            /* READY: the published position, back at the pose */
    d2(false);
    run_for(400 * MS);
    T_HAS("boot_state=off");
    WIRE(":GP", "0000#");                            /* the lens out: the position forgotten */
    WIRE(":GN", "6000#");                            /* the target survives */
    WIRE(":GI", "00#");
}

/* A line whose reply waits for the lens, served like host_usb.c: BSK_HOST_LATER, then bsk_host_later
 * after each step (1 ms, the app_main loop), 3 s at most. */
static const char *custom(const char *line)
{
    const char *tail = bsk_host_line(line, R, sizeof R);
    for (int i = 0; tail == BSK_HOST_LATER && i < 3000; i++) {
        run_for(1 * MS);
        tail = bsk_host_later(R, sizeof R);
    }
    if (tail == BSK_HOST_LATER) snprintf(R, sizeof R, "(no reply within 3 s)");
    return R;
}

#define CUSTOM(line, want) CHECK(!strcmp(custom(line), want), "'%s' -> '%s', expected '%s'", line, R, want)

/* The last 0x40 frame sent: 0x40 'P' sub d, then fifteen 00 (written by hand). */
static bool last40_is(uint8_t sub, uint8_t d)
{
    uint8_t want[19] = {0x40, 'P', sub, d};
    return !memcmp(last40, want, sizeof want);
}

#define ZEROS "00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00"

/* `CUSTOM WRITE` is the only write into the lens (PROTOCOL.md § 1 rule 7): `READ` sends 0x40 'P' 0xFA 00 and returns
 * the configuration as the 8th data byte, `WRITE <h><b>` sends 0x40 'P' 0x38 0x30 + (h << 4 | b) and returns a zero
 * echo, a digit outside 0-2 is `er range`, and the lens keeps the value in flash across a power cycle (§ 3.1;
 * 7_Docs/E-Mount/samyang.md § 5.2, § 6.3). */
static void t_custom(void)
{
    printf("CUSTOM against the fake 135: read (10 from the factory), written, read back, kept when the lens is plugged back in\n");
    mounted();
    memset(last40, 0, sizeof last40);
    CUSTOM("CUSTOM READ", "ok 00 00 00 00 00 00 00 10 00 00 00 00 00 00 00 00");   /* samyang.md § 6.3, factory § 5.2 */
    CHECK(last40_is(0xFA, 0x00), "READ: 40 50 FA 00 sent");
    CUSTOM("CUSTOM WRITE 02", "ok " ZEROS);                                        /* the echo, samyang.md § 6.3 */
    CHECK(last40_is(0x38, 0x32), "WRITE 02: 40 50 38 32 sent");
    CUSTOM("CUSTOM READ", "ok 00 00 00 00 00 00 00 02 00 00 00 00 00 00 00 00");
    ASK("f", "16384");                               /* the next line is served: nothing waits any more */
    d2(false);
    run_for(400 * MS);
    l135_power(&L, phy_sim_now(), false);
    run_for(500 * MS);
    l135_power(&L, phy_sim_now(), true);
    d2(true);
    run_for(4000 * MS);
    T_HAS("boot_state=ready");
    CUSTOM("CUSTOM READ", "ok 00 00 00 00 00 00 00 02 00 00 00 00 00 00 00 00");   /* kept in flash, samyang.md § 5.2 */
    CUSTOM("CUSTOM WRITE 3", "er range CUSTOM READ|WRITE <0-2><0-2>");
    CUSTOM("CUSTOM WRITE 10", "ok " ZEROS);                                        /* the factory setting */
    CUSTOM("CUSTOM READ", "ok 00 00 00 00 00 00 00 10 00 00 00 00 00 00 00 00");
    d2(false);
    run_for(400 * MS);
    CUSTOM("CUSTOM READ", "er nolens");
}

/* PROTOCOL.md § 3.1: `CUSTOM WRITE 21` whose transmission fails after the write (the end of its sending not seen,
 * phy.c; injected into the simulated PHY): `er link bus`, and the frame went out, the fake 135 stored 0x21 in its
 * flash. The `CUSTOM READ` that follows: `er link desync`, nothing sent, the reply to the write, arrived in the
 * meantime, returned to no one. The lens unplugged then plugged back in: `CUSTOM READ` served, 21 stored. The hazard:
 * a READ sent after such a write would take the write's late reply for its own (sim/fuzz/repro_v1.sh plays the same
 * case outside the suite). */
static void t_custom_bus(void)
{
    unsigned n0;
    printf("CUSTOM: the write gone out behind 'er link bus', then 'er link desync' until replugging\n");
    mounted();
    CHECK(L.custom == 0x10, "the factory fake 135: 0x10, read 0x%02X", L.custom);
    memset(last40, 0, sizeof last40);
    phy_sim_send_bus_written(0x40);
    CUSTOM("CUSTOM WRITE 21", "er link bus");
    CHECK(last40_is(0x38, 0x51), "WRITE 21: 40 50 38 51 sent");
    run_for(200 * MS);
    CHECK(L.custom == 0x21, "the frame went out: the fake 135 stored 0x21, read 0x%02X", L.custom);
    n0 = n_once;
    CUSTOM("CUSTOM READ", "er link desync");
    run_for(200 * MS);
    CHECK(n_once == n0, "refused: nothing sent outside the loop");
    ASK("f", "16384");                               /* the next line is served: nothing waits */
    d2(false);
    run_for(400 * MS);
    l135_power(&L, phy_sim_now(), false);
    run_for(500 * MS);
    l135_power(&L, phy_sim_now(), true);
    d2(true);
    run_for(4000 * MS);
    T_HAS("boot_state=ready");
    CUSTOM("CUSTOM READ", "ok 00 00 00 00 00 00 00 21 00 00 00 00 00 00 00 00");
}

/* The rail FAULTs (PROTOCOL.md § 3, `* rail` and `DEBUG`), through the simulated PHY (fault_edge, like the board),
 * the SESSION, the journal and HOST, the fake 135 in READY. One line per change, the commanded state of the rail at
 * its instant; an activation finished before being read, counted; under the ceiling of 30 lines per second, a burst
 * whose excess lines are counted in `dropped`, the counters exact. Nothing else changes: `t` is the same, the
 * session stays where it is. The instants and the counts are written by hand: READY at 5000 ms (T0, then 4 s), a
 * second and a half of silence under LOG ON before each series. */
static void t_rail_fault(void)
{
    char t0[BSK_HOST_REPLY_MAX];
    uint32_t d0;
    long i;
    printf("rail FAULTs: * rail in the log, rail on or cut, a brief activation, a burst; DEBUG; t unchanged\n");
    mounted();
    ASK("LOG ON", "ok log=1 all=0");
    run_for(1500 * MS);                              /* 6500 ms */
    jdrain();
    snprintf(t0, sizeof t0, "%s", ask("t"));
    phy_sim_rail_fault(BSK_RAIL_MOTOR, true);        /* rail on: held 20 ms */
    run_for(20 * MS);
    phy_sim_rail_fault(BSK_RAIL_MOTOR, false);
    run_for(20 * MS);
    phy_sim_rail_fault(BSK_RAIL_LOGIC, false);       /* read back inactive: an activation finished before being read */
    run_for(20 * MS);                                /* 6560 ms */
    jdrain();
    CHECK(n_jl == 4 && !strcmp(JL[0], "* rail 6500 motor fault cmd=on") && !strcmp(JL[1], "* rail 6520 motor ok cmd=on") &&
              !strcmp(JL[2], "* rail 6540 logic fault cmd=on") && !strcmp(JL[3], "* rail 6540 logic ok cmd=on"),
          "rails on: four lines, the brief activation in two at the same instant (%zu: '%s'…)", n_jl, n_jl ? JL[0] : "");
    CHECK(!strcmp(ask("t"), t0), "t unchanged: '%s'", R);
    D_HAS("fault_motor=1");
    D_HAS("fault_logic=1");

    ASK("p0", "ok");                                 /* OFF, rails cut */
    run_for(100 * MS);                               /* 6660 ms */
    phy_sim_rail_fault(BSK_RAIL_MOTOR, true);
    run_for(10 * MS);
    phy_sim_rail_fault(BSK_RAIL_MOTOR, false);
    run_for(1500 * MS);                              /* 8170 ms */
    jdrain();
    CHECK(jfind("* rail 6660 motor fault cmd=off", NULL) >= 0 && jfind("* rail 6670 motor ok cmd=off", NULL) >= 0 &&
              jfind("* rail ", " cmd=on") < 0,
          "rails cut (p0): the activation and the drop, cmd=off");
    T_HAS("boot_state=off");

    d0 = bsk_journal_dropped();
    for (unsigned k = 0; k < 40; k++) {              /* 40 short activations, one every 10 ms: 80 lines in 400 ms */
        phy_sim_rail_fault(BSK_RAIL_MOTOR, false);
        run_for(10 * MS);
    }
    jdrain();
    for (i = 0; i < (long)n_jl && !strncmp(JL[i], "* rail ", 7); i++) continue;
    CHECK(n_jl == 30 && i == 30 && !strcmp(JL[0], "* rail 8170 motor fault cmd=off") &&
              !strcmp(JL[29], "* rail 8310 motor ok cmd=off"),
          "a burst: the first 30 lines, those of the first 15 activations (%zu)", n_jl);
    CHECK(bsk_journal_dropped() - d0 == 50, "the 50 others counted in dropped (%lu)", (unsigned long)(bsk_journal_dropped() - d0));
    D_HAS("fault_motor=42");                         /* 1 + 1 + 40 */
    D_HAS("fault_logic=1");
    ASK("LOG OFF", "ok log=0 all=0");
}

/* `nvs` of DEBUG: the NVS state the store returns (bsk_store_nvs), passed through the SESSION (bsk_session_debug). */
static void t_nvs(void)
{
    printf("DEBUG: nvs, the NVS state returned by the store, through the SESSION\n");
    store_sim_reset();
    D_HAS("nvs=ok");
    g_store_sim.nvs = BSK_STORE_NVS_ERASED;
    D_HAS("nvs=erased");
    g_store_sim.nvs = BSK_STORE_NVS_BROKEN;
    D_HAS("nvs=er");
    store_sim_reset();
}

/* The heap of DEBUG, at the end of the line: the one the simulation returns (sim/stacks_sim.c, 200000 and 150000
 * bytes). */
static void t_heap(void)
{
    printf("DEBUG: heap_free and heap_min, the heap returned by the simulation, at the end of the line\n");
    D_HAS("nvs=ok heap_free=200000 heap_min=150000");   /* has: at the end of the line, after the NVS */
}

int main(void)
{
    duration_guard_arm();
    t_boot();
    t_goto();
    t_stop();
    t_home();
    t_aperture();
    t_power();
    t_hold_d2();
    t_hold_session();
    t_p1_ready();
    t_p1_boot();
    t_fault();
    t_marks();
    t_journal();
    t_restore();
    t_moonlite();
    t_custom();
    t_custom_bus();
    t_rail_fault();
    t_nvs();
    t_heap();
    printf("HOST against the fake 135: %d checks, %d failure(s)\n", checks, fails);
    return fails ? 1 : 0;
}
