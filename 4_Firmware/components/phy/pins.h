/* The pin table of the v1.0 board: pins and polarities shared by the PHY, LED and sensor
 * adapters. Only ESP32-C3 is supported; an unknown target fails compilation. Polarity macros are C
 * expressions so missing definitions cannot silently select a preprocessor branch. */
#ifndef PINS_H
#define PINS_H

#include "sdkconfig.h"

#if CONFIG_IDF_TARGET_ESP32C3
/* Pin assignments follow the v1.0 schematic and Gerber netlist in 1_Board/. The ESP32-C3FH4 uses
 * its integrated flash pins; all remaining board GPIOs are assigned.
 * GPIO0/1 are available because no 32 kHz crystal is fitted; keep the internal RTC clock
 * configuration. GPIO2 is RX input and a reset strap; runtime routing and pull-down handling are
 * in phy.c. GPIO4-7 must be switched from pad JTAG to GPIO.
 * GPIO7 has a documented 5 ns silicon startup transient, outside firmware control, which the
 * author judges harmless on this board. GPIO8/9 have board pull-ups: EN_LOGIC stays off high, and
 * FAULT_LOGIC must remain input-only to preserve its boot-strap role (the R6 pull-up on that strap
 * is deliberate). GPIO18/19 belong to USB Serial/JTAG.
 * GPIO20/21 replace ROM UART0 with open-drain SHT40 SCL/SDA. ROM output and resets can leave a
 * sensor transaction incomplete, so recover the bus before measuring. FAULT# inputs use pull-ups
 * and both-edge interrupts; see phy.c for startup ordering. */
#define PIN_LENS_DETECT GPIO_NUM_0   /* XDetect: R17 to 3.3 V; low means present. */
/* UART1 TX, board -> lens; R14 series resistor, mount contact 8. */
#define PIN_LENS_TXD    GPIO_NUM_1
/* UART1 RX, lens -> board; R15 series resistor, mount contact 7. */
#define PIN_LENS_RXD    GPIO_NUM_2
#define PIN_LENS_CS     GPIO_NUM_3   /* Lens_CS input, R13 pull-down. */
#define PIN_BODY_VD     GPIO_NUM_4   /* Body_VD, LEDC output. */
#define PIN_BODY_CS     GPIO_NUM_5   /* Body_CS output, R16 pull-down. */
#define PIN_FAULT_MOTOR GPIO_NUM_6   /* U2 motor-rail FAULT#, active low. */
#define PIN_EN_MOTOR    GPIO_NUM_7   /* U2 /EN, 5 V motor rail, R1 pull-up to 3.3 V. */
#define PIN_EN_LOGIC    GPIO_NUM_8   /* U3 /EN, 3.3 V logic rail, R4 pull-up to 3.3 V. */
#define EN_ACTIVE_LOW   1            /* Both rail /EN inputs: a low level switches the rail on. */
#define PIN_FAULT_LOGIC GPIO_NUM_9   /* U3 logic-rail FAULT#, active low. */
#define LENS_UART       UART_NUM_1   /* The lens link, on PIN_LENS_TXD/PIN_LENS_RXD. */
#define PIN_LED         GPIO_NUM_10  /* LED1 and LED2, each through 220 ohms to ground. */
#define LED_ACTIVE_LOW  0            /* PIN_LED high lights the LEDs. */
#define PIN_SHT_SCL     GPIO_NUM_20  /* SHT40 SCL, U19 pin 2, R20 pull-up to 3.3 V. */
#define PIN_SHT_SDA     GPIO_NUM_21  /* SHT40 SDA, U19 pin 1, R21 pull-up to 3.3 V. */
#else
#error "no pin table for this ESP-IDF target: add its own in components/phy/pins.h"
#endif

#endif
