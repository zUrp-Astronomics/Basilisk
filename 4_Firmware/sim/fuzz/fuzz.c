/* The common driver of the fuzzing bench (fuzz.h; the commands: README.md).
 *
 *   <harness> campaign <seed> <n> <dir>    n cases drawn from the seed; the first failure of each check is reduced
 *                                          and stored in <dir>, named by its property; the summary printed
 *   <harness> replay <case>                plays the case, prints what the target observes, then its verdict; exits
 *                                          1 if it fails
 *   <harness> reduce <case> <out>          reduces the case while the same check fails
 *   <harness> write <seed> <i> <out>       writes the seed's i-th case without playing it
 *   <harness> first <seed> <n> [<p> <v>]   the seed's cases up to the first failure (of check <p> <v> if given), its
 *                                          verdict printed (bites)
 *   <harness> <own command> ...            fz_cmd (an enumeration)
 *
 * Reduction plays each try in a child process (fork): a sanitizer error (P1) or the duration guard (P2) kills the try
 * without killing the reduction, and a try is kept when its child exits on the same check.
 *
 * Built with -DFZ_LIBFUZZER (clang -fsanitize=fuzzer: fuzz.sh libfuzzer), the driver supplies neither main nor the
 * commands, which libFuzzer replaces: it supplies LLVMFuzzerTestOneInput, which plays the case through the same
 * fz_run and judges it by the same FZ_CHECKS. A failure prints its verdict and calls abort(), which libFuzzer treats
 * as a crash (case written, campaign stopped). The duration guard (P2) is then libFuzzer's -timeout option, death by a
 * sanitizer (P1) its own. */
#define _POSIX_C_SOURCE 200809L

#include "fuzz.h"

#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdarg.h>
#include <stdlib.h>
#include <string.h>
#include <sys/time.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#if defined(__SANITIZE_ADDRESS__)
#include <sanitizer/common_interface_defs.h>
#endif

/* A case's duration guard, in seconds of process CPU time (P2: every call returns); -DFZ_GUARD_S changes it. CPU
 * time, not the wall clock: a loaded machine slows a case without it looping, and a case's verdict does not
 * depend on machine load. */
#ifndef FZ_GUARD_S
#define FZ_GUARD_S 10
#endif
#define TEXT_(x) #x
#define TEXT(x)  TEXT_(x)

#define EXIT_GUARD 98
#define EXIT_SAN   99
#define EXIT_CHECK 10                                  /* + the check index */
#define TRIES_MAX 4000u                                /* tries of one reduction */

/* ─────────────────────────── the generator: splitmix64 ─────────────────────────── */

uint64_t fz_next(fz_rng_t *r)
{
    uint64_t z = (r->s += 0x9E3779B97F4A7C15ull);
    z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ull;
    z = (z ^ (z >> 27)) * 0x94D049BB133111EBull;
    return z ^ (z >> 31);
}

uint32_t fz_below(fz_rng_t *r, uint32_t n) { return (uint32_t)(fz_next(r) % n); }

bool fz_chance(fz_rng_t *r, uint32_t num, uint32_t den) { return fz_below(r, den) < num; }

void fz_seed(fz_rng_t *r, uint64_t seed, uint64_t i)
{
    r->s = seed * 0xD1B54A32D192ED03ull ^ (i + 1) * 0x9E3779B97F4A7C15ull;
    (void)fz_next(r);
}

/* ─────────────────────────── verdicts ─────────────────────────── */

bool fz_fail(fz_ctx_t *c, int check, const char *fmt, ...)
{
    va_list ap;
    if (c->check >= 0) return true;
    c->check = check;
    va_start(ap, fmt);
    vsnprintf(c->why, sizeof c->why, fmt, ap);
    va_end(ap);
    return true;
}

void fz_tr(fz_ctx_t *c, const char *fmt, ...)
{
    va_list ap;
    if (!c->trace) return;
    va_start(ap, fmt);
    vfprintf(c->trace, fmt, ap);
    va_end(ap);
    fputc('\n', c->trace);
}

#ifdef FZ_LIBFUZZER
/* ─────────────────────────── libFuzzer ─────────────────────────── */

static unsigned long long played;

static void summary_lf(void) { fprintf(stderr, "SUMMARY libFuzzer %s: %llu cases played\n", FZ_TARGET, played); }

int LLVMFuzzerInitialize(int *argc, char ***argv);
int LLVMFuzzerInitialize(int *argc, char ***argv)
{
    (void)argc;
    (void)argv;
    atexit(summary_lf);
    return 0;
}

int LLVMFuzzerTestOneInput(const uint8_t *d, size_t n);
int LLVMFuzzerTestOneInput(const uint8_t *d, size_t n)
{
    fz_ctx_t c = {.check = -1};
    if (n > FZ_CAP) return -1;                         /* the gcc driver would not read it back (read_file): kept out of the corpus */
    played++;
    fz_run(&c, d, n);
    if (c.check < 0) return 0;
    fprintf(stderr, "FAILURE %s %s (%s): %s\n", FZ_CHECKS[c.check].prop, FZ_CHECKS[c.check].name, FZ_CHECKS[c.check].source,
            c.why);
    abort();
}

#else
/* ─────────────────────────── process death ─────────────────────────── */

static char        dump_san[600], dump_guard[600], death[200];  /* death: the line the campaign prints when dying */
static const uint8_t *dump_d;
static size_t      dump_n;

static void dump_to(const char *path)
{
    int fd;
    if (!path[0] || !dump_d) return;
    fd = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (fd < 0) return;
    (void)!write(fd, dump_d, dump_n);
    close(fd);
}

static void on_alarm(int sig)
{
    static const char m[] = "FAILURE P2 guard: the case does not return control within " TEXT(FZ_GUARD_S) " s of CPU time\n";
    (void)sig;
    (void)!write(1, m, sizeof m - 1);
    (void)!write(1, death, strlen(death));
    dump_to(dump_guard);
    _exit(EXIT_GUARD);
}

#if defined(__SANITIZE_ADDRESS__)
static void on_san(void)
{
    static const char m[] = "FAILURE P1 sanitizer: its report on stderr\n";
    (void)!write(1, m, sizeof m - 1);
    (void)!write(1, death, strlen(death));
    dump_to(dump_san);
    _exit(EXIT_SAN);
}
#endif

void fz_on_death(const char *dir, uint64_t seed, uint64_t i, const uint8_t *d, size_t n)
{
    dump_d = d;
    dump_n = n;
    dump_san[0] = dump_guard[0] = death[0] = '\0';
    if (!dir) return;
    snprintf(dump_san, sizeof dump_san, "%s/P1-sanitizer-g%llu-%llu.bin", dir, (unsigned long long)seed,
             (unsigned long long)i);
    snprintf(dump_guard, sizeof dump_guard, "%s/P2-guard-g%llu-%llu.bin", dir, (unsigned long long)seed,
             (unsigned long long)i);
    snprintf(death, sizeof death, "   case %llu of seed %llu, written unreduced; SUMMARY %s seed=%llu interrupted: %llu cases played\n",
             (unsigned long long)i, (unsigned long long)seed, FZ_TARGET, (unsigned long long)seed, (unsigned long long)i);
}

static void arm(void)
{
    struct sigaction sa;
    memset(&sa, 0, sizeof sa);
    sa.sa_handler = on_alarm;
    sigaction(SIGPROF, &sa, NULL);
#if defined(__SANITIZE_ADDRESS__)
    __sanitizer_set_death_callback(on_san);
#endif
}

/* ─────────────────────────── files ─────────────────────────── */

static uint8_t *read_file(const char *path, size_t *n)
{
    FILE *f = fopen(path, "rb");
    uint8_t *b = malloc(FZ_CAP + 1);
    if (!f || !b) {
        fprintf(stderr, "%s: unreadable (%s)\n", path, strerror(errno));
        exit(2);
    }
    *n = fread(b, 1, FZ_CAP + 1, f);
    fclose(f);
    if (*n > FZ_CAP) {
        fprintf(stderr, "%s: more than %zu bytes\n", path, FZ_CAP);
        exit(2);
    }
    return b;
}

static void write_file(const char *path, const uint8_t *d, size_t n)
{
    FILE *f = fopen(path, "wb");
    if (!f || fwrite(d, 1, n, f) != n || fclose(f)) {
        fprintf(stderr, "%s: cannot write\n", path);
        exit(2);
    }
}

/* ─────────────────────────── one case ─────────────────────────── */

/* Arms the guard for `s` CPU seconds (0: disarmed); on expiry, SIGPROF (on_alarm). */
static void guard(unsigned s)
{
    struct itimerval v;
    memset(&v, 0, sizeof v);
    v.it_value.tv_sec = s;
    setitimer(ITIMER_PROF, &v, NULL);
}

static fz_ctx_t play(const uint8_t *d, size_t n, FILE *trace)
{
    fz_ctx_t c = {.check = -1, .trace = trace};
    guard(FZ_GUARD_S);
    fz_run(&c, d, n);
    guard(0);
    return c;
}

/* A try's verdict in a child: 0 pass, EXIT_CHECK + check, EXIT_GUARD, EXIT_SAN, 200 + signal. */
static int child_verdict(const uint8_t *d, size_t n)
{
    int st;
    pid_t p;
    fflush(NULL);
    p = fork();
    if (p == 0) {
        int nul = open("/dev/null", O_WRONLY);
        fz_ctx_t c;
        if (nul >= 0) {
            dup2(nul, 1);
            dup2(nul, 2);
        }
        fz_on_death(NULL, 0, 0, d, n);
        c = play(d, n, NULL);
        _exit(c.check < 0 ? 0 : EXIT_CHECK + c.check);
    }
    if (p < 0 || waitpid(p, &st, 0) != p) return -1;
    if (WIFEXITED(st)) return WEXITSTATUS(st);
    return 200 + WTERMSIG(st);
}

/* Cuts the case to the shortest prefix that still fails, removes chunks (halves, quarters... down to one byte), then
 * zeroes bytes, while the verdict stays `v`: the same check, at the same place. Returns the reduced length. Prefixes
 * are not monotonic in general (a shorter prefix may fail differently): the bisection keeps only verified lengths, at
 * worst it reduces nothing. */
static size_t reduce_bytes(uint8_t *d, size_t n, int v)
{
    uint8_t *t = malloc(FZ_CAP);
    unsigned tries = 0;
    bool progress = true;
    if (!t) exit(2);
    {                                                  /* shortest prefix still failing, by bisection */
        size_t lo = 0, hi = n;                         /* hi fails; lo does not (the empty case passes, or is assumed to) */
        while (hi - lo > 1 && tries < TRIES_MAX) {
            size_t m = lo + (hi - lo) / 2;
            tries++;
            if (child_verdict(d, m) == v) hi = m;
            else lo = m;
        }
        n = hi;
    }
    while (progress && tries < TRIES_MAX) {
        progress = false;
        for (size_t k = n / 2 ? n / 2 : 1; k >= 1 && tries < TRIES_MAX; k /= 2) {
            for (size_t a = 0; a + k <= n && tries < TRIES_MAX;) {
                memcpy(t, d, a);
                memcpy(t + a, d + a + k, n - a - k);
                tries++;
                if (child_verdict(t, n - k) == v) {
                    memcpy(d, t, n - k);
                    n -= k;
                    progress = true;
                } else {
                    a += k;
                }
            }
            if (k == 1) break;
        }
    }
    for (size_t a = 0; a < n && tries < TRIES_MAX; a++) {
        uint8_t o = d[a];
        if (!o) continue;
        d[a] = 0;
        tries++;
        if (child_verdict(d, n) != v) d[a] = o;
    }
    free(t);
    return n;
}

/* Reduction of a case made of events (FZ_GRAIN bytes after a FZ_HEADER-byte header; fuzz_session): the shortest
 * event prefix that still fails, then whole events removed (halves, quarters... down to one), then each neutralised
 * (its bytes after the first FZ_NEUTRAL zeroed: the wait kept, the operation turned into "nothing"), while the verdict
 * stays `v`, at most FZ_TRIES tries: a try costs a whole scenario here. */
static size_t reduce_ev(uint8_t *d, size_t n, int v)
{
    const size_t h = FZ_HEADER, g = FZ_GRAIN;
    uint8_t *t = malloc(FZ_CAP);
    unsigned tries = 0;
    size_t m = (n - h) / g;                            /* whole events */
    bool progress = true;
    if (!t) exit(2);
    {
        size_t lo = 0, hi = m;                         /* hi fails; lo does not (or is assumed not to) */
        while (hi - lo > 1 && tries < FZ_TRIES) {
            size_t mi = lo + (hi - lo) / 2;
            tries++;
            if (child_verdict(d, h + mi * g) == v) hi = mi;
            else lo = mi;
        }
        m = hi;
    }
    while (progress && tries < FZ_TRIES) {
        progress = false;
        for (size_t k = m / 2 ? m / 2 : 1; k >= 1 && tries < FZ_TRIES; k /= 2) {
            for (size_t a = 0; a + k <= m && tries < FZ_TRIES;) {
                memcpy(t, d, h + a * g);
                memcpy(t + h + a * g, d + h + (a + k) * g, (m - a - k) * g);
                tries++;
                if (child_verdict(t, h + (m - k) * g) == v) {
                    memcpy(d, t, h + (m - k) * g);
                    m -= k;
                    progress = true;
                } else {
                    a += k;
                }
            }
            if (k == 1) break;
        }
    }
    for (size_t a = 0; a < m && tries < FZ_TRIES && g <= 64; a++) {
        uint8_t *e = d + h + a * g, o[64];
        bool nul = true;
        for (size_t i = FZ_NEUTRAL; i < g; i++) nul = nul && !e[i];
        if (nul) continue;
        memcpy(o, e, g);
        memset(e + FZ_NEUTRAL, 0, g - FZ_NEUTRAL);
        tries++;
        if (child_verdict(d, h + m * g) != v) memcpy(e, o, g);
    }
    free(t);
    return h + m * g;
}

/* Reduces a case: by events if the harness declares them (FZ_GRAIN), by bytes otherwise. */
static size_t reduce(uint8_t *d, size_t n, int v)
{
    if (&FZ_GRAIN && FZ_GRAIN && n >= FZ_HEADER) return reduce_ev(d, n, v);
    return reduce_bytes(d, n, v);
}

static const char *verdict_name(int v, char *b, size_t cap)
{
    if (v == 0) snprintf(b, cap, "pass");
    else if (v == EXIT_GUARD) snprintf(b, cap, "P2 duration guard");
    else if (v == EXIT_SAN) snprintf(b, cap, "P1 sanitizer");
    else if (v >= EXIT_CHECK && (size_t)(v - EXIT_CHECK) < FZ_N_CHECKS)
        snprintf(b, cap, "%s %s", FZ_CHECKS[v - EXIT_CHECK].prop, FZ_CHECKS[v - EXIT_CHECK].name);
    else snprintf(b, cap, "issue %d", v);
    return b;
}

/* ─────────────────────────── commands ─────────────────────────── */

static double seconds(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec + (double)ts.tv_nsec / 1e9;
}

static int campaign(uint64_t seed, uint64_t n, const char *dir)
{
    uint8_t *d = malloc(FZ_CAP);
    unsigned *seen = calloc(FZ_N_CHECKS, sizeof *seen);
    uint64_t failures = 0;
    double t0 = seconds(), dt;
    if (!d || !seen) exit(2);
    for (uint64_t i = 0; i < n; i++) {
        fz_rng_t r;
        size_t len;
        fz_ctx_t c;
        fz_seed(&r, seed, i);
        len = fz_gen(&r, d, FZ_CAP);
        fz_on_death(dir, seed, i, d, len);
        c = play(d, len, NULL);
        if (c.check < 0) continue;
        failures++;
        if (seen[c.check]++) continue;
        {
            char path[600], b[120];
            size_t m;
            int v = child_verdict(d, len);
            printf("FAILURE %s %s: case %llu of seed %llu: %s\n", FZ_CHECKS[c.check].prop, FZ_CHECKS[c.check].name,
                   (unsigned long long)i, (unsigned long long)seed, c.why);
            if (v != EXIT_CHECK + c.check) {
                printf("   not reproduced in a child (%s): not stored\n", verdict_name(v, b, sizeof b));
                continue;
            }
            m = reduce(d, len, v);
            snprintf(path, sizeof path, "%s/%s-%s-g%llu-%llu.bin", dir, FZ_CHECKS[c.check].prop, FZ_CHECKS[c.check].name,
                     (unsigned long long)seed, (unsigned long long)i);
            write_file(path, d, m);
            printf("   reduced from %zu to %zu bytes: %s\n", len, m, path);
        }
    }
    dt = seconds() - t0;
    printf("SUMMARY %s seed=%llu cases=%llu failures=%llu duration_s=%.2f cases_per_s=%.0f\n", FZ_TARGET, (unsigned long long)seed,
           (unsigned long long)n, (unsigned long long)failures, dt, dt > 0 ? (double)n / dt : 0.0);
    for (size_t k = 0; k < FZ_N_CHECKS; k++)
        if (seen[k]) printf("   %s %s: %u cases\n", FZ_CHECKS[k].prop, FZ_CHECKS[k].name, seen[k]);
    if (fz_summary) fz_summary();
    free(d);
    free(seen);
    return 0;
}

/* Plays the seed's cases up to the first failing one (on check `prop` `name` if given; other failures are then
 * counted and skipped): its verdict printed, nothing stored or reduced. The bite command (fuzz.sh bite): a fault bites
 * as soon as a case sees it, without paying for the rest of the campaign, and without stumbling on a known finding of
 * the real code. */
static int first(uint64_t seed, uint64_t n, const char *prop, const char *name)
{
    uint64_t others = 0;
    uint8_t *d = malloc(FZ_CAP);
    if (!d) exit(2);
    for (uint64_t i = 0; i < n; i++) {
        fz_rng_t r;
        size_t len;
        fz_ctx_t c;
        fz_seed(&r, seed, i);
        len = fz_gen(&r, d, FZ_CAP);
        fz_on_death(NULL, 0, 0, d, len);
        c = play(d, len, NULL);
        if (c.check < 0) continue;
        if (prop && (strcmp(FZ_CHECKS[c.check].prop, prop) || strcmp(FZ_CHECKS[c.check].name, name))) {
            others++;
            continue;
        }
        printf("FAILURE %s %s: case %llu of seed %llu: %s\n", FZ_CHECKS[c.check].prop, FZ_CHECKS[c.check].name,
               (unsigned long long)i, (unsigned long long)seed, c.why);
        free(d);
        return 1;
    }
    printf("no failure%s%s%s in %llu cases of seed %llu (%llu other failures skipped)\n", prop ? " " : "",
           prop ? prop : "", prop ? " targeted" : "", (unsigned long long)n, (unsigned long long)seed,
           (unsigned long long)others);
    free(d);
    return 0;
}

static int replay(const char *path)
{
    size_t n;
    uint8_t *d = read_file(path, &n);
    fz_ctx_t c;
    fz_on_death(NULL, 0, 0, d, n);
    printf("replay %s: %zu bytes\n", FZ_TARGET, n);
    c = play(d, n, stdout);
    if (c.check < 0) printf("VERDICT pass\n");
    else printf("VERDICT FAILURE %s %s (%s): %s\n", FZ_CHECKS[c.check].prop, FZ_CHECKS[c.check].name, FZ_CHECKS[c.check].source,
                c.why);
    free(d);
    return c.check < 0 ? 0 : 1;
}

static int reduce_case(const char *path, const char *out_path)
{
    size_t n, m;
    uint8_t *d = read_file(path, &n);
    char b[120];
    int v = child_verdict(d, n);
    if (v == 0) {
        fprintf(stderr, "%s: the case passes, nothing to reduce\n", path);
        return 1;
    }
    m = reduce(d, n, v);
    write_file(out_path, d, m);
    printf("%s: %s, reduced from %zu to %zu bytes\n", out_path, verdict_name(v, b, sizeof b), n, m);
    free(d);
    return 0;
}

static int write_case(uint64_t seed, uint64_t i, const char *out_path)
{
    uint8_t *d = malloc(FZ_CAP);
    fz_rng_t r;
    size_t n;
    if (!d) exit(2);
    fz_seed(&r, seed, i);
    n = fz_gen(&r, d, FZ_CAP);
    write_file(out_path, d, n);
    free(d);
    return 0;
}

static uint64_t number(const char *s)
{
    char *e;
    unsigned long long v = strtoull(s, &e, 0);
    if (!*s || *e) {
        fprintf(stderr, "'%s' is not a number\n", s);
        exit(2);
    }
    return v;
}

int main(int argc, char **argv)
{
    int rc;
    setvbuf(stdout, NULL, _IOLBF, 0);
    arm();
    if (argc == 5 && !strcmp(argv[1], "campaign")) return campaign(number(argv[2]), number(argv[3]), argv[4]);
    if (argc == 3 && !strcmp(argv[1], "replay")) return replay(argv[2]);
    if (argc == 4 && !strcmp(argv[1], "reduce")) return reduce_case(argv[2], argv[3]);
    if (argc == 4 && !strcmp(argv[1], "first")) return first(number(argv[2]), number(argv[3]), NULL, NULL);
    if (argc == 6 && !strcmp(argv[1], "first")) return first(number(argv[2]), number(argv[3]), argv[4], argv[5]);
    if (argc == 5 && !strcmp(argv[1], "write")) return write_case(number(argv[2]), number(argv[3]), argv[4]);
    if (argc >= 2 && (rc = fz_cmd(argc - 1, argv + 1)) >= 0) return rc;
    fprintf(stderr, "usage: %s campaign <seed> <n> <dir> | replay <case> | reduce <case> <out> | write <seed> <i> "
                    "<out> | first <seed> <n> [<property> <check>] (and the harness commands, README.md)\n", argv[0]);
    return 2;
}
#endif
