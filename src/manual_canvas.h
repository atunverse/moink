/*
 * Small immediate-mode canvas for the four-colour EPD.
 *
 * The canvas deliberately owns no pixel buffer.  It writes directly to the
 * driver's 2bpp framebuffer one pixel at a time, which keeps the ESP32-C3
 * heap usage constant at one EPD framebuffer.  Rotation is applied while
 * drawing, so callers can lay out a page in the current logical orientation.
 */
#ifndef MANUAL_CANVAS_H
#define MANUAL_CANVAS_H

#include <stdbool.h>
#include <stdint.h>

#include "rotation.h"
#include "weather_client.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    MANUAL_COLOR_BLACK = 0,
    MANUAL_COLOR_WHITE = 1,
    MANUAL_COLOR_YELLOW = 2,
    MANUAL_COLOR_RED = 3,
} manual_color_t;

typedef struct {
    display_rotation_t rotation;
    int32_t width;
    int32_t height;
    display_rect_t clip;
} manual_canvas_t;

/* Returns false for an invalid rotation or a missing framebuffer. */
int manual_canvas_init(manual_canvas_t *canvas, display_rotation_t rotation);
/* Restrict drawing to the active native row range before doing pixel work. */
void manual_canvas_clip_rows(manual_canvas_t *canvas, int32_t y0, int32_t rows);
void manual_canvas_clip_rect(manual_canvas_t *canvas, int32_t x, int32_t y,
                             int32_t width, int32_t height);
void manual_canvas_clear(const manual_canvas_t *canvas, uint8_t color);
void manual_canvas_pixel(const manual_canvas_t *canvas, int32_t x, int32_t y,
                         uint8_t color);
void manual_canvas_line(const manual_canvas_t *canvas, int32_t x0, int32_t y0,
                        int32_t x1, int32_t y1, uint8_t color);
void manual_canvas_rect(const manual_canvas_t *canvas, int32_t x, int32_t y,
                        int32_t width, int32_t height, uint8_t color);
void manual_canvas_rect_fill(const manual_canvas_t *canvas, int32_t x,
                             int32_t y, int32_t width, int32_t height,
                             uint8_t color);
/* 圆角矩形：半径自动收敛到 min(w,h)/2， concentric 内元素可复用。 */
void manual_canvas_round_rect_fill(const manual_canvas_t *canvas, int32_t x,
                                   int32_t y, int32_t width, int32_t height,
                                   int32_t radius, uint8_t color);
void manual_canvas_round_rect(const manual_canvas_t *canvas, int32_t x,
                              int32_t y, int32_t width, int32_t height,
                              int32_t radius, int32_t thick, uint8_t color);

/* Flash-resident high-resolution ASCII and curated CJK glyphs. Unknown
 * Unicode code points are rendered as blank cells. */
void manual_canvas_text(const manual_canvas_t *canvas, int32_t x, int32_t y,
                        const char *text, uint8_t color, int scale);
void manual_canvas_text_utf8(const manual_canvas_t *canvas, int32_t x,
                             int32_t y, const char *text, uint8_t color,
                             int scale);
/* Smaller labels are downsampled directly from the MiSans glyph in constant
 * stack space; useful for status/footer rows without another font buffer. */
void manual_canvas_text_compact(const manual_canvas_t *canvas, int32_t x,
                                int32_t y, const char *text, uint8_t color);
/* 文本宽度（与绘制步进一致），供右对齐/居中。 */
int32_t manual_canvas_text_width(const char *text, int32_t em_h, int32_t gap_px);
/* 按中线对齐绘制（不同字号共用同一条视觉中线）。 */
void manual_canvas_text_midline(const manual_canvas_t *canvas, int32_t x,
                                int32_t mid_y, const char *text,
                                int32_t em_h, uint8_t color);
/* Slightly larger compact MiSans text (20 px CJK / 10x15 px ASCII), drawn
 * directly from flash glyphs without an intermediate framebuffer. */
void manual_canvas_text_medium(const manual_canvas_t *canvas, int32_t x,
                               int32_t y, const char *text, uint8_t color);
/* Draw numbers with the calendar typeface and return the next horizontal position. */
/* 离屏文字采样：给旋转印章这类需要先变换再落笔的场合用。
 * 两个函数都只回答「字形在 (px,py) 有没有墨」，不碰帧缓冲。
 * cjk_small=1 取 32 px 小字，0 取 48 px 正文。 */
bool manual_canvas_glyph_pixel(uint32_t codepoint, int em_h, int px, int py);
bool manual_canvas_cjk_pixel(uint32_t codepoint, bool cjk_small, int px, int py);
int manual_canvas_digit_advance(int height);
int32_t manual_canvas_number(const manual_canvas_t *canvas, int32_t x,
                             int32_t y, const char *text, int height, uint8_t color);
int32_t manual_canvas_number_midline(const manual_canvas_t *canvas, int32_t x,
                                     int32_t mid_y, const char *text,
                                     int32_t em_h, uint8_t color);

/* Small procedural icons keep weather/status semantics visible without an
 * icon font or another image buffer. */
/* 以 (cx,cy) 为中心、边长 size 的天气图形（四色、粗描边，可任意放大）。
 * 之所以不用点阵图标：同一个图形在 48px 小格和 140px 主视觉里都能用。 */
void manual_canvas_weather_glyph(const manual_canvas_t *canvas, int32_t cx,
                                 int32_t cy, int32_t size,
                                 weather_condition_t condition);
void manual_canvas_wifi_icon(const manual_canvas_t *canvas, int32_t x,
                             int32_t y, bool connected, uint8_t color,
                             int scale);

#ifdef __cplusplus
}
#endif

#endif /* MANUAL_CANVAS_H */
