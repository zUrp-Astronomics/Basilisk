/* Private interface between the command box (cmd.c) and the session supervisor (session.c), both
 * on the session task; public command/acknowledgement rules are in bsk_session.h. CMD_APERTURE_SET goes through
 * session_aperture (ring.h, the barrel ring's path too). CMD_RING_SET is not served here: the ring
 * role follows its switch, read on 0x05 (ring.c). The barrel button submits its goto through the
 * same box. */
#ifndef BSK_SESSION_CMD_H
#define BSK_SESSION_CMD_H

#include <stdbool.h>
#include <stdint.h>

#include "bsk_session.h"

/* Provided by session.c. */

/* Current lifecycle state. */
bsk_session_state_t session_state(void);
/* Error that put the session in FAULT; E_OK after OFF or POWERING. */
bsk_err_t session_last_error(void);
/* Session time in microseconds: event and deadline time, not a fresh clock read. */
uint64_t session_now(void);

/* Retain this aperture code in loop 0x03 until replaced. */
void session_aperture_hold(uint16_t code);

/* Last queued acknowledgement; caller must know the queue is nonempty. */
const bsk_ack_t *session_ack_last(void);

/* Lifecycle transitions requested by command admission: attach releases OFF hold and restarts if
 * present; detach holds OFF; clear-fault acts only from FAULT; stopping restoration enters
 * READY. */
void session_attach(void);
void session_detach(void);
void session_clear_fault(void);
void session_restore_stop(void);

/* Called by session.c. */

/* Process a received 0x05 at t microseconds after MOTION; mark_button supplies any completed
 * barrel gesture. */
void cmd_button(uint64_t t);

/* Poll and consume the pending Custom transaction from S_WATCH (READY and RESTORING). Return true
 * only when its final result was handled. None can be pending in RESTORING: Custom is admitted in
 * READY only, and RESTORING follows a startup whose cmd_forget ended the previous one. */
bool cmd_custom_poll(void);

/* After stopping the transaction loop, abandon Custom but keep pending mark writes alive. */
void cmd_forget(void);

/* Board initialization only, after rail cutoff; clear all pending operation state. */
void cmd_init(void);

/* Clear CUSTOM desynchronization only after both rails are cut. Forgetting a powered session is
 * insufficient. */
void cmd_rails_cut(void);

/* Call after mark_poll in every session state, including OFF, to complete the pending mark
 * gesture with its write result or at its deadline (BSK_STORE_WRITE_MS after submission). With no
 * gesture pending, a write result arriving after its deadline is consumed without an
 * acknowledgement. */
void cmd_mark_poll(uint64_t now);

/* Pending mark-operation deadline, or UINT64_MAX; used by bsk_session_next. */
uint64_t cmd_mark_due(void);

#endif
