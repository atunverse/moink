#ifndef MOINK_UI_H
#define MOINK_UI_H

#include <stdbool.h>
#include <stdint.h>
#include <time.h>

#include "weather_client.h"

/* 模板编号：页面 / 固件共用同一套数字，勿随意改。 */
#define UI_TPL_NONE        0   /* 不做自动刷新（只有照片轮播） */
/* V5 六套模板 + 时钟。编号与页面卡片 data-tpl 一一对应，勿随意改。 */
#define UI_TPL_CAL_PORT    1   /* 日历 A · 台历（默认，竖屏） */
#define UI_TPL_CAL_MIN     2   /* 日历 B · 月历（竖屏整月网格） */
#define UI_TPL_CAL_LAND    3   /* 日历 C · 极简大字（内部仍叫 land，页面无横屏） */
#define UI_TPL_WEATHER     4   /* 天气 A · 海报 */
#define UI_TPL_WEA_CARDS   5   /* 天气 B · 数据卡 */
#define UI_TPL_WEA_THREE   6   /* 天气 C · 三日 */
/* 注意：本版（R1.4.3-7）按要求不做时钟模式，UI_TPL_CLOCK=7 仅保留编号占位，
   页面已无该模式、固件也不渲染；后续要恢复需同时改页面卡片与 screen 上限。 */
#define UI_TPL_CLOCK       7   /* 保留编号，未启用 */

typedef struct {
    bool      time_valid;      /* 时间可信（NTP 同步过或页面手填过） */
    struct tm now;
    weather_data_t weather;
    bool      wifi_online;
} ui_data_t;

/* 渲染并刷屏：按条带重绘整页，落成一次整帧刷新（约 30 s）。
   成功返回 0。tpl 越界按竖屏日历处理。 */
int ui_emit_frame(int tpl, const ui_data_t *data);

/* 模板在竖屏下是否是竖向页面（决定旋转角度）。 */
bool ui_template_portrait(int tpl);

#endif /* MOINK_UI_H */
