/* The bench shared by the replay and the fault tests, a host test tool over bsk_phy.h (sim/phy_sim.c) and a fake lens
 * (sim/lens_sim.h).
 *
 * It plays the board, nothing more: it transmits frames through bsk_phy_send, can transmit the 0x03/0x04 pair on every
 * VD edge (the loop, 7_Docs/E-Mount/protocol.md § 6.2), and records everything PHY reports: frames, errors, LENS_CS
 * levels. It concludes nothing: the tests do.
 *
 * `full:<line>` cites a line of 4_Firmware/traces/sy135-2026-09-20-full.txt, frozen captured data. */
#ifndef BENCH_H
#define BENCH_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "bsk_phy.h"
#include "lens_sim.h"

/* Ring log: entry i (numbered from bench_init) is BENCH_EV(i) while i >= n - BENCH_LOG_CAP; an older search starts at
 * the oldest kept. */
#define BENCH_LOG_CAP 16384u
#define BENCH_EV(i) (g_bench.ev[(size_t)(i) % BENCH_LOG_CAP])
#define BENCH_SENT(i) (g_bench.sent[(size_t)(i) % BENCH_LOG_CAP])

typedef struct {
    bsk_phy_event_kind_t kind;
    uint64_t             t;
    bsk_frame_t          frame;   /* BSK_PHY_FRAME */
    bsk_err_t            err;     /* BSK_PHY_ERROR */
    bool                 level;   /* BSK_PHY_LENS_CS; BSK_PHY_PRESENCE: true = present */
} bench_ev_t;

typedef struct {
    uint64_t    t;
    bsk_frame_t frame;
} bench_sent_t;

typedef struct {
    bench_ev_t ev[BENCH_LOG_CAP];
    size_t     n;
    bench_sent_t sent[BENCH_LOG_CAP];   /* what the board transmitted, at the time the transmission was requested */
    size_t     n_sent;
    bool       loop;             /* the 0x03/0x04 pair goes out on every VD edge */
    uint8_t    m03[64], m04[64];
    size_t     n03, n04;
    uint8_t    seq;              /* sequence of the board's class 1 frames */
    bsk_phy_raw_t raw;           /* the rejected bytes of the last BSK_PHY_ERROR recorded */
} bench_t;

extern bench_t g_bench;

/* The fake lens, which the caller initialised unpowered (l135_init, lstd_init), advanced to t0; clock at t0, log
 * empty, loop stopped, default pair. */
void bench_init(lens_sim_t lens, uint64_t t0);

/* The loop's pair. By default, the 0x03 of full:67 without the 0x2F that follows it (the board's send allowlist does
 * not admit it: components/bench_core/bench_core.c) and the 0x04 of full:68, as traced. */
void bench_loop_msgs(const uint8_t *m03, size_t n03, const uint8_t *m04, size_t n04);
void bench_loop(bool on);

/* Advances everything up to t, recording each event; transmits the pair on VD edges. */
void bench_run(uint64_t t);
void bench_run_for(uint64_t us);

/* A board frame: class 2 and the board's sequence for a request, class 1 in the loop. */
void bench_send(uint8_t cls, const uint8_t *msg, size_t n);

/* First frame received from log entry `from` whose first sub-message is `type` (and, for 0x40, whose next two
 * bytes are main/sub if main != 0). -1 otherwise. */
long bench_find(size_t from, uint8_t type, uint8_t main, uint8_t sub);
size_t bench_count(size_t from, uint8_t type);
size_t bench_count_kind(size_t from, bsk_phy_event_kind_t kind);

#endif
