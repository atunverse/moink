# 墨印 · MoInk — 架构与源码地图（ARCHITECTURE）

> 对应源码：`R1.5.1`（2026-12-29，`MOINK_API_VERSION = 2`）—— 六类硬件版本编译期固定，见 §5、§10；R1.5.1 含 PR #20 负号位置修正。
> 本文讲「代码现在长什么样、数据怎么流、改哪里」。接口字段与硬性数值以 [CONTRACT.md](CONTRACT.md) 为准；操作步骤见 [入门教程.md](入门教程.md)，改码套路见 [自定义开发指南.md](自定义开发指南.md)。
> 文中如与源码不一致，以源码为准，并请顺手修本文档。

---

## 1. 系统边界

```
┌──────────────────────────── 手机 / 电脑浏览器 ────────────────────────────┐
│ 控制页（单文件 HTML，gzip 内嵌在固件 src/index_html.h 里，由 GET / 发出）  │
│   拍立得 / 便签：选图·裁剪·风格·模板·文字·便签排版 全部在浏览器合成       │
│   看板：只配置模板 / 节奏 / 城市，并把时间 / 天气推给设备                  │
│   设备设置 / 图库 / OTA / 首次引导                                         │
└───────────────────────────────┬───────────────────────────────────────────┘
                                │ HTTP（192.168.4.1，SoftAP）
┌───────────────────────────────▼───────────────────────────────────────────┐
│ ESP32-C3 固件（ESP-IDF 6.1）                                               │
│  httpd 单任务 select 循环（8 KB 栈、32 路由、10 socket）                   │
│   ├─ 收帧 frame.c → scratch 分区（边收边写）→ 显示任务 → epd_drv.c → SPI  │
│   ├─ 轮播 store.c（store 分区 8×128 KB，alive 位图）                       │
│   ├─ 远程图槽 net_fetch.c（HTTP / WebDAV 清单）                            │
│   ├─ 看板 screen.c + ui.c + manual_canvas.c + fb.c + font_bitmap.c        │
│   ├─ 时间 / 天气 netdata.c（SNTP；uapis → itboy → Open-Meteo）             │
│   ├─ 联网 netif_ap.c（SoftAP + 可选 STA ×8 + NAPT）+ captive.c（DNS 门户）  │
│   ├─ 设置 settings.c（NVS "moink"）/ 电源 power.c（自锁 / ADC / 深睡）      │
│   └─ 升级 ota_web.c（/api/upload 写另一 OTA 槽，45 s 确认否则回滚）        │
└───────────────────────────────┬───────────────────────────────────────────┘
                                │ SPI 4 MHz（写模式）+ 若干 GPIO
┌───────────────────────────────▼───────────────────────────────────────────┐
│ 768×552 四色墨水屏（黑 / 白 / 黄 / 红，2bpp）；A0 / A1 两种驱动批次         │
│ 整帧刷新约 10~40 秒；刷新结束后面板深睡，画面断电保持                      │
└───────────────────────────────────────────────────────────────────────────┘
```

两个容易误解的点：

- **画面来源有两套**：拍立得 / 便签的像素由浏览器 `page/src/11-algo.js`、`12-render.js`、`36-note.js` 等合成后上传；看板六套模板的像素由固件自己画（`ui.c` + `manual_canvas.c` + `font_bitmap.c`）。两者最终都遵守同一份 2bpp + 180° 几何契约。
- **控制页不是独立文件**：R1.4.0 起没有 web 分区、没有页面热更。`page/index.html` 经 `tools/make_index_header.py` 压成 gzip 数组写进 `src/index_html.h`，跟着固件编译。

---

## 2. 启动顺序（`src/main.c` → `app_main`）

1. `power_lock_gpio_init()`：有自锁变体把自锁脚先置低（安全态）；新整合板在这里初始化 GPIO2 系统 LED（开机闪 2 下）。
2. `frame_prealloc()`：拿 `scratch` 分区句柄（必须在内存碎片化之前）。
3. `nvs_flash_init()` → `settings_init()` → `netdata_init()` → `screen_init()`。
4. `power_lock_boot()`：仅 `MOINK_HAS_SELF_LOCK` 编译（FPC 老排线冷启动只认按键；FPC 新排线 / FPC 12月改版 / 老整合板冷启动直接拉高自锁）；飞线 / 新整合板无自锁，直接返回 false。
5. 读唤醒来源（`power_wakeup_causes()`）→ `s_wake_src`（`button` / `timer` / `power_on` / `other`）；按键唤醒时 `power_keep_auto_schedule()` 保留原刷新档期。
6. 建 UI 队列 `s_ui_q`、启动 `button_task`（3 KB 栈，优先级 6）。
7. `store_init()` 探测 `store` 分区与元数据。
8. `epd_init()` → `epd_set_panel()` → `epd_set_vrot()`。
9. `frame_init()` → `netif_ap_init()` → `netif_sta_start()` → `captive_dns_start()`。
10. `start_server()`（httpd）+ `ota_web_register()`（`/api/upload`）+ captive 兜底路由。
11. 建 `wx` 任务（条件：非按键唤醒、看板节奏关、联网开且有已存 WiFi；参数 20000 表示先等 STA 建链最多 20 s 再取一次天气）。
12. 建 `frame_task`、`idle_monitor_task`、`display_task`。
13. 若定时唤醒且开「唤醒后切图」且没开看板节奏 → 投递 `UI_EV_CAROUSEL_NEXT`。
14. 若 `s_wake_src != button` 且看板节奏开 → `screen_boot()`（后台重绘）。按键唤醒不重绘，保留上一帧。
15. `ota_web_confirm()`：新固件启动 45 秒后取消 OTA 回滚。

> 硬件版本：`MOINK_HW`（1..5）由 PlatformIO env 的 build_flags 传入 `src/board_variant.h`，启动日志 `[hw] MOINK_HW_VARIANT:<id>` 同时把 OTA 校验标记压进镜像。

---

## 3. 任务与并发

| 任务 | 栈 | 优先级 | 文件 | 职责 |
|---|---|---|---|---|
| `httpd` | 8192 | 5 | `main.c` + 各 handler | 所有 HTTP 请求（**单任务 select 循环**：handler 阻塞 = 整站卡住） |
| `button` | 3072 | 6 | `main.c` | 20 ms 采样 / 3 次消抖；单击唤醒、双击切图、长按 20 s 恢复出厂；只投 UI 队列 |
| `display` | 6144 | 4 | `main.c` | 消费 `ui_msg_t`：轮播切图、显示指定槽、定时唤醒切图 |
| `frame` | 4096 | 5 | `main.c` | 等 `s_frame_ready` → `frame_display_now()` 整屏刷新 |
| `idle_mon` | 3072 | 4 | `main.c` | 每秒查 `power_should_sleep()` → 关机或深睡 |
| `sta_conn` | 3584 | 4 | `netif_ap.c` | 依次连接已存 WiFi（单个 12 s 超时，全失败退避 15 s；两轮全失败 stop/start WiFi） |
| `captive_dns` | 3072 | 5 | `captive.c` | UDP 53：门户窗口内劫持探测域名，其余转发上游；60 s 后全放行 |
| `wx`（临时） | 8192 | 4 | `main.c` `wx_task()` | 取天气：页面点击传 0（立刻取）；开机传 20000（等 STA 建链、必要时对时） |
| `screen`（临时） | 8192 | 4 | `screen.c` | 看板渲染：等 WiFi / 对时 / 取天气 → `ui_emit_frame()` → 整帧刷新 |
| `ghostclr`（临时） | 4096 | 4 | `main.c` | 后台清残影（`/api/clear` 202 后执行） |
| `net_sync`（临时） | 6144 | 4 | `net_fetch.c` | 远程图槽同步 |
| `ptest`（临时） | 4096 | 4 | `main.c` | `/api/ptest` 调试：局部快刷自检（仅 A1） |
| `ota_confirm`（临时） | 2048 | 5 | `ota_web.c` | 45 s 后 `esp_ota_mark_app_valid_cancel_rollback()` |

并发约定：

- **帧缓冲 / 显示**共用一把互斥量 `s_fb_mutex`（`frame.c`）；`power_busy_begin/end` 在刷屏 / 清残影期间阻止空闲休眠。
- **httpd 单任务**：任何超过一两秒的同步工作（整屏刷新、清残影、远程同步、诊断）都改成「202 + 后台任务 + 状态轮询」。`/api/clear` 返回 202 后页面轮询 `/api/info` 的 `clearing`/`disp`；看板刷屏轮询 `/api/screen` 的 `busy`；OTA 直接写 flash 是唯一例外（必须流式收完）。
- **UI 事件队列**：按键任务只 `ui_post()`；`display_task` 串行执行。队列深度 4。

---

## 4. 五条主要数据通路

### 4.1 照片 / 便签：浏览器合成 → 整帧刷屏

```
选图 → 裁剪 / 风格 / 模板 / 文字 / 贴纸 / 日期（page/src）
  → renderTo()/noteRender() 画进 552×768 逻辑画布（四色，无灰阶）
  → packIdx()：180° 旋转 + 2bpp 打包 + 16 B 帧头 + CRC16
  → POST /api/frame[?save=1&noshow=1 | ?save=remote | 无 save]
  → frame_upload_handler()：校验头 → frame_blob_begin()（擦 scratch、取锁）
     → 循环 httpd_req_recv → CRC16 累加 → frame_blob_append()（写 scratch）
     → 可选：收缩略头+缩略载荷（malloc ≤ 20 KB）→ 存槽
     → flush → 解锁 → 若有 save 写 store；若显示则 s_frame_ready → frame_task
  → frame_display_now()：mmap scratch → epd_display_2bpp_wh() → 面板深睡
```

- 帧数据**不驻留 RAM**：scratch 分区（128 KB）是唯一落点，显示时 `esp_partition_mmap()` 后直接交给驱动逐行读。
- `save` 分支：`store_save_frame_from_flash()` 把头 + 载荷从 scratch 拷进 store 槽（整槽擦写一次）；缩略随帧存槽尾。
- 上传中每次收到数据都 `power_activity()`，传输期间不会空闲休眠。
- 失败语义：坏头 / 几何不符 / CRC / 截断 → 400；缓冲被占 → 503 + `Retry-After: 5`；满 8 张 → 507；flash 写失败 → 500。

### 4.2 轮播图库（store）

- 分区 `store` 1,088 KB，槽大小 128 KB × 8（`STORE_SLOT_SZ`），每槽 = 16 B 帧头 + 2bpp 载荷 + 可选缩略。
- 逻辑序号 `slot ∈ [0,count)` 按物理槽升序映射；**物理槽允许空洞**：NVS `alive` 位图（1 字节）是槽位状态的唯一真源；`count = popcount(alive)`。
- 追加策略：新图写最后一个有效槽之后的空位（末尾满了以后才回填最早空洞），满 8 张返回 `STORE_ERR_FULL`（507）。
- 删除：只清 `alive` 对应位 + 修正 `cur`，一次 NVS 提交，不搬数据、不擦 flash。
- 切图：`carousel_next()` / `carousel_show(slot)` 读槽 → mmap → 整屏显示 → 成功才更新 `cur`（失败保留原 `cur`，不会跳过一张）。
- 缩略：`fmt=2` 彩色 JPEG（网页生成，≤ 20 KB）；没有预存时固件 `store_thumb_frame()` 4×4 抽稀现算（`fmt=1`）。

### 4.3 看板（设备端渲染）

```
页面（45-screen.js）→ POST /api/screen tpl=..&auto=..&min=..&city=..
  → screen_configure()：写 NVS 键 tpl / autoon / automin / wxcity
     auto=1 → settings.wake_s = min×60，timeout_action = 休眠，wake_show = 0（互斥）
  → apply=1 或 screen_boot() 或定时唤醒 → screen_apply_async() → screen_task
     等 STA 最多 15 s → netdata_sync_time(8 s) → netdata_weather_fetch(city)
     → ui_emit_frame(tpl)：fb.c 条带（69 行×8 次）逐条画，每次写屏；
        最后 180° + 行镜像写面板
  → power_auto_work_done()：定时唤醒场景下完成即回睡（约 1 s 内）
```

- 模板编号 `UI_TPL_*` 见 `src/ui.h`；六套模板逻辑画布都是 552×768（`ui_template_portrait()` 恒真，固定 `ROTATION_270`；`vrot` 不参与 `emit_strip()` 旋转，只由写屏层 `epd_set_vrot()` 翻转一次），旋转由 `rotation.c` 在绘制时映射。
- 数据依赖：时间（SNTP / 页面 `POST /api/time`）与天气（`weather_data_t`，含明/后日预报 `fc_hi_c10[2]`、`fc_cond[2]`）。没网时用占位文字，仍能出图。
- 排版常量与绘制函数都在 `ui.c`；通用图元（圆角矩形、虚线、圆、天气图标、文字）在 `manual_canvas.c`；字库在 `font_bitmap.c`（`font_bitmap_glyph(cp)` 返回折线轮廓）。

### 4.4 联网：SoftAP + 可选 STA + NAPT + 门户

- `netif_ap_init()`：`WIFI_MODE_APSTA`，AP SSID 默认 `MoInk-XXXX`（取 STA MAC 后两字节），开放或 WPA2（`ap_pass`），`AP_MAX_CONN = 6`，AP 信道 6（仅 STA 未连接时）。
- STA：`sta_task` 按「上次成功优先」轮询已存 8 个网络，连上后 `settings_wifi_mark_ok()` 置顶下次优先；`netif_napt_active()` 只看 STA 是否连上（`napt_on` 仅为兼容保留）；AP 信道跟随 STA 当前信道。
- 门户：`captive.c` 常驻 DNS 任务。客户端连上 AP 起 60 s 窗口内只劫持系统探测域名到 `192.168.4.1`，其余域名转发上游 DNS；窗口外全部放行。HTTP 兜底 `/*` GET → 重定向到控制页；Apple 探测路径返回成功页让系统弹登录页。
- `/api/net` 管 WiFi 列表与联网开关；`/api/scan` 主动扫描附近 AP（阻塞 1~2 s，只能手动触发）。

### 4.5 时间与天气（`netdata.c`）

- 时间：`netdata_sync_time()` 首次调用时初始化 SNTP（`ntp.aliyun.com`），时区 `CST-8`；页面也可 `POST /api/time` 直接写 `settimeofday`。`netdata_time_valid()` 以 `TIME_SANE_UNIX` 判断是否可信。
- 天气：`netdata_weather_fetch(city)` 失败自动降级，顺序固定：
  1. `https://uapis.cn/api/v1/misc/weather?extended=true&forecast=true[&city=]`，TLS 钉 Let's Encrypt 根证书（`src/uapis_ca.h`，仅 PEM 正文）。
  2. `http://t.weather.itboy.net/api/weather/city/<城市码>`（城市名 → 城市码，纯 HTTP）。
  3. `http://api.open-meteo.com/v1/forecast...`（先 `geocoding-api` 查坐标；空城市用 `ip-api.com` 定位）。
- 返回 `weather_data_t`：温度、湿度、天气枚举（映射到 `weather_condition_t`）、摘要、明/后日预报。`/api/weather` 暴露 `src/err/eno/note` 诊断字段。

---

## 5. 电源与按键

- **硬件变体（`src/board_variant.h`）**：`fly` 飞线版（无自锁）、`fpc_old` FPC 老排线（自锁 GPIO2 + 无 CH213K）、`fpc_new` FPC 新排线（自锁 GPIO2 + CH213K）、`fpc_dec` FPC 12月改版（自锁 GPIO1 + CH213K，**GPIO1/2 互换：唤醒 GPIO2 / 自锁 GPIO1**）、`board_old` 老整合板（自锁 GPIO2）、`board_new` 新整合板（无自锁 + GPIO2 系统 LED）。引脚、自锁、LED、排线策略全部编译期固定。
- **冷启动判供电**（仅自锁变体）：自锁脚置低后，`fpc_old` 在 100 ms 窗口内采样固定唤醒脚 GPIO1（+ 之后 20 ms 补锁监听，直到 10 s / 首启 30 s）：按下 → 电池开机（拉高自锁），没按 → 视为 USB 供电（不自锁）。`fpc_new` / `board_old` 冷启动直接拉高自锁。
- **运行期监测**：仅 `fpc_old` 在自锁态每 200 ms 采一次电池 ADC，连续 3 次 > 4500 mV 判 USB 插入并释放自锁；其它变体不建定时器。
- **深睡 / 关机**：空闲达到 `sleep_s`（默认 180 s）→ 有自锁版本 `timeout_action` 为 `off`（默认）则 `power_self_lock_off()` 断电，为 `sleep` 则 `power_enter_deep_sleep()`；无自锁版本只允许 `sleep`，深睡前熄灭系统 LED。`fpc_old` 在电池供电时一律按关机处理（防倒灌）。`wake_s` 到点按 RTC 定时唤醒。
- **重启**：有自锁版本 `power_restart()` 用「锁存电平 + 深睡 + 100 ms 定时唤醒」模拟复位（绝不 `esp_restart()`）；无自锁版本 `power_restart()` 内部走 `esp_restart()`。`power_restart()` 同时写 RTC 魔数 `s_soft_restart_magic`，`app_main` 通过 `power_take_soft_restart()` 取走并强制按 `WAKE_SRC_POWER_ON` 处理（Issue #15）：软重启在任何 `sleep_s` 下都不会被误认为定时唤醒，不套 180 s 窗口、不自动切图 / 立即回睡，`wake_reason` 为 `power_on`；`power_set_auto_wake()` 的 `sleep_s != 0` 条件保留作二重保险。
- **LED（`status_led.c`）**：新整合板系统 LED 在 GPIO2（低电平亮）——开机闪 2 下，`power_activity()` 触发约 6.7 Hz 闪烁，`idle_monitor_task` 每秒 `status_led_tick()`，静默 600 ms 熄灭，深睡 / 重启前强制熄灭；飞线版（SuperMini）`MOINK_HAS_KEY_LED=1` 用 GPIO8 板载蓝灯，只在按键按下 / 唤醒时闪 100 ms（`status_led_key_flash()` / `status_led_key_tick()`），不随活动常亮；新整合板的按键反馈复用 GPIO2 系统 LED；FPC 老/新排线、FPC 12月改版与老整合板无 LED，全部空操作。
- **按键**：20 ms 采样、3 次消抖（60 ms）；单击只唤醒不切图；400 ms 内双击 → 切下一张；长按 20 s → 恢复出厂（`nvs_erase_all()` 后重启）。深睡唤醒的第一击只用于唤醒；启动后 1.5 s 内的首次单击按「双击第二击」处理。

---

---

## 6. 内存与 Flash

五变体实测（PlatformIO 各 env，`src/status_led.c` 仅新整合板有代码）：**Flash 82.x~83.x%**（新整合板 1,193,294 B / 1,441,792 B），**RAM 24.8%（81,148 B / 327,680 B）**；内嵌页面 gzip 后约 76 KB（原始约 267 KB）。

几个关键取舍（改代码前先看，别踩回去）：

- **帧不驻 RAM**：整帧 106 KB 在 scratch；条带看板画布 13,248 B（69 行 × 192 B）；不要恢复成静态 120 KB 缓冲（启动/上传会 OOM）。
- **页面 gzip 内嵌**：裸 HTML 238 KB 一旦直接下发，httpd 并发连接会吃光堆；必须 gzip。
- **WiFi 缓冲**：`sdkconfig.moink` = 静态 RX 8 / 动态 RX 16 / 动态 TX 16 / BA 6，TCP 窗口 4320；IPv6 关闭、Enterprise 关闭、证书 bundle 关闭（uapis 用单张根证书）。改大先测堆。
- **任务栈**：`wx`/`screen` 8 KB（HTTP+TLS），`httpd` 8 KB，`display` 6 KB，`net_sync` 6 KB；新增网络类任务至少 6 KB。
- **日志级别 ERROR**：生产固件 `CONFIG_LOG_DEFAULT_LEVEL_ERROR`，`ESP_LOGI` 被裁掉，诊断请用 `ESP_LOGE` 或 HTTP 接口（`/api/weather` 的 `src/err/eno/note`、`/api/info` 的 `heap`/`disp`/`clearing`）。

---

## 7. 页面架构（`page/src/`）

构建顺序 = 依赖顺序（`page/build.py` 的 `JS_ORDER`）：`01-style.css` + 下列模块 → `index.dev.html`（保留注释）+ `index.html`（去注释、压缩空白，零注释）。所有模块共享同一全局作用域；`10~13` 是纯函数段（`smoke_page.js` 会抽取运行），`20` 起才碰 DOM。

| 模块 | 职责 |
|---|---|
| `01-style.css` | 全部样式（手机 390 宽为主，桌面双栏） |
| `02-body.html` | 页面结构：模式切换、画布、底栏、上滑面板（`data-pane`：compose/color/fx/save/nlayout/ncontent/ntheme/auto）、设备视图、引导层 |
| `10-core.js` | 常量、几何（`EW=552`, `EH=768`）、四色板 `PAL`、`$`、颜色工具 |
| `11-algo.js` | 图像算法【冻结】：`warmMap` / `quantize` / 抖动（`std` / `linear` / `sRGB`） |
| `12-render.js` | 合成：`drawBase`、`renderTo`、文字 / 贴纸绘制、帧打包 `packFull`、`snapIdx`、`packIdx` |
| `13-pack.js` | CRC16、帧头、2bpp 打包 |
| `20-state.js` | `cfg` 状态、默认值、`localStorage`（key `moink.cfg4`，只持久化 `geomW/geomH/m16rot/noteDoc`）、`api()`、错误文案映射 |
| `21-preview.js` | 预览调度（fast / full） |
| `30-crop.js` | 构图取景框（照片固定、框可拖动/缩放/旋转，`ROTATION` 语义与固件一致） |
| `31-pick.js` | 选图、EXIF 方向、粘贴、拍摄日期 |
| `32-style.js` | 风格预设（自然暖调 / 全面暖色 / 纯灰度 / 原色直出）与高级参数滑块、抖动档位 |
| `33-text.js` | 文字 / 贴纸对象（拖拽手柄、字体探测、描边、底色、旋转） |
| `34-tpl.js` | 蒙版模板六种：无 / 细边框 / 拍立得 / 拼图 / 票据 / 胶片（纯代码画） |
| `35-date.js` | 日期对象（点阵 / 数码管 / 普通三种绘制） |
| `36-note.js` / `37-note-ui.js` | 便签文档模型、6 版式（待办/备忘/康奈尔/看板/海报/暗色）、6 主题、面板接线 |
| `40-upload.js` | 上传调度：`/api/frame`（刷新 / 存图库 / 存远程）、503 倒计时、`/api/info` 轮询刷屏收尾 |
| `41-gallery.js` | 设备图库：列表 / 缩略图 / 大图 / 删除 / 清空 / 显示到屏幕 |
| `45-screen.js` | 看板配置面板与状态（`/api/screen`、`/api/time`、`/api/weather`、`/api/net`） |
| `50-ui.js` | 视图切换（创作/设备）、模式切换 `setMode`、底栏、面板开合、导出、连接心跳（`OPTIONS /`） |
| `60-device.js` | 设备信息（只读硬件版本）、电源管理（无自锁隐藏关机）、热点、联网（`/api/net`、`/api/scan`）、远程图槽、屏幕、错误提示 |
| `61-ota.js` | `/api/upload` 升级与进度 |
| `69-onboard.js` | 首次引导两步（屏型 → WiFi，可跳过；读 `/api/settings` 的 `setup_done`；GPIO 已由固件固定） |
| `70-boot.js` | 启动顺序：载配置 → 应用模式 → 回填控件 → 拉设备状态 → 引导检查 |

模式与面板：

- `MODE`：0 拍立得、1 便签、2 看板。底栏按钮按模式显隐（`data-mode`）。
- 拍立得面板：构图（`compose`）/ 调色（`color`）/ 特效（`fx`，含模板与文字/贴纸/日期）/ 保存（`save`，图库+四个输出动作）。
- 便签面板：版式（`nlayout`）/ 内容（`ncontent`）/ 配色（`ntheme`）/ 保存。
- 看板面板：`auto`（联网 / 模板 / 节奏 / 操作四块；模板卡片 `data-tpl=1..6`；节奏「间隔」选 0 = 不自动换页，选时间 = 开；「保存设置」在节奏块内）。
- 页面文案与 `index.dev.html` / `index.html` 两份产物都由 `build.py` 生成；改 `page/src/` 后必须重跑，否则固件里还是旧页面。

---

## 8. 存储布局（摘要，完整见 CONTRACT §9–§10）

- 分区（4 MB，`partitions.csv`）：`nvs 0x9000/16 KB`、`otadata 0xD000/8 KB`、`phy 0xF000/4 KB`、`ota_0 0x10000/1408 KB`、`ota_1 0x170000/1408 KB`、`scratch 0x2D0000/128 KB`、`store 0x2F0000/1088 KB`。**无 web 分区**。
- NVS 命名空间 `moink`：`panel/vrot/wifi_pwr/to_act/wake_show/sleep_s/wake_s/ap_ssid/ap_pass/wn/wlist/wifi_last/net_on/napt_on/setup/r_mode/r_url/r_user/r_pass/r_slot/r_crc/def2`；看板另用 `tpl/autoon/automin/wxcity`。旧 GPIO 键（`gpio_preset/p_*/line_v`）已废弃，升级时清理。
- NVS 命名空间 `store`：`alive/cnt/cur`。
- 恢复出厂 = `nvs_erase_all()` + 重启（WiFi、图库元数据、引导标记一并清除；store 槽数据留待下次覆盖）。

---

## 9. 工具与验证

| 命令 | 作用 | 何时必须跑 |
|---|---|---|
| `python page/build.py` | 合并 `page/src/` → 两份 HTML；校验 id 引用/重复、成品零注释 | 改页面 |
| `python tools/make_index_header.py` | `index.html` → `src/index_html.h`（gzip）；断言页面 meta 版本 == `version.h` | 改页面后、编译前 |
| `node tools/smoke_page.js` | 页面结构与契约断言（纯函数、帧头、打包、页面关键 DOM/文案、固件文本交叉检查） | 改页面 / 改接口 / 改文档断言 |
| `python tools/check_frame.py` | 帧格式黄金测试（CRC16、帧头、180° 打包） | 改帧契约 |
| `python tools/check_algo.py` | 图像算法与旧基线逐字比对（需层级存在 `eink-frame/`） | 改 `11-algo.js`（原则上不改） |
| `python tools/check_glyphs.py` | 源码中出现的非 ASCII 字符是否都在 `font_bitmap.c` | 改固件文案 / 重生成字库 |
| `python tools/gen_font.py [--font path]` | 生成 `src/font_bitmap.c`（思源黑体 Medium 轮廓） | 加字 / 换字体 |
| `python tools/preview_templates.py` | 主机重放六套看板模板 → `docs/images/preview-*.png`（目检） | 改看板排版 |
| `python tools/shot_page.py [state]` | 无头浏览器截页面状态图（390×844） | 改页面样式/布局 |
| `python tools/package_bins.py <tag>` | 为 6 个变体各生成 `moink_<tag>_<hw>_merged/app.bin`，并同步 `flash_kit/`（只留本版 12 个 bin） | 发布/刷机前 |
| `python tools/flash_moink.py` | 命令行刷机（`--hw fly\|fpc_old\|fpc_new\|board_old\|board_new` 选硬件版本；`--mode 1` 整包 / `2` 保留设置 / `--list`） | 刷机 |
| `python -m platformio run [-e <env>]` | 编译全部 / 单个硬件变体（Windows 沙箱下加 `CODEBUDDY_SAFE_DELETE_ENABLED=0 PYTHONUTF8=1`） | — |

---

## 10. 2026-12-25 审计发现（技术债 / 与旧文档不符处）

**仓库交付状态（2026-12-25 已随提交 `4c80465` / `61304b5` 与 R1.4.4 发布处理）**

1. ✅ `page/src/45-screen.js` 已入库，干净克隆可正常 `page/build.py`。
2. ✅ `flash_kit/` 只跟踪当前版本的两个 bin，旧版本 bin 已移除。
3. ✅ R1.4.3-2 源码与文档重写、PR #14/#16 合并、R1.4.4 发布均已提交并推送；根目录日志、zip、备份仍保持忽略。
4. `docs/问题跟踪.md`、`docs/ref/`、`backups/`、`releases/` 被忽略，不在 GitHub 上；README 旧的链接指向 `docs/问题跟踪.md` 会 404（已移除）。
5. 根目录旧压缩包 `MoInk-FlashKit-R1.4.3*.zip` 仅作本地历史，release 只引用当前版本三件套。

**源码层面（未改动，记录在此）**

6. `src/pomo.c` / `src/pomo_font.c` / `tools/gen_pomo_font.py` / `tools/test_pomo.py`：番茄钟实验（依赖已删除的局刷链路），**未列入 `src/CMakeLists.txt`，不参与编译**；文件仍在树里，后续可整体删除。
7. 多处源码注释已过期（不影响行为，但会误导读者）：
   - `src/frame.h` 头注释仍描述 `hdr[2]=2` 的 800×600 对照档（R1.2.2 已删）；`frame.c` 上传里仍接受 `FRAME_FMT_VERSION_NATIVE` 常量并调用 `epd_frame_geom_ok()`（该函数只接受 768×552）。
   - `src/weather_client.h` 注释写「wttr.in」；`src/main.c` 顶部模块说明与 `/api/info` 注释仍提「热更页 / ver != fw」。
   - `src/settings.c`/`settings.h` 仍保留 `napt_on`（已不参与判断）等历史字段说明；`hflip` 已在 `vrot` 改造（R1.4.2-9）中删除。
   - `page/src/45-screen.js` 顶部注释写「时钟」「wttr.in」；`page/src/50-ui.js` 里 `goEl.textContent` 动态改文案已删（R1.4.3-2），注释保留。
   - `tools/preview_templates.py` 注释写「7 张 PNG」，实际 6 张；`tools/check_algo.py` 依赖仓外 `eink-frame/`，在干净克隆里无法运行。
   - `platformio.ini` 顶部注释仍说「保留 web 分区页面热更」（本轮已改为五 env 注释）；`sdkconfig.defaults` 头注释与 `sdkconfig.moink` 的「WiFi 缓冲 12/32/32」描述不一致（实际生效值 8/16/16）。
8. 历史命名冲突说明：2026-12-06 的本地开发批 `R1.4.3-2`（条带渲染）与 2026-12-07 发布的 `R1.4.3-2` 同名不同内容；当前发布为 `R1.4.4`，`CHANGELOG.md` 保留说明。
9. `docs/` 历史设计稿（方案 / 交付说明 / 更新说明 / mock v1–v4 等）已移入 `docs/archive/`，内容与当前实现不一致，仅供追溯；`docs/mock-device-templates-v5.html` 保留为看板设计参考。
