/* The focus setpoint, MOTION's wire adapter: the 0x1D target, the 0x03 AF hold and the 0x1C stop,
 * handed to TRANSACTION, which owns scheduling and emission. SESSION task. */
#ifndef BSK_DRIVE_H
#define BSK_DRIVE_H

#include <stdbool.h>
#include <stdint.h>

#include "bsk_err.h"

/* Replace the pending absolute target and start its AF hold. A pair already between 0x03 and
 * 0x04 does not count towards that hold. */
void drive_goto(uint16_t target);

/* True when an attempted 0x04 carrying the last target failed and may be repeated. Deferral
 * without a send attempt does not count. */
bool drive_goto_failed(void);

/* Withdraw pending target and AF, then request class-1 stop without a reply. E_OK may mean
 * transmitted or held behind the current 0x03/0x04 pair; use drive_stop_held/end to distinguish
 * completion. */
bsk_err_t drive_stop(void);

/* If stop is held, return its TRANSACTION slot through place for drive_stop_end. */
bool drive_stop_held(uint8_t *place);

/* False while the slot is pending; true with its send result, or E_ABORTED if the loop stopped
 * before it was sent. */
bool drive_stop_end(uint8_t place, bsk_err_t *e);

/* Discard target and AF without transmitting; no command may leak into the next session. */
void drive_forget(void);

#endif
