/* Tests of the journal (components/journal/journal.c) alone, on a test clock, against 7_Docs/PROTOCOL.md § 3
 * (the `*` lines, LOG ON / ALL / OFF, CAPTURE). Run by 4_Firmware/run.sh (CI job `firmware`); each check is held by a
 * mutant of sim/test/mutations.txt.
 *
 * Covered: off at start, LOG ON / ALL / OFF, the shape of the lines, the periodic ones silenced under LOG ON,
 * the 64-byte pieces, the cap of 30 lines/s and `* rxflood`, the transitions outside it under their own count, the
 * 8 KB ring, LOG OFF, `dropped`, the difference form of LOG ALL and `* lost <n>`; the recording (CAPTURE): its lines,
 * those of LOG ALL without a cap, its own references, the stop when full. Against real frames (a goto of the fake
 * 135): sim/test/test_host135.c; the recording of a fake 135 scenario: sim/test/test_session135.c.
 *
 * The expected bytes of a frame are written by hand, from the codec rule (bsk_phy.h: F0, length on two
 * bytes, class, sequence, message, sum of bytes 1 to length − 4, 55): they are not recomputed by the code
 * under test. */
#define _POSIX_C_SOURCE 200809L   /* setitimer, the duration guard */

#include <stdio.h>
#include <string.h>

#include "bsk_contract.h"
#include "bsk_journal.h"
#include "jdecode.h"

#define MS 1000u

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

static uint64_t clk;
static uint64_t clock_us(void) { return clk; }

/* An error with no rejected byte, as PHY returns it (E_BUS of a lost edge, empty stream): len 0. */
static const bsk_phy_raw_t NONE;

/* The lines out of the ring since the last call, one per entry. */
static char out[400][400];
static uint32_t out_gen[400];
static size_t n_out;

static size_t drain(void)
{
    char b[sizeof out[0]];
    uint32_t g;
    size_t n;
    n_out = 0;
    while ((n = bsk_journal_take(b, sizeof b - 1, &g)) > 0) {
        b[n] = 0;
        if (n_out < sizeof out / sizeof out[0]) {
            memcpy(out[n_out], b, n + 1);
            out_gen[n_out] = g;
        }
        n_out++;
    }
    return n_out;
}

static bsk_frame_t fr(uint8_t cls, uint8_t seq, const uint8_t *msg, uint16_t len)
{
    bsk_frame_t f = {.cls = cls, .seq = seq, .len = len};
    memcpy(f.msg, msg, len);
    return f;
}

static const uint8_t M07[] = {0x07, 0x00};

/* The journal off, fresh window, empty ring. */
static void fresh(void)
{
    bsk_journal_set(false, false);
    clk += 10000 * MS;
    drain();
}

/* The journal is off at start and the board never speaks first (7_Docs/PROTOCOL.md § 1, rule 3; § 3, `*` lines only
 * after LOG ON): off, every entry point writes nothing to the ring and counts nothing in `dropped`
 * (include/bsk_journal.h: no effect while disabled). */
static void t_off_by_default(void)
{
    bsk_frame_t f = fr(2, 0, M07, sizeof M07);
    printf("off at start: no frame, no transition, no error\n");
    CHECK(!bsk_journal_on() && !bsk_journal_all(), "off");
    bsk_journal_rx(&f, clk);
    bsk_journal_tx(&f);
    bsk_journal_session(SESSION_READY, E_OK);
    bsk_journal_motion(MOTION_MOVING);
    bsk_journal_error(E_FRAMING, &NONE, clk);
    bsk_journal_lens(62, 0x03);
    bsk_journal_ring(true);
    bsk_journal_gesture(5, 2, 5, 0);
    bsk_journal_body08(0x02, true);
    bsk_journal_btn(BSK_BTN_SHORT, BSK_BTN_OK, NULL);
    bsk_journal_mark(BSK_MARK_CLEAR, "01030800bf087", NULL);
    bsk_journal_restore(&(bsk_mark_t){20000, BSK_APPROACH_UNKNOWN}, false, 200, 20200);
    bsk_journal_restore_skip("nomark", false, NULL);
    bsk_journal_restore_end("arrived");
    bsk_journal_xdetect(false, clk);
    bsk_journal_xdetect_bounce(clk);
    bsk_journal_refused(&f);
    CHECK(drain() == 0 && bsk_journal_dropped() == 0, "nothing in the ring buffer, nothing lost (%zu)", n_out);
}

/* The form of each `*` line under LOG ON, byte for byte, as 7_Docs/PROTOCOL.md § 3 writes it, since the bench page
 * and the trace decoders parse these tokens: `* rx`, its errors and `* xdetect` carry the instant of their event, the
 * other lines the clock at the call; the frame hex follows the codec rule of include/bsk_phy.h. */
static void t_lines(void)
{
    bsk_frame_t f = fr(2, 0, M07, sizeof M07);
    printf("LOG ON: the shape of each line\n");
    fresh();
    bsk_journal_set(true, false);
    CHECK(bsk_journal_on() && !bsk_journal_all(), "LOG ON: on, without the periodic ones");
    clk = 123456789;   /* 123456 ms */
    bsk_journal_rx(&f, 7654321);
    bsk_journal_tx(&f);
    bsk_journal_error(E_FRAMING, &NONE, 7655000);
    bsk_journal_error(E_BUS, &NONE, 7655000);
    bsk_journal_session(SESSION_READY, E_LOST);
    bsk_journal_session(SESSION_FAULT, E_LOST);
    bsk_journal_session(SESSION_FAULT, E_HOME_FAILED);
    bsk_journal_motion(MOTION_SETTLING);
    bsk_journal_lens(62, 0x03);
    bsk_journal_lens(66, 0x30);
    bsk_journal_ring(true);
    drain();
    CHECK(n_out == 11, "eleven lines (%zu)", n_out);
    CHECK(!strcmp(out[0], "* rx 7654 F0 0A 00 02 00 07 00 13 00 55"), "rx, the instant of the frame: '%s'", out[0]);
    CHECK(!strcmp(out[1], "* tx 123456 F0 0A 00 02 00 07 00 13 00 55"), "tx, the clock: '%s'", out[1]);
    CHECK(!strcmp(out[2], "* rx 7655 err=framing"), "'%s'", out[2]);
    CHECK(!strcmp(out[3], "* rx 7655 err=bus"), "'%s'", out[3]);
    CHECK(!strcmp(out[4], "* session 123456 ready"), "'%s'", out[4]);
    CHECK(!strcmp(out[5], "* session 123456 fault lost"), "FAULT carries the last_error token: '%s'", out[5]);
    CHECK(!strcmp(out[6], "* session 123456 fault home_failed"), "'%s'", out[6]);
    CHECK(!strcmp(out[7], "* motion 123456 settling"), "'%s'", out[7]);
    CHECK(!strcmp(out[8], "* lens 123456 0x05[62]=03"), "the offset and its raw value: '%s'", out[8]);
    CHECK(!strcmp(out[9], "* lens 123456 0x05[66]=30"), "'%s'", out[9]);
    CHECK(!strcmp(out[10], "* ring 123456 mode=aperture source=0x05"), "the role, decided by the switch: '%s'", out[10]);

    bsk_journal_gesture(5, 2, 5, 0);
    bsk_journal_gesture(-3, 1, 1, 0);                                     /* one 0x05 at FD */
    bsk_journal_gesture(2, 0, 2, 0);
    bsk_journal_gesture(120, 6, 120, 54);                                 /* 54 thirds lost to the cap */
    drain();
    CHECK(n_out == 4, "four lines (%zu)", n_out);
    CHECK(!strcmp(out[0], "* ring 123456 gesture pulses=5 thirds=2 frames=5 capped=0"),
          "the end of a gesture: '%s'", out[0]);
    CHECK(!strcmp(out[1], "* ring 123456 gesture pulses=-3 thirds=1 frames=1 capped=0"),
          "towards open, signed; a single non-zero 0x05: '%s'", out[1]);
    CHECK(!strcmp(out[2], "* ring 123456 gesture pulses=2 thirds=0 frames=2 capped=0"), "no thirds applied: '%s'",
          out[2]);
    CHECK(!strcmp(out[3], "* ring 123456 gesture pulses=120 thirds=6 frames=120 capped=54"),
          "the thirds lost by the cap: '%s'", out[3]);

    bsk_journal_body08(0x02, true);
    bsk_journal_body08(0x00, false);
    drain();
    CHECK(n_out == 2, "two lines (%zu)", n_out);
    CHECK(!strcmp(out[0], "* std 123456 step=08 body_flags=02 samyang=yes"), "the 0x08 of a Samyang: '%s'",
          out[0]);
    CHECK(!strcmp(out[1], "* std 123456 step=08 body_flags=00 samyang=no"), "... of another lens: '%s'", out[1]);

    bsk_journal_btn(BSK_BTN_SHORT, BSK_BTN_OK, NULL);
    bsk_journal_btn(BSK_BTN_LONG, BSK_BTN_ER, "limit");
    bsk_journal_btn(BSK_BTN_HELD, BSK_BTN_IGNORE, NULL);
    bsk_journal_btn(BSK_BTN_LONG, BSK_BTN_IGNORE, "homing");
    bsk_journal_mark(BSK_MARK_SET, "01030800bf087", &(bsk_mark_t){16340, BSK_APPROACH_DECREASING});
    bsk_journal_mark(BSK_MARK_SET, "0107258005018", &(bsk_mark_t){17000, BSK_APPROACH_INCREASING});
    bsk_journal_mark(BSK_MARK_SET, "0107258005018", &(bsk_mark_t){0, BSK_APPROACH_UNKNOWN});
    bsk_journal_mark(BSK_MARK_CLEAR, "01030800bf087", NULL);
    bsk_journal_mark(BSK_MARK_STORE_ER, "01030800bf087", NULL);
    bsk_journal_mark(BSK_MARK_LOAD_ER, "01030800bf087", NULL);
    drain();
    CHECK(n_out == 10, "ten lines (%zu)", n_out);
    CHECK(!strcmp(out[0], "* btn 123456 press=short result=ok"), "the button: '%s'", out[0]);
    CHECK(!strcmp(out[1], "* btn 123456 press=long result=er why=limit"), "'%s'", out[1]);
    CHECK(!strcmp(out[2], "* btn 123456 press=held result=ignore"), "'%s'", out[2]);
    CHECK(!strcmp(out[3], "* btn 123456 press=long result=ignore why=homing"), "'%s'", out[3]);
    CHECK(!strcmp(out[4], "* mark 123456 set key=01030800bf087 pos=16340 dir=dec"), "the mark: '%s'", out[4]);
    CHECK(!strcmp(out[5], "* mark 123456 set key=0107258005018 pos=17000 dir=inc"), "'%s'", out[5]);
    CHECK(!strcmp(out[6], "* mark 123456 set key=0107258005018 pos=0 dir=unknown"), "'%s'", out[6]);
    CHECK(!strcmp(out[7], "* mark 123456 clear key=01030800bf087"), "'%s'", out[7]);
    CHECK(!strcmp(out[8], "* mark 123456 store=er key=01030800bf087"), "'%s'", out[8]);
    CHECK(!strcmp(out[9], "* mark 123456 load=er key=01030800bf087"), "the read in error: '%s'", out[9]);

    bsk_journal_restore(&(bsk_mark_t){20000, BSK_APPROACH_UNKNOWN}, false, 200, 20200);
    bsk_journal_restore(&(bsk_mark_t){14400, BSK_APPROACH_INCREASING}, false, 63, -1);
    bsk_journal_restore(&(bsk_mark_t){14400, BSK_APPROACH_DECREASING}, false, 1, 14401);
    bsk_journal_restore_skip("timeout", false, NULL);
    bsk_journal_restore_skip("limit", false, &(bsk_mark_t){13000, BSK_APPROACH_INCREASING});
    bsk_journal_restore_end("stall");
    bsk_journal_restore(&(bsk_mark_t){21000, BSK_APPROACH_DECREASING}, true, 200, -1);
    bsk_journal_restore(&(bsk_mark_t){21000, BSK_APPROACH_INCREASING}, true, 200, 20800);
    bsk_journal_restore_skip("limit", true, &(bsk_mark_t){31000, BSK_APPROACH_UNKNOWN});
    drain();
    CHECK(n_out == 9, "nine lines (%zu)", n_out);
    CHECK(!strcmp(out[0], "* restore 123456 mark=20000 dir=unknown x=200 path=overshoot via=20200"),
          "the entry into RESTORING, with overshoot: '%s'", out[0]);
    CHECK(!strcmp(out[1], "* restore 123456 mark=14400 dir=inc x=63 path=direct"), "... direct: '%s'", out[1]);
    CHECK(!strcmp(out[2], "* restore 123456 mark=14400 dir=dec x=1 path=overshoot via=14401"), "'%s'", out[2]);
    CHECK(!strcmp(out[3], "* restore 123456 skip=timeout"), "without RESTORING: '%s'", out[3]);
    CHECK(!strcmp(out[4], "* restore 123456 skip=limit mark=13000"), "... the mark outside the bounds: '%s'", out[4]);
    CHECK(!strcmp(out[5], "* restore 123456 end=stall"), "the exit: '%s'", out[5]);
    CHECK(!strcmp(out[6], "* restore 123456 pos=21000 dir=dec x=200 path=direct"), "the resume position: '%s'", out[6]);
    CHECK(!strcmp(out[7], "* restore 123456 pos=21000 dir=inc x=200 path=overshoot via=20800"), "'%s'", out[7]);
    CHECK(!strcmp(out[8], "* restore 123456 skip=limit pos=31000"), "... outside the bounds: '%s'", out[8]);

    bsk_journal_xdetect(false, 7655999);
    bsk_journal_xdetect(true, 7956000);
    bsk_journal_xdetect_bounce(8001999);
    drain();
    CHECK(n_out == 3, "three lines (%zu)", n_out);
    CHECK(!strcmp(out[2], "* xdetect 8001 bounce"), "the ignored bounce, at its deadline: '%s'", out[2]);
    CHECK(!strcmp(out[0], "* xdetect 7655 absent"), "the drop, at the instant of the cut: '%s'", out[0]);
    CHECK(!strcmp(out[1], "* xdetect 7956 present"), "the confirmed insertion: '%s'", out[1]);

    clk = 125000999;                                                      /* another window of the cap */
    bsk_journal_resend(0x07, 2, E_TIMEOUT);
    bsk_journal_resend(0x3F, 3, E_FRAMING);
    bsk_journal_resend(0x1D, 2, E_BUS);
    bsk_journal_giveup(0x1C, E_TIMEOUT);
    drain();
    CHECK(n_out == 4, "four lines (%zu)", n_out);
    CHECK(!strcmp(out[0], "* resend 125000 msg=07 n=2 why=timeout"), "a resend, its deadline: '%s'", out[0]);
    CHECK(!strcmp(out[1], "* resend 125000 msg=3F n=3 why=framing"), "... a reply too short: '%s'", out[1]);
    CHECK(!strcmp(out[2], "* resend 125000 msg=1D n=2 why=bus"), "'%s'", out[2]);
    CHECK(!strcmp(out[3], "* resend 125000 msg=1C giveup why=timeout"), "giving up: '%s'", out[3]);
}

/* `* refused <t> <hex>`: the frame refused by bench_core, as it would have gone out (like `* tx`), at the clock; the
 * same form under LOG ALL (not the difference form: it is not a frame of the wire); under the cap of 30 lines per
 * second. 0C 00 in class 1, number 3D: F0, the length 0A 00, 01, 3D, the message, the sum 0A+01+3D+0C = 54 00, 55. */
static void t_refused(void)
{
    static const uint8_t M0C[] = {0x0C, 0x00};
    bsk_frame_t f = fr(1, 0x3D, M0C, sizeof M0C);
    uint32_t d0;
    printf("* refused: the refused frame, at the clock, under LOG ON and LOG ALL, under the cap\n");
    fresh();
    bsk_journal_set(true, false);
    clk = 123456789;
    bsk_journal_refused(&f);
    drain();
    CHECK(n_out == 1 && !strcmp(out[0], "* refused 123456 F0 0A 00 01 3D 0C 00 54 00 55"), "LOG ON: '%s'", n_out ? out[0] : "");
    bsk_journal_set(true, true);
    bsk_journal_refused(&f);
    bsk_journal_refused(&f);
    drain();
    CHECK(n_out == 2 && !strcmp(out[0], "* refused 123456 F0 0A 00 01 3D 0C 00 54 00 55") && !strcmp(out[1], out[0]),
          "LOG ALL: the same line, whole, twice (%zu: '%s')", n_out, n_out ? out[0] : "");
    fresh();
    bsk_journal_set(true, false);
    d0 = bsk_journal_dropped();
    for (int i = 0; i < 31; i++) bsk_journal_refused(&f);
    drain();
    CHECK(n_out == 30 && bsk_journal_dropped() == d0 + 1, "31 refusals in the second: 30 lines, one lost and counted (%zu)",
          n_out);
    bsk_journal_set(false, false);
}

/* `* xdetect absent|present` outside the cap of 30 lines per second and not counted in its window, `* xdetect bounce`
 * under it (7_Docs/PROTOCOL.md § 3, the presence contact): a second full of lines never hides a lens removal or
 * insertion. */
static void t_xdetect_cap(void)
{
    uint32_t d0;
    printf("* xdetect: outside the cap of 30 lines per second, not counted in its window\n");
    fresh();
    bsk_journal_set(true, false);
    d0 = bsk_journal_dropped();
    bsk_journal_xdetect(true, clk);
    for (int i = 0; i < 31; i++) bsk_journal_lens(62, 0x03);
    bsk_journal_xdetect(false, clk);
    drain();
    CHECK(n_out == 32 && !strncmp(out[0], "* xdetect ", 10) && !strncmp(out[31], "* xdetect ", 10),
          "a presence, 30 lines of the cap, an absence beyond: 32 lines (%zu)", n_out);
    CHECK(bsk_journal_dropped() == d0 + 1, "only the 31st line of the cap is lost, counted");
    bsk_journal_xdetect_bounce(clk);                                     /* the window is full */
    drain();
    CHECK(n_out == 0 && bsk_journal_dropped() == d0 + 2, "* xdetect bounce, under the cap: lost, counted");
}

/* `* ring <t> gesture` outside the cap, and not counted in its window. */
static void t_gesture_cap(void)
{
    uint32_t d0;
    printf("* ring … gesture: outside the cap of 30 lines per second, not counted in its window\n");
    fresh();
    bsk_journal_set(true, false);
    d0 = bsk_journal_dropped();
    bsk_journal_lens(62, 0x03);                                          /* the window opened */
    bsk_journal_gesture(4, 2, 4, 0);
    for (int i = 0; i < 30; i++) bsk_journal_lens(62, 0x03);
    bsk_journal_gesture(-1, 0, 1, 0);
    drain();
    CHECK(n_out == 32 && strstr(out[1], " gesture pulses=4 thirds=2 frames=4") &&
              strstr(out[31], " gesture pulses=-1 thirds=0 frames=1"),
          "a line, a gesture, 30 more lines, a gesture beyond the cap: 32 lines (%zu)", n_out);
    CHECK(bsk_journal_dropped() == d0 + 1, "only the 31st line of the cap is lost, counted");
}

/* `* std <t> step=08` outside the cap, and not counted in its window. */
static void t_body08_cap(void)
{
    uint32_t d0;
    printf("* std … step=08: outside the cap of 30 lines per second, not counted in its window\n");
    fresh();
    bsk_journal_set(true, false);
    d0 = bsk_journal_dropped();
    bsk_journal_lens(62, 0x03);                                           /* the window opened */
    bsk_journal_body08(0x02, true);
    for (int i = 0; i < 30; i++) bsk_journal_lens(62, 0x03);
    bsk_journal_body08(0x00, false);
    drain();
    CHECK(n_out == 32 && strstr(out[1], " step=08 body_flags=02 samyang=yes") && strstr(out[31], " step=08 body_flags=00 samyang=no"),
          "a line, a 0x08, 30 more lines, a 0x08 beyond the cap: 32 lines (%zu)", n_out);
    CHECK(bsk_journal_dropped() == d0 + 1, "only the 31st line of the cap is lost, counted");
}

/* `* session`, `* motion` and `* restore` outside the cap, taking no room in its window, under their own count of 30
 * per second (PROTOCOL.md § 3): a second full of frames does not mute a transition, and only host commands in a loop
 * reach their own count. The filler lines, `* lens`, are under the cap. */
static void t_transition_cap(void)
{
    static const bsk_mark_t mk = {20000, BSK_APPROACH_UNKNOWN};
    uint32_t d0;
    size_t k;
    printf("transitions: outside the cap of 30 lines per second, 30 per second of their own; beyond, lost and counted\n");
    fresh();
    bsk_journal_set(true, false);
    d0 = bsk_journal_dropped();
    bsk_journal_session(SESSION_POWERING, E_OK);                          /* the window opened by a transition */
    for (int i = 0; i < 30; i++) bsk_journal_lens(62, 0x03);
    bsk_journal_lens(62, 0x03);                                           /* the 31st of the cap */
    bsk_journal_session(SESSION_RESTORING, E_OK);
    bsk_journal_session(SESSION_FAULT, E_LOST);
    bsk_journal_motion(MOTION_COMMANDED);
    bsk_journal_restore(&mk, false, 200, -1);
    bsk_journal_restore(&mk, false, 200, 20200);
    bsk_journal_restore_skip("limit", false, &mk);
    bsk_journal_restore_skip("nomark", false, NULL);
    bsk_journal_restore_end("arrived");
    drain();
    CHECK(n_out == 39 && !strncmp(out[0], "* session ", 10) && !strncmp(out[30], "* lens ", 7) &&
              bsk_journal_dropped() == d0 + 1,
          "a transition, 30 lines of the cap, all, the 31st lost: the transition took no room there (%zu, %lu)", n_out,
          (unsigned long)(bsk_journal_dropped() - d0));
    for (k = 31; k < n_out && k < 39; k++)
        CHECK(!strncmp(out[k], "* session ", 10) || !strncmp(out[k], "* motion ", 9) || !strncmp(out[k], "* restore ", 10),
              "at the cap, each transition comes out: '%s'", out[k]);

    for (int i = 0; i < 21; i++) bsk_journal_motion(MOTION_MOVING);       /* 9 and 21: the window's 30 */
    bsk_journal_motion(MOTION_ARRIVED);
    bsk_journal_session(SESSION_READY, E_OK);
    drain();
    CHECK(n_out == 21 && bsk_journal_dropped() == d0 + 3, "the 31st and the 32nd transition of the second: lost, counted (%zu, %lu)",
          n_out, (unsigned long)(bsk_journal_dropped() - d0));
    clk += 1000 * MS;
    bsk_journal_session(SESSION_READY, E_OK);
    drain();
    CHECK(n_out == 1 && !strncmp(out[0], "* session ", 10) && bsk_journal_dropped() == d0 + 3,
          "the next second: their count starts again (%zu)", n_out);
    bsk_journal_set(false, false);
}

/* LOG ON leaves out the periodic loop frames (0x02, 0x05, 0x06 received; 0x03, 0x04 sent), without counting them as
 * lost, but keeps the ones that carry an event: a 0x06 followed by an acknowledgement, a 0x04 carrying a 0x1D target;
 * LOG ALL writes them all (7_Docs/PROTOCOL.md § 3, LOG ON|ALL|OFF; include/bsk_journal.h, bsk_journal_rx). */
static void t_periodic(void)
{
    static const uint8_t m05[29] = {0x05};
    static const uint8_t m06[40] = {0x06}, m06ack[42] = {0x06, [40] = 0x1D, [41] = 0x00};
    static const uint8_t m02[8] = {0x02};
    static const uint8_t m03[21] = {0x03}, m04[14] = {0x04}, m041d[19] = {0x04, [14] = 0x1D}, m1c[1] = {0x1C};
    bsk_frame_t rx05 = fr(1, 0, m05, sizeof m05), rx06 = fr(1, 0, m06, sizeof m06), rx06a = fr(1, 0, m06ack, sizeof m06ack);
    bsk_frame_t rx02 = fr(1, 0, m02, sizeof m02), tx03 = fr(1, 0, m03, sizeof m03), tx04 = fr(1, 0, m04, sizeof m04);
    bsk_frame_t tx041d = fr(1, 0, m041d, sizeof m041d), tx1c = fr(1, 0, m1c, sizeof m1c);
    printf("LOG ON mutes the periodic ones; an acked 0x06, a 0x04 with 0x1D and the 0x1C come out; LOG ALL: everything\n");
    fresh();
    bsk_journal_set(true, false);
    bsk_journal_rx(&rx05, clk);
    bsk_journal_rx(&rx06, clk);
    bsk_journal_rx(&rx02, clk);
    bsk_journal_tx(&tx03);
    bsk_journal_tx(&tx04);
    CHECK(drain() == 0 && bsk_journal_dropped() == 0, "0x05, 0x06, 0x02 received, 0x03, 0x04 sent: muted, without loss (%zu)", n_out);
    bsk_journal_rx(&rx06a, clk);
    bsk_journal_tx(&tx041d);
    bsk_journal_tx(&tx1c);
    drain();
    CHECK(n_out == 3 && !strncmp(out[0], "* rx ", 5) && !strncmp(out[1], "* tx ", 5) && !strncmp(out[2], "* tx ", 5),
          "0x06 followed by an ack, 0x04 + 0x1D, 0x1C: out (%zu)", n_out);
    bsk_journal_set(true, true);
    CHECK(bsk_journal_all(), "LOG ALL");
    bsk_journal_rx(&rx05, clk);
    bsk_journal_rx(&rx06, clk);
    bsk_journal_rx(&rx02, clk);
    bsk_journal_tx(&tx03);
    bsk_journal_tx(&tx04);
    CHECK(drain() == 5, "LOG ALL: the five periodic ones come out (%zu)", n_out);
}

/* A frame longer than 64 bytes is written in pieces `+<off>/<len>#<id>` of 64 bytes, the same id, the frame number,
 * on every piece (7_Docs/PROTOCOL.md § 3, `*` lines), so a reader can join them; the header bytes follow the codec
 * rule of include/bsk_phy.h. */
static void t_chunks(void)
{
    uint8_t m[100];
    bsk_frame_t f;
    const char *h0, *h1;
    size_t l0, l1;
    printf("frame of more than 64 bytes: chunks +<off>/<len>#<id>, the same id\n");
    fresh();
    bsk_journal_set(true, false);
    for (size_t i = 0; i < sizeof m; i++) m[i] = (uint8_t)(0x10 + i);
    m[0] = 0x08;
    f = fr(2, 5, m, sizeof m);   /* 108 bytes: 64, then 44 */
    bsk_journal_rx(&f, 2000 * MS);
    drain();
    CHECK(n_out == 2, "two pieces (%zu)", n_out);
    if (n_out != 2) return;
    CHECK(!strncmp(out[0], "* rx 2000 +0/108#", 17) && !strncmp(out[1], "* rx 2000 +64/108#", 18), "'%.24s' '%.24s'", out[0],
          out[1]);
    h0 = strchr(out[0], '#');
    h1 = strchr(out[1], '#');
    l0 = h0 ? strcspn(h0, " ") : 0;
    l1 = h1 ? strcspn(h1, " ") : 0;
    CHECK(h0 && h1 && l0 > 1 && l0 == l1 && !strncmp(h0, h1, l0), "the same #id");
    CHECK(h0 && !strncmp(h0 + l0, " F0 6C 00 02 05 08 11 12", 24), "the first: header F0 6C 00 02 05 (108 bytes), then the message");
    CHECK(h0 && strlen(out[0]) == (size_t)(h0 - out[0]) + l0 + 64 * 3, "64 bytes in the first");
    CHECK(h1 && strlen(out[1]) == (size_t)(h1 - out[1]) + l1 + 44 * 3 && !strcmp(out[1] + strlen(out[1]) - 3, " 55"),
          "44 in the second, which ends with 55");
}

/* At most 30 lines per one-second window, sent and received alike (7_Docs/PROTOCOL.md § 3, LOG): beyond, each line
 * is lost and counted in `dropped`; the received frames and errors muted in a window are reported once, `* rxflood
 * <n>`, at the head of the next, where that line takes a place; a frame in pieces is admitted or lost whole (`admit`
 * in components/journal/journal.c). */
static void t_rate(void)
{
    bsk_frame_t f = fr(2, 0, M07, sizeof M07);
    uint8_t m[100] = {0x08};
    bsk_frame_t big = fr(2, 0, m, sizeof m);
    uint64_t base = (uint64_t)50000000 * MS;   /* 50 000 000 ms */
    uint32_t d0, d1;
    printf("30 lines per second at most: the rest counted in dropped, then `* rxflood <n>`\n");
    fresh();
    bsk_journal_set(true, false);
    d0 = bsk_journal_dropped();
    for (int i = 0; i < 40; i++) bsk_journal_rx(&f, base + (uint64_t)i * 10 * MS);
    CHECK(drain() == 30 && bsk_journal_dropped() - d0 == 10, "40 frames in 400 ms: 30 lines, 10 lost (%zu, %lu)", n_out,
          (unsigned long)(bsk_journal_dropped() - d0));
    bsk_journal_rx(&f, base + 999 * MS);
    CHECK(drain() == 0 && bsk_journal_dropped() - d0 == 11, "at 999 ms, still within the second: lost");
    clk = base;
    bsk_journal_tx(&f);
    CHECK(drain() == 0 && bsk_journal_dropped() - d0 == 12, "a sent line too: the cap applies to all");
    bsk_journal_rx(&f, base + 1000 * MS);
    drain();
    CHECK(n_out == 2 && !strcmp(out[0], "* rxflood 11") && !strncmp(out[1], "* rx 50001000 ", 14),
          "the next second: '* rxflood 11' (the muted received frames), then the frame (%zu: '%s')", n_out, out[0]);
    clk = base + 1000 * MS;
    for (int i = 0; i < 28; i++) bsk_journal_lens(62, 0x03);
    CHECK(drain() == 28, "rxflood and the frame count: 28 more lines (%zu)", n_out);
    bsk_journal_lens(62, 0x03);
    CHECK(drain() == 0 && bsk_journal_dropped() - d0 == 13, "the 31st: lost");
    clk = base + 2000 * MS;
    bsk_journal_rx(&big, clk);
    CHECK(drain() == 2, "next window, without a muted received frame: no rxflood, the two chunks (%zu)", n_out);
    for (int i = 0; i < 27; i++) bsk_journal_lens(62, 0x03);
    CHECK(drain() == 27, "27 more lines: 29");
    d1 = bsk_journal_dropped();
    bsk_journal_rx(&big, clk);
    CHECK(drain() == 0 && bsk_journal_dropped() - d1 == 2, "at 29 lines, a two-chunk frame: lost whole, two counted (%lu)",
          (unsigned long)(bsk_journal_dropped() - d1));
    bsk_journal_tx(&f);
    CHECK(drain() == 1, "a single line still fits: the 30th");
    bsk_journal_error(E_FRAMING, &NONE, clk);
    CHECK(drain() == 0 && bsk_journal_dropped() - d1 == 3, "at the cap, a receive error: lost");
    clk = base + 3000 * MS;
    bsk_journal_lens(62, 0x03);
    drain();
    CHECK(n_out == 2 && !strcmp(out[0], "* rxflood 2"), "rxflood counts the muted receptions, one per frame: the frame, the error ('%s')",
          out[0]);
}

/* ─────────────────────────── the rejected bytes ─────────────────────────── */

static bsk_phy_raw_t raw(unsigned n, const uint8_t *b, unsigned len)
{
    bsk_phy_raw_t r = {.n = (uint16_t)n, .len = (uint16_t)len};
    memcpy(r.b, b, len);
    return r;
}

/* "<pre>" followed by the bytes b[from..from+k) in hex, "XX" separated by a space. */
static bool hex_line(const char *l, const char *pre, const uint8_t *b, size_t from, size_t k)
{
    char want[400];
    int w = snprintf(want, sizeof want, "%s", pre);
    for (size_t i = 0; i < k; i++) w += snprintf(want + w, sizeof want - (size_t)w, " %02X", b[from + i]);
    return !strcmp(l, want);
}

/* A reception error carries the bytes it discarded (7_Docs/PROTOCOL.md § 3, a reception error): `n` their count, the
 * first 256 in hex, `omitted=<k>` beyond, pieces of 64 with one id beyond 64 bytes, no hex without a byte, nothing
 * under LOG OFF; its pieces pass the cap together, and a muted error counts once in `* rxflood`. */
static void t_rx_bytes(void)
{
    static const uint8_t five[] = {0x01, 0x02, 0x03, 0x04, 0x05}, bus[] = {0xAA, 0xBB, 0xCC, 0xDD, 0xEE};
    uint8_t b[256];
    bsk_phy_raw_t r;
    char pre[80];
    const char *h;
    size_t lid;
    uint32_t d0;
    for (size_t i = 0; i < sizeof b; i++) b[i] = (uint8_t)i;
    printf("a receive error carries its bytes: n, omitted, the hex, in chunks beyond 64\n");
    fresh();
    bsk_journal_set(true, false);
    d0 = bsk_journal_dropped();

    r = raw(5, five, 5);
    bsk_journal_error(E_FRAMING, &r, 7655000);
    r = raw(5, bus, 5);
    bsk_journal_error(E_BUS, &r, 7655000);
    r = raw(0, b, 0);
    bsk_journal_error(E_BUS, &r, 7655000);
    r = raw(64, b, 64);
    bsk_journal_error(E_FRAMING, &r, 7655000);
    drain();
    CHECK(n_out == 4, "four lines (%zu)", n_out);
    CHECK(!strcmp(out[0], "* rx 7655 err=framing n=5 01 02 03 04 05"),
          "LOG ON: 5 bytes discarded, the 5, without at=: '%s'", out[0]);
    CHECK(!strcmp(out[1], "* rx 7655 err=bus n=5 AA BB CC DD EE"), "nothing omitted: no omitted: '%s'", out[1]);
    CHECK(!strcmp(out[2], "* rx 7655 err=bus"), "no byte: the line without bytes: '%s'", out[2]);
    CHECK(hex_line(out[3], "* rx 7655 err=framing n=64", b, 0, 64), "64 bytes: a single line, without chunk: '%.60s'",
          out[3]);

    r = raw(300, b, 256);         /* a 300-byte frame: the first 256 recorded */
    bsk_journal_error(E_FRAMING, &r, 7656000);
    drain();
    CHECK(n_out == 4, "256 bytes: four pieces (%zu)", n_out);
    h = n_out ? strchr(out[0], '#') : NULL;
    lid = h ? strcspn(h, " ") : 0;
    for (size_t k = 0; k < 4 && k < n_out && h; k++) {
        snprintf(pre, sizeof pre, "* rx 7656 err=framing n=300 omitted=44 +%zu/256%.*s", k * 64, (int)lid, h);
        CHECK(hex_line(out[k], pre, b, k * 64, 64), "chunk %zu: '%s', 64 bytes, the same #id: '%.90s'", k, pre, out[k]);
    }

    r = raw(4096, b, 256);        /* 4096 bytes discarded, the longest record of the reception */
    bsk_journal_error(E_FRAMING, &r, 7657000);
    drain();
    CHECK(n_out == 4 && !strncmp(out[0], "* rx 7657 err=framing n=4096 omitted=3840 +0/256#", 49) &&
              !strncmp(out[3], "* rx 7657 err=framing n=4096 omitted=3840 +192/256#", 51),
          "4096 bytes discarded: 4096 bytes, 3840 omitted, four chunks (%zu: '%.60s')", n_out, n_out ? out[0] : "");
    CHECK(bsk_journal_dropped() == d0, "nothing lost");

    bsk_journal_set(false, false);
    r = raw(5, five, 5);
    bsk_journal_error(E_FRAMING, &r, 7658000);
    CHECK(drain() == 0 && bsk_journal_dropped() == d0, "LOG OFF: nothing, nothing counted");

    printf("the bytes rejected under the cap of 30 lines per second: admitted together, counted in dropped and rxflood\n");
    bsk_journal_set(true, false);
    clk = (uint64_t)60000000 * MS;
    for (int i = 0; i < 27; i++) bsk_journal_lens(62, 0x03);
    r = raw(300, b, 256);
    bsk_journal_error(E_FRAMING, &r, clk);
    CHECK(drain() == 27 && bsk_journal_dropped() - d0 == 4, "at 27 lines, four chunks: lost together, four counted (%zu, %lu)",
          n_out, (unsigned long)(bsk_journal_dropped() - d0));
    bsk_journal_lens(62, 0x03);
    bsk_journal_lens(62, 0x03);
    bsk_journal_lens(62, 0x03);
    CHECK(drain() == 3, "the three remaining lines pass");
    clk += 1000 * MS;
    bsk_journal_lens(62, 0x03);
    drain();
    CHECK(n_out == 2 && !strcmp(out[0], "* rxflood 1"), "the next second: '* rxflood 1', the muted error ('%s')", out[0]);
    for (int i = 0; i < 24; i++) bsk_journal_lens(62, 0x03);
    bsk_journal_error(E_FRAMING, &r, clk);
    CHECK(drain() == 28, "at 26 lines, the four chunks fit: 30 (%zu)", n_out);
}

/* The lines go through an 8 KB ring that never makes the session wait for the USB (7_Docs/PROTOCOL.md § 3, LOG):
 * full, a line is lost and counted in `dropped`; drained, it takes lines again; a failed USB write (bsk_journal_lost)
 * counts in `dropped` too. The entry layout is at the head of components/journal/journal.c. */
static void t_ring(void)
{
    bsk_frame_t f = fr(2, 0, M07, sizeof M07);
    uint32_t d0;
    size_t kept;
    printf("8 KB ring buffer: full, the line is lost and counted; nothing blocks\n");
    fresh();
    bsk_journal_set(true, false);
    d0 = bsk_journal_dropped();
    /* 20 s, 30 lines per second, never drained: 600 lines. "* session <ms> powering" with 7 digits is
     * 26 bytes, 32 with the header (2 length bytes, 4 of generation): 255 entries fit in 8191 bytes and
     * leave 31, enough for the line but not for its header. */
    clk = (uint64_t)2000000 * MS;
    for (int s = 0; s < 20; s++) {
        clk += 1000 * MS;
        for (int i = 0; i < 30; i++) bsk_journal_session(SESSION_POWERING, E_OK);
    }
    kept = drain();
    CHECK(kept == 255 && strlen(out[0]) == 26, "the ring buffer keeps what 8 KB hold: 8191 useful bytes, 6 of header per line (%zu)",
          kept);
    CHECK(bsk_journal_dropped() - d0 == 600 - kept, "the rest counted (%lu)", (unsigned long)(bsk_journal_dropped() - d0));
    clk += 1000 * MS;
    bsk_journal_tx(&f);
    CHECK(drain() == 1, "emptied, it resumes");
    bsk_journal_lost();
    CHECK(bsk_journal_dropped() - d0 == 600 - kept + 1, "a failed write is counted too");
}

/* Under LOG ON, a frame in pieces that the ring takes only in part is reported, `* lost <n>` (its
 * lost pieces), before the next piece or line that fits; lost whole, nothing is reported (like a single line, t_ring);
 * each lost piece counted in dropped. The ring filled by hand with "* session <ms> recovering" lines (ms with 8
 * digits: 29 bytes, 35 with the 6-byte header), 30 per second: 8191 − 35 k bytes remain. The frame: a 0x08 with
 * 72 bytes of message, 80 bytes, two pieces, of 64 bytes ("* rx <ms> +0/80#<id>" and 192 bytes, 218 with the header
 * and the digits of <id>) and of 16 ("* rx <ms> +64/80#<id>" and 48 bytes, 75 plus those digits):
 *   - k = 227, 246 bytes free: the first fits, about 25 remain, the second is lost; `* lost 1` before the next
 *     line;
 *   - k = 229, 176 bytes free: the first is lost, the second fits, `* lost 1` (14 bytes) before it;
 *   - k = 234, 1 byte free: both lost, nothing is reported;
 *   - under LOG ALL, k = 227: a loss reported once, not twice (by put, and by hex_lines).
 * The filling fits in eight one-second windows (lines 0, 30… 210); the frame, in the ninth, at <base> + 8000
 * ms. */
static void fill(uint64_t base_ms, int k)
{
    clk = base_ms * MS;
    for (int i = 0; i < k; i++) {
        if (i && i % 30 == 0) clk += 1000 * MS;
        bsk_journal_session(SESSION_RECOVERING, E_OK);
    }
    clk += 1000 * MS;
}

/* Under LOG ON, `* lost <n>` reports a frame in pieces that the full ring took only in part, once, before the next
 * piece or line that fits; a frame lost whole is only counted (7_Docs/PROTOCOL.md § 3, `* lost`): a reader holding
 * some pieces of a frame knows it is incomplete. The fillings are worked out above fill. */
static void t_on_partial(void)
{
    uint8_t m[72] = {0x08};
    bsk_frame_t f = fr(2, 0, m, sizeof m);
    uint32_t d0;
    printf("LOG ON, the ring buffer full between two chunks of a frame: '* lost <n>', its chunks lost\n");

    fresh();
    bsk_journal_set(true, false);
    d0 = bsk_journal_dropped();
    fill(30001000, 227);
    bsk_journal_rx(&f, clk);
    drain();
    CHECK(n_out == 228 && !strncmp(out[227], "* rx 30009000 +0/80#", 20) && bsk_journal_dropped() - d0 == 1,
          "246 bytes free: the first chunk written, the second lost, counted (%zu, '%.24s', %lu)", n_out,
          n_out == 228 ? out[227] : "", (unsigned long)(bsk_journal_dropped() - d0));
    bsk_journal_session(SESSION_READY, E_OK);
    drain();
    CHECK(n_out == 2 && !strcmp(out[0], "* lost 1") && !strcmp(out[1], "* session 30009000 ready"),
          "'* lost 1' before the next line (%zu: '%s')", n_out, n_out ? out[0] : "");

    fresh();
    bsk_journal_set(true, false);
    d0 = bsk_journal_dropped();
    fill(31001000, 229);
    bsk_journal_rx(&f, clk);
    drain();
    CHECK(n_out == 231 && !strcmp(out[229], "* lost 1") && !strncmp(out[230], "* rx 31009000 +64/80#", 21) &&
              bsk_journal_dropped() - d0 == 1,
          "176 bytes free: the first lost, counted, '* lost 1' before the second (%zu, '%s')", n_out,
          n_out == 231 ? out[229] : "");
    bsk_journal_session(SESSION_READY, E_OK);
    drain();
    CHECK(n_out == 1 && !strcmp(out[0], "* session 31009000 ready"), "said once ('%s')", n_out ? out[0] : "");

    fresh();
    bsk_journal_set(true, false);
    d0 = bsk_journal_dropped();
    fill(32001000, 234);
    bsk_journal_rx(&f, clk);
    drain();
    CHECK(n_out == 234 && bsk_journal_dropped() - d0 == 2, "1 byte free: both lost, counted (%zu, %lu)", n_out,
          (unsigned long)(bsk_journal_dropped() - d0));
    bsk_journal_session(SESSION_READY, E_OK);
    drain();
    CHECK(n_out == 1 && !strcmp(out[0], "* session 32009000 ready"), "lost whole: nothing is said ('%s')",
          n_out ? out[0] : "");

    /* LOG ALL: put() already reports each lost piece; a reception error of 80 rejected bytes goes through the pieces
     * ("* rx <ms> err=framing n=80 +0/80#<id>" and 192 bytes, 238 with the header and the digits of <id>: about 5
     * remain). */
    fresh();
    bsk_journal_set(true, true);
    fill(33001000, 227);
    {
        uint8_t b[80] = {0xF0};
        bsk_phy_raw_t r = {.n = 80, .len = 80};
        memcpy(r.b, b, sizeof b);
        bsk_journal_error(E_FRAMING, &r, clk);
    }
    drain();
    CHECK(n_out == 228 && !strncmp(out[227], "* rx 33009000 err=framing n=80 +0/80#", 37),
          "LOG ALL, 246 bytes free: the first chunk written, the second lost (%zu)", n_out);
    bsk_journal_session(SESSION_READY, E_OK);
    drain();
    CHECK(n_out == 2 && !strcmp(out[0], "* lost 1"), "LOG ALL: '* lost 1', said once ('%s')", n_out ? out[0] : "");
    bsk_journal_set(false, false);
}

/* LOG OFF advances the generation (include/bsk_journal.h, bsk_journal_set and bsk_journal_take): a line still in the
 * ring keeps the generation of its writing, which lets the USB writer discard it, so no `*` line follows the `ok`
 * of LOG OFF; switched on again, the lines carry the new one. */
static void t_gen(void)
{
    uint32_t g0;
    printf("LOG OFF changes the generation: the line from before carries the old one\n");
    fresh();
    bsk_journal_set(true, false);
    g0 = bsk_journal_gen();
    bsk_journal_session(SESSION_READY, E_OK);
    bsk_journal_set(false, false);
    CHECK(!bsk_journal_on(), "LOG OFF: off");
    CHECK(bsk_journal_gen() == g0 + 1, "next generation");
    drain();
    CHECK(n_out == 1 && out_gen[0] == g0 && out_gen[0] != bsk_journal_gen(), "the line from before LOG OFF carries the old generation");
    bsk_journal_session(SESSION_READY, E_OK);
    CHECK(drain() == 0, "LOG OFF: nothing more");
    bsk_journal_set(true, false);
    bsk_journal_session(SESSION_READY, E_OK);
    CHECK(drain() == 1 && out_gen[0] == bsk_journal_gen(), "switched on again: the current generation");
}

/* The generation holds 2^32 LOG OFFs (at the top of journal.c): a line, and a loss reported under LOG ALL, left in
 * the ring during 256 LOG OFFs, and 256 more, stay stale; a generation on 8 bits would wrap at the 256th and make them
 * current again. */
static void t_gen_wide(void)
{
    uint32_t g0;
    printf("LOG OFF 256 times, then 512: the line and the loss from before stay stale\n");
    for (unsigned off = 256; off <= 512; off += 256) {
        fresh();
        bsk_journal_set(true, true);
        g0 = bsk_journal_gen();
        bsk_journal_lost();
        bsk_journal_session(SESSION_READY, E_OK);
        for (unsigned i = 0; i < off; i++) bsk_journal_set(false, false);
        CHECK(bsk_journal_gen() == g0 + off, "%u LOG OFF: the generation advanced by %u", off, off);
        drain();
        CHECK(n_out == 2 && !strcmp(out[0], "* lost 1") && out_gen[0] == g0 && out_gen[0] != bsk_journal_gen(),
              "%u LOG OFF: the loss carries the old generation, not the current one (%zu: '%s')", off, n_out,
              n_out ? out[0] : "");
        CHECK(n_out == 2 && !strncmp(out[1], "* session ", 10) && out_gen[1] == g0 && out_gen[1] != bsk_journal_gen(),
              "%u LOG OFF: the line carries the old generation, not the current one ('%s')", off, n_out > 1 ? out[1] : "");
    }
}

/* ─────────────────────────── LOG ALL: the difference form ─────────────────────────── */

/* The loop messages, copied from an unpublished LOG ALL capture of the Sony FE 24-105 G (7_Docs/E-Mount/provenance.md,
 * § Original captures remain original); the expected whole lines have their checksum computed by hand from that of the
 * capture (only the sequence changes: 4E 03 with 90, CE 02 with 10). */
static const uint8_t S03[21] = {0x03, 0xC2, 0x2E, 0x00, 0xB2, 0x11, 0xB2, 0x11, 0x1C, 0x00, 0x00,
                                0x06, 0x00, 0x00, 0x02, 0x00, 0x02, 0x01, 0x00, 0x00, 0x00};
static const uint8_t S04[14] = {0x04, 0x00, 0x00, 0x19, 0x83, 0x00, 0x00, 0x3D, 0x00, 0x00, 0x00, 0x01, 0x00, 0x00};
static const uint8_t S06[40] = {0x06, 0x82, 0x00, 0x60, 0x41, 0xD9, 0x0F, 0x10, 0xED, 0x3E, 0x53, 0x44, 0x61, 0x00,
                                0x01, 0x00, 0x1B, 0x28, 0x28, 0x16, 0x00, 0x5F, 0x41, 0x00, 0x40, 0x87, 0x00, 0x3D,
                                0x02, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00};
static const uint8_t S0A[17] = {0x0A, 0xFF, 0x7F, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x3F, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00};

/* The frames given to the journal, in order, to read them back with the test decoder. */
static jd_frame_t given[64];
static size_t n_given;

static void tx_at(uint64_t ms, uint8_t cls, uint8_t seq, const uint8_t *msg, uint16_t len)
{
    bsk_frame_t f = fr(cls, seq, msg, len);
    clk = ms * MS;
    bsk_journal_tx(&f);
    if (n_given < 64) given[n_given++] = (jd_frame_t){.rx = false, .ms = ms, .known = true, .f = f};
}

static void rx_at(uint64_t ms, uint8_t cls, uint8_t seq, const uint8_t *msg, uint16_t len)
{
    bsk_frame_t f = fr(cls, seq, msg, len);
    bsk_journal_rx(&f, ms * MS + 999);
    if (n_given < 64) given[n_given++] = (jd_frame_t){.rx = true, .ms = ms, .known = true, .f = f};
}

/* The output lines read back by the test decoder, compared with the frames given from the `from`-th on: true if
 * each frame is rebuilt, byte for byte, with its direction and its timestamp. */
static bool decoded_as_given(size_t from)
{
    size_t k = from;
    for (size_t i = 0; i < n_out; i++) {
        jd_frame_t d;
        const char *why;
        jd_rc_t rc = jd_line(out[i], &d, &why);
        if (rc == JD_BAD) {
            printf("    line %zu unreadable (%s): %s\n", i, why, out[i]);
            return false;
        }
        if (rc != JD_FRAME) continue;
        if (k >= n_given || !d.known || d.rx != given[k].rx || d.ms != given[k].ms || d.f.cls != given[k].f.cls ||
            d.f.seq != given[k].f.seq || d.f.len != given[k].f.len || memcmp(d.f.msg, given[k].f.msg, d.f.len)) {
            printf("    line %zu (%s): not the given frame %zu\n", i, out[i], k);
            return false;
        }
        k++;
    }
    return k == n_given;
}

/* LOG ALL writes a frame whole, then as its difference from the previous frame of its direction and type
 * (7_Docs/PROTOCOL.md § 3, LOG ALL): whole again on another class or length, after a 0x0A, after a loss, when the
 * difference does not fit on one line, and at each LOG ALL. The first line is the excerpt of that section; the test
 * decoder rebuilds every frame, byte for byte, from the lines. */
static void t_all_form(void)
{
    uint8_t m03[21], m06[40], m041d[19];
    printf("LOG ALL: a whole frame, then its differences; identical, one byte, the sequence step, a length, a 0x0A, "
           "a loss, a class\n");
    memcpy(m03, S03, sizeof m03);
    memcpy(m06, S06, sizeof m06);
    memcpy(m041d, S04, sizeof S04);
    memcpy(m041d + 14, (const uint8_t[]){0x1D, 0x20, 0x4E, 0x00, 0x00}, 5);
    fresh();
    jd_reset();
    n_given = 0;
    bsk_journal_set(true, true);
    tx_at(70000, 1, 0x10, S03, sizeof S03);
    tx_at(70001, 1, 0x11, S04, sizeof S04);
    rx_at(70008, 1, 0x10, S06, sizeof S06);
    tx_at(70017, 1, 0x12, S03, sizeof S03);                  /* identical, the number + 2: the step of a reference is 0 */
    tx_at(70018, 1, 0x13, S04, sizeof S04);
    m06[3] = 0x10;
    m06[4] = 0x42;
    rx_at(70025, 1, 0x12, m06, sizeof m06);                  /* the position, offsets 2-3 */
    tx_at(70034, 1, 0x14, S03, sizeof S03);                  /* identical, the step of 2 learned: only the timestamp */
    m03[12] = 0x10;
    tx_at(70051, 1, 0x16, m03, sizeof m03);                  /* one byte, offset 11 */
    rx_at(70058, 1, 0x14, m06, sizeof m06);
    tx_at(70068, 1, 0x17, m041d, sizeof m041d);              /* 0x04 + 0x1D: another length */
    tx_at(70085, 1, 0x19, S04, sizeof S04);                  /* the 0x04 alone again */
    tx_at(70090, 1, 0x1A, S0A, sizeof S0A);
    tx_at(70102, 1, 0x1B, S03, sizeof S03);                  /* after the 0x0A */
    drain();
    CHECK(n_out == 13, "thirteen lines (%zu)", n_out);
    CHECK(!strcmp(out[0], "* tx 70000 F0 1D 00 01 10 03 C2 2E 00 B2 11 B2 11 1C 00 00 06 00 00 02 00 02 01 00 00 00 CE 02 55"),
          "the first frame of LOG ALL: whole ('%s')", out[0]);
    CHECK(!strcmp(out[1], "* tx 70001 F0 16 00 01 11 04 00 00 19 83 00 00 3D 00 00 00 01 00 00 06 01 55"), "'%s'", out[1]);
    CHECK(!strcmp(out[2], "* rx 70008 F0 30 00 01 10 06 82 00 60 41 D9 0F 10 ED 3E 53 44 61 00 01 00 1B 28 28 16 00 5F 41 00 "
                          "40 87 00 3D 02 00 00 00 00 00 00 00 00 00 00 00 AD 06 55"),
          "'%s'", out[2]);
    CHECK(!strcmp(out[3], "* tx 70017 ~03 s12"), "identical, the number given: '%s'", out[3]);
    CHECK(!strcmp(out[4], "* tx 70018 ~04 s13"), "'%s'", out[4]);
    CHECK(!strcmp(out[5], "* rx 70025 ~06 s12 2=1042"), "two consecutive bytes, a single run: '%s'", out[5]);
    CHECK(!strcmp(out[6], "* tx 70034 ~03"), "identical, the number in step: the instant alone: '%s'", out[6]);
    CHECK(!strcmp(out[7], "* tx 70051 ~03 11=10"), "one byte: '%s'", out[7]);
    CHECK(!strcmp(out[8], "* rx 70058 ~06"), "against the previous one of its type, not against the reference: '%s'", out[8]);
    CHECK(!strcmp(out[9], "* tx 70068 F0 1B 00 01 17 04 00 00 19 83 00 00 3D 00 00 00 01 00 00 1D 20 4E 00 00 9C 01 55"),
          "another length: whole ('%s')", out[9]);
    CHECK(!strcmp(out[10], "* tx 70085 F0 16 00 01 19 04 00 00 19 83 00 00 3D 00 00 00 01 00 00 0E 01 55"),
          "the length from before: whole ('%s')", out[10]);
    CHECK(!strcmp(out[11], "* tx 70090 F0 19 00 01 1A 0A FF 7F 00 00 00 00 00 00 3F 00 00 00 00 00 00 00 FB 01 55"),
          "'%s'", out[11]);
    CHECK(!strcmp(out[12], "* tx 70102 F0 1D 00 01 1B 03 C2 2E 00 B2 11 B2 11 1C 00 00 06 00 00 02 00 02 01 00 00 00 D9 02 55"),
          "after a 0x0A: whole ('%s')", out[12]);
    CHECK(decoded_as_given(0), "the test decoder rebuilds each frame of the extract");

    n_given = 0;
    bsk_journal_lost();                                      /* a write missed by the task that drains the ring */
    tx_at(70119, 1, 0x1D, S03, sizeof S03);
    tx_at(70136, 2, 0x1F, S03, sizeof S03);                  /* another class */
    tx_at(70153, 2, 0x21, S03, sizeof S03);
    drain();
    CHECK(n_out == 4 && !strcmp(out[0], "* lost 1"), "the loss reported before the next line: '%s'", n_out ? out[0] : "");
    CHECK(n_out == 4 && !strcmp(out[1], "* tx 70119 F0 1D 00 01 1D 03 C2 2E 00 B2 11 B2 11 1C 00 00 06 00 00 02 00 02 01 00 00 00 "
                                        "DB 02 55"),
          "after a loss: whole ('%s')", n_out > 1 ? out[1] : "");
    CHECK(n_out == 4 && !strcmp(out[2], "* tx 70136 F0 1D 00 02 1F 03 C2 2E 00 B2 11 B2 11 1C 00 00 06 00 00 02 00 02 01 00 00 00 "
                                        "DE 02 55"),
          "another class: whole ('%s')", n_out > 2 ? out[2] : "");
    CHECK(n_out == 4 && !strcmp(out[3], "* tx 70153 ~03 s21"), "'%s'", n_out > 3 ? out[3] : "");
    CHECK(decoded_as_given(0), "the test decoder: the loss forgets the references, the rest is rebuilt");

    n_given = 0;
    bsk_journal_set(true, true);                             /* LOG ALL again: everything restarts whole */
    tx_at(70170, 2, 0x23, S03, sizeof S03);
    drain();
    CHECK(n_out == 1 && !strncmp(out[0], "* tx 70170 F0 1D 00 02 23 03 ", 29), "LOG ALL: whole ('%s')", n_out ? out[0] : "");
    {                                                        /* a difference that does not fit on one line: whole */
        uint8_t m05[109] = {0x05};
        bsk_frame_t a = fr(1, 0x30, m05, sizeof m05), z;
        bsk_journal_rx(&a, 70180 * MS);
        for (size_t i = 1; i < sizeof m05; i += 2) m05[i] = 0x11;
        z = fr(1, 0x32, m05, sizeof m05);
        bsk_journal_rx(&z, 70181 * MS);
        drain();
        CHECK(n_out == 4 && !strncmp(out[2], "* rx 70181 +0/117#", 18) && !strncmp(out[3], "* rx 70181 +64/117#", 19),
              "54 bytes changed one in two: the difference would exceed the line, the whole frame in two chunks (%zu: "
              "'%.24s')", n_out, n_out > 2 ? out[2] : "");
    }
    bsk_journal_set(true, false);
    tx_at(70187, 2, 0x25, S03, sizeof S03);
    rx_at(70190, 1, 0x16, m06, sizeof m06);
    CHECK(drain() == 0, "LOG ON: the loop muted, as before (%zu)", n_out);
}

/* A difference without a reference (its whole line lost): the decoder does not rebuild it, it reports it unknown. */
static void t_all_unknown(void)
{
    jd_frame_t d;
    const char *why;
    printf("a difference without reference: unknown to the decoder, never wrong\n");
    jd_reset();
    CHECK(jd_line("* tx 70000 ~03 11=10", &d, &why) == JD_FRAME && !d.known && d.f.msg[0] == 0x03 && d.ms == 70000,
          "the frame, its type and its instant, without content");
    CHECK(jd_line("* lost 2", &d, &why) == JD_NONE, "* lost: not a frame");
}

/* Under LOG ALL, the frames do not go through the cap and take no room in its window; the event lines keep
 * theirs. */
static void t_all_cap(void)
{
    uint32_t d0;
    printf("LOG ALL: 300 frames in one second, all; the event lines keep their 30\n");
    fresh();
    bsk_journal_set(true, true);
    d0 = bsk_journal_dropped();
    clk = (uint64_t)80000000 * MS;
    for (int i = 0; i < 300; i++) {
        bsk_frame_t f = fr(1, (uint8_t)i, S03, sizeof S03);
        bsk_journal_tx(&f);
        if (i == 150)
            for (int k = 0; k < 31; k++) bsk_journal_lens(62, 0x03);
    }
    drain();
    CHECK(n_out == 330 && bsk_journal_dropped() == d0 + 1, "300 frames and 30 event lines, only the 31st muted (%zu, %lu)",
          n_out, (unsigned long)(bsk_journal_dropped() - d0));
}

/* The ring full under LOG ALL: the loss reported where it happened, before the next line that fits; the reference
 * rewritten whole. */
static void t_all_ring(void)
{
    uint32_t d0, lost;
    uint32_t g0;
    printf("LOG ALL, the ring buffer full: '* lost <n>' in place of the lost lines, then whole\n");
    fresh();
    bsk_journal_set(true, true);
    d0 = bsk_journal_dropped();
    clk = (uint64_t)90000000 * MS;
    for (int i = 0; i < 300; i++) {                          /* 0x07: never as a difference; 39 bytes per line */
        bsk_frame_t f = fr(2, 0, M07, sizeof M07);
        bsk_journal_tx(&f);
    }
    lost = bsk_journal_dropped() - d0;
    {                                                        /* room for one line: the frame fits, not with its marker */
        char one[400];
        uint32_t g;
        bsk_frame_t f = fr(2, 0, M07, sizeof M07);
        CHECK(bsk_journal_take(one, sizeof one, &g) == 43, "a 43-byte line removed");
        bsk_journal_tx(&f);
        lost++;
    }
    drain();
    CHECK(lost > 1 && n_out == 300 - lost && bsk_journal_dropped() - d0 == lost,
          "the ring buffer full: %lu lost, %zu out; the frame that fitted without its marker, lost too",
          (unsigned long)lost, n_out);
    {
        bsk_frame_t f = fr(1, 0x10, S03, sizeof S03);
        char want[24];
        bsk_journal_tx(&f);
        drain();
        snprintf(want, sizeof want, "* lost %lu", (unsigned long)lost);
        CHECK(n_out == 2 && !strcmp(out[0], want) && !strncmp(out[1], "* tx 90000000 F0 1D ", 20),
              "emptied: '%s', then the frame (%zu: '%s')", want, n_out, n_out ? out[0] : "");
    }

    printf("a failed write reported under its generation: stale after LOG OFF; nothing under LOG ON\n");
    g0 = bsk_journal_gen();
    bsk_journal_lost();
    bsk_journal_set(false, false);
    drain();
    CHECK(n_out == 1 && !strcmp(out[0], "* lost 1") && out_gen[0] == g0 && g0 != bsk_journal_gen(),
          "the loss from before LOG OFF carries the old generation: the task does not write it");
    bsk_journal_set(true, false);
    bsk_journal_lost();
    CHECK(drain() == 0, "LOG ON: the loss is counted, not reported (%zu)", n_out);
}

/* The names the lines and replies carry: the session states of `boot_state` (PROTOCOL.md § 5), the motion states of
 * `* motion` (§ 3), the error tokens (bsk_err.h). */
static void t_names(void)
{
    static const char *const st[] = {"off", "powering", "identifying", "homing", "restoring", "ready", "recovering", "fault"};
    static const char *const mv[] = {"idle", "planning", "commanded", "moving", "settling", "arrived", "stalled", "aborted"};
    static const struct { bsk_err_t e; const char *tok; } er[] = {
        {E_OK, "ok"},           {E_TIMEOUT, "timeout"},     {E_FRAMING, "framing"},   {E_REJECTED, "rejected"},
        {E_BUS, "bus"},         {E_STALL, "stall"},         {E_LIMIT, "limit"},       {E_HOME_FAILED, "home_failed"},
        {E_IDENTITY, "identity"}, {E_FORBIDDEN, "forbidden"}, {E_BUSY, "busy"},     {E_LOST, "lost"},
        {E_ABORTED, "aborted"}, {E_NOCAP, "nocap"}, {E_STORE, "store"}, {E_DESYNC, "desync"},
        {E_BUS_WRITTEN, "bus"},   /* the token of E_BUS (bsk_err.h): the host reads the same reply */
    };
    printf("the names: states in lowercase, tokens = error name without E_ (spec § 4.5.1, § 4.5.3)\n");
    for (size_t i = 0; i < 8; i++) CHECK(!strcmp(bsk_state_name((uint8_t)i), st[i]), "state %zu: %s", i, bsk_state_name((uint8_t)i));
    for (size_t i = 0; i < 8; i++) CHECK(!strcmp(bsk_motion_name((uint8_t)i), mv[i]), "motion %zu: %s", i, bsk_motion_name((uint8_t)i));
    for (size_t i = 0; i < sizeof er / sizeof er[0]; i++) CHECK(!strcmp(bsk_err_token(er[i].e), er[i].tok), "%s", er[i].tok);
}


/* ─────────────────────────── the recording (CAPTURE) ─────────────────────────── */

static char cbuf[16384];
static char cap_out[400][400];
static size_t n_cap;

/* The recording's lines, split on their line endings; false if it does not end with a line ending. */
static bool cap_lines(void)
{
    bsk_journal_capture_t s;
    const char *d = bsk_journal_capture_data();
    size_t i = 0;
    bsk_journal_capture(&s);
    n_cap = 0;
    while (i < s.bytes) {
        const char *e = memchr(d + i, '\n', s.bytes - i);
        size_t n;
        if (!e) return false;
        n = (size_t)(e - (d + i));
        if (n_cap < sizeof cap_out / sizeof cap_out[0] && n < sizeof cap_out[0]) {
            memcpy(cap_out[n_cap], d + i, n);
            cap_out[n_cap][n] = 0;
        }
        n_cap++;
        i += n + 1;
    }
    return true;
}

static bsk_journal_capture_t cap_state(void)
{
    bsk_journal_capture_t s;
    bsk_journal_capture(&s);
    return s;
}

/* The same calls as t_off_by_default, journal off and the recording running: each line is recorded, in its LOG ALL
 * form (written by hand), and nothing enters the ring. */
static void t_capture_lines(void)
{
    static const char *const want[] = {
        "* rx 123 F0 0A 00 02 00 07 00 13 00 55", "* tx 123456 F0 0A 00 02 00 07 00 13 00 55", "* session 123456 ready",
        "* motion 123456 moving", "* rx 123 err=framing", "* lens 123456 0x05[62]=03", "* ring 123456 mode=aperture source=0x05",
        "* ring 123456 gesture pulses=5 thirds=2 frames=5 capped=0", "* std 123456 step=08 body_flags=02 samyang=yes",
        "* btn 123456 press=short result=ok", "* mark 123456 clear key=01030800bf087",
        "* restore 123456 mark=20000 dir=unknown x=200 path=overshoot via=20200", "* restore 123456 skip=nomark",
        "* restore 123456 end=arrived", "* xdetect 123 absent", "* xdetect 123 bounce", "* refused 123456 F0 0A 00 02 00 07 00 13 00 55",
        "* sht40 123456 lost why=crc", "* resend 123456 msg=07 n=2 why=timeout", "* rail 123 motor fault cmd=on",
        "* std 123456 step=handshake result=ok lens_cs_up_us=700"};
    bsk_frame_t f = fr(2, 0, M07, sizeof M07);
    bsk_journal_capture_t s;
    printf("the recording, log off: each line, in its LOG ALL form; nothing in the ring buffer\n");
    fresh();
    bsk_journal_capture_init(cbuf, sizeof cbuf);
    bsk_journal_capture_start();
    clk = 123456789;
    bsk_journal_rx(&f, 123456);
    bsk_journal_tx(&f);
    bsk_journal_session(SESSION_READY, E_OK);
    bsk_journal_motion(MOTION_MOVING);
    bsk_journal_error(E_FRAMING, &NONE, 123456);
    bsk_journal_lens(62, 0x03);
    bsk_journal_ring(true);
    bsk_journal_gesture(5, 2, 5, 0);
    bsk_journal_body08(0x02, true);
    bsk_journal_btn(BSK_BTN_SHORT, BSK_BTN_OK, NULL);
    bsk_journal_mark(BSK_MARK_CLEAR, "01030800bf087", NULL);
    bsk_journal_restore(&(bsk_mark_t){20000, BSK_APPROACH_UNKNOWN}, false, 200, 20200);
    bsk_journal_restore_skip("nomark", false, NULL);
    bsk_journal_restore_end("arrived");
    bsk_journal_xdetect(false, 123456);
    bsk_journal_xdetect_bounce(123456);
    bsk_journal_refused(&f);
    bsk_journal_sht40("crc");
    bsk_journal_resend(0x07, 2, E_TIMEOUT);
    bsk_journal_rail_fault(BSK_RAIL_MOTOR, true, true, 123456);
    bsk_journal_handshake(BSK_HS_OK, 700);
    s = cap_state();
    CHECK(cap_lines() && n_cap == sizeof want / sizeof want[0] && s.lines == n_cap && s.run && !s.full,
          "21 lines recorded, each ended by its line ending (%zu, %lu)", n_cap, (unsigned long)s.lines);
    for (size_t i = 0; i < n_cap && i < sizeof want / sizeof want[0]; i++)
        CHECK(!strcmp(cap_out[i], want[i]), "line %zu: '%s', expected '%s'", i, cap_out[i], want[i]);
    CHECK(drain() == 0 && !bsk_journal_on(), "LOG off: nothing in the ring buffer (%zu)", n_out);
    bsk_journal_capture_stop();
    bsk_journal_tx(&f);
    CHECK(cap_state().lines == n_cap && !cap_state().run && !cap_state().full, "stopped: nothing more recorded, nothing full");
}

/* No cap: 40 `* lens` lines, 40 transitions and 40 reception errors in the same second, all recorded, where LOG ON
 * keeps 30 of each count; neither `* rxflood` nor `* lost` in the recording. */
static void t_capture_cap(void)
{
    size_t lens = 0, tr = 0, err = 0, other = 0;
    printf("the recording without cap: 40 lines of each count within the second, all of them; LOG ON keeps 30\n");
    fresh();
    bsk_journal_set(true, false);
    bsk_journal_capture_init(cbuf, sizeof cbuf);
    bsk_journal_capture_start();
    for (int i = 0; i < 40; i++) {
        bsk_journal_lens(62, 0x03);
        bsk_journal_motion(MOTION_MOVING);
        bsk_journal_error(E_BUS, &NONE, clk);
    }
    clk += 1000 * MS;                                        /* the next window: LOG ON reports its `* rxflood` */
    bsk_journal_lens(62, 0x01);
    drain();
    CHECK(n_out == 62 && !strcmp(out[60], "* rxflood 25"), "LOG ON: 30 from the cap (15 `* lens`, 15 errors), 30 transitions, "
          "then the rxflood of the 25 muted errors and the next line (%zu)", n_out);
    CHECK(cap_lines() && n_cap == 121, "the recording: the 120 lines and the next one (%zu)", n_cap);
    for (size_t i = 0; i < n_cap && i < sizeof cap_out / sizeof cap_out[0]; i++) {
        if (!strncmp(cap_out[i], "* lens ", 7)) lens++;
        else if (!strncmp(cap_out[i], "* motion ", 9)) tr++;
        else if (!strncmp(cap_out[i], "* rx ", 5) && strstr(cap_out[i], " err=bus")) err++;
        else other++;
    }
    CHECK(lens == 41 && tr == 40 && err == 40 && other == 0, "41 `* lens`, 40 `* motion`, 40 errors, nothing else (%zu %zu %zu %zu)",
          lens, tr, err, other);
    bsk_journal_capture_stop();
    bsk_journal_set(false, false);
}

/* The LOG ALL form, journal off: the extract of t_all_form, line for line; then its own references, which a journal
 * loss, LOG ALL or LOG OFF do not forget; then a start, which forgets them. */
static void t_capture_form(void)
{
    static const char *const want[] = {
        "* tx 70000 F0 1D 00 01 10 03 C2 2E 00 B2 11 B2 11 1C 00 00 06 00 00 02 00 02 01 00 00 00 CE 02 55",
        "* tx 70001 F0 16 00 01 11 04 00 00 19 83 00 00 3D 00 00 00 01 00 00 06 01 55",
        "* rx 70008 F0 30 00 01 10 06 82 00 60 41 D9 0F 10 ED 3E 53 44 61 00 01 00 1B 28 28 16 00 5F 41 00 40 87 00 3D 02 00 "
        "00 00 00 00 00 00 00 00 00 00 AD 06 55",
        "* tx 70017 ~03 s12", "* tx 70018 ~04 s13", "* rx 70025 ~06 s12 2=1042", "* tx 70034 ~03", "* tx 70051 ~03 11=10",
        "* rx 70058 ~06",
        "* tx 70068 F0 1B 00 01 17 04 00 00 19 83 00 00 3D 00 00 00 01 00 00 1D 20 4E 00 00 9C 01 55",
        "* tx 70085 F0 16 00 01 19 04 00 00 19 83 00 00 3D 00 00 00 01 00 00 0E 01 55",
        "* tx 70090 F0 19 00 01 1A 0A FF 7F 00 00 00 00 00 00 3F 00 00 00 00 00 00 00 FB 01 55",
        "* tx 70102 F0 1D 00 01 1B 03 C2 2E 00 B2 11 B2 11 1C 00 00 06 00 00 02 00 02 01 00 00 00 D9 02 55",
        "* tx 70119 ~03 s1D", "* tx 70136 ~03", "* tx 70153 ~03"};
    uint8_t m03[21], m06[40], m041d[19];
    printf("the recording: the form of LOG ALL, its own references (neither a loss nor LOG forgets them), "
           "a start forgets them\n");
    memcpy(m03, S03, sizeof m03);
    memcpy(m06, S06, sizeof m06);
    memcpy(m041d, S04, sizeof S04);
    memcpy(m041d + 14, (const uint8_t[]){0x1D, 0x20, 0x4E, 0x00, 0x00}, 5);
    fresh();
    jd_reset();
    n_given = 0;
    bsk_journal_capture_init(cbuf, sizeof cbuf);
    bsk_journal_capture_start();
    tx_at(70000, 1, 0x10, S03, sizeof S03);
    tx_at(70001, 1, 0x11, S04, sizeof S04);
    rx_at(70008, 1, 0x10, S06, sizeof S06);
    tx_at(70017, 1, 0x12, S03, sizeof S03);
    tx_at(70018, 1, 0x13, S04, sizeof S04);
    m06[3] = 0x10;
    m06[4] = 0x42;
    rx_at(70025, 1, 0x12, m06, sizeof m06);
    tx_at(70034, 1, 0x14, S03, sizeof S03);
    m03[12] = 0x10;
    tx_at(70051, 1, 0x16, m03, sizeof m03);
    rx_at(70058, 1, 0x14, m06, sizeof m06);
    tx_at(70068, 1, 0x17, m041d, sizeof m041d);
    tx_at(70085, 1, 0x19, S04, sizeof S04);
    tx_at(70090, 1, 0x1A, S0A, sizeof S0A);
    tx_at(70102, 1, 0x1B, S03, sizeof S03);
    bsk_journal_set(true, true);                             /* LOG ALL, then a journal loss: neither one nor the other */
    bsk_journal_lost();
    tx_at(70119, 1, 0x1D, S03, sizeof S03);
    bsk_journal_set(false, false);                           /* nor LOG OFF */
    tx_at(70136, 1, 0x1F, S03, sizeof S03);                  /* the step of 2 learned */
    tx_at(70153, 1, 0x21, S03, sizeof S03);
    drain();
    CHECK(cap_lines() && n_cap == sizeof want / sizeof want[0], "sixteen lines (%zu)", n_cap);
    for (size_t i = 0; i < n_cap && i < sizeof want / sizeof want[0]; i++)
        CHECK(!strcmp(cap_out[i], want[i]), "line %zu: '%s', expected '%s'", i, cap_out[i], want[i]);
    n_out = n_cap;
    memcpy(out, cap_out, sizeof out[0] * (n_cap < 400 ? n_cap : 400));
    CHECK(decoded_as_given(0), "the test decoder rebuilds each recorded frame");
    bsk_journal_capture_start();                             /* a start: the previous recording forgotten, references included */
    tx_at(70170, 1, 0x23, S03, sizeof S03);
    CHECK(cap_lines() && n_cap == 1 && !strcmp(cap_out[0], "* tx 70170 F0 1D 00 01 23 03 C2 2E 00 B2 11 B2 11 1C 00 00 06 00 00 02 "
                                                             "00 02 01 00 00 00 E1 02 55"),
          "after a start: one line, whole (%zu: '%s')", n_cap, n_cap ? cap_out[0] : "");
    bsk_journal_capture_stop();
}

/* The pieces: a 108-byte frame in two lines with the same number, 1 at the first start, then the bytes of a
 * reception error under the next number. */
static void t_capture_chunks(void)
{
    uint8_t m[100];
    bsk_frame_t f;
    bsk_phy_raw_t r = raw(5, (const uint8_t[]){0x01, 0x02, 0x03, 0x04, 0x05}, 5);
    printf("the recording: a 108-byte frame in two pieces, its number restarts from 1 at each start\n");
    fresh();
    for (size_t i = 0; i < sizeof m; i++) m[i] = (uint8_t)(0x10 + i);
    m[0] = 0x08;
    f = fr(2, 5, m, sizeof m);
    bsk_journal_capture_init(cbuf, sizeof cbuf);
    bsk_journal_capture_start();
    bsk_journal_rx(&f, 2000 * MS);
    bsk_journal_error(E_FRAMING, &r, 2001 * MS);
    CHECK(cap_lines() && n_cap == 3, "three lines (%zu)", n_cap);
    CHECK(!strncmp(cap_out[0], "* rx 2000 +0/108#1 F0 6C 00 02 05 08 11 12 ", 42) && strlen(cap_out[0]) == 18 + 64 * 3,
          "the first piece: '%.48s'", cap_out[0]);
    CHECK(!strncmp(cap_out[1], "* rx 2000 +64/108#1 ", 20) && strlen(cap_out[1]) == 19 + 44 * 3 &&
              !strcmp(cap_out[1] + strlen(cap_out[1]) - 3, " 55"),
          "the second, same number, 44 bytes, ends with 55: '%.48s'", cap_out[1]);
    CHECK(!strcmp(cap_out[2], "* rx 2001 err=framing n=5 01 02 03 04 05"), "the error and its bytes: '%s'", cap_out[2]);
    bsk_journal_capture_stop();
}

/* Full: the line that does not fit stops it, without entering it, nor any line after it; a frame in pieces whole or
 * absent. `* lens 1000 0x05[62]=03`: 23 characters and its line ending, 24 bytes; 72 bytes hold three of them,
 * exactly. */
static void t_capture_full(void)
{
    static char small[300];
    uint8_t m[100] = {0x08};
    bsk_frame_t f = fr(2, 5, m, sizeof m);
    bsk_journal_capture_t s;
    printf("the recording full: stopped by the line that does not fit, nothing after it; a frame in pieces whole or absent\n");
    fresh();
    clk = 1000 * MS;
    bsk_journal_capture_init(small, 72);
    bsk_journal_capture_start();
    for (int i = 0; i < 3; i++) bsk_journal_lens(62, 0x03);
    s = cap_state();
    CHECK(s.run && !s.full && s.lines == 3 && s.bytes == 72 && s.size == 72, "three lines, 72 bytes: everything fits, it runs");
    bsk_journal_lens(62, 0x03);
    s = cap_state();
    CHECK(!s.run && s.full && s.lines == 3 && s.bytes == 72, "the fourth does not fit: stopped, full, three lines");
    small[72] = 'x';
    bsk_journal_capture_init(small, 90);                    /* room again: it does not restart by itself */
    bsk_journal_xdetect_bounce(clk);
    s = cap_state();
    CHECK(!s.run && s.full && s.lines == 3 && s.bytes == 72 && small[72] == 'x', "a shorter line afterwards: nothing");
    CHECK(cap_lines() && n_cap == 3 && !strcmp(cap_out[2], "* lens 1000 0x05[62]=03"), "the three lines, whole");

    /* 300 bytes: the first piece ("* rx 2000 +0/108#1" and 64 bytes, 210 characters and its line ending) fits,
     * not the second (151 and its line ending) */
    bsk_journal_capture_init(small, sizeof small);
    bsk_journal_capture_start();
    bsk_journal_rx(&f, 2000 * MS);
    s = cap_state();
    CHECK(!s.run && s.full && s.lines == 0 && s.bytes == 0, "the frame in two pieces does not fit whole: no piece, "
          "full (%lu lines, %lu bytes)", (unsigned long)s.lines, (unsigned long)s.bytes);
    bsk_journal_capture_start();
    s = cap_state();
    CHECK(s.run && !s.full && s.lines == 0 && s.bytes == 0 && s.have, "a start: empty, it runs, no longer full");
    bsk_journal_capture_stop();
    bsk_journal_capture_init(cbuf, sizeof cbuf);
}

int main(void)
{
    duration_guard_arm();
    bsk_journal_init(clock_us);
    t_off_by_default();
    t_lines();
    t_periodic();
    t_chunks();
    t_rate();
    t_xdetect_cap();
    t_gesture_cap();
    t_body08_cap();
    t_transition_cap();
    t_rx_bytes();
    t_ring();
    t_gen();
    t_gen_wide();
    t_all_form();
    t_all_unknown();
    t_all_cap();
    t_all_ring();
    t_refused();
    t_on_partial();
    t_names();
    t_capture_lines();
    t_capture_cap();
    t_capture_form();
    t_capture_chunks();
    t_capture_full();
    printf("journal: %d checks, %d failure(s)\n", checks, fails);
    return fails ? 1 : 0;
}
