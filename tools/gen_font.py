#!/usr/bin/env python
# -*- coding: utf-8 -*-
"""生成 src/font_bitmap.c —— **统一矢量字库**（汉字 + 数字 + 字母同源）。

为什么重写（R1.4.3-9，用户反馈「同一词组里汉字基线不齐 / 字母数字汉字基线不齐」）：
旧版是「汉字两档点阵 + ASCII 矢量」的混合系统。点阵版 render_bitmap 对每个字
单独 getbbox() 裁切再居中贴进格子 —— **每个字的墨迹被各自平移**，于是「出」「行」
的基线天然不同；ASCII 又用经验比例 glyph_box 去凑，只能在某一档接近。这是设计缺陷，
调坐标永远修不好。

本版只有一个字库：思源黑体（Source Han Sans CN **Medium**）的矢量轮廓，汉字/数字/字母全部同一套。
（R1.4.3-11 由 Bold 改 Medium：Bold 笔画挤满字面、字内白空间过小，用户看着「矮胖」；
 V5 设计稿正文即 400/500 字重，Medium 与之观感一致，墨水屏 27px 以上仍清晰可读。）
关键三条铁律：
1. **同一个 em 盒**：UPM=1000、ASC=940、DSC=-232（设计方框比例的固定 em 盒，
   不用字体自带的 hhea 行高盒 —— 思源的行高盒 1448 会让汉字只剩 69% 高、
   显得矮胖；详见 main() 内注释）。
   所有字形共用这条基线和 ascent/descent，不存「自身垂直框」、不做单独裁切。
2. **垂直统一映射**：字形 em 坐标 y -> 屏幕 y 由 (ASC-y)*h/EM_H 统一换算，
   h = 目标 em 高度。不同字号的基线位置 = 行顶 + ASC*h/EM_H，天生对齐。
3. **水平按真实字宽**：每个字形存自身 x0/w（em 单位），步进 = w*h/UPM + 字距，
   数字/字母比例如实、不再有 I 被拉成方块的问题。

放大缩小一律走矢量扫描线（任意 h），不再有 4× 放大降采样或双档点阵。

用法：
    python tools/gen_font.py            # 重新生成 src/font_bitmap.c
    python tools/gen_font.py --dry      # 只估算体积
"""
import argparse
import glob
import math
import os
import re
import sys

from fontTools.pens.basePen import BasePen
from fontTools.ttLib import TTFont

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
SRC = os.path.join(ROOT, "src", "font_bitmap.c")
FONT_PATH = os.path.join(ROOT, "fonts", "SourceHanSansCN-Medium.otf")

RDP_EPS = 1.4                 # 轮廓简化容差（em=1000 单位）
FLATTEN_STEPS = 9             # 贝塞尔采样步数

EXTRA = (
    "墨印看板日历天气时钟今明昨天星期一二三四五六日"
    "年月号第周更新网络在线未连接已同步等待正在准备"
    "晴多云阴雨雷阵雾霾转度最高最低湿体感空气优良好中差轻污染指数"
    "时空开启关闭设置屏幕方向颠倒余量电量充足"
    "上下午早晚节假日春清明劳动端午中秋国庆元旦"
    "极简月历台历海报数据卡三日未来最高最低风速西北空气质量"
    "刻钟分秒刻度认真生活正在同步打开关闭切换翻页"
)


def strip_comments(text):
    """剥掉 C 注释再做字面量扫描：注释里孤立的引号会让朴素正则跨行配对，
    把整段注释中文当成字符串收进字库（白占 Flash，且和图标门禁口径不一致）。"""
    out = []
    i, n = 0, len(text)
    while i < n:
        c = text[i]
        if c == '"' or c == "'":
            q = c
            out.append(c)
            i += 1
            while i < n:
                out.append(text[i])
                if text[i] == '\\' and i + 1 < n:
                    out.append(text[i + 1])
                    i += 2
                    continue
                if text[i] == q:
                    i += 1
                    break
                i += 1
            continue
        if c == '/' and i + 1 < n and text[i + 1] == '/':
            while i < n and text[i] != '\n':
                i += 1
            continue
        if c == '/' and i + 1 < n and text[i + 1] == '*':
            i += 2
            while i + 1 < n and not (text[i] == '*' and text[i + 1] == '/'):
                i += 1
            i += 2
            continue
        out.append(c)
        i += 1
    return "".join(out)


def source_chars():
    chars = set()
    for path in glob.glob(os.path.join(ROOT, "src", "*.c")):
        text = strip_comments(open(path, encoding="utf-8").read())
        for lit in re.findall(r'"((?:[^"\\\n]|\\.)*)"', text):
            for ch in lit:
                if ord(ch) > 0x7f:
                    chars.add(ch)
    return chars


def unique(text):
    out, seen = [], set()
    for ch in text:
        if ch not in seen:
            seen.add(ch)
            out.append(ch)
    return out


class FlattenPen(BasePen):
    """把 TrueType 轮廓展开成折线（二次贝塞尔按固定步数采样）。"""

    def __init__(self, glyphSet, steps=8):
        super().__init__(glyphSet)
        self.steps = steps
        self.contours = []
        self.cur = []

    def _moveTo(self, pt):
        if len(self.cur) > 2:
            self.contours.append(self.cur)
        self.cur = [pt]

    def _lineTo(self, pt):
        self.cur.append(pt)

    def _qCurveToOne(self, p1, p2):
        p0 = self.cur[-1]
        for i in range(1, self.steps + 1):
            t = i / self.steps
            x = (1 - t) ** 2 * p0[0] + 2 * (1 - t) * t * p1[0] + t * t * p2[0]
            y = (1 - t) ** 2 * p0[1] + 2 * (1 - t) * t * p1[1] + t * t * p2[1]
            self.cur.append((x, y))

    def _curveToOne(self, p1, p2, p3):
        p0 = self.cur[-1]
        for i in range(1, self.steps + 1):
            t = i / self.steps
            u = 1 - t
            x = u ** 3 * p0[0] + 3 * u * u * t * p1[0] + 3 * u * t * t * p2[0] + t ** 3 * p3[0]
            y = u ** 3 * p0[1] + 3 * u * u * t * p1[1] + 3 * u * t * t * p2[1] + t ** 3 * p3[1]
            self.cur.append((x, y))

    def _closePath(self):
        if len(self.cur) > 2:
            self.contours.append(self.cur)
        self.cur = []

    def _endPath(self):
        self._closePath()


def rdp(points, eps):
    """Ramer–Douglas–Peucker：去掉近乎共线的中间点。"""
    if len(points) < 3:
        return points
    a, b = points[0], points[-1]
    dx, dy = b[0] - a[0], b[1] - a[1]
    den = math.hypot(dx, dy)
    best, best_i = -1.0, 0
    for i in range(1, len(points) - 1):
        p = points[i]
        d = (math.hypot(p[0] - a[0], p[1] - a[1]) if den < 1e-6
             else abs(dy * p[0] - dx * p[1] + b[0] * a[1] - b[1] * a[0]) / den)
        if d > best:
            best, best_i = d, i
    if best <= eps:
        return [a, b]
    return rdp(points[:best_i + 1], eps)[:-1] + rdp(points[best_i:], eps)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--dry", action="store_true")
    ap.add_argument("--font", default=FONT_PATH, help="覆盖字库源文件路径")
    args = ap.parse_args()
    font_path = args.font

    if not os.path.exists(font_path):
        sys.exit("font not found: %s" % font_path)

    font = TTFont(font_path)
    upm = font["head"].unitsPerEm
    # ★ em 盒不用 hhea 行高盒（思源是 1448，含行距留白 → 汉字只剩 69% 高，
    #   看着「宽 1000 × 高 691」矮胖）。改用**设计方框比例**的固定 em 盒：
    #   EM_H=1172 / ASC=940 / DSC=-232，与旧 HarmonyOS 基线(928/-244/1172)的
    #   ink 占比一致 —— 同字号下版面尺寸零变化，汉字恢复方框比例，字形零变形。
    asc, dsc = 940, -232
    em_h = asc - dsc
    glyph_set = font.getGlyphSet()
    cmap = font.getBestCmap()
    hmtx = font["hmtx"]

    chars = unique("".join(sorted(source_chars())) + EXTRA)
    chars.sort(key=ord)
    # 0x20..0x7e 全 ASCII + 扫描到的汉字，统一走同一套轮廓抽取
    cps = list(range(0x20, 0x7f)) + [ord(c) for c in chars if ord(c) > 0x7f]
    cps = sorted(set(cps))

    # 抽轮廓：坐标保持 em 单位；y 已翻成向下（em_top = asc），
    # 这样渲染层只需一个公式： screen_y = (y - asc) * h / em_h ... 具体见 manual_canvas.c
    pts, contours, glyphs = [], [], []
    npts = 0
    for cp in cps:
        name = cmap.get(cp)
        contours_start = len(contours)
        if name:
            pen = FlattenPen(glyph_set, steps=FLATTEN_STEPS)
            glyph_set[name].draw(pen)
            xs, ys = [], []
            for c in pen.contours:
                simp = rdp(c, RDP_EPS)
                if len(simp) < 3:
                    continue
                first = len(pts)
                for x, y in simp:
                    pts.append((round(x), round(asc - y)))   # y 翻转：em 顶=0，基线=asc
                    xs.append(round(x))
                    ys.append(round(asc - y))
                contours.append((first, len(simp)))
        cnt = len(contours) - contours_start
        adv = hmtx[name][0] if name else upm // 2
        if xs:
            x0, x1 = min(xs), max(xs)
        else:
            x0, x1 = 0, 0
        glyphs.append((cp, contours_start, cnt, x0, x1 - x0, adv, round(asc - dsc)))
        npts += sum(cnt for _, cnt in [contours[i] for i in range(contours_start, len(contours))])

    vec_kb = npts * 4 / 1024 + len(contours) * 4 / 1024 + len(glyphs) * 20 / 1024
    print("字形 %d（含 %d 汉字），轮廓点 %d，em = %d / asc %d / dsc %d"
          % (len(glyphs), len(chars), npts, upm, asc, dsc))
    print("Flash 估算：矢量字库 ≈ %.1f KB（源文件，实际更小）" % vec_kb)
    if args.dry:
        return

    out = []
    out.append('#include "font_bitmap.h"')
    out.append("")
    out.append("/* 由 tools/gen_font.py 生成，勿手改。R1.4.3-9 起**统一矢量字库**：")
    out.append(" * 汉字 / 数字 / 字母全部来自思源黑体 Source Han Sans CN Medium 的同一套轮廓，")
    out.append(" * 共用同一个 em 盒（UPM=%d, ASC=%d, DSC=%d, EM_H=%d）。"
               % (upm, asc, dsc, em_h))
    out.append(" * 不再有「汉字点阵 + ASCII 矢量」双系统 —— 那是同词组基线不齐的根因。 */")
    out.append("")
    out.append("const int FONT_UPM = %d;" % upm)
    out.append("const int FONT_ASC = %d;" % asc)
    out.append("const int FONT_DSC = %d;" % dsc)
    out.append("const int FONT_EM_H = %d;" % em_h)
    out.append("")
    out.append("const int16_t FONT_PTS[] = {")
    for i in range(0, len(pts), 6):
        out.append("    " + ", ".join("%d, %d" % p for p in pts[i:i + 6]) + ",")
    out.append("};")
    out.append("const glyph_contour_t FONT_CONTOURS[] = {")
    for first, cnt in contours:
        out.append("    {%d, %d}," % (first, cnt))
    out.append("};")
    out.append("/* first/count = 轮廓范围；x0/w = 自身水平墨迹框（em 单位，用于居中与步进）；")
    out.append(" * adv = 字体 advance width（em 单位）；em_h = 本字形 em 高（恒 EM_H）。 */")
    out.append("const glyph_map_t FONT_GLYPHS[] = {")
    for cp, first, cnt, x0, w, adv, gh in glyphs:
        out.append("    {0x%04x, %d, %d, %d, %d, %d, %d}," % (cp, first, cnt, x0, w, adv, gh))
    out.append("};")
    out.append("const unsigned FONT_GLYPH_COUNT = sizeof(FONT_GLYPHS) / sizeof(FONT_GLYPHS[0]);")
    out.append("")
    out.append("/* 查表：ASCII 走 128 项直查表，其余二分。未知码位返回 NULL（画空白）。 */")
    out.append("static const uint16_t FONT_ASCII_INDEX[128] = {")
    amap = {cp: i for i, (cp, *_rest) in enumerate(glyphs)}
    for i in range(0, 128, 8):
        out.append("    " + ", ".join("%d" % amap.get(cp, 0xffff) for cp in range(i, i + 8)) + ",")
    out.append("};")
    out.append("")
    out.append("const glyph_map_t *manual_font_lookup(uint32_t cp)")
    out.append("{")
    out.append("    if (cp < 128) {")
    out.append("        const uint16_t i = FONT_ASCII_INDEX[cp];")
    out.append("        return i == 0xffff ? NULL : &FONT_GLYPHS[i];")
    out.append("    }")
    out.append("    unsigned lo = 0, hi = FONT_GLYPH_COUNT;")
    out.append("    while (lo < hi) {")
    out.append("        const unsigned mid = (lo + hi) / 2;")
    out.append("        if (FONT_GLYPHS[mid].codepoint < cp) lo = mid + 1;")
    out.append("        else hi = mid;")
    out.append("    }")
    out.append("    if (lo < FONT_GLYPH_COUNT && FONT_GLYPHS[lo].codepoint == cp)")
    out.append("        return &FONT_GLYPHS[lo];")
    out.append("    return NULL;")
    out.append("}")
    out.append("")

    text = "\n".join(out) + "\n"
    tmp = SRC + ".tmp"
    with open(tmp, "w", encoding="utf-8", newline="\n") as f:
        f.write(text)
    os.replace(tmp, SRC)
    print("wrote %s (%.0f KB 源文件)" % (SRC, len(text) / 1024))


if __name__ == "__main__":
    main()
