#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""番茄钟固件真机测试（PC 直连设备热点或局域网）。

用法：
    python tools/test_pomo.py                  # 查状态
    python tools/test_pomo.py start 1          # 启动 1 分钟（快速验证）
    python tools/test_pomo.py start 25         # 启动 25 分钟
    python tools/test_pomo.py stop
    python tools/test_pomo.py watch            # 每 5 s 打印剩余时间

说明：start 会触发一次整帧刷新（约 30 s），接口立即返回 202，
      之后每秒局刷数字区。
"""
import json
import sys
import time
import urllib.request

IP = "192.168.2.119"
OPENER = urllib.request.build_opener(urllib.request.ProxyHandler({}))


def call(qs=""):
    url = "http://%s/api/pomo%s" % (IP, qs)
    try:
        with OPENER.open(url, timeout=10) as r:
            body = r.read().decode("utf-8", "replace")
            return r.status, body
    except Exception as e:
        return -1, str(e)


def main():
    cmd = sys.argv[1] if len(sys.argv) > 1 else ""

    if cmd == "start":
        m = sys.argv[2] if len(sys.argv) > 2 else "25"
        print(call("?cmd=start&min=%s" % m))
    elif cmd == "stop":
        print(call("?cmd=stop"))
    elif cmd == "watch":
        t0 = time.time()
        while time.time() - t0 < 3600:
            st, body = call()
            try:
                d = json.loads(body)
            except Exception:
                d = {"raw": body}
            print("t=%4ds %s" % (int(time.time() - t0), d))
            if not d.get("running", False) and time.time() - t0 > 10:
                print("stopped")
                break
            time.sleep(5)
    else:
        print(call())


if __name__ == "__main__":
    main()
