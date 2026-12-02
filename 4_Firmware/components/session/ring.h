/* The lens ring, private to SESSION: its role and, in the aperture role, its gestures turned into
 * third-stops of SESSION's shared aperture target. The reported AF/MF switch selects the role on any
 * lens that reports it, not only a Samyang: a Sony in AF also has its ring on aperture. In the focus
 * role the ring stays lens-controlled.
 *
 * Offset 60 also reports focus movement. Ignore it while movement commands block ring input,
 * then wait for zero before resuming so residual motion after q/STALLED cannot become an
 * aperture gesture. Do not gate on MOTION_IDLE: completed movement retains ARRIVED or ABORTED. */
#ifndef BSK_RING_H
#define BSK_RING_H

#include <stdbool.h>
#include <stdint.h>

#include "bsk_contract.h"

/* Submit an aperture code (lens code 256(Av + 16)), clamped to the published range; without a valid
 * 0x08 range it has no effect. Provided by cmd.c. */
void session_aperture(int32_t code);
/* The retained aperture target, in lens codes. Provided by session.c. */
uint16_t session_aperture_target(void);

/* Reset all ring state, the rate-cap timestamp included; called once, by bsk_session_init. */
void ring_init(void);

/* Forget role and logged offsets, clear the 0x04 role bit, and retain the rate-cap timestamp
 * across sessions. */
void ring_forget(void);

/* Process a decoded frame at t microseconds. turn permits aperture input only in READY without a
 * tracked movement command; wait for offset 60 to return to zero after turn was false. */
void ring_frame(uint8_t type, uint64_t t, bool turn);

/* The current role; RING_UNKNOWN until a 0x05 carrying offset 62 reports the switch in this session. */
bsk_ring_t ring_role(void);

#endif
