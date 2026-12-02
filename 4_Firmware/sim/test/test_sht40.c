/* The test of the SHT40 of the v1.0 board (7_Docs/PROTOCOL.md § 2, `z`): the sensor's real code
 * (components/sensor/sht40.c) against the bit-by-bit fake SHT40 (sim/sht40_sim.c): a reading, the sensor absent, a
 * wrong CRC, the bus stuck then released, a stale value, the humidity clamped, the heater never requested. Run by
 * 4_Firmware/run.sh (CI job `firmware`), without argument.
 *
 * Sources: the Sensirion SHT4x datasheet v2 (0_Datasheets/Sensirion_SHT4x.pdf), § 4; the reading cycle (one retry
 * after the bus returns to rest, stale beyond 3 s, never the heater) from 7_Docs/PROTOCOL.md § 2 (`z`). The expected
 * values are written by hand: the conversions from the DS formulas (§ 4.5), computed separately, in floating point;
 * the CRC from the DS example (§ 4.3). */
#define _POSIX_C_SOURCE 200809L   /* setitimer, the duration guard */

#include <stdio.h>
#include <string.h>

#include "sht40.h"
#include "sht40_sim.h"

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

static sht_state_t S;

/* A fresh bench: the fake sensor present, idle; no reading. */
static void fresh(void)
{
    sht40_sim_reset();
    memset(&S, 0, sizeof S);
}

/* A reading, at the fake sensor's instant, then judged at the same instant. */
static bsk_sensor_t cycle(void)
{
    bsk_sensor_t v;
    sht_cycle(&S, sht40_sim_now_us());
    sht_judge(&S, sht40_sim_now_us(), &v);
    return v;
}

/* The commands received by the sensor since fresh, compared with `want` (n bytes). */
static bool cmds_are(const uint8_t *want, size_t n)
{
    uint8_t got[16];
    size_t k = sht40_sim_cmds(got, sizeof got);
    return k == n && !memcmp(got, want, n);
}

/* Neither the heater nor anything else: only 0xFD and 0x94 are ever received. */
static bool only_measure_and_reset(void)
{
    uint8_t got[64];
    size_t k = sht40_sim_cmds(got, sizeof got);
    for (size_t i = 0; i < k && i < sizeof got; i++)
        if (got[i] != 0xFD && got[i] != 0x94) return false;
    return true;
}

/* The checksum of each 16-bit word is CRC-8, polynomial 0x31, initial 0xFF, the high byte first (Sensirion SHT4x
 * datasheet § 4.3, table 6, whose example is CRC(0xBEEF) = 0x92): a wrong CRC rejects every good reading or accepts
 * corrupted ones. */
static void t_crc(void)
{
    printf("CRC: the DS example, CRC(0xBEEF) = 0x92\n");
    CHECK(sht_crc(0xBE, 0xEF) == 0x92, "CRC(0xBEEF) = 0x%02X, expected 0x92", sht_crc(0xBE, 0xEF));
    CHECK(sht_crc(0xEF, 0xBE) != 0x92, "the byte order matters");
}

/* A reading is one 0xFD (high repeatability, datasheet table 7), a wait beyond the 8.2 ms maximum measurement time
 * (table 4: the sensor does not acknowledge a read header before, § 4.1), then six bytes converted by the formulas of
 * datasheet § 4.5 and rounded to the hundredth; the heater is never requested (7_Docs/PROTOCOL.md § 2, `z`). */
static void t_normal(void)
{
    bsk_sensor_t v;
    printf("a read: the 0xFD measurement, its six bytes, converted (DS § 4.5)\n");
    fresh();
    sht40_sim_signals(0x6666, 0x6666);              /* T = -45 + 175 × 26214/65535 = 25.0000; RH = 44.0000 */
    v = cycle();
    CHECK(v.st == BSK_SENSOR_OK && v.t_c == 2500 && v.rh_c == 4400, "st %d, %ld, %ld: expected OK, 2500, 4400", (int)v.st,
          (long)v.t_c, (long)v.rh_c);
    CHECK(cmds_are((const uint8_t[]){0xFD}, 1), "a single command, 0xFD");
    CHECK(sht40_sim_starts() == 2, "two transactions, the command then the read (%u)", sht40_sim_starts());
    CHECK(sht40_sim_now_us() == 9000, "the read waits 9 ms between the command and the read header, 8.2 at most "
          "(DS table 4) (%llu µs)", (unsigned long long)sht40_sim_now_us());
    CHECK(sht40_sim_sda() && sht40_sim_scl(), "the bus at rest after the read");
    sht40_sim_signals(0x2000, 0x5A5A);              /* T = -23.1247; RH = 38.1176 */
    v = cycle();
    CHECK(v.st == BSK_SENSOR_OK && v.t_c == -2312 && v.rh_c == 3812, "st %d, %ld, %ld: expected OK, -2312, 3812", (int)v.st,
          (long)v.t_c, (long)v.rh_c);
    sht40_sim_signals(0x8000, 0x0000);              /* T = 42.5013 */
    v = cycle();
    CHECK(v.st == BSK_SENSOR_OK && v.t_c == 4250, "T 0x8000: %ld, expected 4250", (long)v.t_c);
    sht40_sim_signals(0xFFFF, 0x0000);              /* T = 130.0000 */
    v = cycle();
    CHECK(v.st == BSK_SENSOR_OK && v.t_c == 13000, "T 0xFFFF: %ld, expected 13000", (long)v.t_c);
    sht40_sim_signals(0x0000, 0x0000);              /* T = -45.0000 */
    v = cycle();
    CHECK(v.st == BSK_SENSOR_OK && v.t_c == -4500, "T 0x0000: %ld, expected -4500", (long)v.t_c);
    CHECK(only_measure_and_reset(), "the heater never requested");
}

/* The humidity formula of datasheet § 4.5 spans -6 to 119 %RH; the datasheet advises cropping to 0-100 %RH and
 * 7_Docs/PROTOCOL.md § 2 (`z`) requires it. The signals on both sides of each bound pin that rounding and clamping
 * never report a non-physical humidity. */
static void t_humidity_bounds(void)
{
    static const struct { uint16_t srh; int32_t want; const char *why; } c[] = {
        {0x0000, 0, "-6.0000 %RH, clamped to 0"},
        {3140, 0, "-0.0108 %RH, clamped to 0"},
        {3146, 0, "0.0006 %RH, rounded to 0"},
        {55574, 10000, "100.0006 %RH, rounded to 100.00"},
        {55580, 10000, "100.0121 %RH, clamped to 100.00"},
        {0xFFFF, 10000, "119.0000 %RH, clamped to 100.00"},
        {0x8000, 5650, "56,5010 %RH"},
    };
    printf("the humidity clamped to 0-100 %%RH (DS § 4.5)\n");
    fresh();
    for (size_t i = 0; i < sizeof c / sizeof c[0]; i++) {
        bsk_sensor_t v;
        sht40_sim_signals(0x6666, c[i].srh);
        v = cycle();
        CHECK(v.st == BSK_SENSOR_OK && v.rh_c == c[i].want, "S_RH %u (%s): %ld, expected %ld", (unsigned)c[i].srh, c[i].why,
              (long)v.rh_c, (long)c[i].want);
    }
}

/* A sensor that does not acknowledge its address fails the read as NACK and the previous value is forgotten
 * (7_Docs/PROTOCOL.md § 2, `z`: `-` when the last read failed, after one retry once the bus is back at rest); the
 * failed cycle costs only its two 1 ms reset waits (datasheet table 4), and a sensor back is read as before. */
static void t_absent(void)
{
    bsk_sensor_t v;
    printf("the sensor absent: NACK, the value unknown, a failed read bounded in time\n");
    fresh();
    v = cycle();
    sht40_sim_present(false);
    v = cycle();
    CHECK(v.st == BSK_SENSOR_NACK && v.t_c == 0 && v.rh_c == 0, "st %d, %ld, %ld: expected NACK, 0, 0 (the previous value forgotten)",
          (int)v.st, (long)v.t_c, (long)v.rh_c);
    /* measurement (the address not acknowledged), back to idle (1 ms), measurement, back to idle (1 ms) */
    CHECK(sht40_sim_now_us() == 9000 + 2000, "the failed read took %llu µs, expected 2000 after the first read",
          (unsigned long long)sht40_sim_now_us() - 9000);
    CHECK(sht40_sim_starts() == 2 + 4, "four transactions: two measurements, two resets (%u)", sht40_sim_starts() - 2);
    CHECK(sht40_sim_sda() && sht40_sim_scl(), "the bus at rest");
    sht40_sim_present(true);
    sht40_sim_signals(0x6666, 0x6666);
    v = cycle();
    CHECK(v.st == BSK_SENSOR_OK && v.t_c == 2500, "the sensor back, read again with nothing else: st %d", (int)v.st);
    CHECK(only_measure_and_reset(), "the heater never requested");
}

/* A wrong checksum on either word is a failed read: the bus is returned to rest, the sensor reset (0x94), and the
 * read redone once; a second failure makes the value unknown at once, and the next good read restores it
 * (7_Docs/PROTOCOL.md § 2, `z`; sht_cycle in components/sensor/sht40.h). A reading failing its CRC is never used. */
static void t_crc_fault(void)
{
    bsk_sensor_t v;
    printf("a wrong CRC: read again after the return to rest; two in a row, the value unknown\n");
    fresh();
    sht40_sim_signals(0x6666, 0x6666);
    sht40_sim_bad_crc(1, 0);
    v = cycle();
    CHECK(v.st == BSK_SENSOR_OK && v.t_c == 2500, "the CRC of T wrong, then the second measurement: st %d, expected OK", (int)v.st);
    CHECK(cmds_are((const uint8_t[]){0xFD, 0x94, 0xFD}, 3), "0xFD, the reset 0x94, 0xFD");
    fresh();
    sht40_sim_signals(0x6666, 0x6666);
    sht40_sim_bad_crc(1, 1);
    v = cycle();
    CHECK(v.st == BSK_SENSOR_OK && v.rh_c == 4400, "the CRC of RH wrong, then the second measurement: st %d, expected OK", (int)v.st);
    CHECK(cmds_are((const uint8_t[]){0xFD, 0x94, 0xFD}, 3), "0xFD, the reset 0x94, 0xFD");
    fresh();
    sht40_sim_signals(0x6666, 0x6666);
    v = cycle();
    sht40_sim_bad_crc(2, 1);
    v = cycle();
    CHECK(v.st == BSK_SENSOR_CRC && v.t_c == 0 && v.rh_c == 0, "two wrong CRCs: st %d, %ld, %ld, expected CRC, 0, 0", (int)v.st,
          (long)v.t_c, (long)v.rh_c);
    CHECK(cmds_are((const uint8_t[]){0xFD, 0xFD, 0x94, 0xFD, 0x94}, 5), "0xFD, 0x94, 0xFD, 0x94 after the first read");
    v = cycle();
    CHECK(v.st == BSK_SENSOR_OK && v.t_c == 2500, "the next read, correct: st %d", (int)v.st);
}

/* A sensor left in the middle of a byte by a board restart holds SDA low: the board clocks it free (nine clocks, NXP
 * UM10204 § 3.1.16, sht_recover in components/sensor/sht40.h), resets it and reads again in the same cycle, sending
 * nothing on a stuck bus. SDA held low from outside the sensor gives BUS, the value unknown, until it is released
 * (7_Docs/PROTOCOL.md § 2, `z`: `-` when the board cannot free the bus). */
static void t_stuck(void)
{
    bsk_sensor_t v;
    printf("the bus held by the sensor, caught in the middle of a byte: released, read again in the same read\n");
    fresh();
    sht40_sim_signals(0x6666, 0x6666);
    sht40_sim_stuck();
    CHECK(!sht40_sim_sda(), "the bench: SDA held low by the sensor");
    v = cycle();
    CHECK(v.st == BSK_SENSOR_OK && v.t_c == 2500 && v.rh_c == 4400, "st %d, %ld, %ld: expected OK, 2500, 4400", (int)v.st,
          (long)v.t_c, (long)v.rh_c);
    CHECK(cmds_are((const uint8_t[]){0x94, 0xFD}, 2), "nothing sent on the stuck bus; the reset, then 0xFD");
    CHECK(sht40_sim_sda() && sht40_sim_scl(), "the bus at rest");

    printf("the return to rest alone (the one at start): the bus released, the sensor reset\n");
    fresh();
    sht40_sim_stuck();
    sht_recover();
    CHECK(sht40_sim_sda() && sht40_sim_scl(), "the bus at rest");
    CHECK(cmds_are((const uint8_t[]){0x94}, 1), "the reset 0x94, and nothing else");
    CHECK(sht40_sim_now_us() == 1000, "then 1 ms wait, the reset (DS table 4) (%llu µs)",
          (unsigned long long)sht40_sim_now_us());

    printf("the bus stuck outside the sensor (SDA to ground): BUS, nothing sent, then read again when it is released\n");
    fresh();
    sht40_sim_signals(0x6666, 0x6666);
    v = cycle();
    sht40_sim_short(true);
    v = cycle();
    CHECK(v.st == BSK_SENSOR_BUS && v.t_c == 0 && v.rh_c == 0, "st %d, %ld, %ld: expected BUS, 0, 0", (int)v.st, (long)v.t_c,
          (long)v.rh_c);
    CHECK(cmds_are((const uint8_t[]){0xFD}, 1), "no command on the stuck bus");
    sht40_sim_short(false);
    v = cycle();
    CHECK(v.st == BSK_SENSOR_OK && v.t_c == 2500, "the bus released, the next read: st %d", (int)v.st);
    CHECK(only_measure_and_reset(), "the heater never requested");
}

/* The value is judged when it is asked for, not when it is measured (include/bsk_sensor.h): unknown before the first
 * read, valid up to 3 s after the last good read, stale beyond (7_Docs/PROTOCOL.md § 2, `z`), zeroed whenever not OK;
 * a failed read dates nothing. */
static void t_judge(void)
{
    bsk_sensor_t v;
    printf("the judgement: unknown before the first read, stale beyond 3 s\n");
    fresh();
    v = (bsk_sensor_t){BSK_SENSOR_OK, 1, 1};        /* what the judgment must replace */
    sht_judge(&S, 0, &v);
    CHECK(v.st == BSK_SENSOR_NONE && v.t_c == 0 && v.rh_c == 0, "before any read: st %d, expected NONE", (int)v.st);
    sht40_sim_signals(0x6666, 0x6666);
    sht_cycle(&S, 5000000);
    sht_judge(&S, 5000000 + 3000000, &v);
    CHECK(v.st == BSK_SENSOR_OK && v.t_c == 2500 && v.rh_c == 4400, "3 s after the read: st %d, expected OK", (int)v.st);
    v = (bsk_sensor_t){BSK_SENSOR_OK, 1, 1};
    sht_judge(&S, 5000000 + 3000001, &v);
    CHECK(v.st == BSK_SENSOR_STALE && v.t_c == 0 && v.rh_c == 0, "3 s and 1 µs after: st %d, %ld, %ld, expected STALE, 0, 0",
          (int)v.st, (long)v.t_c, (long)v.rh_c);
    sht_cycle(&S, 9000000);
    sht_judge(&S, 9000000, &v);
    CHECK(v.st == BSK_SENSOR_OK && S.at_us == 9000000, "a new read dates the value (%llu)", (unsigned long long)S.at_us);
    sht40_sim_present(false);
    sht_cycle(&S, 10000000);
    sht_judge(&S, 10000000, &v);
    CHECK(v.st == BSK_SENSOR_NACK && S.at_us == 9000000, "a failed read dates nothing: st %d, at %llu", (int)v.st,
          (unsigned long long)S.at_us);
}

int main(void)
{
    duration_guard_arm();
    t_crc();
    t_normal();
    t_humidity_bounds();
    t_absent();
    t_crc_fault();
    t_stuck();
    t_judge();
    printf("the SHT40, against the fake sensor: %d checks, %d failure(s)\n", checks, fails);
    return fails ? 1 : 0;
}
