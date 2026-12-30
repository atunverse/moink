# AGENT-GUIDE — 给自动化编码 Agent 的操作手册

> 给在 GitHub 上看到本仓库、或在本机接手改动的 AI Agent / 自动化工具。目标：让你在**不破坏设备安全与既有契约**的前提下改代码、跑门禁、交回可验证的结果。
> 人类贡献者看同一份也有用。当前版本 `R1.5.1`，`api = 2`；六类硬件版本已改为编译期固定。

---

## 1. 项目一句话

ESP32-C3 固件 + 内嵌单文件网页控制页（拍立得 / 便签 / 看板）+ 一组本机 Python / Node 工具。照片与便签画面由**浏览器**合成为 768×552 2bpp 四色帧上传；看板六套模板由**固件**自绘。控制页压缩内嵌在固件里，没有独立发布或热更。

## 2. 仓库地图（先认这几个）

| 路径 | 是什么 |
|---|---|
| `src/*.c` / `src/*.h` | 固件（ESP-IDF 6.1）；`CMakeLists.txt` 里的 `MOINK_SRCS` 才是编译清单（`pomo*.c` 不在其中，是死代码） |。分层：`main.c` 只做装配 + HTTP 路由；设备动作（刷屏 / 轮播 / 按键 / 回睡）在 `actions.c`；CPU DFS、WiFi 省电等策略在 `power_policy.c`，动作层不得 include httpd 头
| `page/src/` | 控制页源码（`01-style.css`、`02-body.html`、`10~70-*.js`）；`45-screen.js` 是看板面板，历史上漏跟踪过，克隆后若缺先检查 |
| `page/build.py` → `page/index.dev.html` + `page/index.html` | 页面构建器与两份产物（前者带注释用于门禁/调试，后者零注释用于内嵌） |
| `src/index_html.h` | `tools/make_index_header.py` 从 `page/index.html` 生成的 gzip 字节数组 |
| `src/font_bitmap.c` | `tools/gen_font.py` 生成的矢量字库（435 字形，勿手改） |
| `tools/*.py` / `tools/*.js` | 构建、门禁、截图、刷机、打包 |
| `flash_kit/` | 一键刷机包内容（bat + 脚本 + 说明书 + 当前版本 6 个变体的 bin） |
| `docs/` | 正式文档；`docs/archive/` 是过期历史，**不要当现状依据** |
| `backups/`、`releases/`、`logs/`、根目录大量 `.log` / `.zip` | 本地过程产物，已被 `.gitignore` 忽略或仅本地存在 |

详细架构、任务表、数据流见 `docs/ARCHITECTURE.md`；字段级契约见 `docs/CONTRACT.md`；改动套路见 `docs/自定义开发指南.md`。

## 3. 不可违反的硬规则

1. **帧契约不可随手动**：`api = 2`，16 B 头（大端，见 CONTRACT §1）+ 2bpp 载荷（色码 `0=黑 1=白 2=黄 3=红`，MSB 优先），180° 缓冲几何（CONTRACT §3）。改它要升 `MOINK_API_VERSION`、改 `tools/check_frame.py` 与 `docs/CONTRACT.md`。
2. **冻结算法**：`page/src/11-algo.js`（量化 / 抖动）与 `tools/check_algo.py` 基线对齐，除非用户明确要求解锁。
3. **页面改动的唯一正确流水线**：改 `page/src/**` → `python page/build.py` → `python tools/make_index_header.py` → 编译。不要直接改 `page/index.html`、`index.dev.html`、`src/index_html.h`、`src/font_bitmap.c`。
4. **看板/固件文字新增后**必须 `python tools/gen_font.py` + `python tools/check_glyphs.py`（缺字只显示空白、不报错）。
5. **httpd 是单任务 select 循环**：任何超过 ~1 秒的操作必须 `202 + 后台任务 + 页面轮询状态`；禁止在 handler 里同步刷屏、扫码、清残影、拉远程或阻塞等待网络。
6. **电源/自锁安全**：六类硬件由 `src/board_variant.h` + `MOINK_HW` 编译期固定（fly / fpc_old / fpc_new / fpc_dec / board_old / board_new）；不要改回「上电无条件拉高自锁」；**有自锁变体**不要用 `esp_restart()`（用 `power_restart()`）；无自锁变体（fly / board_new）不能出现「关机」动作，只深睡；`fpc_old` 冷启动只认按键 + 电池供电禁休眠 + 200 ms 轮询；`fpc_new`/`fpc_dec`/`board_old` 冷启动直接自锁；**`fpc_dec` 的 GPIO1/GPIO2 互换（唤醒 GPIO2、自锁 GPIO1）**。改这些前先读 CONTRACT §5/§7 与 `src/power.c` 注释。
7. **升级不重置设置**：`settings_reset_for_upgrade()` 只清废弃键；分区表（`partitions.csv`）与 `sdkconfig` 不要随手改（分区表变更只能整包线刷）。
8. **WiFi / 内存预算**：`sdkconfig.moink` 与 `sdkconfig.defaults` 实际值（8/16/16 + BA 6、TCP 4320、IPv6 off、证书 bundle off）不要随意放大；大缓冲不要放栈上（httpd 栈 8 KB）。
9. **刷机 / 发布 / 推送是外部动作**：没有明确指令不要刷机、不要 git push、不要上传 Release。本地 commit 可以在被要求时做。
10. **不读串口**：打开串口会通过 DTR/RTS 复位设备或进下载模式，除非用户明确在场同意；诊断走 HTTP（`/api/info`、`/api/net`、`/api/weather`、`/api/screen`）。
11. **刷机前必须确认硬件版本**：用 `flash_on_pc.py --hw ...` / 菜单选对六类之一；老整合板按提示让用户「按住按键不放」直到写入开始；新整合板 / 飞线版无自锁不需要按住。
12. **改动要有备份与回退**：动源码前复制到 `backups/<日期>_<主题>/`；不要在仓库里留临时文件（用完清掉或放已被忽略的目录）。

## 4. 标准工作循环

```bash
# 改之前
git status --short                    # 工作区可能已有别人（人类）的未提交改动，先看清，别覆盖

# 改之后——每次必跑（按改动面选）
node tools/smoke_page.js              # 页面 / 契约断言（改页面必跑；改固件文案也可能影响它）
python tools/check_glyphs.py          # 改了固件里的中文字符串时必跑
python page/build.py                  # 改了 page/src 时
python tools/make_index_header.py     # 改了 page/src 或 version.h 时
python tools/check_frame.py           # 改了帧相关时
python tools/preview_templates.py     # 改了看板排版时（需 Pillow，生成 docs/images/preview-*.png）
python tools/shot_page.py <state>     # 改了页面样式/布局时，打开 page/_v_<state>.png 目检

# 编译（只有用户说「编译」或任务明确需要固件产物时才做）
CODEBUDDY_SAFE_DELETE_ENABLED=0 PYTHONUTF8=1 python -m platformio run        # 全部 6 个硬件变体（单编：-e moink_board_new）
# 判成功：日志出现 RAM: / Flash: 两行且无 error；失败时读 build 日志，不猜
```

> Windows + WorkBuddy 托管环境必须带 `CODEBUDDY_SAFE_DELETE_ENABLED=0 PYTHONUTF8=1`（否则 PIO 被 shim 拦截 `os.remove` 卡死 / 失败）。Linux / macOS 不需要前者，加 `PYTHONUTF8=1` 无害。

工具限制：`tools/check_algo.py` 依赖与 `moink/` 同级的旧仓库 `eink-frame/`，不存在时无法运行（不是你的代码坏了）；`shot_page.py` / `shot_note.py` / `shot_tpl.py` 依赖本机 Edge/Chrome。

## 5. 「用户要让做 X」→ 改哪里

| 需求 | 改动点 | 验证 |
|---|---|---|
| 改网页文案 / 布局 / 交互 | `page/src/02-body.html`、`01-style.css`、对应 `*.js` | `smoke_page.js`（同步改字符串断言）→ `build.py` → `shot_page.py` → `make_index_header.py` → 编译 |
| 新看板模板 / 改看板排版 | `src/ui.h` + `src/ui.c`、`manual_canvas.c`、`page/src/02-body.html` 卡片、`tools/preview_templates.py`、`smoke_page.js` | `preview_templates.py`、`check_glyphs.py`、`smoke_page.js`、编译 |
| 固件加文案 | `src/*.c` 字符串 → `gen_font.py` | `check_glyphs.py`、编译 |
| 新 HTTP 接口 | `src/main.c` `routes[]` + handler；`src/ota_web.c` 若属 OTA；页面 `api()` 调用 | `smoke_page.js`、`CONTRACT.md`、编译；真机 `curl /api/xxx` |
| 新设置项 | `settings.h/.c`（结构 / 默认 / 读写）、`main.c` 两处 handler、`page/src/60-device.js` | `smoke_page.js`、`CONTRACT.md`、编译、真机 |
| 看板节奏 / 电源联动 | `src/screen.c`、`src/main.c`（settings 互斥）、`page/src/45-screen.js` | `smoke_page.js`、CONTRACT §9、真机 |
| 天气源 | `src/netdata.c`（降级链 + 解析）、`weather_client.h` | `/api/weather` 的 `src/err/eno/note`、CONTRACT §8.5 |
| 联网 / 门户 | `src/netif_ap.c`、`src/captive.c` | `CONTRACT.md §8.3`、真机 `curl /api/net` |
| 版本号 / 发布 | `src/version.h` → `build.py` → `make_index_header.py` → 编译全部 env → `package_bins.py <tag>` →（用户确认）打 zip / 上传 | 编译日志、`/api/info`、各变体 `/api/settings` 的 `hw` |
| 硬件版本 / 引脚 / 电源 | `src/board_variant.h`（引脚 / 自锁 / LED 宏）、`platformio.ini`（env ↔ `-DMOINK_HW`）、`src/power.c`、`src/status_led.c`（系统 LED / 飞线版 GPIO8 按键反馈灯）、`src/settings.c`（固定引脚表）、`page/src/60-device.js`（只读显示 / 无自锁隐藏关机）、`tools/package_bins.py` + 刷机脚本 | `smoke_page.js`、逐个 env 编译、`/api/info` 的 `hw` / `has_lock`、OTA 跨版本拒绝 |

## 6. 常见故障定位（先看这里再动手）

- **编译过、刷完页面没变**：`make_index_header.py` 没跑，或改的是 `index.html` 本身没重新生成。重走页面流水线。
- **冒烟 `smoke_page.js` 失败**：读最后几条 FAIL 行；通常是页面源码与断言期望不一致（例如某个 DOM id/文案被删但没有同步），改页面或同步改断言——**不要删断言来"通过"**，除非需求就是取消该行为。
- **真机某接口 500/404**：看 handler 是否早返回；httpd 没有的路径会落到 captive 兜底（`/*`）而不是 404 JSON。
- **上传失败 / busy**：帧锁被刷屏占用（`503 + Retry-After: 5`）；满 8 张 `507`；被占时先等 `disp` 变 false。
- **页面打开空白**：多为堆 / gzip / 页面过大；先看 `/api/info` 的 `heap`，确认 `src/index_html.h` 是 gzip。
- **看板缺字 / 乱位**：先跑 `check_glyphs.py`；再跑 `preview_templates.py` 对照 `docs/images/`。
- **看板不自动刷新**：检查 NVS `autoon/automin/wake_s` 是否自洽、是否被 `wake_show=1` 互斥掉（`screen_init` 有自愈但只在 `autoon=1 && wake_s=0`）。

## 7. 交付给调用方时请说明

1. 改了哪些文件（含页面构建产物 / `index_html.h` 是否重新生成）。
2. 跑了哪些门禁、结果如何（贴关键输出，如 `SMOKE: ALL PASS`、编译 `Flash/RAM` 行）。
3. 哪些**没做**：编译了但没刷机 / 需要真机验证的点 / 未同步的旧注释或历史文档。
4. 回退方式（`backups/` 路径或 git 还原点）。
5. 如果发现工作区里原本就有未提交改动或未跟踪的关键文件（例如 `page/src/45-screen.js`、`flash_kit/` 旧 bin），明确提醒，别默默覆盖或提交。
