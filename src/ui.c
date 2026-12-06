/* 设备端模板渲染 —— 按 docs/mock-device-templates-v5.html 的六套模板 + 时钟。
 *
 * 字库（R1.4.3-9）：汉字 / 数字 / 字母全部来自同一份矢量 TTF 轮廓，
 * 共用同一个 em 盒与同一条基线 —— 任意字号、任意语种同行都对齐。
 *
 * 硬规则（V5 设计语言）：
 *   1. 四色印刷：黑 / 白 / 纯黄 / 纯红，无灰阶无蓝；
 *   2. 一个视觉焦点：黄块托超大数字，红圆章压角；
 *   3. 边距 32，页眉小字 + 2 px 通栏细线，页脚只有状态；
 *   4. 天气图形是实心圆 + 粗黑描边的几何图形。
 *
 * 旋转只在这里决定一次：竖屏 ROTATION_270（等于页面 rotateCW），
 * vrot 再叠 180°，输出路径固定不变。
 */
#include "ui.h"

#include <stdio.h>
#include <math.h>
#include <string.h>

#include "display_driver.h"
#include "font_bitmap.h"
#include "manual_canvas.h"
#include "settings.h"

#define INK    MANUAL_COLOR_BLACK
#define PAPER  MANUAL_COLOR_WHITE
#define YEL    MANUAL_COLOR_YELLOW
#define RED    MANUAL_COLOR_RED

#define MARGIN    32
#define CANVAS_W  552
#define CANVAS_H  768
/* ── 统一标线（R1.4.3-7）：所有模板共用同一套骨架 ──
   依据 restrained-minimalism 的「边缘精度 / 留白三层」：
   圆角只两档 R_L=24（大块）/ R_S=12（小块）；线宽统一 2 px。 */
#define HEAD_Y      22                 /* 页眉文字顶 */
#define HEAD_LINE   70                 /* 页眉通栏线 */
#define FOOT_Y      722                /* 页脚文字顶（全模板一致） */
#define FOOT_LINE   700                /* 页脚上方的通栏线位置（按需启用） */
#define DIV_Y       560                /* 主体 / 底部信息区的统一分隔线 */
#define R_L         24
#define R_S         12

/* 字号与步进集中在这里。 */
#define TXT_L      48                 /* 正文 em 高 */
#define TXT_S      32                 /* 小字 em 高 */
#define TXT_L_ADV  (TXT_L + 2)         /* 仅用于等价「两格」的粗略定位 */
#define TXT_S_ADV  (TXT_S + 2)

static const char *const WEEKDAY_CN[7] = { "一", "二", "三", "四", "五", "六", "日" };
static const char *const WEEKDAY_FULL[7] = {
    "星期一", "星期二", "星期三", "星期四", "星期五", "星期六", "星期日",
};
/* 印章第二行英文（V5 的 FRIDAY / MONDAY 等）。 */
static const char *const WEEKDAY_EN[7] = {
    "MONDAY", "TUESDAY", "WEDNESDAY", "THURSDAY", "FRIDAY", "SATURDAY", "SUNDAY",
};
static const char *const MONTH_EN[12] = {
    "JAN", "FEB", "MAR", "APR", "MAY", "JUN",
    "JUL", "AUG", "SEP", "OCT", "NOV", "DEC",
};

static int weekday_index_monday_first(const struct tm *t)
{
    return (t->tm_wday + 6) % 7;
}

static int month_days(const struct tm *date)
{
    static const uint8_t days[12] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    if (date->tm_mon < 0 || date->tm_mon > 11) return 31;
    if (date->tm_mon != 1) return days[date->tm_mon];
    const int year = date->tm_year + 1900;
    return (year % 4 == 0 && (year % 100 != 0 || year % 400 == 0)) ? 29 : 28;
}

static const char *month_cn(int mon)
{
    static const char *const name[12] = {
        "一月", "二月", "三月", "四月", "五月", "六月",
        "七月", "八月", "九月", "十月", "十一月", "十二月",
    };
    return (mon >= 1 && mon <= 12) ? name[mon - 1] : "—";
}

static int month_days_week_count(const struct tm *date)
{
    struct tm one = *date;
    one.tm_mday = 1;
    one.tm_hour = 12;
    mktime(&one);
    return (one.tm_wday + 6) % 7 + month_days(date);
}

static int week_of_year(const struct tm *t)
{
    const int wd = weekday_index_monday_first(t);
    return (t->tm_yday - wd + 10) / 7;
}

/* 字形实际 advance（像素，与画布同源）：用于把数字在容器里居中。 */
static int glyph_w(int h, char ch)
{
    const glyph_map_t *g = manual_font_lookup((uint8_t)ch);
    return g && g->adv ? g->adv * h / FONT_UPM : h * 2 / 3;
}
static int digits_w(int h, const char *s)
{
    int w = 0;
    for (const char *p = s; *p; ++p) if (*p >= '0' && *p <= '9') w += glyph_w(h, *p);
    return w;
}

static int text_w_l(const char *s) { return manual_canvas_text_width(s, TXT_L, 2); }
static int text_w_s(const char *s) { return manual_canvas_text_width(s, TXT_S, 2); }

/* 单字在容器内水平「ink 居中」的起点 x：按字面包围盒（x0/w）算，不用 advance，
 * 汉字、字母、数字共用同一条居中轴线（R1.4.3-10）。 */
static int ink_centered_x(const char *one, int32_t box_x, int32_t box_w, int32_t em_h)
{
    const unsigned char b0 = (unsigned char)one[0];
    uint32_t cp = b0;
    if (b0 >= 0xE0)
        cp = ((uint32_t)(b0 & 0x0F) << 12) | (((unsigned char)one[1] & 0x3F) << 6) |
             ((unsigned char)one[2] & 0x3F);
    else if (b0 >= 0xC0)
        cp = ((uint32_t)(b0 & 0x1F) << 6) | ((unsigned char)one[1] & 0x3F);
    const glyph_map_t *g = manual_font_lookup(cp);
    if (!g || g->w == 0) return box_x + (box_w - em_h) / 2;
    const int32_t x0 = (int32_t)g->x0 * em_h / FONT_UPM;
    const int32_t iw = (int32_t)g->w * em_h / FONT_UPM;
    return box_x + (box_w - iw) / 2 - x0;
}

static void draw_rule(const manual_canvas_t *c, int32_t x, int32_t y, int32_t w)
{
    manual_canvas_rect_fill(c, x, y, w, 2, INK);
}

static void draw_disc(const manual_canvas_t *c, int32_t cx, int32_t cy, int32_t r, uint8_t color)
{
    for (int32_t dy = -r; dy <= r; dy++) {
        const int32_t rr = r * r - dy * dy;
        int32_t span = 0;
        while ((span + 1) * (span + 1) <= rr) span++;
        manual_canvas_line(c, cx - span, cy + dy, cx + span, cy + dy, color);
    }
}

static void draw_ring(const manual_canvas_t *c, int32_t cx, int32_t cy, int32_t r,
                      int32_t thick, uint8_t color, uint8_t bg)
{
    draw_disc(c, cx, cy, r, color);
    draw_disc(c, cx, cy, r - thick, bg);
}

/* 圆角虚线框：沿闭合路径按周长步进画 dash/gap。
 * R1.4.3-10 修：旧版右上角弧圆心写错（画到了左上角）+ 底边起点偏移，
 * 导致右上角整段缺失、左下角前断线。四段直边 + 四段弧全部绕正确圆心，
 * 路径首尾闭合（per 与分段长度严格一致）。 */
static void draw_dashed_round_rect(const manual_canvas_t *c, int32_t x, int32_t y,
                                   int32_t w, int32_t h, int32_t r,
                                   int32_t dash, int32_t gap, uint8_t color)
{
    if (r > w / 2) r = w / 2;
    if (r > h / 2) r = h / 2;
    if (r < 1) return;
    const int32_t step = dash + gap;
    const int32_t top = w - 2 * r, side = h - 2 * r;
    const int32_t arc = (int32_t)(1.5708f * r + 0.5f);
    if (arc < 1) return;
    const int32_t per = 2 * top + 2 * side + 4 * arc;
    for (int32_t s = 0; s < per; s++) {
        if (s % step >= dash) continue;
        int32_t px, py, t = s;
        if (t < top) {                     /* 顶边 L→R */
            px = x + r + t; py = y;
        } else if ((t -= top) < arc) {     /* 右上弧：圆心 (x+w-r, y+r)，顶→右 */
            float a = (float)t / arc * 1.5708f;
            px = x + w - r + (int32_t)(r * sinf(a));
            py = y + r - (int32_t)(r * cosf(a));
        } else if ((t -= arc) < side) {    /* 右边 T→B */
            px = x + w - 1; py = y + r + t;
        } else if ((t -= side) < arc) {    /* 右下弧：圆心 (x+w-r, y+h-r)，右→底 */
            float a = (float)t / arc * 1.5708f;
            px = x + w - r + (int32_t)(r * cosf(a));
            py = y + h - r + (int32_t)(r * sinf(a));
        } else if ((t -= arc) < top) {     /* 底边 R→L */
            px = x + w - r - 1 - t; py = y + h - 1;
        } else if ((t -= top) < arc) {     /* 左下弧：圆心 (x+r, y+h-r)，底→左 */
            float a = (float)t / arc * 1.5708f;
            px = x + r - (int32_t)(r * sinf(a));
            py = y + h - r + (int32_t)(r * cosf(a));
        } else if ((t -= arc) < side) {    /* 左边 B→T */
            px = x; py = y + h - r - 1 - t;
        } else {                           /* 左上弧：圆心 (x+r, y+r)，左→顶 */
            t -= side;
            float a = (float)t / arc * 1.5708f;
            px = x + r - (int32_t)(r * cosf(a));
            py = y + r - (int32_t)(r * sinf(a));
        }
        if (px > x + w - 1) px = x + w - 1;
        if (py > y + h - 1) py = y + h - 1;
        manual_canvas_rect_fill(c, px, py, 2, 2, color);
    }
}

/* 度符号：字库里没有「°」，用圆环画，和数字的笔画粗细一致。 */
static void draw_degree(const manual_canvas_t *c, int32_t cx, int32_t cy, int32_t r,
                        int32_t thick, uint8_t bg)
{
    draw_ring(c, cx, cy, r, thick, INK, bg);
}

/* 单个 ASCII 字母顺时针转 90° 画（书脊式，竖排西文惯例）。
 * 旋转映射：目标 (ox,oy) ← 字形 (gx = oy-y0, gy = em_h-1-(ox-x0))，
 * 字形垂直 ink 范围转成水平。x0 由「旋转后 ink 水平中心 = 轴线 ax」反推
 * （ink 垂直范围直接从 FONT_PTS 的 y 极值取，不用 advance 凑）。
 * 返回旋转后字母的竖直占高（= 字形 ink 宽），供调用方步进。 */
static int32_t draw_glyph_rot90_cw(const manual_canvas_t *c, int32_t ax, int32_t y0,
                                   char ch, int32_t em_h, uint8_t color)
{
    const glyph_map_t *g = manual_font_lookup((uint8_t)ch);
    if (!g || g->count == 0) return em_h / 2;
    int32_t ymin = 0, ymax = 0;
    for (uint16_t ci = 0; ci < g->count; ++ci) {
        const glyph_contour_t *ct = &FONT_CONTOURS[g->first + ci];
        for (uint16_t i = 0; i < ct->count; ++i) {
            const int32_t y = FONT_PTS[(ct->first + i) * 2 + 1];
            if (ci == 0 && i == 0) { ymin = ymax = y; continue; }
            if (y < ymin) ymin = y;
            if (y > ymax) ymax = y;
        }
    }
    const int32_t top = ymin * em_h / FONT_EM_H;
    const int32_t bot = ymax * em_h / FONT_EM_H;
    const int32_t x0 = ax - (em_h - 1) + (top + bot) / 2;
    for (int32_t oy = y0; oy < y0 + em_h; ++oy) {
        const int32_t gx = oy - y0;
        for (int32_t ox = x0; ox < x0 + em_h; ++ox) {
            const int32_t gy = em_h - 1 - (ox - x0);
            if (manual_canvas_glyph_pixel((uint8_t)ch, em_h, gx, gy))
                manual_canvas_pixel(c, ox, oy, color);
        }
    }
    const int32_t em_w = (g->w > 0) ? g->w : FONT_UPM * 2 / 3;
    return em_w * em_h / FONT_UPM;
}

/* 竖排月名列（V5 的 cA-v，R1.4.3-11 统一）：
 * 汉字逐字 ink 居中于同一轴线 → 红色分隔点 → 英文缩写逐字母**顺时针转 90°**
 * 竖排、ink 中心对准同轴（书脊式）。分隔点与字母用红色提亮（R1.4.3-11）。 */
static void draw_month_column(const manual_canvas_t *c, int32_t x, int32_t y, int mon)
{
    const int32_t ax = x + TXT_L / 2;
    const char *p = month_cn(mon);
    int32_t vy = y;
    while (*p) {
        const int len = ((unsigned char)*p >= 0xE0) ? 3 : (((unsigned char)*p >= 0xC0) ? 2 : 1);
        char one[4] = {0};
        memcpy(one, p, len);
        manual_canvas_text_utf8(c, ink_centered_x(one, x, TXT_L, TXT_L), vy, one, INK, 1);
        vy += TXT_L + 4;
        p += len;
    }
    draw_disc(c, ax, vy + 10, 2, RED);
    vy += 22;
    const char *en = MONTH_EN[mon - 1];
    for (const char *q = en; *q; q++) {
        const int32_t h = draw_glyph_rot90_cw(c, ax, vy, *q, TXT_S, RED);
        vy += h + 6;
    }
}

/* 页眉：左「墨印 MOINK」，右边可传日期；2 px 通栏细线收口。 */
static void draw_header(const manual_canvas_t *c, const char *right)
{
    manual_canvas_text_medium(c, MARGIN, HEAD_Y, "墨印", INK);
    manual_canvas_text_medium(c, MARGIN + 2 * TXT_S_ADV + 8, HEAD_Y, "MOINK", INK);
    if (right && right[0]) {
        const int w = text_w_s(right);
        manual_canvas_text_medium(c, c->width - MARGIN - w, HEAD_Y, right, INK);
    }
    draw_rule(c, MARGIN, HEAD_LINE, c->width - MARGIN * 2);
}

static void draw_header_text(const manual_canvas_t *c, const char *left, const char *right)
{
    manual_canvas_text_medium(c, MARGIN, HEAD_Y, left, INK);
    if (right && right[0]) {
        const int w = text_w_s(right);
        manual_canvas_text_medium(c, c->width - MARGIN - w, HEAD_Y, right, INK);
    }
    draw_rule(c, MARGIN, HEAD_LINE, c->width - MARGIN * 2);
}

/* 页脚状态：左「在线」，右「更新 HH:MM」。（V5 的 eb 小字） */
static void draw_status(const manual_canvas_t *c, const ui_data_t *d)
{
    const int32_t y = FOOT_Y;
    manual_canvas_wifi_icon(c, MARGIN, y + 2, d->wifi_online,
                            d->wifi_online ? INK : RED, 1);
    manual_canvas_text_medium(c, MARGIN + 26, y, d->wifi_online ? "在线" : "未连接",
                              d->wifi_online ? INK : RED);

    char upd[24];
    if (d->time_valid) snprintf(upd, sizeof(upd), "更新 %02d:%02d", d->now.tm_hour, d->now.tm_min);
    else               snprintf(upd, sizeof(upd), "等待校时");
    const int w = text_w_s(upd);
    manual_canvas_text_medium(c, c->width - MARGIN - w, y, upd, INK);
}

/* 温度取整：字库没有小数点。 */
static int temp_int(int c10)
{
    return (c10 >= 0) ? (c10 + 5) / 10 : -((-c10 + 5) / 10);
}

static void temp_text(char *out, size_t n, int c10)
{
    snprintf(out, n, "%d", temp_int(c10));
}

static const char *condition_cn(weather_condition_t cond)
{
    switch (cond) {
    case WEATHER_CLEAR:         return "晴";
    case WEATHER_PARTLY_CLOUDY: return "多云";
    case WEATHER_OVERCAST:      return "阴";
    case WEATHER_RAIN:          return "雨";
    case WEATHER_THUNDER:       return "雷阵雨";
    case WEATHER_SNOW:          return "雪";
    case WEATHER_HAZE:          return "雾";
    default:                    return "未知";
    }
}

/* ---------------------------------------------------------------- 印章
 * V5 的 cA-stamp：红圆 + 黑描边，里面两行「周五 / FRIDAY」，整体倾斜 -12°。
 * 用逆旋转逐像素采样：先把目标像素转回未旋转的字形坐标，再问点阵/矢量
 * 在这一点有没有墨。这样圆、中文、英文一起转，不会出现「圆没转字转」的怪样。 */
static void draw_stamp(const manual_canvas_t *c, int32_t cx, int32_t cy, int32_t r,
                       int wd)
{
    /* cos(12°)=0.9781, sin(12°)=0.2079，用 1/1024 定点。 */
    const int32_t COS = 1002, SIN = 213;
    const int cn_h = r * 50 / 100;      /* 中文高度 ≈ r/2 */
    const int en_h = r * 20 / 100;      /* 英文高度 */
    const char *en = WEEKDAY_EN[wd];

    /* 中文两字（周X）与英文的实际宽度，按统一字库的 advance。 */
    const char *cn_full = WEEKDAY_FULL[wd];       /* "周一" ... "周日" */
    const int cn_w = text_w_s(cn_full);
    const int en_w = manual_canvas_text_width(en, en_h, 2);
    const int cn_top = -cn_h / 2 - en_h / 2;
    const int en_top = cn_top + cn_h + 4;

    for (int32_t oy = -r - 3; oy <= r + 3; oy++) {
        for (int32_t ox = -r - 3; ox <= r + 3; ox++) {
            /* 目标 → 源：绕圆心顺时针转 12°（等价于源逆时针 -12°）。 */
            const int32_t sx = (ox * COS - oy * SIN) / 1024;
            const int32_t sy = (ox * SIN + oy * COS) / 1024;
            const int32_t d2 = sx * sx + sy * sy;
            uint8_t color = 0;   /* 0 = 不画 */

            if (d2 <= (r + 2) * (r + 2)) color = INK;
            if (d2 <= r * r) color = RED;

            if (d2 <= r * r) {
                /* 中文：UTF-8 逐码位，统一字库 32 px 采样。 */
                if (sy >= cn_top && sy < cn_top + TXT_S) {
                    int pen = -cn_w / 2;
                    const unsigned char *p = (const unsigned char *)cn_full;
                    while (*p) {
                        const uint8_t b0 = *p++;
                        uint32_t cp;
                        if (b0 < 0x80) cp = b0;
                        else if ((b0 & 0xe0) == 0xc0) {
                            const uint8_t b1 = *p++;
                            cp = ((uint32_t)(b0 & 0x1fu) << 6) | (uint32_t)(b1 & 0x3fu);
                        } else {
                            const uint8_t b1 = *p++, b2 = *p++;
                            cp = ((uint32_t)(b0 & 0x0fu) << 12) |
                                 ((uint32_t)(b1 & 0x3fu) << 6) | (b2 & 0x3fu);
                        }
                        const glyph_map_t *g = manual_font_lookup(cp);
                        const int adv = g && g->adv ? g->adv * TXT_S / FONT_UPM : TXT_S;
                        const int lx = sx - pen;
                        if (lx >= 0 && manual_canvas_glyph_pixel(cp, TXT_S, lx, sy - cn_top)) {
                            color = PAPER; break;
                        }
                        pen += adv + 2;
                    }
                }
                /* 英文：统一字库逐像素采样。 */
                if (sy >= en_top && sy < en_top + en_h) {
                    int pen = -en_w / 2;
                    for (int k = 0; en[k]; k++) {
                        const glyph_map_t *g = manual_font_lookup((uint8_t)en[k]);
                        const int adv = g && g->adv ? g->adv * en_h / FONT_UPM : en_h * 2 / 3;
                        const int lx = sx - pen;
                        if (lx >= 0 && manual_canvas_glyph_pixel((uint8_t)en[k], en_h,
                                                                 lx, sy - en_top)) {
                            color = PAPER; break;
                        }
                        pen += adv + 2;
                    }
                }
            }
            if (color) manual_canvas_pixel(c, cx + ox, cy + oy, color);
        }
    }
}

/* 一周条：7 格，周末红字，今天黄底黑字（R1.4.3-16：红块改黄块，
   台历/月历/极简三套日历模板都借这一处把黄色带齐，四色不缺）。 */
static void draw_week_bar(const manual_canvas_t *c, const struct tm *now, int32_t y)
{
    const int32_t total = c->width - MARGIN * 2;
    const int32_t cell = total / 7;
    const int wd = weekday_index_monday_first(now);

    struct tm monday = *now;
    monday.tm_mday -= wd;
    monday.tm_hour = 12;
    monday.tm_min = 0;
    mktime(&monday);

    for (int i = 0; i < 7; i++) {
        struct tm day = monday;
        day.tm_mday += i;
        day.tm_hour = 12;
        mktime(&day);
        const int32_t cx = MARGIN + i * cell + cell / 2;
        const bool today = (i == wd);

        manual_canvas_text_medium(c, cx - TXT_S / 2, y, WEEKDAY_CN[i], i >= 5 ? RED : INK);

        char digits[8];
        snprintf(digits, sizeof(digits), "%u", (unsigned)day.tm_mday);
        /* 星期与数字共用 32 px 行高，两者墨迹落在同一条基线上。 */
        const int h = TXT_S;
        const int nw = digits_w(h, digits);
        const int ny = y + TXT_S + 8;
        if (today) {
            manual_canvas_round_rect_fill(c, cx - nw / 2 - 7, ny - 4, nw + 14, h + 8, R_S, YEL);
        }
        manual_canvas_number(c, cx - nw / 2, ny, digits, h, INK);
    }
}

/* ------------------------------------------------------------ 日历 A 台历 */

static void render_calendar_portrait(const manual_canvas_t *c, const ui_data_t *d)
{
    char right[48], line[64];
    snprintf(right, sizeof(right), "%04d · %02d月", d->now.tm_year + 1900, d->now.tm_mon + 1);
    draw_header(c, right);

    const int32_t hx = MARGIN, hy = 100, hw = 420, hh = 312;

    manual_canvas_round_rect_fill(c, hx, hy, hw, hh, R_L, YEL);
    manual_canvas_round_rect(c, hx, hy, hw, hh, R_L, 2, INK);
    draw_dashed_round_rect(c, hx + 12, hy + 12, hw - 24, hh - 24, R_L - 8, 12, 9, INK);

    /* 大数字：264 px 矢量，按字形实际宽度在黄块里居中（V5 的 cA-num）。 */
    char day[8];
    snprintf(day, sizeof(day), "%u", (unsigned)d->now.tm_mday);
    const int nh = 264;
    const int nw = digits_w(nh, day);
    manual_canvas_number(c, hx + (hw - nw) / 2, hy + hh - nh - 22, day, nh, INK);

    /* 红圆章骑在黄块右上角，中文 + 英文 + 倾斜。 */
    const int wd = weekday_index_monday_first(&d->now);
    draw_stamp(c, hx + hw - 18, hy + 10, 60, wd);

    /* 右侧竖排月名 + 英文缩写：同轴居中（R1.4.3-10）。 */
    draw_month_column(c, c->width - MARGIN - TXT_L, 168, d->now.tm_mon + 1);

    /* 每日一句（R1.4.3-11：替换宜/忌。按年积日轮换，红短条 + 一行大字，
     * 与 V5 稿「星期五 · 今天也在认真生活」同款式）。 */
    static const char *const daily_quote[16] = {
        "今天也要好好生活",
        "慢慢来比较快",
        "把小事认真做好",
        "心宽了路就宽了",
        "保持热爱奔赴山海",
        "行胜于言实至名归",
        "早睡早起笑着醒来",
        "日子很长别急着赶",
        "常怀喜乐事事顺遂",
        "吃好三餐睡个好觉",
        "天冷加衣按时吃饭",
        "少想一点多做一点",
        "读几页书散一会步",
        "心平气和万事顺意",
        "今日事今日毕",
        "认真做事开心生活",
    };
    const int pick = d->now.tm_yday % 16;
    manual_canvas_round_rect_fill(c, MARGIN, 452, 72, 14, 7, RED);
    manual_canvas_text_utf8(c, MARGIN, 482, daily_quote[pick], INK, 1);

    draw_rule(c, MARGIN, DIV_Y, c->width - MARGIN * 2);
    draw_week_bar(c, &d->now, DIV_Y + 16);
    draw_status(c, d);
}

/* ------------------------------------------------------ 日历 B 竖屏月历 */

static void draw_month_grid(const manual_canvas_t *c, const struct tm *date,
                            int32_t x, int32_t y, int32_t width, int32_t bottom)
{
    const int days = month_days(date);
    const int weeks = (month_days_week_count(date) + 6) / 7;
    const int32_t cell_w = width / 7;
    const int32_t body_y = y + TXT_S + 10;
    const int32_t cell_h = (bottom - body_y) / (weeks > 0 ? weeks : 1);

    /* 周末两列淡黄底（R1.4.3-11）：从表头到网格底，圆角收边 */
    manual_canvas_round_rect_fill(c, x + 5 * cell_w + 2, y, 2 * cell_w - 4, bottom - y,
                                  R_S, YEL);

    struct tm one = *date;
    one.tm_mday = 1;
    one.tm_hour = 12;
    mktime(&one);
    const int first_wd = (one.tm_wday + 6) % 7;

    for (int col = 0; col < 7; col++) {
        manual_canvas_text_medium(c, x + col * cell_w + cell_w / 2 - TXT_S / 2, y,
                                  WEEKDAY_CN[col], col >= 5 ? RED : INK);
    }
    draw_rule(c, x, body_y - 4, width);

    for (int day = 1; day <= days; day++) {
        const int offset = first_wd + day - 1;
        const int col = offset % 7;
        const int row = offset / 7;
        const int32_t cx = x + col * cell_w + cell_w / 2;
        const int32_t ny = body_y + row * cell_h + (cell_h - 36) / 2;
        const bool today = (day == date->tm_mday);

        char digits[8];
        snprintf(digits, sizeof(digits), "%u", (unsigned)day);
        const int h = 36;
        const int nw = digits_w(h, digits);
        if (today) {
            manual_canvas_round_rect_fill(c, cx - nw / 2 - 7, ny - 6, nw + 14, h + 12, R_S, RED);
        }
        const uint8_t ink = today ? PAPER : (col >= 5 ? RED : INK);
        manual_canvas_number(c, cx - nw / 2, ny, digits, h, ink);
    }
}

static void render_calendar_month(const manual_canvas_t *c, const ui_data_t *d)
{
    char line[64];
    draw_header_text(c, "MOINK CALENDAR", "整月");

    snprintf(line, sizeof(line), "%04d 年 %02d 月", d->now.tm_year + 1900, d->now.tm_mon + 1);
    manual_canvas_text_utf8(c, MARGIN, 104, line, INK, 1);
    snprintf(line, sizeof(line), "%s · 第 %d 周", MONTH_EN[d->now.tm_mon], week_of_year(&d->now));
    manual_canvas_text_medium(c, MARGIN, 166, line, INK);

    draw_month_grid(c, &d->now, MARGIN, 226, c->width - MARGIN * 2, c->height - 108);

    snprintf(line, sizeof(line), "今天 · %02d月%02d日  %s", d->now.tm_mon + 1,
             d->now.tm_mday, WEEKDAY_FULL[weekday_index_monday_first(&d->now)]);
    manual_canvas_text_medium(c, MARGIN, c->height - 84, line, INK);
    draw_status(c, d);
}

/* ------------------------------------------------------ 日历 C 极简大字 */

static void render_calendar_minimal(const manual_canvas_t *c, const ui_data_t *d)
{
    char line[64];
    snprintf(line, sizeof(line), "%04d · %02d月", d->now.tm_year + 1900, d->now.tm_mon + 1);
    draw_header(c, line);

    char day[8];
    snprintf(day, sizeof(day), "%u", (unsigned)d->now.tm_mday);
    const int nh = 340;
    const int nw = digits_w(nh, day);
    manual_canvas_number(c, MARGIN, 148, day, nh, INK);

    const int wd = weekday_index_monday_first(&d->now);
    manual_canvas_round_rect_fill(c, MARGIN + 10, 496, 72, 14, 7, RED);
    snprintf(line, sizeof(line), "%s · 认真生活", WEEKDAY_FULL[wd]);
    manual_canvas_text_medium(c, MARGIN, 520, line, INK);

    draw_month_column(c, c->width - MARGIN - TXT_L, 168, d->now.tm_mon + 1);

    draw_rule(c, MARGIN, DIV_Y, c->width - MARGIN * 2);
    draw_week_bar(c, &d->now, DIV_Y + 16);
    draw_status(c, d);
}

/* ------------------------------------------------------ 穿衣 / 带伞建议（R1.4.3）

   数据源换成本地纯 HTTP 的 itboy 后没有体感温度，那一格空着没意义，
   改放对用户真正有用、且能被当前数据支撑的两条提示：
   - 穿衣：只看当前温度分六档，档位取「体感上够用」的常识别，不做个性化推荐；
   - 带伞：看天气现象，雨/雷 → 带伞，雪 → 防滑。
   两条都不编造（不猜紫外线、空气质量这类拿到不的数据）。 */

static const char *dress_advice(int16_t t10)
{
    const int t = t10 / 10;
    if (t >= 28) return "短袖";
    if (t >= 22) return "薄长袖";
    if (t >= 16) return "薄外套";
    if (t >= 8)  return "夹克";
    if (t >= 0)  return "厚外套";
    return "羽绒服";
}

static const char *umbrella_advice(weather_condition_t cond)
{
    if (cond == WEATHER_RAIN || cond == WEATHER_THUNDER) return "带伞";
    if (cond == WEATHER_SNOW) return "防滑";
    return "";
}

/* ------------------------------------------------------ 天气 A 竖屏海报 */

static void render_weather_portrait(const manual_canvas_t *c, const ui_data_t *d)
{
    char right[48], line[64];
    snprintf(right, sizeof(right), "%02d月%02d日", d->now.tm_mon + 1, d->now.tm_mday);
    draw_header(c, right);

    manual_canvas_rect_fill(c, 0, 80, CANVAS_W, 320, YEL);
    draw_rule(c, 0, 80, CANVAS_W);
    draw_rule(c, 0, 400, CANVAS_W);

    const int32_t bx = 150, by = 240;
    draw_disc(c, bx, by, 96, INK);
    draw_disc(c, bx, by, 92, PAPER);
    manual_canvas_weather_glyph(c, bx, by, 146,
                                d->weather.valid ? d->weather.condition : WEATHER_UNKNOWN);

    if (d->weather.valid) {
        char t[12];
        temp_text(t, sizeof(t), d->weather.temperature_c10);
        const int nh = 140;
        const int adv = manual_canvas_digit_advance(nh);
        const int tw = (int)strlen(t) * adv - nh / 14;
        manual_canvas_number(c, 286, 158, t, nh, INK);
        draw_degree(c, 286 + tw + 20, 176, 15, 5, RED);
        manual_canvas_text_utf8(c, 286, 316, condition_cn(d->weather.condition), INK, 1);
        /* 雨/雪提示右对齐挂在天气描述右侧（红色），不和描述挤在一行左边。 */
        const char *umb = umbrella_advice(d->weather.condition);
        if (umb[0])
            manual_canvas_text_utf8(c, c->width - MARGIN - text_w_l(umb), 316, umb, RED, 1);
    } else {
        manual_canvas_text_utf8(c, 286, 180, "等待", INK, 1);
        manual_canvas_text_utf8(c, 286, 316, "更新", INK, 1);
    }

    /* 穿衣 / 湿度 两格大指标（R1.4.3：左格由「体感」改为穿衣建议）。 */
    const int32_t colw = (c->width - MARGIN * 2) / 2;
    char v[16];
    for (int i = 0; i < 2; i++) {
        const int32_t cx = MARGIN + i * colw + 4;
        if (i == 0) {
            if (d->weather.valid) {
                /* 与旁边 72 px 数字共用同一条视觉中线（460），字号 64 三字以内不越格。 */
                manual_canvas_text_midline(c, cx, 460,
                                           dress_advice(d->weather.temperature_c10), 64, INK);
            } else {
                manual_canvas_text_utf8(c, cx, 434, "--", INK, 1);
            }
            manual_canvas_text_medium(c, cx, 494, "穿衣", INK);
        } else {
            if (d->weather.valid) {
                snprintf(v, sizeof(v), "%u", (unsigned)d->weather.humidity);
                const int nw = (int)strlen(v) * manual_canvas_digit_advance(72) - 4;
                manual_canvas_number(c, cx, 424, v, 72, RED);
                manual_canvas_text_medium(c, cx + nw + 12, 448, "%", RED);
            } else {
                manual_canvas_text_utf8(c, cx, 434, "--", INK, 1);
            }
            manual_canvas_text_medium(c, cx, 494, "湿度", INK);
        }
    }

    draw_rule(c, MARGIN, DIV_Y, c->width - MARGIN * 2);
    draw_week_bar(c, &d->now, DIV_Y + 18);
    draw_status(c, d);
}

/* ------------------------------------------------------ 天气 B 数据卡 */

static void render_weather_cards(const manual_canvas_t *c, const ui_data_t *d)
{
    char line[64];
    snprintf(line, sizeof(line), "WEATHER · %s", d->weather.city[0] ? d->weather.city : "德阳");
    draw_header_text(c, line, "");

    manual_canvas_weather_glyph(c, MARGIN + 92, 190, 168,
                                d->weather.valid ? d->weather.condition : WEATHER_UNKNOWN);

    if (d->weather.valid) {
        char t[12];
        temp_text(t, sizeof(t), d->weather.temperature_c10);
        const int nh = 128;
        const int adv = manual_canvas_digit_advance(nh);
        const int tw = (int)strlen(t) * adv - nh / 14;
        manual_canvas_number(c, MARGIN + 208, 120, t, nh, INK);
        draw_degree(c, MARGIN + 208 + tw + 18, 142, 13, 5, RED);
        manual_canvas_text_utf8(c, MARGIN + 208, 258, condition_cn(d->weather.condition), INK, 1);
    } else {
        manual_canvas_text_utf8(c, MARGIN + 208, 150, "等待更新", INK, 1);
    }

    /* 2×2 数据卡：体感 / 湿度 / 天气 / 更新时刻。
     * R1.4.3-11 修：旧 cy={318,438} 高 124 → 上下两排重叠 4px；改 {306,436}
     * 高 118，306+118+12+118=554，恰好收在 DIV_Y(560) 之上。 */
    const int32_t card_w = (c->width - MARGIN * 2 - 16) / 2;
    const int32_t cy[2] = { 306, 436 };
    char v[24];
    for (int i = 0; i < 4; i++) {
        const int32_t x = MARGIN + (i % 2) * (card_w + 16);
        const int32_t y = cy[i / 2];
        manual_canvas_round_rect_fill(c, x, y, card_w, 118, R_S, YEL);
        manual_canvas_round_rect(c, x, y, card_w, 118, R_S, 2, INK);
        if (i == 0) {
            if (d->weather.valid) {
                manual_canvas_text_utf8(c, x + 18, y + 22,
                                        dress_advice(d->weather.temperature_c10), INK, 1);
            } else {
                manual_canvas_text_utf8(c, x + 18, y + 22, "--", INK, 1);
            }
            manual_canvas_text_medium(c, x + 18, y + 78, "穿衣", INK);
        } else if (i == 1) {
            if (d->weather.valid) {
                snprintf(v, sizeof(v), "%u%%", (unsigned)d->weather.humidity);
                manual_canvas_text_utf8(c, x + 18, y + 20, v, INK, 1);
            } else {
                manual_canvas_text_utf8(c, x + 18, y + 22, "--", INK, 1);
            }
            manual_canvas_text_medium(c, x + 18, y + 78, "相对湿度", INK);
        } else if (i == 2) {
            manual_canvas_text_medium(c, x + 18, y + 24,
                                    condition_cn(d->weather.valid ? d->weather.condition
                                                                  : WEATHER_UNKNOWN), INK);
            /* 标题行兼做提示位：有雨雪就写成「天气 · 带伞 / 防滑」，不额外占版面。 */
            const char *umb = d->weather.valid ? umbrella_advice(d->weather.condition) : "";
            if (umb[0])
                snprintf(line, sizeof(line), "天气 · %s", umb);
            else
                snprintf(line, sizeof(line), "天气");
            manual_canvas_text_medium(c, x + 18, y + 78, line, INK);
        } else {
            snprintf(v, sizeof(v), "%02d:%02d", d->now.tm_hour, d->now.tm_min);
            manual_canvas_text_utf8(c, x + 18, y + 20, d->time_valid ? v : "--:--", INK, 1);
            manual_canvas_text_medium(c, x + 18, y + 78, "更新时刻", INK);
        }
    }

    /* 底部：今天 + 明/后两日（Open-Meteo daily 预报，取不到才画「--」）。 */
    const int32_t colw = (c->width - MARGIN * 2) / 3;
    draw_rule(c, MARGIN, DIV_Y, c->width - MARGIN * 2);
    manual_canvas_text_medium(c, MARGIN, DIV_Y + 18, "今日", INK);
    manual_canvas_text_medium(c, MARGIN + colw, DIV_Y + 18, "明日", INK);
    manual_canvas_text_medium(c, MARGIN + 2 * colw, DIV_Y + 18, "后日", INK);
    snprintf(v, sizeof(v), "%d°", d->weather.valid ? temp_int(d->weather.temperature_c10) : 0);
    manual_canvas_text_medium(c, MARGIN, DIV_Y + 58, d->weather.valid ? v : "--", INK);
    if (d->weather.fc_valid) {
        snprintf(v, sizeof(v), "%d°", temp_int(d->weather.fc_hi_c10[0]));
        manual_canvas_text_medium(c, MARGIN + colw, DIV_Y + 58, v, INK);
        snprintf(v, sizeof(v), "%d°", temp_int(d->weather.fc_hi_c10[1]));
        manual_canvas_text_medium(c, MARGIN + 2 * colw, DIV_Y + 58, v, INK);
    } else {
        manual_canvas_text_medium(c, MARGIN + colw, DIV_Y + 58, "--", INK);
        manual_canvas_text_medium(c, MARGIN + 2 * colw, DIV_Y + 58, "--", INK);
    }
    draw_status(c, d);
}

/* ------------------------------------------------------ 天气 C 三日 */

static void render_weather_three(const manual_canvas_t *c, const ui_data_t *d)
{
    manual_canvas_rect_fill(c, 0, 0, CANVAS_W, 250, INK);
    manual_canvas_text_medium(c, MARGIN, 24, "墨印", PAPER);
    manual_canvas_text_medium(c, MARGIN + 2 * TXT_S_ADV + 8, 24, "WEATHER", YEL);

    manual_canvas_weather_glyph(c, MARGIN + 84, 150, 150,
                                d->weather.valid ? d->weather.condition : WEATHER_UNKNOWN);

    if (d->weather.valid) {
        char t[12];
        temp_text(t, sizeof(t), d->weather.temperature_c10);
        const int nh = 104;
        const int adv = manual_canvas_digit_advance(nh);
        const int tw = (int)strlen(t) * adv - nh / 14;
        manual_canvas_number(c, MARGIN + 190, 74, t, nh, PAPER);
        draw_degree(c, MARGIN + 190 + tw + 16, 94, 13, 5, INK);
        manual_canvas_text_medium(c, MARGIN + 190, 198,
                                  d->weather.city[0] ? d->weather.city : "德阳", YEL);
    } else {
        manual_canvas_text_utf8(c, MARGIN + 190, 110, "等待更新", PAPER, 1);
    }

    /* 三行：今天实测，明/后两天用 Open-Meteo daily 预报（取不到画「—」）。 */
    const int32_t row_y[3] = { 280, 412, 544 };
    const char *day_cn[3] = { "今天", "明日", "后日" };
    for (int i = 0; i < 3; i++) {
        const bool have = (i == 0) ? d->weather.valid : (d->weather.fc_valid);
        const weather_condition_t cond = (i == 0) ? d->weather.condition
                                         : d->weather.fc_cond[i - 1];
        if (i == 0) manual_canvas_rect_fill(c, MARGIN - 12, row_y[i] - 12,
                                            c->width - MARGIN * 2 + 24, 116, YEL);
        manual_canvas_weather_glyph(c, MARGIN + 48, row_y[i] + 44, 78,
                                    have ? cond : WEATHER_UNKNOWN);
        manual_canvas_text_utf8(c, MARGIN + 112, row_y[i] + 18, day_cn[i], INK, 1);
        manual_canvas_text_medium(c, MARGIN + 250, row_y[i] + 24,
                                  have ? condition_cn(cond) : "—", INK);
        char v[16];
        if (i == 0 && d->weather.valid) {
            snprintf(v, sizeof(v), "%d°", temp_int(d->weather.temperature_c10));
        } else if (i > 0 && d->weather.fc_valid) {
            snprintf(v, sizeof(v), "%d°", temp_int(d->weather.fc_hi_c10[i - 1]));
        } else {
            snprintf(v, sizeof(v), "--");
        }
        /* 明/后两日的预报温度用红字：今天实测黑字， Forecast 与实测一眼可分。 */
        manual_canvas_text_utf8(c, c->width - MARGIN - text_w_l(v), row_y[i] + 18, v,
                                (i > 0 && d->weather.fc_valid) ? RED : INK, 1);
        if (i < 2) draw_rule(c, MARGIN, row_y[i] + 118, c->width - MARGIN * 2);
    }
    draw_status(c, d);
}

/* ---------------------------------------------------------------- 入口 */

bool ui_template_portrait(int tpl)
{
    (void)tpl;
    /* V5 七套全部竖屏：552×768 逻辑画布 → ROTATION_270。 */
    return true;
}

static void draw_page(const manual_canvas_t *cv, int tpl, const ui_data_t *data)
{
    switch (tpl) {
    /* R1.4.3-12 修：B/C 与页面选择搞反（ui.h 注释 MIN=2 月历 / LAND=3 极简，
     * 旧 case 却把 MIN 画成极简、LAND 画成月历）。 */
    case UI_TPL_CAL_MIN:    render_calendar_month(cv, data);    break;
    case UI_TPL_CAL_LAND:   render_calendar_minimal(cv, data);  break;
    case UI_TPL_WEA_CARDS:  render_weather_cards(cv, data);     break;
    case UI_TPL_WEA_THREE:  render_weather_three(cv, data);     break;
    case UI_TPL_WEATHER:    render_weather_portrait(cv, data);  break;
    case UI_TPL_CAL_PORT:
    default:                render_calendar_portrait(cv, data); break;
    }
}

/* ---- 条带渲染 ------------------------------------------------------------
 * fb.c 会把整页重绘 8 次（另加一遍算 CRC），每次只保留 69 行。这里负责
 * 按当前模板决定旋转、把这些行裁出来；布局函数一行都没改。 */
static int       s_strip_tpl;
static const ui_data_t *s_strip_data;

static void emit_strip(int32_t y0, int32_t rows)
{
    display_rotation_t rot;
    const bool portrait = ui_template_portrait(s_strip_tpl);
    const bool flip = settings_get()->vrot != 0;

    if (portrait) rot = flip ? ROTATION_90 : ROTATION_270;
    else          rot = flip ? ROTATION_180 : ROTATION_0;

    manual_canvas_t cv;
    if (!manual_canvas_init(&cv, rot)) return;

    manual_canvas_clip_rows(&cv, y0, rows);
    manual_canvas_clear(&cv, PAPER);
    draw_page(&cv, s_strip_tpl, s_strip_data);
}

int ui_emit_frame(int tpl, const ui_data_t *data)
{
    static const ui_data_t empty;

    if (!data) data = &empty;
    if (tpl < UI_TPL_CAL_PORT || tpl > UI_TPL_WEA_THREE) tpl = UI_TPL_CAL_PORT;

    s_strip_tpl = tpl;
    s_strip_data = data;
    return fb_render_frame(emit_strip);
}
