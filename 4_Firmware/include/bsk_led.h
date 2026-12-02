/* LED pattern observer: led.c computes intensity from the current snapshot, fields kept from the
 * previous one, time and the brightness limit; led_board.c drives PWM. It does not modify SESSION
 * and nothing reads its memory: it is not system state. Evaluate at BSK_LED_TICK_US through the
 * board service; transitions between samples can be missed. */

/* Brightness limit set by k, from 0 to 100 percent; defaults to 100 and is not persisted. Scale
 * every pattern to this ceiling. Levels are PWM duty cycles without gamma correction. */
#ifndef BSK_LED_H
#define BSK_LED_H

#include <stdbool.h>
#include <stdint.h>

#include "bsk_contract.h"

/* Full duty cycle in ten-thousandths, the output scale of bsk_led_eval; the evaluation period,
 * in microseconds. */
#define BSK_LED_FULL    10000u
#define BSK_LED_TICK_US 10000u

/* Whether a USB host is sending SOF frames: a link exists as soon as a host does, with or without
 * software holding the port open. Called from bsk_led_eval, on its task; must not block. */
typedef bool (*bsk_led_link_t)(void);

/* Reset the brightness limit to 100 percent and start the steady ON pattern at now_us, before
 * any snapshot is observed. link is not NULL. Without a link 2 s after now_us, bsk_led_eval plays
 * the no-link warning once, in front of every other pattern; link is read at each evaluation
 * during the warning's window only, and no more once it returns true or the window ends. */
void bsk_led_init(uint64_t now_us, bsk_led_link_t link);

/* Return intensity in 0..BSK_LED_FULL. Call at BSK_LED_TICK_US intervals with increasing
 * timestamps; intermediate snapshot transitions cannot be reconstructed. */
uint16_t bsk_led_eval(const bsk_status_t *st, uint64_t now_us);

/* Set the ceiling in percent; a value above 100 returns false without changing it. Read it back
 * with bsk_led_ceiling. */
bool    bsk_led_ceiling_set(unsigned pct);
uint8_t bsk_led_ceiling(void);

/* Board entry points on the session task: initialize LEDC and steady ON, then evaluate when at
 * least BSK_LED_TICK_US has elapsed since the last evaluation. */
void bsk_led_board_init(void);
void bsk_led_board_service(uint64_t now_us);

#endif
