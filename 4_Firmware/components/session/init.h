/* Private interface of the initialization sequence (init.c), called by session.c on the session
 * task: it chooses requests and retries, recognizes the lens and starts cyclic traffic. The
 * supervisor owns state transitions and deadlines, calling init_start and acting on each
 * init_reply result. */
#ifndef BSK_SESSION_INIT_H
#define BSK_SESSION_INIT_H

#include <stdbool.h>
#include <stdint.h>

#include "bsk_bench_core.h"
#include "bsk_err.h"
#include "bsk_phy.h"
#include "bsk_session.h"

/* What init_reply asks of the supervisor. */
typedef enum {
    INIT_ASKING,       /* Wait for the next or retried request. */
    /* Sequence finished or stopped at a missing required reply; loop started, first 0x05 still
     * required. */
    INIT_END,
    /* No successful 0x01 after soft reset; supervisor counts a failed attempt. */
    INIT_FAIL,
    INIT_HOME_FAILED,  /* Initialization 0x10 reported homing failure; supervisor enters FAULT. */
} init_next_t;

/* Copy startup parameters and reset all state before the first initialization sequence. */
void init_params(const bsk_session_params_t *p);

/* Start IDENTIFYING by submitting the first 0x01 at now, in microseconds. */
void init_start(uint64_t now);

/* Consume a completed request at now: a correlated reply when ok, or the transaction failure in
 * why. Short replies are rejected here. Return the next supervisor action, possibly after
 * sending a retry or next request. */
init_next_t init_reply(bool ok, const bsk_frame_t *r, bsk_err_t why, uint64_t now);

/* Call after lens_rx_forget; clear per-session reset/completion flags and recompute recognition
 * from the remaining published data. */
void init_forget(void);

/* Current lens declaration passed to bench_core. */
bsk_bench_lens_t init_lens(void);

/* True only after initialization reached a successful 0x0A reply; avoids a second homing. */
bool init_done(void);

/* Read only in IDENTIFYING. True while initialization 0x10 is pending; stop must not interrupt
 * it. Session forget does not reset these request-stage fields. */
bool init_homing(void);

#endif
