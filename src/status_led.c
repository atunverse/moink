#include "status_led.h"
#include "board_variant.h"

#if MOINK_HAS_SYSTEM_LED || MOINK_HAS_KEY_LED

#include "driver/gpio.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#if MOINK_HAS_SYSTEM_LED
#define LED_PIN         MOINK_PIN_LED        /* GPIO2：3.3V -> 5.1k -> LED -> GPIO2 */
#else
#define LED_PIN         MOINK_PIN_KEY_LED    /* GPIO8：SuperMini 板载蓝灯 */
#endif

#define LED_ON_LEVEL   0      /* 低电平点亮 */
#define LED_OFF_LEVEL   1
#define LED_TOGGLE_US   150000 /* 约 6.7 Hz 闪烁 */
#define LED_IDLE_US     600000 /* 无活动 600 ms 后熄灭 */
#define LED_KEY_US      100000 /* 按键反馈闪 100 ms */

static bool s_ready;
static int  s_on;
static int64_t s_last_toggle_us;
#if MOINK_HAS_SYSTEM_LED
static int64_t s_last_active_us;
#endif
static int64_t s_key_off_us;   /* 0 = 当前没有按键反馈闪烁 */

static void led_set(int on)
{
    gpio_set_level((gpio_num_t)LED_PIN, on ? LED_ON_LEVEL : LED_OFF_LEVEL);
    s_on = on ? 1 : 0;
}

/* 到点收掉按键反馈；返回 true 表示按键反馈仍在进行中。 */
static bool key_flash_active(int64_t now)
{
    if (!s_key_off_us) return false;
    if (now >= s_key_off_us) {
        s_key_off_us = 0;
        led_set(0);
        s_last_toggle_us = now;
        return false;
    }
    return true;
}

void status_led_init(void)
{
    if (s_ready) return;
    gpio_config_t c = {
        .pin_bit_mask = 1ULL << LED_PIN,
        .mode = GPIO_MODE_OUTPUT,
        .pull_up_en = GPIO_PULLUP_DISABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_DISABLE,
    };
    gpio_config(&c);
    led_set(0);
    s_ready = true;

#if MOINK_HAS_SYSTEM_LED
    /* 开机连闪 2 下（飞线版 GPIO8 只做按键反馈，不闪开机） */
    for (int i = 0; i < 2; i++) {
        led_set(1);
        vTaskDelay(pdMS_TO_TICKS(70));
        led_set(0);
        vTaskDelay(pdMS_TO_TICKS(70));
    }
    s_last_toggle_us = esp_timer_get_time();
    s_last_active_us = s_last_toggle_us;
#endif
}

#if MOINK_HAS_SYSTEM_LED
void status_led_activity(void)
{
    if (!s_ready) return;
    const int64_t now = esp_timer_get_time();
    if (key_flash_active(now)) return;   /* 按键反馈优先，不让活动闪烁把它翻灭 */
    s_last_active_us = now;
    if (now - s_last_toggle_us >= LED_TOGGLE_US) {
        led_set(!s_on);
        s_last_toggle_us = now;
    }
}
#else
void status_led_activity(void) {}
#endif

void status_led_tick(void)
{
    if (!s_ready) return;
#if MOINK_HAS_SYSTEM_LED
    const int64_t now = esp_timer_get_time();
    if (key_flash_active(now)) return;
    if (s_on && now - s_last_active_us >= LED_IDLE_US) {
        led_set(0);
        s_last_toggle_us = now;
    }
#endif
}

void status_led_off(void)
{
    if (!s_ready) return;
    s_key_off_us = 0;
    led_set(0);
}

void status_led_key_flash(void)
{
    if (!s_ready) return;
    s_key_off_us = esp_timer_get_time() + LED_KEY_US;
    led_set(1);
}

void status_led_key_tick(void)
{
    if (!s_ready || !s_key_off_us) return;
    key_flash_active(esp_timer_get_time());
}

#else  /* 无 LED 的硬件版本（FPC 老/新排线、老整合板）：全部空操作 */

void status_led_init(void) {}
void status_led_activity(void) {}
void status_led_tick(void) {}
void status_led_off(void) {}
void status_led_key_flash(void) {}
void status_led_key_tick(void) {}

#endif
