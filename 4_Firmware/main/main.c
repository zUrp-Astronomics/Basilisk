/* app_main: initializes the board's components, then runs the SESSION task's loop of steps. */
#include <stdint.h>

#include "esp_attr.h"
#include "esp_err.h"
#include "esp_system.h"
#include "esp_task_wdt.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "bsk_host.h"
#include "bsk_led.h"
#include "bsk_phy.h"
#include "bsk_sensor.h"
#include "bsk_session.h"
#include "bsk_store.h"

/* Initialization order matters: PHY establishes safe outputs before storage/SESSION; LED
 * observes initialized SESSION; the sensor task exists before HOST requests stack diagnostics.
 * Drain acknowledgements before HOST input, and refresh the command clock immediately before USB
 * service so rail delays do not reuse an old step timestamp. Subscribe to the watchdog after
 * initialization, which may recover flash. */

/* RTC_NOINIT recovery position, validated by restore.c after selected warm resets. Saving this
 * state does not write NVS; user marks use the separate storage path. */
static RTC_NOINIT_ATTR bsk_session_keep_t keep;

/* Reuse RTC recovery data only after panic/watchdog resets. restore.c still validates the record
 * before accepting it. Power-on and brownout are cold starts: after a power cut, the lens returns
 * to the mark. */
static bool warm_start(void)
{
    switch (esp_reset_reason()) {
    case ESP_RST_PANIC: case ESP_RST_INT_WDT: case ESP_RST_TASK_WDT: case ESP_RST_WDT: return true;
    default: return false;
    }
}

void app_main(void)
{
    bsk_session_params_t p;
    bsk_phy_init();
    bsk_host_usb_init();
    bsk_store_init();
    bsk_session_params_default(&p);
    p.keep = &keep;
    p.warm = warm_start();
    bsk_session_init(&p);
    bsk_led_board_init();
    bsk_sensor_init();
    ESP_ERROR_CHECK(esp_task_wdt_add(NULL));
    for (;;) {
        esp_task_wdt_reset();
        bsk_session_step((uint64_t)esp_timer_get_time());
        bsk_host_observe();
        bsk_session_real((uint64_t)esp_timer_get_time());
        bsk_host_usb_service();
        bsk_led_board_service((uint64_t)esp_timer_get_time());
        vTaskDelay(1);
    }
}
