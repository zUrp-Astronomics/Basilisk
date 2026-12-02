/* The sensor target, second half: `z` and `:GT#` (components/host/host.c, climate, condensation, moon_temperature),
 * read through bsk_host_line, on a measurement the harness gives (bsk_sensor_read, like test_host). Properties P1 (the
 * sanitizers), P2, P10 and P11. The first half, sht40.c against the fake sensor, is fuzz_sht40.c.
 *
 * The reachable pairs: sht40.c only gives t_c = -4500 + round(17500 S_T / 65535), i.e. every integer from -4500 to
 * 13000, and rh_c clamped to 0..10000, i.e. every integer from 0 to 10000 (bsk_sensor.h): 17501 × 10001 pairs, all
 * enumerated by the harness command `pairs <t_from> <t_to>` (in temperature slices, to share them between processes),
 * plus each unknown outcome (NONE, NACK, CRC, BUS, STALE).
 *
 * The oracle is written here, without the code under test, from 7_Docs/PROTOCOL.md:
 *   - `z` (§ 2): `-` alone when the measurement is unknown; otherwise `<°C> <%RH> <threshold>`, two decimals,
 *     the sign apart; the threshold `-` when undefined (humidity at 0, air above 60 °C, frost point below -65 °C),
 *     otherwise the dew point (positive or zero) or frost point (negative) of the WMO CIMO guide (WMO-No. 8, part I,
 *     chap. 4, annex 4.B), computed here in long double; a gap of at most half a hundredth, plus 1e-6, is allowed (the
 *     rounding);
 *   - `:GT#` (§ 4): the temperature in half degrees rounded to nearest, in 16-bit signed hexadecimal,
 *     4 digits and `#`; `0000#` while it is unknown. An exact half unit (t_c ≡ 25 mod 50) admits both neighbours:
 *     PROTOCOL.md does not say how it rounds;
 *   - both: one reply per line, `\n` after `z`, nothing after `:GT#` (§ 1, rule 1; § 4), within BSK_HOST_REPLY_MAX.
 *
 * A case: a sequence of measurements, 9 bytes each: the outcome (modulo 6), t_c (4 bytes, brought into -4500..13000),
 * rh_c (4 bytes, brought into 0..10000). */
#define _POSIX_C_SOURCE 200809L

#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "bsk_host.h"
#include "bsk_journal.h"
#include "bsk_sensor.h"
#include "bsk_session.h"
#include "fuzz.h"
#include "../test/phy_script.h"
#include "store_sim.h"

const char   FZ_TARGET[] = "climate";
const size_t FZ_CAP = 9000;

enum { C_Z_FORM, C_Z_MEASURE, C_Z_THRESHOLD, C_GT, C_END, C_N };

const fz_check_t FZ_CHECKS[] = {
    [C_Z_FORM] = {"P10", "z_form", "PROTOCOL.md § 2, `z`: `-` alone when the measurement is unknown, never a number; otherwise "
                                     "three fields separated by a space"},
    [C_Z_MEASURE] = {"P11", "z_measure", "PROTOCOL.md § 2, `z`: the temperature and humidity of the measurement, two decimals, the "
                                       "sign separate"},
    [C_Z_THRESHOLD] = {"P11", "z_threshold", "PROTOCOL.md § 2, `z`: the threshold `-` when it is not defined, otherwise the WMO dew point "
                                     "or frost point (WMO-No. 8, annex 4.B), rounded to the hundredth"},
    [C_GT] = {"P11", "gt", "PROTOCOL.md § 4, `:GT#`: half-degrees rounded to nearest, signed 16-bit hexadecimal, "
                           "`0000#` unknown"},
    [C_END] = {"P10", "end", "PROTOCOL.md § 1, rule 1 and § 4: `\\n` after `z`, no line end after `:GT#`, the "
                             "reply within BSK_HOST_REPLY_MAX"},
};
const size_t FZ_N_CHECKS = C_N;

/* ─────────────────────────── the given measurement ─────────────────────────── */

static bsk_sensor_t meas;

void bsk_sensor_read(bsk_sensor_t *v) { *v = meas; }

static bool ready;

static void boot_host(void)
{
    static bsk_session_params_t p;
    if (ready) return;
    ps_init(1000000u);
    bsk_session_params_default(&p);
    store_sim_reset();
    bsk_session_init(&p);
    bsk_host_init("1.3", "poweron", ps_now);
    ready = true;
}

/* ─────────────────────────── the oracle ─────────────────────────── */

/* The WMO threshold, in °C: defined (true) or not; `edge` true when the value is within 1e-9 of the -65 °C limit. */
static bool threshold(long t_c, long rh_c, long double *x, bool *edge)
{
    long double t = t_c / 100.0L, l;
    *edge = false;
    if (rh_c == 0 || t_c > 6000) return false;
    l = logl(rh_c / 10000.0L) + 17.62L * t / (243.12L + t);
    *x = l >= 0 ? 243.12L * l / (17.62L - l) : 272.62L * l / (22.46L - l);
    *edge = fabsl(*x + 65.0L) < 1e-9L;
    return *x >= -65.0L;
}

/* A number `[-]<integer>.<two digits>` read in hundredths from `s`; returns its end, NULL if the form is not there. */
static const char *hundredths(const char *s, long *v)
{
    bool neg = *s == '-';
    long e = 0;
    const char *p = s + neg;
    if (*p < '0' || *p > '9') return NULL;
    while (*p >= '0' && *p <= '9') e = e * 10 + (*p++ - '0');
    if (p[0] != '.' || p[1] < '0' || p[1] > '9' || p[2] < '0' || p[2] > '9') return NULL;
    *v = e * 100 + (p[1] - '0') * 10 + (p[2] - '0');
    if (neg) *v = -*v;
    return p + 3;
}

/* `z` and `:GT#` for the current measurement; returns false at the first discrepancy. */
static bool judge(fz_ctx_t *c)
{
    static char out[BSK_HOST_REPLY_MAX];
    const char *end = bsk_host_line("z", out, sizeof out);
    bool ok = meas.st == BSK_SENSOR_OK;
    long t, rh, s;
    const char *p;
    if (strcmp(end, "\n") || strlen(out) >= BSK_HOST_REPLY_MAX)
        return !fz_fail(c, C_END, "z: line end '%s', reply of %zu bytes", end, strlen(out));
    if (!ok) {
        if (strcmp(out, "-")) return !fz_fail(c, C_Z_FORM, "z: outcome %d, reply '%s'", (int)meas.st, out);
    } else {
        p = hundredths(out, &t);
        if (!p || *p != ' ' || !(p = hundredths(p + 1, &rh)) || *p != ' ')
            return !fz_fail(c, C_Z_FORM, "z: t=%ld rh=%ld, reply '%s'", (long)meas.t_c, (long)meas.rh_c, out);
        {
            char expected[64];                          /* the sign only below 0, two decimals (PROTOCOL.md § 2) */
            long a = labs((long)meas.t_c);
            int k = snprintf(expected, sizeof expected, "%s%ld.%02ld %ld.%02ld ", meas.t_c < 0 ? "-" : "", a / 100, a % 100,
                             (long)meas.rh_c / 100, (long)meas.rh_c % 100);
            if (t != meas.t_c || rh != meas.rh_c || strncmp(out, expected, (size_t)k))
                return !fz_fail(c, C_Z_MEASURE, "z: t=%ld rh=%ld, reply '%s', expected '%s…'", (long)meas.t_c,
                                (long)meas.rh_c, out, expected);
        }
        {
            long double x = 0;
            bool edge, def = threshold(meas.t_c, meas.rh_c, &x, &edge);
            p++;
            if (!strcmp(p, "-")) {
                if (def && !edge)
                    return !fz_fail(c, C_Z_THRESHOLD, "z: t=%ld rh=%ld, threshold `-`, expected %.4Lf", (long)meas.t_c,
                                    (long)meas.rh_c, x);
            } else if (!(p = hundredths(p, &s)) || *p) {
                return !fz_fail(c, C_Z_FORM, "z: t=%ld rh=%ld, reply '%s'", (long)meas.t_c, (long)meas.rh_c, out);
            } else if (!def && !edge) {
                return !fz_fail(c, C_Z_THRESHOLD, "z: t=%ld rh=%ld, threshold %ld hundredths, not defined", (long)meas.t_c,
                                (long)meas.rh_c, s);
            } else if (def && fabsl((long double)s - 100.0L * x) > 0.5L + 1e-6L) {
                return !fz_fail(c, C_Z_THRESHOLD, "z: t=%ld rh=%ld, threshold %ld hundredths, expected %.4Lf", (long)meas.t_c,
                                (long)meas.rh_c, s, 100.0L * x);
            }
        }
    }
    end = bsk_host_line(":GT", out, sizeof out);
    if (strcmp(end, "") || strlen(out) != 5 || out[4] != '#')
        return !fz_fail(c, C_END, ":GT#: end '%s', reply '%s'", end, out);
    {
        char *e;
        long v = strtol(out, &e, 16);
        if (e != out + 4) return !fz_fail(c, C_GT, ":GT#: reply '%s'", out);
        if (v >= 0x8000) v -= 0x10000;
        if (!ok) {
            if (v != 0) return !fz_fail(c, C_GT, ":GT#: outcome %d, reply '%s'", (int)meas.st, out);
        } else {
            long q = labs((long)meas.t_c), lo = q / 50, hi = (q + 49) / 50;
            long a = q % 50 == 25 ? lo : (q % 50 < 25 ? lo : hi), b = q % 50 == 25 ? hi : a;
            if (meas.t_c < 0) {
                a = -a;
                b = -b;
            }
            if (v != a && v != b) return !fz_fail(c, C_GT, ":GT#: t=%ld, reply '%s' (%ld), expected %ld", (long)meas.t_c, out, v, a);
        }
    }
    return true;
}

/* ─────────────────────────── the campaign ─────────────────────────── */

static uint8_t at(const uint8_t *d, size_t n, size_t i) { return i < n ? d[i] : 0; }

void fz_run(fz_ctx_t *c, const uint8_t *d, size_t n)
{
    boot_host();
    for (size_t i = 0, k = 0; i < n && c->check < 0; i += 9, k++) {
        uint32_t t = 0, rh = 0;
        for (int j = 0; j < 4; j++) {
            t |= (uint32_t)at(d, n, i + 1 + (size_t)j) << 8 * j;
            rh |= (uint32_t)at(d, n, i + 5 + (size_t)j) << 8 * j;
        }
        meas.st = (bsk_sensor_st_t)(at(d, n, i) % 6u);
        meas.t_c = meas.st == BSK_SENSOR_OK ? (int32_t)(t % 17501u) - 4500 : 0;
        meas.rh_c = meas.st == BSK_SENSOR_OK ? (int32_t)(rh % 10001u) : 0;
        fz_tr(c, "measurement %zu: outcome %d t=%ld rh=%ld", k, (int)meas.st, (long)meas.t_c, (long)meas.rh_c);
        if (!judge(c)) return;
    }
}

size_t fz_gen(fz_rng_t *r, uint8_t *out, size_t cap)
{
    static const int32_t BT[] = {-4500, -4499, -101, -100, -99, -51, -50, -49, -26, -25, -24, -1, 0, 1, 24, 25, 26, 49,
                                 50, 51, 99, 100, 5999, 6000, 6001, 12999, 13000};
    static const int32_t BH[] = {0, 1, 2, 99, 100, 101, 9999, 10000};
    uint32_t nm = 1 + fz_below(r, 64);
    size_t n = 0;
    for (uint32_t k = 0; k < nm && n + 9 <= cap; k++) {
        int32_t t = fz_chance(r, 1, 3) ? BT[fz_below(r, sizeof BT / sizeof BT[0])] : -4500 + (int32_t)fz_below(r, 17501);
        int32_t rh = fz_chance(r, 1, 3) ? BH[fz_below(r, sizeof BH / sizeof BH[0])] : (int32_t)fz_below(r, 10001);
        uint32_t ut = (uint32_t)(t + 4500), urh = (uint32_t)rh;
        out[n] = (uint8_t)(fz_chance(r, 5, 6) ? BSK_SENSOR_OK : fz_below(r, 6));
        for (int j = 0; j < 4; j++) {
            out[n + 1 + (size_t)j] = (uint8_t)(ut >> 8 * j);
            out[n + 5 + (size_t)j] = (uint8_t)(urh >> 8 * j);
        }
        n += 9;
    }
    return n;
}

/* ─────────────────────────── the enumeration ─────────────────────────── */

int fz_cmd(int argc, char **argv)
{
    fz_ctx_t c = {.check = -1};
    long from, a;
    unsigned long long count = 0;
    if (argc != 3 || strcmp(argv[0], "pairs")) return -1;
    from = strtol(argv[1], NULL, 10);
    a = strtol(argv[2], NULL, 10);
    if (from < -4500 || a > 13000 || from > a) {
        fprintf(stderr, "pairs <t_from> <t_to>, in -4500..13000\n");
        return 2;
    }
    boot_host();
    for (int st = 0; st <= BSK_SENSOR_STALE && c.check < 0; st++) {      /* each unknown outcome, once */
        if (st == BSK_SENSOR_OK) continue;
        meas = (bsk_sensor_t){.st = (bsk_sensor_st_t)st};
        (void)judge(&c);
        count++;
    }
    for (long t = from; t <= a && c.check < 0; t++)
        for (long rh = 0; rh <= 10000 && c.check < 0; rh++) {
            meas = (bsk_sensor_t){.st = BSK_SENSOR_OK, .t_c = (int32_t)t, .rh_c = (int32_t)rh};
            (void)judge(&c);
            count++;
        }
    if (c.check >= 0) printf("FAILURE %s %s: %s\n", FZ_CHECKS[c.check].prop, FZ_CHECKS[c.check].name, c.why);
    printf("SUMMARY climate pairs %ld..%ld: %llu measurements judged (z and :GT#), %s\n", from, a, count, c.check < 0 ? "no mismatch" : "one mismatch");
    return c.check < 0 ? 0 : 1;
}
