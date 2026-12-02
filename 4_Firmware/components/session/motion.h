/* MOTION, private to SESSION: the movement state machine, the stop monitor and the completion of
 * host and button movement commands. It reads decoded lens_rx state and emits through drive.h; no
 * frame decoding lives here. SESSION task.
 *
 * cmd.c calls motion_command in READY and motion_q in READY/RESTORING. SESSION must call
 * motion_leave before forgetting a tracked command. */
#ifndef BSK_MOTION_H
#define BSK_MOTION_H

#include <stdbool.h>
#include <stdint.h>

#include "bsk_session.h"

/* Provided by session.c; enqueue movement-command acknowledgements for bsk_session_ack. */
void session_ack(uint32_t seq, bsk_ack_result_t r, bsk_err_t why);

/* Initialize all state before the first motion_forget. */
void motion_init(void);

/* Caller has closed the command and stopped the loop. Return to IDLE, discard drive target/AF
 * and deadlines, and finish any held stop acknowledgements; keep cumulative unconfirmed count. */
void motion_forget(void);

/* The movement state; MOTION_IDLE after motion_forget. */
bsk_motion_state_t motion_state(void);
/* True while a host/button command awaits its final acknowledgement. It tracks that command, not
 * all physical movement: restoration is untracked. */
bool motion_busy(void);

/* True in COMMANDED, MOVING and SETTLING: the predicate published as status.moving (HOST `e`). */
bool motion_moving(void);

/* While a tracked command is busy, return its target and start position for restore_note. Start
 * position is captured on admission and refreshed when a goto delayed by stop monitoring is
 * submitted to drive. */
bool motion_aim(uint16_t *target, uint16_t *from);

/* Tracked stop give-ups, modulo 2^16 and retained across sessions. Excludes untracked stops and
 * restoration stalls. */
uint16_t motion_unconfirmed(void);

/* Single goto-admission predicate: valid measured limits and target within them, endpoints
 * included. Used by direct commands and restore_plan. */
bool motion_admit(int64_t target);

/* Requires READY with no competing command. Accept only measured-range targets; a stop monitor
 * delays drive submission and goto timeout until it finishes. Relative moves use the current
 * measured position. The target is re-admitted at the deferred start and at each retry (aim_ok
 * in motion.c): refused, the goto ends STALLED/E_STALL, sending nothing at the deferred start and
 * a monitored 0x1C at a retry. */
void motion_command(const bsk_cmd_t *c, uint64_t now);

/* Untracked restoration goto; caller must validate the target through motion_admit. It is not
 * re-admitted at its sends: restore.c abandons it when limits change. Observe completion through
 * motion_state. */
void motion_restore(uint16_t target, uint64_t now);

/* Withdraw the target, abort current movement and request 0x1C. E_OK can mean sent or held
 * behind 0x04; it is not physical stop confirmation. Stop monitoring uses
 * acknowledgements/stillness and bounded retries; a new goto waits for that monitor to end.
 * Session forget cancels monitoring. */
bsk_err_t motion_stop(uint64_t now);

/* For an accepted q, acknowledge the original stop-send result; a held send completes through
 * motion_q_end. This does not acknowledge physical stillness. */
void motion_q(uint32_t seq, uint64_t now);

/* Call after every transaction tick and after loop shutdown, before held slots can be reused.
 * Complete pending q acknowledgements from their original send results. */
void motion_q_end(uint64_t now);

/* Fail a tracked command with why on leaving READY; normally E_ABORTED or E_LOST. */
void motion_leave(bsk_err_t why);

/* Process lens_rx's accepted message type at session time now. */
void motion_frame(uint8_t type, uint64_t now);

/* Earliest movement/stop deadline, or UINT64_MAX. A goto waiting for stop has no active goto
 * deadline. */
uint64_t motion_due(void);
/* Call at or after motion_due to advance retries or abandonment; true when a deadline was handled,
 * false when none had expired. Stop confirmation happens in motion_frame, not here. */
bool motion_expire(uint64_t now);

#endif
