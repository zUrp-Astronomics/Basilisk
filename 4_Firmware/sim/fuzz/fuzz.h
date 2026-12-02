/* The common driver of the fuzzing bench (README.md alongside): a seeded generator of the bench's own, the campaign,
 * the replay of a stored case, its reduction. Each harness (fuzz_<target>.c) supplies its target, its generator and
 * its checks; the driver supplies main(), or, built with -DFZ_LIBFUZZER, LLVMFuzzerTestOneInput, which plays the same
 * target under the same checks (fuzz.c).
 *
 * A case is a byte sequence: the expanded input the target reads (stream bytes, operations, a memory image), never a
 * seed. It therefore replays as is, even after the generator changes. Nothing here reads the wall clock or rand(): the
 * generator is the splitmix64 below, each target's time is virtual. The only wall-clock read is the throughput of a
 * campaign, printed, never an input.
 *
 * A target is judged by its checks (FZ_CHECKS): each names the property it holds (`prop`), its place (`name`) and its
 * source, the rule it holds and where that rule is written. The first failing check stops the case. Sanitizer errors
 * (P1) and the duration guard (P2) stop the process: the current case is then written before exit. The properties,
 * true whatever the input:
 *
 *   P1   no undefined behaviour, no overflow (the sanitizers; a read beyond a frame's len, which ASan does not see in
 *        an array of a structure, by a counter-oracle)
 *   P2   no blocking: every call returns, within a bounded number of events, steps or clock ticks
 *   P3   the session is always in one of its eight states, takes only the transitions of its table, enters FAULT
 *        only on E_LOST or E_HOME_FAILED, and a start-up or a resume ends
 *   P4   no invalid value published: an unknown field is published unknown, never as valid
 *   P5   no frame emitted outside what bench_core admits (CLAUDE.md § Prohibitions)
 *   P6   the journal stays bounded, its lines fit their buffer, and nothing is written with the log off
 *   P7   a powered rail is cut only by a safety (D2) or a command (p0, b)
 *   P8   the NVS is written only on a user gesture (js, jx, the long press of the barrel button)
 *   P9   reception reports each received byte once, and how the stream is split does not change what it reports
 *   P10  each host line receives a reply of the form PROTOCOL.md § 1 sets
 *   P11  the sensor returns only values of the contract, and receives only the measurement and reset commands
 *
 * The other identifiers name a contract outside these eleven: ACK (the acknowledgements of bsk_session_command),
 * ORDER (the reply that ends a request is the reply to it), CONTRACT (an internal function's precondition), DELAY
 * (a minimum delay of the start-up sequence), PRESENCE (a rail powers on only with D2 present), DEFERRED (a deferred
 * reply is bounded), B4 (what a host line submits to the session). */
#ifndef FUZZ_H
#define FUZZ_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

typedef struct {
    uint64_t s;
} fz_rng_t;

uint64_t fz_next(fz_rng_t *r);
uint32_t fz_below(fz_rng_t *r, uint32_t n);            /* in 0..n-1, n >= 1 */
bool     fz_chance(fz_rng_t *r, uint32_t num, uint32_t den);
void     fz_seed(fz_rng_t *r, uint64_t seed, uint64_t i);

/* A check: the property it holds, its name (the place, for reduction) and its source. */
typedef struct {
    const char *prop;
    const char *name;
    const char *source;
} fz_check_t;

/* A case's context: the first failed check (-1: none) and its explanation; `trace` non-null on replay, where the
 * target writes what it observes (fz_tr). */
typedef struct {
    int   check;
    char  why[400];
    FILE *trace;
} fz_ctx_t;

/* What each harness defines. */
extern const char       FZ_TARGET[];
extern const fz_check_t FZ_CHECKS[];
extern const size_t     FZ_N_CHECKS;
extern const size_t     FZ_CAP;                         /* maximum case size */
size_t fz_gen(fz_rng_t *r, uint8_t *out, size_t cap);   /* one case; returns its length */
void   fz_run(fz_ctx_t *c, const uint8_t *d, size_t n); /* plays the case; all target state reset first */
/* A harness-specific command (an enumeration), `argv[0]` its name: returns the exit code, or -1 if it does not exist.
 * A harness without commands returns -1. */
int    fz_cmd(int argc, char **argv);
/* Optional: what a harness adds to a campaign summary (fuzz_session: coverage of deep states). A harness that does
 * not define it prints only the driver's summary. */
void   fz_summary(void) __attribute__((weak));
/* Optional: a case made of a FZ_HEADER-byte header then FZ_GRAIN-byte events, whose first FZ_NEUTRAL bytes are the
 * wait (fuzz_session); reduction then removes whole events, at most FZ_TRIES tries. A harness that defines FZ_GRAIN
 * defines all four. */
extern const size_t   FZ_HEADER __attribute__((weak));
extern const size_t   FZ_GRAIN __attribute__((weak));
extern const size_t   FZ_NEUTRAL __attribute__((weak));
extern const unsigned FZ_TRIES __attribute__((weak));

/* Fails `check` (unless a check already failed): returns true, for `if (cond && fz_fail(...)) return;`. */
bool fz_fail(fz_ctx_t *c, int check, const char *fmt, ...) __attribute__((format(printf, 3, 4)));
void fz_tr(fz_ctx_t *c, const char *fmt, ...) __attribute__((format(printf, 2, 3)));

/* The current case, written under `dir` if the process dies (sanitizer, duration guard), named
 * P1-sanitizer-g<seed>-<i>.bin or P2-guard-g<seed>-<i>.bin, and the line saying so printed: the campaign sets it;
 * `dir` NULL, nothing written. */
void fz_on_death(const char *dir, uint64_t seed, uint64_t i, const uint8_t *d, size_t n);

#endif
