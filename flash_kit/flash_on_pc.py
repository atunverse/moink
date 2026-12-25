#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""
flash_on_pc.py —— 命令行刷机（整包 merged.bin @ 0x0）。

本板走 C3 芯片自带 USB-Serial/JTAG（VID 0x303a / PID 0x1001）。浏览器网页烧录器
（esptool.js / WebSerial）在这个板上会卡死在 `Stub running...`（一个字节都写不进，
芯片停在 stub，表现为不出热点 + 按键无反应），所以必须走本脚本。

用法：
    python flash_on_pc.py                  # 自动选口 + 刷 moink_*_merged.bin（会先问方式）
    python flash_on_pc.py --list           # 只列串口
    python flash_on_pc.py --port COM7      # 指定口
    python flash_on_pc.py --bin xxx.bin    # 指定镜像
    python flash_on_pc.py --mode 2         # 跳过交互：1=整包 2=只刷固件 3=退出
    python flash_on_pc.py --no-stub        # 走 ROM 加载器（卡死兜底）
    python flash_on_pc.py --keep           # 不打印拔插提示
    python flash_on_pc.py --force          # 跳过整包检查（危险，别用）

★ 刷写方式（环境就绪后由菜单选择）：
    1  整包刷写（含 NVS）—— bootloader + 分区表 + app 全写，设置/图库/WiFi 记录清零
    2  只刷固件（保留 NVS）—— 写 bootloader + 分区表 + app，跳过 0x9000..0x10000
       （nvs / otadata / phy_init），并把 otadata 清空以强制从 ota_0 启动
    3  退出，不做任何写入

★ 本脚本往 0x0 写的是「整包」（bootloader@0x0 + 分区表@0x8000 + app@0x10000）。
  把单纯的 app 镜像（firmware.bin / moink_*_app.bin）按 0x0 写，会覆盖
  bootloader、分区表和 NVS —— 芯片从此没有可用分区表，表现为「开机一直重启、
  串口刷 SHA-256 comparison failed」。2026-11-16 实测踩过一次，故加整包检查。

注意：本机 COM4/COM5 是「蓝牙链接上的标准串行」虚拟口，没有 VID，必须跳过。
"""
import os
import re
import sys
import glob
import shutil
import argparse
import tempfile
import subprocess

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)

# 真实 USB 设备的 VID 优先级（C3 原生 USB 最优先）
VID_PRIORITY = {0x303A: 0, 0x1A86: 1, 0x10C4: 2, 0x0403: 3}

# 分区边界（与 partitions.csv 一致）。「只刷固件」模式要跳过 0x9000..0x10000：
#   nvs      0x9000 +16KB  用户设置（屏型/接法/WiFi/热点名/图库元数据）
#   otadata  0xD000 +8KB   决定从 ota_0 还是 ota_1 启动
#   phy_init 0xF000 +4KB   射频校准
# 为什么仍要清 otadata：不清的话，若设备原本从 ota_1 启动，只写 ota_0 等于白刷。
NVS_OFF  = 0x9000
OTA_OFF  = 0xD000
APP_OFF  = 0x10000
OTA_SIZE = 0x2000


def list_ports():
    try:
        from serial.tools import list_ports as lp
    except ImportError:
        print("pyserial missing; run under the managed venv python")
        return []
    out = []
    for p in lp.comports():
        vid = getattr(p, "vid", None)
        out.append((p.device, vid, getattr(p, "pid", None), p.description or ""))
    return out


def pick_port():
    ports = list_ports()
    real = [p for p in ports if p[1] is not None]   # 只认有 VID 的真实 USB
    if not real:
        return None
    real.sort(key=lambda p: (VID_PRIORITY.get(p[1], 99), p[0]))
    return real[0][0]


VERSION_RE = re.compile(r"^moink_R(\d+)\.(\d+)\.(\d+)(?:-(\d+))?_(?:app|merged)\.bin$", re.I)


def _version_key(path):
    """R1.4.3 -> (1,4,3,9999)；R1.4.3-19 -> (1,4,3,19)；旧命名 moink_r1 -> (0,0,0,0)。

    没有批次后缀的是正式版，同版本号下应排在 -19 这类开发批之后。"""
    m = VERSION_RE.match(os.path.basename(path))
    if not m:
        return (0, 0, 0, 0)
    major, minor, patch, seq = m.groups()
    return (int(major), int(minor), int(patch), int(seq) if seq else 9999)


def find_merged():
    """先用 kit 自己目录里的整包，没有再找上一级；同一目录按版本号取最新。

    R1.4.3 之前只 glob 上一级目录并用 sorted()[-1]（字典序）——在工程根目录下跑时，
    小写的 moink_r1_merged.bin 排在 moink_R1.4.3_merged.bin 后面被选中，
    刷进去的是旧固件。"""
    for d, label in ((HERE, "kit 目录"), (ROOT, "上一级目录")):
        hits = [p for p in glob.glob(os.path.join(d, "moink_*_merged.bin"))
                if VERSION_RE.match(os.path.basename(p))]
        if not hits:
            continue
        hits.sort(key=_version_key)
        if len(hits) > 1:
            shown = ", ".join(os.path.basename(p) for p in hits[-3:])
            print("candidates in %s: %d 个（最新 3 个：%s）" % (label, len(hits), shown))
        return hits[-1]
    return None


def looks_merged(path):
    """整包判据：0x0 是 ESP 镜像魔数、0x8000 是分区表魔数 0xAA50、0x10000 又是镜像魔数。

    单独给 app 镜像时 0x8000 处不是分区表，这里会判否 —— 那种文件只能写到
    0x10000，写到 0x0 会把 bootloader + 分区表 + NVS 一起盖掉。
    """
    try:
        with open(path, "rb") as f:
            head = f.read(0x10001)
    except OSError:
        return False
    if len(head) < 0x10001:
        return False
    return (head[0:1] == b"\xe9"
            and head[0x8000:0x8002] == b"\xaa\x50"
            and head[0x10000:0x10001] == b"\xe9")


def _slice(src, start, end, dst):
    """把 src 的 [start,end) 切到 dst；end=None 表示到文件尾。"""
    with open(src, "rb") as f:
        f.seek(start)
        data = f.read() if end is None else f.read(max(0, end - start))
    with open(dst, "wb") as f:
        f.write(data)
    return dst


def build_flash_cmd(base, mode, binfile):
    """返回 (esptool 参数, 需要清理的临时目录或 None)。

    mode 1 = 整包一条写（连 NVS 一起刷掉）。
    mode 2 = 分段写：0x0 写 bootloader+分区表，跳过 NVS，清 otadata，app 写 ota_0。
             这样用户设置、WiFi 记录、图库都保留。
    """
    if mode == 1:
        return base + ["write_flash", "0x0", binfile], None

    tmp = tempfile.mkdtemp(prefix="moink_flash_")
    head  = _slice(binfile, 0, NVS_OFF, os.path.join(tmp, "head.bin"))
    app   = _slice(binfile, APP_OFF, None, os.path.join(tmp, "app.bin"))
    blank = os.path.join(tmp, "otadata_blank.bin")
    with open(blank, "wb") as f:
        f.write(b"\xff" * OTA_SIZE)      # 全 0xFF = 擦除，bootloader 会回落到 ota_0
    cmd = base + ["write_flash",
                  "0x0", head,
                  "0x%X" % OTA_OFF, blank,
                  "0x%X" % APP_OFF, app]
    return cmd, tmp


def choose_mode(preset, port, binfile, size):
    """环境准备好之后再问：写入方式直接决定「设置还在不在」，不能默认。"""
    if preset in ("1", "2", "3"):
        return preset
    if not sys.stdin.isatty():
        print("非交互环境：请显式指定 --mode 1|2|3")
        return None

    print("")
    print("=" * 62)
    print(" 墨印 MoInk 刷机")
    print("   端口 : %s" % port)
    print("   镜像 : %s (%d B)" % (os.path.basename(binfile), size))
    print("=" * 62)
    print(" 请选择刷写方式：")
    print("")
    print("   1) 整包刷写（含 NVS）")
    print("      固件 + 分区表 + 全部设置一起重写，等于恢复出厂。")
    print("      热点名、WiFi 记录、屏型/接法、图库都会被清空。")
    print("      适合：第一次使用、设置错乱、要彻底重来。")
    print("")
    print("   2) 只刷固件（保留 NVS）")
    print("      只写固件与分区表，设置、WiFi 记录、图库全部保留。")
    print("      适合：日常升级（推荐）。")
    print("")
    print("   3) 退出")
    print("")
    while True:
        try:
            c = input(" 输入 1 / 2 / 3：").strip()
        except (EOFError, KeyboardInterrupt):
            print("")
            return None
        if c in ("1", "2", "3"):
            return c
        print(" 请输入 1、2 或 3")


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--list", action="store_true")
    ap.add_argument("--port", default=None)
    ap.add_argument("--bin", default=None)
    ap.add_argument("--baud", type=int, default=460800)
    ap.add_argument("--no-stub", action="store_true")
    ap.add_argument("--keep", action="store_true")
    ap.add_argument("--force", action="store_true")
    ap.add_argument("--mode", choices=["1", "2", "3"], default=None,
                    help="1=整包(含NVS)  2=只刷固件(保留NVS)  3=退出；不传则交互询问")
    args = ap.parse_args()

    if args.list:
        for dev, vid, pid, desc in list_ports():
            tag = ("VID 0x%04X PID 0x%04X" % (vid, pid)) if vid is not None else "no VID (virtual)"
            print("%-8s %-28s %s" % (dev, tag, desc))
        return 0

    port = args.port or pick_port()
    if not port:
        print("no real USB serial device found (virtual ports without VID are skipped)")
        print("connect the board over its native USB and retry, or pass --port")
        return 1

    binfile = args.bin or find_merged()
    if not binfile or not os.path.exists(binfile):
        print("no merged bin found; run package_bins.py first")
        return 1

    if not args.force and not looks_merged(binfile):
        print("!! 拒绝烧录：%s 不是整包" % os.path.basename(binfile))
        print("   整包 = bootloader@0x0 + 分区表@0x8000 + app@0x10000；")
        print("   把 app 镜像按 0x0 写会覆盖 bootloader/分区表/NVS，设备将无法启动。")
        print("   先跑：python tools/package_bins.py <tag> 生成 moink_<tag>_merged.bin")
        print("   确认要强写请加 --force。")
        return 2

    print("flash  : %s (%d B)" % (binfile, os.path.getsize(binfile)))
    print("port   : %s @ %d" % (port, args.baud))

    mode = choose_mode(args.mode, port, binfile, os.path.getsize(binfile))
    if mode is None:
        print("已取消，未做任何写入。")
        return 1
    if mode == "3":
        print("已退出，未做任何写入。")
        return 0
    mode = int(mode)

    if mode == 2 and not looks_merged(binfile):
        print("!! 「只刷固件」需要整包（含分区表），%s 不是整包" % os.path.basename(binfile))
        print("   请改用 moink_<tag>_merged.bin，或选择 1（整包刷写）。")
        return 2

    if not args.keep:
        print("hint   : if it hangs at 'Stub running...', unplug/replug USB and retry with --no-stub")

    base = [sys.executable, "-m", "esptool",
            "--chip", "esp32c3",
            "--port", port,
            "--baud", str(args.baud)]
    if args.no_stub:
        base.append("--no-stub")

    cmd, tmpdir = build_flash_cmd(base, mode, binfile)
    if mode == 1:
        print("方式   : 整包刷写（含 NVS）—— 设置、WiFi 记录、图库都会清零")
    else:
        print("方式   : 只刷固件（保留 NVS）—— 设置、WiFi 记录、图库都保留")

    try:
        r = subprocess.run(cmd)
    finally:
        if tmpdir:
            shutil.rmtree(tmpdir, ignore_errors=True)

    if r.returncode == 0:
        if mode == 1:
            print("done. 整包已写入。设置与图库已清空，热点恢复为 MoInk-XXXX（开放），"
                  "首次打开页面会弹引导。")
        else:
            print("done. 固件已更新，原有设置与图库保留。")
    return r.returncode


if __name__ == "__main__":
    raise SystemExit(main())
