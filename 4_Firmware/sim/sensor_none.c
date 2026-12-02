/* bsk_sensor_read (include/bsk_sensor.h) for the host programs that compile host.c, except test_host
 * (sim/test/programs.sh).
 *
 * The sensor before its first read: the reading stays unknown (BSK_SENSOR_NONE), `z` returns `-`, `:GT#` `0000#`, and
 * the log says nothing of it. test_host sets its own to play the sensor; the sensor itself is played by test_sht40,
 * against the fake SHT40 (sim/sht40_sim.c). */
#include "bsk_sensor.h"

void bsk_sensor_read(bsk_sensor_t *v) { *v = (bsk_sensor_t){.st = BSK_SENSOR_NONE}; }
