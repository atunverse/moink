#!/usr/bin/env python
# -*- coding: utf-8 -*-
"""把固件里的模板排版在主机上重放，出 PNG 预览。

用 src/font_bitmap.c 的同一份字模（汉字点阵 + ASCII 矢量轮廓），按 ui.c 的
同一套坐标重画，用来**目视检查是否压字 / 溢出 / 错位**。不是像素级仿真。

用法：
    python tools/preview_templates.py            # 出 7 张 PNG 到 docs/images/
"""
import datetime
import os
import re

from PIL import Image

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
SRC = os.path.join(ROOT, "src")
OUT = os.path.join(ROOT, "docs", "images")

W, H = 768, 552
BLACK, WHITE, YELLOW, RED = 0, 1, 2, 3
PALETTE = {BLACK: (17, 17, 17), WHITE: (255, 255, 255),
           YELLOW: (255, 212, 0), RED: (226, 35, 26)}

CJK_L, CJK_S = 48, 32
ASC_L_H, ASC_S_H = 32, 22
TXT_L, TXT_L_ADV = 48, 50
TXT_S, TXT_S_ADV = 32, 34
MARGIN = 32
HEAD_Y, HEAD_LINE, FOOT_Y, DIV_Y = 22, 70, 722, 560
R_L, R_S = 24, 12

WEEKDAY_CN = ["一", "二", "三", "四", "五", "六", "日"]
WEEKDAY_FULL = ["星期一", "星期二", "星期三", "星期四", "星期五", "星期六", "星期日"]
WEEKDAY_EN = ["MONDAY", "TUESDAY", "WEDNESDAY", "THURSDAY", "FRIDAY", "SATURDAY", "SUNDAY"]
MONTH_EN = ["JAN", "FEB", "MAR", "APR", "MAY", "JUN", "JUL", "AUG", "SEP", "OCT", "NOV", "DEC"]


def read(name):
    return open(os.path.join(SRC, name), encoding="utf-8").read()


def grab_block(text, name):
    i = text.index(name)
    start = text.index("{", i)
    depth = 0
    for j in range(start, len(text)):
        if text[j] == "{":
            depth += 1
        elif text[j] == "}":
            depth -= 1
            if depth == 0:
                return text[start:j + 1]
    raise ValueError(name)


def grab_bytes(text, name, count=None):
    vals = [int(v, 16) for v in re.findall(r"0x([0-9a-fA-F]{2})", grab_block(text, name))]
    return vals[:count] if count else vals


def grab_ints(text, name):
    return [int(v) for v in re.findall(r"-?\d+", grab_block(text, name))]


FONT_CACHE = {}
FONT_UPM, FONT_ASC, FONT_DSC, FONT_EM_H = 1000, 928, -244, 1172


def em_baseline(box_top, h):
    """与 manual_canvas.c 同一个公式：em 盒顶 -> 基线。"""
    return box_top + FONT_ASC * h // FONT_EM_H


def em_mid_baseline(mid_y, h):
    return em_baseline(mid_y - h // 2, h)


def glyph_step(h, cp):
    g = FONT_CACHE.get('g', {}).get(cp)
    adv = g[5] if g and g[5] else FONT_UPM * 2 // 3
    return adv * h // FONT_UPM + (3 if h >= 40 else (2 if h >= 24 else 1))


def digit_advance(h):
    g = FONT_CACHE.get('g', {}).get(ord('0'))
    return (g[5] * h // FONT_UPM + 2) if g else h * 2 // 3 + 2


def glyph_w(h, ch):
    g = FONT_CACHE.get('g', {}).get(ord(ch))
    return (g[5] * h // FONT_UPM) if g and g[5] else h * 2 // 3


def digits_w(h, s):
    return sum(glyph_w(h, c) for c in s if c.isdigit())


def ink_centered_x(ch, box_x, box_w, em_h):
    """单字在容器内水平 ink 居中的起点 x（与固件 ui.c ink_centered_x 同源）。"""
    cp = ord(ch) if isinstance(ch, str) and len(ch) == 1 else ch
    g = FONT_CACHE.get('g', {}).get(cp)
    if not g or g[4] == 0:
        return box_x + (box_w - em_h) // 2
    x0 = g[3] * em_h // FONT_UPM
    iw = g[4] * em_h // FONT_UPM
    return box_x + (box_w - iw) // 2 - x0


def draw_month_column(cv, x, y, mon, color=BLACK):
    """竖排月名列（与固件 draw_month_column 同源）：汉字逐字同轴居中 + 红点 +
    英文逐字母**顺时针转 90°**（书脊式）红字，ink 中心同轴。"""
    ax = x + TXT_L // 2
    vy = y
    for ch in month_cn(mon):
        text_l(cv, ink_centered_x(ch, x, TXT_L, TXT_L), vy, ch, color, FONT)
        vy += TXT_L + 4
    cv.disc(ax, vy + 10, 2, RED)
    vy += 22
    for ch in MONTH_EN[mon - 1]:
        h = draw_glyph_rot90_cw(cv, ax, vy, ch, TXT_S, RED, FONT)
        vy += h + 6


def draw_glyph_rot90_cw(cv, ax, y0, ch, em_h, color, font):
    """单个字母顺时针转 90°（书脊式）。目标 (ox,oy) ← 字形 (gx=oy-y0, gy=em_h-1-(ox-x0))。
    水平位置由旋转后 ink 中心对准轴线 ax 反推。返回旋转后的竖直占高。"""
    g = font.gmap.get(ord(ch))
    if not g:
        return em_h // 2
    rows = font.spans(ord(ch), em_h, font.asc * em_h // font.em_h)
    rows = [(py, segs) for py, segs in rows if segs]
    if not rows:
        return em_h // 2
    top, bot = rows[0][0], rows[-1][0]
    x0 = ax - (em_h - 1) + (top + bot) // 2
    for py, segs in rows:
        for xa, xb in segs:
            for gx in range(xa, xb):
                cv.rect_fill(x0 + em_h - 1 - py, y0 + gx, 1, 1, color)
    em_w = g[4] if g[4] > 0 else font.upm * 2 // 3
    return em_w * em_h // font.upm


class Font:
    """读 src/font_bitmap.c 的**统一矢量字库**：所有字形同一 em 盒。"""

    def __init__(self):
        t = read("font_bitmap.c")
        # 只匹配「const int X = N;」，不要抓注释里的数字（旧版抓到 79 导致全空白）
        def const_int(name):
            m = re.search(r"const int %s = (-?\d+);" % name, t)
            return int(m.group(1))
        self.upm = const_int("FONT_UPM")
        self.asc = const_int("FONT_ASC")
        self.dsc = const_int("FONT_DSC")
        self.em_h = const_int("FONT_EM_H")
        FONT_UPM, FONT_ASC, FONT_DSC, FONT_EM_H = self.upm, self.asc, self.dsc, self.em_h
        pts = grab_ints(t, "FONT_PTS[]")
        self.pts = [(pts[i], pts[i + 1]) for i in range(0, len(pts), 2)]
        cs = grab_ints(t, "FONT_CONTOURS[]")
        self.cont = [(cs[i], cs[i + 1]) for i in range(0, len(cs), 2)]
        # 字形: codepoint, first, count, x0, w, adv, em_h
        gs = []
        for m in re.finditer(r"\{0x([0-9a-fA-F]{4}),\s*(\d+),\s*(\d+),\s*(-?\d+),\s*(\d+),\s*(\d+),\s*(\d+)\}", t):
            gs.append((int(m.group(1), 16), int(m.group(2)), int(m.group(3)),
                       int(m.group(4)), int(m.group(5)), int(m.group(6)), int(m.group(7))))
        self.gmap = {g[0]: g for g in gs}
        FONT_CACHE['g'] = self.gmap

    def spans(self, cp, em_h, baseline_y):
        """返回 [(screen_y, [(x0,x1)...])]，与 draw_glyph 同一条 even-odd 规则。"""
        g = self.gmap.get(cp)
        if not g or g[2] == 0:
            return []
        _cp, first, cnt, x0, w, _adv, _gh = g
        y0 = baseline_y - self.asc * em_h // self.em_h
        y1 = y0 + em_h
        em_w = w if w > 0 else self.upm * 2 // 3
        ink_w = em_w * em_h // self.upm
        rows = []
        for py in range(max(0, y0), min(768, y1)):
            fy = (py - y0) * self.em_h * 2 // (y1 - y0) + 1
            xs = []
            for ci in range(cnt):
                cf, cn = self.cont[first + ci]
                for i in range(cn):
                    a = self.pts[cf + i]
                    b = self.pts[cf + (i + 1) % cn]
                    ay, by = a[1] * 2, b[1] * 2
                    if (ay <= fy < by) or (by <= fy < ay):
                        xs.append(a[0] + (fy - ay) * (b[0] - a[0]) // (by - ay))
            xs.sort()
            row = []
            for i in range(0, len(xs) - 1, 2):
                xa = (xs[i] - x0) * ink_w // em_w
                xb = (xs[i + 1] - x0) * ink_w // em_w
                if xb > xa:
                    row.append((xa, xb))
            rows.append((py, row))
        return rows

    def pixel(self, cp, em_h, px, py):
        """离屏采样（印章用），em 盒顶=0。"""
        g = self.gmap.get(cp)
        if not g or py < 0 or py >= em_h:
            return False
        for ry, row in self.spans_for_pixel(cp, em_h, py):
            if any(a <= px < b for a, b in row):
                return True
        return False

    def spans_for_pixel(self, cp, em_h, py):
        g = self.gmap.get(cp)
        if not g or g[2] == 0:
            return []
        _cp, first, cnt, x0, w, _adv, _gh = g
        fy = py * self.em_h * 2 // em_h + 1
        em_w = w if w > 0 else self.upm * 2 // 3
        ink_w = em_w * em_h // self.upm
        xs = []
        for ci in range(cnt):
            cf, cn = self.cont[first + ci]
            for i in range(cn):
                a = self.pts[cf + i]
                b = self.pts[cf + (i + 1) % cn]
                ay, by = a[1] * 2, b[1] * 2
                if (ay <= fy < by) or (by <= fy < ay):
                    xs.append(a[0] + (fy - ay) * (b[0] - a[0]) // (by - ay))
        xs.sort()
        row = []
        for i in range(0, len(xs) - 1, 2):
            xa = (xs[i] - x0) * ink_w // em_w
            xb = (xs[i + 1] - x0) * ink_w // em_w
            if xb > xa:
                row.append((xa, xb))
        return [(0, row)]


def utf8_cps(s):
    """Python str 已是 Unicode，逐字符取码位即可（不要再做 UTF-8 字节解码）。"""
    return [ord(ch) for ch in s]


class Canvas:
    def __init__(self, rotation=270):
        self.rot = rotation
        self.px = [[WHITE] * W for _ in range(H)]
        self.width, self.height = (552, 768) if rotation == 270 else (768, 552)

    def _map(self, x, y):
        if self.rot == 270:
            return W - 1 - y, x
        if self.rot == 180:
            return W - 1 - x, H - 1 - y
        return x, y

    def set(self, x, y, c):
        if x < 0 or y < 0 or x >= self.width or y >= self.height:
            return
        nx, ny = self._map(x, y)
        self.px[ny][nx] = c

    def rect_fill(self, x, y, w, h, c):
        for yy in range(y, y + h):
            for xx in range(x, x + w):
                self.set(xx, yy, c)

    def rect(self, x, y, w, h, c):
        self.hline(x, y, w, c)
        self.hline(x, y + h - 1, w, c)
        for yy in range(y, y + h):
            self.set(x, yy, c)
            self.set(x + w - 1, yy, c)

    def hline(self, x, y, w, c):
        for xx in range(x, x + w):
            self.set(xx, y, c)

    def disc(self, cx, cy, r, c):
        for dy in range(-r, r + 1):
            span = int((r * r - dy * dy) ** 0.5)
            self.hline(cx - span, cy + dy, 2 * span + 1, c)




def draw_text(cv, x, baseline_y, s, em_h, color, font, gap=2):
    """统一绘制：汉字 / 数字 / 字母同一 em 盒、同一基线。返回末尾 x。"""
    for cp in utf8_cps(s):
        if cp == ' ':
            x += em_h * 3 // 10 + gap; continue
        if cp == '-':
            t = 2 if em_h <= 24 else max(1, em_h // 12)
            cv.rect_fill(x, baseline_y - em_h * 3 // 8, em_h // 3, t, color)  # PR #20：负号对准数字视觉中心
            x += em_h // 3 + gap; continue
        g = font.gmap.get(cp)
        if g:
            for row_y, row in font.spans(cp, em_h, baseline_y):
                for xa, xb in row:
                    cv.rect_fill(x + xa, row_y, xb - xa, 1, color)
            x += glyph_step(em_h, cp) + gap - (3 if em_h >= 40 else (2 if em_h >= 24 else 1))
        else:
            x += em_h * 2 // 3 + gap
    return x


def text_l(cv, x, y, s, color, font, scale=1):
    return draw_text(cv, x, em_baseline(y, 48 * scale), s, 48 * scale, color, font)


def text_s(cv, x, y, s, color, font):
    return draw_text(cv, x, em_baseline(y, 32), s, 32, color, font)


def text_w_l(s):
    return sum(glyph_step(48, cp) + 2 if cp != 32 else 48 * 3 // 10 + 2 for cp in utf8_cps(s))


def text_w_s(s):
    return sum(glyph_step(32, cp) + 2 if cp != 32 else 32 * 3 // 10 + 2 for cp in utf8_cps(s))


def number(cv, x, y, s, h, color, font):
    return draw_text(cv, x, em_baseline(y, h), s, h, color, font, gap=0)


def number_mid(cv, x, mid_y, s, h, color, font):
    return draw_text(cv, x, em_mid_baseline(mid_y, h), s, h, color, font, gap=0)

import math
def round_fill(cv, x, y, w, h, r, c):
    r = min(r, w // 2, h // 2)
    for row in range(h):
        inset = 0
        if row < r:
            inset = r - int(math.sqrt(max(0, r * r - (r - row) ** 2)))
        elif row >= h - r:
            inset = r - int(math.sqrt(max(0, r * r - (row - (h - r - 1)) ** 2)))
        cv.rect_fill(x + inset, y + row, w - 2 * inset, 1, c)

def round_rect(cv, x, y, w, h, r, c, thick=2):
    """圆角描边，**不碰内部**（与固件 manual_canvas_round_rect 同源）。
    旧实现用 WHITE 空心填充，会把底色（如台历黄块）整个擦掉 —— R1.4.3-11 修。"""
    r = min(r, w // 2, h // 2)
    if r < 1 or w <= 0 or h <= 0 or thick <= 0:
        return
    for row in range(h):
        inset = 0
        if row < r:
            inset = r - int(math.sqrt(max(0, r * r - (r - row) ** 2)))
        elif row >= h - r:
            inset = r - int(math.sqrt(max(0, r * r - (row - (h - r - 1)) ** 2)))
        for t in range(thick):
            cv.rect_fill(x + inset + t, y + row, 1, 1, c)
            cv.rect_fill(x + w - 1 - inset - t, y + row, 1, 1, c)
        if row < thick or row >= h - thick:
            cv.rect_fill(x + inset, y + row, w - 2 * inset, 1, c)

def draw_rule(cv, x, y, w, c=BLACK):
    cv.rect_fill(x, y, w, 2, c)


def draw_dashed_round(cv, x, y, w, h, r, dash=12, gap=9, c=BLACK):
    """与固件 draw_dashed_round_rect 同源（R1.4.3-10 修四角路径）。"""
    r = min(r, w // 2, h // 2)
    if r < 1:
        return
    top, side = w - 2 * r, h - 2 * r
    arc = int(1.5708 * r + 0.5)
    per = 2 * top + 2 * side + 4 * arc
    for s in range(per):
        if s % (dash + gap) >= dash:
            continue
        t = s
        if t < top:
            px, py = x + r + t, y
        elif (t := t - top) < arc:
            a = t / arc * math.pi / 2
            px, py = x + w - r + int(r * math.sin(a)), y + r - int(r * math.cos(a))
        elif (t := t - arc) < side:
            px, py = x + w - 1, y + r + t
        elif (t := t - side) < arc:
            a = t / arc * math.pi / 2
            px, py = x + w - r + int(r * math.cos(a)), y + h - r + int(r * math.sin(a))
        elif (t := t - arc) < top:
            px, py = x + w - r - 1 - t, y + h - 1
        elif (t := t - top) < arc:
            a = t / arc * math.pi / 2
            px, py = x + r - int(r * math.sin(a)), y + h - r + int(r * math.cos(a))
        elif (t := t - arc) < side:
            px, py = x, y + h - r - 1 - t
        else:
            t -= side
            a = t / arc * math.pi / 2
            px, py = x + r - int(r * math.cos(a)), y + r - int(r * math.sin(a))
        px = min(px, x + w - 1)
        py = min(py, y + h - 1)
        cv.rect_fill(px, py, 2, 2, c)

def draw_dashed(cv, x, y, w, h, dash=12, gap=9, c=BLACK):
    st = dash + gap
    for i in range(0, w, st):
        n = min(dash, w - i)
        cv.rect_fill(x + i, y, n, 2, c)
        cv.rect_fill(x + i, y + h - 2, n, 2, c)
    for i in range(0, h, st):
        n = min(dash, h - i)
        cv.rect_fill(x, y + i, 2, n, c)
        cv.rect_fill(x + w - 2, y + i, 2, n, c)


def draw_degree(cv, cx, cy, r, thick, bg, fg=BLACK):
    cv.disc(cx, cy, r, fg)
    cv.disc(cx, cy, r - thick, bg)


def draw_header(cv, right, left="墨印 MOINK"):
    text_s(cv, MARGIN, HEAD_Y, left, BLACK, FONT)
    if right:
        text_s(cv, 552 - MARGIN - text_w_s(right), HEAD_Y, right, BLACK, FONT)
    draw_rule(cv, MARGIN, HEAD_LINE, 552 - MARGIN * 2)


def draw_status(cv, valid):
    y = FOOT_Y
    text_s(cv, MARGIN, y, "在线" if valid else "未连接", BLACK if valid else RED, FONT)
    text_s(cv, 552 - MARGIN - text_w_s("更新 09:41"), y, "更新 09:41" if valid else "等待校时", BLACK, FONT)


def draw_stamp(cv, cx, cy, r, wd):
    """与 ui.c 相同的逆旋转逐像素采样：中文 + 英文一起转 -12°。"""
    COS, SIN = 1002, 213
    cn_h, en_h = r * 50 // 100, r * 20 // 100
    cn, en = "周" + WEEKDAY_CN[wd], WEEKDAY_EN[wd]
    cn_w = text_w_s(cn)
    en_w = text_w_s(en) if en_h == TXT_S else sum(glyph_step(en_h, ord(c)) + 2 for c in en)
    cn_top = -cn_h // 2 - en_h // 2
    en_top = cn_top + cn_h + 4
    for oy in range(-r - 3, r + 4):
        for ox in range(-r - 3, r + 4):
            sx = (ox * COS - oy * SIN) // 1024
            sy = (ox * SIN + oy * COS) // 1024
            d2 = sx * sx + sy * sy
            color = None
            if d2 <= (r + 2) ** 2:
                color = BLACK
            if d2 <= r * r:
                color = RED
                if cn_top <= sy < cn_top + TXT_S:
                    pen = -cn_w // 2
                    for cp in utf8_cps(cn):
                        lx = sx - pen
                        if 0 <= lx and FONT.pixel(cp, TXT_S, lx, sy - cn_top):
                            color = WHITE
                            break
                        pen += glyph_step(TXT_S, cp) + 2
                if en_top <= sy < en_top + en_h:
                    pen = -en_w // 2
                    for ch in en:
                        lx = sx - pen
                        if 0 <= lx and FONT.pixel(ord(ch), en_h, lx, sy - en_top):
                            color = WHITE
                            break
                        pen += glyph_step(en_h, ord(ch)) + 2
            if color is not None:
                cv.set(cx + ox, cy + oy, color)


def draw_week_bar(cv, y, today_wd, d):
    cell = (552 - MARGIN * 2) // 7
    monday = d - datetime.timedelta(days=today_wd)
    for i in range(7):
        day = monday + datetime.timedelta(days=i)
        cx = MARGIN + i * cell + cell // 2
        text_s(cv, cx - TXT_S // 2, y, WEEKDAY_CN[i], RED if i >= 5 else BLACK, FONT)
        h = TXT_S
        nw = digits_w(h, str(day.day))
        ny = y + TXT_S + 8
        if i == today_wd:
            round_fill(cv, cx - nw // 2 - 7, ny - 4, nw + 14, h + 8, R_S, YELLOW)
        number(cv, cx - nw // 2, ny, "%d" % day.day, h, BLACK, FONT)


def _thick(cv, x0, y0, x1, y1, t, ink):
    """镜像固件 icon_thick：粗线用沿路径的方块采样（够用，无圆头）。"""
    n = max(abs(x1 - x0), abs(y1 - y0), 1)
    w = max(2, t)
    for i in range(n + 1):
        x = x0 + (x1 - x0) * i // n
        y = y0 + (y1 - y0) * i // n
        cv.rect_fill(x - w // 2, y - w // 2, w, w, ink)


def _sun(cv, cx, cy, r):
    """黄日轮 + 黑圈 + 八芒 + 左上白高光（镜像固件 icon_sun）。"""
    import math
    for k in range(8):
        a = k * math.pi / 4
        r1 = r + r // 4 + 2
        r2 = r + r // 2 + 6
        for rr in (r1, (r1 + r2) // 2, r2):
            cv.rect_fill(int(cx + math.cos(a) * rr) - 2, int(cy + math.sin(a) * rr) - 2,
                         5, 5, BLACK)
    cv.disc(cx, cy, r + 2, BLACK)
    cv.disc(cx, cy, r, YELLOW)
    cv.disc(cx - r // 3, cy - r // 3, r // 4 + 1, WHITE)


def _cloud_paint(cv, cx, cy, w, h, fill, ink):
    """云可配色版：ink 剪影 → 内缩 3px fill 盖一遍，黑差集才是轮廓线。"""
    rl, rm, rr = w * 19 // 100, w * 23 // 100, w * 17 // 100
    lx, rx = cx - w * 24 // 100, cx + w * 26 // 100
    by, my = cy + h // 2, cy - h // 2 + rm
    for t, c in ((0, ink), (3, fill)):
        cv.disc(lx, by - rl, rl - t, c)
        cv.disc(cx, my, rm - t, c)
        cv.disc(rx, by - rr, rr - t, c)
        cv.rect_fill(lx + t, by - rl + t, w * 50 // 100 - t * 2, rl - t * 2, c)


def draw_weather_glyph(cv, cx, cy, size, cond="clear"):
    """与 manual_canvas_weather_glyph 同构的四色几何图形（R1.4.3-16 重设计）。"""
    s = size
    cw, ch = s * 78 // 100, s * 46 // 100

    if cond == "clear":
        _sun(cv, cx, cy, s * 28 // 100)
    elif cond == "cloudy":
        _sun(cv, cx + s * 16 // 100, cy - s * 22 // 100, s * 18 // 100)
        _cloud_paint(cv, cx - s * 6 // 100, cy + s * 16 // 100,
                     s * 76 // 100, s * 44 // 100, WHITE, BLACK)
    elif cond == "overcast":
        _cloud_paint(cv, cx - s * 15 // 100, cy - s * 23 // 100,
                     s * 58 // 100, s * 33 // 100, BLACK, BLACK)
        _cloud_paint(cv, cx + s * 5 // 100, cy + s * 5 // 100, cw, ch, WHITE, BLACK)
    elif cond == "rain":
        _cloud_paint(cv, cx, cy - s * 15 // 100, cw, ch, WHITE, BLACK)
        for i in range(3):
            dx = cx + (i - 1) * s * 17 // 100
            top = cy + s * 20 // 100 + (i & 1) * s * 3 // 100
            _thick(cv, dx + s * 2 // 100, top, dx - s * 3 // 100,
                   top + s * 12 // 100, 5, RED)
            cv.disc(dx + s * 2 // 100, top, 3, RED)
    elif cond == "thunder":
        _cloud_paint(cv, cx, cy - s * 18 // 100, cw, ch, BLACK, BLACK)
        _thick(cv, cx + s * 10 // 100, cy + s * 8 // 100,
               cx - s * 6 // 100, cy + s * 36 // 100, 13, BLACK)
        _thick(cv, cx + s * 10 // 100, cy + s * 8 // 100,
               cx - s * 6 // 100, cy + s * 36 // 100, 8, YELLOW)
        _thick(cv, cx + s * 2 // 100, cy + s * 28 // 100,
               cx - s * 12 // 100, cy + s * 54 // 100, 13, BLACK)
        _thick(cv, cx + s * 2 // 100, cy + s * 28 // 100,
               cx - s * 12 // 100, cy + s * 54 // 100, 8, YELLOW)
    elif cond == "snow":
        _cloud_paint(cv, cx, cy - s * 15 // 100, cw, ch, WHITE, BLACK)
        for i in range(3):
            dx = cx + (i - 1) * s * 17 // 100
            dy = cy + s * 28 // 100 + (i & 1) * s * 4 // 100
            r = s * 6 // 100 + 2
            _thick(cv, dx - r, dy, dx + r, dy, 3, BLACK)
            _thick(cv, dx - r * 2 // 3, dy - r * 2 // 3,
                   dx + r * 2 // 3, dy + r * 2 // 3, 3, BLACK)
            _thick(cv, dx - r * 2 // 3, dy + r * 2 // 3,
                   dx + r * 2 // 3, dy - r * 2 // 3, 3, BLACK)
            cv.disc(dx, dy, s * 3 // 100 + 1, RED)
    elif cond == "haze":
        _cloud_paint(cv, cx, cy - s * 20 // 100, s * 66 // 100, s * 38 // 100, WHITE, BLACK)
        for i in range(3):
            y = cy + s * 14 // 100 + i * s * 11 // 100
            x = cx - s * 30 // 100 + i * s * 4 // 100
            ink = RED if i == 1 else BLACK
            cv.rect_fill(x, y, s * 46 // 100, 3, ink)
            cv.rect_fill(x + s * 16 // 100, y + 4, s * 30 // 100, 2, ink)
    else:  # unknown：白云 + 三枚黑点
        _cloud_paint(cv, cx, cy - s * 8 // 100, cw, ch, WHITE, BLACK)
        for i in range(3):
            cv.disc(cx + (i - 1) * s * 10 // 100, cy + s * 34 // 100, 2, BLACK)


def month_days(d, mon):
    if mon != 2:
        return [31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31][mon - 1]
    y = d.year
    return 29 if (y % 4 == 0 and (y % 100 != 0 or y % 400 == 0)) else 28


def month_cn(mon):
    return ["一月", "二月", "三月", "四月", "五月", "六月", "七月", "八月", "九月", "十月", "十一月", "十二月"][mon - 1]


FONT = Font()
FONT_CACHE['g'] = FONT.gmap
D = datetime.datetime(2026, 12, 6, 9, 41)
WD = (D.weekday() + 1) % 7   # 周日=0，与 C 的 tm_wday 对齐


def wdidx(dt):
    return dt.weekday()


# ---------------------------------------------------------------- 七套模板

def cal_a():
    cv = Canvas(270)
    draw_header(cv, "%04d · %02d月" % (D.year, D.month))
    hx, hy, hw, hh = MARGIN, 100, 420, 312
    round_fill(cv, hx, hy, hw, hh, R_L, YELLOW)
    round_rect(cv, hx, hy, hw, hh, R_L, BLACK)
    draw_dashed_round(cv, hx + 12, hy + 12, hw - 24, hh - 24, R_L - 8)
    nh = 264
    nw = digits_w(nh, str(D.day))
    number(cv, hx + (hw - nw) // 2, hy + hh - nh - 22, "%d" % D.day, nh, BLACK, FONT)
    draw_stamp(cv, hx + hw - 18, hy + 10, 60, wdidx(D))
    draw_month_column(cv, 552 - MARGIN - TXT_L, 168, D.month)
    # 每日一句（R1.4.3-11：替换宜/忌，红短条 + 一行大字，按年积日轮换）
    quotes = ["今天也要好好生活", "慢慢来比较快", "把小事认真做好", "心宽了路就宽了",
              "保持热爱奔赴山海", "行胜于言实至名归", "早睡早起笑着醒来", "日子很长别急着赶",
              "常怀喜乐事事顺遂", "吃好三餐睡个好觉", "天冷加衣按时吃饭", "少想一点多做一点",
              "读几页书散一会步", "心平气和万事顺意", "今日事今日毕", "认真做事开心生活"]
    round_fill(cv, MARGIN, 452, 72, 14, 7, RED)
    text_l(cv, MARGIN, 482, quotes[D.timetuple().tm_yday % 16], BLACK, FONT)
    draw_rule(cv, MARGIN, 552, 552 - MARGIN * 2)
    draw_week_bar(cv, DIV_Y + 16, wdidx(D), D)
    draw_status(cv, True)
    return cv


def cal_b():
    cv = Canvas(270)
    draw_header(cv, "整月", "MOINK CALENDAR")
    text_l(cv, MARGIN, 104, "%04d 年 %02d 月" % (D.year, D.month), BLACK, FONT)
    text_s(cv, MARGIN, 166, "%s · 第 50 周" % MONTH_EN[D.month - 1], BLACK, FONT)
    first = datetime.datetime(D.year, D.month, 1).weekday()
    days = month_days(D, D.month)
    weeks = (first + days + 6) // 7
    cw = (552 - MARGIN * 2) // 7
    body = 226 + TXT_S + 10
    ch = (768 - 108 - body) // weeks
    # 周末两列淡黄底（R1.4.3-11）：从表头到网格底
    round_fill(cv, MARGIN + 5 * cw + 2, 226, 2 * cw - 4, 768 - 108 - 226, R_S, YELLOW)
    for col in range(7):
        text_s(cv, MARGIN + col * cw + cw // 2 - TXT_S // 2, 226, WEEKDAY_CN[col],
               RED if col >= 5 else BLACK, FONT)
    draw_rule(cv, MARGIN, body - 4, 552 - MARGIN * 2)
    for day in range(1, days + 1):
        off = first + day - 1
        col, row = off % 7, off // 7
        cx = MARGIN + col * cw + cw // 2
        ny = body + row * ch + (ch - 36) // 2
        h = 36
        adv = digit_advance(h)
        nw = digits_w(h, str(day))
        ink = WHITE if day == D.day else (RED if col >= 5 else BLACK)
        if day == D.day:
            round_fill(cv, cx - nw // 2 - 7, ny - 6, nw + 14, h + 12, R_S, RED)
        number(cv, cx - nw // 2, ny, "%d" % day, h, ink, FONT)
    text_s(cv, MARGIN, 768 - 84, "今天 · %02d月%02d日  星期日" % (D.month, D.day), BLACK, FONT)
    draw_status(cv, True)
    return cv


def cal_c():
    cv = Canvas(270)
    draw_header(cv, "%04d · %02d月" % (D.year, D.month))
    nh = 340
    nw = digits_w(nh, str(D.day))
    number(cv, MARGIN, 148, "%d" % D.day, nh, BLACK, FONT)
    round_fill(cv, MARGIN + 10, 496, 72, 14, 7, RED)
    text_s(cv, MARGIN, 520, "星期日 · 认真生活", BLACK, FONT)
    draw_month_column(cv, 552 - MARGIN - TXT_L, 168, D.month)
    draw_rule(cv, MARGIN, DIV_Y, 552 - MARGIN * 2)
    draw_week_bar(cv, DIV_Y + 16, wdidx(D), D)
    draw_status(cv, True)
    return cv


def dress_advice(t):
    """镜像固件 dress_advice：按温度分六档，不给个性化推荐。"""
    if t >= 28: return "短袖"
    if t >= 22: return "薄长袖"
    if t >= 16: return "薄外套"
    if t >= 8:  return "夹克"
    if t >= 0:  return "厚外套"
    return "羽绒服"


def umbrella_advice(cond):
    """镜像固件 umbrella_advice：雨/雷带伞，雪防滑。"""
    if cond in ("rain", "thunder"): return "带伞"
    if cond == "snow": return "防滑"
    return ""


def wea_a():
    cv = Canvas(270)
    draw_header(cv, "%02d月%02d日" % (D.month, D.day))
    cv.rect_fill(0, 80, 552, 320, YELLOW)
    draw_rule(cv, 0, 80, 552); draw_rule(cv, 0, 400, 552)
    cv.disc(150, 240, 96, BLACK); cv.disc(150, 240, 92, WHITE)
    draw_weather_glyph(cv, 150, 240, 146, "rain")
    nh = 140
    tw = digit_advance(nh)
    number(cv, 286, 158, "6", nh, BLACK, FONT)
    draw_degree(cv, 286 + tw + 20, 176, 15, 5, RED)
    text_l(cv, 286, 316, "小雨", BLACK, FONT)
    _umb = umbrella_advice("rain")
    if _umb:
        text_l(cv, 552 - MARGIN - text_w_l(_umb), 316, _umb, RED, FONT)
    colw = (552 - MARGIN * 2) // 2
    text_l(cv, MARGIN + 4, 434, dress_advice(6), BLACK, FONT)
    text_s(cv, MARGIN + 4, 494, "穿衣", BLACK, FONT)
    number(cv, MARGIN + colw + 4, 424, "62", 72, RED, FONT)
    text_s(cv, MARGIN + colw + 4 + 2 * digit_advance(72) + 12, 448, "%", RED, FONT)
    text_s(cv, MARGIN + colw + 4, 494, "湿度", BLACK, FONT)
    draw_rule(cv, MARGIN, DIV_Y, 552 - MARGIN * 2)
    draw_week_bar(cv, DIV_Y + 18, wdidx(D), D)
    draw_status(cv, True)
    return cv


def wea_b():
    cv = Canvas(270)
    draw_header(cv, "", "WEATHER · 德阳")
    draw_weather_glyph(cv, MARGIN + 92, 190, 168, "cloudy")
    nh = 128
    tw = digit_advance(nh)
    number(cv, MARGIN + 208, 120, "6", nh, BLACK, FONT)
    draw_degree(cv, MARGIN + 208 + tw + 18, 142, 13, 5, RED)
    text_l(cv, MARGIN + 208, 258, "多云", BLACK, FONT)
    card_w = (552 - MARGIN * 2 - 16) // 2
    ys = [306, 436]  # R1.4.3-11 修：旧 {318,438}+124 上下重叠 4px
    _umb = umbrella_advice("rain")
    vals = [(dress_advice(6), "穿衣"), ("62%", "相对湿度"), ("小雨",
             ("天气 · %s" % _umb) if _umb else "天气"), ("09:41", "更新时刻")]
    for i, (v, cap) in enumerate(vals):
        x = MARGIN + (i % 2) * (card_w + 16)
        y = ys[i // 2]
        round_fill(cv, x, y, card_w, 118, R_S, YELLOW)
        round_rect(cv, x, y, card_w, 118, R_S, BLACK)
        text_s(cv, x + 18, y + 22, v, BLACK, FONT)
        text_s(cv, x + 18, y + 78, cap, BLACK, FONT)
    colw = (552 - MARGIN * 2) // 3
    draw_rule(cv, MARGIN, DIV_Y, 552 - MARGIN * 2)
    for k, t in enumerate(["今日", "明日", "后日"]):
        text_s(cv, MARGIN + k * colw, DIV_Y + 18, t, BLACK, FONT)
    text_s(cv, MARGIN, DIV_Y + 58, "6°", BLACK, FONT)
    # R1.4.3-15：明/后两日来自 Open-Meteo daily（示例：5°/3°）
    text_s(cv, MARGIN + colw, DIV_Y + 58, "5°", BLACK, FONT)
    text_s(cv, MARGIN + 2 * colw, DIV_Y + 58, "3°", BLACK, FONT)
    draw_status(cv, True)
    return cv


def wea_c():
    cv = Canvas(270)
    cv.rect_fill(0, 0, 552, 250, BLACK)
    text_s(cv, MARGIN, 24, "墨印", WHITE, FONT)
    text_s(cv, MARGIN + 2 * TXT_S_ADV + 8, 24, "WEATHER", YELLOW, FONT)
    draw_weather_glyph(cv, MARGIN + 84, 150, 150, "cloudy")
    number(cv, MARGIN + 190, 74, "6", 104, WHITE, FONT)
    draw_degree(cv, MARGIN + 190 + digit_advance(104) + 16, 94, 13, 5, BLACK)
    text_s(cv, MARGIN + 190, 198, "德阳", YELLOW, FONT)
    rows = [280, 412, 544]
    for i, cap in enumerate(["今天", "明日", "后日"]):
        # R1.4.3-15：明/后两天有 Open-Meteo daily 预报（示例：阴 5° / 晴 3°）
        cap_cond = ["多云", "阴", "晴"][i]
        cap_icon = ["cloudy", "overcast", "clear"][i]
        cap_temp = ["6°", "5°", "3°"][i]
        if i == 0:
            cv.rect_fill(MARGIN - 12, rows[i] - 12, 552 - MARGIN * 2 + 24, 116, YELLOW)
        draw_weather_glyph(cv, MARGIN + 48, rows[i] + 44, 78, cap_icon)
        text_l(cv, MARGIN + 112, rows[i] + 18, cap, BLACK, FONT)
        text_s(cv, MARGIN + 250, rows[i] + 24, cap_cond, BLACK, FONT)
        text_l(cv, 552 - MARGIN - text_w_l(cap_temp), rows[i] + 18,
               cap_temp, RED if i > 0 else BLACK, FONT)
        if i < 2:
            draw_rule(cv, MARGIN, rows[i] + 118, 552 - MARGIN * 2)
    draw_status(cv, True)
    return cv




if __name__ == "__main__":
    os.makedirs(OUT, exist_ok=True)
    jobs = [
        ("preview-cal-portrait.png", cal_a),
        ("preview-cal-month.png", cal_b),
        ("preview-cal-minimal.png", cal_c),
        ("preview-weather-portrait.png", wea_a),
        ("preview-weather-cards.png", wea_b),
        ("preview-weather-three.png", wea_c),
    ]
    for name, fn in jobs:
        cv = fn()
        img = Image.new("RGB", (W, H))
        img.putdata([PALETTE[v] for row in cv.px for v in row])
        img.save(os.path.join(OUT, name))
        print("wrote", name)
