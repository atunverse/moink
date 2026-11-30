#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""从 docs/CHANGELOG.md 提取指定版本的条目，生成 GitHub Release 正文。

用法：
    python tools/extract_release_notes.py <版本标签> [-o 输出文件]

示例：
    python tools/extract_release_notes.py R1.4.1 -o release-body.md

设计要点：
    * 版本标题形如 `## [R1.4.1] 2026-11-29 —— ...`，同一版本可能有多条
      （如 R1.4.1 的「阻塞治理」与「HEIC 兼容」），全部按原文顺序收录。
    * 截取范围：从第一个 `## [<tag>]` 到下一个 `## [` 之前；但同版本的
      后续条目要继续收录，所以实际是收集所有 `## [<tag>]` 块直到遇到
      第一个「不同版本」的 `## [` 标题为止。
    * 去掉维护规则/模板等干扰段落，只保留真实更新条目。
"""
import re
import sys

import os
ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
CHANGELOG = os.path.join(ROOT, "docs", "CHANGELOG.md")


def extract(tag):
    with open(CHANGELOG, encoding="utf-8") as f:
        lines = f.read().splitlines()

    header_re = re.compile(r"^## \[([^\]]+)\]")
    blocks = []
    capturing = False
    cur = []

    for line in lines:
        m = header_re.match(line)
        if m:
            ver = m.group(1)
            if ver == tag:
                capturing = True
                if cur:
                    blocks.append("\n".join(cur).rstrip())
                cur = [line]
                continue
            elif capturing:
                # 遇到不同版本的标题 → 结束
                if cur:
                    blocks.append("\n".join(cur).rstrip())
                cur = []  # 防止循环外再次 append 造成最后一块重复
                break
        if capturing:
            cur.append(line)

    if cur and capturing:
        blocks.append("\n".join(cur).rstrip())

    return "\n\n".join(blocks).strip()


def main():
    if len(sys.argv) < 2:
        print("用法: python tools/extract_release_notes.py <版本标签> [-o 输出文件]")
        return 1
    tag = sys.argv[1]
    out = None
    if "-o" in sys.argv:
        i = sys.argv.index("-o")
        if i + 1 >= len(sys.argv):
            print("!! -o 后需要指定输出文件")
            return 1
        out = sys.argv[i + 1]

    body = extract(tag)
    if not body:
        print("!! CHANGELOG 里找不到版本 %s 的条目" % tag)
        return 1

    if out:
        with open(out, "w", encoding="utf-8", newline="\n") as f:
            f.write(body + "\n")
        print("wrote %s (%d chars)" % (out, len(body)))
    else:
        print(body)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
