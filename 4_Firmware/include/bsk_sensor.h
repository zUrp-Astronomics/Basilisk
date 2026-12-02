/* The board's SHT40 temperature and humidity, read by HOST; the firmware applies no focus
 * compensation from it. Numeric fields are valid only with BSK_SENSOR_OK. bsk_sensor_read copies
 * the latest reading under a short critical section and judges freshness without waiting for an
 * acquisition. */
#ifndef BSK_SENSOR_H
#define BSK_SENSOR_H

#include <stdint.h>

/* The sensor task waits BSK_SENSOR_PERIOD_MS after each acquisition; acquisition time and
 * scheduling add to the interval. Successful samples older than BSK_SENSOR_STALE_US are reported
 * BSK_SENSOR_STALE, so delayed or stopped acquisition is detected: three periods, two missed
 * readings plus the margin of a delayed one (the task runs below all others). Ekos refocuses at
 * 1 °C; the sensor responds in 2 s (t63, SHT4x datasheet p. 5). Both values are contract, each in
 * absolute terms (PROTOCOL.md: one reading per second, stale beyond 3 s): neither is derived from
 * the other, which would then change silently with it. The assertion binds them; changing one
 * forces a decision on the other. */
#define BSK_SENSOR_PERIOD_MS 1000u
#define BSK_SENSOR_STALE_US  3000000u
_Static_assert(BSK_SENSOR_STALE_US == 3u * BSK_SENSOR_PERIOD_MS * 1000u, "staleness is three periods");

/* State of the latest reading, as bsk_sensor_read judges it. */
typedef enum {
    BSK_SENSOR_NONE,    /* No sample yet. */
    BSK_SENSOR_OK,      /* Last acquisition succeeded and is no older than BSK_SENSOR_STALE_US. */
    BSK_SENSOR_NACK,    /* Sensor did not acknowledge the last acquisition. */
    BSK_SENSOR_CRC,     /* Last acquisition failed CRC validation. */
    BSK_SENSOR_BUS,     /* SDA was low when attempting START on the final measurement attempt. */
    BSK_SENSOR_STALE,   /* Last successful sample is older than BSK_SENSOR_STALE_US. */
} bsk_sensor_st_t;

/* A reading copied by bsk_sensor_read. */
typedef struct {
    bsk_sensor_st_t st;
    int32_t         t_c;    /* Hundredths of a degree Celsius when OK; zero otherwise. */
    /* Hundredths of percent RH, clamped to 0..10000 when OK; zero otherwise. */
    int32_t         rh_c;
} bsk_sensor_t;

/* Call once from app_main to release the sensor bus and start its task. */
void bsk_sensor_init(void);

/* Copy the latest sample and judge its age now; does not wait for an acquisition. */
void bsk_sensor_read(bsk_sensor_t *v);

/* Board sensor-task minimum free stack, in bytes, for DEBUG. */
uint32_t bsk_sensor_stack(void);

#endif
