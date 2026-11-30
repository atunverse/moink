#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""把编译产物装入 flash_kit/ 并打包成一键刷机包 zip。

用法：
    python tools/package_flashkit.py [tag]        # tag 默认 R1.4.1

流程：
    1. 把 flash_kit/ 里的脚本 / bat / 说明打成 zip 的 flash_kit/ 子目录
    2. 把根目录的 moink_<tag>_app.bin / moink_<tag>_merged.bin 放到 zip 根目录
       —— flash_on_pc.py 用 ROOT=dirname(HERE) 在「上一级」找 merged.bin，
          所以 bin 必须在 flash_kit/ 的上一级，不能塞进 flash_kit/ 里

设计要点：
    * zip 条目强制 UTF-8 标志位（bit 11），Windows 资源管理器解压中文文件名不乱
    * 只打包文件，不递归子目录、不含 __pycache__，保持刷机包干净
    * .bat 强制 CRLF：CI 在 Linux 上 checkout 出 LF，cmd.exe 解析纯 LF 批处理
      会在 goto/set /p 处错乱报"不是内部或外部命令"，打包时统一转为 CRLF
"""
import os
import shutil
import sys
import zipfile

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)
KIT = os.path.join(ROOT, "flash_kit")


def main():
    tag = sys.argv[1] if len(sys.argv) > 1 else "R1.4.1"
    app = os.path.join(ROOT, "moink_%s_app.bin" % tag)
    merged = os.path.join(ROOT, "moink_%s_merged.bin" % tag)

    for p in (app, merged):
        if not os.path.isfile(p):
            print("!! 缺少编译产物：%s" % p)
            print("   请先运行 python tools/package_bins.py %s" % tag)
            return 1

    # 1. 打包 zip：flash_kit/ 子目录放脚本/bat/说明，bin 放 zip 根目录
    out = os.path.join(ROOT, "MoInk-FlashKit-%s.zip" % tag)

    def add_entry(zf, arcname, path, force_crlf=False):
        zi = zipfile.ZipInfo(arcname)
        zi.flag_bits |= 0x800          # UTF-8 文件名标志，Windows 解压不乱
        zi.compress_type = zipfile.ZIP_DEFLATED
        zi.external_attr = (0o644 & 0xFFFF) << 16
        with open(path, "rb") as fp:
            data = fp.read()
        # .bat 必须是 CRLF，否则 cmd.exe 在 goto/set /p 处跳转错乱
        if force_crlf:
            data = data.replace(b"\r\n", b"\n").replace(b"\n", b"\r\n")
        with zf.open(zi, "w") as zout:
            zout.write(data)
        print("  打包: %s (%d B)" % (arcname, len(data)))

    with zipfile.ZipFile(out, "w", zipfile.ZIP_DEFLATED) as zf:
        # flash_kit/ 里的工具文件（不含 bin——bin 要在上一级）
        for name in sorted(os.listdir(KIT)):
            path = os.path.join(KIT, name)
            if not os.path.isfile(path):
                continue
            if name.startswith("__pycache__") or name.endswith((".pyc", ".tmp")):
                continue
            if name.lower().endswith(".bin"):
                continue   # 仓库 flash_kit/ 里可能残留旧 bin，不打包
            add_entry(zf, "flash_kit/" + name, path, force_crlf=name.lower().endswith(".bat"))

        # 固件 bin 放 zip 根目录（= flash_on_pc.py 的 ROOT 上一级）
        for p in (app, merged):
            add_entry(zf, os.path.basename(p), p)

    print("wrote %s (%d B)" % (out, os.path.getsize(out)))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
