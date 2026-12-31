# 墨印 · MoInk — 传输、接口与硬件契约（CONTRACT）

> 本文是**固件 ↔ 控制页 ↔ 外部工具**之间的权威接口定义，也是屏驱动、引脚、电源、存储与设备端渲染的硬约束。
> 版本：`R1.5.1`（固件与控制页共用 `MOINK_VERSION`；GitHub 最新 Release `R1.5.1`），帧契约 `api = 2`。
> 改动任一条目，必须同步更新受影响的代码、门禁（`tools/smoke_page.js` / `tools/check_frame.py` / `tools/check_glyphs.py`）与本文档。字段名、路径、状态码、偏移量都是契约，不要"顺手"改名。

---

## 1. 帧格式（`POST /api/frame`）

整帧上传，**没有局部刷新**。请求体 = 16 字节头（大端）+ 2bpp 载荷 [+ 可选缩略载荷]。

| 偏移 | 长度 | 字段 | 值 / 说明 |
|---|---|---|---|
| 0–1 | 2 | 魔数 | `0xA5 0x5A` |
| 2 | 1 | 格式版本 | 帧头只接受 `1`（768×552 载荷）。`2`（已删除的 800×600 对照档）在几何校验处被拒：`400 unsupported geometry`。**缩略头**里 `1`=2bit 抽稀帧 / `2`=彩色 JPEG，见 §1.2 |
| 3 | 1 | 面板类型 | `0`=A0 / `1`=A1，**仅信息性**；实际面板由设置 `panel` 决定，不随帧切换 |
| 4–5 | 2 | 宽（大端） | `768` |
| 6–7 | 2 | 高（大端） | `552` |
| 8–11 | 4 | 载荷长度（大端） | `105984` |
| 12–13 | 2 | CRC16（大端） | CRC-16/CCITT-FALSE，**只对载荷字节**计算 |
| 14–15 | 2 | 保留 | `0` |

- 载荷：`宽/4 × 高` 字节的 2bpp 位图（§2、§3）。
- CRC 算法：poly `0x1021`，init `0xFFFF`，无反射、无终异或。黄金向量：`"123456789"` → `0x29B1`。
- 校验顺序：请求体大小粗筛 → 收满 16 B 头 → 魔数 → 版本 → 宽/高/载荷长自洽（`w%4==0 && len == w/4*h`）→ `epd_frame_geom_ok(w,h,len)`（当前画像必须 768×552）→ 收载荷并累加 CRC16 → 比对。
- 失败返回 `400`，正文：`bad header` / `bad magic` / `bad version` / `len mismatch` / `unsupported geometry` / `size mismatch` / `body truncated` / `CRC mismatch` / `bad thumb` / `flash write failed` 等；帧缓冲被占返回 **`503 Service Unavailable`** + `Retry-After: 5`，正文 `busy: frame buffer in use, retry in 5s`；写 store 已满返回 **`507 Insufficient Storage`**（`carousel full: delete or clear first`）。
- **收载荷容错**：`httpd_req_recv` 返回 `0`（超时）按"慢传"处理，等 10 ms 重试（帧载荷最多 500 次 ≈ 5 s，缩略最多 100 次 ≈ 1 s）；返回负值才判 `body truncated`。
- 上传期间每收到数据都调用 `power_activity()`，不会因空闲休眠中断。

### 1.1 查询参数

| 参数 | 作用 |
|---|---|
| 无 `save` | **只显示不存**（不占轮播槽） |
| `save=1` | 存一个轮播槽并显示（满 8 张 → 507） |
| `save=1&noshow=1` | 只存不显示（批量入库用） |
| `save=remote` | 不占本地槽、不刷屏；把帧 PUT 到远程目录并维护清单（§8.4） |
| `tlen=<N>` | 缩略载荷字节数（**不含 16 B 缩略头**），仅 `save=1` 时生效，`1..20000` 有效；`>20000` 静默忽略 |

带 `tlen` 且 `save=1` 时，固件**精确校验** `content_len == 16 + 载荷长 + 16 + tlen`，不符 `400 size mismatch`。不带 `save` 的帧不带缩略。

### 1.2 随帧缩略载荷

```
body = 帧头(16 B) + 2bpp 帧载荷(len) + 缩略头(16 B) + 缩略载荷(tlen)
```

缩略头与帧头同构（同魔数、同宽/高/长度位置），`hdr[2]` 语义不同：

| `hdr[2]` | 含义 | 几何校验 | 上限 |
|---|---|---|---|
| `1` | 2bit 抽稀帧（4×4 众数色，位序同 §2/§3） | `w`、`h` 须被 4 整除，`len == w/4*h` | `STORE_THUMB_LEN = 7500` |
| `2` | 彩色 JPEG（当前页面实际使用，约 69×96） | 仅校验长度 | `STORE_THUMB_JPEG_MAX = 20000` |

- 缩略头里的 CRC 字段由页面填 0，固件不校验。
- 缩略载荷随帧写进 store 槽尾（槽余量约 24.5 KB：128 KB − 16 − 105,984 ≈ 25 KB）。无缩略或老图，图库列表由固件 4×4 现算 2bit 缩略兜底。

---

## 2. 2bpp 位图编码与色码

- 每字节 4 像素，MSB 优先：像素 `x` 位于字节内位 `6 - 2*(x % 4)`（即最高两位 = 最左像素）。
- 色码（A0 实测，与部分参考实现相反）：

| 2bit 值 | 颜色 |
|---|---|
| `00` | 黑 |
| `01` | 白 |
| `10` | 黄 |
| `11` | 红 |

- 整屏纯色字节值：黑 `0x00`、白 `0x55`、黄 `0xAA`、红 `0xFF`。

---

## 3. 180° 几何契约（缓冲 ↔ 逻辑图）

帧缓冲区（以及上传载荷）与"眼睛看到的逻辑图"呈 **180° 旋转**关系：

- 缓冲第 `r` 行对应逻辑图第 `y = H-1-r` 行（自下而上存储）；行内像素顺序也相反（逻辑 `(0,0)` 落在最后一行、最后一个字节的低 2 bit）。
- 页面打包函数 `packIdx()` 与固件驱动 `epd_display_2bpp_wh()` 必须严格对应；`tools/check_frame.py` 的色块落点断言即该校验。
- 逻辑画布尺寸：照片 / 便签 / 看板六套模板**全部是 552×768**（宽 552、高 768，对应屏幕顺时针转 90° 后的编辑空间）。`src/rotation.c` 负责逻辑坐标 ↔ 物理帧坐标。

---

## 4. 屏幕：A0 / A1 与刷新

- 两种批次（A0 / A1）物理玻璃与可见区相同：**768×552**，2bpp 四色；帧几何都只接受 768×552（§1）。
- **R1.5.5 起 A1 驱动改用控制器额定 800×600 画布**（32 px 补白在行首、行 200 B、整帧 600 行），只是写屏层内部几何，**上传帧契约不变**：仍然只收 768×552，仍不接受 800×600 上传。推导与实测见 `docs/方案-驱动移植评估与模块化省电路线.md` §8。
- 驱动差异（`src/epd_drv.c`）：

| 项 | A0 | A1 |
|---|---|---|
| 枚举 `panel` | 0 | 1 |
| Y 映射 | 隔行半屏：`j < H/2 ? j*2 : 2*(H-j)-1` | 顺序直写 `y = i`（TRES **800×600**，写入窗 `0..799 × 0..599`，行 200 B ＝ 8 B 补白 + 192 B 可见；补白映射到玻璃外，见方案文档 §8） |
| 行内 | 整行镜像 | 整行镜像 |
| 初始化 | 标准路径（PSR/TRES/PWR_ON） | `0xAA` 解锁 + 级联（`0x65/0x84` 等），BUSY 等待窗口更长 |

- **上下倒装 `vrot` 只在写屏层生效**：NVS 键 `vrot`（0/1），`POST /api/settings` 改后立即 `epd_set_vrot()`，整帧与局部刷统一生效；页面**不再**旋转输出帧。设备端自渲染模板（看板）画图固定按 `ROTATION_270` 布局，**不在 `ui.c` 里再翻一次**（否则与 `epd_set_vrot()` 的 180° 相抵，开关失效）；180° 只由写屏层叠加一次。
- **SPI**：4 MHz（8 MHz 在本板实测画面错乱），整帧刷新约 10~40 秒（页面文案标称"约 30 秒"）；刷新完成后面板进入面板级深睡（`0x07`），画面断电保持。
- **PLL**：固定原厂动态帧率档 `R30H = 0x08`；120 Hz 实验档已删除。
- **帧缓冲内存**：不用整屏静态缓冲。
  - 上传 / 远程帧落 `scratch` 分区，显示时 `esp_partition_mmap()` 映射，零拷贝交给驱动；
  - 看板自绘走 `src/fb.c` 条带缓冲：一次只留 69 行（`FB_STRIP_ROWS=69`，13,248 B），整页重绘 8 条带，每条写完按同一 180° 规则逐行送面板。
- **局部黑白快刷**：业务链路未启用（看板也是整帧）；仅保留调试入口 `GET /api/ptest`（仅 A1，可带 `?f=12..48&rot=0..3`），每次把屏幕正中 320×160 的测试块反相，用于驱动自检。

---

## 5. 引脚与硬件版本（R1.5.0 起编译期固定）

GPIO 不再运行时选择：PlatformIO env 通过 `-DMOINK_HW=1..6` 选定 `src/board_variant.h` 里的一套硬件变体，**一个固件只服务一种接线**；页面没有 GPIO 设置，NVS 也不存引脚。刷机脚本按硬件版本挑镜像；OTA 镜像带 `MOINK_HW_MARKER`，固件校验不匹配回 `400 wrong hardware variant`。

| 固件 env | id | 名称 | 自锁脚 | 引脚 / 特点 |
|---|---|---|---|---|
| `moink_fly` | `fly` | 飞线版 | 无 | 原「默认」接法；无自锁，超时只深睡 |
| `moink_fpc_old` | `fpc_old` | FPC 老排线 | GPIO2 | 无 CH213K；唤醒 GPIO1；冷启动认按键 + 200 ms USB 轮询；电池供电禁休眠 |
| `moink_fpc_new` | `fpc_new` | FPC 新排线 | GPIO2 | 含 CH213K 反向阻断；唤醒 GPIO1；不轮询，允许深睡 |
| `moink_fpc_dec` | `fpc_dec` | **FPC 12月改版** | **GPIO1** | 2026-12 改版（立创 `project_vsdyxtvl`）；含 CH213K；**GPIO1/GPIO2 互换：唤醒 GPIO2、自锁 GPIO1**；其余同 FPC 新排线 |
| `moink_board_old` | `board_old` | 老整合板 | GPIO2 | 2026-12-24 之前；自锁 + 唤醒 GPIO1 |
| `moink_board_new` | `board_new` | 新整合板 | 无 | 2026-12-24 更新；GPIO1 唤醒（外部 10K 上拉）；GPIO2 系统 LED（低电平亮） |

| 信号 | 飞线版 | FPC 老 / 新排线 | **FPC 12月改版** | 整合板（老 / 新） | 约束 |
|---|---|---|---|---|---|
| 电池 ADC | GPIO0 | GPIO0 | GPIO0 | GPIO0 | 仅 GPIO0..4（ADC1_CH0..4） |
| 唤醒键 | GPIO5 | GPIO1 | **GPIO2** | GPIO1 | 仅 GPIO0..5（RTC 深睡唤醒域） |
| SCK | GPIO4 | GPIO7 | GPIO7 | GPIO4 | 0..10 |
| MOSI（DIN） | GPIO6 | GPIO10 | GPIO10 | GPIO3 | 0..10 |
| CS | GPIO7 | GPIO6 | GPIO6 | GPIO5 | 0..10 |
| DC | GPIO1 | GPIO5 | GPIO5 | GPIO6 | 0..10 |
| RST | GPIO3 | GPIO4 | GPIO4 | GPIO7 | 0..10 |
| BUSY | GPIO10 | GPIO3 | GPIO3 | GPIO10 | 0..10 |
| 自锁 / LED | — | 自锁 GPIO2 | **自锁 GPIO1** | 老：自锁 GPIO2；新：系统 LED GPIO2 | 仅对应硬件 |
| 按键反馈灯 | GPIO8（SuperMini 板载蓝灯） | — | — | 新整合板复用系统 LED GPIO2 | 仅飞线版 / 新整合板有灯 |

- GPIO11..17 为片内 Flash、18/19 为 USB-JTAG，不可用；GPIO2/8/9 为 strapping 脚。GPIO8 在飞线版接 SuperMini 板载蓝灯（低电平亮），只在 `app_main` 运行期配置为输出、初始高（灭），复位照常由外部电路上拉；GPIO9 不开放。
- `MOINK_HAS_SELF_LOCK`：仅 FPC 老 / 新排线、FPC 12月改版与老整合板为 1；飞线、新整合板为 0（无「关机」动作）。`MOINK_PIN_SELF_LOCK` 在 FPC 12月改版为 **1**，其它自锁变体为 2。
- `MOINK_HAS_SYSTEM_LED`：仅新整合板为 1（`MOINK_PIN_LED = 2`，3.3V→5.1k→LED→GPIO2，低电平点亮）：开机闪 2 下；`power_activity()` 触发约 6.7 Hz 闪烁；无活动 600 ms 后熄灭；深睡前熄灭。
- `MOINK_HAS_KEY_LED`：仅飞线版（SuperMini）为 1（`MOINK_PIN_KEY_LED = 8`，板载蓝灯低电平亮）：只做按键按下反馈（`status_led_key_flash()` 亮 100 ms，`status_led_key_tick()` 到期熄灭）；新整合板没有 GPIO8 LED，按键反馈复用 GPIO2 系统 LED；FPC 老/新排线、FPC 12月改版、老整合板无 LED，空操作。
- 旧 NVS 键 `gpio_preset` / `p_adc..p_busy` / `line_v` 不再读取；`settings_reset_for_upgrade()` 升级时清掉；`POST /api/settings` 不再处理这些键。

---

## 6. 按键、唤醒源

按键接唤醒脚与 GND，低有效；内部上拉。识别：20 ms 采样，连续 3 次一致（约 60 ms 消抖）。

| 动作 | 条件 | 结果 |
|---|---|---|
| 单击 | 按下松开，400 ms 内无第二次 | 只唤醒 / 重置空闲计时；**不切图** |
| 双击 | 两次按下间隔 ≤ 400 ms | 投递 `UI_EV_CAROUSEL_NEXT` → 切下一张 |
| 长按 | 持续按住 20 s | `settings_factory_reset()`（擦 NVS 命名空间）→ 重启 |

- 按键任务只往 UI 队列投事件，由 `display_task` 串行执行刷屏（刷屏 10~40 s 不会堵住按键采样）。
- 深睡唤醒的第一击只用于唤醒；若任务启动瞬间键已松开，1.5 s 内的首次单击按「双击第二击」处理；若仍按住，松手只算单击。

唤醒来源（每次启动判定，`/api/info` 的 `wake_reason` / `wake_bits`）：

| `wake_reason` | 含义 |
|---|---|
| `button` | 按键（GPIO）唤醒 |
| `timer` | RTC 定时唤醒 |
| `power_on` | 上电 / 复位 / OTA 重启 / 恢复出厂重启 |
| `other` | 其他位图 |

优先级：按键 > 定时 > 其他。`wake_reason == button` 时：不触发看板重绘（保留上一帧）、不触发开机取天气、保留原定定时刷新档期（用 RTC 记剩余时间）。

---

## 7. 电源管理

### 7.1 档位与语义

| 设置 | 默认 | 说明 |
|---|---|---|
| `sleep_s` | `180` | 空闲超时（秒）；`0` = 不超时（常亮） |
| `timeout_action` | 有自锁 `1` / 无自锁 `0` | `0` = 深睡（可配定时唤醒），`1` = 关机（释放自锁断电，仅 `MOINK_HAS_SELF_LOCK`） |
| `wake_s` | `0` | 定时唤醒间隔（秒）；`0` = 关 |
| `wake_show` | `1` | 定时唤醒后自动切下一张（与看板节奏互斥，以最后设置为准） |

- 空闲判定只看"最近一次 HTTP / 按键 / 刷屏活动"（`power_activity()`）与刷屏忙碌计数，**不看热点上是否连着客户端**。设备空闲到点会关机 / 深睡，热点随之消失；墨水屏保留最后一帧。
- **无自锁硬件（飞线 / 新整合板）**：`MOINK_HAS_SELF_LOCK=0`，`timeout_action` 固定为 `SLEEP`（旧 NVS 或 POST 的 OFF 都归到 SLEEP，页面不显示「关机」）；没有自锁脚初始化 / hold；深睡前熄灭系统 LED；`power_restart()` 走 `esp_restart()`（没有会掉电的自锁电路）。
- **有自锁硬件**：`power_self_lock_off()` 先 `gpio_hold_dis()` 再拉低 GPIO2；约 100 ms 断电；无自锁电路（USB 供电或未装 MOS）时 1 s 后退回深睡。深睡时按当前状态锁存自锁电平。
- **深睡**：`netif_shutdown_before_sleep()` → `esp_wifi_stop()` → 面板深睡 →（仅自锁硬件）锁存自锁电平 → 若 `wake_s>0` 挂 RTC 定时唤醒（按键唤醒额外使能 GPIO 低电平唤醒）。
- **重启**：有自锁硬件用「锁存自锁电平 + 深睡 + 100 ms 定时唤醒」模拟复位，**禁止 `esp_restart()`**（会把自锁脚寄存器清零导致电池供电设备当场断电）；无自锁硬件内部走 `esp_restart()`。对外统一 `power_restart()`。
- **定时唤醒后的收尾**：看板重绘 / 切图任务结束调用 `power_auto_work_done()`，约 1 秒内满足空闲条件回睡。
- **软重启按上电/复位处理（Issue #15）**：`power_restart()` 在重启前置 RTC 魔数 `s_soft_restart_magic = SOFT_RESTART_MAGIC`（32 位）；`app_main` 算出 `s_wake_bits / s_wake_src` 后立刻 `power_take_soft_restart()`（读后清零），为真则强制 `s_wake_src = WAKE_SRC_POWER_ON`、`s_wake_bits = 0`。因此任何 `sleep_s` 下软重启都不会被当成定时唤醒：`power_set_auto_wake()` 不开启、不自动切图 / 不触发 `power_auto_work_done()` 立即回睡、`/api/info` 的 `wake_reason` 显示 `power_on`。`power_set_auto_wake()` 仍保留 `s_wake_src == WAKE_SRC_TIMER && sleep_s != 0` 作为二重保险。

### 7.2 供电判定与自锁（按硬件变体编译）

- **有自锁硬件（FPC 老 / 新排线、FPC 12月改版、老整合板）**：
  - 上电先把自锁脚 `MOINK_PIN_SELF_LOCK` 置低（多数变体 GPIO2；FPC 12月改版 GPIO1），由供电来源判据决定是否拉高自锁。
  - **FPC 老排线（`MOINK_FPC_OLD=1`）**：冷启动只认固定唤醒脚 GPIO1（100 ms 窗口 + 之后 20 ms 补锁监听，直到 10 s / 首启 30 s）；**读到按下** → 判电池开机（拉高自锁，`usb=false`）；**没读到** → 判 USB 供电（保持不自锁，`usb=true`）。运行期只对自锁态每 200 ms 采一次电池 ADC，连续 3 次 > 4500 mV 释放自锁。
  - **FPC 新排线 / FPC 12月改版（CH213K）/ 老整合板**：电源通路硬件已处理，冷启动直接拉高自锁，不做按键判据，也不建 USB 轮询定时器。
  - 不通过 ADC 猜冷启动供电源（分压位置未知会误判倒灌）。
  - 自锁 / 复位相关：`esp_reset_reason()==DEEPSLEEP` 时保持 hold 电平；软复位 / WDT / OTA 用 RTC 魔数（`0x4D4F494E`）区分，避免 USB 供电下重启被误判成电池开机。
- **无自锁硬件（飞线 / 新整合板）**：`power_lock_gpio_init()` 不碰自锁脚（新整合板只初始化系统 LED）；`power_lock_boot()` 直接返回 false；不建 USB 轮询 / 按键补锁；`usb` 字段固定为 false（无法从自锁状态推断供电源）。

### 7.3 FPC 老 / 新排线、FPC 12月改版（编译期变体）

| 变体 | CH213K | 运行期 USB 轮询 | 电池供电下的「深睡」 |
|---|---|---|---|
| `moink_fpc_old` | 无 | 执行（200 ms） | **禁止**，按关机处理（`no_sleep`） |
| `moink_fpc_new` | 有（反向阻断） | 跳过 | 允许 |
| `moink_fpc_dec` | 有（反向阻断；GPIO1/2 互换 → 唤醒 GPIO2、自锁 GPIO1） | 跳过 | 允许 |
| `moink_fly` / `moink_board_old` / `moink_board_new` | — | 跳过 | 允许（无自锁变体只深睡） |

原因：老排线电池经背靠背 AO3401 直接接 VSYS，深睡中插 USB 固件无法察觉会持续倒灌；新排线有 CH213K 反向阻断，但 ADC 接 VSYS，插线会读到 5 V，轮询会误断电池。

---

---

## 8. HTTP API（`api = 2`）

所有接口由设备 SoftAP 的 `httpd` 在 `http://192.168.4.1` 提供（`/` 也接受带 Host 的 captive 跳转）。`OPTIONS *` 统一返回 CORS 头（离线 `file://` 页面用）；页面里的心跳 `OPTIONS /` 不刷 `power_activity()`。

### 8.0 路由总表

| 方法 | 路径 | 说明 |
|---|---|---|
| GET | `/` | 控制页（gzip 内嵌；`Cache-Control: no-store`；客户端不支持 gzip 时返回提示页） |
| GET | `/api/info` | 设备状态（见 §8.1） |
| GET / POST | `/api/settings` | 读写设备设置（见 §8.2） |
| GET / POST | `/api/net` | 上游 WiFi 列表与联网状态 / 增删改（见 §8.3） |
| GET | `/api/scan` | 扫描附近 WiFi（阻塞 1~2 s，只能手动触发） |
| GET / POST | `/api/remote` | 远程图槽状态 / `act=sync` 或 `act=probe`（见 §8.4） |
| POST | `/api/frame` | 上传一帧（§1） |
| GET | `/api/carousel/list` | 图库列表 JSON（缩略 base64） |
| GET | `/api/carousel/full?slot=N` | 第 N 个逻辑槽整帧二进制（16 B 头 + 载荷，流式发送） |
| POST | `/api/carousel/delete?slot=N` | 删除逻辑槽（只清 alive 位图） |
| POST | `/api/carousel/show?slot=N` | 把第 N 个逻辑槽显示到屏（投递事件，不等待刷屏） |
| POST | `/api/carousel/clear` | 清空图库元数据（不擦 flash） |
| POST | `/api/clear[?cycles=1..4]` | 清残影：立即 `202`，后台任务执行（`/api/info.clearing`） |
| GET | `/api/ptest` | 调试：局部快刷自检（仅 A1；`?f=12..48&rot=0..3`）；`202` |
| GET / POST | `/api/time` | 读当前时间 / 校时（见 §8.5） |
| GET | `/api/weather[?city=..&fetch=1]` | 天气快照；`fetch=1` 触发后台拉取 |
| GET / POST | `/api/screen` | 看板配置与渲染（见 §8.5 / §9） |
| POST | `/api/upload` | 固件 OTA（只接受首字节 `0xE9` 的 ESP32 镜像；见 §10） |
| POST | `/api/reboot` | 先回 `OK rebooting`，500 ms 后 `power_restart()` |
| POST | `/api/factory` | 恢复出厂（擦 NVS）→ 回 `OK` → 500 ms 后重启 |
| GET | `/hotspot-detect.html`、`/library/test/success.html` | 门户探测的 Apple 成功页（空态） |
| GET | `/*` | captive 兜底：重定向到控制页（或按门户规则返回成功页） |
| OPTIONS | `*` | CORS 预检 |

> 已不存在的路由：`/api/ota`、`/api/web`、`/api/web/clear`、`/api/partial`；`/api/settings` 的 `a1_mode` / `a11_var` / `hflip` / `pll` / 旧 `napt` 语义均已删除。

### 8.1 `GET /api/info`

```json
{"ver":"R1.5.1","fw":"R1.5.1","api":2,
 "panel":"A0","hw":"board_new","has_lock":0,"heap":0,"bat_mv":-1,
 "sleep_s":180,"wake_s":0,"clients":1,"ssid":"MoInk-XXXX","uptime":123,
 "store_slots":8,"store_count":3,"store_cur":0,
 "wake_reason":"power_on","wake_bits":0,
 "net_on":0,"napt":false,"sta_connected":false,"sta_ssid":"","sta_ip":"","sta_rssi":0,"usb":true,
 "disp":false,"clearing":false,"setup_done":1}
```

- `ver` 与 `fw` 当前恒相等（无页面热更）；`api` 为帧契约号；`panel` 为 `"A0"`/`"A1"`。
- `hw` = 硬件变体 id（`fly` / `fpc_old` / `fpc_new` / `fpc_dec` / `board_old` / `board_new`），固定不可改；`has_lock` = 是否有自锁（0/1）。
- `bat_mv`：单次请求内连采 12 次取中位数、极差 > 500 mV 判悬空；`>0` 为 mV，`-1` = 未接 / 悬空。
- `store_slots` 为分区可容纳槽数（分区缺失时 0），`store_count` / `store_cur` 来自 `store` 命名空间元数据。
- `wake_reason` / `wake_bits` 见 §6；`usb` = 是否判定为 USB 供电（`power_usb_powered()`；无自锁变体固定 false）。
- `disp` = 整屏刷新进行中；`clearing` = 清残影任务进行中；`setup_done` 见 §11。
- 调用会刷新空闲计时；页面不得高频轮询（心跳用 `OPTIONS /`）。

### 8.2 `/api/settings`

`GET` 返回：

```json
{"panel":0,"vrot":0,"wifi_pwr":2,"hw":"board_new","has_lock":0,
 "sleep_s":180,"timeout_action":0,"wake_s":0,"wake_show":1,
 "ssid":"","pass_set":false,"r_mode":0,"r_url":"","r_user":"","r_pass_set":false,
 "r_slot":-1,"r_count":0,"setup_done":0}
```

`POST`（`application/x-www-form-urlencoded`，只处理出现的键；成功回 `OK`；旧 GPIO 字段被忽略）：

| 键 | 说明 |
|---|---|
| `panel` | 0/1，立即切换 |
| `vrot` | 0/1，立即 `epd_set_vrot()` |
| `wifi_pwr` | 0 高(18 dBm) / 1 中(10 dBm) / 2 低(8.5 dBm，默认) |
| `sleep_s` | 空闲超时秒；`0` = 不超时 |
| `timeout_action` | 0 深睡 / 1 关机；无自锁硬件只接受 SLEEP（传 1 会归到 0） |
| `wake_s` | 定时唤醒秒；写后调用 `power_schedule_reset()` 作废旧档期 |
| `wake_show` | 1 时同时 `screen_set_auto(false)`（互斥，以最后设置为准） |
| `setup_done` | 0/1，首次引导完成标记 |
| `r_mode` / `r_url` / `r_user` / `r_pass` | 远程图槽；`r_url` / `r_pass` 缺省 = 保持，空串 = 清除 |
| `ssid` / `pass` | 热点名 / 密码；缺省 = 保持，`pass` 空串 = 清除（开放热点） |

- 热点配置变更**先应答再应用**：300 ms 后定时器调用 `netif_ap_apply()`（避免改名/改密踢掉客户端导致收不到应答）。
- 热点凭据的"清空"必须显式发送空串，不带键就是保持不变。

### 8.3 `/api/net` 与 `/api/scan`

`GET /api/net`：

```json
{"on":1,"napt_on":1,"napt":true,"connected":true,"ssid":"Home","ip":"192.168.1.23",
 "rssi":-56,"trying":-1,"reason":0,"count":2,
 "list":[{"ssid":"Home","has_pass":true},{"ssid":"Office","has_pass":true}]}
```

- `napt_on` 仅兼容保留；`napt` = STA 已连上（转发恒在连上后开启，无需勾选）。
- `reason` = 最近一次断开原因（`wifi_err_reason_t`：2/15 密码错、201 搜不到、203 认证超时、204 握手超时、205 路由器拒绝、200 信号弱等），页面映射为中文提示。
- `trying` = 正在尝试的列表下标，`-1` 空闲/已连上。
- 列表顺序即尝试优先级；同名加入会更新密码并置顶。

`POST /api/net`（body 为 `k=v&...`）：

| body | 行为 |
|---|---|
| `action=add&ssid=..&pass=..` | 添加/更新网络（最多 8 个），触发重连；回 `OK ADD` |
| `action=del&idx=N` | 删除第 N 个；回 `OK DEL` |
| `action=clear` | 清空全部；回 `OK CLEAR` |
| `on=0|1`（无 `action`） | 联网总开关；回 `OK` |

`GET /api/scan`：`{"n":N,"list":[{"ssid":"..","rssi":-45,"lock":1}]}`（RSSI 降序、同 SSID 取最强、排除本机热点、最多 16 条；`400` / `500 scan failed`）。扫描会短暂离开热点信道，客户端卡 1~2 秒，必须手动触发。

STA 行为：按 `wifi_last` 优先轮询最多 8 个网络，单个等待 12 s；全失败退避 15 s；连续两轮全失败 `esp_wifi_stop()`/`esp_wifi_start()` 重启 WiFi 栈一次。AP 信道在 STA 未连时为 6，STA 连上后跟随 STA 信道。

### 8.4 远程图槽（实验）

- `r_mode`：`0` 关（默认）/ `1` 单张（`r_url` 指向 `.bin`）/ `2` 清单（`r_url` 是目录，读其中 `moink.mf`）。
- `POST /api/remote`：`act=sync` 立即同步（起后台任务，忙时 `409 Conflict`，正文 `busy`；其余回 `OK SYNC`）；`act=probe` 未联网立即返回 `{"count":-1,"err":..}`，已联网拉清单返回 `{"count":N,"err":N}`。
- `GET /api/remote`：`{"mode":0,"url":"","count":0,"slot":-1,"busy":false,"err":0,"online":false}`。
- 清单格式（纯文本 ≤ 4 KB，首行 `MOINKMF1`，之后每行 `文件名 [CRC32]`；CRC32 为载荷的 zlib CRC32，可省略）。仅支持 `http://`。下载失败保留原槽位并返回错误，不白屏。
- `POST /api/frame?save=remote` 把帧 PUT 到远程目录（`u_<8位hex>.bin`）并追加清单（需服务端支持 PUT；静态目录只能读）。

### 8.5 时间 / 天气 / 看板

`GET /api/time`：

```json
{"ok":true,"valid":true,"unix":1765000000,"y":2026,"mo":12,"d":7,"h":9,"mi":4,"wd":0,"tz":"CST-8"}
```

`POST /api/time`：`unix=<秒>`（推荐，页面用浏览器时间）或 `hh=&mm=`（用设备当前日期补时分）。`valid=0` 表示本次上电还没对过时（设备无 RTC 电池）。

`GET /api/weather`：

```json
{"ok":true,"busy":false,"started":0,"valid":true,"temp":13,"hum":62,"cond":3,
 "summary":"Cloudy","age":32,"src":"uapis","err":0,"eno":0,"note":""}
```

- 带 `fetch=1[&city=..]`：若 `busy=false` 则起 `wx_task`（`started=1`），立即返回（HTTP 200 的 JSON）；页面轮询 `busy` / `valid`。
- `age` = 距上次成功取数的秒数；`src` = 本次成功的源（`uapis` / `itboy` / `openmeteo`，空 = 全失败）；`err` / `eno` / `note` 为失败诊断（`note` 如 `uapis:net`、`itboy:parse`）。
- 天气源顺序固定：① `https://uapis.cn/api/v1/misc/weather?extended=true&forecast=true[&city=]`（TLS，`src/uapis_ca.h` 钉 ISRG 根证书）→ ② `http://t.weather.itboy.net/api/weather/city/<城市码>`（城市名映射，纯 HTTP）→ ③ `http://api.open-meteo.com/v1/forecast...`（先 `geocoding-api` 或 `ip-api.com` 定位，纯 HTTP）。
- 天气字段：温度 / 湿度 / 天气现象枚举（`WEATHER_CLEAR/PARTLY_CLOUDY/OVERCAST/RAIN/THUNDER/SNOW/HAZE/UNKNOWN`）/ 明日后日最高温与现象。无体感温度字段；页面用穿衣建议与带伞/防滑提示代替。
- 开机自动取一次天气：非按键唤醒、看板节奏关闭、`net_on=1` 且保存过 WiFi 时，开机建 `wx` 任务（参数 20000 ms）等 STA 建链最多 20 s，必要时对时 8 s，再取一次。

`GET /api/screen`：

```json
{"ok":true,"tpl":1,"auto":false,"min":60,"city":"","busy":false,"time_ok":true,"weather_ok":false}
```

`POST /api/screen`：`tpl=0..6&auto=0|1&min=5..1440&city=..[&apply=1]`（只写出现的键）。

- 写入语义（`screen_configure()`）：`auto=1` → `wake_s = min*60`、`timeout_action = 休眠`、`wake_show = 0`、`power_schedule_reset()`；`auto=0` → `wake_s = 0` 并作废旧档期。`min` 被夹到 5..1440（所以 `auto=0` 时设备可能回 `min=5`，页面必须按 `auto` 决定显示"不自动换页"）；`tpl` 越界按 0。
- `apply=1`：异步开始一次渲染+整帧刷新，成功 `202`、正忙 `409`；都返回同一 JSON 状态。
- 响应字段 `busy` / `time_ok` / `weather_ok` 供页面轮询收尾。
- 设备端模板编号与画面见 §9；NVS 键：`tpl` / `autoon` / `automin` / `wxcity`。

### 8.6 轮播接口

- `GET /api/carousel/list`：`{"slots":8,"count":N,"cur":M,"items":[{"slot":0,"fmt":2,"w":69,"h":96,"len":0,"data":"<base64>"}]}`。`data` 为预存缩略（`fmt=2` JPEG / `fmt=1` 2bit 帧），老图回退固件现算 2bit 帧。`slot` 为逻辑序号；读取走 `store_slot_phys()` 换算物理槽。
- `GET /api/carousel/full?slot=N`：`200` 返回整帧（16 B 头 + 2bpp 载荷）；`400 bad query` / `400 bad slot` / `404 no such slot` / `500 store off|oom`。
- `POST /api/carousel/delete?slot=N`：`200 OK`；`400 bad query`；`404 no such slot`；`503 busy`（存储锁 5 s 超时）；`500 move failed`。
- `POST /api/carousel/show?slot=N`：`200 OK`（只投递 UI 事件）；`404 no such slot`；`503 busy`（UI 队列满 4）。
- `POST /api/carousel/clear`：`200 OK`，只清元数据（`alive=0 / count=0 / cur=0`）。

### 8.7 其它

- `POST /api/clear[?cycles=1..4]`（默认 2）：`202 Accepted`，正文 `OK CLEARING`；已在清则 `202 BUSY CLEARING`；起任务失败 `500 no mem`。页面轮询 `/api/info` 的 `clearing`。
- `GET /api/ptest[?f=..&rot=..]`：`202 OK PARTIAL rot=N f=M` 或 `202 BUSY`；`500 no mem`。
- `POST /api/upload`：见 §10。

---

## 9. 设备端渲染与看板（`screen.c` / `ui.c` / `manual_canvas.c` / `fb.c`）

### 9.1 模板

| `tpl` | 页面名 | 逻辑画布 | 内容 | 依赖 |
|---|---|---|---|---|
| 0 | （关闭） | — | 不渲染，只放照片 | — |
| 1 | 日历 A · 台历 | 552×768 竖 | 黄块 + 大数字 + 红圆章（星期）+ 竖排月名（英文逐字母转 90°）+ 每日一句（16 条按年积日轮换）+ 一周条（今天黄底黑字）+ 状态行 | 时间（可显示网络状态） |
| 2 | 日历 B · 月历 | 552×768 竖 | 页眉 + 整月网格 + 今日圆角块 + 周末两列淡黄条 + 今日说明 + 状态行 | 时间 |
| 3 | 日历 C · 极简 | 552×768 竖 | 超大日期数字 + 「星期X · 认真生活」短句 + 竖排月名 + 一周条 | 时间 |
| 4 | 天气 A · 海报 | 552×768 竖 | 黄底 + 白圆托天气图标 + 大温度 + 天气描述 + 穿衣建议 + 带伞/防滑提示 | 时间 + 天气 |
| 5 | 天气 B · 数据卡 | 552×768 竖 | 大温度 + 天气图标 + 2×2 黄底卡：穿衣 / 相对湿度 / 天气（雨雷带伞、雪防滑）/ 更新时刻 | 时间 + 天气 |
| 6 | 天气 C · 三日 | 552×768 竖 | 黑底主视觉 + 大温度 + 今日 / 明日 / 后日三列列表 | 时间 + 天气 |

- 编号 `UI_TPL_CLOCK = 7` 仅保留占位，未实现、页面无入口，`screen_handler` 的 `tpl` 上限为 6。
- 数据缺失时占位：时间未校显示 `--:--`，天气未取到显示 `--` / `等待更新`。
- 任务：`screen_apply_async()` 起 8 KB `screen` 任务 → 等 STA 最多 15 s → `netdata_sync_time(8000)` → `netdata_weather_fetch(city)` → `screen_show()`（`ui_emit_frame`）→ `power_auto_work_done()`。正忙时 `409`。
- 看板节奏与「定时唤醒切图」互斥：`screen_configure(auto=1)` 清 `wake_show`；`POST /api/settings wake_show=1` 调 `screen_set_auto(false)`。`screen_init()` 发现 `autoon=1` 但 `wake_s=0` 会按 `automin` 重新挂定时链（自愈）。
- 默认值：`tpl=0`、`auto=0`（不自动换页）、`min=60`、`city=""`。

### 9.2 排版与坐标

- 逻辑画布一律 552×768（`ui_template_portrait()` 恒真，固定 `ROTATION_270`，`emit_strip()` 不看 `vrot`）；`fb.c` 以 69 行条带重绘 8 次（`552 = 8 × 69`），每像素坐标由 `rotation.c` 映射；最终落帧遵守 §3 的 180° 约定，`vrot` 仅由写屏层 `epd_set_vrot()` 统一翻转一次。
- 通用常量（`ui.c`）：边距 `MARGIN = 32`；页眉线 `HEAD_Y=22 / HEAD_LINE=70`；分隔 `DIV_Y=560`；页脚 `FOOT_Y=722`；圆角两档 `R_L=24 / R_S=12`；配色只用 `PAPER/INK/YEL/RED` 四色（无灰阶）。
- 图元：`manual_canvas_round_rect_fill / round_rect / round_rect_fill`（描边不碰内部）、`manual_canvas_text_utf8 / text_medium / text_width`；竖排月名 `draw_month_column()`（汉字逐字 ink 居中、英文缩写逐字母顺时针转 90°、分隔点为红）；圆角虚线框 `draw_dashed_round_rect()`（沿周长排 dash）。
- 天气图标：`manual_canvas_weather_glyph(cx, cy, size, condition)`，7 种（晴 / 多云 / 阴 / 雨 / 雷 / 雪 / 雾），48~160 px 通用，粗描边 + 实心填充。
- 模板预览：`python tools/preview_templates.py` 在主机用同一份字模与坐标重放，输出 `docs/images/preview-*.png`（6 张）供目检；它依赖 PIL，**不是**固件逐像素仿真。

### 9.3 统一矢量字库

- 文件：`src/font_bitmap.c`（生成物，勿手改），由 `tools/gen_font.py` 生成；源字体 `fonts/SourceHanSansCN-Medium.otf`（思源黑体 Medium，OFL；OTF 不入库，见 `fonts/README.md`）。
- 结构：共有 **435 个字形**（334 汉字 + 95 ASCII + 6 个全角标点），全部来自同一份 TTF 轮廓：同一 em 盒、同一基线、同一套 advance。
  - em 盒：`UPM = 1000`、`ASC = 940`、`DSC = -232`、`EM_H = 1172`（设计方框比例，不用字体自带的 hhea 行高盒）。
  - 垂直映射：`screen_y = row_y + (ASC - y) * h / EM_H`（`h` 为目标字号 em 高度）；水平按 advance 比例。任意字号都从同一轮廓缩放，16~216 px 通用。
- 运行时查字：`font_bitmap_glyph(cp)`（ASCII 走直查表，其余二分；**查不到返回 NULL，画空白不报错**）。因此新增文案后必须跑缺字门禁。
- 重生成：`python tools/gen_font.py`（自动扫 `src/*.c` 字符串字面量里的所有字符 ∪ `EXTRA`，可用 `--font <otf>` 换字重）；`python tools/check_glyphs.py`（退出码 0 = 全覆盖，当前 435 字形 / 284 用字）。

---

## 10. 版本号与升级

- 单一版本号：`src/version.h` 的 `MOINK_VERSION`（当前 `R1.5.1`）；页面的 `<meta name="moink-page-version">` 由 `page/build.py` 从同一文件注入，`tools/make_index_header.py` 固化前断言两者一致。
- `MOINK_API_VERSION`（当前 2）与版本号解耦，仅当 §1–§3 帧头字段、偏移、几何或载荷契约变化时 +1。
- 版本语义：`主.次.修订`；发布正式版直接写 `R1.4.3`，同一发布的二次出包可带 `-2` 这类后缀（如当前 `R1.4.3-2`）；本地开发批次也用 `-N` 后缀 —— 注意两者可能同名（`R1.4.3-2` 既是 2026-12-06 开发批名，也是 2026-12-07 发布重打包名，见 CHANGELOG）。
- **构建与打包（R1.5.0 起六类硬件变体）**：`platformio.ini` 定义 `moink_fly / moink_fpc_old / moink_fpc_new / moink_fpc_dec / moink_board_old / moink_board_new` 六个 env（`build_flags = -DMOINK_HW=1,2,3,6,4,5`）；`python -m platformio run` 编全部，或 `-e <env>` 单编。`python tools/package_bins.py <tag>` 为每版生成 `moink_<tag>_<hw>_app.bin` 与 `_merged.bin` 并同步 `flash_kit/`（只留当前版本 12 个 bin）。刷机脚本先选硬件版本；发布附件为整个 `MoInk-FlashKit-<tag>.zip` + 12 个 bin。升版流程：改 `version.h` → `build.py` → `make_index_header.py` → 编译全部 → `package_bins.py <tag>` →（发布时）打 zip / 上传。
- **升级入口**：`POST /api/upload` 只接受 ESP32 镜像（首字节 `0xE9`；`Content-Length > 0` 且 ≤ 目标 OTA 槽大小）。流式写入**另一个** OTA 槽：擦除按扇区按需进行（不全片预擦），收完做最小镜像校验（0xE9 魔数 + 扩展头 `0x0C` 处 chip_id = `0x0005`(ESP32-C3) + 偏移 `0x20` 的 app 描述符魔数 `0xABCD5432`），成功回 `OK firmware, rebooting`（带 `Access-Control-Allow-Origin: *`），1 秒后 `power_restart()`。
  - 硬件变体校验（R1.5.0）：镜像里必须含本变体的 `MOINK_HW_MARKER`（`MOINK_HW_VARIANT:<hw>`，串口启动日志 `[hw] ...` 也会打印）并对齐本固件的 `MOINK_HW_ID`；不匹配回 `400 wrong hardware variant`，不切启动槽、不清设置。
  - 失败：`400 empty body` / `truncated body` / `unrecognized payload: upload a .bin firmware image` / `image too large` / `wrong hardware variant` / `500 ota write failed|ota verify failed|set boot failed`。
  - 回滚：`CONFIG_BOOTLOADER_APP_ROLLBACK_ENABLE=y`；新固件启动后 `ota_web_confirm()` 等 **45 s**（`OTA_CONFIRM_MS`）再 `esp_ota_mark_app_valid_cancel_rollback()`；若新固件 45 s 内崩溃/重启，bootloader 回退旧槽。
  - OTA **不重置用户设置**，不改分区表。涉及分区的变化（如 R1.4.0 删除 web 分区）必须整包线刷。
- 页面不带独立文件：`/api/upload` 收到 HTML（`<!doctype`/`<html`）会 `400 unrecognized payload`（R1.4.0 起页面热更已取消）。

---

## 11. NVS 存储

命名空间 `moink`（键名、类型）：

| 键 | 类型 | 说明 |
|---|---|---|
| `panel` | u8 | 0 A0 / 1 A1 |
| `vrot` | u8 | 上下倒装 0/1（R1.4.2 起由固件写屏层统一处理；模板画图不重复翻转） |
| `wifi_pwr` | u8 | 0 高 / 1 中 / 2 低 |
| `sleep_s` | u32 | 空闲超时秒（默认 180） |
| `to_act` | u8 | 超时动作 0 深睡 / 1 关机（有自锁默认 1；无自锁强制 0） |
| `wake_s` | u32 | 定时唤醒秒（默认 0） |
| `wake_show` | u8 | 定时唤醒切图（默认 1） |
| `ap_ssid` / `ap_pass` | str | 热点名（空 = `MoInk-XXXX`）/ 密码（空 = 开放） |
| `wn` | u8 | 已存 WiFi 数（0..8） |
| `wlist` | blob | `8 × (33+65)` = 784 B 定长数组 |
| `wifi_last` | u8 | 上次成功的下标（`0xFF` = 无） |
| `net_on` | u8 | 联网总开关（默认 0） |
| `napt_on` | u8 | 转发开关（兼容保留，不参与判断） |
| `setup` | u8 | 首次引导完成标记（0/1；无键 = 未引导） |
| `tpl` | u8 | 看板模板 0..6 |
| `autoon` | u8 | 看板节奏开关（默认 0） |
| `automin` | u8 | 看板间隔分钟 5..1440（默认 60） |
| `wxcity` | str | 看板城市（空 = 自动定位） |
| `r_mode` / `r_url` / `r_user` / `r_pass` | u8/str | 远程图槽配置 |
| `r_slot` / `r_crc` | u8 / u32 | 上次显示的清单序号（`0xFF`）与载荷 CRC32 |
| `def2` | u8 | 旧默认迁移标记（一次性） |

命名空间 `store`：`alive`（u8 位图，物理槽有效位，bit i）、`cnt`（兼容保留，`count` 由 `alive` 计算）、`cur`（当前逻辑槽）、`widx`（历史写指针，已不使用）。

- **恢复出厂**：`nvs_erase_all()` 擦除全部命名空间（含 `store` 元数据与 `setup`），随后 `power_restart()`；`store` 分区里的旧帧数据不清，靠下次整槽覆盖。
- **OTA 升级**：`settings_reset_for_upgrade()` 只清理已废弃键（`a1_mode`、`a11_var`、`exp_pll`，以及 R1.5.0 起废弃的 `gpio_preset`、`p_adc`..`p_busy`、`line_v`），其余设置一律保留。旧 NVS 中这些 GPIO 键即使残留也不再被读取。
- 页面的创作参数不属于固件：浏览器 `localStorage`（当前键 `moink.cfg4`）只持久化白名单 `geomW / geomH / m16rot / noteDoc`；特效 / 模板 / 文字 / 裁剪状态只在本次会话有效。

---

## 12. 分区表与存储布局

`partitions.csv`（4 MB，自 R1.4.0 起）：

| 名称 | 类型 | 偏移 | 大小 | 用途 |
|---|---|---|---|---|
| `nvs` | data/nvs | 0x9000 | 16 KB | 设置 + `store` 元数据 |
| `otadata` | data/ota | 0xD000 | 8 KB | OTA 启动选择 |
| `phy` | data/phy | 0xF000 | 4 KB | 射频校准 |
| `ota_0` | app | 0x10000 | 1408 KB | 固件槽 0 |
| `ota_1` | app | 0x170000 | 1408 KB | 固件槽 1 |
| `scratch` | data | 0x2D0000 | 128 KB | 帧上传 / 远程下载临时落点（不持久） |
| `store` | data/spiffs | 0x2F0000 | 1088 KB | 8 × 128 KB 轮播槽 + 64 KB 余量 |

- 无 `web` 分区（R1.4.0 删除，页面全部内嵌在固件 OTA 槽里）。
- `store` 槽布局：槽内偏移 0：16 B 帧头 + 2bpp 载荷（768×552 = 106,000 B 整条）；之后可跟 16 B 缩略头 + 缩略载荷（≤20,000 B）。槽总 131,072 B。
- `store` 元数据全在 NVS；`count` / `cur` / `alive` 一次 `nvs_commit` 写入；上传先写槽后提交元数据（掉电最多丢一次入库，不产生"位图已置但数据未写"）。
- 分区尺寸运行时从分区表读取（`store_slots()` / `store_part()`），代码里不硬编码分区大小。

---

## 13. 已知边界与兼容性

- 设备空闲到点会关机 / 深睡（不看热点上是否有客户端）；期间热点不可见，墨水屏保留画面。按一下按键开机 / 唤醒。
- 无自锁硬件（飞线 / 新整合板）只能深睡，不能断电关机（插电即开机）；页面不显示「关机」。
- FPC 老排线 + 电池供电不允许深睡；`timeout_action` 也会被按关机处理。
- 刷错硬件变体（例如把 `board_old` 刷到 `board_new`，或 OTA 传了别的版本 app）：固件引脚 / 自锁 / LED 与实物不符，会出现屏不亮、按键无反应或自锁异常；USB 刷机需在脚本里选对硬件版本，OTA 由固件校验拒绝不匹配的镜像。
- `/api/scan`、`/api/clear`、看板 `apply`、远程 `sync` 都会占用设备数秒至数十秒；页面不得定时轮询这些接口。
- 远程图槽未经过充分实机验证，仅支持 `http://`。
- 天气主源 HTTPS 依赖设备时间正确（SNTP 或页面校时）；时间不对时通常自动落到纯 HTTP 的 itboy / Open-Meteo。
- 本契约只覆盖 `api = 2` 的 768×552 四色屏；800×600 对照档、页面热更、局部快刷业务链路、120 Hz、时钟模板均已删除或不启用。
