/* The SHT40 temperature and humidity sensor on a bit-banged I2C bus, in pure C: the protocol is
 * sht40.c; the platform supplies the open-drain lines (sensor_board.c on the board, a bit-level fake
 * sensor in the host tests). The sensor does not stretch SCL (datasheet 4.1); operations do not wait
 * for line release. Only measurement and soft reset are emitted; heater commands are never sent. */
#ifndef SHT40_H
#define SHT40_H

#include <stdbool.h>
#include <stdint.h>

#include "bsk_sensor.h"

/* Platform line operations: true releases the open-drain line, false drives it low; sht_sda_in
 * returns the SDA level, true when high. Board writes include settling delay; sht_wait_ms must wait
 * at least ms without holding the bus active. Implemented by sensor_board.c or a simulated bus. */
void sht_scl(bool high);
void sht_sda(bool high);
bool sht_sda_in(void);
void sht_wait_ms(uint32_t ms);

/* CRC-8 for one 16-bit word: polynomial 0x31, initial 0xFF; CRC(0xBEEF) = 0x92 (datasheet
 * section 4.3). */
uint8_t sht_crc(uint8_t hi, uint8_t lo);

/* Release SDA and clock nine times to finish an interrupted slave byte, then issue STOP and
 * attempt soft reset. The nine-clock bus-clear sequence follows UM10204 section 3.1.16; do not
 * shorten it to match one observed interrupted-byte case. Wait the reset interval even if the
 * reset command is not acknowledged. */
void sht_recover(void);

/* Measure with 0xFD and convert to hundredths; clamp RH to 0..10000. Return OK, BUS for SDA
 * stuck low before START, NACK for an unacknowledged address/command, or CRC for either invalid
 * word. Outputs are written only on success. */
bsk_sensor_st_t sht_measure(int32_t *t_c, int32_t *rh_c);

/* One sensor's reading state, owned by the task that runs sht_cycle; others read a copy. */
typedef struct {
    bsk_sensor_st_t st;      /* Latest cycle outcome; NONE before the first cycle. */
    int32_t         t_c;     /* Last successful values. */
    int32_t         rh_c;
    uint64_t        at_us;   /* Timestamp supplied for the successful cycle. */
} sht_state_t;

/* Try one measurement, recover and retry once on failure, and recover again if retry fails.
 * Publish the second failure immediately; retain old numeric values internally but mark them
 * invalid. */
void sht_cycle(sht_state_t *s, uint64_t now_us);

/* Judge freshness at now_us; return STALE only when age is strictly greater than
 * BSK_SENSOR_STALE_US. Invalid outputs are zeroed. Precondition: now_us is not earlier than the
 * instant of the last successful sht_cycle; an earlier one wraps to a huge age and reads STALE. */
void sht_judge(const sht_state_t *s, uint64_t now_us, bsk_sensor_t *v);

#endif
