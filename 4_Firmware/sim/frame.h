/* Reading the lens traces (4_Firmware/traces) as hexadecimal, a host bench tool (fake 135, simulated PHY, replay).
 * The codec (fr_sum, fr_encode, fr_decode) is in components/phy/phy_common.c, shared by the board's PHY and the
 * simulator. */
#ifndef FRAME_H
#define FRAME_H

#include <stddef.h>
#include <stdint.h>

#include "phy_common.h"

/* Hexadecimal bytes separated by blanks ("F0 0A 00"); returns their count, 0 if unreadable. */
size_t fr_hex(const char *s, uint8_t *out, size_t cap);

#endif
