#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""
package_bins.py [tag] —— 把 6 个硬件变体的编译产物打成刷机/OTA 用的 bin。

用受管 venv 的解释器运行（里面装了 esptool）：
    python tools/package_bins.py R1.5.0

每个硬件变体（PlatformIO env）产出两份：
    moink_<tag>_<hw>_merged.bin  整包（0x0）：bootloader + partitions + app，USB 刷机用
    moink_<tag>_<hw>_app.bin     app 镜像：OTA 上传用（firmware.bin 的原样拷贝）

hw 取值：fly / fpc_old / fpc_new / fpc_dec / board_old / board_new
合并参数沿用已验证配置：esp32c3 / dio / 40m / 4MB。
"""
import os
import sys
import shutil
import subprocess

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)

# (PlatformIO env, 镜像名里的硬件标识, 中文名) —— 顺序同时是刷机菜单顺序
HW_VARIANTS = [
    ("moink_fly",       "fly",       "飞线版"),
    ("moink_fpc_old",   "fpc_old",   "FPC 老排线"),
    ("moink_fpc_new",   "fpc_new",   "FPC 新排线"),
    ("moink_fpc_dec",   "fpc_dec",   "FPC 12月改版"),
    ("moink_board_old", "board_old", "老整合板"),
    ("moink_board_new", "board_new", "新整合板"),
]


def esptool(args):
    """用当前解释器的 esptool 模块跑命令（venv 里已装）。"""
    cmd = [sys.executable, "-m", "esptool"] + args
    subprocess.run(cmd, check=True)


def kit_names(tag):
    """一个版本全部变体的 12 个 bin 文件名。"""
    keep = set()
    for _, hw, _ in HW_VARIANTS:
        keep.add("moink_%s_%s_app.bin" % (tag, hw))
        keep.add("moink_%s_%s_merged.bin" % (tag, hw))
    return keep


def sync_flash_kit(tag):
    """把本次全部变体的 bin 放进 flash_kit，并删掉其它版本的 bin。

    刷机脚本在 kit 目录里按「版本 + 硬件版本」选镜像；只留当前版本，
    就不会再出现「目录里躺着好几个版本、一键脚本刷成旧的」这种事。"""
    kit = os.path.join(ROOT, "flash_kit")
    if not os.path.isdir(kit):
        return
    keep = kit_names(tag)
    copied = 0
    for name in sorted(keep):
        src = os.path.join(ROOT, name)
        if os.path.exists(src):
            shutil.copyfile(src, os.path.join(kit, name))
            copied += 1
    for name in sorted(os.listdir(kit)):
        if name in keep:
            continue
        if name.startswith("moink_") and name.endswith(("_app.bin", "_merged.bin")):
            os.remove(os.path.join(kit, name))
            print("kit del  -> %s (旧版本)" % name)
    print("kit      -> %s（写入 %d 个 bin，保留 %d 个当前版本 bin）"
          % (kit, copied, len(keep)))


def main():
    if len(sys.argv) < 2:
        print("用法: python tools/package_bins.py <tag>   例：R1.5.0")
        return 1
    tag = sys.argv[1]

    built = []
    missing = []
    for env, hw, label in HW_VARIANTS:
        build = os.path.join(ROOT, ".pio", "build", env)
        boot = os.path.join(build, "bootloader.bin")
        part = os.path.join(build, "partitions.bin")
        app = os.path.join(build, "firmware.bin")
        for p in (boot, part, app):
            if not os.path.exists(p):
                missing.append("%s (%s)" % (p, label))
        if all(os.path.exists(p) for p in (boot, part, app)):
            built.append((env, hw, label, boot, part, app))

    if missing:
        print("missing build artifact(s): %s" % ", ".join(missing))
        print("先编译全部硬件变体：python -m platformio run")
        return 1

    for env, hw, label, boot, part, app in built:
        app_out = os.path.join(ROOT, "moink_%s_%s_app.bin" % (tag, hw))
        merged = os.path.join(ROOT, "moink_%s_%s_merged.bin" % (tag, hw))
        shutil.copyfile(app, app_out)
        esptool([
            "--chip", "esp32c3", "merge_bin",
            "-o", merged,
            "--flash_mode", "dio",
            "--flash_freq", "40m",
            "--flash_size", "4MB",
            "0x0", boot,
            "0x8000", part,
            "0x10000", app,
        ])
        print("app     -> %s (%d B)" % (os.path.basename(app_out), os.path.getsize(app_out)))
        print("merged  -> %s (%d B)" % (os.path.basename(merged), os.path.getsize(merged)))

    sync_flash_kit(tag)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
