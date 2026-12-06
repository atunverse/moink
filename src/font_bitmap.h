#ifndef MANUAL_FONT_BITMAP_H
#define MANUAL_FONT_BITMAP_H

#include <stdint.h>

/* ════════════════════════════════════════════════════════════════════
 * 统一矢量字库（R1.4.3-9）
 *
 * 汉字 / 数字 / 字母全部来自同一份 TTF（HarmonyOS Sans SC Bold）的同一套
 * 轮廓，共用同一个 em 盒。旧版「汉字点阵 + ASCII 矢量」的双系统是
 * 「同一词组里汉字基线不齐 / 字母数字汉字基线不齐」的根因 —— 点阵逐字
 * 裁切 bbox 再居中，把每个字的基线各自平移了。
 *
 * em 盒（取自 TTF head/hhea，由 gen_font.py 写出实际值）：
 *   em 顶 y=0, 基线 y=ASC, em 底 y=EM_H(=ASC-DSC)。
 * 所有字形都按同一个公式映射到屏幕：
 *   screen_y = row_y + (FONT_Y - ASC) * h / EM_H
 * 于是基线的屏幕位置恒 = row_y（同 h 同行），天生对齐。
 * ════════════════════════════════════════════════════════════════════ */
extern const int FONT_UPM;
extern const int FONT_ASC;
extern const int FONT_DSC;
extern const int FONT_EM_H;

typedef struct { uint16_t first; uint16_t count; } glyph_contour_t;

/* codepoint + 轮廓范围 + 水平自身框 + advance + em 高。
   垂直方向不存自身框：**所有字形共用 em 盒**，这是基线对齐的前提。 */
typedef struct {
    uint32_t codepoint;
    uint16_t first;
    uint16_t count;
    int16_t  x0;
    uint16_t w;
    uint16_t adv;
    uint16_t em_h;
} glyph_map_t;

extern const int16_t FONT_PTS[];
extern const glyph_contour_t FONT_CONTOURS[];
extern const glyph_map_t FONT_GLYPHS[];
extern const unsigned FONT_GLYPH_COUNT;

/* 按 Unicode 码位查字形；未知返回 NULL（画空白，不报错）。 */
const glyph_map_t *manual_font_lookup(uint32_t codepoint);

#endif /* MANUAL_FONT_BITMAP_H */
