#!/usr/bin/env python3
"""ESP_LOG* 调用格式串与实参个数校验（Issue #23 的回归门禁）。

背景：`CONFIG_LOG_MAXIMUM_LEVEL=1` 时 `ESP_LOGI` 整条被编译裁掉，格式串和实参
不匹配的写法不会被编译器发现；一旦有人把日志放开到 INFO，缺一个 `%s` 实参就会
让 `vfprintf` 把相邻的 `int` 当指针解引用（`MTVAL=0xffffffff` → Load access
fault 循环重启）。本脚本在源码层面把这类「格式串位数 ≠ 实参个数」找出来。

用法：python tools/check_logargs.py [目录，默认 src]
退出码：0 = 全部匹配；1 = 发现不匹配。
"""
import glob
import os
import re
import sys

LOG_MACROS = ("ESP_LOGE", "ESP_LOGW", "ESP_LOGI", "ESP_LOGD", "ESP_LOGV")
SPEC_RE = re.compile(r"%[-+ #0]*[0-9*]*(?:\.[0-9*]+)?(?:hh|h|ll|l|L|z|j|t)?[diouxXeEfgGaAcsp%]")


def split_args(s):
    """按顶层逗号切分实参（忽略字符串/字符/括号内部）。"""
    out, cur, depth = [], [], 0
    i, n = 0, len(s)
    quote = None
    while i < n:
        c = s[i]
        if quote:
            cur.append(c)
            if c == "\\" and i + 1 < n:
                cur.append(s[i + 1])
                i += 2
                continue
            if c == quote:
                quote = None
            i += 1
            continue
        if c in "\"'":
            quote = c
            cur.append(c)
        elif c in "([{":
            depth += 1
            cur.append(c)
        elif c in ")]}":
            depth -= 1
            cur.append(c)
        elif c == "," and depth == 0:
            out.append("".join(cur).strip())
            cur = []
        else:
            cur.append(c)
        i += 1
    if "".join(cur).strip():
        out.append("".join(cur).strip())
    return out


def literal_text(expr):
    """把 C 字符串字面量拼接还原（"a" "b" -> ab）；非纯字面量返回 None。"""
    s = expr.strip()
    parts = re.findall(r'"((?:[^"\\]|\\.)*)"', s)
    rest = re.sub(r'"((?:[^"\\]|\\.)*)"', "", s).strip()
    if rest or not parts:
        return None
    return "".join(parts)


def check_file(path):
    src = open(path, encoding="utf-8", errors="replace").read()
    bad = []
    for macro in LOG_MACROS:
        for m in re.finditer(r"\b" + macro + r"\s*\(", src):
            start = m.end()          # 括号内起点
            depth, i = 1, start
            while i < len(src) and depth:
                if src[i] == "(":
                    depth += 1
                elif src[i] == ")":
                    depth -= 1
                elif src[i] in "\"'":
                    q = src[i]
                    i += 1
                    while i < len(src):
                        if src[i] == "\\":
                            i += 2
                            continue
                        if src[i] == q:
                            break
                        i += 1
                i += 1
            inner = src[start:i - 1]
            args = split_args(inner)
            if len(args) < 2:
                continue
            fmt = literal_text(args[1])
            if fmt is None:
                continue
            specs = [x for x in SPEC_RE.findall(fmt) if x != "%%"]
            n_args = len(args) - 2
            if len(specs) != n_args:
                line = src[:m.start()].count("\n") + 1
                bad.append((path, line, len(specs), n_args, fmt))
    return bad


def main():
    root = sys.argv[1] if len(sys.argv) > 1 else "src"
    files = sorted(glob.glob(os.path.join(root, "**", "*.c"), recursive=True))
    bad = []
    for f in files:
        bad += check_file(f)
    if bad:
        print("LOGARGS: %d MISMATCH" % len(bad))
        for path, line, want, got, fmt in bad:
            print("  %s:%d  format expects %d specifier(s), got %d arg(s): %r"
                  % (path, line, want, got, fmt))
        return 1
    print("LOGARGS: PASS (%d file(s))" % len(files))
    return 0


if __name__ == "__main__":
    sys.exit(main())
