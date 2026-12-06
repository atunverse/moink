#ifndef POMO_FONT_H
#define POMO_FONT_H

#include <stdint.h>

typedef struct {
    uint16_t cp;        /* Unicode（数字表忽略，按索引取） */
    uint16_t w, h;
    uint16_t stride;    /* 每行字节数 */
    const uint8_t *bits;/* 1bpp，MSB 优先，1=着墨 */
} gf_glyph_t;

extern const gf_glyph_t gf_num_table[11];   /* '0'..'9' 然后 ':' */
extern const gf_glyph_t gf_cn_table[];
extern const int gf_cn_count;
extern const gf_glyph_t gf_la_table[];
extern const int gf_la_count;

#endif
