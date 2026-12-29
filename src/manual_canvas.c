#include "manual_canvas.h"

#include <stddef.h>
#include <string.h>
#include <math.h>

#include "display_driver.h"
#include "font_bitmap.h"


static int map_point(const manual_canvas_t *canvas, int32_t x, int32_t y,
                     display_point_t *native)
{
    if (!canvas || !native || x < canvas->clip.x || y < canvas->clip.y ||
        x >= canvas->clip.x + canvas->clip.width ||
        y >= canvas->clip.y + canvas->clip.height) {
        return 0;
    }
    return display_rotation_map_point(canvas->rotation, DISPLAY_EPD_WIDTH,
                                      DISPLAY_EPD_HEIGHT, x, y,
                                      native) ? 1 : 0;
}

int manual_canvas_init(manual_canvas_t *canvas, display_rotation_t rotation)
{
    if (!canvas || !display_rotation_valid(rotation)) {
        return 0;
    }
    display_rotation_dimensions(rotation, DISPLAY_EPD_WIDTH, DISPLAY_EPD_HEIGHT,
                                &canvas->width, &canvas->height);
    canvas->rotation = rotation;
    canvas->clip = (display_rect_t){0, 0, canvas->width, canvas->height};
    return canvas->width > 0 && canvas->height > 0;
}

void manual_canvas_clip_rows(manual_canvas_t *canvas, int32_t y0, int32_t rows)
{
    if (rows > DISPLAY_EPD_HEIGHT - y0) rows = DISPLAY_EPD_HEIGHT - y0;
    display_point_t a, b;
    if (rows <= 0 || !display_rotation_unmap_point(canvas->rotation,
            DISPLAY_EPD_WIDTH, DISPLAY_EPD_HEIGHT, 0, y0, &a) ||
        !display_rotation_unmap_point(canvas->rotation,
            DISPLAY_EPD_WIDTH, DISPLAY_EPD_HEIGHT, DISPLAY_EPD_WIDTH - 1,
            y0 + rows - 1, &b)) {
        canvas->clip = (display_rect_t){0};
        return;
    }
    canvas->clip = (display_rect_t){
        .x = a.x < b.x ? a.x : b.x,
        .y = a.y < b.y ? a.y : b.y,
        .width = (a.x < b.x ? b.x - a.x : a.x - b.x) + 1,
        .height = (a.y < b.y ? b.y - a.y : a.y - b.y) + 1,
    };
}

void manual_canvas_clip_rect(manual_canvas_t *canvas, int32_t x, int32_t y,
                             int32_t width, int32_t height)
{
    const int32_t right = canvas->clip.x + canvas->clip.width;
    const int32_t bottom = canvas->clip.y + canvas->clip.height;
    const int32_t left = x > canvas->clip.x ? x : canvas->clip.x;
    const int32_t top = y > canvas->clip.y ? y : canvas->clip.y;
    const int32_t end_x = x + width < right ? x + width : right;
    const int32_t end_y = y + height < bottom ? y + height : bottom;
    canvas->clip = (display_rect_t){left, top, end_x > left ? end_x - left : 0,
                                   end_y > top ? end_y - top : 0};
}

void manual_canvas_clear(const manual_canvas_t *canvas, uint8_t color)
{
    (void)canvas;
#ifdef ESP_PLATFORM
    epd_fb_fill(color & 0x03u);
#else
    (void)color;
#endif
}

void manual_canvas_pixel(const manual_canvas_t *canvas, int32_t x, int32_t y,
                         uint8_t color)
{
    display_point_t native;
    if (!map_point(canvas, x, y, &native)) {
        return;
    }
#ifdef ESP_PLATFORM
    epd_fb_set_pixel(native.x, native.y, color & 0x03u);
#else
    (void)native;
    (void)color;
#endif
}

void manual_canvas_line(const manual_canvas_t *canvas, int32_t x0, int32_t y0,
                        int32_t x1, int32_t y1, uint8_t color)
{
    /* Bresenham keeps diagonal markers useful without a temporary line. */
    int32_t dx = x1 >= x0 ? x1 - x0 : x0 - x1;
    int32_t sx = x0 < x1 ? 1 : -1;
    int32_t dy = y1 >= y0 ? y0 - y1 : y1 - y0;
    int32_t sy = y0 < y1 ? 1 : -1;
    int32_t error = dx + dy;
    while (1) {
        manual_canvas_pixel(canvas, x0, y0, color);
        if (x0 == x1 && y0 == y1) break;
        const int32_t twice = 2 * error;
        if (twice >= dy) {
            error += dy;
            x0 += sx;
        }
        if (twice <= dx) {
            error += dx;
            y0 += sy;
        }
    }
}

void manual_canvas_rect(const manual_canvas_t *canvas, int32_t x, int32_t y,
                        int32_t width, int32_t height, uint8_t color)
{
    if (width <= 0 || height <= 0) return;
    manual_canvas_line(canvas, x, y, x + width - 1, y, color);
    manual_canvas_line(canvas, x, y + height - 1, x + width - 1,
                       y + height - 1, color);
    manual_canvas_line(canvas, x, y, x, y + height - 1, color);
    manual_canvas_line(canvas, x + width - 1, y, x + width - 1,
                       y + height - 1, color);
}

void manual_canvas_rect_fill(const manual_canvas_t *canvas, int32_t x,
                             int32_t y, int32_t width, int32_t height,
                             uint8_t color)
{
    if (!canvas || width <= 0 || height <= 0) return;
    /* Clip before entering the per-pixel path; this also prevents integer
     * overflow from a malformed status rectangle. */
    if (x < canvas->clip.x) {
        width -= canvas->clip.x - x;
        x = canvas->clip.x;
    }
    if (y < canvas->clip.y) {
        height -= canvas->clip.y - y;
        y = canvas->clip.y;
    }
    const int32_t right = canvas->clip.x + canvas->clip.width;
    const int32_t bottom = canvas->clip.y + canvas->clip.height;
    if (width > right - x) width = right - x;
    if (height > bottom - y) height = bottom - y;
    if (width <= 0 || height <= 0) return;
    for (int32_t row = 0; row < height; ++row) {
        for (int32_t col = 0; col < width; ++col) {
            manual_canvas_pixel(canvas, x + col, y + row, color);
        }
    }
}

void manual_canvas_round_rect_fill(const manual_canvas_t *canvas, int32_t x,
                                    int32_t y, int32_t w, int32_t h,
                                    int32_t r, uint8_t color)
{
    if (!canvas || w <= 0 || h <= 0) return;
    if (r > w / 2) r = w / 2;
    if (r > h / 2) r = h / 2;
    if (r <= 0) { manual_canvas_rect_fill(canvas, x, y, w, h, color); return; }
    for (int32_t row = 0; row < h; ++row) {
        /* 每行的内缩量：四角用勾股反推，得到平滑圆角 */
        int32_t inset = 0;
        if (row < r) {
            const int32_t dy = r - row;
            inset = r - (int32_t)sqrtf((float)(r * r - dy * dy));
        } else if (row >= h - r) {
            const int32_t dy = row - (h - r - 1);
            inset = r - (int32_t)sqrtf((float)(r * r - dy * dy));
        }
        manual_canvas_rect_fill(canvas, x + inset, y + row, w - 2 * inset, 1, color);
    }
}

/* 只画边框，不碰内部 —— 这样黄底/白底上都能用。 */
void manual_canvas_round_rect(const manual_canvas_t *canvas, int32_t x,
                              int32_t y, int32_t w, int32_t h,
                              int32_t r, int32_t thick, uint8_t color)
{
    if (!canvas || w <= 0 || h <= 0 || thick <= 0) return;
    if (r > w / 2) r = w / 2;
    if (r > h / 2) r = h / 2;
    for (int32_t row = 0; row < h; ++row) {
        int32_t inset = 0;
        if (row < r) {
            const int32_t dy = r - row;
            inset = r - (int32_t)sqrtf((float)(r * r - dy * dy));
        } else if (row >= h - r) {
            const int32_t dy = row - (h - r - 1);
            inset = r - (int32_t)sqrtf((float)(r * r - dy * dy));
        }
        /* 左右两段竖边 */
        for (int t = 0; t < thick; ++t) {
            manual_canvas_pixel(canvas, x + inset + t, y + row, color);
            manual_canvas_pixel(canvas, x + w - 1 - inset - t, y + row, color);
        }
        /* 上下两条横边（中间段） */
        if (row < thick || row >= h - thick) {
            manual_canvas_rect_fill(canvas, x + inset, y + row, w - 2 * inset, 1, color);
        }
    }
}

static uint32_t utf8_next(const char **text)
{
    const uint8_t *p = (const uint8_t *)*text;
    if (*p == 0) return 0;
    uint32_t codepoint = *p++;
    if (codepoint < 0x80u) {
        *text = (const char *)p;
        return codepoint;
    }
    if ((codepoint & 0xe0u) == 0xc0u && p[0]) {
        const uint8_t b1 = *p++;
        codepoint = ((codepoint & 0x1fu) << 6) | (b1 & 0x3fu);
    } else if ((codepoint & 0xf0u) == 0xe0u && p[0] && p[1]) {
        const uint8_t b1 = *p++;
        const uint8_t b2 = *p++;
        codepoint = ((codepoint & 0x0fu) << 12) | ((b1 & 0x3fu) << 6) |
                    (b2 & 0x3fu);
    } else if ((codepoint & 0xf8u) == 0xf0u && p[0] && p[1] && p[2]) {
        const uint8_t b1 = *p++;
        const uint8_t b2 = *p++;
        const uint8_t b3 = *p++;
        codepoint = ((codepoint & 0x07u) << 18) | ((b1 & 0x3fu) << 12) |
                    ((b2 & 0x3fu) << 6) | (b3 & 0x3fu);
    } else {
        codepoint = '?';
    }
    *text = (const char *)p;
    return codepoint;
}

/* ────────────────────────────────────────────────────────────────────
 * 文字（R1.4.3-9 统一矢量字库）
 *
 * 汉字 / 数字 / 字母共用同一份 TTF 轮廓与同一个 em 盒：
 *   em 顶 y=0、基线 y=FONT_ASC、em 底 y=FONT_EM_H。
 *
 * 垂直映射只有一个公式（all glyphs, all sizes）：
 *   screen_y = row_y + (FONT_Y - FONT_ASC) * h / FONT_EM_H
 * 于是「基线」的屏幕位置恒为 row_y —— 同一行里不同字号、不同语言的字
 * 基线天然重合；缩放只改 h，不改基线公式。这是对齐问题的根治。
 *
 * 水平按字形真实 advance 步进（em 单位），不拉伸、不另存自身框 —— 数字
 * 与字母宽高比如实呈现，I 不会被拉成方块。
 * ──────────────────────────────────────────────────────────────────── */

/* 把 em 坐标 y 映射到屏幕行：基线（FONT_Y=FONT_ASC）落在 row_y。 */
static int32_t em_screen_y(int32_t row_y, int32_t font_y, int32_t h)
{
    return row_y + (font_y - FONT_ASC) * h / FONT_EM_H;
}

/* 单个统一字形：x=左边，baseline_y=该行基线，h=em 高度（像素）。
   返回字形右边界。扫描线 even-odd 填充，任意高度都是同一笔画风格。 */
static int32_t draw_glyph(const manual_canvas_t *c, int32_t x,
                          int32_t baseline_y, int32_t h,
                          const glyph_map_t *g, uint8_t color)
{
    if (!g || g->count == 0 || h < 6 || g->em_h == 0) return x;
    const int32_t y0 = em_screen_y(baseline_y, 0, h);
    const int32_t y1 = em_screen_y(baseline_y, FONT_EM_H, h);
    int32_t row0 = y0, row1 = y1;
    if (row0 < c->clip.y) row0 = c->clip.y;
    if (row1 > c->clip.y + c->clip.height) row1 = c->clip.y + c->clip.height;

    const int32_t em_w = g->w > 0 ? g->w : FONT_UPM * 2 / 3;
    const int32_t ink_w = em_w * h / FONT_UPM;

    for (int32_t py = row0; py < row1; ++py) {
        /* 屏幕行 -> em 行（y 已翻成向下），再 ×2 保留半像素精度 */
        const int32_t fy = (py - y0) * FONT_EM_H * 2 / (y1 - y0) + 1;
        int16_t xs[48];
        int n = 0;
        for (uint16_t ci = 0; ci < g->count; ++ci) {
            const glyph_contour_t *ct = &FONT_CONTOURS[g->first + ci];
            for (uint16_t i = 0; i < ct->count; ++i) {
                const int16_t *a = &FONT_PTS[(ct->first + i) * 2];
                const uint16_t j = (i + 1 == ct->count) ? 0 : i + 1;
                const int16_t *b = &FONT_PTS[(ct->first + j) * 2];
                const int32_t ay = a[1] * 2, by = b[1] * 2;
                if ((ay <= fy && by > fy) || (by <= fy && ay > fy)) {
                    const int32_t xi = a[0] + (fy - ay) * (b[0] - a[0]) / (by - ay);
                    if (n < (int)(sizeof(xs) / sizeof(xs[0]))) xs[n++] = (int16_t)xi;
                }
            }
        }
        if (n < 2) continue;
        for (int i = 1; i < n; ++i) {
            const int16_t v = xs[i];
            int j = i - 1;
            while (j >= 0 && xs[j] > v) { xs[j + 1] = xs[j]; --j; }
            xs[j + 1] = v;
        }
        for (int i = 0; i + 1 < n; i += 2) {
            const int32_t xa = x + (xs[i] - g->x0) * ink_w / em_w;
            const int32_t xb = x + (xs[i + 1] - g->x0) * ink_w / em_w;
            if (xb > xa) manual_canvas_rect_fill(c, xa, py, xb - xa, 1, color);
        }
    }
    return x + ink_w;
}

/* 一个字形的水平步进（em 单位 advance → 像素）+ 字距。 */
static int32_t glyph_step(int32_t h, const glyph_map_t *g)
{
    const int32_t adv = g && g->adv ? g->adv : FONT_UPM * 2 / 3;
    return adv * h / FONT_UPM + (h >= 40 ? 3 : (h >= 24 ? 2 : 1));
}

/* 核心绘制入口：UTF-8 字符串，统一 em 高度 h，基线落在 baseline_y。
   返回下一个可续写的 x。汉字 / 数字 / 字母走完全相同的路径。 */
static int32_t draw_utf8(const manual_canvas_t *c, int32_t x,
                         int32_t baseline_y, const char *text,
                         int32_t h, uint8_t color, int gap_px)
{
    if (!c || !text) return x;
    const char *p = text;
    while (*p) {
        const uint32_t cp = utf8_next(&p);
        if (cp == '\n') continue;
        if (cp == ' ') { x += h * 3 / 10 + gap_px; continue; }
        /* '-' 的 em 墨迹极扁，按轮廓画会成粗块 → 固定细横（与字库无关）。
           竖直位置对准数字墨迹的视觉中心（cap 高约 0.8h，中心 ≈ 0.4h）。 */
        if (cp == '-') {
            const int32_t t = h <= 24 ? 2 : h / 12;
            manual_canvas_rect_fill(c, x, baseline_y - h * 3 / 8,
                                    h / 3, t, color);
            x += h / 3 + gap_px;
            continue;
        }
        const glyph_map_t *g = manual_font_lookup(cp);
        if (g) {
            draw_glyph(c, x, baseline_y, h, g, color);
            x += glyph_step(h, g) + gap_px - (h >= 40 ? 3 : (h >= 24 ? 2 : 1));
        } else {
            x += h * 2 / 3 + gap_px;   /* 缺字：留白，不画方块 */
        }
        if (x >= c->clip.x + c->clip.width) break;
    }
    return x;
}

/* 统一文本宽度：与 draw_utf8 的步进完全一致，供右对齐/居中用。 */
int32_t manual_canvas_text_width(const char *text, int32_t em_h, int32_t gap_px)
{
    if (!text) return 0;
    int32_t w = 0;
    const char *p = text;
    while (*p) {
        const uint32_t cp = utf8_next(&p);
        if (cp == '\n') continue;
        if (cp == ' ') { w += em_h * 3 / 10 + gap_px; continue; }
        if (cp == '-') { w += em_h / 3 + gap_px; continue; }
        const glyph_map_t *g = manual_font_lookup(cp);
        if (g) w += (g->adv ? g->adv : FONT_UPM * 2 / 3) * em_h / FONT_UPM + gap_px;
        else   w += em_h * 2 / 3 + gap_px;
    }
    return w;
}

/* 对外 API —— y 参数是「em 盒顶部」，基线 = y + ASC*h/EM_H。
   同 h 同行时所有字形基线相同；不同 h 时用 midline API 对齐中线。 */
static int32_t em_baseline(int32_t box_top, int32_t h)
{
    return box_top + (int32_t)FONT_ASC * h / FONT_EM_H;
}

/* 按「中线」对齐：给定行中线 mid_y 与 em 高度 h，em 盒顶 = mid_y - h/2。
   这样不同字号的字（如大数字与汉字）共用同一条视觉中线。 */
static int32_t em_mid_baseline(int32_t mid_y, int32_t h)
{
    return em_baseline(mid_y - h / 2, h);
}

/* ── 对外文字 API ─────────────────────────────────────────────────── */

/* 正文：em 高度 = 48px（旧 MANUAL_CJK_L），汉字墨迹约 38px。 */
void manual_canvas_text_utf8(const manual_canvas_t *canvas, int32_t x,
                             int32_t y, const char *text, uint8_t color,
                             int scale)
{
    if (scale < 1) scale = 1;
    draw_utf8(canvas, x, em_baseline(y, 48 * scale), text, 48 * scale, color, 2);
}

void manual_canvas_text(const manual_canvas_t *canvas, int32_t x, int32_t y,
                        const char *text, uint8_t color, int scale)
{
    manual_canvas_text_utf8(canvas, x, y, text, color, scale);
}

/* 小字：em 高度 = 32px（旧 MANUAL_CJK_S），汉字墨迹约 26px。 */
void manual_canvas_text_medium(const manual_canvas_t *canvas, int32_t x,
                               int32_t y, const char *text, uint8_t color)
{
    draw_utf8(canvas, x, em_baseline(y, 32), text, 32, color, 2);
}

void manual_canvas_text_compact(const manual_canvas_t *canvas, int32_t x,
                                int32_t y, const char *text, uint8_t color)
{
    manual_canvas_text_medium(canvas, x, y, text, color);
}

/* 按给定 em 高度绘制并居中于 mid_y —— 供大数字与汉字同行对齐用。 */
void manual_canvas_text_midline(const manual_canvas_t *canvas, int32_t x,
                                int32_t mid_y, const char *text,
                                int32_t em_h, uint8_t color)
{
    draw_utf8(canvas, x, em_mid_baseline(mid_y, em_h), text, em_h, color, 2);
}

/* 离屏采样：印章旋转用。与 draw_glyph 完全同一条扫描线规则。 */
bool manual_canvas_glyph_pixel(uint32_t cp, int em_h, int px, int py)
{
    const glyph_map_t *g = manual_font_lookup(cp);
    if (!g || g->count == 0 || em_h < 6 || px < 0 || py < 0 || py >= em_h) return false;
    const int32_t y0 = em_baseline(0, em_h) - (int32_t)FONT_ASC * em_h / FONT_EM_H; /* = 0 */
    (void)y0;
    const int32_t fy = py * FONT_EM_H * 2 / em_h + 1;
    const int32_t em_w = g->w > 0 ? g->w : FONT_UPM * 2 / 3;
    const int32_t ink_w = em_w * em_h / FONT_UPM;
    int16_t xs[48];
    int n = 0;
    for (uint16_t ci = 0; ci < g->count; ++ci) {
        const glyph_contour_t *ct = &FONT_CONTOURS[g->first + ci];
        for (uint16_t i = 0; i < ct->count; ++i) {
            const int16_t *a = &FONT_PTS[(ct->first + i) * 2];
            const uint16_t j = (i + 1 == ct->count) ? 0 : i + 1;
            const int16_t *b = &FONT_PTS[(ct->first + j) * 2];
            const int32_t ay = a[1] * 2, by = b[1] * 2;
            if ((ay <= fy && by > fy) || (by <= fy && ay > fy)) {
                const int32_t xi = a[0] + (fy - ay) * (b[0] - a[0]) / (by - ay);
                if (n < (int)(sizeof(xs) / sizeof(xs[0]))) xs[n++] = (int16_t)xi;
            }
        }
    }
    if (n < 2) return false;
    for (int i = 1; i < n; ++i) {
        const int16_t v = xs[i];
        int j = i - 1;
        while (j >= 0 && xs[j] > v) { xs[j + 1] = xs[j]; --j; }
        xs[j + 1] = v;
    }
    for (int i = 0; i + 1 < n; i += 2) {
        const int32_t xa = (xs[i] - g->x0) * ink_w / em_w;
        const int32_t xb = (xs[i + 1] - g->x0) * ink_w / em_w;
        if (px >= xa && px < xb) return true;
    }
    return false;
}

bool manual_canvas_cjk_pixel(uint32_t cp, bool small, int px, int py)
{
    return manual_canvas_glyph_pixel(cp, small ? 32 : 48, px, py);
}

/* ── 数字 ─────────────────────────────────────────────────────────── */

int manual_canvas_digit_advance(int height)
{
    const glyph_map_t *g = manual_font_lookup('0');
    return g ? g->adv * height / FONT_UPM + 2 : height * 2 / 3 + 2;
}

int32_t manual_canvas_number(const manual_canvas_t *canvas, int32_t x,
                             int32_t y, const char *text, int height, uint8_t color)
{
    if (!canvas || !text || height < 12) return x;
    return draw_utf8(canvas, x, em_baseline(y, height), text, height, color, 0);
}

/* 大数字按中线对齐（与同行汉字共用 mid_y）。 */
int32_t manual_canvas_number_midline(const manual_canvas_t *canvas, int32_t x,
                                     int32_t mid_y, const char *text,
                                     int32_t em_h, uint8_t color)
{
    if (!canvas || !text || em_h < 12) return x;
    const int32_t baseline = em_mid_baseline(mid_y, em_h);
    const char *p = text;
    while (*p) {
        const uint32_t cp = utf8_next(&p);
        const glyph_map_t *g = (cp >= '0' && cp <= '9') ? manual_font_lookup(cp) : NULL;
        if (g) {
            draw_glyph(canvas, x, baseline, em_h, g, color);
            x += glyph_step(em_h, g) - (em_h >= 40 ? 3 : (em_h >= 24 ? 2 : 1));
        } else if (cp == '-') {
            /* 与 draw_utf8 同：负号竖直升到数字墨迹视觉中心（PR #20） */
            const int32_t t = em_h / 14;
            manual_canvas_rect_fill(canvas, x, baseline - em_h * 3 / 8, em_h / 3, t, color);
            x += em_h / 2;
        } else {
            x += em_h * 2 / 3;
        }
    }
    return x;
}

/* ---- 天气图形 ----------------------------------------------------------
 * 全部按「中心 + 边长」参数化：同样的代码缩到 48 px 画页脚、放到 140 px
 * 当主视觉都成立。图形语言取自 V5 设计稿：太阳实心黄 + 黑圈，云是白底
 * 黑边的圆团，雨/雪/雷用黑与红黄点缀，全程不出现蓝色（四色屏没有蓝）。 */

static void icon_disc(const manual_canvas_t *canvas, int x, int y, int radius, uint8_t ink)
{
    int half_width = radius;
    for (int row = 0; row <= radius; ++row) {
        while (half_width * half_width + row * row > radius * radius) --half_width;
        manual_canvas_rect_fill(canvas, x - half_width, y + row, half_width * 2 + 1, 1, ink);
        if (row != 0) {
            manual_canvas_rect_fill(canvas, x - half_width, y - row, half_width * 2 + 1, 1, ink);
        }
    }
}

/* 方形笔刷的粗线：几次 parallel line 就够，不用再做圆头。 */
static void icon_thick(const manual_canvas_t *canvas, int x0, int y0, int x1, int y1,
                       int thickness, uint8_t ink)
{
    if (thickness < 1) thickness = 1;
    const int half = thickness / 2;
    for (int oy = -half; oy <= half; ++oy) {
        for (int ox = -half; ox <= half; ++ox) {
            manual_canvas_line(canvas, x0 + ox, y0 + oy, x1 + ox, y1 + oy, ink);
        }
    }
}

static void icon_sun(const manual_canvas_t *canvas, int cx, int cy, int radius)
{
    /* 八条光芒，长度 10/100 的图形边长左右，实心圆收口。 */
    static const int8_t ray[8][2] = {
        {0, -10}, {7, -7}, {10, 0}, {7, 7}, {0, 10}, {-7, 7}, {-10, 0}, {-7, -7},
    };
    for (int i = 0; i < 8; ++i) {
        const int inner = radius + radius / 4 + 2;
        const int outer = radius + radius / 2 + 6;
        icon_thick(canvas, cx + ray[i][0] * inner / 10, cy + ray[i][1] * inner / 10,
                   cx + ray[i][0] * outer / 10, cy + ray[i][1] * outer / 10,
                   3, MANUAL_COLOR_BLACK);
    }
    icon_disc(canvas, cx, cy, radius + 2, MANUAL_COLOR_BLACK);
    icon_disc(canvas, cx, cy, radius, MANUAL_COLOR_YELLOW);
    /* 左上白高光：破掉纯色圆的扁平感（Meteocons 的经典小手法）。 */
    icon_disc(canvas, cx - radius / 3, cy - radius / 3, radius / 4 + 1,
              MANUAL_COLOR_WHITE);
}

/* 云：三个圆团 + 一条底边。可配色版（R1.4.3-16）：
 * fill/ink 两遍画法 —— 先整块 ink 剪影，再把同形状内缩 3 px 用 fill 盖一遍，
 * ink 留在差集里 = 沿轮廓的一圈线。**不能**一块一块地「先黑后白」：
 * 后一块的白会把前一块的黑边吃掉，接缝处就断线（第一版就是这么断的）。
 * fill = ink = 黑 即实心乌云（雷雨 / 阴天的后层云）。 */
static void icon_cloud_paint(const manual_canvas_t *canvas, int cx, int cy,
                             int w, int h, uint8_t fill, uint8_t ink)
{
    const int rl = w * 19 / 100;
    const int rm = w * 23 / 100;
    const int rr = w * 17 / 100;
    const int lx = cx - w * 24 / 100;
    const int rx = cx + w * 26 / 100;
    const int by = cy + h / 2;          /* 云底（平底） */
    const int mx = cx;
    const int my = cy - h / 2 + rm;

    for (int pass = 0; pass < 2; ++pass) {
        const int t = pass == 0 ? 0 : 3;
        const uint8_t c2 = pass == 0 ? ink : fill;
        icon_disc(canvas, lx, by - rl, rl - t, c2);
        icon_disc(canvas, mx, my, rm - t, c2);
        icon_disc(canvas, rx, by - rr, rr - t, c2);
        /* 内缩那遍底边也要抬 t，否则白把底边压平、黑线整条消失。 */
        manual_canvas_rect_fill(canvas, lx + t, by - rl + t,
                                w * 50 / 100 - t * 2, rl - t * 2, c2);
    }
}

static void icon_cloud(const manual_canvas_t *canvas, int cx, int cy, int w, int h)
{
    icon_cloud_paint(canvas, cx, cy, w, h, MANUAL_COLOR_WHITE, MANUAL_COLOR_BLACK);
}

/* 实心乌云：雷雨 / 阴天用作后层，压出层次。 */
static void icon_cloud_solid(const manual_canvas_t *canvas, int cx, int cy, int w, int h)
{
    icon_cloud_paint(canvas, cx, cy, w, h, MANUAL_COLOR_BLACK, MANUAL_COLOR_BLACK);
}

void manual_canvas_weather_glyph(const manual_canvas_t *canvas, int32_t cx,
                                 int32_t cy, int32_t size,
                                 weather_condition_t condition)
{
    if (!canvas || size < 24) return;

    const int s = size;
    const int cw = s * 78 / 100, ch = s * 46 / 100;

    switch (condition) {
    case WEATHER_CLEAR:
        icon_sun(canvas, cx, cy, s * 28 / 100);
        break;

    case WEATHER_PARTLY_CLOUDY:
        /* 太阳在右上方、云在左下压住它的一角（Meteocons 的经典构图）。
           云只盖住日轮的边缘，光芒留在外面才看得出是「晴转多云」。 */
        icon_sun(canvas, cx + s * 16 / 100, cy - s * 22 / 100, s * 18 / 100);
        icon_cloud(canvas, cx - s * 6 / 100, cy + s * 16 / 100, s * 76 / 100, s * 44 / 100);
        break;

    case WEATHER_OVERCAST:
        /* 后层一朵实心黑云压左上，前层白云描边 —— 双层才有「阴」的层次。 */
        icon_cloud_solid(canvas, cx - s * 15 / 100, cy - s * 23 / 100, s * 58 / 100, s * 33 / 100);
        icon_cloud(canvas, cx + s * 5 / 100, cy + s * 5 / 100, cw, ch);
        break;

    case WEATHER_RAIN:
        icon_cloud(canvas, cx, cy - s * 15 / 100, cw, ch);
        for (int i = 0; i < 3; ++i) {
            const int dx = cx + (i - 1) * s * 17 / 100;
            const int top = cy + s * 20 / 100 + (i & 1) * s * 3 / 100;
            /* 红色雨滴 + 圆头：四色屏上黑滴不显眼，红滴才有「降水」的语义。 */
            icon_thick(canvas, dx + s * 2 / 100, top, dx - s * 3 / 100,
                       top + s * 12 / 100, 5, MANUAL_COLOR_RED);
            icon_disc(canvas, dx + s * 2 / 100, top, 3, MANUAL_COLOR_RED);
        }
        break;

    case WEATHER_THUNDER:
        /* 乌云实心 + 双段黄色闪电（黑描边垫底）：四色屏上对比最强的雷雨画法。 */
        icon_cloud_solid(canvas, cx, cy - s * 18 / 100, cw, ch);
        icon_thick(canvas, cx + s * 10 / 100, cy + s * 8 / 100,
                   cx - s * 6 / 100, cy + s * 36 / 100, 13, MANUAL_COLOR_BLACK);
        icon_thick(canvas, cx + s * 10 / 100, cy + s * 8 / 100,
                   cx - s * 6 / 100, cy + s * 36 / 100, 8, MANUAL_COLOR_YELLOW);
        icon_thick(canvas, cx + s * 2 / 100, cy + s * 28 / 100,
                   cx - s * 12 / 100, cy + s * 54 / 100, 13, MANUAL_COLOR_BLACK);
        icon_thick(canvas, cx + s * 2 / 100, cy + s * 28 / 100,
                   cx - s * 12 / 100, cy + s * 54 / 100, 8, MANUAL_COLOR_YELLOW);
        break;

    case WEATHER_SNOW:
        icon_cloud(canvas, cx, cy - s * 15 / 100, cw, ch);
        for (int i = 0; i < 3; ++i) {
            const int dx = cx + (i - 1) * s * 17 / 100;
            const int dy = cy + s * 28 / 100 + (i & 1) * s * 4 / 100;
            const int r = s * 6 / 100 + 2;
            icon_thick(canvas, dx - r, dy, dx + r, dy, 3, MANUAL_COLOR_BLACK);
            icon_thick(canvas, dx - r * 2 / 3, dy - r * 2 / 3, dx + r * 2 / 3, dy + r * 2 / 3,
                       3, MANUAL_COLOR_BLACK);
            icon_thick(canvas, dx - r * 2 / 3, dy + r * 2 / 3, dx + r * 2 / 3, dy - r * 2 / 3,
                       3, MANUAL_COLOR_BLACK);
            /* 红色雪心：黑枝 + 红毂，四色屏上的雪花更有精神。 */
            icon_disc(canvas, dx, dy, s * 3 / 100 + 1, MANUAL_COLOR_RED);
        }
        break;

    case WEATHER_HAZE:
        icon_cloud(canvas, cx, cy - s * 20 / 100, s * 66 / 100, s * 38 / 100);
        for (int i = 0; i < 3; ++i) {
            const int y = cy + s * 14 / 100 + i * s * 11 / 100;
            const int x = cx - s * 30 / 100 + i * s * 4 / 100;
            const uint8_t ink = i == 1 ? MANUAL_COLOR_RED : MANUAL_COLOR_BLACK;
            manual_canvas_rect_fill(canvas, x, y, s * 46 / 100, 3, ink);
            manual_canvas_rect_fill(canvas, x + s * 16 / 100, y + 4, s * 30 / 100, 2, ink);
        }
        break;

    default:
        icon_cloud(canvas, cx, cy - s * 8 / 100, cw, ch);
        for (int i = 0; i < 3; ++i) {
            icon_disc(canvas, cx + (i - 1) * s * 10 / 100, cy + s * 34 / 100, 2,
                      MANUAL_COLOR_BLACK);
        }
        break;
    }
}

void manual_canvas_wifi_icon(const manual_canvas_t *canvas, int32_t x,
                             int32_t y, bool connected, uint8_t color,
                             int scale)
{
    if (!canvas || scale < 1) return;
    const int s = scale;
    manual_canvas_line(canvas, x + 1 * s, y + 5 * s, x + 8 * s,
                       y + 1 * s, color);
    manual_canvas_line(canvas, x + 8 * s, y + 1 * s, x + 15 * s,
                       y + 5 * s, color);
    manual_canvas_line(canvas, x + 4 * s, y + 9 * s, x + 8 * s,
                       y + 6 * s, color);
    manual_canvas_line(canvas, x + 8 * s, y + 6 * s, x + 12 * s,
                       y + 9 * s, color);
    manual_canvas_rect_fill(canvas, x + 7 * s, y + 12 * s, 3 * s, 3 * s,
                            connected ? color : MANUAL_COLOR_WHITE);
    if (!connected) {
        manual_canvas_line(canvas, x + 1 * s, y + 15 * s, x + 15 * s,
                           y + 1 * s, color);
    }
}
