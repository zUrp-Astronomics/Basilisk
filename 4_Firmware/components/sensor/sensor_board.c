/* The SHT40 on the board: its two open-drain lines, and the task that measures it every
 * BSK_SENSOR_PERIOD_MS and publishes the latest reading for bsk_sensor_read.
 * Priority-zero bit-banging yields to lens control; preemption may lengthen clock phases. The
 * SHT40 does not stretch SCL.
 * Publish only the latest reading under mux. The task is not individually watched: failed/stale
 * readings become unavailable through sht_judge without restarting lens control for a sensor
 * fault. */
#include "bsk_sensor.h"

#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>

#include "driver/gpio.h"
#include "esp_err.h"
#include "esp_rom_sys.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "pins.h"
#include "sht40.h"

#define MUST(x) do { if (!(x)) abort(); } while (0)

/* Minimum delay after a line write; preemption and SDA writes can lengthen the nominal 5 us
 * half-cycle. */
#define HALF_US 5u
#define STACK   2048u
#define PRIO    0u

static portMUX_TYPE  mux = portMUX_INITIALIZER_UNLOCKED;
static sht_state_t   shared;
static TaskHandle_t  task;

/* Delay after each line write for pull-up settling and data setup before sampling SDA with SCL
 * high. */
void sht_scl(bool high)
{
    gpio_set_level(PIN_SHT_SCL, high ? 1u : 0u);
    esp_rom_delay_us(HALF_US);
}

void sht_sda(bool high)
{
    gpio_set_level(PIN_SHT_SDA, high ? 1u : 0u);
    esp_rom_delay_us(HALF_US);
}

bool sht_sda_in(void) { return gpio_get_level(PIN_SHT_SDA) != 0; }

/* Add one tick because vTaskDelay counts the partial current tick; with the configured tick rate
 * this guarantees at least ms milliseconds. */
void sht_wait_ms(uint32_t ms) { vTaskDelay(pdMS_TO_TICKS(ms) + 1); }

/* Timestamp at cycle start so retries and preemption make the published result conservatively
 * older. */
static void sensor_task(void *arg)
{
    sht_state_t mine = {.st = BSK_SENSOR_NONE};
    (void)arg;
    sht_recover();
    for (;;) {
        sht_cycle(&mine, (uint64_t)esp_timer_get_time());
        portENTER_CRITICAL(&mux);
        shared = mine;
        portEXIT_CRITICAL(&mux);
        vTaskDelay(pdMS_TO_TICKS(BSK_SENSOR_PERIOD_MS));
    }
}

/* Preload released levels before enabling open-drain output to avoid a spurious START. Selecting
 * GPIO also removes ROM UART0 routing. */
void bsk_sensor_init(void)
{
    const gpio_config_t bus = {
        .pin_bit_mask = (1ULL << PIN_SHT_SCL) | (1ULL << PIN_SHT_SDA),
        .mode = GPIO_MODE_INPUT_OUTPUT_OD,
        .pull_up_en = GPIO_PULLUP_ENABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_DISABLE,
    };
    ESP_ERROR_CHECK(gpio_set_level(PIN_SHT_SCL, 1u));
    ESP_ERROR_CHECK(gpio_set_level(PIN_SHT_SDA, 1u));
    ESP_ERROR_CHECK(gpio_config(&bus));
    MUST(xTaskCreatePinnedToCore(sensor_task, "sensor", STACK, NULL, PRIO, &task, 0) == pdPASS);
}

void bsk_sensor_read(bsk_sensor_t *v)
{
    sht_state_t s;
    portENTER_CRITICAL(&mux);
    s = shared;
    portEXIT_CRITICAL(&mux);
    /* The clock is read after the copy: it is monotonic and the task dates a sample before
     * publishing it, which gives sht_judge its precondition across tasks. */
    sht_judge(&s, (uint64_t)esp_timer_get_time(), v);
}

/* ESP-IDF reports bytes. bsk_sensor_init creates the task before app_main can request this
 * diagnostic. */
uint32_t bsk_sensor_stack(void) { return (uint32_t)uxTaskGetStackHighWaterMark(task); }
