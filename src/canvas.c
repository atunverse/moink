#include "canvas.h"

#include <string.h>

void cv_init(cv_t *c, uint8_t *buf, int w, int h)
{
    c->buf = buf;
    c->w = w;
    c->h = h;
}

void cv_clear(cv_t *c, int v)
{
    memset(c->buf, v ? 0xFF : 0x00, (size_t)((c->w + 7) / 8) * (size_t)c->h);
}

int cv_get(const cv_t *c, int x, int y)
{
    if (x < 0 || y < 0 || x >= c->w || y >= c->h) return 0;
    int stride = (c->w + 7) / 8;
    return (c->buf[y * stride + (x >> 3)] >> (7 - (x & 7))) & 1;
}

void cv_px(cv_t *c, int x, int y, int v)
{
    if (x < 0 || y < 0 || x >= c->w || y >= c->h) return;
    int stride = (c->w + 7) / 8;
    uint8_t *p = &c->buf[y * stride + (x >> 3)];
    uint8_t bit = (uint8_t)(0x80 >> (x & 7));
    if (v) *p |= bit; else *p &= (uint8_t)~bit;
}

void cv_fill(cv_t *c, int x, int y, int w, int h, int v)
{
    for (int j = 0; j < h; j++)
        for (int i = 0; i < w; i++)
            cv_px(c, x + i, y + j, v);
}

void cv_box(cv_t *c, int x, int y, int w, int h, int border)
{
    if (w <= 0 || h <= 0) return;
    cv_fill(c, x, y, w, h, 0);                       /* 白底：直接清成不着墨 */
    if (border <= 0) return;
    cv_fill(c, x, y, w, border, 1);                  /* 上 */
    cv_fill(c, x, y + h - border, w, border, 1);     /* 下 */
    cv_fill(c, x, y, border, h, 1);                  /* 左 */
    cv_fill(c, x + w - border, y, border, h, 1);     /* 右 */
}

void cv_blit(cv_t *c, const gf_glyph_t *g, int x, int y, int scale, int v)
{
    if (!g || !g->bits || scale <= 0) return;
    for (int j = 0; j < g->h; j++) {
        const uint8_t *row = g->bits + (size_t)j * g->stride;
        for (int i = 0; i < g->w; i++) {
            if (!((row[i >> 3] >> (7 - (i & 7))) & 1)) continue;
            if (scale == 1) {
                cv_px(c, x + i, y + j, v);
            } else {
                for (int dy = 0; dy < scale; dy++)
                    for (int dx = 0; dx < scale; dx++)
                        cv_px(c, x + i * scale + dx, y + j * scale + dy, v);
            }
        }
    }
}

static uint32_t utf8_next(const char **p)
{
    const unsigned char *s = (const unsigned char *)*p;
    uint32_t cp;
    if (s[0] < 0x80) {
        *p += 1;
        return s[0];
    }
    if ((s[0] >> 5) == 0x6 && s[1]) {
        cp = ((uint32_t)(s[0] & 0x1F) << 6) | (s[1] & 0x3F);
        *p += 2;
        return cp;
    }
    if ((s[0] >> 4) == 0xE && s[1] && s[2]) {
        cp = ((uint32_t)(s[0] & 0x0F) << 12) |
             ((uint32_t)(s[1] & 0x3F) << 6) | (s[2] & 0x3F);
        *p += 3;
        return cp;
    }
    *p += 1;
    return 0;
}

static const gf_glyph_t *find_glyph(uint32_t cp)
{
    for (int i = 0; i < gf_cn_count; i++)
        if (gf_cn_table[i].cp == cp) return &gf_cn_table[i];
    for (int i = 0; i < gf_la_count; i++)
        if (gf_la_table[i].cp == cp) return &gf_la_table[i];
    return NULL;
}

int cv_text(cv_t *c, const char *utf8, int x, int y, int px)
{
    int cx = x;
    const char *p = utf8;
    while (*p) {
        uint32_t cp = utf8_next(&p);
        if (cp == 0) continue;
        if (cp == ' ') { cx += px / 3; continue; }

        const gf_glyph_t *g = find_glyph(cp);
        if (!g) {                       /* 缺字：画方框占位（与方案约定一致） */
            cv_box(c, cx, y, px * 5 / 8, px, 2);
            cx += px * 5 / 8 + 2;
            continue;
        }
        /* 字库里中文按 32px、拉丁按 20px 生成；这里按目标 px 做整数/半整数缩放 */
        int base = (cp < 0x80) ? 20 : 32;
        int scale = px / base;
        if (scale <= 0) scale = 1;
        int w = g->w * scale;
        cv_blit(c, g, cx, y + (px - g->h * scale) / 2, scale, 1);
        cx += w + (px >= 32 ? 2 : 1);
    }
    return cx - x;
}

int cv_num_str(cv_t *c, const char *s, int x, int y, int px)
{
    /* 数字字模按 168px 高生成，宽度 110（冒号 44） */
    int scale_num = (px + 84) / 168;         /* 1=168, 2=336, 0 时按 1 */
    if (scale_num < 1) scale_num = 1;
    int cx = x;
    for (const char *p = s; *p; p++) {
        int idx;
        if (*p >= '0' && *p <= '9') idx = *p - '0';
        else if (*p == ':') idx = 10;
        else continue;
        const gf_glyph_t *g = &gf_num_table[idx];
        cv_blit(c, g, cx, y, scale_num, 1);
        cx += g->w * scale_num;
    }
    return cx - x;
}
