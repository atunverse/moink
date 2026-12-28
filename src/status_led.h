#ifndef MOINK_STATUS_LED_H
#define MOINK_STATUS_LED_H

/*
 * LED 灯（低电平点亮）：两种用途共用一套实现，由 board_variant.h 的编译期宏选择。
 *
 * - 新整合板（MOINK_HAS_SYSTEM_LED，GPIO2 系统 LED）：
 *     开机连闪 2 下；有活动（HTTP / 按键 / 刷屏等 power_activity）约 6~7 Hz 闪烁；
 *     空闲 600 ms 熄灭；深睡 / 重启前强制熄灭。
 * - 飞线版（MOINK_HAS_KEY_LED，SuperMini 板载蓝灯 GPIO8）：
 *     只在按键按下沿闪 100 ms 做按键反馈，不随活动常亮。
 * - FPC 排线 / 老整合板没有 LED：全部空操作，不占用任何 GPIO。
 *
 * status_led_key_flash()/status_led_key_tick() 是按键反馈：
 * 新整合板复用 GPIO2 系统 LED；飞线版用 GPIO8；其它硬件空操作。
 */

void status_led_init(void);
void status_led_activity(void);
void status_led_tick(void);
void status_led_off(void);
void status_led_key_flash(void);
void status_led_key_tick(void);

#endif /* MOINK_STATUS_LED_H */
