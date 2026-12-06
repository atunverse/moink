#!/usr/bin/env python
# -*- coding: utf-8 -*-
"""字库门禁：固件字符串里出现的每个非 ASCII 字符，字库里都要有点阵。

缺字在屏幕上表现为**空白**（不报错、不崩），只在真机上看才发现的坑，
所以做成编译前的门禁。缺了就跑 tools/gen_font.py 重新生成。

用法：python tools/check_glyphs.py     # 退出码 0 = 全都有
"""
import glob
import os
import re
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
SRC = os.path.join(ROOT, "src")


def glyph_set():
    text = open(os.path.join(SRC, "font_bitmap.c"), encoding="utf-8").read()
    return {int(m, 16) for m in
            re.findall(r"\{0x([0-9a-fA-F]{4}),\s*\d+,\s*\d+,", text)}


def strip_comments(text):
    """去掉 C 注释再做字面量扫描。

    不剥注释会误报：正则只要求「两个引号之间」，注释里出现一个孤立的引号
    （比如 /* 找 "key": ... */）就会跨行配对，把整段注释中文当成字符串，
    于是「；」「℃」这类只在注释里出现的字符被当成缺字（R1.4.3-19 实测）。
    """
    out = []
    i, n = 0, len(text)
    while i < n:
        c = text[i]
        if c == '"' or c == "'":            # 字符串/字符字面量整段保留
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


def used_chars():
    used = {}
    for path in glob.glob(os.path.join(SRC, "*.c")):
        text = strip_comments(open(path, encoding="utf-8").read())
        for lit in re.findall(r'"((?:[^"\\\n]|\\.)*)"', text):
            for ch in lit:
                if ord(ch) > 0x7f:
                    used.setdefault(ch, os.path.basename(path))
    return used


def main():
    have = glyph_set()
    used = used_chars()
    missing = {ch: f for ch, f in used.items() if ord(ch) not in have}
    print("glyphs in font: %d, chars used: %d" % (len(have), len(used)))
    if missing:
        print("MISSING %d:" % len(missing))
        for ch, f in sorted(missing.items(), key=lambda kv: ord(kv[0])):
            print("  %s U+%04X  (%s)" % (ch, ord(ch), f))
        return 1
    print("OK")
    return 0


if __name__ == "__main__":
    sys.exit(main())
