#!/usr/bin/env python
# -*- coding: utf-8 -*-
"""生成番茄钟用的最小字模（数字 168px / 中文 32px / 拉丁 20px）。

用法：python tools/gen_pomo_font.py
输出：src/pomo_font.c  src/pomo_font.h

位图约定：1bpp，MSB 优先，bit=1 表示着墨（要画成黑色）。
数字画布固定（宽 110 x 高 168），保证等宽排版；中文 32x32；拉丁 20x24。
"""
import os
from PIL import Image, ImageDraw, ImageFont

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
FONT = r"C:\Windows\Fonts\msyhbd.ttc"

CN_CHARS = "正在专注写安全周报第个今日累计休息中放松一下站起来走两步已完成番茄分钟提醒"
LATIN = "ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789:/·.-"


def render(ch, w, h, size, font_path=FONT):
    img = Image.new("L", (w, h), 255)
    d = ImageDraw.Draw(img)
    f = ImageFont.truetype(font_path, size)
    bb = d.textbbox((0, 0), ch, font=f)
    tw, th = bb[2] - bb[0], bb[3] - bb[1]
    x = (w - tw) // 2 - bb[0]
    y = (h - th) // 2 - bb[1]
    d.text((x, y), ch, font=f, fill=0)

    stride = (w + 7) // 8
    buf = bytearray(stride * h)
    for yy in range(h):
        for xx in range(w):
            if img.getpixel((xx, yy)) < 128:
                buf[yy * stride + (xx >> 3)] |= 0x80 >> (xx & 7)
    return bytes(buf)


def c_array(name, data):
    lines = ["static const uint8_t %s[] = {" % name]
    for i in range(0, len(data), 16):
        lines.append("    " + ",".join("0x%02X" % b for b in data[i:i + 16]) + ",")
    lines.append("};")
    return "\n".join(lines)


def main():
    out_c = []
    out_h = []

    # ---------- 数字：0-9 与冒号 ----------
    num_specs = []
    for i, ch in enumerate("0123456789"):
        num_specs.append((ch, render(ch, 110, 168, 168)))
    num_specs.append((":", render(":", 44, 168, 168)))

    arrays = []
    table = []
    for idx, (ch, bits) in enumerate(num_specs):
        w = 110 if ch != ":" else 44
        arrays.append(c_array("g_n%d" % idx, bits))
        table.append("    { 0x%04X, %d, %d, %d, g_n%d }," % (ord(ch), w, 168, (w + 7) // 8, idx))
    out_c.append("/* ---------- 数字 168px ---------- */")
    out_c.extend(arrays)
    out_c.append("const gf_glyph_t gf_num_table[11] = {")
    out_c.extend(table)
    out_c.append("};")

    # ---------- 中文 32px ----------
    cn_arrays = []
    cn_table = []
    seen = set()
    n = 0
    for ch in CN_CHARS:
        if ch in seen:
            continue
        seen.add(ch)
        bits = render(ch, 32, 32, 32)
        cn_arrays.append(c_array("g_c%d" % n, bits))
        cn_table.append("    { 0x%04X, 32, 32, 4, g_c%d }," % (ord(ch), n))
        n += 1
    out_c.append("/* ---------- 中文 32px（%d 字） ---------- */" % n)
    out_c.extend(cn_arrays)
    out_c.append("const gf_glyph_t gf_cn_table[%d] = {" % n)
    out_c.extend(cn_table)
    out_c.append("};")
    out_c.append("const int gf_cn_count = %d;" % n)

    # ---------- 拉丁 20px ----------
    la_arrays = []
    la_table = []
    m = 0
    for ch in LATIN:
        if ch in seen:
            continue
        seen.add(ch)
        bits = render(ch, 20, 24, 20)
        la_arrays.append(c_array("g_l%d" % m, bits))
        la_table.append("    { 0x%04X, 20, 24, 3, g_l%d }," % (ord(ch), m))
        m += 1
    out_c.append("/* ---------- 拉丁 20px（%d 字） ---------- */" % m)
    out_c.extend(la_arrays)
    out_c.append("const gf_glyph_t gf_la_table[%d] = {" % m)
    out_c.extend(la_table)
    out_c.append("};")
    out_c.append("const int gf_la_count = %d;" % m)

    header = """#ifndef POMO_FONT_H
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
"""
    src = ('/* 自动生成，勿手改 —— tools/gen_pomo_font.py */\n'
           '#include "pomo_font.h"\n\n' + "\n".join(out_c) + "\n")

    with open(os.path.join(ROOT, "src", "pomo_font.c"), "w", encoding="utf-8", newline="\n") as f:
        f.write(src)
    with open(os.path.join(ROOT, "src", "pomo_font.h"), "w", encoding="utf-8", newline="\n") as f:
        f.write(header)

    print("cn=%d latin=%d num=11" % (n, m))
    print("pomo_font.c %.1f KB" % (len(src.encode("utf-8")) / 1024))


if __name__ == "__main__":
    main()
