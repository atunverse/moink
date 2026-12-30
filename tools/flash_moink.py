#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""
flash_on_pc.py —— 命令行刷机（整包 merged.bin @ 0x0），支持 6 种硬件版本。

本板走 C3 芯片自带 USB-Serial/JTAG（VID 0x303a / PID 0x1001）。浏览器网页烧录器
（esptool.js / WebSerial）在这个板上会卡死在 `Stub running...`（一个字节都写不进，
芯片停在 stub，表现为不出热点 + 按键无反应），所以必须走本脚本。

R1.5.0：固件按硬件版本在编译期固定（引脚 / 自锁 / 排线老新 / 系统 LED）。
刷机前必须选硬件版本，脚本只写对应版本的镜像：

    fly        飞线版（无自锁）
    fpc_old    免飞线 FPC 老排线（无 CH213K，有自锁）
    fpc_new    免飞线 FPC 新排线（带 CH213K，有自锁，唤醒 GPIO1 / 自锁 GPIO2）
    fpc_dec    免飞线 FPC 12月改版（带 CH213K，有自锁，GPIO1/2 互换：唤醒 GPIO2 / 自锁 GPIO1）
    board_old  老整合板（有自锁）
    board_new  新整合板（2026-12-24，无自锁，GPIO2 系统 LED）

用法：
    python flash_on_pc.py                  # 自动选口 + 选硬件版本 + 选刷写方式；失败自动回主菜单
    python flash_on_pc.py --hw board_new   # 指定硬件版本（配合 --mode 可全自动）
    python flash_on_pc.py --hw list        # 只列出可选硬件版本
    python flash_on_pc.py --list           # 只列串口
    python flash_on_pc.py --port COM7      # 指定口
    python flash_on_pc.py --bin xxx.bin    # 指定镜像（跳过选硬件版本，不推荐）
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

★ 顺序：先主菜单（选硬件版本 / 刷写方式）→ 再检测 COM 口 → 刷机。
  没插设备时停在选择完成后的等待提示，不会反复刷主菜单；刷机失败才自动回主菜单，
  不必关掉窗口重新打开；在硬件菜单选「0 退出」或刷写方式菜单选「3 退出」才离开。
  非交互（指定了 --mode 或标准输入不是终端）保持单次执行，便于脚本调用。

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

# 硬件版本（顺序 = 菜单顺序）：id, 中文名, 说明
HW_VARIANTS = [
    ("fly",       "飞线版",     "无自锁"),
    ("fpc_old",   "FPC 老排线",  "无 CH213K，自锁"),
    ("fpc_new",   "FPC 新排线",  "带 CH213K，自锁；唤醒 GPIO1/自锁 GPIO2"),
    ("fpc_dec",   "FPC 12月改版", "带 CH213K，自锁；GPIO1/2 互换：唤醒 GPIO2/自锁 GPIO1"),
    ("board_old", "老整合板",    "自锁"),
    ("board_new", "新整合板",    "2026-12-24，无自锁，系统 LED"),
]
HW_BY_ID = {h[0]: h for h in HW_VARIANTS}
HW_ORDER = [h[0] for h in HW_VARIANTS]

# 分区边界（与 partitions.csv 一致）。「只刷固件」模式要跳过 0x9000..0x10000：
#   nvs      0x9000 +16KB  用户设置（屏型/唤醒/WiFi/热点名/图库元数据）
#   otadata  0xD000 +8KB   决定从 ota_0 还是 ota_1 启动
#   phy_init 0xF000 +4KB   射频校准
# 为什么仍要清 otadata：不清的话，若设备原本从 ota_1 启动，只写 ota_0 等于白刷。
NVS_OFF  = 0x9000
OTA_OFF  = 0xD000
APP_OFF  = 0x10000
OTA_SIZE = 0x2000

# 新命名：moink_R1.5.0_board_new_merged.bin
VERSION_RE = re.compile(
    r"^moink_R(\d+)\.(\d+)\.(\d+)(?:-(\d+))?_([a-z_]+)_(app|merged)\.bin$", re.I)
# 旧命名（R1.4.4 及以前）：moink_R1.4.4_merged.bin
LEGACY_RE = re.compile(r"^moink_R(\d+)\.(\d+)\.(\d+)(?:-(\d+))?_(app|merged)\.bin$", re.I)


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


def _key(major, minor, patch, seq):
    """R1.4.3 -> (1,4,3,9999)；R1.4.3-19 -> (1,4,3,19)。无后缀视为正式版排最后。"""
    return (int(major), int(minor), int(patch), int(seq) if seq else 9999)


def parse_bin_name(path):
    """返回 (版本键, 版本字符串, hw 或 None, kind) ；不识别返回 None。"""
    name = os.path.basename(path)
    m = VERSION_RE.match(name)
    if m:
        major, minor, patch, seq, hw, kind = m.groups()
        ver = "R%s.%s.%s%s" % (major, minor, patch, ("-" + seq) if seq else "")
        return (_key(major, minor, patch, seq), ver, hw.lower(), kind.lower())
    m = LEGACY_RE.match(name)
    if m:
        major, minor, patch, seq, kind = m.groups()
        ver = "R%s.%s.%s%s" % (major, minor, patch, ("-" + seq) if seq else "")
        return (_key(major, minor, patch, seq), ver, None, kind.lower())
    return None


def find_merged_candidates():
    """优先用 kit 自己目录，没有再找上一级；取版本号最高的一组整包。

    返回 [(path, hw_or_None, verstr)]；同目录多硬件版本时全部列出供选择。"""
    for d, label in ((HERE, "kit 目录"), (ROOT, "上一级目录")):
        hits = []
        for p in glob.glob(os.path.join(d, "moink_*_merged.bin")):
            info = parse_bin_name(p)
            if info and info[3] == "merged":
                hits.append((p, info[0], info[1], info[2]))
        if not hits:
            continue
        best = max(h[1] for h in hits)
        group = [h for h in hits if h[1] == best]
        # 同 hw 重复时去重（按文件名）
        seen = set(); out = []
        for p, _, ver, hw in sorted(group, key=lambda x: os.path.basename(x[0])):
            key = hw or "__legacy__"
            if key in seen:
                continue
            seen.add(key)
            out.append((p, hw, ver))
        if len(hits) > len(group):
            print("注意：%s 有其它版本的镜像，已选最高版本 %s" % (label, out[0][2]))
        return out
    return []


def choose_hw(cands, hw_arg):
    """从候选镜像里选硬件版本。cands = [(path, hw, ver)]。"""
    if hw_arg:
        hw_arg = hw_arg.strip().lower()
        for path, hw, ver in cands:
            if hw == hw_arg:
                return path
        if hw_arg == "list":
            return None
        print("!! 找不到硬件版本 %s 的镜像；可用：%s"
              % (hw_arg, ", ".join(sorted({h for _, h, _ in cands if h}))))
        return None

    if len(cands) == 1:
        path, hw, ver = cands[0]
        if hw is None:
            print("注意：这是旧版单一镜像 %s，无法确认硬件版本。" % os.path.basename(path))
        return path

    # 多硬件版本：交互菜单
    by_hw = {hw: path for path, hw, _ in cands if hw}
    ver = cands[0][2]
    if not sys.stdin.isatty():
        print("检测到 %s 有 %d 个硬件版本镜像；非交互环境请用 --hw 指定：" % (ver, len(by_hw)))
        print("  " + " | ".join(HW_ORDER))
        return None

    print("")
    print("=" * 62)
    print(" 墨印 MoInk 刷机 · 选择硬件版本（固件 %s）" % ver)
    print("=" * 62)
    print(" 引脚 / 自锁 / 系统 LED 都由硬件版本决定，选错会导致屏不亮、按键无反应；")
    print(" 拿不准先核对板子丝印（新整合板 = 2026-12-24 更新）。")
    print("")
    for i, hid in enumerate(HW_ORDER, 1):
        if hid not in by_hw:
            continue
        _, name, desc = HW_BY_ID[hid]
        print("   %d) %-8s %s（%s）" % (i, hid, name, desc))
    print("   0) 退出")
    print("")
    while True:
        try:
            c = input(" 输入硬件版本编号（如 5）或 id（如 board_new），0 退出：").strip().lower()
        except (EOFError, KeyboardInterrupt):
            print("")
            return None
        if c in ("0", "q", "exit"):
            print("")
            return None
        if c in by_hw:
            return by_hw[c]
        nums = [hid for hid in HW_ORDER if hid in by_hw]
        if c.isdigit() and 1 <= int(c) <= len(nums):
            return by_hw[nums[int(c) - 1]]
        print(" 输入不对，请重选。")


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


def choose_mode(preset, port, binfile, size, hw_name=""):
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
    if hw_name:
        print("   硬件 : %s" % hw_name)
    print("=" * 62)
    print(" 请选择刷写方式：")
    print("")
    print("   1) 整包刷写（含 NVS）")
    print("      固件 + 分区表 + 全部设置一起重写，等于恢复出厂。")
    print("      热点名、WiFi 记录、屏型、图库都会被清空。")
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


def print_failure_hint(rc, port):
    """失败时给出针对性提示，然后自动回主菜单，不要求关窗口重开。"""
    print("")
    print("!! 本次刷机未成功（返回码 %s），马上回到主菜单，不用关窗口。" % rc)
    print("   若报 ClearCommError / PermissionError(13, ..., 22)：复位时 COM 口掉线，按顺序试：")
    print("     1) 拔插一次 USB，换能传数据的短线直插主板 USB 口（不要过 Hub / 延长线）")
    print("     2) 关掉其它占用串口的程序；整合板刷机全程按住按键不放")
    print("     3) 回主菜单后重新选硬件/端口，并加 --no-stub、降波特率再试")
    print("   若报 wrong hardware variant：回主菜单重新选对硬件版本。")
    if port:
        print("   本次端口：%s（重插后 COM 号可能变化，回主菜单会自动重新扫描）" % port)
    print("")


def wait_port(args):
    """主菜单选完后才检测 COM 口；未插设备时等待用户插好按回车，不回主菜单刷屏。"""
    if args.port:
        return args.port
    while True:
        port = pick_port()
        if port:
            return port
        print("no real USB serial device found (virtual ports without VID are skipped)")
        if not sys.stdin.isatty():
            print("connect the board over its native USB and retry, or pass --port")
            return None
        print("请插上板子的 USB 线，然后按回车重新检测（输入 q 退出）：")
        try:
            c = input("> ").strip().lower()
        except (EOFError, KeyboardInterrupt):
            print("")
            return None
        if c in ("q", "0", "exit"):
            return None


def run_once(args, retry_menu):
    """执行一次完整刷机流程。返回 (rc, action)，action ∈ done/cancel/retry/fatal。"""
    hw_name = ""
    if args.bin:
        binfile = args.bin
        info = parse_bin_name(binfile)
        if info and info[2]:
            hw_name = "%s（%s）" % (HW_BY_ID.get(info[2], (info[2], info[2], ""))[1], info[2])
    else:
        cands = find_merged_candidates()
        if not cands:
            print("no merged bin found; run package_bins.py first")
            return 1, ("retry" if retry_menu else "fatal")
        binfile = choose_hw(cands, args.hw)
        if not binfile or not os.path.exists(binfile):
            print("未选择硬件版本或找不到镜像；已取消。")
            return 3, ("cancel" if args.hw is None else "fatal")
        info = parse_bin_name(binfile)
        if info and info[2] and info[2] in HW_BY_ID:
            hw_name = "%s（%s）" % (HW_BY_ID[info[2]][1], info[2])

    if not args.force and not looks_merged(binfile):
        print("!! 拒绝烧录：%s 不是整包" % os.path.basename(binfile))
        print("   整包 = bootloader@0x0 + 分区表@0x8000 + app@0x10000；")
        print("   把 app 镜像按 0x0 写会覆盖 bootloader/分区表/NVS，设备将无法启动。")
        print("   先跑：python tools/package_bins.py <tag> 生成 moink_<tag>_<hw>_merged.bin")
        print("   确认要强写请加 --force。")
        return 2, ("retry" if retry_menu and not args.bin else "fatal")

    print("flash  : %s (%d B)" % (binfile, os.path.getsize(binfile)))
    if hw_name:
        print("hw     : %s" % hw_name)

    mode = choose_mode(args.mode, args.port or "待检测（选完方式后扫描）",
                       binfile, os.path.getsize(binfile), hw_name)
    if mode is None:
        print("已取消，未做任何写入。")
        return 3, "cancel"
    if mode == "3":
        print("已退出，未做任何写入。")
        return 3, "cancel"
    mode = int(mode)

    if mode == 2 and not looks_merged(binfile):
        print("!! 「只刷固件」需要整包（含分区表），%s 不是整包" % os.path.basename(binfile))
        print("   请改用 moink_<tag>_<hw>_merged.bin，或选择 1（整包刷写）。")
        return 2, ("retry" if retry_menu else "fatal")

    # 主菜单（硬件版本 + 刷写方式）选完之后才检测 COM 口
    port = wait_port(args)
    if not port:
        print("已取消，未做任何写入。")
        return 3, "cancel"
    print("port   : %s @ %d" % (port, args.baud))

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
        return 0, "done"
    return r.returncode, ("retry" if retry_menu else "fatal")


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--list", action="store_true")
    ap.add_argument("--port", default=None)
    ap.add_argument("--bin", default=None)
    ap.add_argument("--hw", default=None,
                    help="硬件版本 id：fly / fpc_old / fpc_new / fpc_dec / board_old / board_new；list = 只列出")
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

    if args.hw and args.hw.strip().lower() == "list":
        print("可选硬件版本：")
        for hid in HW_ORDER:
            _, name, desc = HW_BY_ID[hid]
            print("  %-8s %s（%s）" % (hid, name, desc))
        return 0

    # 交互模式（双击 bat 或直接运行）：失败自动回主菜单，直到刷成功或主动退出
    retry_menu = sys.stdin.isatty() and args.mode is None
    while True:
        rc, action = run_once(args, retry_menu)
        if action in ("done", "cancel", "fatal"):
            return rc
        print_failure_hint(rc, args.port)
        print(">>> 回到主菜单，重新选择硬件版本 / 刷写方式（COM 口会在选完后重新扫描）")
        print("")


if __name__ == "__main__":
    raise SystemExit(main())
