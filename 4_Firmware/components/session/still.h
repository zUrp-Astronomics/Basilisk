/* The stillness judge of SESSION, shared by MOTION and the startup homing. Still means the same 0x06
 * position with a zero motion byte for more than 300 ms and at least ten 0x06, observed without a
 * gap. Silence alone never proves that the lens stopped; the thresholds are in still.c. */
#ifndef BSK_STILL_H
#define BSK_STILL_H

#include <stdbool.h>
#include <stdint.h>

/* One observation window, owned by its caller: each caller keeps its own. Zero-initialized or with
 * have false, it starts on the next call. */
typedef struct {
    bool     have;                    /* False restarts the observation window on the next call. */
    uint16_t pos;                     /* Position the window started on. */
    uint64_t t;                       /* Start of the window, in microseconds. */
    uint32_t rx06;                    /* rx06 count at the start of the window. */
    uint64_t t06;                     /* Time of the last 0x06 this window saw; kept across windows. */
    uint32_t n06;                     /* rx06 count at that 0x06. */
} still_t;

/* True once the window proves stillness at now microseconds, from the current lens_rx state; false
 * while it is still observing, and always without a valid 0x06. Call it on every 0x05 and 0x06 the
 * caller follows (a 0x06 is dated by the call that first sees it) and at the caller's deadlines.
 * SESSION task. */
bool still(still_t *w, uint64_t now);

#endif
