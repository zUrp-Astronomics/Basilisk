/* The fake SHT40, compiled by 4_Firmware/run.sh into test_sht40 (sim/test/programs.sh). Sources: the Sensirion SHT4x
 * datasheet v2 (0_Datasheets/Sensirion_SHT4x.pdf, "DS" below), § 3.2 and § 4; the I2C-bus specification, NXP UM10204.
 *
 * An SHT40 at address 0x44, seen bit by bit on its two lines: it implements the lines of components/sensor/sht40.h
 * (sht_scl, sht_sda, sht_sda_in, sht_wait_ms) on a virtual clock, and answers the board's code as the sensor does.
 * Written from the DS, nothing else:
 *   - a START condition (SDA falls, SCL high), then the address and the direction; a STOP condition (SDA rises, SCL
 *     high) returns to idle, at any time;
 *   - SDA is read on the rising edge of SCL, the sensor changes its own after the falling edge; it acknowledges on
 *     the ninth clock what is addressed to it;
 *   - 0xFD starts an 8.2 ms measurement (the maximum, DS table 4); a read header during it is not acknowledged
 *     (DS § 4.1); its six bytes (T, CRC, RH, CRC) are read only once (DS § 4.1); a master not-acknowledge ends the
 *     read (DS § 4.1), an acknowledge calls for another byte;
 *   - 0x94 stops everything, clears the measurement, and the sensor answers nothing for 1 ms (DS table 4, § 4.7);
 *   - any other command is recorded (sht40_sim_cmds) and has no effect: the heater, in particular, is not simulated,
 *     and a test checks it is never requested;
 *   - no clock stretching (DS § 4.1);
 *   - what the DS does not say and this model fixes: the soft reset accepts its address during a measurement (the DS
 *     only says it stops it, § 4.7); a read header with no measurement made is not acknowledged; a byte after the
 *     command is not acknowledged; past its six bytes, if still acknowledged, it sends zeros; the lines have no rise
 *     time; the absent sensor has no effect on them. */
#ifndef SHT40_SIM_H
#define SHT40_SIM_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* The sensor present, idle, no measurement, lines released, clock at 0, no command recorded, no fault. */
void     sht40_sim_reset(void);

/* The virtual clock, in µs: only sht_wait_ms advances it. */
uint64_t sht40_sim_now_us(void);

/* The sensor present or not (false: it answers nothing, holds no line). */
void     sht40_sim_present(bool on);

/* The raw signals, S_T and S_RH (DS § 4.5), of every coming measurement. */
void     sht40_sim_signals(uint16_t st, uint16_t srh);

/* The next `n` measurements returned with the CRC of one of their words wrong (inverted): `word` 0 the temperature, 1
 * the humidity. */
void     sht40_sim_bad_crc(unsigned n, unsigned word);

/* The sensor caught in the middle of a read the master did not finish (the board reset during a read; sht_recover of
 * components/sensor/sht40.h clears it): it is sending a byte of zeros, at its first bit, already read (SCL back high:
 * the line released at restart), and holds SDA low. The worst case: it holds it seven more bits, and releases it only
 * at the acknowledge. */
void     sht40_sim_stuck(void);

/* SDA held at 0 outside the sensor (a short), while `on`. */
void     sht40_sim_short(bool on);

/* The commands received (the byte that follows an acknowledged write header), in order; at most n into `out`;
 * returns their total count. */
size_t   sht40_sim_cmds(uint8_t *out, size_t n);

/* The number of START conditions seen on the bus. */
unsigned sht40_sim_starts(void);

/* SDA and SCL as the bus carries them (true: high). */
bool     sht40_sim_sda(void);
bool     sht40_sim_scl(void);

#endif
