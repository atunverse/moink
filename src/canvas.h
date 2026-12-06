#ifndef CANVAS_H
#define CANVAS_H

#include <stdint.h>
#include "pomo_font.h"

/* 1bpp 单色画布：行优先、MSB 优先，bit=1 表示着墨（黑）。 */
typedef struct {
    uint8_t *buf;
    int w, h;
} cv_t;

void cv_init(cv_t *c, uint8_t *buf, int w, int h);
void cv_clear(cv_t *c, int v);
int  cv_get(const cv_t *c, int x, int y);
void cv_px(cv_t *c, int x, int y, int v);
void cv_fill(cv_t *c, int x, int y, int w, int h, int v);

/* 反白块：白底 + 黑框（墨水屏没有灰阶，分组只能靠实线框） */
void cv_box(cv_t *c, int x, int y, int w, int h, int border);

/* 1bpp 位图绘制（带缩放：scale=1 原尺寸，2=2x 最近邻） */
void cv_blit(cv_t *c, const gf_glyph_t *g, int x, int y, int scale, int v);

/* 中文/拉丁文本（UTF-8），返回绘制宽度 */
int cv_text(cv_t *c, const char *utf8, int x, int y, int px);

/* 数字串（0-9 与 ':'），等宽排版；scale 以 168px 为基准（1=168, 0.5=84） */
int cv_num_str(cv_t *c, const char *s, int x, int y, int px);

#endif
