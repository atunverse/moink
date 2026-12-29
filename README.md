# 墨印 · MoInk

把喜欢的瞬间放在身边：一块 **768×552 的四色墨水屏** + **ESP32-C3**。手机连上设备热点，在网页里选图、裁剪、排版，一键推到屏上；断电画面保持，静态几乎不耗电。设备也能不靠手机自己画日历 / 天气看板，或按 8 槽图库轮播。

- 当前版本：**R1.5.1**（2026-12-29，GitHub Release tag `R1.5.1`）—— 六类硬件版本改为编译期固定，刷机脚本先选硬件版本；另含天气模板温度负号位置修正（PR #20，见 `docs/CHANGELOG.md`）
- 固件产物命名：`moink_<版本>_<硬件>_app.bin` / `_merged.bin`（硬件：`fly` / `fpc_old` / `fpc_new` / `board_old` / `board_new`）
- 帧契约：`api = 2`（768×552、2bpp 单帧）
- 分区表：自 R1.4.0 起为 4 MB 布局（`partitions.csv`），未再变化

---

## 功能

### 三种模式（网页里切换）

| 模式 | 编号 | 谁出图 | 内容 |
|---|---|---|---|
| **拍立得** | 0 | 浏览器 | 照片 + 取景裁剪 + 四色风格 / 抖动 + 六种蒙版模板 + 文字 / 贴纸 / 日期对象 |
| **便签** | 1 | 浏览器 | 结构化文本（一行一块）+ 6 种版式 + 6 套四色主题，全在小画布上排版 |
| **看板** | 2 | **固件自绘** | 6 套模板：日历 A 台历 / B 月历 / C 极简，天气 A 海报 / B 数据卡 / C 三日；可设定时刷新节奏 |

浏览器把最终画面合成为 2bpp 帧（105,984 B）经 HTTP 上传；看板模式不传图，改由固件用内置矢量字库和设备时间 / 天气直接渲染。

### 设备与联网

- **SoftAP**：默认热点 `MoInk-XXXX`（开放，可在设置里改密），DNS / 探测劫持让手机连上即弹创作页；首次开机有两步引导（屏型 → WiFi 可跳过；硬件版本由固件固定）。
- **可选联网**：记住最多 8 个上游 WiFi，AP+STA 同时工作；STA 拿到 IP 后自动开 NAPT，连本机热点的手机可经设备上网（门户页仍会弹一次，60 秒窗口）。
- **图片**：8 槽轮播（store 分区，128 KB/槽），支持网页图库管理、双击按键切图、缩略图（彩色 JPEG 随帧预存，老图回退固件现算）。
- **远程图槽（实验）**：定时 / 双击时改从 HTTP 目录 / WebDAV 拉 `.bin` 直接刷屏（`r_mode` 0/1/2），只支持 `http://`，未做充分实测。
- **天气与时间**：SNTP（`ntp.aliyun.com`）；天气主源 `uapis.cn`（HTTPS，钉 ISRG 根证书）→ 回落 `t.weather.itboy.net`（HTTP）→ `Open-Meteo`（HTTP）。提供今明后三日预报、湿度、穿衣建议与带伞/防滑提示。
- **电源**：按硬件版本（见下）——有自锁的版本用 GPIO2 自锁维持供电，可「关机」；无自锁的飞线版 / 新整合板只支持深睡（插电即开机）。电池 1M:1M 分压测电压；空闲 180 秒默认按版本动作（有自锁关机 / 无自锁深睡），可改深睡 + 定时唤醒；按键单击唤醒、双击切图、长按 20 秒恢复出厂。
- **升级**：网页上传 `.bin` 走 `POST /api/upload`，写另一 OTA 槽，45 秒确认否则回滚。**控制页随固件一起更新**，没有单独页面热更。
- **供电安全**：FPC 老排线冷启动只认按键判断供电来源，USB 供电不自锁、不向电池倒灌；有自锁版本保留自锁（FPC 老 / 新排线、FPC 12月改版、老整合板），无自锁版本（飞线版、新整合板）不碰自锁脚。详见 [docs/CONTRACT.md §5/§7](docs/CONTRACT.md)。

---

## 硬件

| 部件 | 规格 |
|---|---|
| 主控 | ESP32-C3（SuperMini / 飞线板 / 排线板 / 整合板），RISC-V 单核 160 MHz，无 PSRAM，4 MB Flash |
| 屏幕 | 768×552 四色墨水屏（黑 / 白 / 黄 / 红，2bpp），华为拆机屏（JDY79668 / JD79665 类）；**A0 / A1 两种驱动批次**，页面「屏幕型号」里选 |
| 唤醒 / 复用按键 | 接 GND，低电平有效；内部上拉 +（新整合板）外部 10K 上拉到 3.3V、深睡 GPIO 唤醒 |
| 电池检测 | ADC 1M:1M 分压（×2.0），ADC 端建议并 100 nF 到地 |
| 供电自锁 | 仅自锁变体：GPIO2 → MOS 栅极（高 = 导通）；**FPC 12月改版自锁在 GPIO1**；飞线与新整合板**无自锁**（插电即开机） |
| 系统 LED | 仅新整合板（2026-12-24 版）：3.3V→5.1k→LED→GPIO2，低电平点亮；开机闪 2 下、活动闪烁、按键按下反馈、空闲 / 深睡熄灭 |
| 按键反馈灯 | 仅飞线版（SuperMini）：板载蓝灯 GPIO8，低电平亮，按键按下 / 唤醒闪 100 ms；新整合板复用系统 LED；FPC / 老整合板无 LED |

### 六类硬件版本（编译期固定，刷机时选择；页面不再提供 GPIO 设置）

| 固件 env | 镜像 id | 名称 | 自锁脚 | 说明 |
|---|---|---|---|---|
| `moink_fly` | `fly` | 飞线版 | 无 | 原「默认」接法；无自锁，只有深睡 |
| `moink_fpc_old` | `fpc_old` | FPC 老排线 | GPIO2 | 无 CH213K；电池供电禁休眠（按关机）+ 200 ms USB 轮询防倒灌；唤醒 GPIO1 |
| `moink_fpc_new` | `fpc_new` | FPC 新排线 | GPIO2 | 带 CH213K 反向阻断；不轮询，允许深睡；唤醒 GPIO1 |
| `moink_fpc_dec` | `fpc_dec` | **FPC 12月改版** | **GPIO1** | 2026-12 改版（立创 `project_vsdyxtvl`）：带 CH213K；**GPIO1 / GPIO2 互换 → 唤醒 GPIO2、自锁 GPIO1**；其余同 FPC 新排线 |
| `moink_board_old` | `board_old` | 老整合板 | GPIO2 | 2026-12-24 之前的整合板；自锁 + 唤醒 GPIO1 |
| `moink_board_new` | `board_new` | 新整合板 | 无 | **2026-12-24 更新**：去掉自锁（插电即开机）；GPIO1 唤醒（外部 10K 上拉）；GPIO2 改系统 LED |

六类引脚表（固件编译期写死，不再有运行时接法 / 自定义引脚）：

| 信号 | 飞线版 | FPC 老 / 新排线 | **FPC 12月改版** | 整合板（老 / 新） | 约束 |
|---|---|---|---|---|---|
| SCK | GPIO4 | GPIO7 | GPIO7 | GPIO4 | 0..10 |
| MOSI（DIN） | GPIO6 | GPIO10 | GPIO10 | GPIO3 | 0..10 |
| CS | GPIO7 | GPIO6 | GPIO6 | GPIO5 | 0..10 |
| DC | GPIO1 | GPIO5 | GPIO5 | GPIO6 | 0..10 |
| RST | GPIO3 | GPIO4 | GPIO4 | GPIO7 | 0..10 |
| BUSY | GPIO10 | GPIO3 | GPIO3 | GPIO10 | 0..10 |
| 唤醒键 | GPIO5 | GPIO1 | **GPIO2** | GPIO1 | 仅 GPIO0..5（RTC 域） |
| 电池 ADC | GPIO0 | GPIO0 | GPIO0 | GPIO0 | 仅 GPIO0..4（ADC1） |
| 自锁 / LED | — | 自锁 GPIO2 | **自锁 GPIO1** | 老：自锁 GPIO2；新：LED GPIO2 | 仅对应硬件 |

- 选择方式：刷机脚本先问硬件版本（或 `--hw`），只写对应镜像；OTA 上传会用镜像内的硬件标记校验，不匹配拒绝（`wrong hardware variant`）。
- 无自锁版本（飞线、新整合板）：没有「关机」选项，旧 NVS 的关机动作自动按深睡处理；`power_restart()` 直接走 `esp_restart()`（不会切断供电）。

---

## 快速开始

**只想刷现成固件**：到 GitHub Releases 下载 `MoInk-FlashKit-R1.5.1.zip`（内含 6 套镜像），解压后双击 `MoInk一键刷机.bat`，先选硬件版本（飞线 / FPC 老 / FPC 新 / **FPC 12月改版** / 老整合板 / 新整合板）再选刷写方式。设备深睡时热点会消失，按一下按键；老整合板按脚本提示按住按键，新整合板 / 飞线版不需要。

**自己编译**（Python 3.9+、PlatformIO、ESP-IDF 6.1 框架）：

```bash
# 1) 编译全部 6 个硬件变体（也可只编一个 -e moink_board_new 等）
python -m platformio run
# 2) 打包每版的 merged / app 并同步 flash_kit/
python tools/package_bins.py <版本>
# 3) 刷机（走 C3 USB-Serial/JTAG；不要用浏览器 WebSerial）
python tools/flash_moink.py --hw <fly|fpc_old|fpc_new|fpc_dec|board_old|board_new> --mode 2
```

**改了网页**（`page/src/`）必须按顺序重走流水线，否则固件里还是旧页面：

```bash
python page/build.py               # page/src → index.dev.html（带注释）+ index.html（零注释成品）
python tools/make_index_header.py  # index.html → src/index_html.h（gzip 内嵌）
python -m platformio run           # 再编译全部硬件变体（或 -e moink_board_new）
```

**改了看板字库文案**（`src/*.c` 里的新汉字）：

```bash
python tools/gen_font.py           # 重新生成 src/font_bitmap.c
python tools/check_glyphs.py       # 缺字门禁
```

门禁（改页面必跑 `smoke_page.js`；改帧格式加 `check_frame.py`；改图像算法加 `check_algo.py`，需同级的 `eink-frame/` 旧仓库）。

---

## 仓库结构

```
moink/
├── src/                         固件（ESP-IDF 6.1，约 1.1 万行）
│   ├── main.c                   装配、HTTP 路由、任务、看板/轮播/联网接口
│   ├── epd_drv.c / .h           墨水屏驱动（A0 / A1、整帧、调试用局刷自检）
│   ├── fb.c                     条带帧缓冲（69 行 = 13 KB）+ 设备端整页渲染
│   ├── rotation.c / .h          逻辑画布 ↔ 768×552 物理帧坐标变换
│   ├── manual_canvas.c / .h     设备端 2bpp 四色画布（文字 / 图形 / 天气图标）
│   ├── ui.c / ui.h              看板六套模板与绘制
│   ├── font_bitmap.c / .h       统一矢量字库（435 字形，tools/gen_font.py 生成）
│   ├── screen.c / .h            看板配置（NVS）与定时刷新任务
│   ├── netdata.c / .h           时间（SNTP）与天气三源
│   ├── frame.c / .h             帧接收/校验、scratch 流式落盘、显示任务接口
│   ├── store.c / .h             8 槽轮播存储（alive 位图、缩略图、删除）
│   ├── net_fetch.c / .h         远程图槽（HTTP / WebDAV 清单）
│   ├── netif_ap.c / .h          SoftAP + STA 多网络 / NAPT / 扫描
│   ├── captive.c / .h           门户劫持与 DNS 代答 / 转发
│   ├── board_variant.h          六类硬件版本：编译期固定引脚 / 自锁 / LED 开关
│   ├── status_led.c / .h        新整合板 GPIO2 系统 LED（其它变体空操作）
│   ├── settings.c / .h          NVS 设置（引脚表编译期固定）
│   ├── power.c / .h             供电判定、自锁、电池 ADC、深睡与重启
│   ├── ota_web.c / .h           /api/upload OTA 入口与回滚确认
│   ├── index_html.h             自动生成：内嵌 gzip 控制页
│   ├── version.h                版本号（MOINK_VERSION / MOINK_API_VERSION）
│   ├── pomo.c / pomo_font.c     〔未编入〕番茄钟实验遗留，见架构文档「技术债」
│   └── uapis_ca.h / diag.h / weather_client.h / display_driver.h
├── page/
│   ├── src/                     页面源码模块（01-style.css、02-body.html、10..70-*.js）
│   ├── index.dev.html           构建产物：带注释（门禁 / 截图 / 调试用）
│   ├── index.html               构建产物：零注释成品（固化进固件）
│   ├── build.py                 模块合并 + 校验
│   └── page-R1.0.*.html         历史归档页面（check_algo 参考基线）
├── tools/                       构建 / 门禁 / 截图 / 刷机 / 打包工具
├── flash_kit/                   一键刷机包内容（bat、脚本、说明书、当前 bin）
├── fonts/                       字库源文件说明（OTF 不入库）
├── docs/                        文档（见下一节）
├── partitions.csv               4 MB 分区表
├── platformio.ini / CMakeLists.txt
└── sdkconfig.defaults / sdkconfig.moink
```

---

## 文档

| 文档 | 内容 |
|---|---|
| [docs/入门教程.md](docs/入门教程.md) | 从接线、装环境到刷机、上传第一张图的完整步骤，含常见问题 |
| [docs/ARCHITECTURE.md](docs/ARCHITECTURE.md) | 源码地图、启动顺序、任务模型、各数据通路、内存预算、页面模块、审计发现 |
| [docs/CONTRACT.md](docs/CONTRACT.md) | 权威契约：帧格式、色码、几何与旋转、面板、引脚、电源、看板渲染、HTTP API、NVS、分区、版本规则 |
| [docs/自定义开发指南.md](docs/自定义开发指南.md) | 改页面 / 加模板 / 加接口 / 加设置 / 换字库 / 改天气源的成体系做法与验证命令 |
| [docs/AGENT-GUIDE.md](docs/AGENT-GUIDE.md) | 给自动化编码 Agent 的精简操作手册（必读约束、流水线、门禁、禁区） |
| [docs/操作说明书.md](docs/操作说明书.md) | 面向最终用户：三种模式、图库、设置逐项、升级、电池安全 |
| [docs/CHANGELOG.md](docs/CHANGELOG.md) | 版本变更记录（含历史批次） |
| [docs/archive/](docs/archive/README.md) | 历史设计与交付文档（仅存档，**不代表当前实现**） |
| [docs/mock-device-templates-v5.html](docs/mock-device-templates-v5.html) | 看板六套模板的设计稿（改模板前对照） |

---

## 改代码前必须知道

1. **帧契约不能随手改**：`api = 2`，768×552 2bpp，色码 `0=黑 1=白 2=黄 3=红`，像素按 180° 契约打包（`packIdx`）；变更需升 `MOINK_API_VERSION` 并改 `tools/check_frame.py`。
2. **谁画图分清楚**：拍立得 / 便签的画面全部在浏览器合成；看板六套模板由固件 `ui.c` + `manual_canvas.c` + `font_bitmap.c` 自绘，仍按同一像素契约落屏。
3. **页面是固件的一部分**：控制页以 gzip 内嵌在 `src/index_html.h`。改 `page/src/` 后必须 `build.py` → `make_index_header.py` → 重编固件；没有页面热更。
4. **图像算法冻结**：`page/src/11-algo.js` 的量化 / 抖动函数由 `tools/check_algo.py` 逐字比对（`std` 档允许注入块），不要顺手重构。
5. **字库是统一的矢量轮廓**：`src/font_bitmap.c` 由 `tools/gen_font.py` 从思源黑体 Medium 生成，汉字 / 数字 / 字母共用一个 em 盒（UPM 1000 / ASC 940 / DSC -232）；新增文案先跑 `tools/check_glyphs.py`。
6. **httpd 是单任务循环**：耗时操作必须「立即 202 + 后台任务 + 轮询」，不要同步写进 handler。
7. **升级不重置设置**：`settings_reset_for_upgrade()` 只清废弃键；分区表变更只能整包线刷。
8. **供电安全**：不要恢复「上电无条件自锁」；有自锁版本不要用 `esp_restart()`（会断电池供电），主动重启统一走 `power_restart()`（无自锁变体内部才走 `esp_restart()`）。不要改 `board_variant.h` 的引脚/自锁开关；新增硬件版本按六类模型加 env 与宏。
9. **仓库里没有** `fonts/*.otf`、`docs/ref/`、`backups/`、`releases/`、构建产物 —— 见 `.gitignore`。

---

## 许可与致谢

本项目以 **GNU General Public License v3.0（GPL-3.0）** 开源，完整条款见 [LICENSE](LICENSE)。Copyright (C) 2026 atunverse / MoInk contributors。

第三方组件、参考项目与许可全文见 [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md) 与 `licenses/`：

- 字库：思源黑体 Source Han Sans CN Medium（SIL OFL 1.1），源文件不入库，生成脚本见 `tools/gen_font.py`；固件仅嵌入所用字形的轮廓子集。
- 驱动：`src/epd_drv.c` 源自社区 InkSight（MIT，`licenses/InkSight-MIT.txt`）；另参考 panyihang/3.98Inch-ESP32C3-EPD 的公开调试思路（未包含其源代码）。
- 提交 PR / 补丁默认表示同意按 GPL-3.0 授权并入本项目；作者保留其贡献的版权。
