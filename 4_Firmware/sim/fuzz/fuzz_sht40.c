/* The sensor target, first half: the real components/sensor/sht40.c against the bit-level fake SHT40 (sim/sht40_sim.c).
 * Properties P1 (the sanitizers), P2 and P11. The other half, `z` and `:GT#` on all reachable pairs, is fuzz_climate.c.
 *
 * A case: a sequence of reads, 8 bytes each: S_T (2 bytes), S_RH (2), the faults, the number of measurements with a bad
 * CRC, then the delay in milliseconds (2 bytes) between the read and the judgement that follows it (sht_judge). The
 * faults (byte 4): bit 0 the sensor absent, bit 1 the bad-CRC word is the humidity (else the temperature), bit 2 the
 * sensor caught in the middle of a read (sht40_sim_stuck) before the read, bit 3 SDA shorted during the read. These are
 * the faults the fake sensor can play (sim/sht40_sim.h); nothing else touches the lines.
 *
 * The harness command `words` enumerates the 65536 S_T (S_RH fixed), then the 65536 S_RH (S_T fixed), through
 * sht_measure against the fake sensor: each conversion compared with the datasheet formula computed here. */
#define _POSIX_C_SOURCE 200809L

#include <math.h>
#include <string.h>

#include "fuzz.h"
#include "sht40.h"
#include "sht40_sim.h"

const char   FZ_TARGET[] = "sht40";
const size_t FZ_CAP = 4096;

enum { C_CMD, C_OUTCOME, C_VALUE, C_TIME, C_STARTS, C_JUDGEMENT, C_N };

const fz_check_t FZ_CHECKS[] = {
    [C_CMD] = {"P11", "commands", "sht40.h: the code sends only the measurement 0xFD and the soft reset 0x94, never a "
                                   "heater command; the fake sensor notes the commands received (sim/sht40_sim.h)"},
    [C_OUTCOME] = {"P11", "outcome", "sht40.h, sht_cycle (a measurement, then on failure a recovery, sht_recover, which "
                                 "frees a stuck sensor, and one retry) and sht_measure, and bsk_sensor.h: SDA shorted, BUS; absent, NACK; otherwise a "
                                 "measurement failed by the stuck sensor (the first) or by each wrong CRC, and OK if one "
                                 "remains, CRC otherwise"},
    [C_VALUE] = {"P11", "value", "sht40.h and the SHT4x datasheet § 4.5: T = -45 + 175 S_T / 65535 °C, RH = -6 + 125 S_RH / 65535 %RH bounded "
                                   "to 0..100, in hundredths rounded to nearest (formula computed here, in double)"},
    [C_TIME] = {"P2", "duration", "sht40.h, sht_cycle: a read is a fixed sequence of measurements, recoveries and "
                                "waits, so a read, failed or not, lasts at most 30 ms of the fake sensor's virtual time"},
    [C_STARTS] = {"P2", "starts", "sht40.h, sht_cycle: two measurements (a write, a read) and two returns to rest (a "
                                  "reset): at most 6 START conditions per read"},
    [C_JUDGEMENT] = {"P11", "judgement", "bsk_sensor.h: an unknown value is never returned as a number (t_c, rh_c at 0 "
                                   "outside OK); stale (STALE) beyond 3 s after the last successful read"},
};
const size_t FZ_N_CHECKS = C_N;

/* The datasheet formula (§ 4.5), in hundredths: no tie at a half unit (17500 S / 65535 and 12500 S / 65535 never have a
 * fractional part of 1/2: 35000 S and 25000 S are even, 65535 odd). */
static long t_expected(uint16_t s) { return lround(100.0 * (-45.0 + 175.0 * s / 65535.0)); }
static long rh_expected(uint16_t s)
{
    long v = lround(100.0 * (-6.0 + 125.0 * s / 65535.0));
    return v < 0 ? 0 : v > 10000 ? 10000 : v;
}

static uint8_t at(const uint8_t *d, size_t n, size_t i) { return i < n ? d[i] : 0; }

static bool commands_ok(size_t *nc, uint8_t *bad)
{
    uint8_t cmd[512];
    size_t n;
    memset(cmd, 0xFD, sizeof cmd);                       /* the fake sensor keeps only the first ones (64): the rest stays 0xFD */
    n = sht40_sim_cmds(cmd, sizeof cmd);
    *nc = n;
    for (size_t i = 0; i < n && i < sizeof cmd; i++)
        if (cmd[i] != 0xFD && cmd[i] != 0x94) {
            *bad = cmd[i];
            return false;
        }
    return true;
}

void fz_run(fz_ctx_t *c, const uint8_t *d, size_t n)
{
    sht_state_t s;
    uint64_t t = 1000000u;
    memset(&s, 0, sizeof s);
    sht40_sim_reset();
    for (size_t i = 0, k = 0; i < n && c->check < 0; i += 8, k++) {
        uint16_t st = (uint16_t)(at(d, n, i) | at(d, n, i + 1) << 8), srh = (uint16_t)(at(d, n, i + 2) | at(d, n, i + 3) << 8);
        uint8_t f = at(d, n, i + 4), count = at(d, n, i + 5) & 3u;
        uint32_t dt = at(d, n, i + 6) | (uint32_t)at(d, n, i + 7) << 8;
        bool absent = f & 1u, cut_short = f & 8u;
        uint64_t v0 = sht40_sim_now_us();
        unsigned s0 = sht40_sim_starts();
        size_t nc;
        uint8_t bad = 0;
        bsk_sensor_st_t expected;
        bsk_sensor_t v;
        sht40_sim_present(!absent);
        sht40_sim_signals(st, srh);
        sht40_sim_bad_crc(count, f & 2u ? 1u : 0u);
        if ((f & 4u) && !absent) sht40_sim_stuck();      /* an absent sensor holds no line (sht40_sim.h) */
        sht40_sim_short(cut_short);
        sht_cycle(&s, t);
        sht40_sim_short(false);
        sht40_sim_bad_crc(0, 0);
        expected = cut_short ? BSK_SENSOR_BUS : absent ? BSK_SENSOR_NACK : count + ((f & 4u) ? 1u : 0u) >= 2 ? BSK_SENSOR_CRC : BSK_SENSOR_OK;
        fz_tr(c, "read %zu: S_T=%u S_RH=%u absent=%d bad_crc=%u(%s) taken=%d short=%d -> st=%d t=%ld rh=%ld, %llu µs, %u "
                 "START",
              k, st, srh, absent, count, f & 2u ? "rh" : "t", (f & 4u) && !absent, cut_short, (int)s.st, (long)s.t_c, (long)s.rh_c,
              (unsigned long long)(sht40_sim_now_us() - v0), sht40_sim_starts() - s0);
        if (!commands_ok(&nc, &bad)) {
            fz_fail(c, C_CMD, "read %zu: command %02X received by the sensor", k, bad);
            return;
        }
        if (s.st != expected) {
            fz_fail(c, C_OUTCOME, "read %zu: outcome %d, expected %d", k, (int)s.st, (int)expected);
            return;
        }
        if (s.st == BSK_SENSOR_OK && (s.t_c != t_expected(st) || s.rh_c != rh_expected(srh))) {
            fz_fail(c, C_VALUE, "read %zu: S_T=%u S_RH=%u -> %ld, %ld; expected %ld, %ld", k, st, srh, (long)s.t_c,
                    (long)s.rh_c, t_expected(st), rh_expected(srh));
            return;
        }
        if (sht40_sim_now_us() - v0 > 30000u) {
            fz_fail(c, C_TIME, "read %zu: %llu µs of virtual time", k, (unsigned long long)(sht40_sim_now_us() - v0));
            return;
        }
        if (sht40_sim_starts() - s0 > 6u) {
            fz_fail(c, C_STARTS, "read %zu: %u START conditions", k, sht40_sim_starts() - s0);
            return;
        }
        /* the judgement, dt ms after the read: t advances by the read period (1 s, BSK_SENSOR_PERIOD_MS) then by dt */
        {
            uint64_t ok_at = s.at_us, when = t + (uint64_t)dt * 1000u;
            bool stale = s.st == BSK_SENSOR_OK && when - ok_at > 3000000u;
            sht_judge(&s, when, &v);
            if (v.st != (stale ? BSK_SENSOR_STALE : s.st) || (v.st != BSK_SENSOR_OK && (v.t_c || v.rh_c)) ||
                (v.st == BSK_SENSOR_OK && (v.t_c != s.t_c || v.rh_c != s.rh_c))) {
                fz_fail(c, C_JUDGEMENT, "read %zu: judged %u ms later, st=%d t=%ld rh=%ld (read st=%d)", k, (unsigned)dt,
                        (int)v.st, (long)v.t_c, (long)v.rh_c, (int)s.st);
                return;
            }
            t = when + 1000000u;
        }
    }
}

int fz_cmd(int argc, char **argv)
{
    unsigned long wrong = 0;
    if (argc != 1 || strcmp(argv[0], "words")) return -1;
    size_t ncmd = 0;
    for (int word = 0; word < 2; word++)
        for (uint32_t s = 0; s <= 0xFFFF; s++) {
            int32_t tc = 0, rhc = 0;
            uint16_t st = word ? 0x6666 : (uint16_t)s, srh = word ? (uint16_t)s : 0x7777;
            bsk_sensor_st_t r;
            if (s % 32 == 0) {                          /* the commands read back every 32, the fake sensor keeps 64 */
                size_t nc = 0;
                uint8_t bad = 0;
                if ((word || s) && !commands_ok(&nc, &bad)) {
                    printf("FAILURE P11 commands: %02X received\n", bad);
                    wrong++;
                }
                ncmd += nc;
                sht40_sim_reset();
            }
            sht40_sim_signals(st, srh);
            r = sht_measure(&tc, &rhc);
            if (r != BSK_SENSOR_OK || tc != t_expected(st) || rhc != rh_expected(srh)) {
                if (wrong++ < 10)
                    printf("FAILURE P11 value: S_T=%u S_RH=%u -> st=%d t=%ld rh=%ld; expected %ld, %ld\n", st, srh, (int)r,
                           (long)tc, (long)rhc, t_expected(st), rh_expected(srh));
            }
        }
    {
        size_t nc;
        uint8_t bad = 0;
        if (!commands_ok(&nc, &bad)) {
            printf("FAILURE P11 commands: %02X received\n", bad);
            wrong++;
        }
        ncmd += nc;
        printf("SUMMARY sht40 words: 131072 measurements (65536 S_T, 65536 S_RH), %lu mismatch(es), %zu commands received\n", wrong, ncmd);
    }
    return wrong ? 1 : 0;
}

/* ─────────────────────────── the generator ─────────────────────────── */

static uint16_t signal(fz_rng_t *r, bool hum)
{
    /* the edges: 0, 65535; T = 0 °C (S = 16852), 60 °C (39321), -45 and 130; RH = 0 % (3146) and 100 % (55050) */
    static const uint16_t BT[] = {0, 1, 16851, 16852, 16853, 39320, 39321, 39322, 65534, 65535};
    static const uint16_t BH[] = {0, 1, 3145, 3146, 3147, 55049, 55050, 55051, 65534, 65535};
    if (fz_chance(r, 1, 2)) return (hum ? BH : BT)[fz_below(r, 10)];
    return (uint16_t)fz_next(r);
}

size_t fz_gen(fz_rng_t *r, uint8_t *out, size_t cap)
{
    uint32_t nl = 1 + fz_below(r, 12);
    size_t n = 0;
    for (uint32_t k = 0; k < nl && n + 8 <= cap; k++) {
        uint16_t st = signal(r, false), srh = signal(r, true), dt;
        uint8_t f = 0;
        if (fz_chance(r, 1, 8)) f |= 1;
        if (fz_chance(r, 1, 2)) f |= 2;
        if (fz_chance(r, 1, 6)) f |= 4;
        if (fz_chance(r, 1, 10)) f |= 8;
        dt = fz_chance(r, 1, 3) ? (uint16_t)(1999 + fz_below(r, 3)) : (uint16_t)fz_below(r, 6000);
        out[n] = (uint8_t)st;
        out[n + 1] = (uint8_t)(st >> 8);
        out[n + 2] = (uint8_t)srh;
        out[n + 3] = (uint8_t)(srh >> 8);
        out[n + 4] = f;
        out[n + 5] = (uint8_t)(fz_chance(r, 1, 4) ? fz_below(r, 4) : 0);
        out[n + 6] = (uint8_t)dt;
        out[n + 7] = (uint8_t)(dt >> 8);
        n += 8;
    }
    return n;
}
