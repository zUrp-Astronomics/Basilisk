/* The test of the status LED patterns, the computation of components/led/led.c without the PWM: sequences of
 * snapshots (bsk_status_t) are replayed at the board's rate, BSK_LED_TICK_US, and the returned intensity is read at
 * given instants. Run by 4_Firmware/run.sh (CI job `firmware`); each rule is held by a mutation.
 *
 * Each expected value is computed by hand from the values of components/led/led.c, which are (the ceiling at 100 %:
 * a level of 100 % is 10000):
 *   - the steady "ON": 10000 from 0 to 990 ms;
 *   - the READY breathing, from entry: 1000 -> 5000 in 3000 ms, then 5000 -> 1000 in 3000 ms, looping; at e ms
 *     from entry, 1000 + 4000 × e / 3000, then 5000 − 4000 × (e − 3000) / 3000, divisions truncated towards zero;
 *   - the OFF sign of life, from entry: 0 for 8000 ms, 0 -> 5000 in 1000, 5000 -> 0 in 1000, looping;
 *   - IN: 10000 for 60, 0 for 140; OUT: 10000 for 350, 0 for 350; from the first step, held 300 ms after the last;
 *   - the init: 3000 for 100, 0 for 900; RESTORING: 10000 for 40, 0 for 60; RECOVERING: 10000, 0, 10000, 0,
 *     100 ms each, then 0 until 2000;
 *   - one-shots: lens seen 10000 for 400; init OK 0 -> 10000 in 500; arrived 10000 for 1000; aperture 10000 for
 *     80; mark saved three times (10000 for 100, 0 for 150); mark cleared 10000 -> 0 in 500;
 *   - FAULT: n flashes of 300, 300 of pause each, then 2000; n = 1 (E_LOST), 3 (E_HOME_FAILED);
 *   - the no-link warning: bursts at 2000, 4060 and 6120, each 10000 for 80 at +0, +160, +320 and +480, otherwise 0,
 *     over at 8180. */
#include <stdio.h>
#include <string.h>

#include "bsk_led.h"

#define MS   1000u
#define TICK 10u                    /* ms: BSK_LED_TICK_US, written by hand */
#define SPAN 30000u                 /* ms replayed at most per scenario */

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

static bsk_status_t S;              /* the snapshot the session publishes, modified by the scenario */
static uint64_t now_ms;             /* the last instant evaluated */
static uint16_t LOG[SPAN / TICK + 1];   /* the intensity returned at each instant evaluated */
static bool link_present;           /* the USB link, set by the scenario */
static unsigned link_reads;         /* how many times led.c read it */

static bool link_read(void)
{
    link_reads++;
    return link_present;
}

static void eval_at(uint64_t t) { LOG[t / TICK] = bsk_led_eval(&S, t * MS); }

/* A scenario: the board starts at 0 with snapshot `st` and a USB link; first evaluation at 0. */
static void start(uint8_t st)
{
    memset(&S, 0, sizeof S);
    memset(LOG, 0, sizeof LOG);
    S.session_state = st;
    link_present = true;
    link_reads = 0;
    bsk_led_init(0, link_read);
    now_ms = 0;
    eval_at(0);
}

/* The same scenario, with no USB link until the test gives one. */
static void start_no_link(uint8_t st)
{
    start(st);
    link_present = false;
}

/* The evaluations up to `t` ms included, with the snapshot as it is. */
static void to(uint64_t t)
{
    while (now_ms < t) {
        now_ms += TICK;
        eval_at(now_ms);
    }
}

/* The intensity returned at `t` (already evaluated). */
static uint16_t at(uint64_t t) { return LOG[t / TICK]; }

#define AT(t, want) CHECK(at(t) == (want), "at %u ms: %u, expected %u", (unsigned)(t), (unsigned)at(t), (unsigned)(want))

/* The measured position (a 0x06 read). */
static void measure(int32_t pos)
{
    S.capabilities |= CAP_LIMITS_REPORTED;
    S.focus_position = pos;
}

/* A step of `d` every 20 ms, from `from` to `to_` ms included: the position changes before the instant is
 * evaluated. */
static void steps(uint64_t from, uint64_t to_, int32_t d)
{
    for (uint64_t t = from; t <= to_; t += 20) {
        to(t - TICK);
        S.focus_position += d;
        to(t);
    }
}

/* ─────────────────────────── startup, OFF ─────────────────────────── */

/* At power-up the LED is steady for 1 s; OFF then shows a 2 s swell every 10 s, phased from the entry into OFF, and a
 * lens removal has no pattern of its own (7_Docs/MANUAL.md, "Read the LED"; components/led/led.c, `observe`). */
static void t_on_life(void)
{
    printf("the steady 'ON' at startup, then the sign of life in OFF: a 2 s breath every 10 s\n");
    start(SESSION_OFF);
    to(20000);
    AT(0, 10000);
    AT(990, 10000);
    AT(1000, 0);
    AT(7990, 0);
    AT(8000, 0);
    AT(8500, 2500);
    AT(9000, 5000);
    AT(9500, 2500);
    AT(10000, 0);
    AT(18500, 2500);
    AT(19000, 5000);

    printf("the sign of life from the entry into OFF, after a session; the removed lens has no pattern\n");
    start(SESSION_READY);
    to(1990);
    S.session_state = SESSION_OFF;                /* the D2 drop */
    to(12000);
    AT(2000, 0);
    AT(2400, 0);
    AT(10500, 2500);
    AT(11000, 5000);
}

/* ─────────────────────────── READY at rest ─────────────────────────── */

/* READY at rest breathes between 10 % and 50 % over 6 s (7_Docs/MANUAL.md, "Read the LED"). The activity patterns
 * follow the position the lens reports in its 0x06, never the commanded motion: a goto that moves nothing leaves the
 * breathing as it is (components/led/led.c, `observe`). */
static void t_breath(void)
{
    printf("READY at rest: the 10-50 %% breathing, 6 s period; a commanded goto with no step read changes nothing\n");
    start(SESSION_READY);
    measure(20000);
    to(1500);
    S.motion_state = MOTION_COMMANDED;            /* the motor moves, the LED blinks; here it does not move */
    to(8000);
    AT(1500, 3000);
    AT(2000, 3666);
    AT(3000, 5000);
    AT(4500, 3000);
    AT(6000, 1000);
    AT(7500, 3000);
}

/* ─────────────────────────── focus: IN, OUT ─────────────────────────── */

/* A rising position shows short fast pulses (IN, 60/140 ms), a falling one long slow pulses (OUT, 350/350 ms), for
 * every lens and whatever moves the focus, the ring included; each is held 300 ms after the last step and restarts
 * from its beginning on a change of direction (7_Docs/MANUAL.md, "Read the LED"; components/led/led.c, `observe`). */
static void t_focus(void)
{
    printf("IN then OUT, by the ring (no goto): IN increasing 60/140, OUT decreasing 350/350, held 300 ms\n");
    start(SESSION_READY);
    measure(20000);
    steps(2000, 2400, 250);
    to(2900);
    AT(1990, 3653);
    AT(2000, 10000);
    AT(2050, 10000);
    AT(2060, 0);
    AT(2190, 0);
    AT(2200, 10000);
    AT(2260, 0);
    AT(2400, 10000);
    AT(2650, 10000);
    AT(2660, 0);
    AT(2690, 0);
    AT(2700, 4600);
    steps(3000, 3400, -250);
    to(4000);
    AT(3000, 10000);
    AT(3340, 10000);
    AT(3350, 0);
    AT(3690, 0);
    AT(3700, 4067);

    printf("a change of direction during activity restarts the pattern from its beginning\n");
    steps(5000, 5100, 250);
    steps(5120, 5200, -250);
    to(5600);
    AT(5100, 0);
    AT(5120, 10000);
    AT(5460, 10000);
    AT(5470, 0);
    AT(5490, 0);
    AT(5500, 1667);
}

/* RESTORING, the return to the mark, flickers 40/60 ms while nothing moves; a measured step there shows IN or OUT as
 * in any state, and the aperture flash and the mark patterns belong to READY only (7_Docs/MANUAL.md, "Read the LED";
 * components/led/led.c, `observe`). */
static void t_focus_restoring(void)
{
    printf("RESTORING: the 40/60 flicker when nothing moves, IN when the motor moves; neither aperture nor "
           "mark outside READY\n");
    start(SESSION_HOMING);
    measure(14623);
    S.aperture_current = 0x1100;
    to(1100);
    AT(1000, 3000);
    AT(1090, 3000);
    AT(1100, 0);
    to(1990);
    S.session_state = SESSION_RESTORING;
    to(2190);
    S.aperture_current = 0x1200;
    to(2290);
    S.mark_sets = 1;
    steps(2500, 2700, 250);
    to(3100);
    AT(2000, 10000);
    AT(2030, 10000);
    AT(2040, 0);
    AT(2090, 0);
    AT(2100, 10000);
    AT(2250, 0);                                  /* the aperture changed in RESTORING: nothing */
    AT(2350, 0);                                  /* the set counter changed in RESTORING: nothing */
    AT(2500, 10000);
    AT(2560, 0);
    AT(2600, 0);
    AT(2700, 10000);
    AT(2990, 0);
    AT(3000, 10000);
    AT(3050, 0);

    printf("RESTORING: OUT when the motor decreases\n");
    steps(3500, 3700, -250);
    to(4100);
    AT(3500, 10000);
    AT(3650, 10000);                              /* OUT; IN would be at 0 (150 ≥ 60), the flicker too (1650 % 100 ≥ 40) */
    AT(3840, 10000);
    AT(3850, 0);
    AT(3900, 0);                                  /* OUT; IN and the flicker would be at 10000 */
    AT(4000, 10000);                              /* the last step at 3700, held until 3990: the flicker, 2000 % 100 */
    AT(4050, 0);
}

/* A homing moves the motor (the 0x10, 7_Docs/PROTOCOL.md § 7), and its measured steps show IN and OUT over the dim
 * init blink, which keeps its timing from the entry into the init states (components/led/led.c, `observe`, `fam_t`). */
static void t_focus_init(void)
{
    printf("HOMING (the 0x10 homing moves the motor): IN then OUT take precedence over the init pattern\n");
    start(SESSION_HOMING);
    measure(14623);
    to(1990);
    steps(2000, 2200, 250);
    to(3000);
    AT(1900, 0);                                  /* the init since entry at 0: 3000 from 0 to 90 ms of each second */
    AT(1990, 0);
    AT(2000, 10000);                              /* IN; the init would be at 3000 */
    AT(2050, 10000);
    AT(2060, 0);                                  /* IN; the init would be at 3000 */
    AT(2200, 10000);
    AT(2490, 0);
    AT(2500, 0);                                  /* the last step at 2200, held until 2490: the init, 500 */
    AT(3000, 3000);
    steps(3500, 3700, -250);
    to(4200);
    AT(3500, 10000);                              /* OUT; the init would be at 0 */
    AT(3840, 10000);
    AT(3850, 0);
    AT(3990, 0);
    AT(4000, 3000);                               /* the init again, 4000 % 1000 */
    AT(4090, 3000);
    AT(4100, 0);
}

/* ─────────────────────────── first measurement, aperture, mark ─────────────────────────── */

/* Only a change between two consecutive valid readings is an event: the first 0x06, the first aperture and a position
 * lost then read again do not light the LED, so validity transitions never show as movement; an aperture change in
 * READY is one 80 ms flash (components/led/led.c, `observe`; 7_Docs/MANUAL.md, "Read the LED"). */
static void t_first_values(void)
{
    printf("the first 0x06 and the first aperture read have no effect; nor does the measurement lost then back\n");
    start(SESSION_READY);
    to(1990);
    measure(14623);
    S.aperture_current = 0x1100;
    to(2490);
    S.capabilities = 0;
    S.focus_position = 0;
    to(2590);
    measure(20000);
    to(2990);
    S.aperture_current = 0x1200;
    to(3200);
    AT(2000, 3666);
    AT(2050, 3733);
    AT(2100, 3800);
    AT(2500, 4333);
    AT(2600, 4466);
    printf("the aperture changed in READY: an 80 ms flash\n");
    AT(3000, 10000);
    AT(3070, 10000);
    AT(3080, 4894);
}

/* The mark patterns follow the counters of committed mark actions, never mark_valid or mark_position, which a zoom or
 * a reload change without a gesture: three flashes for a set, a 500 ms fade-out for a clear (7_Docs/MANUAL.md, "Read
 * the LED"; include/bsk_contract.h, `mark_sets`; components/led/led.c, `observe`). */
static void t_marks(void)
{
    printf("the set counter: three flashes; the clear counter: the fade-out; mark_valid and mark_position without a counter: "
           "nothing\n");
    start(SESSION_READY);
    measure(20000);
    to(3990);
    S.mark_valid = true;                          /* a re-read returned */
    S.mark_position = 16340;
    to(4190);
    S.mark_position = 15000;                      /* a zoom: another key, another mark */
    to(4390);
    S.mark_valid = false;                         /* a zoom: without a mark */
    to(4990);
    AT(4000, 3667);
    AT(4200, 3400);
    AT(4400, 3134);
    S.mark_sets = 1;
    S.mark_valid = true;
    S.mark_position = 20000;
    to(6990);
    AT(5000, 10000);
    AT(5090, 10000);
    AT(5100, 0);
    AT(5240, 0);
    AT(5250, 10000);
    AT(5500, 10000);
    AT(5600, 0);
    AT(5740, 0);
    AT(5750, 1334);
    S.mark_clears = 1;
    S.mark_valid = false;
    to(7600);
    AT(7000, 10000);
    AT(7250, 5000);
    AT(7490, 200);
    AT(7500, 3000);
}

/* ─────────────────────────── the end of a startup ─────────────────────────── */

/* The lens seen (OFF -> POWERING, its only sign in the snapshot) is one 400 ms flash, then one dim slow blink from
 * POWERING to HOMING; the entry into READY rises in 500 ms ("init OK"), or holds 1 s ("arrived") only when the return
 * to the mark arrived (7_Docs/MANUAL.md, "Read the LED"; components/led/led.c, `observe`, `fam_t`). */
static void t_boot_end(void)
{
    printf("the init: a slow, dim flash, a single family from POWERING to HOMING; the lens seen: OFF -> POWERING\n");
    start(SESSION_OFF);
    to(1990);
    S.session_state = SESSION_POWERING;
    to(3040);
    S.session_state = SESSION_IDENTIFYING;
    to(4490);
    S.session_state = SESSION_HOMING;
    to(5000);
    AT(2000, 10000);
    AT(2390, 10000);
    AT(2400, 0);
    AT(3000, 3000);
    AT(3100, 0);
    AT(4000, 3000);
    AT(5000, 3000);

    printf("end of RESTORING: 'arrived' on ARRIVED\n");
    start(SESSION_RESTORING);
    measure(14623);
    to(3990);
    S.session_state = SESSION_READY;
    S.motion_state = MOTION_ARRIVED;
    to(5100);
    AT(4000, 10000);
    AT(4990, 10000);
    AT(5000, 2333);

    printf("end of RESTORING by q (ABORTED): 'init OK'; HOMING -> READY: 'init OK', even on an ARRIVED\n");
    start(SESSION_RESTORING);
    measure(14623);
    to(1990);
    S.session_state = SESSION_READY;
    S.motion_state = MOTION_ABORTED;
    to(2600);
    AT(2000, 0);
    AT(2250, 5000);
    AT(2490, 9800);
    AT(2500, 1666);
    start(SESSION_HOMING);
    S.motion_state = MOTION_ARRIVED;
    to(1990);
    S.session_state = SESSION_READY;
    to(2600);
    AT(2000, 0);
    AT(2250, 5000);
    AT(2500, 1666);
}

/* RECOVERING, the retry after a failed start or a lost lens, double-flashes every 2 s (7_Docs/MANUAL.md, "Read the
 * LED"). Its new attempt keeps the lens powered (7_Docs/PROTOCOL.md § 7), so RECOVERING -> POWERING shows the init
 * blink, not the "lens seen" flash, which only OFF -> POWERING gives (components/led/led.c, `observe`). */
static void t_recovering(void)
{
    printf("RECOVERING: a double flash every 2 s; RECOVERING -> POWERING: the init, not 'lens seen'\n");
    start(SESSION_READY);
    to(5990);
    S.session_state = SESSION_RECOVERING;
    to(8990);
    S.session_state = SESSION_POWERING;
    to(9200);
    AT(6000, 10000);
    AT(6090, 10000);
    AT(6100, 0);
    AT(6200, 10000);
    AT(6300, 0);
    AT(7990, 0);
    AT(8000, 10000);
    AT(9000, 3000);
    AT(9150, 0);
}

/* ─────────────────────────── FAULT ─────────────────────────── */

static void fault_at(bsk_err_t why)
{
    start(SESSION_READY);
    to(1990);
    S.session_state = SESSION_FAULT;
    S.last_error = why;
    to(9000);
}

/* FAULT tells its reason by repeated groups of flashes, 1 for a lost lens (E_LOST), 3 for a homing failure
 * (E_HOME_FAILED), and masks every other pattern so the count stays readable: the activity, the counters, and a
 * running one-shot, dropped and not resumed on exit (7_Docs/MANUAL.md, "Read the LED"; components/led/led.c,
 * `observe`, `intensity`). */
static void t_fault(void)
{
    printf("FAULT: the code from the reason: 1 E_LOST, 3 E_HOME_FAILED\n");
    fault_at(E_LOST);
    AT(2000, 10000);
    AT(2290, 10000);
    AT(2300, 0);
    AT(4590, 0);
    AT(4600, 10000);
    fault_at(E_HOME_FAILED);
    AT(3200, 10000);
    AT(3800, 0);
    AT(5790, 0);
    AT(5800, 10000);

    printf("FAULT masks everything: the activity, the counters, the running one-shot, forgotten on exit\n");
    start(SESSION_READY);
    measure(30000);
    steps(1500, 1990, -10);
    S.session_state = SESSION_FAULT;
    S.last_error = E_LOST;
    steps(2000, 2400, -10);
    S.mark_sets = 3;
    to(2600);
    AT(2100, 10000);                              /* OUT, 600 ms after its start: off */
    AT(2300, 0);
    AT(2500, 0);
    start(SESSION_READY);
    to(1490);
    S.mark_sets = 1;
    to(1590);
    S.session_state = SESSION_FAULT;
    S.last_error = E_LOST;
    to(1690);
    S.session_state = SESSION_OFF;
    to(2000);
    AT(1600, 10000);
    AT(1760, 0);                                  /* the mark, at 260 ms: lit; forgotten */
}

/* ─────────────────────────── the one-shots among themselves ─────────────────────────── */

/* A one-shot interrupts the activity, which runs on underneath and resumes where it stands; a one-shot started while
 * another runs replaces it and nothing is queued, so a burst of aperture changes is one flash and a mark pattern cut
 * by an aperture flash is not resumed (components/led/led.c, `intensity`, `observe`: the last one-shot wins). */
static void t_punctual(void)
{
    printf("a one-shot interrupts the activity, which resumes at its phase; a burst merges; the last one wins, no queue\n");
    start(SESSION_READY);
    measure(30000);
    S.aperture_current = 0x1100;
    for (uint64_t t = 2000; t <= 3000; t += 20) {
        to(t - TICK);
        S.focus_position -= 10;
        if (t == 2500) S.aperture_current = 0x1200;
        to(t);
    }
    to(3990);
    AT(2490, 0);
    AT(2500, 10000);
    AT(2550, 10000);
    AT(2580, 0);
    AT(2700, 10000);
    S.aperture_current = 0x1300;
    to(4020);
    S.aperture_current = 0x1400;
    to(4050);
    S.aperture_current = 0x1500;
    to(4300);
    AT(4100, 10000);
    AT(4130, 10000);
    AT(4140, 3480);
    to(5990);
    S.mark_sets = 1;
    to(6090);
    S.aperture_current = 0x1600;
    to(6400);
    AT(6150, 10000);
    AT(6180, 1240);
    AT(6260, 1346);
}

/* ─────────────────────────── the ceiling ─────────────────────────── */

/* The `k` ceiling scales every pattern, 0 turns the LED off, a value above 100 is refused and leaves the ceiling
 * unchanged, and nothing is stored: 100 at each start-up (7_Docs/PROTOCOL.md § 2, line `k`; include/bsk_led.h). */
static void t_ceiling(void)
{
    printf("the ceiling scaled: at 5 %%, the breathing from 0.5 to 2.5 %%; at 0, nothing; above 100, "
           "refused\n");
    start(SESSION_READY);
    CHECK(bsk_led_ceiling() == 100, "the ceiling at startup: 100 (%u)", bsk_led_ceiling());
    CHECK(bsk_led_ceiling_set(5) && bsk_led_ceiling() == 5, "5: taken");
    to(6000);
    AT(500, 500);
    AT(1500, 150);
    AT(3000, 250);
    AT(6000, 50);
    CHECK(!bsk_led_ceiling_set(101) && bsk_led_ceiling() == 5, "101: refused, 5 kept");
    CHECK(bsk_led_ceiling_set(0) && bsk_led_ceiling() == 0, "0: taken");
    to(7500);
    AT(7500, 0);
    CHECK(bsk_led_ceiling_set(100) && bsk_led_ceiling() == 100, "100: taken");
    to(9000);
    AT(9000, 5000);
    bsk_led_init(0, link_read);
    CHECK(bsk_led_ceiling() == 100, "bsk_led_init: 100 again, nothing is stored");
}

/* ─────────────────────────── the no-link warning ─────────────────────────── */

/* The instants of one burst, from its start, as (offset, level): the edges of its four flashes of 80 ms, 80 ms apart. */
static void burst_at(uint64_t b)
{
    static const struct { uint16_t e, v; } EDGES[] = {
        {0, 10000},   {70, 10000},  {80, 0},  {150, 0},  {160, 10000}, {230, 10000}, {240, 0}, {310, 0},
        {320, 10000}, {390, 10000}, {400, 0}, {470, 0},  {480, 10000}, {550, 10000}, {560, 0}, {640, 0},
        {2050, 0},
    };
    for (size_t i = 0; i < sizeof EDGES / sizeof EDGES[0]; i++) AT(b + EDGES[i].e, EDGES[i].v);
}

/* Without a USB link at 2 s, the warning plays three bursts of four flashes from 2000 ms, each with 1500 ms of pause
 * after its last flash, and ends at 8180 ms. READY breathes under it, so each dark reading shows that the warning, not
 * the background, sets the level (7_Docs/MANUAL.md, "Read the LED"; components/led/led.c, `nolink`). */
static void t_nolink_pattern(void)
{
    printf("no link at 2 s: three bursts of four flashes from 2000 ms, the window over at 8180 ms\n");
    start_no_link(SESSION_READY);
    to(8300);
    AT(990, 10000);
    AT(1000, 2333);
    AT(1990, 3653);
    burst_at(2000);
    burst_at(4060);
    burst_at(6120);
    AT(8160, 0);
    AT(8170, 0);
    AT(8180, 3906);                               /* the breathing, 8180 % 6000 = 2180 */
    AT(8240, 3986);                               /* a fourth burst would be lit here */
}

/* With a link at 2 s, the warning never starts and the LED shows what it shows without it; the other scenarios of this
 * file, all with a link, hold the rest of the patterns (components/led/led.c, `nolink_playing`). */
static void t_nolink_link_present(void)
{
    printf("a link at 2 s: no warning, the READY breathing unchanged, the sign of life in OFF unchanged\n");
    start(SESSION_READY);
    to(9000);
    AT(2000, 3666);
    AT(2070, 3760);
    AT(2080, 3773);
    AT(3000, 5000);
    AT(4060, 3587);
    AT(6120, 1160);
    AT(8170, 3893);
    AT(8180, 3906);
    start(SESSION_OFF);
    to(9000);
    AT(2000, 0);
    AT(8100, 500);
    AT(8180, 900);
}

/* A link that appears during the warning ends it at the next evaluation, in a burst or in a pause, and the LED shows
 * the pattern it would have shown, a masked one-shot still running at its own phase; the warning does not come back if
 * that link is lost (components/led/led.c, `nolink_playing`). */
static void t_nolink_link_arrives(void)
{
    printf("the link arrives during a flash: the warning ends at the next evaluation, the breathing at its phase\n");
    start_no_link(SESSION_READY);
    to(2160);
    link_present = true;
    to(2300);
    AT(2160, 10000);
    AT(2170, 3893);
    AT(2230, 3973);                               /* the warning would be lit */
    AT(2240, 3986);                               /* the warning would be dark */

    printf("the link arrives during a pause, then is lost: the warning does not come back\n");
    start_no_link(SESSION_READY);
    to(3000);
    link_present = true;
    to(3100);
    link_present = false;
    to(6200);
    AT(3000, 0);
    AT(3010, 4987);
    AT(4060, 3587);
    AT(6120, 1160);

    printf("the link arrives during a masked one-shot: 'init OK' at its phase from 2200, then the breathing\n");
    start_no_link(SESSION_HOMING);
    to(2190);
    S.session_state = SESSION_READY;
    to(2390);
    link_present = true;
    to(2800);
    AT(2200, 10000);                              /* the warning flash; 'init OK' would be at 0 */
    AT(2300, 0);                                  /* the warning pause; 'init OK' would be at 2000 */
    AT(2390, 10000);                              /* the warning flash, the last */
    AT(2400, 4000);                               /* 200 ms into 'init OK'; restarted, it would be at 0 */
    AT(2600, 8000);
    AT(2690, 9800);
    AT(2700, 1666);                               /* 'init OK' over at 500 ms; restarted, it would be at 6000 */
}

/* The link is read only in the window, from 2000 to 8180 ms excluded, and not after its first sighting: a link lost
 * after 2 s, or still absent after 8180 ms, has no pattern, and an absence before 2 s decides nothing. link_reads
 * holds that nothing keeps reading it once it is settled (components/led/led.c, `nolink_playing`). */
static void t_nolink_once(void)
{
    printf("a link at 2 s then lost: no pattern, the link read once\n");
    start(SESSION_READY);
    to(1990);
    CHECK(link_reads == 0, "before the window: not read (%u)", link_reads);
    to(2000);
    link_present = false;
    to(9000);
    AT(2000, 3666);
    AT(2010, 3680);
    AT(4060, 3587);
    AT(6120, 1160);
    CHECK(link_reads == 1, "the link read once, at 2000 ms (%u)", link_reads);

    printf("what the link does before 2 s decides nothing\n");
    start(SESSION_READY);
    to(1990);
    link_present = false;
    to(2000);
    AT(2000, 10000);
    start_no_link(SESSION_READY);
    to(1990);
    link_present = true;
    to(2100);
    AT(2000, 3666);
    AT(2080, 3773);

    printf("still no link after 8180 ms: no pattern, the link no longer read, even if it arrives\n");
    start_no_link(SESSION_OFF);
    to(9000);
    CHECK(link_reads == 618, "read at each of the 618 evaluations from 2000 to 8170 ms (%u)", link_reads);
    link_present = true;
    to(20000);
    AT(8170, 0);
    AT(8180, 900);
    AT(8500, 2500);
    AT(10000, 0);
    AT(18500, 2500);
    AT(19000, 5000);
    for (uint64_t t = 8180; t <= 20000; t += TICK) CHECK(at(t) <= 5000, "at %u ms: a flash after the window", (unsigned)t);
    CHECK(link_reads == 618, "not read after the window (%u)", link_reads);
}

/* During its window the warning masks the one-shots, the activity, the backgrounds and FAULT, and all of them run on
 * underneath: after the window, each comes back with the phase it would have had (components/led/led.c, `intensity`). */
static void t_nolink_priority(void)
{
    printf("a lens from power-up: 'lens seen' and the init masked, the init at its phase after the window\n");
    start_no_link(SESSION_OFF);
    to(1790);
    S.session_state = SESSION_POWERING;
    to(3000);
    S.session_state = SESSION_HOMING;
    to(9000);
    AT(1800, 10000);
    AT(1990, 10000);
    AT(2000, 10000);
    AT(2080, 0);                                  /* 'lens seen', running until 2200, would be lit */
    AT(2800, 0);                                  /* the init since 1800 would be at 3000 */
    AT(3800, 0);                                  /* the same */
    AT(8170, 0);
    AT(8180, 0);                                  /* the init at its phase, 380 ms into a second */
    AT(8800, 3000);
    AT(8890, 3000);
    AT(8900, 0);

    printf("READY entered in the window: 'init OK' masked, the breathing from its entry, a one-shot cut then resumed\n");
    start_no_link(SESSION_HOMING);
    to(6990);
    S.session_state = SESSION_READY;
    S.aperture_current = 0x1100;
    to(8140);
    S.aperture_current = 0x1200;
    to(8400);
    AT(7250, 0);                                  /* 'init OK' would be at 5000 */
    AT(7900, 0);                                  /* the breathing since 7000 would be at 2200 */
    AT(8170, 0);                                  /* the aperture flash, from 8150, would be lit */
    AT(8180, 10000);
    AT(8220, 10000);
    AT(8230, 2640);                               /* the breathing, 1230 ms from its entry */

    printf("the focus activity masked, and at its phase after the window\n");
    start_no_link(SESSION_READY);
    measure(20000);
    steps(2600, 3000, 250);
    steps(7900, 8300, 250);
    to(8700);
    AT(2640, 0);                                  /* IN from 2600 would be lit */
    AT(2800, 0);                                  /* the same */
    AT(8100, 0);                                  /* IN from 7900, 200 ms: lit */
    AT(8180, 0);                                  /* 280 % 200 = 80 ms: off */
    AT(8200, 0);
    AT(8300, 10000);
    AT(8350, 10000);
    AT(8360, 0);
    AT(8600, 4466);                               /* the last step at 8300, held until 8590: the breathing */

    printf("RESTORING entered in the window: the flicker at its phase from 7000 after the window\n");
    start_no_link(SESSION_HOMING);
    to(6990);
    S.session_state = SESSION_RESTORING;
    to(8300);
    AT(7010, 0);                                  /* the flicker, 10 ms into its period, would be lit */
    AT(8180, 0);                                  /* 1180 % 100 = 80 ms: off; restarted at 8180, lit */
    AT(8200, 10000);
    AT(8230, 10000);                              /* 1230 % 100 = 30 ms: lit; restarted at 8180, 50 ms: off */
    AT(8240, 0);

    printf("RECOVERING entered in the window: the double flash at its phase from 7000 after the window\n");
    start_no_link(SESSION_READY);
    to(6990);
    S.session_state = SESSION_RECOVERING;
    to(9400);
    AT(7010, 0);                                  /* the first flash from 7000 would be lit */
    AT(8180, 0);                                  /* 1180 ms: off until 2000; restarted at 8180, lit */
    AT(8990, 0);
    AT(9000, 10000);                              /* 2000 % 2000 = 0; restarted at 8180, 820 ms: off */
    AT(9090, 10000);
    AT(9100, 0);
    AT(9200, 10000);
    AT(9300, 0);

    printf("a FAULT entered in the window: masked, then its count at its phase\n");
    start_no_link(SESSION_READY);
    to(2990);
    S.session_state = SESSION_FAULT;
    S.last_error = E_LOST;
    to(9000);
    AT(3000, 0);                                  /* the FAULT flash from 3000 would be lit */
    AT(3290, 0);
    AT(4060, 10000);                              /* the warning flash, the FAULT pause */
    AT(8170, 0);
    AT(8180, 0);                                  /* 5180 % 2600 = 2580 ms: its pause */
    AT(8190, 0);
    AT(8200, 10000);
    AT(8490, 10000);
    AT(8500, 0);

    printf("a FAULT entered before the window: masked as well, and at its phase\n");
    start_no_link(SESSION_READY);
    to(1490);
    S.session_state = SESSION_FAULT;
    S.last_error = E_HOME_FAILED;
    to(9500);
    AT(2000, 10000);
    AT(2800, 0);                                  /* 1300 % 600 = 100 ms: the FAULT would be lit */
    AT(9100, 10000);                              /* 7600 % 3800 = 0 */
    AT(9390, 10000);
    AT(9400, 0);

    printf("each background masked, at an instant where it is lit and the warning dark\n");
    static const struct { uint8_t state; uint16_t t; } LIT[] = {
        {SESSION_OFF, 8100},       /* the sign of life, 100 ms into its rise: 500 */
        {SESSION_POWERING, 3000},  /* the init: 3000 */
        {SESSION_RESTORING, 3000}, /* the flicker: 10000 */
        {SESSION_READY, 3000},     /* the breathing: 5000 */
        {SESSION_RECOVERING, 4000},/* the double flash: 10000 */
        {SESSION_FAULT, 3800},     /* 3 flashes, last_error unset: 10000 */
    };
    for (size_t i = 0; i < sizeof LIT / sizeof LIT[0]; i++) {
        start_no_link(LIT[i].state);
        to(LIT[i].t);
        AT(LIT[i].t, 0);
    }
}

/* The warning goes through the ceiling, as every pattern does (7_Docs/PROTOCOL.md § 2, line `k`). */
static void t_nolink_ceiling(void)
{
    printf("the warning at a 25 %% ceiling\n");
    start_no_link(SESSION_READY);
    CHECK(bsk_led_ceiling_set(25), "25: taken");
    to(2100);
    AT(2000, 2500);
    AT(2070, 2500);
    AT(2080, 0);
}

int main(void)
{
    t_on_life();
    t_breath();
    t_focus();
    t_focus_restoring();
    t_focus_init();
    t_first_values();
    t_marks();
    t_boot_end();
    t_recovering();
    t_fault();
    t_punctual();
    t_ceiling();
    t_nolink_pattern();
    t_nolink_link_present();
    t_nolink_link_arrives();
    t_nolink_once();
    t_nolink_priority();
    t_nolink_ceiling();
    printf("LED: %d checks, %d failure(s)\n", checks, fails);
    return fails ? 1 : 0;
}
