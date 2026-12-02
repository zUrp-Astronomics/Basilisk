/* The board's status LED: PIN_LED driven by LEDC PWM at the level bsk_led_eval computes, on the session
 * task. It uses an LEDC timer and channel separate from VD's; both still share the C3 clock domain. The
 * 14-bit resolution preserves low-brightness steps. A configuration failure disables the LED without
 * stopping lens control. */
#include "driver/gpio.h"
#include "driver/ledc.h"
#include "driver/usb_serial_jtag.h"
#include "esp_timer.h"

#include "bsk_led.h"
#include "bsk_session.h"
#include "pins.h"

#define LED_TIMER   LEDC_TIMER_1
#define LED_CHANNEL LEDC_CHANNEL_1
#define LED_MODE    LEDC_LOW_SPEED_MODE
#define LED_RES     LEDC_TIMER_14_BIT
#define LED_HZ      2000u
#define LED_MAX     ((1u << LED_RES) - 1u)   /* LEDC_TIMER_<n>_BIT equals n (hal/ledc_types.h, ESP-IDF 5.3.2). */

static bool     ok;
/* Cache the applied duty; UINT32_MAX forces the first update. */
static uint32_t duty = UINT32_MAX;
static uint64_t next;

static void put(uint16_t v)
{
    uint32_t want = (uint32_t)v * LED_MAX / BSK_LED_FULL;
    if (!ok || want == duty) return;
    if (ledc_set_duty(LED_MODE, LED_CHANNEL, want) == ESP_OK && ledc_update_duty(LED_MODE, LED_CHANNEL) == ESP_OK) duty = want;
}

void bsk_led_board_init(void)
{
    uint64_t now = (uint64_t)esp_timer_get_time();
    ledc_timer_config_t t = {
        .speed_mode = LED_MODE,
        .duty_resolution = LED_RES,
        .timer_num = LED_TIMER,
        .freq_hz = LED_HZ,
        .clk_cfg = LEDC_AUTO_CLK,
    };
    ledc_channel_config_t c = {
        .gpio_num = PIN_LED,
        .speed_mode = LED_MODE,
        .channel = LED_CHANNEL,
        .intr_type = LEDC_INTR_DISABLE,
        .timer_sel = LED_TIMER,
        .duty = 0,
        .hpoint = 0,
        .flags = {.output_invert = LED_ACTIVE_LOW},
    };
    ok = ledc_timer_config(&t) == ESP_OK && ledc_channel_config(&c) == ESP_OK;
    /* The accessor only reads a state kept by ESP-IDF's tick hook, which samples the SOF bit (driver/usb_serial_jtag.h).
     * The USB Serial/JTAG console of sdkconfig.defaults links that hook whether or not this code reads it. */
    bsk_led_init(now, usb_serial_jtag_is_connected);
    next = now;
    bsk_led_board_service(now);
}

void bsk_led_board_service(uint64_t now_us)
{
    bsk_status_t st;
    if (now_us < next) return;
    next += BSK_LED_TICK_US;
    /* Skip missed evaluations rather than replaying obsolete LED samples. */
    if (next <= now_us) next = now_us + BSK_LED_TICK_US;
    bsk_session_status(&st);
    put(bsk_led_eval(&st, now_us));
}
