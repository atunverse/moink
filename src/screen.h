#ifndef MOINK_SCREEN_H
#define MOINK_SCREEN_H

#include <stdbool.h>
#include <stdint.h>

#include "ui.h"

/* 设备端「自动刷新」模块（REQ-007）：
 *   模板选择 + 刷新间隔 + 天气城市，全部存 NVS（键与 settings 的 blob 分开，
 *   不动既有设置，升级不会丢 WiFi / 图库）。
 *   开启后把 settings 的「定时唤醒」设成同一个间隔、超时动作设成休眠，
 *   于是「空闲 → 深睡 → 定时唤醒 → 重绘 → 再睡」由既有电源流程原样完成。 */

void screen_init(void);

int  screen_template(void);
const char *screen_city(void);
bool screen_auto_enabled(void);
int  screen_auto_minutes(void);

/* R1.4.3-15 互斥（以最后设置为主）：只开关看板节奏本身，不动 wake_s /
 * timeout_action —— 「唤醒后切图」开启时由此关节奏，定时链留给轮播。 */
void screen_set_auto(bool on);

/* 写设置。tpl = UI_TPL_*；minutes 5..1440；city 可为 NULL。
 * 开自动刷新时会同步改 settings 的唤醒间隔与超时动作。 */
int  screen_configure(int tpl, bool auto_on, int minutes, const char *city);

/* 渲染并整帧刷新（会占用约 30 s）。0 = 成功。 */
int screen_show(int tpl);

/* 后台渲染（不阻塞 httpd）。0 = 已排队；-1 = 正忙。 */
int screen_apply_async(int tpl);

bool screen_busy(void);

/* 开机钩子：自动刷新开启时后台渲染一次。 */
void screen_boot(void);

/* 立即取一次天气（阻塞，最多 ~10 s）。 */
int screen_refresh_weather(void);

#endif /* MOINK_SCREEN_H */
