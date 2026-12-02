/* User mark selected by lens identity and focal length. Changing the key selects another mark
 * without deleting the previous one. Writes require a user action. */
#ifndef BSK_MARK_H
#define BSK_MARK_H

#include <stdint.h>

/* Final approach direction, kept so that a restore takes up the backlash the same way. Zero is
 * unknown; out-of-range values are invalid. A restore treats both as a decreasing approach
 * (restore.c). */
typedef enum {
    BSK_APPROACH_UNKNOWN    = 0,
    BSK_APPROACH_INCREASING = 1,
    BSK_APPROACH_DECREASING = 2,
} bsk_approach_t;

/* Lens identity and focal length belong to the storage key, not the value. */
typedef struct {
    /* Position at the user action, or the explicit CMD_SET_MARK argument. */
    int32_t  position;
    uint8_t  approach_dir;       /* bsk_approach_t. */
} bsk_mark_t;

#endif
