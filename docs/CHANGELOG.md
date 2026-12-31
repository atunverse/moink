# 墨印 · MoInk — 版本更新记录（CHANGELOG）

> 当前版本：**R1.5.5**（2026-12-31，GitHub Release tag `R1.5.5`）。
> 上一版：**R1.5.1**（2026-12-29）；更早正式版 **R1.4.3-2**（2026-12-07）。帧契约 `api = 2`；分区表自 R1.4.0 起未变。

> 维护规则
> 1. 任何固件或页面改动合入时，在本文档顶部新增条目，格式见下。
> 2. 单一版本号：`src/version.h` 的 `MOINK_VERSION`。页面 `<meta name="moink-page-version">` 由 `page/build.py` 从同一文件注入，`tools/make_index_header.py` 固化前断言一致。`MOINK_API_VERSION` 与版本号解耦，仅在帧契约（CONTRACT §1–§3）变化时 +1。
> 3. 条目按时间倒序（最新在上）。
> 4. 回滚依据：本地 `backups/` 备份；发布件走 GitHub Releases（三件套：FlashKit zip + `_merged.bin` + `_app.bin`）。
> 5. 早期条目里的「页面热更 / web 分区 / 800×600 对照档 / 时钟 / 体感温度 / 局刷」等已被后续版本删除，仅作历史记录；当前行为以 `docs/CONTRACT.md` 与源码为准。

## 条目格式模板

```
## [R1.x.y] YYYY-MM-DD
### 新增
### 修改
### 修复
### 涉及文件
### 影响范围与注意事项
```

（R1.2.0 起只有单一版本号；更早的历史条目保留 `fw + page` 双号写法，不再改写）

---

## [R1.5.5] 2026-12-31 —— 正式版：A1 按参考项目改成 800×600 控制器画布（Issue #33 发布 / #31 驱动改动）

> 本版为正式发布：`src/version.h` 的 `MOINK_VERSION` = `R1.5.5`，六个硬件变体出三件套（FlashKit zip + `_merged.bin` + `_app.bin`）。
> 一并固化的四个未发版批次：R1.5.2（#21 动作层/省电拆模块、#24 恢复出厂保屏型、#26 刷新 start/poll + 波形时长校验）、R1.5.3（#23 INFO 日志实参崩溃修复 + `check_logargs` 门禁）、R1.5.4（#29 PTL 真窗口 ROI）、R1.5.5（#31 A1 800×600 画布）。帧契约 `api` 仍为 2，分区表零变动，可从 R1.5.1 直接 OTA。

### 新增
- `src/epd_drv.c`：A1 控制器画布改为参考项目 `panyihang/3.98Inch-ESP32C3-EPD` 的 800×600 口径，新增 `A1_PHYS_W/H`、`A1_VIS_XOFF`、`A1_PAD_BYTES`、`MAX_PHYS_ROW_BYTES`、`A1_PAD_AT_ROW_START` 与 `a1_phys_row()`。
- `src/epd_drv.c`：`epd_refresh_stats()` / `epd_refresh_begin()` / `epd_refresh_poll()`，`/api/info` 出 `rf_ms / rf_expect / rf_kind / rf_warn`。
- `src/epd_drv.c`：`epd_partial_apply_rect()` + `epd_partial_rect_selftest()`，调试入口 `GET /api/ptest?roi=x,y,w,h`。
- `tools/check_logargs.py`：ESP_LOGx 格式串与实参个数静态校验门禁。

### 修改
- `src/epd_drv.c`：A1 几何常量改为控制器额定 `A1_PHYS_W 800` / `A1_PHYS_H 600` / `A1_VIS_XOFF 32` / `A1_PAD_BYTES 8` / `MAX_PHYS_ROW_BYTES 200`；新增 `a1_phys_row()` 把 192 B 可见像素拼进 200 B 物理行（补白在行首，与参考实现 `memcpy(out + 8, strip, 192)` 一致，`A1_PAD_AT_ROW_START` 可一行翻转）。
- `src/epd_drv.c`：`prepare_geom()` 的 A1 分支输出 800×600，`epd_panel_init_a1()` 的 TRES 与窗口随之变成 `(0..799, 0..599)`。
- `src/epd_drv.c`：`epd_write_frame_a1_seq552()` → `epd_write_frame_a1_phys()`，整帧改为单次 `0x10` 连发 **600 行 × 200 B**（可见 552 行 + 补白 48 行）；可见像素的行序与行内 180° 与 R1.2.2 逐字节一致。
- `src/epd_drv.c`：生产局刷 `epd_partial_apply()` 窗口改 800 宽、每行 200 B，补白填 `0x00`（动作位「不动」，不参与波形）；`epd_partial_apply_rect()` 窗口改用 `800 - x - w` 口径、行切片 `8 + x/4`。
- `tools/smoke_page.js`：R1.4.2 断言跟到新窗口/新镜像调用，R1.5.4 断言跟到新 ROI 式子，新增「R1.5.5 A1 控制器画布 800×600 + 32 px 补白 + 600 行整帧」断言（含「旧 `epd_write_frame_a1_seq552` 必须删净」反例）。
- `docs/方案-驱动移植评估与模块化省电路线.md`：新增 §8，记录为什么推翻 §7.1（镜像基准随 RAM 宽度变）、落地内容、与参考的两处有意差异。

### 影响范围与注意事项
- 只影响 A1 屏（`panel=1`）；A0 的隔行映射、`lower_y_base=-1`、`vrot` 语义、刷新 start/poll 与时长窗口、恢复出厂、省电策略均未改动。
- 整帧 SPI 带宽 106 KB → 120 KB（@8 MHz 约 0.13 s），刷新总时长仍由 LUT 相位帧数决定，`/api/info` 的 `rf_ms` 窗口不变。
- 若真机出现整体右移 32 px：把 `A1_PAD_AT_ROW_START` 改成 0（补白落行尾），窗口与行字节不用改。

## [R1.5.4] 2026-12-31 —— 局部快刷支持 PTL 真窗口 ROI；澄清 A1 整帧几何与参考实现等价（Issue #29，未打 Release）

> 未单独发版：`src/version.h` 仍是 R1.5.1。

### 新增

- `src/epd_drv.c`：`epd_partial_apply_rect(x, y, w, h, fn, ctx)` —— 与 `epd_partial_apply()`
  同一套动作位 / 2048 B LUT / 两遍 pass，区别只有「0x83 开的是目标矩形」+「每行只发 `w/4` 字节」。
  窗口换算照搬参考实现 `epd_set_visible_window()` 的镜像 PTL：
  `玻璃 [x, x+w) -> RAM [768-x-w, 767-x]`，竖直方向沿用整帧已验证映射（玻璃行 g = payload 行 551-g）。
  240×120 的窗数据量 7.2 KB（整屏 106 KB），SPI 时间约 0.11 s -> 0.01 s，驱动也只发生在窗内。
- `src/epd_drv.c`：`epd_partial_rect_selftest(x,y,w,h,invert)` —— 在矩形里铺纯黑（invert 铺纯白），
  这是唯一能**一眼**判断窗口位置是否严丝合缝的证据。
- `src/frame.c/h`：`frame_partial_roi_selftest()`，与刷屏/清残影共用帧锁 + `power_busy`。
- `src/main.c`：`GET /api/ptest?roi=x,y,w,h`（x/w 必须 4 的倍数、不得越界，非法参数退回整屏窗并回显）。

### 修改

- `src/main.c`：`/api/ptest` 回显区分 `OK ROI x,y,wxh f=N` 与 `OK PARTIAL rot=R f=N`。

### 重要结论（不是改动，是查证结果）

- **A1 整帧不需要改成 800×600 补白帧。** 参考实现里 `EPD_PHYS_X_OFFSET=32` 的补白是**传送序列**
  上的偏移；在本仓已验证的映射下（传送字节 i ↔ 玻璃列 4i，RAM 与玻璃镜像）它落在 RAM 768..799，
  也就是**玻璃之外的 32 列**。本仓 768 宽窗口无补白的整帧与它画出来的是同一张图；
  强行改成「先补 32 px 再发」反而会让可见图像整体平移 32 px。参考实现的 ROI 公式
  `x0 = PHYS_W - XOFF - x - w` 在 x=0,w=768 时正好等于 0，也印证了这一点。
- 因此本轮**不动** `epd_write_frame_a1_seq552()`、不动 TRES/整屏窗、不动 A0 与 `vrot`：
  生产路径与 R1.5.2 逐字节一致，零回归风险；ROI 只作为可选能力由 `/api/ptest?roi=` 触发。

### 影响范围与注意事项

- 生产路径（传图、轮播、清残影、番茄钟局刷、恢复出厂）代码与行为均未改变。
- ROI 的**位置正确性只能人眼确认**：调 `/api/ptest?roi=24,24,240,120` 应看到一块 (24,24) 起、
  240×120 的纯黑矩形，再调一次变纯白；矩形错位/变形说明窗口轴向不对，此时不要把它接进业务链路。
- ROI 只在 A1 画像、`vrot` 关闭时可用；A0 与 `vrot` 档返回 -1。
- **真机验证状态（R1.5.4 提交时）**：设备已进深睡、USB CDC 下线（`VID_303A` 不在系统里），
  本轮只做了门禁 + 六套 env 构建，**未刷机**。因默认路径一行未改，风险面只在 `/api/ptest?roi=`；
  设备唤醒后按 PR #30 的清单补验（整帧应与之前完全一致；`?roi=24,24,240,120` 应出现严丝合缝的黑矩形）。

### 涉及文件

`src/epd_drv.c`、`src/epd_drv.h`、`src/frame.c`、`src/frame.h`、`src/main.c`、
`docs/方案-驱动移植评估与模块化省电路线.md`

---

## [R1.5.3] 2026-12-31 —— 修 `settings` 配置回显少传实参（INFO 日志一开就 Load access fault，Issue #23，未打 Release）

> 未单独发版：`src/version.h` 仍是 R1.5.1。

### 修复

- `src/settings.c`：`remote mode=%u url='%s' slot=%d` 这条回显只传了 2 个实参
  （`%u` 吃掉了 `remote_url` 指针，`%s` 吃掉了 `remote_slot` 的整数值；`remote_slot == 0xFF`
  时正好是 `-1` → `vfprintf` 解引用 `0xffffffff`）。补上 `s_cfg.remote_mode`。
  `CONFIG_LOG_MAXIMUM_LEVEL=1` 时这条整条被裁掉，编译器不会报，所以这颗雷一直埋着；
  把日志放开到 INFO 就是**每次上电**必崩（`MCAUSE 0x5` / `MTVAL 0xffffffff` / `RA` 落在 `vfprintf`）。

### 新增

- `tools/check_logargs.py`：扫 `src/**/*.c` 的全部 `ESP_LOGx` 调用，数格式串转换符与实参个数，
  不一致即失败（修前全仓仅报 `src/settings.c:188`，修后 PASS）。这是「INFO 日志可用」的最小门禁——
  这类错误在日志被编译裁掉时完全不可见，只能靠源码层校验兜住。

### 影响范围与注意事项

- 只改一条日志的实参，不改任何行为/帧契约/分区；出厂构建（ERROR 级）二进制仅因格式串变化而不同。
- 修后 `CONFIG_LOG_DEFAULT_LEVEL=3` 的真机构建可正常启动，排障时必须的 INFO 日志（驱动刷新时长、
  WiFi/网络、设置回显）全部可见，方案文档 §3.6 想要的路子重新可用。

### 涉及文件

`src/settings.c`、`tools/check_logargs.py`、`docs/方案-驱动移植评估与模块化省电路线.md`

---

## [R1.5.2] 2026-12-31 —— 刷屏改 start/poll 两段式 + 波形时长校验（Issue #26，未打 Release）

> 未单独发版：`src/version.h` 仍是 R1.5.1。

### 修改

- `src/epd_drv.c`：整屏刷新的「等 BUSY」由 10 ms 轮询死等拆成两段——
  `epd_refresh_begin()`（下发 `0x12` + 等下降沿 ≤2 s，判据沿用 R1.4.2 的
  「先等下降沿再等释放」）+ `epd_refresh_poll()`（`0` 仍在驱动 / `1` 完成 / `-1` 超时）。
  `epd_cycle()` 与 `epd_partial_apply()` 两条路径都改用它，调用方每轮 `vTaskDelay`
  让出 CPU，刷屏那 15 s 不再独占一个 while 循环。计时起点仍是 `0x12` 下发时刻，
  语义与 R1.4.2 完全一致。超时路径补 `0x02` 断电，避免面板挂在通电态。
- 删除无调用点的 `epd_wait_drive()`（判据已并入 `epd_wait_edge()` + poll）。

### 新增

- 波形时长校验（告警模式，先收数据）：局部快刷期望值按 LUT 帧数算
  （18 帧 ≈ 151 ms，区间 `[nominal/2, nominal*3+200]`）——LUT 没装上时控制器会退回
  OTP 整波形，时长从 ~150 ms 跳到秒级；整屏 A1 `8000..40000 ms`（真机实测 14.7 s）、
  A0 `5000..30000 ms`。越界只 `LOGW` 不判失败，计数进 `epd_refresh_stats()`。
- `/api/info` 增 `rf_ms` / `rf_expect` / `rf_kind` / `rf_warn` 四个字段（缓冲 800 → 896 B）。

### 影响范围与注意事项

- 帧契约 `api = 2`、分区表、页面均未改动；A0 整帧路径零改动。
- **不动几何**：整屏仍是 TRES 768×600 + 窗口 (0..767, 0..551) + 单次 `0x10` 连发 552 行。
  800×600 画像与 PTL 真窗口 ROI 需要「看屏」验收，另开 Issue（判定见方案文档 §3.8）。

### 涉及文件

`src/epd_drv.c`、`src/epd_drv.h`、`src/main.c`、`docs/方案-驱动移植评估与模块化省电路线.md`

---

## [R1.5.1-2] 2026-12-31 —— 恢复出厂不再把屏型打回 A0（Issue #24，未打 Release）

> 未单独发版：`src/version.h` 仍是 R1.5.1。

### 修复
- 长按 20 s 恢复出厂后 `panel` 被打回 `DEFAULTS.panel`（A0），A1 屏设备随即花屏，`/api/ptest` 局刷自检返回 `-1`（局部快刷只对 A1 开放）。真机实测（board_new + A1 屏）：复位前 `panel profile: A1 ... linear write` / `partial selftest -> 0`；复位后 `panel profile: A0 ... interleaved write` / `partial selftest -> -1`。
- `settings_factory_reset()` 改为保留「描述硬件」的两项：`panel`（屏型 A0/A1）与 `vrot`（装配方向），并立刻写回 NVS；其余键仍全部擦除回默认。与 `settings_reset_for_upgrade()` 里既有的同一条原则一致。

### 影响范围与注意事项
- 「恢复出厂」语义收窄：屏型、翻转不再清空。全新设备（NVS 无 `panel` 键）行为不变，仍是 `DEFAULTS.panel = A0` + 首次引导里选屏型。
- 已经恢复出厂过、当前处于 A0 的 A1 设备本版**不会自动纠正**，需在页面「设备设置 → 屏幕」改回 A1 一次。
- 帧契约 `api = 2`、分区表、页面均未改动。

### 涉及文件
- 固件：`src/settings.c`
- 文档：`docs/CHANGELOG.md`

---

## [R1.5.1-1] 2026-12-30 —— 动作层模块化 + PM 省电（Issue #21 阶段一，未打 Release）

> 未单独发版：`src/version.h` 仍是 R1.5.1，发版时再统一升号、重跑页面流水线与打包。

### 新增
- `src/actions.c` / `src/actions.h`：设备动作层。把 `frame_task`、`display_task`、`carousel_show/next`、`button_task`、`idle_monitor_task`、唤醒来源记录与 UI 事件队列从 `main.c` 搬出，对外只暴露 `actions_set_wake()` / `actions_wake*()` / `actions_queue_init()` / `actions_post_next()` / `actions_post_show()` / `actions_start_*_task()`。`actions.c` 不 include 任何 httpd 头：HTTP 层只能投事件，不能直接刷屏。
- `src/power_policy.c` / `.h`：省电策略层。`esp_pm_configure()` 下发 CPU DFS（80/160 MHz）、`esp_wifi_set_ps(WIFI_PS_MIN_MODEM)` 显式设 WiFi 省电；编译期未开 `CONFIG_PM_ENABLE` 时降级为空操作。
- `docs/方案-驱动移植评估与模块化省电路线.md`：三家同屏驱动的对比与选定（moink / MoInk_CH591D / panyihang/3.98Inch-ESP32C3-EPD）、模块化路线、省电审计与真机验证清单。

### 修改
- `src/main.c`：1750 → 1451 行，只剩装配 + HTTP 路由；唤醒来源统一走 `actions_wake()`，队列改 `actions_post_*()`。
- `src/CMakeLists.txt`：`MOINK_SRCS` 增加 `actions.c` `power_policy.c`。
- `sdkconfig.moink` + `sdkconfig.defaults`：同步打开 `CONFIG_PM_ENABLE=y`（两份必须一起改）；自动 light sleep 仍关闭（`power_policy.c` 的 `MOINK_PM_LIGHT_SLEEP=0`），等真机验证后再开。
- `tools/smoke_page.js`：固件侧断言改为查「装配 + 动作 + 省电」三文件合并视图，断言条件未放松。
- `src/power_policy.c`：`[pm]` / `[wifi]` 状态改用 `ESP_LOGE` 输出。本工程默认日志级别是 ERROR
  （`CONFIG_LOG_DEFAULT_LEVEL=1`），`[hw]` / `[heap]` / `[pwr]` 这批开机诊断线都走 E，
  省电状态必须同样可见，否则插上 USB 串口看不出 PM 到底开没开。

### 影响范围与注意事项
- 行为按 R1.5.1 等价搬迁：按键单击/双击/20 s 长按、定时唤醒自动切图与 `power_auto_work_done()` 时序、老排线电池供电禁睡、任务启动顺序均未改。
- 帧契约 `api = 2`、分区表、页面均未改动。
- 首轮真机实测（2026-12-31，board_new + COM29）已通过：PM/DFS 与 WiFi PS 生效、连续 3 次复位一致、
  312 s 长稳堆不漂移，与 main 基线 A/B 差在 ±2 KB 噪声内；详见方案文档 §3.6。仍待覆盖（需 HTTP/按键）：
  局刷画面、20 s 长按、空闲回睡与定时唤醒（本机 `sleep_s=0` 不回睡）。
- 新增功耗相关行为需真机复测：`/api/info` 的 `heap` 量级、20 s 长按计时、老排线 200 ms USB 轮询、定时唤醒回睡。清单见新方案文档 §3.5。
- 未做：屏幕驱动几何标准化的实际改动（800×600 + x=32 + PTL ROI），需真机在场，另开 Issue。

### 涉及文件
- 固件：`src/actions.c`、`src/actions.h`、`src/power_policy.c`、`src/power_policy.h`、`src/main.c`、`src/CMakeLists.txt`、`sdkconfig.moink`、`sdkconfig.defaults`
- 工具 / 文档：`tools/smoke_page.js`、`docs/CHANGELOG.md`、`docs/方案-驱动移植评估与模块化省电路线.md`

---

## [R1.5.1] 2026-12-29 —— 合并 PR #20（负号位置）

### 合并 PR
- PR #20（@sesame-foxes）：温度负号位置过低（`draw_utf8()` 里 `'-'` 画在 `baseline_y - h/14`，大字号下贴着数字底部像下划线）。改为 `baseline_y - h*3/8`，细横中心距基线约 0.33h，贴近数字墨迹中心（按字库轮廓实测约 0.31h，原值仅 0.07h）；天气 A 海报 / B 数据卡 / C 三日的零下温度与 `"--"` 占位一并生效。
- 同步补齐：`manual_canvas_number_midline()` 用同一偏移（原先仍是 `em_h/14`）；`tools/preview_templates.py` 主机预览同源改 `em_h * 3 // 8`；`tools/smoke_page.js` 增加 PR #20 断言。

### 涉及文件
- 固件：`src/manual_canvas.c`、`src/version.h`、`src/index_html.h`
- 工具 / 文档：`tools/preview_templates.py`、`tools/smoke_page.js`、`docs/CHANGELOG.md`、`README.md`、`docs/`

### 影响范围与注意事项
- 仅竖直位置调整，字宽 / 步进 / 排版坐标不变；分区表与 `api = 2` 不变。R1.5.0 已发布镜像不含本修复，R1.5.1 起包含。

---

## [R1.5.0] 2026-12-28 —— 硬件变体编译期固定（六类硬件版本）

### 新增
- 六类硬件版本在固件生成阶段固定：`platformio.ini` 拆 6 个 env（`moink_fly` 飞线版 / `moink_fpc_old` 免飞线 FPC 老排线 / `moink_fpc_new` 免飞线 FPC 新排线，含 CH213K / `moink_fpc_dec` FPC 12月改版，含 CH213K，**GPIO1/GPIO2 互换：唤醒 GPIO2、自锁 GPIO1** / `moink_board_old` 老整合板 / `moink_board_new` 新整合板，2026-12-24 改板）；`src/board_variant.h` 提供 `MOINK_HW_ID / MOINK_HW_NAME / MOINK_HAS_SELF_LOCK / MOINK_HAS_SYSTEM_LED / MOINK_HAS_KEY_LED / MOINK_FPC_OLD / MOINK_PIN_*`。
- FPC 12月改版（`fpc_dec`）：2026-12 改版（立创 `oshwhub.com/atunverse/project_vsdyxtvl`）；带 CH213K 反向阻断，自锁与休眠策略同 FPC 新排线；GPIO1/GPIO2 互换 —— 唤醒键接 GPIO2、自锁/电源保持接 GPIO1；其余引脚（SCK7/MOSI10/CS6/DC5/RST4/BUSY3/ADC0）同 FPC 排线。
- 新整合板：去掉开机自锁，插电即开机；按键改为原 IO1（10K 上拉到 3.3V、按下接地），原自锁 IO2 改为系统 LED（3.3V-5.1k-LED-IO2，低电平点亮）。`src/status_led.c` 做状态指示：开机闪 2 下、有活动时约 6.7 Hz 闪烁、空闲 600 ms 熄灭、深睡/重启前熄灭。
- 一包多版本：`tools/package_bins.py <tag>` 为 5 个变体各生成 `moink_<tag>_<hw>_app.bin` / `moink_<tag>_<hw>_merged.bin` 并同步 `flash_kit/`；刷机脚本 `flash_on_pc.py` / `flash_moink.py` 新增 `--hw` 与交互菜单选硬件版本，解析新命名并兼容旧命名。
- OTA 硬件变体校验：镜像写入 `MOINK_HW_VARIANT:<hw>`，上传前按块扫描校验，不匹配返回 `400 wrong hardware variant`（页面提示硬件版本不匹配）。

### 许可证
- 项目许可证确定为 **GNU GPL-3.0**：新增根目录 `LICENSE`、`THIRD_PARTY_NOTICES.md`、`licenses/OFL-1.1.txt`、`licenses/InkSight-MIT.txt`；README 许可与致谢段同步。

### 合并 PR
- PR #19（@sesame-foxes）：自动唤醒支持「自定义…」间隔（1–1440 分钟，按分钟提交秒）；合并时适配 R1.5.0，去掉已移除的 `lineNew` / `line_v`，保留只读硬件版本与无自锁逻辑。
- PR #18（@AXIRYYYY）：按键按下反馈灯；适配硬件变体——仅飞线版（SuperMini）用 GPIO8 板载蓝灯（`MOINK_HAS_KEY_LED=1`，按下 / 唤醒闪 100 ms），新整合板复用 GPIO2 系统 LED（`status_led_key_flash()`），FPC 老/新排线、老整合板无 LED 不占脚；不把 GPIO8 当所有板子的灯。

### 修改
- 运行时不再选择 GPIO：删除页面「GPIO」设置面板、首次引导「硬件接法」步（引导改为 屏型 → WiFi 两步）以及 `gpio_preset / p_adc..p_busy / line_v` 的读写；`/api/info`、`/api/settings` 增只读 `hw`、`has_lock`；设备信息显示只读「硬件版本」。
- 无自锁硬件（飞线版 / 新整合板）：超时动作只保留深睡（页面隐藏「关机」，旧 NVS 的 `off` 归为 `sleep`）；`power_restart()` 改走 `esp_restart()`。
- 旧 NVS 键 `gpio_preset / p_adc..p_busy / line_v` 在升级时清理并忽略。

### 修复
- **软重启被误判为定时唤醒（Issue #15 补充）**：有自锁硬件用 100 ms 定时深睡模拟软重启，醒来 `s_wake_src` 恒为 `TIMER`；即使 `sleep_s != 0`（如 300 / 600 s）仍会开启 `auto_wake`，导致 180 s 被强制深睡、软重启自动切下一张图、刷完立即回睡。新增 RTC 魔数 `s_soft_restart_magic`：`power_restart()` 写入、`app_main` 用 `power_take_soft_restart()` 取走后强制 `WAKE_SRC_POWER_ON` / `s_wake_bits=0`；`sleep_s != 0` 条件保留作二重保险。

### 涉及文件
- 固件：`src/board_variant.h`、`src/status_led.c/.h`、`src/settings.c/.h`、`src/power.c/.h`、`src/main.c`、`src/ota_web.c`、`src/CMakeLists.txt`、`src/version.h`
- 页面：`page/src/02-body.html`、`20-state.js`、`60-device.js`、`61-ota.js`、`69-onboard.js`、`page/index.dev.html`、`page/index.html`、`src/index_html.h`
- 工具 / 文档：`platformio.ini`、`tools/package_bins.py`、`tools/flash_moink.py`、`flash_kit/flash_on_pc.py`、`tools/smoke_page.js`、`flash_kit/使用说明.txt`、`README.md` 与 `docs/`

### 影响范围与注意事项
- `api` 仍为 2；分区表未变。
- 6 个变体固件不能互刷（OTA 按硬件变体拒绝）；USB 刷机必须先选对硬件版本，刷错会导致按键/自锁/LED 行为不符。特别注意 FPC 12月改版（`fpc_dec`）与 FPC 老 / 新排线的 GPIO1/GPIO2 互换。
- 旧 GPIO NVS 键被清理；若回退到 R1.4.4 及更早固件，需要重新在旧页面选接法。

---

## [R1.4.4] 2026-12-25 —— 修复版（合并社区 PR #14 / #16，含 R1.4.3-2 全部内容）

### 修复
- **上下颠倒（`vrot`）对看板等设备端自渲染模板无效**（PR #14，`src/ui.c` `emit_strip()`）：画图时按 `vrot` 再转 90° / 270°，写屏层 `epd_set_vrot()` 又整帧翻 180°，两次相抵。改为 `emit_strip()` 固定 `ROTATION_270`、不再读 `vrot`，旋转统一由写屏层生效。照片 / 上传帧路径不变。
- **休眠设为「不休眠」（`sleep_s=0`）时软重启 3 分钟后被强制深睡**（PR #16，`src/main.c`）：`power_restart()` 用 100 ms 定时深睡唤醒模拟复位，醒来 `s_wake_src == TIMER`，原代码无条件 `power_set_auto_wake(true)`，使 `power_should_sleep()` 把 `limit=0` 改写成 180 s 窗口。改为仅 `sleep_s != 0` 时开启自动唤醒档；`sleep_s != 0` 的睡眠 / 定时唤醒行为不变。

### 修改
- 文档同步：`docs/CONTRACT.md`（§3 `vrot` 只由写屏层翻转、§7 软重启与自动唤醒档、§9.2 画布固定 `ROTATION_270`）、`docs/ARCHITECTURE.md`、`docs/自定义开发指南.md`。
- 关闭过时 PR #9（基于 R1.4.0 / R1.4.1 旧快照，含页面热更时代产物与固件内置 HEIC 解码，与当前架构冲突）。

### 涉及文件
`src/ui.c`、`src/main.c`、`src/version.h`、`src/index_html.h`、`page/index.dev.html`、`page/index.html`、`docs/CONTRACT.md`、`docs/ARCHITECTURE.md`、`docs/自定义开发指南.md`、`docs/CHANGELOG.md`、`flash_kit/使用说明.txt`、`README.md`。

### 影响范围与注意事项
- 编译：Flash 83.1%（1,198,118 B）/ RAM 24.8%（81,148 B）；`api = 2`、分区表、NVS 键、页面功能均无变动（仅版本号随构建刷新）。
- 页面按新版本号重建并重新固化 `src/index_html.h`；发布三件套 `MoInk-FlashKit-R1.4.4.zip` / `moink_R1.4.4_merged.bin` / `moink_R1.4.4_app.bin`，新建 tag `R1.4.4` 并发布 Release。

---

## [R1.4.3-2] 2026-12-07 —— R1.4.3 第二版（替换 release 附件：页面修正 + 开机取天气）

> 注意：本编号与 2026-12-06 的开发批 `[R1.4.3-2]`（条带渲染）同名不同内容；本节是 2026-12-07 重新出包、替换 tag `R1.4.3` 全部附件的版本。固件 `MOINK_VERSION = "R1.4.3-2"`，`api` 仍为 2，分区表不变。

### 修复
- **「上传并刷新屏幕」按钮只剩一行纯文字**、没有图标和副标题，和「保存」面板另外三颗按钮对不上：`page/src/50-ui.js` 用 `goEl.textContent = (MODE === 2) ? "刷到屏幕" : "打印到屏幕"` 覆盖了整个 `.act` 结构（`.ic` 图标 + `.tx` 标题/副标题）。看板态「保存」入口本来隐藏，这行没有生效场景，删除；恢复按钮自带文案「上传并刷新屏幕 / 不占图库槽位，适合临时换图」。（拍立得、便签共用该面板，两边同时恢复）
- **看板「节奏」勾选框与间隔下拉自相矛盾**（选了时间还要再勾「按间隔自动换页」，选「不自动换页」时勾选框却还在）：删除勾选框与只供它使用的状态位/联动监听，语义改为 **间隔 0 = 不自动换页、选任何时间 = 开启**。
  - `45-screen.js`：`fill()` 按 `screen.auto` 决定显示（固件 `screen_configure()` 会把 0 夹到 5，不能直接回填 `min`）；`payload()` 的 `auto` 由 `tplMin` 推导。
  - 「保存设置」从「操作」搬到「节奏」块末尾（间隔 / 城市 / **保存设置**），状态反馈同时写按钮下的 `#tplMsg`（无消息隐藏）与「操作」里的 `#tplState`；「操作」只留 校时 / 取天气 / 立即刷到屏上。
- **开机连上 WiFi 后不会自动取一次天气**（拍立得 / 便签模式打开页面永远显示「还没取到」）：复用页面「取天气」的 `wx_task`，增加等待参数——页面点击传 0（立即取，行为不变），开机传 `20000`（等 STA 建链最多 20 s，时间未校先对时 8 s，再取）。只在非按键唤醒、看板节奏关闭、`net_on=1` 且保存过 WiFi 时从 `app_main` 创建；不另开任务、不另算栈。

### 修改
- 版本号定为 `R1.4.3-2`；页面重建、`src/index_html.h` 重新固化并重新编译。
- 替换 release 附件并删除旧件：`MoInk-FlashKit-R1.4.3-2.zip`（1,627,739 B）、`moink_R1.4.3-2_merged.bin`（1,264,384 B）、`moink_R1.4.3-2_app.bin`（1,198,848 B）；`flash_kit/` 只保留 -2 两个 bin（`package_bins.py` 自动清理旧 bin）。

### 涉及文件
`page/src/50-ui.js`、`page/src/45-screen.js`、`page/src/02-body.html`、`page/index.dev.html`、`page/index.html`、`src/index_html.h`、`src/main.c`、`src/version.h`、`tools/smoke_page.js`、`flash_kit/使用说明.txt`。

### 影响范围与注意事项
- `api = 2`、分区表、NVS 键均无变动；可从 R1.4.3 / R1.4.1 网页 OTA 或用整包线刷（保留设置选「只刷固件」）。
- 编译：Flash 83.1%（1,198,124 B）/ RAM 24.8%（81,148 B）；`tools/smoke_page.js` ALL PASS。
- 页面内嵌在固件里：必须重新编译并刷机才可见，无页面热更。

---

## [R1.4.3] 2026-12-07 —— 正式版（自 R1.4.1 起的累计批次合并发布）

把 R1.4.3-1 ~ -20 这一整条本地批次合并成正式版。要点见 `MoInk-FlashKit-R1.4.3.zip`
里的《使用说明.txt》，这里只记本版最后一步（-20）的改动与发布口径。

**-20：体感温度 → 穿衣 / 带伞建议（用户选择）**
- 数据源换成本地纯 HTTP 的 itboy 后没有体感，那一格空着没意义：
  改为 `dress_advice()`（温度六档：短袖 / 薄长袖 / 薄外套 / 夹克 / 厚外套 / 羽绒服）
  + `umbrella_advice()`（雨雷→带伞、雪→防滑）。
- 天气 A 海报：左格由「体感 4°」改为穿衣建议（与 72 px 数字共用中线 460、字号 64，
  三字以内不越格）；天气描述右侧右对齐挂红色「带伞/防滑」，不与描述重叠。
- 天气 B 数据卡：卡 1 改穿衣；卡 3 标题行兼做提示位（「天气 · 带伞」），不额外占版面。
- 两条建议都是纯规则推导，只用现有数据（温度、天气现象），不猜紫外线 / 空气质量。
- 字库随新词补字：420 → 435 字形（穿衣、短袖、薄长袖、薄外套、夹克、厚外套、
  羽绒服、带伞、防滑）。

**验证**
- 编译 SUCCESS：Flash 83.1%（1,198,050 B）/ RAM 24.8%（81,148 B）。
- `smoke_page.js` ALL PASS、`check_glyphs.py` OK（435/284）、六张预览重出并目检
  （天气 A/B 的穿衣与带伞均不越界）。
- 产物：`moink_R1.4.3_merged.bin`（1,264,304 B）+ `_app.bin`（1,198,768 B）
  + `MoInk-FlashKit-R1.4.3.zip`（1,627,467 B）。

---

## [R1.4.3-19] 2026-12-07 —— 天气链路可诊断 · 补国内纯 HTTP 兜底源

真机现象：WiFi 已连、时间有效、heap 充裕，取天气仍在 3~6 秒内快速失败且从未拿到数据。

**排查（全部走 HTTP 接口，不碰串口）**
- `/api/info`、`/api/net`、`/api/time` 全绿：`sta_connected:true`、rssi −41、`time_ok:true`、
  heap 113 KB → 联网、对时、内存三个方向排除。
- 绕过本机代理直连测试（设备不走代理）：`uapis.cn` 200/158 ms；
  `api.open-meteo.com`、`ip-api.com` 连接建立后 5 s 回空 —— **兜底源在用户这条网络上不可达**。
  于是 uapis 一路出问题就彻底没有数据。

**改动**
1. `src/uapis_ca.h`：之前混进 25 行 `openssl s_client` 输出（"Server certificate"、
   "Verify return code: 20"…），PEM 不干净可能直接导致证书解析失败 → 只保留
   `BEGIN..END` 之间内容（ISRG Root YR，CA:TRUE，2032-09 到期）。
2. 新增兜底源 `t.weather.itboy.net`（纯 HTTP、免 Key、CDN 加速）：城市名 → 中国天气网
   城市码（前缀匹配，18 个常用城市，未知城市默认德阳）；`wendu`/`shidu` 是带引号的
   数字字符串，新增 `json_numstr_after`；forecast 数组字段扁平，按 `high` → `type`
   顺序扫，取明日/后日。该源无体感温度（保持 −1000，界面显示 --）。
   解析算法已用真实响应离线比对：今日霾 / 明日 16℃ 阴 / 后日 13℃ 阴，与 API 真值一致。
3. 三路链：uapis（HTTPS，字段最全）→ itboy（纯 HTTP，国内稳）→ Open-Meteo（海外）。
4. `/api/weather` 增诊断字段 `src`（本次成功的源）/`err`/`eno`（errno 或 HTTP 状态码）
   /`note`（停在哪个源哪一步）—— 以后没串口也能一眼定位。
5. 页面「取天气」任务栈 6144→8192（C3 上 TLS 握手余量）。
6. 字库门禁两处口径修正：`check_glyphs.py` 与 `gen_font.py` 先剥 C 注释再扫字面量
   （注释里孤立的引号会让正则跨行配对，把整段注释中文当成字符串，误报「；」「℃」缺字）。
   字库随城市名/「冰雹/沙尘」补字：407→420 字形。

**验证**
- 编译 SUCCESS：Flash 82.7%（1,192,220 B）/ RAM 24.8%（81,148 B，+8 KB 任务栈）。
- smoke_page.js ALL PASS、check_glyphs.py OK（420/271）、六张预览重出。
- 产物：`moink_R1.4.3-19_merged.bin`（1,258,480 B）+ `_app.bin`。

---

## [R1.4.3-18] 2026-12-07 —— 天气主源换 uapis.cn（钉根证书）· 按键唤醒不重绘不重置节奏

**改动范围**：固件（netdata.c / uapis_ca.h / power.c / main.c / screen.c）。

### 天气换源（Open-Meteo 在用户网络下反复拉不到）
- 主源改 **uapis.cn**（国内直连、免 Key）：`GET /api/v1/misc/weather?extended=true&forecast=true`，
  city 可空（按出口 IP 自动定位）。extended 给体感，forecast 给明日/后日。
- 只用 HTTPS：**钉 Let's Encrypt 根证书 ISRG Root YR**（`src/uapis_ca.h`，2026-12-07 从
  uapis.cn:443 链上取出，有效到 2032-09），替代整包证书库（省 ~60 KB Flash）。
  中间证书每 90 天轮换不影响钉根。
- 中文天气文本按关键字映射枚举（雷/雪/雨/雾霾/阴/云/晴），摘要用 ASCII 英文（字库安全）。
- 失败自动回落 **Open-Meteo**（纯 http），保留地理编码 / IP 定位逻辑。
- 响应缓冲 1280 → 4096（uapis 带 7 天预报约 2.6 KB）；`http_text_ex()` 支持 cert_pem。

### 按键唤醒（用户反馈：手动唤醒立即刷新 → WiFi 未连上刷成「等待更新」）
- 按键唤醒**跳过 screen_boot**：保留上一帧，不重绘。
- **不重置节奏**：用 `esp_rtc_get_time_us()`（跨深睡不停）记下一次刷新的绝对档期，
  按键唤醒回睡时按「剩余档期」挂定时器，手动唤醒不再把节奏整体推后；
  改间隔（看板节奏 / 设备设置 wake_s）时旧档期作废。
- 定时唤醒 / 上电复位照旧渲染。

### 验证
- page/build.py PASS；编译 SUCCESS：Flash 82.3%（1,186,672 B）/ RAM 24.7%。
- 产物 moink_R1.4.3-18_merged.bin（1,252,928 B）。**未刷机**。

---

## [R1.4.3-13] 2026-12-06 —— 看板导航去重 · 操作面板统一 UI · 天气源换 Open-Meteo

**改动范围**：固件（netdata.c / weather_client.h）+ 控制页（50-ui / 45-screen / 02-body）。

### 天气源（wttr.in → Open-Meteo，固件级重写）
- wttr.in 国内经常超时/取不到（真机复现）。换 **Open-Meteo**：免 Key、免注册、
  非商业免费，纯 http 直连（实测 200，免证书包）。
- 定坐标：填了城市 → `geocoding-api.open-meteo.com`（UTF-8 百分号编码 + 坐标缓存）；
  没填城市 → `ip-api.com` 按设备网络出口 IP 定位（失败兜底德阳坐标）。
- `/v1/forecast` 的 `current` 块解析 温度/湿度/体感/WMO 天气码；码值映射回
  `weather_condition_t` 枚举；摘要改为 ASCII 英文（字库 95 个 ASCII 全覆盖）。
- `http_text()` 改**循环读**（旧单次 read 撑不满 >512B 响应）；响应缓冲改
  **静态 1280B**（不压任务栈）；`netdata_weather_fetch()` 加**互斥锁**
  （main.c 轮询任务与 screen.c 刷屏流程会并发取天气）。

### 看板页（用户截图点名四条）
1. 看板态收起面板内 l2/l3 胶囊行 —— 与底栏四栏重复（「这一截和上面重复了」），
   导航全走底栏 gotoLvl。
2. 操作面板改 **.act 操作行**（图标+标题+一行描述，与「保存」面板同款 UI）。
3. 去掉「竖屏 552×768…别反复点」说教式长提示。
4. 操作反馈配色统一 **savestate 胶囊**（✓→ok / ✗→err / 其余 busy 灰）；
   时间/天气数据状态拆到独立 `tplData` 元素，不再与 say() 互相覆盖
   （R1.4.3-12 埋雷：say 与 state 写同一个 tplState）。

### 验证
- page/build.py PASS、smoke_page.js ALL PASS。
- 编译 SUCCESS：Flash 81.9%（1,181,414 B）/ RAM 23.9%（+1280B 静态缓冲 + 互斥锁）。
- 产物 moink_R1.4.3-13_merged.bin（1,247,648 B）。**未刷机，待整合板流程**。

---

## [R1.4.3-11] 2026-12-06 —— 换思源黑体 · 书脊式英文 · 黄色回归与配色

### 用户四条
1. 月历两位数日期（20/30）红块会不会有问题？2. 台历 DEC 字母换个方向；
3. 页面没有黄色了，虚线/实线框里要黄底，重新加色彩设计感；4. 字体矮胖太方，换思源黑体。

### 结论与修复
1. **两位数红块**：实测 20/30 badge 58×48、R_S=12 圆角正常、数字居中、与相邻格
   不重叠 —— **无需改动**（固件与预览同一公式）。
2. **书脊式英文**：新增 `draw_glyph_rot90_cw()`（固件）/ `draw_glyph_rot90_cw()`
   （预览）—— 每个字母顺时针转 90°，逐像素逆映射采样（与印章同一思路），
   轴心用 FONT_PTS 的 y 极值反推；分隔点与 DEC 改**红色**。台历A / 极简C 同步。
3. **黄色回归**：真因是**预览脚本 `round_rect` 用 WHITE 空心填充**，把台历黄底
   整个擦掉（固件描边本就不碰内部）—— 预览改描边不碰内部后黄底回来了。
   配色补强：天气数据卡 2×2 实线框改**黄底黑描边**（固件+预览）；月历周末
   两列加**淡黄竖条**（六/日红字压在黄条上）。布局零变动。
4. **思源黑体**：`fonts/SourceHanSansCN-Medium.otf`（官方 SubsetOTF CN）。
   gen_font.py 新增 `--font` 覆盖参数，374 字形全量重抽，字库源 258→284 KB。
   **追加（用户复看反馈「太宽/矮胖/不要拉伸」）**：根因不是拉伸，是 em 盒定义 ——
   思源 hhea 行高盒 1160/-288（EM=1448，含行距留白），汉字 ink 只占 em 高 69%
   而宽度占满 → 宽高比 1.38 严重矮胖。gen_font.py 改用**设计方框比例固定 em 盒**
   ASC=940 / DSC=-232（EM=1172，ink 占比与旧 HarmonyOS 基线一致）：
   同字号版面零变化、汉字恢复方框、纯统一缩放零变形。
   **再追加（仍觉矮胖）**：字面比例实测已方正（0.88~1.05），真正来源是 **Bold 字重
   笔画挤满字面、字内白空间过小**。三档对比（Bold/Medium/Regular）后改用
   **Medium** —— V5 稿正文即 400/500 字重，观感一致；Bold.otf/Regular.otf 留档
   fonts/ 备随时切换（gen_font.py --font）。

### 验证
- 六张预览重出并目检（彩色）：台历黄底回归、书脊式 DEC、周末黄条、黄底数据卡、
  思源黑体字形；两位数红块专项测试（D.day=20/30）通过。
- smoke_page.js ALL PASS、check_glyphs.py OK（374/216）。
- 版本三处同步：version.h → page/build.py → make_index_header.py（R1.4.3-11）。
- **未编译**：等用户确认后打包。

### 追加（同日第二批反馈）
5. **每日一句**（台历A）：宜/忌整组移除 → 红短条(72×14 R7) + 一行 48px 大字，
   语料池 16 条按 `tm_yday % 16` 轮换（全天稳定，样式同 V5 稿
   「星期五 · 今天也在认真生活」）。字库 374→407 字形（+33 句语录字，
   -31 个不再使用的宜忌字），源 311 KB。
6. **天气B 数据卡重叠修复**：`cy={318,438}` + 高 124 → 上下两排卡**重叠 4px**
   （318+124=442 > 438，用户截图红框）。改 `cy={306,436}` + 高 118：
   306+118+12+118=554 < DIV_Y(560)；固件+预览同步，目检四卡分离。

## [R1.4.3-10] 2026-12-06 —— 看板反馈四条：虚线四角 / 宜忌水平居中 / 竖排月名列 / 预览圆角

### 问题（用户 5 张截图）
1. 虚线框右上、左下大段断线；2. 宜/忌方块内文字没有左右居中；3. 日历"今天"
红块是直角；4. 竖排月名「十二月」与英文 DEC 混排不协调。

### 根因与修复
1. **虚线（固件 + 预览同病同修）**：draw_dashed_round_rect 的路径映射有两处
   硬伤 —— 右上角弧的圆心写成了左上角的 `x+r`（整段弧画到别处，真右上角
   完全空白）；底边起点 `x+w-1-t` 偏移一个 r（左下角前缺一条直边）。
   8 段路径（4 直边 + 4 弧）全部绕正确圆心重排，`per = 2*top+2*side+4*arc`
   与分段严格一致，首尾闭合。
2. **宜/忌水平居中**：R1.4.3-9 只修了上下（em 中线）；左右仍是固定
   `MARGIN+8` 左对齐。新增 `ink_centered_x()`（固件）/ `ink_centered_x()`
   （预览）按字形 ink 包围盒（x0/w）在 52px 方块内真正水平居中。
3. **竖排月名列**：新增 `draw_month_column()`（固件 + 预览同源）——
   汉字逐字 ink 居中于同一轴线 → 分隔点 → **DEC 逐字母竖排**同轴居中。
   旧版 DEC 是横排字符串挂在竖排月名下面；极简C 固件更是把横排月名
   （~150px）画在 x=464 直接溢出画布被裁 —— 固件与预览不一致，一并修掉。
4. **日历圆角**：固件本来就是 `round_rect_fill(R_S)` 圆角；是**预览脚本**
   画成 rect_fill 直角。预览改 round_fill 与固件对齐（设备无需改动）。

### 验证
- 六张预览重出并逐项目检：虚线四角连贯、宜忌方块内居中、月名列
  「十二月 · D-E-C」一条轴线、月历红块圆角。
- smoke_page.js ALL PASS（新增 R1.4.3-10 断言组）、check_glyphs.py OK。
- **未编译**：等用户确认后打包 R1.4.3-10 本地批次。

## [R1.4.3-9] 2026-12-06 —— 字库从头重写为统一矢量（根治基线不齐）

### 问题（用户截图逐条标注）
旧字库是「汉字两档点阵（48/32）+ ASCII 矢量」的双系统。gen_font.py 里汉字
crop(bbox) 后**逐字居中贴进格子**，每个字的基线被各自平移 —— 于是「出」「行」
同词组内基线就不齐；ASCII 又靠经验比例 glyph_box 去凑，永远只能近似。
用户点名：同词组汉字基线、字母/数字/汉字基线、宜忌居中、虚线连贯。

### 重写（不是打补丁）
1. **一个字库**：tools/gen_font.py 重写 —— HarmonyOS Sans SC Bold 的**全部
   374 个字形**（279 汉字 + 95 ASCII）抽成同一套矢量轮廓，存一份
   FONT_PTS/FONT_CONTOURS/FONT_GLYPHS。删除汉字点阵两档与 ASCII 双系统。
2. **一个 em 盒**：UPM=1000 / ASC=928 / DSC=-244（取自 TTF head/hhea），
   所有字形共用。垂直映射只有一条公式：
   `screen_y = row_y + (FONT_Y - FONT_ASC) * h / FONT_EM_H`
   → 基线的屏幕位置恒为 row_y，同字号同行天然对齐；缩放只改 h。
3. **水平按 advance**：每个字形存自身 x0/w 与字体 advance，真实比例，
   数字/字母不再被拉伸；步进统一 adv*h/UPM + 字距。
4. **中线对齐 API**：manual_canvas_text_midline() / number_midline()，
   宜/忌方块文字用 em 中线对齐方块中心（真正居中）；印章改统一逐码位采样，
   修掉原先用 cn[k*3] 取 UTF-8 字节只能取到单字的 bug。
5. **圆角虚线**：draw_dashed_round_rect 沿周长步进，虚线连贯无断点。
6. **预览同步**：preview_templates.py 重写字体层，读同一份矢量字库、
   同一条 em 公式；修掉 grab_ints 误抓注释数字导致 em_h=79 全空白的 bug。

### 验证
- 六张模板逐张目检：词组内汉字基线齐、数字/汉字/字母同行齐、宜忌居中、
  印章双行倾斜、虚线连贯圆角。
- 编译通过：**Flash 80.4%（1,158,878 B，比上版 -26 KB）**、RAM 23.5%；
  smoke_page.js ALL PASS（新增统一字库断言）、check_glyphs.py OK（374 字库 / 216 用字）。
- bin moink_R1.4.3-9_merged.bin（1,225,120 B）已打包，**待真机**。

## [R1.4.3-8] 2026-12-06 —— 重写对齐系统：数字汉字同基线 · 圆角虚线 · 消除压线

### 问题（用户「还是没对齐，不要在错误上继续犯错」）
- 48 px 汉字点阵墨迹实测 y=[3,41]（顶 3 / 底 6 / 墨高 38），而矢量数字画**满整格**
  y=[0,47] —— 同行里数字顶高 3 px、底低 6 px，看起来就是「数字和中文没对齐」。
  32 px 汉字同理（墨迹 y=[2,27]），旧固定比例不适用。

### 修（从根上建统一规则，不是打补丁）
1. **画布加 `glyph_box(h)`**：按字号线性换算内边距（48→顶3底6、32→顶2底4），
   `fill_glyph` / `manual_canvas_glyph_pixel` 都按此落点 —— 矢量字形与点阵汉字共用同一条视觉基线。
2. **一周条重写**：星期汉字与日期数字共用 32 px 行高、同一起点，不再用 36 px 数字。
3. **圆角虚线**：新增 `draw_dashed_round_rect`，沿圆角周长按 dash/gap 画点；日历黄块虚线框不再直角。
4. **天气海报压线**：删掉分隔线上方会压线的「今日」行（信息已在页眉与黄块），
   底部只留周条；体感/湿度标签上移留白。
5. **天气数据卡**：三列标签/数值统一移到分隔线下方 +18 / +58。
6. **宜忌方块**：文字按 32 px 字在 52 px 方块里居中。

### 验证
- 六张预览逐张目检（按用户要求「自己检查」）：无压线、无重叠、同行数字汉字齐、虚线圆角、方块字居中。
- Flash **83.2%（1,200,166 B）**、RAM 23.5%；`smoke_page.js` ALL PASS、`check_glyphs.py` OK。
- bin `moink_R1.4.3-8_merged.bin` 已打包，**待真机**。

## [R1.4.3-7] 2026-12-06 —— 删时钟 · 统一标线字阶 · 全圆角

### 改（用户反馈 + 应用 restrained-minimalism 设计 skill）
1. **删时钟模式**：这版无局刷/快刷，只留天气与日历共六套（日历 A/B/C、天气 A/B/C）。
   页面卡片、下拉、`screen_configure` 上限、固件渲染分支全部同步（编号 7 保留占位但不用）。
2. **统一标线**：新增骨架常量 `HEAD_Y=22 / HEAD_LINE=70 / DIV_Y=560 / FOOT_Y=722`，
   六套模板共用；页眉、底部分隔线、页脚不再各页各写。
3. **统一字阶**：正文 48 / 小字 32 / 数字矢量按高度；同层元素用同一档，
   天气海报「今日 12月6日」改小字避免与周条重叠。
4. **直角改圆角**：画布新增 `manual_canvas_round_rect_fill/round_rect`（只描边不碰内部，
   黄底白底都可用）；黄块 R24、方块/卡片/今日红底 R12、圆角≤2 档，符合
   restrained-minimalism「圆角 ≤3 档且同心」。
5. **连字符修复**：`-` 的 em 高极小，按矢量字形画会成粗黑条 → 文字绘制里特判为固定细横。

### 验证
- 六张预览逐张目检：圆角统一、标线对齐、无压字/重叠/缺字/黑块。
- 编译通过：Flash **82.8%（1,194,402 B）**、RAM 23.5%；`smoke_page.js` ALL PASS
  （断言按新事实改为六套无时钟）、`check_glyphs.py` OK。
- bin `moink_R1.4.3-7_merged.bin` 已打包，**待真机**。

## [R1.4.3-6] 2026-12-06 —— 修数字又窄又细：字形自身 em 框归一

### 问题（真机反馈「数字太窄、没跟汉字对齐、太细」）
根因用数据坐实：字库用**全局 BOX（1147×1111，被空格和最宽字符撑大）**归一化，
而数字自身只有 517×758。于是 264 px 的日历数字实际只画了 **79×180 px**
（应为 180×264），宽度少一半、高度少 1/3、笔画细 1.47 倍 —— 就是用户看到的样子。

### 修
1. `tools/gen_font.py`：每个 ASCII 字形在 `MANUAL_ASCII_GLYPHS[]` 里**多存自身 em 框**
   （x0 / y0 / w / h）。★ 踩坑：y0 必须用**翻转后**的点算（y → by1−y），
   早期存翻转前的 -12，扫描线全跑偏，`0/O` 变成实心方块。
2. `src/manual_canvas.c`：`fill_glyph` / `manual_canvas_glyph_pixel` 改用**自身框**归一，
   按**真实宽高比**绘制（宽度 = h × w/h）。
   ★ 另一个坑：改成「等宽格子」后 I（宽高比 0.20）被拉成方块 —— 必须按真实比例。
3. 步进 `glyph_advance(h, cp)` 按各字形真实宽度 + 字距；数字间不留额外缝。
4. `glyph_w/digits_w`（ui.c）与预览脚本同步按真实宽度算居中；大数字贴黄块底放。
5. 天气页「今日 12月6日」加空格，消除挤字。

### 验证
- 七张模板逐张目检：数字宽粗到位、与汉字同高、字母 I/O/M/O 全部正常、无变形方块。
- 编译通过：Flash **82.9%（1,194,582 B）**、RAM 23.5%；`smoke_page.js` ALL PASS、
  `check_glyphs.py` OK。bin `moink_R1.4.3-6_merged.bin` 已打包，**待真机**。

## [R1.4.3-5] 2026-12-06 —— 按 V5 七套模板重做 · 矢量字母 · 旋转印章

### 改（真机截图 5 条反馈）
1. **数字小 / 没对齐、星期汉字小、小字整体小**：字号再升一档 —— 正文汉字 40→**48 px**、
   小字 24→**32 px**（都 1:1 直出）；日历大数字 216→**264 px 并按字形实际宽度在黄块里居中**。
2. **印章角标**：V5 的 cA-stamp —— 红圆黑边 + **「周日 / SUNDAY」两行** + 整体**倾斜 -12°**。
   用逆旋转逐像素采样（cos/sin 定点），圆、中文、英文一起转，不是「圆不转字转」。
3. **数字和字母不一致**：95 个 ASCII 全部改成与数字同源的**矢量轮廓**（同一份点表 +
   扫描线填充，任意高度笔画一致）。汉字仍是点阵两档。
4. **时钟四格**：去掉反馈不需要的「在线 / 已同步」，改成 **温度 / 天气 / 体感 / 湿度**（真实数据）。
5. **模板按 V5 排七种**：日历 A 台历 / B 月历（竖屏整月网格）/ C 极简大字 /
   天气 A 海报 / B 数据卡 / C 三日 / 时钟。页面卡片同步七张，`data-tpl=1..7`。
6. **联网自动拉取时间天气**：进看板或重查网络时，若已连路由器且时间/天气未取到，页面静默
   触发一次校时 + 天气拉取（固件 screen_task 刷屏时仍会再拉一次）。

### 修
- 字库缺「刻」导致天气 B 卡片「更新时刻」少一个字 → 补进 EXTRA 重生成（check_glyphs OK）。
- 台历/天气页底部一周条压住页脚「在线/更新」→ 周条整体上移。
- 极简页文案压住分隔线 → 文案缩短并改用 32 px 小字。
- 天气 B 卡片标签贴底/溢出 → 标签上移、卡片加高。

### 体积与验证
- Flash **82.8%（1,193,490 B）**、RAM 23.5%；余量约 248 KB。
- `smoke_page.js` ALL PASS（新增 V5 七套 / 印章 / 矢量字母断言）、`check_glyphs.py` OK。
- 七张模板逐张目检（docs/images/preview-*.png），已修掉重叠/压边/缺字。
- **待真机**：bin 已打包 `moink_R1.4.3-5_merged.bin`。

## [R1.4.3-4] 2026-12-06 —— 字号按屏占比放大 · 数字改矢量 · WiFi 缓冲退回 R1.4.0

### 改（真机反馈两条）
1. **「中文字太小 / 大字数字锯齿大」**
   - 字号从「32 px 一档打天下」改成两档 1:1 直出：正文 **40 px**（屏宽 7.2%，原 5.8%）、
     小字 **24 px**（4.3%，原来靠 32 px 降采样到 20/16，笔画糊成一片）。ASCII 也配了两档
     （24×36 / 14×20），不再用 16×24 硬撑。
   - 数字改**矢量轮廓**：从 TTF 抽 0-9 的折线轮廓（em=1000，RDP 容差 1.2，共 631 点 = 2.5 KB），
     设备侧扫描线 even-odd 填充，任意高度都清晰。旧母版 48×72 画 216 px 是 3 倍最近邻放大，
     每个源像素变 3×3 方块 —— 这就是「锯齿」的来源。现在周条 34 px 和日历 216 px 共用同一份数据。
   - 四张模板全部按新字号重排（页眉 y 34→26、通栏线 74→62、黄块 312→300，宜/忌改 40 px 行等）。
   - 印章里两个字改用 24 px 小字：40 px 的「周日」有 84 px 宽，会顶出 r=52 的圆。
2. **「WiFi 连着连着就断」**
   - 根因判断：R1.4.1 把 WiFi 缓冲从 8/16/16 放宽到 **12/32/32 + BA 8**、TCP 窗口
     4320→**5760**，前提是「帧流式、联网后堆 ~180 KB」。R1.4.3 的设备端渲染（字库 + 模板 + 帧缓冲）
     又把堆吃掉一大截，放宽的缓冲开始跟 TCP 窗口抢堆 → 分配失败 → 掉线。
   - 处理：两处 sdkconfig 一起退回 **8/16/16 + BA 6 + TCP 4320**（R1.4.0 的档位，用户反馈那版正常）；
     `MAX_SOCKETS=16` / `httpd 10 条连接` 不动，多站共存能力保留。
   - 未动省电模式（R1.4.0 也没动过，不是这次的回归点）。

### 体积
- Flash **79.2%（1,142,344 B）**，比 R1.4.3-3 的 76.1% 多 45 KB（汉字两档 68 KB + ASCII 13.7 KB +
  数字矢量 2.5 KB，替换掉原来的 32 px 单档 41.6 KB）。RAM 仍 23.5%（76,916 B）。

### 验证
- 编译通过；`smoke_page.js` ALL PASS（两条无线断言按新事实改写，并写清回退理由）；
  `check_glyphs.py` OK（208 个用字全覆盖）。
- 主机重放四张模板逐张目检（新字号 + 矢量数字）：无压字、无溢出、无缺字方块。
- **待真机**：设备 USB 未插，bin 已打好 `moink_R1.4.3-4_merged.bin`（1,208,576 B）。

## [R1.4.3-3] 2026-12-06 —— 字库重做 · 模板按 V5 重排 · 第三种模式更名「看板」

### 改（用户提的 2 条）
1. **字库重做**：原来是参考项目的 121 字子集，文案一改就出现空白（不报错）。现在
   `tools/gen_font.py` 用 HarmonyOS Sans SC Bold **32 px 直出**（不是先放大再降采样 ——
   那样 1 px 竖笔会被洗灰、一阈值就断），字符集 = 固件字符串字面量里出现的字 ∪ 手工补充，
   共 **256 字**（+95 ASCII +10 数码管）。新增 `tools/check_glyphs.py` 当缺字门禁。
2. **模板按 V5 设计稿重排 + 补齐图标**：
   - 天气图形改成参数化粗描边（`manual_canvas_weather_glyph`）：太阳实心黄 + 黑圈、
     云朵白底黑边（先画整块黑剪影再内缩 3 px 盖白，接缝才不断线）、雨滴 / 雪花 / 闪电 / 雾线。
     **修掉老 bug：`ui.c` 不管什么天气都按 `WEATHER_UNKNOWN` 画**，所以此前永远是一团云加三个点。
   - 日历台历：黄块 + 内圈虚线 + 216 px 数字 + 红圆章（周X）+ 竖排月名 + **宜 / 忌两行** + 一周条；
   - 横屏月历：`MOINK CALENDAR` 页眉 + 左黄块 + 右整月网格（今天红底白字）+ 第 N 周；
   - 天气海报：白圆托大图标 + 132 px 温度 + 度符号（圆环手画，字库没有 °）+
     **体感 / 湿度两格大指标** + 今日日期 + 一周条；
   - 时钟大字：`MOINK CLOCK` + 156 px 时间 + 居中日期 + 四格信息（页脚取消，四格已含网络/校时）。
3. **第三种模式更名「看板」**（原「自动刷新」），并把设置全收进来：
   - 模式按钮文案与图标、面板 `data-l2="看板"`、卡片墙说明一起改；
   - 画布顶部新增**未联网提示条**（红框 + 「先配网，看板才有内容」+ 去配网/重新检查），
     由 `/api/net` 的 `connected` 驱动，旧固件查不到时不误报；
   - 面板改成「联网 / 模板 / 节奏 / 操作」四折：间隔、城市、自动换页、校时、取天气、
     保存、刷到屏幕全部在看板模式里，不再散落到设备设置。

### 修
- `#sheet[data-panel="auto"] [data-pane="auto"]` 漏在显示规则里 → 看板面板整块不显示
  （R1.4.3-2 就带着这个 bug）。
- 天气数据补 **体感温度**（wttr.in `%f`，`weather_data_t.feels_like_c10`，取不到 = -1000）。
- 周数公式 `(yday + 7 - wd) / 7` 少一周 → 改 `(yday - wd + 10) / 7`（ISO 口径）。
- 宜 / 忌的小注在 16 px 降采样下糊成碎点 → 删掉，只留主文案。

### 验证
- 编译通过：Flash **76.1%（1,097,006 B，+21 KB 字库）**、RAM **23.5%（76,916 B）**；
  `smoke_page.js` ALL PASS（新增 3 条看板/模板/字库断言）、`check_glyphs.py` OK
  （213 个字全部有模）。
- 主机重放四张模板逐张目检（`tools/preview_templates.py`）：无压字、无溢出、无缺字方块；
  天气图标放大到 2× 检查过云朵轮廓闭合。
- **未上真机**（设备未连接 USB，串口只剩蓝牙 COM4/5；192.168.2.237 无响应），
  bin 已打好：`moink_R1.4.3-3_merged.bin`（1,163,248 B）/ `_app.bin`（1,097,712 B）。

## [R1.4.3-2] 2026-12-06 —— 条带渲染省 92 KB 堆 · 模板改成 V5 自有设计 · 自动刷新独立成模式

### 改（用户提的 5 条）
1. **联网失败可见 + 自愈**：`/api/net` 增加 `reason`（`wifi_err_reason_t`），页面把它翻成人话
   （密码错 / 搜不到 SSID / 握手超时 / 路由器拒绝 / 信号弱）；固件连续两轮全部网络连接失败时
   **重启一次 WiFi 栈**（`disconnect → stop → start → 重设 AP/发射功率`）——
   现场「一直卡在正在连接第 1 个网络然后失败」是射频停在半连接态，单纯 `esp_wifi_connect()` 救不回来。
2. **去掉「转发」勾选**：只要 STA 连上路由器就开 NAPT（`napt_apply()` 直接看 `on`，不再看 `napt_on`）；
   设置页那一行删除，`/api/net` 的 `napt_on` 恒为 1。
3. **「是否为新排线」搬进 GPIO**：跟着「接法 = 排线」出现，不再躺在「电源管理」里。
4. **自动刷新独立成第三个模式**（与拍立得、便签并列）：新增 `MODE=2`、模板卡片墙、`auto` 工具面板；
   设置里的「自动刷新」分组整块删掉。模板卡点选即写设备，底部主按钮变成「刷到屏幕」。
5. **模板按 V5 设计稿重做，不再照搬参考项目版式**：
   - 日历竖屏：黄块 420×312 托 216 px 大数字 + 红圆章骑角 + 今日/天气两行胶囊 + 一周条；
   - 日历横屏：左黄块 + 右整月网格，今天黑底反白；
   - 天气竖屏：上半屏黄块 + 白圆托图标 + 132 px 大温度 + 三格指标；
   - 时钟竖屏：156 px 时间 + 黑底日期胶囊 + 四格信息。

### 改（性能/内存）
- **帧缓冲整屏 105,984 B → 条带 13,248 B**：`fb.c` 改为 69 行条带，整页重绘 8 次、每次只落
  自己那一段，再按帧契约自下而上逐行流式写 flash（CRC 先跑一遍）。`ui.c` 走
  `fb_render_frame(cb)` + `manual_canvas_clip_rows()`，布局代码零改动。
  **RAM 51.8% → 23.5%（169,828 → 76,916 B），释放 92,912 B**；联网后堆从 ~18 KB 回到 ~110 KB。

### 修
- 字库没有小数点（`.` 会渲染成实心方块）→ 温度一律取整显示。
- 横屏日历红圆章压住星期表头「一」→ 右移 30 px、下移 6 px。
- `draw_month_grid` 的周数计算错误（用了当月天数当偏移）→ 抽 `month_days_week_count()`。

### 验证
- 编译通过：Flash **74.6%（1,076,114 B）**、RAM **23.5%**；`smoke_page.js` ALL PASS。
- 主机重放四张模板（`tools/preview_templates.py` → `docs/images/preview-*.png`）逐张目视：
  无压字、无溢出、无缺字方块。
- **未上真机**（设备未连接 USB；刷机与联网验证待用户插线后进行）。

## [R1.4.3] 2026-12-06 —— 设备端渲染：日历 / 天气 / 时钟 + 定时自动刷新

> 本轮按用户要求「驱动回退到能正常刷图的基线，再在其上做新功能，先只做整帧刷新」。

### 回退（先保证刷图正常）
- `epd_drv.c/.h`、`frame.c/.h` **回退到 a925d69（R1.4.2-9）**，只保留 R1.4.2-10 的 **SPI 4 MHz**。
  去掉 R1.4.2-12/13 引入的「局刷不复位 + 整帧不深睡 + mark_primed」实验链路。
- 移除番茄钟：`pomo.c/.h`、`pomo_font.c/.h`、`canvas.c/.h` 不再参与构建，`/api/pomo` 路由删除。
- 体积回到基线：Flash **65.0% / RAM 19.2%**，整帧刷新行为与 R1.4.2-10 一致。

### 新增：设备端渲染（REQ-007）
移植参考项目 **panyihang/3.98Inch-ESP32C3-EPD**（同一块 768×552 / JD79665 玻璃）：
- `rotation.c/.h`：逻辑坐标 ↔ 面板坐标（0/90/180/270）。
- `font_bitmap.c/.h`：**154 KB 字库** —— ASCII 16×24（95 字）、中文 32×32（121 字）、
  日历数字 48×72（10 个），1bpp 裸位图，直接放 flash。
- `manual_canvas.c/.h`：2bpp 四色即时模式画布（点/线/框/填充/文字/缩放/天气图标/数字排版）。
- `display_driver.h` + `fb.c`：把画布落到本项目的 2bpp 帧缓冲（**静态 103.5 KB**），
  输出按页面 `packFull` 的坐标契约（行倒序 + 行内镜像）流式写 scratch 并整帧刷新。
- `ui.c/.h`：四套模板 —— 日历·竖屏台历 / 日历·横屏分栏 / 天气·竖屏 / 时钟·竖屏大字。
  **旋转只在这里决定一次**：竖屏 = ROTATION_270（等价页面 rotateCW），vrot 再叠 180°。
- `netdata.c/.h`：NTP 对时（`ntp.aliyun.com`，TZ=CST-8，无 RTC 电池 → 断电需重新对时）
  与 **wttr.in 免 Key 天气**（`?format=%t|%C|%h`，纯 HTTP，无证书包）。
- `screen.c/.h`：模板 / 间隔 / 城市存 **独立 NVS 键**（不动 settings blob，升级不丢 WiFi 与图库）；
  开自动刷新时把 `wake_s` 设为 `min×60`、`timeout_action` 改为休眠 —— 「空闲深睡 → 定时唤醒
  → 对时 / 取天气 / 重绘 → 再睡」全部复用既有电源流程。
- 新接口：`GET/POST /api/time`、`GET /api/weather`、`GET/POST /api/screen`（契约见 §6.0）。

### 页面
- 设备设置新增「自动刷新（日历 · 天气 · 时钟）」：模板 / 间隔 / 城市 / 开关、
  「用手机时间校时」「取天气」「保存」「立即刷到屏上」；刷屏 202 + 轮询收尾。

### 体积与代价
- Flash 936,462 → **1,073,620 B（74.5%）**，余量 ≈ 334 KB（OTA 仍可）。
- RAM 62,996 → **169,828 B（51.8%）**：+103.5 KB 为 2bpp 帧缓冲。
  ★ 代价：开机空闲堆从 ~242 KB 降到 ~135 KB，联网后 ~66 KB；**Web 上传的余量变薄**，
  真机首测要先确认「传图 + 刷屏」仍然正常。
- 已知限制：中文只有 121 字（缺字显空白）；天气只有一个数据源、无预报；
  自动刷新开启后「关机」变成「休眠」。

### 验证
- 编译通过；`smoke_page.js` ALL PASS（驱动断言按事实改为 SPI 4 MHz）。
- 排版在主机上按同一份字模重放成 PNG（`tools/preview_templates.py` → `docs/images/preview-*.png`），
  四张模板逐张目视核对：无压字、无溢出。
- **未上真机**（设备需人工按住按键才能刷写，用户要求不擅自刷机）。

## [R1.4.2-12] 2026-12-04 —— 设备端渲染第一版：番茄钟 + 每秒局刷（本地批次，未发版）

### 新增（固件首次具备本地绘制能力）
- `canvas.c/.h`：1bpp 画布（`cv_clear/cv_px/cv_fill/cv_box/cv_blit/cv_text/cv_num_str`）。
- `pomo_font.c/.h`：**自动生成**字模（`tools/gen_pomo_font.py`）——
  数字 0-9+冒号 @168 px、中文 37 字 @32 px、拉丁 41 字 @20 px，1bpp 裸位图。
- `pomo.c/.h`：番茄钟状态机。启动整帧显示 → `esp_timer` 每秒递减 →
  **只对数字热区（120,170,528×200）做 diff 生成动作位** → `epd_partial_paint()`。
- `epd_drv`：新增 `epd_partial_paint()`（唤醒→装 LUT→0x04→写动作位→断电→深睡），
  把 selftest 的电源时序抽成公共封装。
- `GET /api/pomo?cmd=start&min=25|stop`；`tools/test_pomo.py` 测试脚本。

### 关键决策
- **不走页面传图**：局刷需要 106 KB 整屏动作位图，每秒传一次不现实 →
  动作位由固件按逻辑坐标直接生成（与页面打包坐标一致，y=0 = 顶部）。
- 番茄钟主视觉**纯黑白**：红/黄无法局刷，每秒变色的数字会被打回黑白。
- 整帧刷新期间 `power_busy_begin/end`，防止空闲关机打断 30 s 波形。

### 体积
- Flash 936,444 → **973,542 B（67.5%）**，余量 ≈ 468 KB。
- RAM 62,996 → **142,436 B（43.5%）**：+79 KB 为画布 53 KB + 热区双缓冲 26 KB。

### 待验证
- 真机每秒局刷的耗时与残影（连续 5 min 观察）；`esp_timer` 与 httpd 共存无阻塞。

## [R1.4.2-11] 2026-12-03 —— 冷启动自锁补强（本地批次，未发版）

### 修复
- **「刚刷完机必须一直按住开关，直到设置完成才自锁」。** 冷启动判据只在 `app_main`
  早期采样 **20 ms**，一次没读到按键低就永久定性为「USB 供电」：不拉高 GPIO2、不建
  USB 轮询，松手即断电；板上电容让设备能多活一两百毫秒，跑到判据时手指常常已经离开。

### 修改
- **A｜延窗 + 补锁**（`power.c`）
  - 初始采样窗 20 ms → **100 ms**（覆盖手指按下行程）；
  - 未读到按下时启动 **20 ms 周期**的补锁监听，窗口 **10 s**（首启 `setup_done=0`
    给 **30 s**），任何时刻读到候选脚为低立即 `power_key_latch()`；
  - 超时才维持「USB 供电」结论，并打 `[pwr] key watch expired`。
- **B｜硬件免疫档直接自锁**
  - `gpio_preset == 整合板`，或 `排线 + 新排线(CH213K)`：冷启动**直接拉高 GPIO2**，
    不看按键、不读电压（这两类硬件电源通路已在硬件侧处理，不存在倒灌风险）；
  - 只有「默认档」与「老排线」保留「只认按键」的判据。
  - 日志：`[pwr] self-lock ON (hw immune)`。

### 影响范围
- `power_lock_boot()` 冷启动分支 + 新增 `key_watch_cb()` / `power_key_latch()`。
- 深睡唤醒、软件复位/OTA 两条老分支未改（仍按 `s_lock_want` 锁存）。
- 启动时间 +80 ms（100 ms 采样），补锁监听 10~30 s 后自动停表。

## [R1.4.2-10] 2026-12-03 —— SPI 退回 4 MHz · 「改设置后屏不刷新」定位（本地批次，未发版）

### 修改
- **SPI 8 MHz → 4 MHz**（`epd_drv.c` 的 `SPI_HZ`）。真机上 8 MHz 会把画面写花：
  控制器在长事务下采样失步，写完还可能卡在 BUSY 忙态让整帧刷新 180 s 超时 ×3 次重试。
  整帧 106 KB 在 4 MHz 只要 0.21 s，相对 10~40 s 的波形时间毫无意义 —— 稳定性优先。

### 修复（诊断结论，非代码缺陷）
- 现象：**改过一次设备设置之后，上传一直是「成功」，屏就是不刷新（或写花）**。
- 真因：**GPIO「接法」被选成了「整合板」**（`gpio_preset=2`），而手上这块板是**默认接法**
  （SCK4 MOSI6 CS7 DC1 RST3 BUSY10）。整合板档把 MOSI/CS/DC/RST 全换到 3/5/6/7，
  屏收不到正确命令 ⇒ 花屏；BUSY 恒低 ⇒ 每次刷新都等到 180 s 超时，表现就是「上传成功、屏不动」。
- 处理：`POST /api/settings gpio_preset=0` + 重启，同一帧 30.7 s 正常刷完（A1 整屏波形）。
- **教训**：GPIO 接法改错不会报错，只会「花屏 / 不动」。页面已提示「不确定就保留默认」，
  后续建议加「改接法后先自检刷一帧，失败自动回滚」的防呆（列入需求池）。

### 真机验收（2026-12-03 23:00）
- `gpio_preset=0` + 4 MHz：**整帧正常刷新，30.7 s**。
- 「上下颠倒」勾选后：整帧方向正确，**局部黑白快刷（/api/ptest）跟随同一条 vrot 分支一起颠倒**，
  无需页面额外处理 —— vrot 搬进固件的目的达成。

## [R1.4.2-9] 2026-12-03 —— 驱动提速 · 局部黑白快刷（本地批次，未发版）

> 参考 `panyihang/3.98Inch-ESP32C3-EPD`（同玻璃 768×552、同 JD79665）里**已在真机验证**的
> 两条驱动做法。本批只到驱动层 + 调试入口，**页面还没接**。

### 驱动
- **删掉「假释放 → 固定睡 14 s」的猜时间**：控制器接受 `0x12` 后会先报 READY、再真正
  拉低 BUSY，老代码把这段当假释放补 14 s；真刷短于 14 s 时白等，长于 14 s 时 `0x02`
  会在波形中途断电。改为**先等 BUSY 下降沿（≤2 s）再等释放**（参考 `epd_wait_drive()`），
  A0 / A1 两条路径都走新判据，超时仍是 45 s / 180 s。
- **SPI 4 MHz → 8 MHz**：整帧 106 KB 传输 0.21 s → 0.11 s。参考项目在 10 MHz 稳定，
  这里留一档余量给排线与杜邦线。
- **新增局部黑白快刷 `epd_partial_bw(x,y,w,h,actions)`**：PSR 切 `0x4B 0xF9`（寄存器 LUT）+
  写 2048 B 自定义波形（`0x20`）+ ROI 窗口（`0x83`，列坐标按面板镜像换算）+ 每像素 2 bit
  动作位（`00` 不动 / `01` 驱黑 / `10` 驱白），2 遍 pass、18 scan ≈ **150 ms**。
  调试入口 `GET /api/ptest`：左上角 240×120 黑白块，每次调用反相（202 + 后台任务，持帧锁）。

### 不并入 PR #9（@sesame-foxes）
| PR 内容 | 不并入的原因 |
|---|---|
| HEIC 解码器（`heic2any`） | 源文件 1.35 MB、gzip **338 KB**，占 OTA 槽 23%（64.8% → 88.4%），只解决「安卓浏览器解不开 HEIC」这一种情况 |
| 唤醒键蓝灯 | 装配自检用，非必要功能，且 GPIO8 是 strapping 脚、可能和自定义引脚档冲突 |
| GitHub Actions | 非 bug 修复；`push tags` 自动建 Release 会与手工三件套抢 tag |
| 使用说明文案 | 基于旧 zip 布局，不适用 |

> PR 里的 `02-body.html` / `smoke_page.js` / `CHANGELOG.md` / `version.h` 也都是旧快照，
> 直接 merge 会回退首次引导、GPIO 版本、错误提示中文化等 R1.4.1 内容 —— 这也是不合并的原因之一。

### 真机首测后的修订（-1 → -2）
- **坐标改回面板坐标**：首测时块落在屏幕下方，因为 `packIdx` 在打包时已含一次 180° 预旋转，
  与驱动的「底→上行序 + 行内镜像」相抵；局部刷原先又自己对 x 镜像了一次。
  现在 `epd_partial_bw()` 的 `x/y` 就是**面板行列号**，驱动不做任何翻转，
  「上下倒装」（页面开关 `cfg.vrot`）的 180° 换算交给调用方。
- **自检图换成非对称角标**：白底 + 左上角 40×40 黑块，黑块落在哪个角就能判定差哪种翻转。
- **新增帧数参数**：`GET /api/ptest?f=NN`（12~48，默认 18）。帧数越多黑白越纯，时间线性增加。
  实测 18 帧与 36 帧观感差别不大，**默认就定 18**（≈150 ms），不再往上加。
- **局部刷坐标彻底收口（-5）**：前几轮一直在驱动里另造一套「屏幕坐标 → 面板地址」的换算，
  每次猜错一个轴。这次不再猜 —— **直接复用整帧那条已经真机验证过的映射**：
  整帧是「面板第 j 行 ← payload 第 (551-j) 行 + 整行 180°」，页面打包时又预旋转 180°，
  两者相抵所以屏幕正向。局部刷照抄同一条换算，只把范围缩到一段 y 带。
  - 接口改为 `epd_partial_band(y, h, acts)`：**窗宽固定整行 768**（与整帧同路径），
    每行 192 B，`acts` 的坐标系与页面给整帧图片的坐标系**完全一样**。
  - 删掉 `epd_set_window_rect()` 那套自造的 x/y 换算（`768-x-w`、`552-y-h`），
    驱动不再有任何「第二套坐标」。
  - 自检图改为**居中 240×240**（窗口位置无关），数据空间左上 48×48 黑块 + 右上 24×24 黑块，
    两个角标大小不同，一眼读出「局部刷和图片是否同向」。
- **局部刷彻底去掉窗口（-6）**：-5 实测「大块在右上、小块在右下」，只有 90° 旋转能解释 ——
  说明 0xF9 这套 PSR 下的 ROI 窗口本身就不可靠。于是**窗口永远整屏 (0..767, 0..551)**，
  行序与整帧一字不差地复用（面板行 ← payload 行 `H-1-j` + 整行 180°），窗口坐标不参与任何计算。
  - 接口改为回调式 `epd_partial_apply(row_fn, ctx)`：动作位图**逐行生成**，
    驱动只占两行缓冲（384 B），调用方也不需要整屏缓存（原 46 KB 静态带缓冲已删）。
  - 时间不变：驱动时长由 LUT 相位帧数决定（18 帧 × 8.4 ms ≈ 150 ms），
    只多出整屏 SPI 传输 106 KB @ 8 MHz ≈ 0.11 s。
- **自检图案可预旋转 + 三尺寸角标（-7）**：整屏窗口下实测仍是「大块在右上、小块在右下」——
  说明不是窗口问题，而是这块屏在 `0xF9` 波形下的实际方向与整帧通道差一个固定角度。
  自检图改为三个**不同尺寸**的黑块（大 48 左上 / 小 24 右上 / 中 32 左下），
  凭「大中小分别落在哪个角」可唯一确定变换类型；并新增 `?rot=0..3`
  在图案侧顺时针预旋转，一次刷机就能试遍 4 个角度找到抵消值（页面接入时照抄同一角度）。
- **上下颠倒搬进固件（-9）**：原先是纯页面开关（`cfg.vrot` → 打包时叠 180°），
  设备端无从知晓。现在存进 NVS（`vrot`），由 `epd_set_vrot()` 统一处理：
  面板写入本身自带 180°（行倒序 + 行内镜像），vrot 再叠 180° 就相抵 → **直写**。
  整帧、局部黑白快刷走**同一条分支**，将来设备端渲染的日历/时钟也自动跟随。
  页面侧删掉 `rot180Payload()` 与 `cfg.vrot`，开关改为 `POST /api/settings?vrot=`。
- **删除死设置 `hflip`（-9）**：结构体字段 / `settings_set_hflip` / JSON 输出 / 驱动
  `s_hflip` 全删。它自 R1.2.2 起就没有生效档位（800×600 对照档已删、A1 顺序档写死镜像、
  页面从未暴露该开关），只会在设置页留一个改不动的暗坑。

### 设置项体检（-9，逐项核对「存了是否真的生效」）
| 设置 | NVS 键 | 生效点 | 结论 |
|---|---|---|---|
| 屏型 `panel` | `panel` | `epd_set_panel()`（页内改完提示重启） | ✅ |
| 上下颠倒 `vrot` | `vrot` | `epd_set_vrot()` → 整帧 / 局部刷同一条分支 | ✅ 本次新入 |
| WiFi 功率 `wifi_pwr` | `wifi_pwr` | `netif_ap_apply_tx_power()` 立即生效 | ✅ |
| 接法 `gpio_preset` + 8 个引脚 | `gpio_preset` / `p_*` | 启动时初始化 SPI/ADC，**重启生效** | ✅ |
| 空闲超时 `sleep_s` / 动作 `timeout_action` | `sleep_s` / `to_act` | `power_should_sleep()` | ✅ |
| 定时唤醒 `wake_s` / 唤醒切图 `wake_show` | `wake_s` / `wake_show` | 深睡前配置定时器 / 唤醒后切图 | ✅ |
| 排线版本 `line_ver` | `line_v` | `power.c` 的 USB 轮询门槛（仅排线档） | ✅ |
| 热点名 / 密码 | `ssid` / `pass` | AP 配置（延迟 1 s 应用） | ✅ |
| 联网 / 转发 | `net_on` / `napt_on` | `netif` STA + NAPT | ✅ |
| 远程图槽 | `r_mode` / `r_url` / `r_user` / `r_pass` / `r_slot` / `remote_crc` | `net_fetch` 拉取与去重 | ✅ |
| 首次引导 `setup_done` | `setup` | 页面引导层显隐 | ✅ |
| 左右镜像 `hflip` | ~~`hflip`~~ | 无 | ❌ **已删**（自 R1.2.2 起无生效档位） |
- **`?rot=` 从未生效（-8 修复）**：`kv_get()` 只认 `k=v&k=v` 查询串，而 ptest 直接把
  `req->uri`（`/api/ptest?rot=1`）传了进去，前缀永远匹配不上，于是 `?f=` 与 `?rot=` 全部
  静默失效 —— 四个角度画面一模一样就是它。现在先 `strchr(uri,'?')` 切掉路径，并在响应里
  **回显** `rot=N f=M`，浏览器里能直接确认参数是否被接受。
- **补偿角度默认 270°（-8）**：四点实测吻合「绕图片中心顺时针 90°」
  （大块 左上→右上、中块 左下→左上、小块 右上→右下），故图案侧默认预旋转 270° 抵消；
  图案同时改为**非正方形 320×160**，若屏幕还原成 320×160 说明确实是旋转，
  若变成 160×320 则是转置 —— 这一条决定页面侧该用旋转还是转置。
- **方向定案（真机确认）**：320×160 长方形横着、大块左上 / 小块右上 / 中块右下
  ⇒ 面板确实做**绕中心顺时针 90°**，补偿值锁定 **270°**（`s_test_rot` 默认 3）。
- **「上下颠倒」不影响局部刷 —— 层级问题，非驱动缺陷**：`cfg.vrot` 是**纯页面**开关，
  只在打包整帧时叠 180°（`page/src/12-render.js:487`），从不发给设备，所以驱动层自检
  不可能翻转。页面接入局部刷时必须把它带进动作位图的旋转里
  （总预旋转 = 270° + (vrot ? 180° : 0) ⇒ vrot 开启时为 90°）。
- **SPI 8 MHz 已用整帧照片验证**：无花屏、无错行，保留。

### 影响范围与注意事项
- app 体积 933,602 B → **935,246 B**（+1,644 B）；RAM +9.2 KB 是 2 KB LUT 与 7.2 KB 自检位图（BSS）。
- 局部快刷**只出黑白**，会打掉 ROI 里的黄/红；只对 A1 开放（A0 返回 -1）。
- 帧契约 `api = 2`、分区表、四色算法均未变动，可直接 OTA / `--mode 2` 线刷。

---

## [R1.4.1] 2026-11-29 —— 阻塞治理 · 状态闭环 · 首次引导 · 多设备连接

> 背景：整合板用户反馈「唤醒后偶发上传一直卡在正在上传」「屏已刷完仍显示刷新中」，
> 以及「一台设备连着时第二台连不上」。复查确认 httpd 是**单任务 select 循环** ——
> 任何 handler 不返回，整站（含上传）全部无响应。

### 新增
- **首次引导（网页弹窗三步）**：硬件接法（含排线版本，仅选「排线」时出现）→ 屏幕 A0/A1 →
  WiFi（可跳过）。每步即时落盘，最后一步才写 NVS 键 `setup`；恢复出厂走 `nvs_erase_all()`
  自动回到引导，不需要单独的「重置引导」入口。放在网页而非屏幕：第一步就要选接法与屏型，
  此时屏可能根本不亮。
- **多设备同时连**（FB-030）：SoftAP 站数 4→6；httpd 连接位 8→10；WiFi 缓冲
  `静态 RX 10→12 / 动态 RX 20→32 / 动态 TX 20→32`、BA 窗口 6→8。帧数据改流式后
  post-net 堆约 180 KB，2026-11-16「堆只剩 71 KB」时定下的那套紧缩参数不再需要。

### 修复
- **上传 / 清残影不再堵死整站**：`/api/clear` 改后台任务、立即回 `202`；`/api/remote?act=probe`
  未连上游 WiFi 立即如实返回；帧锁由 `portMAX_DELAY` 改为 20 s 上限（`FB_LOCK_WAIT_MS`）；
  刷屏与清残影期间用 `power_busy_begin/end` 钉住空闲超时（否则超时设成 1 分钟时可能刷到
  一半被关机断电）；`frame_blob_begin()` 只擦实际长度（106 KB 而非整片 128 KB）。
- **「屏刷完了还显示刷新中」**：`200` 只代表「已送达」，真正刷屏在另一个任务里做。
  页面改为轮询 `/api/info` 的 `disp` / `clearing` 收尾，不再靠猜秒数。
- **「连点上传显示 busy」**：撞锁改为 `503 + Retry-After: 5`，页面按秒倒计时并禁用按钮；
  上传成功也要等 `disp` 归零才放开，从源头堵住手快连点。
- **「第二台设备连不上」**：见上；另外把非正常掉线（reason≠8）改成 `ESP_LOGE` 并打印
  reason 与当前站数 —— 生产固件日志级别是 ERROR，原来的 `ESP_LOGI` 早被编译掉，
  这类问题此前查不到任何线索。
- **构图旋转后照片偏左 / 边缘够不到 / 成片错位**（PR #7，@taurusxin）：全局
  `img{max-width:100%}` 会把转 90°/270° 后的照片宽度夹死（元素宽 = 世界高 > 容器宽），
  于是照片被压扁、偏左、取景框够不到边缘，成片跟着错位。修法：`#cropImg` 显式
  `max-width/height:none`；照片改用「中心 + `translate(-50%,-50%)`」定位与取景框同源，
  尺寸保留两位小数不再取整；拖动换算把画布缩放 `stageView.z` 算进去；换图时复位缩放/平移。
- **提示语全部改「人话」**：新增 `ERR_MAP` / `errText()` / `jsErrText()` / `failText()`，
  固件回的英文短句与 JS 的 `TypeError` 原文不再外露，覆盖上传 / 存远程 / 图库 / 设置保存 /
  WiFi 扫描 / 远程同步 / 引导页 / 预览 / 合成 / 导出 20 余处；同时把与事实不符的文案逐条改正
  （切图「2~5 秒」→「10~40 秒」、OTA「会重置设置」→「设置与图库都保留」、
  「未联网等 15 秒」删除、清残影 30~60 秒、刷机脚本按模式给结论）。

### 修改
- **连接状态不再撒谎**：右上角「已连接」原先只在打开页面时写一次。现加 15 s 心跳
  （`OPTIONS /`，只回 CORS 头、**不调 `power_activity()`**，不会把设备一直吵醒），
  连续两次无应答就改回「未连接」，点胶囊可立刻重测；恢复后再补拉一次 `/api/info`。
- **浏览器不再缓存创作状态**：`localStorage` 改为只存白名单
  `vrot / geomW / geomH / m16rot / noteDoc`。刷图页的特效、模板、裁剪角度、文字框、贴纸
  只在本次会话有效 —— 原先整份 `cfg` 落盘，换新图会把上次选的风格悄悄套上去。
  便签正文属于「写的东西」，仍跨会话保留。
- **图签与「换图」只在裁剪页**：缩略图 / 文件名 / 分辨率那一横条连同「换图」按钮，
  统一放在构图（裁剪）页的相纸正下方并完整显示（`width:max-content`，否则绝对定位
  `left:50%` 会把横条压成半个屏）；预览 / 调色 / 特效 / 保存页一律不显示。
  「换图」改用强调橙（`--acc`）白字。
- **设备信息不再露「接口」**：帧契约号 `api` 只有排障意义，这一格换成「GPIO 版本」
  （默认 / FPC 排线 / 整合版 / 自定义），取 `/api/info` 已有的 `gpio_preset`，固件零改动；
  `api` 仍进 `DEV_API` 参与能力判断。

### 工具
- **`flash_moink.py` 增加刷写方式菜单**：环境就绪（选好口、校验完整包）后列出
  `1 整包刷写（含 NVS）/ 2 只刷固件（保留 NVS）/ 3 退出`，选完才动手；另有 `--mode 1|2|3`
  供非交互调用。模式 2 分段写：`0x0` 写 bootloader+分区表，跳过
  `nvs 0x9000 / otadata 0xD000 / phy_init 0xF000`，再从 `0x10000` 写 app，并把 otadata
  写成全 `0xFF` 强制从 `ota_0` 启动（否则原本在 `ota_1` 的设备等于白刷）。
  顺带解决「整包线刷必然清 NVS」的老问题 —— 那正是整合板用户线刷后屏不亮的根因。

### 涉及文件
`src/main.c`（clear 异步 / probe 快速失败 / info 字段 / httpd 连接位）、`src/frame.[ch]`
（锁超时 / 按需擦除 / `frame_displaying`）、`src/power.[ch]`（busy 计数）、
`src/settings.[ch]`（`setup_done`）、`src/netif_ap.c`（站数 / 掉线日志）、`src/net_fetch.c`、
`sdkconfig.moink` + `sdkconfig.defaults`（WiFi 缓冲）、`page/src/69-onboard.js`（新增）、
`20-state.js`、`40-upload.js`、`60-device.js`、`61-ota.js`、`02-body.html`、`01-style.css`、
`70-boot.js`、`page/build.py`、`tools/smoke_page.js`、`tools/shot_page.py`、`tools/flash_moink.py`。

### 影响范围与注意事项
- 帧格式（`api = 2`）、分区表、四色算法均未变动：**可直接 OTA**，也可线刷。
- 建议线刷用 `--mode 2`（只刷固件，保留设置 / 热点 / 图库）；`--mode 1` 会把设置清成出厂。
- 两台手机**同时上传**仍会排队：httpd 单任务 + 单射频单信道，这是硬约束，不是配置问题。
- 若真机出现 OOM（串口 `[heap]` 掉到 2 位数 KB），把 WiFi 缓冲回退到 `10/20/20 + BA 6`。

---

## [R1.4.0] 2026-11-17 —— 正式发布（控制页重构 · 便签 · 帧流式 · 自锁修复）

> 本版把 R1.3.7 之后所有未发版的开发成果整合为一次发布。`api = 2`、帧格式
> （768×552 / 2bpp / 105984 B）不变；**分区表有变，首次升级必须整包线刷**，
> 之后可正常 OTA。控制页随固件发布，不再单独提供页面文件。

### 新增
- **便签模式**：顶栏模式行切到「便签」，底栏随之变为「内容 / 版式 / 配色 / 保存」。
  轻量标记（`#` 标题、`[ ]` 待办、`[!]` 紧急、`[x]` 完成、`-` 笔记、`>` 大字…）一行一块，
  6 种版式（待办 / 备忘 / 康奈尔 / 看板 / 纯文字画报 / 票根挂件）× 6 套四色主题，
  纯黑白黄红、无灰阶渐变。内容跨刷新保留，支持导出到手机。
- **模板特效**：6 种现场绘制边框（无 / 细边框 / 拍立得 / 拼图 / 票据 / 胶片），
  细边框与拍立得照片四角倒 3mm 圆角、拼图屏幕边缘倒 5mm；拍立得留白自带
  红心 / 黄星 / 黑纸飞机 + `RECORD EVERY DAY OF LIFE` + 黄色 MEMO 书签（可编辑）；
  胶片两侧圆角方形齿孔。
- **贴纸**：分「图标（单色四色）/ 表情（系统彩色）/ 上传图片」三类，可改色、自由缩放
  （含单独横向拉伸），位图贴纸并入照片同一条暖色调色流水线，不再发灰。
- **日期**：点阵 / 数码管 / 普通三态，可设底色与描边、自定义文字，新增日期默认落在
  右下角、20px 老照片戳样式；点阵按整数像素绘制（放大缩小都是均匀方块点），
  数码管段厚取整、边缘平滑。
- **远程图槽**：单击图槽选中、长按弹菜单；远程图支持 HTTP 目录清单轮播与 PUT 上传，
  账号口径与「请自行测试」说明已补全。接口配置均在「设备设置」。
- **屏幕上下旋转**：屏幕装反时勾选即可输出 180°（纯页面处理，固件零改动）。

### 修改
- **控制页整体重做**：从桌面双栏改为手机照片编辑 App 形态（顶栏 + 相纸画布 + 底栏四工具），
  面板参与布局、相纸始终完整可见；调色 13 个参数按语义分组；一屏一控件、抓手可下拉收起。
- **电源默认值**：超时动作默认「关机」、超时时间默认 3 分钟（老设备一次性迁移）。
- **发布口径**：控制页随固件升级，上传入口只收 `.bin`，不再单独发布页面；
  web 分区 384 KB 并入 OTA 槽（各 1408 KB），`store` 起点不变、已有图不丢。
- **传输与体积**：帧数据改流式（删 120 KB 静态帧缓冲，落 flash scratch + mmap 显示），
  运行期可用堆 45 KB → 154 KB；自写轻量 HTTP 客户端替代 esp_http_client，
  关 IPv6，固件 Flash 占用大幅下降。

### 修复
- 刷机后整合板 / 排线必须一直按住才能开机：冷启动把「设置值 + GPIO5 + GPIO1」都作为候选脚。
- 网页「保存并重启」后掉电：改用「锁存自锁电平 + 深睡 100 ms 唤醒」代替系统复位。
- 运行时 200 ms USB 检测只保留给 FPC 老排线，其余档位不再轮询（更省电、防误切）。
- 反复刷新后网页打不开：根因是堆被 TCP 连接耗尽，已由流式 + 缓冲参数解决。
- 图标混入彩色表情：默认按 emoji 呈现的码位强制文本呈现；图标改走四色板。

### 升级与兼容
- 从 R1.2.0 及之后可正常 OTA（`app.bin`）；首次从更早版本升级或本版分区表变更需整包线刷（`merged.bin`）。
- 不重置用户设置（屏型 / 休眠 / GPIO 接法 / 热点 / 联网）与已有轮播图。
- 已知限制：panic / 看门狗复位仍会断电（需硬件侧解决）。

### 涉及文件
`src/*`（frame / power / store / net_fetch / ota_web / main / settings）、
`page/src/*`（模块源码）、`page/index.html`（固件内嵌成品页）、
`partitions.csv`、`docs/CONTRACT.md`、`tools/*`（门禁 / 截图 / 打包）。

---


## [维护] 2026-11-11 —— 仓库目录清理（无版本变更）

> 仅整理本地工作区，**不改任何固件 / 页面代码，不推进版本号**。

- 移入 `_trash_20261111/`（确认无误后可整目录删除，回滚按 `MANIFEST.txt` 相对路径移回）：
  88 个历史 / 实验固件 bin、12 个历史刷机包 zip、42 份编译日志、14 份根目录页面快照、
  `docs/tmp/` 实验过程图（21 MB）、`legacy_ref/`（旧 M 系列，历史提交中仍可查）、
  `page-calib/`、`unpacked/`、`sdkconfig.moink_dbg`（env 已移除）、
  `tools/` 下 236 个一次性脚本、R1.2 及更早的 backups 快照。
- 保留：R1.3.6 全套产物、`flash_kit/`、`samples/`、`logs/`（色阶实测原始日志）、
  `docs/ref/`（屏厂数据手册）、`releases/baseline-fwR1.0.6_pageR1.0.10/`（文档指定的恢复点）、
  最近一次发版脚本 `tools/_release_r136.py` / `_kitpack_r136.py`。
- `.gitignore` 增补：`/page-R1*.html`、`/AGENTS.md`（AOCI 机器生成）、`sdkconfig.moink_dbg`、`/_trash_*/`。

## [R1.3.6] 2026-11-11 —— 供电来源判定：USB 5V 防倒灌电池（FB-026）

> 状态：**已编译、已发版**（2026-11-11）。真机验证清单见 `flash_kit/使用说明.txt` 的
> V1~V5（电池按键开机 / 完全关机插 USB 不倒灌 / 运行中插 USB 释放自锁 /
> 新排线勾选 / 老排线禁休眠）。
>
> **★ 用老排线（R1.3.1 版 FPC）的板子务必升级 —— 这是一次安全修复。**

**问题**：老排线板上电池经背靠背 AO3401 接 VSYS，栅极由 GPIO2 驱动。固件上电无条件
拉高 GPIO2 自锁 ⇒ 插 USB 时 5 V 直接压在电芯 / 管理芯片 BAT 脚上，倒灌 3~4 A 且无
CC/CV（安全隐患，非体验问题）。默认档与整合板没有这条通路；新排线已在硬件侧用
CH213K 反向阻断 + ADC 改接 VSYS 解决。

**方案**（纯软件，零改板）：

- **冷启动只认按键，不看电压**：电池到 VSYS 的唯一路径是「按键按住」，USB 上电没人按键
  ⇒ 按键已松即判 USB、不自锁。物理自证，只可能漏判成"开机失败"（按太短 / 接法选错），
  不会误判成"意外掉电"。**刷机后还没选接法时也不会倒灌**（不读电压就不会猜错板型）。
- **运行期**：仅自锁态每 200 ms 采一次 ADC，**连续 3 次**（600 ms）> **4500 mV**
  才释放自锁。USB 开机本就不自锁，回调解首即返回，不采样。
- **新排线跳过轮询**：接法 = 排线 且 `line_v = 1` 时整段跳过 —— CH213K 已反向阻断，
  而其 ADC 接 VSYS，插线会读到 5 V，照旧轮询会在 600 ms 内把电池切掉（拔线即断电）。
- **复位分支**：`RTC_DATA_ATTR` 记自锁意图（魔数 `0x4D4F494E`），区分冷启动 / 深睡唤醒 /
  软复位-WDT-OTA，避免"重启即自锁"在 USB 供电下反而倒灌。
- **深睡**：按当前状态锁电平，USB 供电时锁「低」（电池隔离）。
- **老排线禁休眠**：新增设置项 `line_v`（默认老排线）。电池供电 + 老排线时，超时一律按
  「关机」处理 —— 深睡期间插 USB 芯片无从发现，只能不睡。
- `power_self_lock_off()` 补 `gpio_hold_dis()`：深睡唤醒后 hold 未解除会让 `set_level`
  静默无效。

**改动**：`power.c` / `power.h`（判据 + 轮询）、`settings.c/h`（`line_v`）、
`main.c`（启动判据、休眠门控、`/api/info` 增 `usb`、`/api/settings` 增 `line_v`）、
`page/index.html`（「排线版本」勾选项，仅接法 = 排线时显示）。

**行为变化**：
- USB 供电下不持有电池 ⇒ **拔线即断电**，需按键开机。
- 按键须按到 `app_main`（约 0.3 s）；按太短会「按了没反应」（安全方向的退化）。
- 老排线在电池供电下不再休眠；接法选「排线」并勾「新排线」后恢复休眠与定时唤醒。
- 新排线插着 USB 时保持自锁，**拔线不断电**。

**已知边界**：电池供电进深睡**之后**才插 USB，芯片无能力发现（C3 的 ULP 访问不到 SAR ADC，
GPIO 唤醒阈值固定 ≈1.8 V 不可配）—— 老排线用「禁休眠」规避，新排线靠 CH213K 反向阻断。

### 涉及文件

- `src/power.c` / `src/power.h`：`power_lock_gpio_init()` / `power_lock_boot()` /
  `power_lock_release()` / `power_usb_monitor_start()` / `power_vsys_mv()`；
  `power_adc_init()` 抽成可重入；`RTC_DATA_ATTR` 记忆；深睡按状态锁电平；
  `power_self_lock_off()` 补 `gpio_hold_dis()`。
- `src/settings.c` / `src/settings.h`：新增 `line_ver`（NVS 键 `line_v`，默认老排线）。
- `src/main.c`：启动判据（不再上电即拉高）、休眠门控、`/api/info` 增 `usb`、
  `/api/settings` 增 `line_v`。
- `page/index.html`：电源管理里新增「排线版本」勾选项（仅接法 = 排线时显示）+ 说明文案。
- `src/version.h`、`src/index_html.h`、`docs/CONTRACT.md`（§5.4）、`docs/CHANGELOG.md`、
  `tools/smoke_page.js`（4 条 R1.3.6 断言）。
- 方案与推演：`docs/方案-USB供电防倒灌-自锁门控.md`；问题台账 FB-026。

**api 不变（仍 2）**，`/api/info` 增 `usb`，`/api/settings` 增 `line_v`。分区表零变动，
可从 R1.3.5 直接网页 OTA。编译：RAM 46,764 B（14.3%）/ Flash 1,045,392 B（79.8%），0 告警。


## [R1.3.5] 2026-11-05 —— 设备联网：多 WiFi 记忆 + 热点转发

> 2026-11-06 增补：门户窗口（有网也弹一次）、配网扫描、帧缓冲提前分配，见本节末尾。

> 功能批：设备从「只能开热点」变成「也能连路由器」。**默认关闭**（`net_on=0`），
> 老设备升级后行为与 R1.3.4 完全一致。

### 新增
- **多 WiFi 记忆**：最多保存 8 个上游网络（NVS `wn` + `wlist` blob 784 B）。开机 / 唤醒后
  按「上次成功的优先，其余按保存顺序」依次尝试，单个超时 12 s，全部失败退避 15 s 重试。
  连不上只影响外网，热点、传图、轮播、休眠全部照常。
- **热点转发（NAPT）**：STA 拿到 IP 后 `esp_netif_napt_enable()`，让连本机热点的设备
  也能上网。sdkconfig 打开 `CONFIG_LWIP_IP_FORWARD` + `CONFIG_LWIP_IPV4_NAPT`（缺一不可）。
- **DNS 跟随**：NAPT 只转发 IP、**不带 DNS relay**，若不改 DHCP 下发的 DNS，客户端能
  ping 通却解析不了域名。故转发生效时把 DHCP DNS 改为上游 DNS；断开 / 关闭转发时恢复
  `192.168.4.1`，保留原有门户劫持。
  > 2026-11-06 修订：该做法已撤销，改为 DHCP 恒发 `192.168.4.1`、由本机代答/转发
  > （客户端在租约内会一直用下游给的那份 DNS，换 DHCP 值关不住门户时间窗）。详见增补段。
- 新接口 `GET/POST /api/net`；`/api/info` 增加 `net_on` / `napt` / `sta_connected` /
  `sta_ssid` / `sta_ip` / `sta_rssi`（契约见 CONTRACT §6.3）。
- **扫描附近 WiFi 配网**（`GET /api/scan`，契约 §6.3.4）：主动扫全信道 80~120 ms/信道，
  同 SSID 取最强、按 RSSI 降序、排除本机热点，最多回 16 条 `{ssid,rssi,lock}`。
  页面「联网」卡片加「扫描附近 WiFi」按钮，点结果直接把名称填进输入框，
  只需再输密码 —— 不用手打 SSID。**只手动触发，绝不轮询**（扫描要把射频挪离热点信道，
  期间客户端会卡 1~2 s）。
- 控制页新增「联网（上游 WiFi）」卡片：联网 / 转发开关、已保存列表（可逐个删除）、
  添加网络、当前连接状态与信号强度。

### 修改
- WiFi 模式 `WIFI_MODE_AP` → `WIFI_MODE_APSTA`；**AP 侧行为零改动**
  （SSID / 密码 / 默认开放 / 门户劫持均不变）。
- **AP 信道跟随 STA**：APSTA 共用一个射频，STA 连上后 AP 必须停在该信道。原先固定的
  信道 6 只在未连 STA 时生效；`netif_ap_apply()` 在已连接时先读当前信道再写配置，
  避免把 STA 踢下线。

### 涉及文件
- `src/settings.h` / `settings.c`：`sett_wifi_t`、5 个新键、网络列表增删改查
- `src/netif_ap.h` / `netif_ap.c`：APSTA、连接任务、NAPT、DNS 跟随、扫描（`netif_sta_scan`）
- `src/main.c`：`/api/net` + `/api/scan` 路由、`/api/info` 扩展、启动时拉起 STA 任务
- `sdkconfig.defaults`：`LWIP_IP_FORWARD` / `LWIP_IPV4_NAPT`
- `page/index.html`、`src/index_html.h`、`src/version.h`、`docs/CONTRACT.md`（新增 §6.3）

### 影响范围与注意事项
- **老设备升级后不会自动联网**（`net_on` 默认 0），需进页面打开开关并添加 WiFi。
- 内存：settings 结构约 +790 B 静态 RAM；STA 任务 3.5 KB 栈；NAPT 转发路径多占 8~16 KB pbuf。
- APSTA 单射频分时，转发吞吐约为单 STA 的一半（够配置页与取图，不够看视频）。
- `api` 仍为 2，帧格式、分区表、帧头零变动，可正常 OTA。

### 增补 2026-11-06

- **门户窗口（有网也弹一次）**：DHCP 恒下发 `192.168.4.1`，由 `captive.c` 自己决定
  「劫持还是转发上游」。客户端连上热点后 60 s 内只劫持系统探测域名（其余照常解析，
  网络同时可用）；60 s 后全部放行，手机判定有网并自动关门户页。
  改动：`captive.c` 新增 DNS 转发（600 ms 超时）+ 探测域名白名单 + 窗口；
  `netif_ap.c` 删掉「NAPT 时改 DHCP DNS」的逻辑（那会让客户端在租约内绕过设备），
  新增 `netif_upstream_dns()` / `netif_shutdown_before_sleep()`，`AP_STACONNECTED` 时开窗。
- **配网扫描**：`GET /api/scan` + 页面「扫描附近 WiFi」，点一条直接填 SSID。
- **帧缓冲提前分配**：`frame_prealloc()` 移到 `app_main` 最开头。R1.3.5 静态内存比 R1.3.4
  多 2.2 KB，启动中段最大连续块只剩 118,784 B，不够 120,000 → OOM 无限重启。
- **NAPT 网卡修正**：`esp_netif_napt_enable()` 必须传 **AP** 网卡（内网侧），传 STA 时
  返回 `ESP_OK` 却一个包都不转发（「看着都对就是没网」）。
- 深睡前先 `esp_netif_napt_disable()` 再 `esp_wifi_stop()`。
- **大图预览「显示到屏幕」**（移植社区 PR #3）：预览层新增按钮，点击后把该槽直接刷上屏，
  不必回图库再双击切图。固件新增 `POST /api/carousel/show?slot=N`，只校验并投递显示
  事件，刷屏由 `display_task` 异步执行，应答不等刷屏完成（四色整屏 2~45 s）。
  页面用**有界轮询**（≤60 s）等 `/api/info` 的 `store_cur` 变成目标槽再刷新图库，
  避免固定延时拿到旧 `cur`；有界是刻意的——无限轮询会让 `power_activity()` 持续
  续命、设备永不休眠。
- **超时动作为「关机」时不再定时唤醒**（同 PR #3）：无自锁电路时 `power_self_lock_off()`
  会退回深睡，若仍按 `wake_s` 挂定时器，「关机」实际会变成「定时开机」。
  现只有 `timeout_action == SETT_ACTION_SLEEP` 才设定时唤醒。
- **文字拖动性能与手势**（移植社区 PR #4）：拖动时不再每帧 `putImageData` + 全量重画
  所有文字，改为「静态画布（底图 + 未选中对象，按叠放顺序分层缓存）+ 每帧只画当前
  文字」，文字度量与缩放比例在起手时固定，避免拖动中跳变；同时禁用浏览器整页
  双指缩放（Cropper 裁剪区的图片缩放不受影响）。

## [R1.3.4] 2026-10-20 —— 电池电压读数修复 + 轮播删除健壮性

> Bug 批（版本号第三位 +1）：修两个实测问题 ——
> ① 开机后电量一直显示「未连接」，刷新几次才偶尔出值（FB-019）；
> ② 图库删除偶发 HTTP 400，且存在误删相邻照片的风险（FB-020）。

### 修复
- **「上传并刷新」不再占轮播槽**（FB-018）：控制页两个上传按钮此前都带 `save=1`，
  差别只是后者多了 `noshow` —— 想临时换一张图也会整槽擦写 128 KB、挤掉一个轮播位。
  现在「上传并刷新屏幕」走**不带 `save`** 的 `/api/frame`（只显示、不占槽、不擦 flash，
  也不再白传缩略图），「上传到图库」才用 `save=1&noshow=1`。固件本来就支持这两种语义，
  属于纯页面改动。
- **电池「未连接」误报**（FB-019）：旧实现要求**跨请求连续 3 次**采样有效才返回数值，
  而 `/api/info` 每次只采样一次、控制页又只在打开时请求一次 ⇒ 计数器永远到不了 3，
  **首次打开必定显示「未连接」**。改为**一次调用内连采 12 次取中位数**，
  并以**极差**（max−min > 500 mV）判悬空；单次请求即返回稳定电压。
  页面保持不轮询（轮询会让 `/api/info` 的 `power_activity()` 不断续命、设备永不休眠）。
- **删除槽偶发 400**（FB-020）：`POST /api/carousel/delete` 不再把所有失败压成 400——
  槽越界 → **404**、取锁超时 → **503**、元数据提交失败 → **500**，并打印带
  `slot` / `phys` / `count` / `alive` 的日志，失败原因一眼可辨。
- **删除不再搬移数据（FB-020 根治）**：新增 NVS 位图 `alive`（1 B，bit i = 物理槽
  i 有效），删除只清一个 bit + `count--` / `cur` 修正，**一次 `nvs_commit`、
  flash 零擦写、耗时 <20 ms**。原实现要把后续槽整体前移：删最前一张要搬 7 个槽，
  ≈**224 扇区擦除 + 742 KB 写入、约 10 秒持锁** —— 这正是「删除卡住 → 重复点击 →
  400 / 误删」的根因，也是每次删除白擦 896 KB。搬移路径连同其「损坏槽中断删除」
  的问题一并消失。

### 修改
- 控制页图库增加**并发闸门**：删除 / 清空期间禁用 × 按钮、网格降透明度并显示
  「正在删除…」。原实现是「整槽擦写 + 后续槽逐个前移」，删前面的图需数秒到十余秒；
  该窗口内重复点击会携带**过期索引**，轻则 404、重则**静默删掉相邻的另一张**。
  R1.3.4 起删除已在毫秒级完成，闸门保留为双保险（弱网 / 多端并发仍可能撞车）。
- 删除 / 清空失败后同样刷新图库（让索引立即回正），并显示服务端返回的具体原因
  （404 提示「这张图已不在」、503 提示「设备正忙」、其余显示响应正文）。
- `store_delete_slot()` 返回值语义化：`STORE_DEL_OK / EBAD / EBUSY / EIO`（原为笼统 -1）。
- 槽位语义明确为**逻辑序号**：物理槽由 `alive` 位图决定、允许留空洞；新图优先写到
  末尾之后的空位，末尾已满才回填最早的空洞（回填时 `cur` 由 `st_phys2idx()` 反查）。`count` 由 `popcount(alive)` 推导；老设备无 `alive` 键
  → 启动时按 `(1<<cnt)-1` 迁移，与旧物理布局逐槽等价。`/api/carousel/list` 与
  `/api/carousel/full` 改为经 `store_slot_phys()` 换算偏移（原先直接 `idx * SLOT_SZ`，
  物理槽不连续后会导致图库缩略错位）。

### 涉及文件
- `src/power.c`（`power_battery_mv()` 重写：多采样中位数 + 极差判悬空）
- `src/store.c` / `src/store.h`（`alive` 位图槽位映射、O(1) 删除、删除返回码、失败日志）
- `src/main.c`（删除处理器错误码映射）
- `src/version.h`（R1.3.4 + 变更块）
- `page/index.html`（`caroLock()` / `caroFail()`、删除与清空流程重写、`.galDel:disabled`；
  `buildAndUpload(mode)` 双通道上传：刷新不入库 / 入库不刷新）
- `src/index_html.h`（重新固化）
- `docs/CONTRACT.md`（§7 删除接口状态码、§8 电池采样语义、§9 槽位映射与零擦写删除）
- `tools/smoke_page.js`（新增 R1.3.4 断言）

### 影响范围与注意事项
- `api` 仍为 2，分区表与帧格式零变动 → 可从 R1.3.3 直接网页 OTA。
- ★ **删除已变为 O(1)**：不再搬移任何数据，满库删第一张从约 10 秒（擦 224 扇区 /
  写 742 KB / 持续持锁）降到 **<20 ms**，flash 零擦写。原「删前面的图慢」的问题
  从此消失；页面的删除闸门保留为弱网 / 多端并发的双保险。
- **升级自动迁移**：老设备 NVS 里没有 `alive` 键，启动时按 `(1<<cnt)-1` 生成，
  与旧的物理连续布局逐槽等价，已有轮播图不会丢；`popcount(alive)` 与 `cnt`
  不一致时以位图为准修正计数。
- ⚠️ **物理槽允许留空洞**：这是设计内的正常状态，删除后不整理、不压缩。
  对外 `slot` 始终是逻辑序号（0..count-1），页面与既有调用方无需改动；
  但**任何直读 flash 的新代码都必须经 `store_slot_phys()` 换算**，不可自算 `idx*槽长`。
- ⚠️ 电池电压仍是**未标定换算**（`BAT_FULLSCALE_MV 3100` 名义值）；若读数整体偏差，
  需按万用表实测值重新标定该常量。


---

## [R1.3.3] 2026-10-19 —— 电源管理：超时动作（休眠 / 关机）+ 定时唤醒自动切图

> 功能批（版本号第三位 +1）：「休眠与唤醒」升级为「电源管理」——超时不再只能是休眠，
> 也可以直接断电关机；定时唤醒后可按开关自动切到下一张。

### 新增
- **超时动作（`timeout_action`）**：空闲达到「超时」时长后，可选**休眠**（默认，行为同旧版）
  或**关机（断电）**。
- **定时唤醒后自动切图（`wake_show`，默认开启）**：`wake_reason = timer` 的启动会投递
  `UI_EV_CAROUSEL_NEXT`，由 `display_task` 切到下一张；图库为空则无动作。
- **关机实现 `power_self_lock_off()`**：GPIO2 拉低 → MOS 自锁失电 → 断电。有自锁电路时
  约 100 ms 掉电、函数不返回；无自锁电路（USB 供电 / 未装 MOS）时拉低无效，1 s 后退回深睡。

### 修改
- 页面「休眠与唤醒」→「电源管理」：「休眠」改名「超时」；新增「超时动作」下拉；
  选「关机」时隐藏「自动唤醒 / 唤醒后切图」；底部注明关机依赖 GPIO2 自锁硬件。
- `/api/settings` 增加 `timeout_action`、`wake_show` 两个字段（GET 读出 / POST 写入）。
- 新 NVS 键 `to_act` / `wake_show`；老设备无键 → 休眠 / 开，升级行为不变。
- **WiFi 默认发射功率由「中（10dBm）」改为「低（8.5dBm）」**。只影响出厂默认值：
  已有 `wifi_pwr` 键的设备升级后保持原设置（升级不重置），需要在「热点设置」里手动改。
  页面下拉文案同步（低 = 默认），提示改为「连不上 / 传输不稳时调高」。

### 涉及文件
- `src/settings.h` / `src/settings.c`（两个新字段 + setter + 默认值）
- `src/power.h` / `src/power.c`（`power_self_lock_off()`）
- `src/main.c`（超时动作分流、定时唤醒切图、API 读写）
- `src/version.h`（R1.3.3 + 变更块）
- `page/index.html`（电源管理区块 + `syncPowerUI()`）
- `src/index_html.h`（重新固化）
- `docs/CONTRACT.md`（新增 §5.3；`/api/settings` 字段表）
- `tools/smoke_page.js`（+5 条断言）

### 影响范围与注意事项
- `api` 仍为 2，分区表与帧格式零变动 → 可从 R1.3.1 / R1.3.2 直接网页 OTA。
- ⚠️ **关机能力依赖硬件**：只有带 GPIO2 自锁（MOS 一键开机）的板子才能真断电；
  无自锁电路时拉低无效，设备会退回休眠。
- ⚠️ 超时设为「不超时」（`sleep_s = 0`）时，休眠与关机**都不执行**。
- ⚠️ 选「关机」时自动唤醒不起作用（已经断电），页面已隐藏相关设置项。

## [R1.3.2] 2026-10-19 —— 按键消抖 / 单击双击 / 20 s 长按 + 刷屏解耦 + 唤醒来源识别

> 缺陷批（版本号第三位 +1）：R1.3.0 引入「按键切图」后暴露出两个问题 —— 单击一次会连刷两张图、
> 长按计时被整屏刷新阻塞。本版把按键识别重写为消抖状态机、把刷屏从按键任务里摘出去，
> 并顺带修掉轮播元数据与刷屏顺序的几处隐患；同时新增「唤醒来源」识别，供后续按来源分流功能。

### 新增
- **按键消抖**：`BTN_SAMPLE_MS = 20 ms` 采样、同一电平连续 `BTN_DEBOUNCE_N = 3` 次一致
  才认稳定（约 60 ms 消抖）。机械触点弹跳不再产生重复动作。
- **单击 / 双击分级**：单击 = 只唤醒（重置空闲计时），**不刷图**；
  双击（两次按下间隔 ≤ `BTN_DOUBLE_MS = 400 ms`）= 切到下一张。
- **UI 事件队列 + 独立显示任务**：新增 `ui_post()` / `display_task`，队列深度
  `UI_QUEUE_LEN = 4`。按键任务只投事件、不碰屏幕，刷屏统一由 `display_task` 串行执行。
  后续新增刷屏触发源（定时轮播 / 页面按钮 / 传感器等）只需 `ui_post()` 一个事件。
- **唤醒来源识别（`wake_src_t`）**：`button` / `timer` / `power_on` / `other` 四种，
  由 `power_wakeup_causes()` 位图判定。两源同时命中时**按键优先**（用户在场，按键语义更该生效）；
  位图为 0 视为上电/复位。`/api/info` 新增 `wake_reason`（字符串）与 `wake_bits`（原始位图），
  控制页「设备信息」显示「本次唤醒」。后续按来源分流功能统一读 `wake_src()`，
  不再各处直接调 `esp_sleep_*`，避免判断分叉。

### 修改
- **长按恢复出厂 5 s → 20 s**（`HOLD_RESET_S`）。
- **深睡唤醒语义**：唤醒那一击只用于唤醒，不再自动切图。
  - 任务启动瞬间键**已松开** → 此后 `BTN_WAKE_ARM_MS = 1.5 s` 内的首次单击视为
    「双击的第二击」，直接切图（本版由 2.5 s 收紧到 1.5 s：等太久反而像没响应，
    错过就再按一下，用户明确接受）；
  - 任务启动瞬间键**仍按住** → 按着的这一下就是第一击本身，松手只算单击。
- **按键任务提前启动**（`power_init()` 之后、上电约 0.3 s），双击第二击更能被采到；
  `display_task` 最后启动，确保 store / epd / frame 就绪后才消费事件。
- 长按期间持续刷新活动计时，避免空闲休眠先把设备睡掉、20 s 长按走不完。
- 控制页按键说明同步：图库卡片改「双击设备按键切到下一张（单击只唤醒、不切图；
  长按 20 秒恢复出厂）」，GPIO 设置提示改「按住唤醒键 20 秒可恢复出厂」。

### 修复
- **单击一次连刷两张图**：`button_task` 的唤醒状态 `pending` 在短按分支里从未清零，
  松手切图后下一轮 50 ms 采样又命中「补切」分支。重写后状态机一次性消费动作，不再重复触发。
- **长按计时被刷屏阻塞**：旧实现在按键任务里直接调 `carousel_next()`（整屏刷新 2~4 s），
  期间采样停摆，长按阈值实际被拉长。解耦后计时与实际按住时长一致。
- **刷屏失败仍推进轮播指针**：`carousel_next()` 原来先写 NVS 再刷屏，刷屏失败时 `cur`
  已前移 → 下次按键会「跳过一张」。改为**刷屏成功才写 NVS**，失败保留原 `cur` 并打 WARN。
- **轮播元数据重复提交**：`store_meta_set()` 对 `cnt` / `cur` 各 commit 一次 —— 每次切图
  写 2 次 NVS（长期按键轮播明显增加磨损），两次提交之间掉电还会留下「count 已变、cur 是旧值」
  的半套状态。新增内部 `st_nvs_set_u8s()` 多键一次提交，`store_meta_set()` / 存图 /
  删除槽 / 清空四处一并改为单次 commit。
- **长按 5.00–5.25 s 松手的盲区**：随状态机重写自然消失 —— 现在松手时未达 20 s 一律按单击
  处理，不再存在「既不切图也不恢复出厂」的中间态。

### 涉及文件
- `src/main.c`（按键状态机、UI 队列、`display_task`、任务启动顺序、`HOLD_RESET_S`、
  唤醒来源枚举、`carousel_next` 刷屏顺序）
- `src/store.c`（新增 `st_nvs_set_u8s()` 多键一次提交；4 处调用点合并）
- `src/version.h`（R1.3.2 + 变更块）
- `page/index.html`（两处按键文案、设备信息加「本次唤醒」+ `<meta name="moink-page-version">`）
- `src/index_html.h`（由 `make_index_header.py` 重新固化）
- `docs/CONTRACT.md`（§5.1 按键与刷屏解耦；新增 §5.2 唤醒来源；`/api/info` 字段；
  按键表与恢复出厂说明改 20 s）
- `README.md`、`docs/入门教程.md`、`flash_kit/使用说明.txt`
- `tools/smoke_page.js`（按键断言改为新语义 + 唤醒来源断言）

### 影响范围与注意事项
- `api` 仍为 2，分区表与帧格式零变动 → 可从 R1.3.0 / R1.3.1 直接网页 OTA。
- ⚠️ **设备行为变化**：以前「按一下就切图」，现在**按一下只唤醒**，要**双击**才切图；
  长按恢复出厂由 5 秒延长到 **20 秒**（误触风险大幅降低，但需要按更久）。
- ⚠️ 深睡唤醒到按键任务启动之间约 0.3 s 无法采样：若双击的两下都落在该窗口内，
  只会被识别为单击（不切图），再补按一下即可 —— 属启动时序的物理限制。
- 按键已与刷屏解绑：后续新增刷屏触发源无需改动按键逻辑。

---

## [R1.3.1] 2026-10-18 —— 排线档引脚改版 + 电池分压改 1M:1M

> 硬件适配批：实装排线的接线与旧「排线」预设不符，本版把该档引脚整体改版；
> 同批把电池分压电阻标注更新为 1M:1M（**分压比值未变**）。

### 修改
- **「排线」预设（`gpio_preset=1`）引脚改版**，与实装排线一一对应：
  `ADC=0` / `KEY(唤醒)=1` / `LOCK(自锁)=2`（固定）/ `BUSY=3` / `RST=4` / `DC=5` / `CS=6` / `SCK=7` / `DIN(MOSI)=10`。
  旧档（`SCK=7 MOSI=10 CS=6 DC=4 RST=3 BUSY=1`、唤醒 5、ADC 0）作废。
  - 数组序仍为 `[ADC, WAKE, SCK, MOSI, CS, DC, RST, BUSY]`，新值 `{0,1,7,10,6,5,4,3}`。
- **电池分压标注改为 1M:1M**：比值仍为 `(1M+1M)/1M = ×2.0`，与 100k:100k 相同，
  故 `BAT_DIV_NUM/BAT_DIV_DEN` **保持 200/100 不变**，仅更新源码注释、契约与 README。

### 涉及文件
- `src/settings.c`（`PIN_PRESETS[GPIO_PRESET_LINE]` + 注释）
- `src/power.c`、`src/power.h`（分压标注，新增 1M 高阻采样提示）
- `src/version.h`（版本号 + 本变更块）
- `page/index.html`（仅 `<meta name="moink-page-version">` 升 R1.3.1，功能逻辑未动）
- `src/index_html.h`（由 `make_index_header.py` 重新固化）
- `docs/CONTRACT.md`（GPIO 表排线列 + 分压说明）、`README.md`、`docs/入门教程.md`

### 影响范围与注意事项
- **默认档 / 整合板档 / 自定义档不变**，`api` 仍为 2，分区表未变 → 可从 R1.3.0 直接网页 OTA。
- 已在「排线」档的设备升级后自动套用新表（`gpio_preset` 仍为 1，无需重选）；
  若此前用「自定义」档手工填过旧排线脚位，**需按新接线重选一遍**。
- 控制页无需改逻辑：脚位由 `/api/settings` 的 `pins[8]` 下发，页面未写死排线脚位。
- ⚠️ **1M 高阻源（≈500 kΩ 输出阻抗）会让 ADC 读数偏低**：硬件上建议 ADC 端并联 100 nF 到地；
  换板后需按实测复核 `BAT_FULLSCALE_MV`（当前 3100 mV @ 12 dB），否则电量百分比可能整体偏小。

## [R1.3.0] 2026-10-13 —— 多图轮播图库（FB-017 第二部分）

> **版本号基线重置**：本版内容 = 内部迭代 R1.3.1~R1.3.7 的全部已验证功能，
> 内部编号整体作废、不再作为发布号（映射见 `src/version.h` 的 R1.3.0 说明块）。
> 本版正式基线重新编号为 **R1.3.0**。R1.2.0 预留的 store 分区（底座）在本版正式启用。

### 新增
- **轮播存储（固件）**：`store_save_frame()` 整槽写入「16B 帧头 + 2bpp 载荷」、`store_load_slot()` 读回、
  `store_delete_slot()` 删除并紧凑前移、`store_thumb_frame()` 4x4 抽稀众数色缩略帧（无预存缩略时的兜底）；
  轮播元数据（张数 count / 当前槽 cur）存 NVS 命名空间 `store`；槽位 8 × 128 KB。
- **接口（固件）**：
  - `POST /api/frame` 新增 query：`save=1`（存槽并显示）、`save=1&noshow=1`（只存不显示）、
    `tlen=N`（随帧携带离线预生成的缩略载荷，body = 帧头+帧载荷+缩略头+缩略载荷）。
  - `GET  /api/carousel/list`：元数据 + 每槽缩略图（`fmt=2` 彩色 JPEG base64；`fmt=1` 2bit 抽稀帧）。
  - `GET  /api/carousel/full?slot=N`：整帧二进制（16B 头 + 2bpp 载荷），供网页大图预览。
  - `POST /api/carousel/delete?slot=N`：删除该槽并紧凑前移。
  - `POST /api/carousel/clear`：清空轮播（只清 NVS 元数据，不擦 flash）。
  - `/api/info` 新增 `store_count` / `store_cur`。
- **按键语义（固件）**：短按 = 循环切到下一张（含深睡唤醒的那一次按下，即「按键唤醒即切图」）；
  长按 5 s 仍为恢复出厂。
- **控制页**：「设备轮播图库」卡片——8 格缩略图网格、点击看大图（整帧解码预览）、× 删除、清空轮播。
- **控制页**：「仅上传」按钮（存入轮播但不刷屏）；「上传并刷新屏幕」= 存入轮播并刷屏。
- **控制页**：高级设置滑块旁「默认」角标可点击，恢复该项默认值（13 个滑块全部生效）。

### 修改
- 上传语义：由「只显示不存」变为「**追加到轮播末尾**」（槽号 = count）；轮播满 8 张时固件返回
  **HTTP 507** 拒绝，不再 round-robin 覆盖最早一张。
- 缩略图方案：2bit 抽稀缩略在手机彩色屏上放大必现色块，最终改为网页端从**未量化的彩色合成图**
  离线生成 **69×96 JPEG**（质量 0.72，约 2~3 KB）随帧上传，缩略头以 `fmt=2` 标记；
  `fmt=1` / 无预存缩略的老图自动回退固件 4x4 现算。
- `store` 分区由「只探测不读写」（R1.2.0 底座）变为真正读写。
- httpd 任务栈 4096 → 8192（`/api/carousel/list` 分块组装 base64 需要）；
  `max_uri_handlers` 16 → 32。
- 请求接收容错：`httpd_req_recv` 返回 0（超时）时改为短暂等待重试，弱信号下不再直接判 `body truncated`。

### 修复
- **httpd handler 溢出 → 启动 abort 循环**：内部迭代早期把 `max_uri_handlers` 设为 16/17，
  而实际注册约 19 条路由（16 条业务 + OTA + captive 兜底），注册 captive 兜底时
  `ESP_ERR_HTTPD_HANDLERS_FULL` 触发 `ESP_ERROR_CHECK` abort、无限重启、WiFi 热点起不来。
  本版直接设 32 从根上解决。
- **彩色 JPEG 缩略「部分成功、部分回退色块」**：接收侧（`frame.c`）与写库侧（`store.c`）的
  缩略长度上限仍是 `STORE_THUMB_LEN`(7500)，而彩色 JPEG 普遍 7~15 KB → 超限缩略被静默丢弃。
  两处上限统一为 `STORE_THUMB_JPEG_MAX`(20000)。旧图（`fmt=1` / 无缩略）仍回退 2bit，删除重传即升级。
- **`/api/carousel/list` 峰值堆内存过高（约 60 KB）**：改为单槽循环 + 按实际缩略大小分配 +
  base64 分块发送（块长取 4095 = 3 的倍数，修复跨块三元组截断），峰值降到「实际缩略大小 + 约 5.5 KB」。
- 多图批量上传 FileList 活引用失效（只有第一张成功）——批量入口整体移除，单图管线无此问题。

### 涉及文件
- `src/store.[ch]`（新实现）`src/frame.[ch]` `src/main.c` `src/version.h`
- `page/index.html` + `src/index_html.h`（重新固化）
- `docs/CHANGELOG.md` `docs/CONTRACT.md`

### 影响范围与注意事项
- 帧格式契约 **api=2 零变动**、**分区表零变动** → 可从 R1.2.2 直接网页 OTA 升级，无需线刷。
- 旧分区表（无 `store` 分区）设备：`store_slots=0`，轮播自动不可用，其余功能不受影响。
- 轮播满 8 张后上传返回 507，需先删除或清空；删除会触发后续槽前移（每移动一槽一次整槽擦写）。
- 升级不重置用户设置（沿用 R1.2.2 语义：只清 `a1_mode` / `a11_var` 两个废弃键）。
- 入仓整合时的补齐动作：`docs/CONTRACT.md` 已同步本轮播契约；`flash_kit/` 已按 R1.3.0 重新打包
  （旧 R1.2.2 三件清除）；`sdkconfig.moink` 的日志等级已回退到 ERROR（提交基线，与 `sdkconfig.defaults` 一致）。


---

## [R1.2.2] 2026-10-10 —— 屏幕设置精简 + GPIO 接法可配 + MOS 自锁 IO + 取消升级强制重置

> **已发布（tag `R1.2.2`，`--latest`，2026-10-10 发布，替换并删除旧 tag `R1.2.0`）。**
> Release 资产：`MoInk-FlashKit-R1.2.2.zip` / `moink_R1.2.2_merged.bin` / `moink_R1.2.2_app.bin` / `page-R1.2.2.html`。
> 真机验收按五项清单（V1 升级 + 设置保留 / V2 控制页热更 / V3 A1 屏 / V4 GPIO 四档 / V5 左右镜像），
> 详见 `flash_kit/使用说明.txt` 与 GitHub Release 说明。

### 新增
- **GPIO 设置**：SPI 六线（SCK/MOSI/CS/DC/RST/BUSY）与电池 ADC、唤醒键改为**运行时可配**，
  提供四档 —— `默认`（SCK4/MOSI6/CS7/DC1/RST3/BUSY10，唤醒5，ADC0）、
  `排线`（7/10/6/4/3/1，唤醒5）、`整合板`（4/3/5/6/7/10，唤醒1）、`自定义`。
  自定义由页面逐个选 IO（已选 IO 自动从其它下拉移除；ADC 限 GPIO0–4、唤醒限 GPIO0–5）；
  固件侧 `pin_cfg_valid()` 做白名单（仅 GPIO0..10）+ 去重 + 避开自锁脚校验，非法直接 400。
- **MOS 一键开机自锁脚 GPIO2**：`app_main()` 第一件事就把 GPIO2 配置为输出并拉高
  （早于 NVS / WiFi / 屏初始化）；深睡前 `gpio_hold_en()` + `gpio_deep_sleep_hold_en()`
  锁存电平，避免数字域掉电导致外部自锁电路断供。
- **`POST /api/reboot`**：改 GPIO 后由页面「保存并重启」调用；先应答再重启。

### 修改
- **屏幕设置去掉「A1 驱动」二级菜单**：A1 真机验收通过后只保留 768×552 顺序直写一种策略，
  800×600 对照诊断档**连同固件接收路径一并删除**（`A1_NATIVE_PROF` / `row_a1()` /
  `epd_write_frame_a1_seq()` / `epd_set_a1_mode()` / `a1_mode_name()` 全删）。
  `epd_drv.c` 由 24,490 B 缩至约 20,850 B。
- **引脚由编译期宏改为运行时读取**：`EPD_PIN_*` 宏删除，改由 `settings_pins()` 提供；
  `epd_drv.c` / `power.c` 在 `epd_init()` / `power_init()` 时载入。ADC 通道按引脚推导
  （GPIO0..4 = ADC1_CH0..CH4）。
- **接口字段调整**：`/api/info` 与 `/api/settings` 去掉 `a1_mode`；`/api/info` 增 `gpio_preset`，
  `/api/settings` 增 `gpio_preset` + `pins[8]` 数组。
- **撤销「每次固件升级强制重置设置」**：`settings_reset_for_upgrade()` 改为**只清理本版
  已废弃的键**（`a1_mode` / `a11_var`），`panel` / `hflip` / `wifi_pwr` / `gpio_preset` +
  8 个引脚键 / `sleep_s` / `wake_s` / `ap_ssid` / `ap_pass` 全部原样保留。
  全量重置会误伤描述硬件的项 —— A1 设备升级后按 A0 驱动、排线 / 整合板接法按默认引脚启动，
  用户升级完得重新配一遍，甚至先看到「屏不亮」。
- 帧几何校验收窄：`epd_frame_geom_ok()` 对 A0 / A1 都只接受 768×552。
- **电池分压比按硬件改为 100k:100k（×2.0）**：原 470k:100k（×5.7）与实装分压电阻不符，
  会把电量整体放大 2.85 倍（正常电池被判成超 4600 mV 而显示「未连接」）。
  `BAT_DIV_NUM` 570 → 200，满量程标定 `BAT_FULLSCALE_MV` 3100 mV 不变，待实机复核。

### 修复
- 无（本版为功能批）。

### 涉及文件
- 固件：`src/settings.h`、`src/settings.c`、`src/epd_drv.h`、`src/epd_drv.c`、`src/power.c`、
  `src/main.c`、`src/version.h`、`src/index_html.h`（重新固化）
- 页面：`page/index.html`
- 门禁：`tools/smoke_page.js`（同步断言）、`tools/check_frame.py`（删除 800×600 自测段）
- 文档：`docs/CONTRACT.md`、`docs/CHANGELOG.md`

### 影响范围与注意事项
- **api 仍为 2**：帧头格式（16B 头 + 2bpp 载荷）零变动，只是不再接受 `hdr[2]=2` 的 800×600 帧。
  ⇒ 老版本控制页（会发 800×600）配新固件时，该档传图会被 `400` 拒绝；控制页与固件须同批交付。
- **改 GPIO 必须重启生效**：SPI 总线与 ADC 通道只在启动时按引脚初始化，运行中不可重映射。
- **升级不再重置任何用户设置**（含屏型与 GPIO 接法），升级前后行为一致，热点名与密码也保留。
  唯一例外：**首次**从 ≤R1.2.1 升到 R1.2.2 时 NVS 里还没有 GPIO 键，会落到「默认」档 ——
  排线 / 整合板接法的设备需进页面选对应档并重启一次（此后升级不再复现）。
- ⚠️ 自锁脚 GPIO2 是 ESP32-C3 的 **strapping 脚**，外部自锁电路应避免强拉低；
  深睡期间的 `gpio_hold` 保持能力需真机确认。
- 回归门禁（全绿）：`check_frame.py` / `smoke_page.js` / `_r110_regress.js` / `check_algo.py`。

---

## [R1.2.1] 2026-10-04 —— captive portal 修复 + WiFi 默认功率调整

### 修复
## 修复captive页面无法自动打开问题 具体如下：
- HTTP 在业务路由之后注册 GET 通配兜底，修复 OS 探测请求直接 404、无法进入门户处理函数的问题。
- 探测统一返回带非空 HTML 正文的 `303 + 绝对门户 URL` 并禁用缓存，避免 Vivo 将
  相对地址解析成 `file:///`，同时覆盖带查询参数及未知厂商的探测路径；DHCP 停服后
  正确配置本机 DNS，再重启 DHCP。
- 不再下发 DHCP Option 114：该选项按规范必须指向带可信 TLS 证书的 Captive Portal
  JSON API，不能直接填写 ESP32 的 HTTP 页面；错误下发会使 iPhone 只显示“无网络”而不
  打开门户。本项目改由 DNS 劫持和 HTTP 探测重定向触发 iPhone 门户。
- DNS 劫持仅对 A/IN 查询返回 IPv4；AAAA、HTTPS 等查询返回空答案，避免类型不匹配的
  A 记录被 iOS 解析器视为异常响应；支持单个 DNS 包携带多个问题，避免 Apple 解析器
  的整包查询被丢弃。
- lwIP socket 上限调整为 16，HTTP 服务并发连接上限调整为 13，与 Espressif 官方
  captive portal 示例一致，避免 iPhone 并发探测时连接被过早清理。
- Apple 的 `/hotspot-detect.html` 与 `/library/test/success.html` 返回独立的轻量引导页，不再在
  性能较低的 iOS Captive WebSheet 中加载完整配置页。用户点击按钮后复制 `192.168.4.1`，
  页面引导其打开 Safari 粘贴访问；点击后显示“地址已复制、请点完成”的友好页面，同时向
  Apple 后台探测返回严格的标准 `Success`；热点保持连接。手机断开热点后立即清除 Success
  状态，下次连接重新显示提示页；60 秒超时仅作为 WiFi 断开事件丢失时的兜底。
- 选图区域改由原生文件输入框直接接收点击，并将“换图”改为原生关联标签；Android 点选后
  若页面未失焦、隐藏且没有文件变化，才显示 intent 兜底按钮，一键转到系统浏览器继续；
  0.8 秒检测从首次点击开始，连续点击不会重置计时。
- 完整配置页移除 iOS Captive 专用的半尺寸、失焦生成、专用提示和断开热点逻辑；Safari、
  Android 与桌面浏览器统一使用正常页面行为。所有环境点击上传后仍显示合成和上传进度。
- 文字对象改为仅当前页面会话有效，不再写入 `localStorage`；载入时清理旧版本遗留对象，
  且未选中文字对象时主动清空输入框，修复重新打开配置页仍显示上一次文字框的问题。
- 自动探测和 DHCP 门户地址携带 captive 标记；只有该标记存在时才启用失败检测，避免
  手动打开地址或小米浏览器底部文件面板误显按钮。正常拉起相册的 Android、PC 与 iOS
  同样不显示该按钮。

### 修改
- WiFi 发射功率默认档由高（18dBm）调整为中（10dBm），页面默认标记同步更新；
  高/中/低三档及其数值不变。解决部分ESP32 C3 supermini在默认高功率手机很难连接问题。
- 缩放、裁剪图片时松手再做计算，体验更丝滑
- 文本框在localStorage保存导致下次打开时文本仍在问题解决

### 涉及文件
- `src/version.h`、`src/settings.c`、`src/settings.h`、`src/main.c`、`src/netif_ap.c`、`src/captive.c`、
  `src/captive.h`、`src/index_html.h`、`page/index.html`、`tools/smoke_page.js`、
  `flash_kit/flash_on_pc.py`、`flash_kit/使用说明.txt` 及 R1.2.1 发布文件。

### 验证
- Android（小米 18 Pro Max、Vivo X300 Ultra）与 iPhone 13 Pro Max、 Windows captive 已验证
- 手头缺失 Mac OS 设备，未验证

## [R1.2.0] 2026-09-24 —— 版本号合并 + 升级入口合并 + 升级强制重置 + 过时代码清除（FB-015）

> **已发布（tag `R1.2.0`，`--latest`，2026-09-24 发布，替换并删除旧 tag `fw-R1.1.1_page-R1.1.1`）。**
> R1.1.3（A1 驱动收敛 + 设置就地保存状态）未经上机，
> 内容已整体并入本版；验收按文末「真机验收清单」执行。
> **★★ 本版分区表有变（新增 store 存储分区，FB-017 第一部分）：升级到本版必须用 FlashKit
> 线刷（merged.bin 含新分区表），不能从旧版本 OTA。**

### 新增
- **store 原始帧存储底座（FB-017 第一部分）**：分区表新增 `store` 分区（0x2F0000 起，
  1,088 KiB），按 **8 个 128 KB 槽位**规划（单槽容纳最大帧 800×600 2bpp = 120,000 B）；
  本版只做分区探测与容量上报（`src/store.c`，`/api/info` 新增 `store_slots` 字段），
  轮播的上传 / 调度 / 播放在第二部分接入。分区表只能靠整包线刷改写 —— 这正是把存储底座
  提前并入本版的原因：让用户只线刷一次。写入策略按「整槽轮转 + 游标存 NVS」设计，
  延寿依据见 `docs/调研-内置Flash延寿方案.md`。
- **统一升级入口 `POST /api/upload`**：固件与控制页走同一入口，用户只上传一个文件、**不需要判断**
  这次升的是哪一种。固件按请求体**首块内容**嗅探分流 —— 首字节 `0xE9` = 固件；前 1 KB 内出现
  `<!doctype` / `<html`（按 ASCII 小写匹配）= 控制页；其它一律 `400` 且**判定前不擦写任何分区**。
  **不用** `Content-Type`（控制页为规避跨源预检，一律包成 `text/plain` 的 Blob）**也不用**文件名
  （Blob 上传没有 `filename`）。固件 `sniff_kind()` 与页面 `sniffKind()` 是同一套规则，两处源码里
  互相注明「必须同步修改」。
- **单一版本号 `MOINK_VERSION`**：控制页页脚与 `<meta name="moink-page-version">` 与之同源；固化前由
  `tools/make_index_header.py` 断言两处一致，不一致直接拒绝生成内嵌页头（**防版本漂移门禁**，
  已用反向测试验证：把页面 meta 改成 R1.1.3 后生成被拒绝且打印两边实际值）。
- **固件升级强制重置**：`settings_reset_for_upgrade()` —— OTA 校验通过、切槽之后擦除 `panel` /
  `hflip` / `a1_mode` / `wifi_pwr` / `sleep_s` / `wake_s` 六键并回落默认，**保留 `ap_ssid` / `ap_pass`**
  （避免升级后热点改名导致再也连不上）。
- **热更控制页落后于固件时的红字警示**：`/api/info` 保留 `fw` 字段仅供前端比较；运行时 `ver`
  （当前生效版本）低于 `fw` 时状态栏版本号转红，并提示重新上传固件。

### 修改
- **分区表重排（R1.2.0 起生效）**：`ota_0` / `ota_1` 1.5 MB → **1.25 MB**（R1.2.0 app 968 KB，
  槽位余量约 35%）；`web` 960 KB → **384 KB**（页面 143 KB 的 2.7 倍）；余量给
  `store` **1,088 KiB**（1.0625 MiB，8 × 128 KB 槽位 + 64 KiB 预留）。`nvs` / `otadata` / `phy` 不变。
- **`/api/info`**：原 `fw` / `page` 两字段合并为 **`ver`**（当前生效的控制页版本：热更页在用时取其
  meta 版本，否则 = `MOINK_VERSION`）；`fw` 保留一版用于上述落后判定；新增 `store_slots`
  （存储槽位数，0 = 分区缺失）；`api` 不变（仍为 2）。
- **热点设置改单字段语义（FB-014①）**：`settings_set_ap()` 的 `ssid` / `pass` 任一为 NULL 表示
  「保持当前值」，`pass` 空串表示清除密码（热点转开放）；页面「留空 = 保持当前密码」，
  新增「清除密码」勾选（仅已设密码时显示），两者与旧行为兼容。
- **设置保存先应答后应用热点（FB-014②）**：`settings_post_handler` 先把 `200` 应答发回页面，
  300 ms 后再经 esp_timer 一次性回调应用 AP 配置 —— 改名 / 改密码踢掉手机连接时，页面
  已经拿到成功应答，不再依赖「连接被切断后靠回读猜」。
- **控制页状态栏**：`固件 / 页面 / 接口` 三行改为 `版本（`i-verD`）/ 接口（`i-apiD`）`两行。
- **`POST /api/frame` 几何接受规则**：A0 只接受 768×552（原为 A0 / A1.1 各只收自身画像尺寸）。
- **控制页响应加 `Cache-Control: no-store`**：内嵌页与控制页热更响应都加，避免页面随固件更新后
  仍命中浏览器缓存、被误判成「升级没生效」。
- **`tools/make_index_header.py`**：新增版本一致性断言与失败信息。
- **`tools/smoke_page.js` / `tools/_r110_regress.js`**：断言随 R1.2.0 更新（见「影响范围」）。

### 修复
- **FB-014① · 热点密码单字段更新**：原实现要求 `ssid` / `pass` 成对出现，页面总是把空密码一起发
  → 「想改热点名却意外清掉了密码（热点转开放）」。现固件支持单字段更新（缺省 = 保持），
  页面留空不再发送 `pass`，清除密码改为显式勾选「清除密码（改为开放热点）」。
- **FB-014② · 保存先应答后应用热点**：原实现 `settings_post_handler` 先 `netif_ap_apply()`（踢客户端）
  再发应答，改名场景页面收不到 200。现改为先应答、300 ms 后经 esp_timer 延迟应用热点配置。
- **FB-016 · std 标准档纯红杂点**：`page/index.html` 里 std 档红目标色由 `(220,0,0)` 改为 `(230,0,0)`
  （`STD_LUT[0][220]` → `STD_LUT[0][230]`）。实测 220 在屏上出现杂点，调整为 230 以消除杂点（230 为无杂点最低值）。
  仅改 std 档红调色板索引，**不影响算法冻结**（`check_algo.py` 的 `STD_MARK` 不含该索引，
  `quantize` 剥离 std 块后仍与 M7 逐字一致）；`check_algo.py` / `smoke_page.js` 复跑均 PASS。
  （该值原为 FB-002 Stage A 真机定稿值，改动后建议重做一轮纯红样张比对核验。）

### 涉及文件
- 分区表：`partitions.csv`（R1.2.0 起新布局，必须随 merged.bin 整包线刷）
- 固件：`src/version.h`、`src/main.c`、`src/ota_web.c`、`src/ota_web.h`、`src/settings.c`、
  `src/settings.h`、`src/epd_drv.c`、`src/epd_drv.h`、`src/store.c`、`src/store.h`、
  `src/CMakeLists.txt`、`src/index_html.h`
- 页面：`page/index.html`
- 工具：`tools/make_index_header.py`、`tools/smoke_page.js`、`tools/_r110_regress.js`、
  `tools/_r120_patch_drv.py`、`tools/_r120_patch_main.py`、`tools/_r120_patch_page.py`、
  `tools/_r120_patch_gates.py`、`tools/_r120_patch_docs.py`

### 影响范围与注意事项
- **★★ 分区表已变更：升级到本版必须线刷，不能 OTA（FB-017 第一部分）**。R1.1.x 设备
  OTA 本包 `moink_R1.2.0_app.bin` 后可以开机（旧分区表缺失 store 时固件会告警并报
  `store_slots=0`，其余功能不受影响），但**没有轮播存储分区**，且这种升级方式不受支持 ——
  请一律用 FlashKit 刷 `moink_R1.2.0_merged.bin`（含新分区表）。自 R1.2.0 起（同分区表）
  恢复正常 OTA：R1.2.0 → 之后版本可在网页里升级。
- **删除的路由（不向后兼容）**：`POST /api/ota`（含 `?sync_page=1`）与 `POST /api/web` 已整体删除，
  统一改用 `POST /api/upload`。R1.1.x 的旧控制页无法再对本版设备发起升级（收到 `404`），
  页面会提示「设备固件过旧，不含统一升级入口」—— 请先用 R1.2.0 的控制页。
- **删除的过时代码**：A1.1 诊断变体（`EPD_PANEL_A11`、`epd_set_a11_variant()` 与 V1~V8 路径、
  `a11_var` 设置字段与控制页 UI）、A1 交错相位档（旧值 3 / 4）、`MOINK_EMBED_PAGE` 逃生开关与
  `FALLBACK_HTML` 占位页、死代码 `epd_write_frame_v78()` / `epd_write_frame_linear()`、
  `spi_reconfigure_clock()` 与 `A11_V6_SPI_HZ` 降速分支。
- **升级会重置设置**（热点名与密码除外）：`panel` / `hflip` / `a1_mode` / `wifi_pwr` / `sleep_s` /
  `wake_s` 全部回默认。**A1 屏默认档是「768×552 顺序直写」，不需要手动设白边** ——
  页面侧画面参数（风格 / 强度 / 文字 / 旋转 / 方向）仍存在手机 `localStorage`，不受升级影响。
- **api 保持 2**：帧格式、色码、几何、引脚契约均未变（`check_frame.py` PASS、`check_algo.py` 12/12 MATCH）。
- **升级后请人工确认一次 A1 档位下拉是「768×552 顺序」**（`a1_mode` 语义在 R1.1.1→R1.1.3 之间被
  重编号，虽然本版会强制重置为默认值 1，仍建议肉眼确认）。
- 编译体积（0 告警）：RAM **39,492 B（12.1%）**、Flash **968,840 B（新 1.25 MB ota 槽的 73.9%，
  槽位余量约 26%）**；较 R1.1.1 净变化 RAM −608 B / app +3,870 B（store 底座 + FB-014 计时器 +
  控制页增量，扣除驱动与路由删减）。
- 回退：`backups/R1.1.3_pre-R1.2.0/`（含 `src` / `page` / `tools` / `docs` 快照与 `_baseline.txt`）；
  降级包保留 `moink_R1.1.1_app.bin`（首选）与 `moink_R1.1.3_app.bin`。

### 真机验收清单
> **前置：R1.1.x → R1.2.0 必须线刷**（分区表变更）。先按 FlashKit 刷 `merged.bin`，
> 再执行以下各项（V1 / V2 用同版本包重复上传来验证统一入口）。
1. **V1 统一入口·固件**：线刷后，设置页上传 `moink_R1.2.0_app.bin` → 设备重启；`/api/info` 的 `ver` 与
   `fw` 都是 `R1.2.0`；设置项回到默认，**热点名与密码保持不变**。
2. **V2 统一入口·控制页**：上传 `page-R1.2.0.html` → **不重启**，状态栏版本变为热更页版本；
   再上传一个 R1.1.x 旧页（版本号更低）时，状态栏版本号应**转红**并提示重新上传固件。
3. **V3 A1 顺序直写**（并验收 FB-013）：A1 屏默认档出图**满屏无白边、方向正向、无细密条纹**；
   切换「方案A 原生800×600」应看到右 32 列 / 下 48 行被裁（作为对照档预期行为）。
4. **V4 强制重置生效**：升级前把 A1 档位切到「方案A 原生800×600」、改动休眠档；升级后应回到
   「768×552 顺序」与默认休眠档，而热点名 / 密码仍为升级前的值。
5. **V5 存储分区就位（FB-017 第一部分）**：串口日志出现 `store: off=0x2f0000 size=1088 KB,
   8 slot(s) x 128 KB`；`/api/info` 返回 `"store_slots":8`。
6. **V6 热点单字段语义（FB-014①②）**：已设密码的设备上留空密码、只改热点名保存 →
   密码仍在（重连需密码）；勾选「清除密码」保存 → 热点转开放；改名保存时页面应直接
   出现「✓ 已保存并生效」（不再依赖回读兜底）。


---

## [fw R1.1.3 + page R1.1.3] 2026-09-23 —— ⚠️ 验证版（未上机，已整体并入 R1.2.0）

### 新增
- **设置项「就地保存状态」**（控制页）：休眠 / 热点 / 屏幕三处保存按钮后各有一个状态胶囊，
  显示 `保存中…` / `✓ 已保存并生效` / `✗ 未生效：<项名>` / `✗ 保存失败：…` / `⚠ 没收到应答…`。
  根因：全局提示 `#msg` 挂在「图片」标签页里，切到「设备」标签页保存时**写进去的提示不可见**，
  连保存失败都是静默的（社区反馈：「热点设置保存之后没有生效，刷新一下还是原来的……可以加个保存成功的提示」）。
- **保存后回读核对**：POST 之后回读 `/api/settings` **逐字段比对**，只有设备确认落库才报「已生效」——
  不再轻信 `HTTP 200`；读不到时自动重试 3 次 × 2.5 s（覆盖「热点刚切换、手机还没重连上」的窗口）。

### 修改
- 「同步更新页面」复选框改为**默认勾选**（刷固件即顺手把控制页切回内嵌新页面）。
- 热点密码输入框提示由「留空则不修改」改为「**留空 = 清除密码，改为开放**」——与固件真实行为一致
  （`netif_ap_apply()`：`ap_pass` 为空即 `WIFI_AUTH_OPEN`）。原提示与行为相反，属误导。
- 保存成功提示 8 秒后自动淡出；**失败与「待核对」常驻**，直到下一次操作才清除。

### 修复
- 设备页保存设置「无任何反馈」（含保存失败静默）——见「新增」第 1 条。
- `savePanel` 在 `api = 1` 的旧固件上不再谎报「已保存并生效」，改为「✓ 已保存（当前固件 api=1 不支持 A1 档位…）」。

### 涉及文件
- `page/index.html`：新增 `.savestate` 四态样式（busy / ok / warn / err）与
  `saveState / readSettings / verifyFields / postSettings`；三处就地状态位；
  `fwSyncPage` 默认勾选；密码提示语；版本 meta → R1.1.3。
- `src/version.h`：fw / page → R1.1.3（**api 保持 2**）；`src/index_html.h` 重生成（内嵌页 142,208 B）。
- 门禁：`tools/smoke_page.js`（+8 条 R1.1.3 断言）、`tools/_r110_regress.js`（默认新页改指 `page-R1.1.3.html`）。

### 影响范围与注意事项
- **api 保持 2**：未动任何接口与帧格式，未跟进热更的旧页面帧仍被接受。
- 固件本体仅随内嵌页面更新：Flash 61.3% → **61.6%**（+4,150 B，全是页面增量）；RAM 12.2% 不变。
- **R1.1.2 验证包未经上机即并入本版**：本版固件同时含「A1 驱动 768×552 顺序直写」与页面改进，
  刷一次即可完成两项验证；本地不再保留同名 R1.1.2 产物（避免同名不同内容）。
- 门禁：`check_frame.py` PASS、`smoke_page.js` ALL PASS、`_r110_regress.js` ALL PASS
  （768×552 路径与 R1.0.26 逐字节一致）、`check_algo.py` MATCH（基线 B2）；
  固件内嵌页与 `page/index.html` **逐字节一致**。
- 回退：`backups/R1.1.2_pre-R1.1.3/`（page + version.h）、`backups/_docs_pre_r113/`（两份文档）。

## [fw R1.1.2 + page R1.1.2] 2026-09-23 —— ⚠️ 验证版（本地验证包，未发 Release）

### 新增
- 无（本版为 FB-013 驱动收敛，未新增接口与开关；api 保持 2）

### 修改
- ★ **A1 驱动改为「768×552 顺序直写」**（`a1_mode 1`，**默认**）：帧几何 = 玻璃可见区 768×552，
  TRES / 刷新窗 768×600，写入窗 `(0..767, 0..551)` + 单次 `0x10` 连发 552 行 × 192 B，
  栅极号 = 行号（顺序 0..551）。目标是 1:1 铺满可见区：**不裁切、不重采样、无白边**（与 A0 观感一致）。
  行内**固定整行镜像**（真机对照确认这块屏只有镜像后才正向），不读「左右镜像」开关。
- **A1 驱动档位由四档收敛为两档**：`1 = 768×552 顺序（默认·正解）` / `2 = 方案A 原生800×600（对照）`。
  页面下拉同步精简为两项，`A1MODE` 默认 1、`A1MODE_MAX` 4 → 2，`panelGeomOf()` 只在档 2 且 api ≥ 2 时给 800×600。
- **删除已被真机否证的交错路径**：`a1_ilv_y()`（`2i / 2i−599` 映射）、`epd_write_frame_a1_ilv()`（逐行单行窗 + 0x10）
  整块移除；新增 `epd_write_frame_a1_seq552()` —— 复用方案A 那条已被真机验证可用的写入路径（整窗 + 单次 0x10 + 整帧 CS 包络），只换几何。
- NVS 里遗留的旧档位值 `3` / `4` 读入时**统归一到档 1**（`settings.c` 与 `epd_set_a1_mode()` 双重钳制）。
- `row_a1()` 的适用范围收窄为「2 NATIVE800 对照档」；`epd_set_hflip()` 注释同步说明生效范围。

### 修复
- **FB-013**：A1 屏只有「方案A 原生800×600」档可驱动，且画面右 32 列 / 下 48 行被裁切（可见区恒 768×552）。

### 涉及文件
- `src/epd_drv.h` —— A1 两档模式定义与说明（旧四档宏删除）
- `src/epd_drv.c` —— `epd_write_frame_a1_seq552()` 新增；`a1_ilv_y()` / `epd_write_frame_a1_ilv()` 删除；
  `profile_apply()` / `prepare_geom()` / 分发逻辑 / `epd_clear_cycles()` 同步更新
- `src/settings.c` —— `a1_mode` 钳制范围 1..2
- `src/version.h` —— 版本号与变更说明
- `page/index.html` —— 下拉两项 + 几何判定 + 版本 meta

### 影响范围与注意事项
- **api 保持 2**：帧几何仍为 768×552 / 800×600 两种，帧头字段与偏移不变；页面对 800×600 帧仍发版本 2。
  未跟进热更的旧页面发来的 768×552 帧**仍能正确显示**（落到默认档路径）。
- **A0 / A1.1 路径零改动**（既无函数改动也无行为改动；`_r110_regress.js` 的 768×552 路径与 R1.0.26 逐字节一致）。
- ⚠️ 本版是**待真机确认的验证版**：正式 Release 待默认档在真机上确认「满屏无裁切 + 方向正确」后再发布。
- 回退：`backups/R1.1.1_R1.1.1_pre-R1.1.2/`（version.h / epd_drv.h / epd_drv.c / settings.c / page-index.html）。

---

## [fw R1.1.1 + page R1.1.1] 2026-09-23

### 新增
- **`/api/ota` 可选查询参数 `?sync_page=1`**（FB-012）：固件校验通过、确定切槽重启后，一并清除设备上的页面热更标记（NVS `web_len` / `web_crc` / `page_ver`），重启后 `GET /` 直接返回新固件的内嵌页面。解决「刷了固件，但 web 分区里的旧页面永远优先、界面看不出变化 → 误以为固件没生效」的隐形陷阱。控制页「系统维护与升级 → ① 固件」下新增 **「同步更新页面」复选框**，勾选后自动带上该参数（**默认不勾**）。
- **离线预览能力补全**（FB-011）：本地（未连设备）打开页面时，A1「驱动档位」下拉与 800×600 编辑空间照常显示，A1 档位的界面回归可在离线状态完成。

### 修改
- **A1 驱动档位下拉文案精简**：四档统一为「方案D 相位1 / 方案D 相位2 / 方案A 原生800×600 / 方案A′ 原生800×600」，去掉「默认 · 与卖家固件同映射 / 相位对照 / 诊断」等后缀；同时移除该行下方的整段原理说明（`a1Hint` 元素及其 JS 引用一并删除）。
- 页面 `DEV_API` 由二值改 **三态**（`0 = 未连设备 / 能力未知`、`1 = 旧固件`、`2 = R1.1.0 及以后`），新增 `apiAtLeast2()`（`DEV_API === 0 || DEV_API >= 2`）；`syncPanelRows()` 与 `panelGeomOf()` 统一改用它。未连设备按「可用」乐观显示，连上设备后一律以真实 `api` 严格收紧（`api = 1` 仍隐藏下拉，`savePanel` 也只在**确知** `api = 1` 时提示需升级固件）。

### 修复
- **FB-011**：离线预览时 A1「驱动档位」下拉与 800×600 编辑空间不显示（原 `DEV_API` 初值 1，把「未连设备（能力未知）」与「旧固件（确实不支持）」合并成了同一态）。
- **FB-012**：固件升级不更新控制页，必须事后手动热更页面（现可用 `?sync_page=1` 一步完成）。

### 涉及文件
- `src/ota_web.c` —— `ota_handler` 读 `sync_page` 查询参数并调用 `ota_web_clear()`（**复用既有函数，未新增接口**）
- `src/ota_web.h` —— 路由注释补 `?sync_page=1` 说明
- `src/version.h` —— fw / page → R1.1.1；**api 保持 2**
- `page/index.html` —— 档位文案精简 + `a1Hint` 移除 + `DEV_API` 三态 + `apiAtLeast2()` + OTA「同步更新页面」复选框；版本 meta → R1.1.1
- `tools/smoke_page.js` —— 新增 6 条 R1.1.1 断言（含 `DEV_API` 0/1/2 三态行为、文案精简、`sync_page` 拼接、`a1Hint` 移除）

### 影响范围与注意事项
- **api = 2 不变**：帧格式、色码、几何、算法全部未动；`?sync_page=1` 是**可选**查询参数，不带则 `/api/ota` 行为与 R1.1.0 完全一致 → 旧页面 / 旧客户端零影响，无需迁移。
- **必须刷固件**（固件侧行为有新增）→ 按 `使用说明.txt` 走 FlashKit 或 OTA。**刷的时候建议勾选「同步更新页面」**，可一次把控制页也切到 R1.1.1，免去事后热更。
- 清除热更标记**只删 NVS 三个键，不擦 web 分区数据**；若想保留自己热更的页面，不勾选该复选框即可（行为与 R1.1.0 一致）。
- 回退：`backups/R1.1.0_R1.1.0_pre-R1.1.1/`（`page-index.html` / `ota_web.c` / `ota_web.h` / `version.h`），或刷回 fw R1.1.0 + page R1.1.0。
- 门禁：编译 RAM 12.2% / Flash 61.4%；`check_frame.py` PASS；`smoke_page.js` ALL PASS（含 6 条 R1.1.1 新断言）；`_r110_regress.js` ALL PASS（768×552 路径与 R1.0.26 逐字节一致）；`check_algo.py` 基线 B2 12/12 MATCH。

## [fw R1.1.0 + page R1.1.0] 2026-09-22

### 新增
- **A1 四档驱动模式**（FB-010 定案改造；设置页「屏幕设置 → A1 驱动」，与 A1.1 变体同级的二级下拉）：

  | 档 | 名称 | 帧几何 | TRES | 行 → 栅极映射 | 说明 |
  |---|---|---|---|---|---|
  | 1 | 方案A 原生·顺序 | 800×600 | 800×600 | `y = i` | 诊断档：本屏可见区 768×552，此档按可见区裁切 |
  | 2 | 方案A′ 原生·交错 | 800×600 | 800×600 | `y = 2i / 2i−599` | 诊断档：同上几何，仅映射改交错 |
  | 3 | **方案D 相位1（默认）** | 768×552 | 768×600 | `y = 2i / 2i−599` | 与卖家可用固件同映射，1:1 落到 552 条可见栅极 |
  | 4 | 方案D 相位2 | 768×552 | 768×600 | `y = 2i+1 / 2i−598` | 相位对照 |

- **行内变换新增「不变换」语义**：A1 各档默认行内不做变换；设置页「左右镜像」= 额外叠加一次整行镜像。
- **帧格式 api 2**：允许 800×600 原生载荷（120000 B）与版本 2 帧头；固件同时仍接受 768×552 / 版本 1 帧。
- 页面：编辑空间随 A1 模式在 552×768 ↔ 600×800 之间切换，已存工程的文字坐标/字号/换行宽/留白**按比例迁移**；
  设备 api < 2 时不下发 A1 驱动下拉、自动回落 768×552 并提示升级固件。
- **页面页脚（新约定，此后所有页面改动保留）**：页脚固定展示「墨印 · MoInk · 页面 x.y.z」+
  项目 GitHub 地址（`https://github.com/atunverse/moink`，新窗口打开）；版本号由
  `<meta name="moink-page-version">` **运行时填充**，避免将来改版本时漏改页脚。

### 修改
- `EPD_MAX_BUF_LEN` 105984 → **120000**（帧缓冲按最大合法载荷分配，堆 +14 KB）；A0 / A1.1 / A1 交错帧仍是 105984。
- A1 不再走 `epd_write_frame_a1full()`（整窗 + 双向最近邻拉伸）；该函数与 `row_stretch_h()` 一并删除。
- 画像几何改为运行时按「画像 + A1 模式 + 本帧几何」计算（`prepare_geom()`），TRES / 整窗 / 刷新区间统一取值。
- `/api/info`、`/api/settings` 新增 `a1_mode`；NVS 新增键 `a1_mode`（默认 3）。

### 修复
- **FB-010 左右镜像**：A1 路径此前照搬 A0 的整行镜像（`row_mirror()`），而 A1 批次源线顺序与 A0 相反；
  改为行内不变换后方向正确。同时修好「左右镜像」勾选框的既有语义缺陷（flip 只倒字节、未倒字节内 2bit 组）。
- **FB-010 条纹噪点 / FB-009 中部割裂**：主因是**顺序写入**了交错布线的栅极——本屏可见行 0..299 由偶数栅极
  0..598 驱动、可见行 300..551 由奇数栅极 1..503 驱动（两 bank 交错）。方案D 按交错映射送行，与卖家可用固件一致。

### 涉及文件
`src/version.h`、`src/epd_drv.c/h`、`src/frame.c/h`、`src/settings.c/h`、`src/main.c`、`src/index_html.h`（重生成）、
`page/index.html`；工具 `tools/_r110_patch_{fw,drv,cfg,page}.py`、`tools/_r110_regress.js`；文档 `docs/CONTRACT.md`、`docs/问题跟踪.md`。

### 影响范围与注意事项
- **api 1 → 2**（重大）：固件与页面同批更新。固件对旧页面的 768×552 帧保持兼容（A1 两种几何都收），
  故先刷固件不会立刻失效；但 A1 驱动下拉只在页面读到 api ≥ 2 时出现。
- A1 默认档 = **方案D 相位1**；真机若方向相反，勾「左右镜像」即可，无需重刷。
- **A0 / A1.1 路径零改动**（映射、几何、行内变换均未触碰）；零回归门禁 17 项 + 冒烟 + 帧契约 + 算法 B2 全通过。
- 编辑空间在方案A/A′ 下变为 600×800，已存文字/留白坐标按比例换算一次（版面意图保留，存在 ≤1px 取整误差）。
- 回退：`backups/R1.0.11_R1.0.26_pre-R1.1.0/`（改动前源码 + 页面），或刷回 fw R1.0.11 + page R1.0.26。

---

## [fw 不变 + page R1.0.26] 2026-09-22

### 新增
- **「标准」色彩档（FB-002 Stage A 整合，基线 B2）**：色域新增 `std` 标准档并设为**默认**——分通道 decode γ=1.75 + 黄 (255,230,0) / 红 (220,0,0) 目标色。参数为用户真机定稿值（`samples/FB-002/校准表-StageA-final.md`，CAL-1→CAL-7 感官迭代），写死不可调。校准面板/测试图/色域图等标定工具保留在支线页 `page-calib/`（CALIB-0.4 / EXP-1.0），不进主线。

### 修改
- **默认色域 linear → std**：仅影响无存储配置的新用户/未自定义过色域的设备；已存储 `cfg4.space`（linear/sRGB）的设备原值保留。色域下拉启动时回填存储值（修正此前 select 不回填的既有显示问题）。

### 修复
- `tools/smoke_page.js` 版本断言过时（写死 R1.0.22）改动态匹配；正则兼容 autocrlf CRLF 工作区。

### 涉及文件
- `page/index.html`、`tools/check_algo.py`（B2 基线）、`tools/smoke_page.js`、`tools/_r1026_patch.py`、`tools/_r1026_regress.js`（本地）

### 影响范围与注意事项
- **回归门禁全绿**：check_algo B2 12/12 MATCH（quantize 按 B2 规则：std 注入块剥离后与 M7 冻结版逐字一致）；linear/sRGB 两旧档 18 案例（9 抖动模式 × 强度组合）与 R1.0.25 逐字节一致；std 档输出与 EXP-1.0 试验页逐字节一致；smoke_page 全 PASS；check_frame PASS。
- 页面级改动，**固件零编译**（fw 维持 R1.0.11）；帧契约/页面契约 768×552 不变；无 api 变化。热更 `page-R1.0.26.html` 即可，下次固件批再固化嵌入。
- 已知取舍（用户真机知情接受）：大面积纯红有轻微黄点纹理（~1-6% 随尺寸）、大面积纯黄边缘行可能有少量白点——FS 误差在 yTarG/rLum 目标色与全亮源像素间的固有扩散，非缺陷。

---

## [fw R1.0.11 + page R1.0.25] 2026-09-22

### 修复
- **A1 屏中部白线（FB-009，真机裁决定案）**：根因为 JD79665AA 控制器在 TRES=768×552 时**欠驱动 G552..G599 共 48 条栅极**（规格书 p20/p44：非选择栅极保持 VGN 初始白态；栅极两端向中间编号时被禁用区恰为面板中部 48 行，与白线位置/宽度/纯色必现全部吻合）。A1 屏驱动路径默认改**控制器原生 800×600 全栅极扫描**，帧缓冲仍 768×552（页面契约不变），发送前**双向最近邻拉伸**（垂直 552→600、水平 768→800；800 像素恰为 200 字节整，无填充列）。经社区 A1 屏真机两轮裁决（诊断版 V7/V8 + b 版填色修正）证实：白线消失、显示正确、左缘干净。

### 修改
- **A1.1 诊断变体矩阵 6→8（FB-008/FB-009）**：新增 V7（800×600 + 中部 48 行填白）/ V8（800×600 + 552→600 垂直拉伸 + 行末 8 字节白填充）两个分辨率诊断变体，行为与 diag 诊断版完全一致；`a11_var` 合法范围 1..8；页面变体下拉与指引同步扩展。A1.1 默认行为不变（变体 1），V7/V8 供该批次自查——若 V8 消线则与 FB-009 同根。

### 涉及文件
- `src/epd_drv.c`（wide_res 判定、row_stretch_h、epd_write_frame_a1full、清屏/刷新窗同步）、`src/epd_drv.h`、`src/settings.c`、`src/settings.h`、`src/version.h`、`src/index_html.h`、`page/index.html`

### 影响范围与注意事项
- 仅影响 A1 / A1.1 驱动路径；A0 路径零改动；帧格式 v1（16B 头 + 105,984B 载荷）与页面契约 768×552 **均不变**；无 api 变化。
- 画面几何变化（仅 A1 屏）：内容整体拉伸铺满 800×600，纵横比纵向 +8.7%、横向 +4.3%（对角双向拉伸，变形均匀）。
- 诊断过程归档 `samples/FB-009/`；诊断分支 `diag-fb009` 保留备查，不合入。

---

## [fw R1.0.10 + page R1.0.24] 2026-09-21

### 新增
- **WiFi 发射功率三档可调（FB-001）**：设置页「热点设置」新增「WiFi 功率」——高 18dBm（默认）/ 中 10dBm / 低 8.5dBm（天线阻抗失配批次救急档）。新 NVS 键 `wifi_pwr`（缺键落「高」，向后兼容；恢复出厂回「高」），改档即时生效（`esp_wifi_set_max_tx_power`：72/40/34，单位 0.25dBm）。phy 上限 `CONFIG_ESP_PHY_MAX_WIFI_TX_POWER` 20→18dBm 与「高」档对齐。

### 修改
- **热点信道 1→6（FB-001）**：SuperMini 部分批次板载天线阻抗失配，40MHz 晶振 60 次谐波落在 2400~2412MHz（信道 1 频段）；信道 6 避开谐波密集区，对正常批次无副作用。
- **A1.1 诊断变体扩到 6 个（FB-008）**：基于「猫猫山」固件对比结论（其驱动与 InkSight 原版逐字节相同、无黑线补丁，有效成分应为慢速位绷传输 + 逐字节 CS 同步）新增两个传输层变体：
  - V5 分块写：每行独立 CS 包络（4MHz 不变，逐行重新同步控制器，验证「单次长事务失步」假设）；
  - V6 低速：SPI 降为 300kHz（整帧单次 CS 不变，验证「时钟速率」假设；经运行时重配 SPI 设备实现）。
  - 说明：本固件显示周期本就逐帧完整重初始化面板（与参考实现一致），故不设「每帧重初始化」变体。页面变体下拉与指引同步扩展；`a11_var` 合法范围 1..6。
- **OTA 固件上传改为流式擦除（FB-004）**：原 `esp_ota_begin(part, total)` 同步整片预擦固件分区（930KB 约 5~15s，期间无数据流动，慢客户端易超时）；改用与页面上传相同的「逐扇区首次写入前先擦」模式（recv 块按扇区边界拆分，先擦后写）。上传完成做最小镜像校验（0xE9 魔数 + 芯片型号 + app 描述符 magic 0xABCD5432）后置启动分区；回滚机制不变（otadata + 45s 确认），中途失败仅留脏目标分区、原固件照常运行。

### 修复
- **saveCfg 节流（FB-005，页面）**：localStorage 写入改为「前沿 + 300ms 拖尾」节流，滑杆拖动等高频路径不再逐次序列化整份配置，最后一次改动保证落盘；调用点零改动。
- **cropCache 双槽 LRU（FB-007，页面）**：裁剪缓存单槽改双槽（按最近使用淘汰），预览与输出两种画布尺寸交替时不再互相冲掉缓存。

### 涉及文件
- 固件：`src/settings.h/.c`（wifi_pwr 键 + a11_var 范围 1..6）、`src/netif_ap.h/.c`（信道 6 + `netif_ap_apply_tx_power()`）、`src/main.c`（settings API 加 wifi_pwr）、`src/sdkconfig.moink`（phy 上限 18）、`src/ota_web.c`（OTA 流式擦除）、`src/epd_drv.h/.c`（V5/V6 变体 + SPI 时钟重配）、`src/version.h`
- 页面：`page/index.html`（WiFi 功率控件、A1.1 变体下拉扩展、saveCfg 节流、cropCache 双槽、版本 R1.0.24）

### 影响范围与注意事项
- 帧格式契约 **api=1 不变**；A0/A1 显示路径零改动（V5/V6 仅在 A1.1 画像生效）。
- WiFi 信道与功率变更**重启后生效于新连接**：改档即时应用，已连客户端可能需重连一次热点。
- OTA 通道为启动关键路径：新增校验比原 esp_ota_end 弱（去段级校验），异常镜像由 45s 回滚兜底；建议首次 OTA 后观察自检日志。
- 色彩亮度标定（FB-002）与 Float32 管线（FB-003）不在本批，将单独一批做真机在环标定。

---

## [fw R1.0.9 + page R1.0.23] 2026-09-21

### 新增
- **A1.1 测试画像（EPD_PANEL_A11）**：针对社区反馈的 A1.1 批次屏（编号 A1、生产批次不同，A1 驱动下画面中部出现深色黑线）新增第三屏幕选项「A1.1（测试）」，内置 4 个可运行时切换的诊断变体：
  - V1 对照（与 A1 序列一致）／V2 级联配置改写（0x84 0x01→0x00）／V3 多扫一行（TRES 553，末行复制兜底）／V4 接缝行重叠重写（H/2-2..H/2+2）。
  - 变体经 `/api/settings` 新键 `a11_var` 持久化（NVS，缺键落默认 V1，老用户向后兼容）；恢复出厂回 V1。
- 驱动对比结论（排查存档）：固件 A1 初始化序列与 InkSight_adapt_HUAWEI_eink 参考实现逐字节一致，黑线为 A1.1 批次表现、非集成缺陷。
- 驱动逻辑：新增 `a11_h_active()`（变体 3 的有效扫描行数），线性写入/整窗/清理残影路径同步支持多扫一行与接缝重写；A0/A1 路径行为零改动。

### 修改
- 页面「屏幕设置」：屏幕下拉新增「A1.1（测试）」；选中时显示变体选择与测试指引（黑白图逐变体对比）。
- `/api/settings` GET/POST 支持 `a11_var`；开机按 NVS 应用变体。

### 涉及文件
- `src/epd_drv.h` `src/epd_drv.c` `src/settings.h` `src/settings.c` `src/main.c` `src/version.h`
- `page/index.html`（+ 交付副本 `page/page-R1.0.23.html`）

### 影响范围与注意事项
- api 不变（=1），帧格式契约无改动；不触碰 eink-warm 色彩算法。
- 仅测试目的版本，**未发布 Release、不影响基线**（基线仍为 fw R1.0.8 + page R1.0.22）；A1.1 用户需刷固件后自行测试。
- 风险控制：V2/V3 为试探性寄存器改动，最坏情况为该变体下出图异常，换回 V1 或选 A1 即恢复（运行时设置，无需重刷）。
- 编译：RAM 12.0% / Flash 60.5%；自检（页面结构/固件串/交付副本一致性）通过。

---

---

## [基线发布] fw R1.0.8 + page R1.0.22 —— 刷机包增强 + GitHub Releases（2026-09-18）

> 本版本确立为**当前基线版本**，发布于 GitHub Releases（tag `fw-R1.0.8_page-R1.0.22`）。

### 新增
- 刷机工具：`MoInk一键刷机.bat` 支持自动下载安装 Python——检测不到 python/py/python3 时，经确认后从 python.org 获取最新 Python 3 官方安装包静默安装（PrependPath，注册表重读 PATH 后自动重试；版本号解析失败回退固定版本 3.12.10）
- 发布渠道：GitHub Releases 上线，资产含一键刷机包 zip / 固件整包 / OTA 包 / 创作页面

### 修改
- 一键刷机包换入 fw R1.0.8 整包/OTA 包与 page R1.0.22 页面，替换原 r1（R1.0.6 时代）内容
- `flash_on_pc.py` 刷完提示、`使用说明.txt` 步骤与版本说明同步更新

### 修复
-（无）

### 涉及文件
- `flash_kit/`（bat / py / txt / bins / 页面）、`docs/CHANGELOG.md`、`README.md`

### 影响范围与注意事项
- 刷机包固件由 R1.0.6 时代整包升级为 fw R1.0.8（含全部批量修复）；页面为 page R1.0.22
- bat 的自动装 Python 流程需联网；未授权/失败时保留原「手动安装」指引，不影响已装 Python 的机器

## [page R1.0.22 + fw R1.0.8] 2026-09-18

> 全面代码审查后的批量整合修复（一次交付）。页面可独立热更；固件修复需 OTA/刷机。

### 新增
-（无）

### 修改
- fw：`/api/clear` 残影清理改走 `frame_clear_cycles()`，持 `s_fb_mutex`，与传图/显示互斥（原与 frame_task 并发共用 SPI/row 缓冲，竞态可致画面损坏）
- fw：`ota_web_has_page()` 加三态缓存（键 = NVS len+crc，未变则免 960KB 全分区 CRC 扫描），GET / 提速 100~300ms；上传/清除页面时自动失效
- fw：`ota_handler` / `web_handler` / `web_clear_handler` / `frame_upload_handler` 全链路喂 `power_activity()`（修复 sleep=60s 档位下长传输中途被深睡）
- fw：`settings` NVS commit 收敛到各 setter 末尾（一次保存一次落盘）
- page：上传失败提示改为「上传失败：(服务端返回 || HTTP 状态码)」（修复 `+` 与 `||` 优先级错误导致失败原因永远显示不出）
- page：文字描边回显改四色如实回显（原黄/红边折叠成白边，再碰下拉会意外改写真值）
- page：离线客户端导出先克隆再清理运行时节点（`#ctrls` 滑块 / `#tFont` 选项 / `#objLayer` 手柄），修复导出包打开后滑块与字体选项翻倍

### 修复
- fw：captive DNS 应答加答案段 16B 越界 guard（问题段满长时原可越界写任务栈最多 16B）
- fw：`read_body` 循环收满 + 溢出部分读走丢弃（原单次 recv 短读会半截解析设置，且残体污染 keep-alive）
- fw：`/api/frame` 校验 `content_len` 精确等于 16B 头 + 载荷（原只判下限，尾随垃圾污染连接）
- fw：`netif_ap_apply()` 运行时改热点配置不再用 `ESP_ERROR_CHECK`（失败即 abort 重启 → 改记日志保持现有 AP）
- page：EXIF 烤正兜底路径的 blob URL 提前 revoke 导致兜底图裂（revoke 挪入成功分支）
- page：文字拖动/缩放/旋转加 `pointerId` 校验（双指误触不再跳变）
- page：XHR 加 30s 超时（弱信号下不挂死）
- page：删除死代码 `modeAR()` / `statsOf()`（预览少一次全图统计）

### 涉及文件
- `src/frame.c`、`src/frame.h`、`src/main.c`、`src/captive.c`、`src/ota_web.c`、`src/netif_ap.c`、`src/settings.c`、`src/version.h`、`src/index_html.h`（再生成）
- `page/index.html`、`tools/smoke_page.js`
- 交付：`page/page-R1.0.22.html`、`moink_R1.0.8_app.bin`（OTA）、`moink_R1.0.8_merged.bin`（USB 刷机）

### 影响范围
- api = 1 **不变**，帧格式/色码/几何/引脚契约零改动；上传页自检（meta R1.0.22 / 闭合符==2 / 版本串）通过
- 固件：RAM 12.0%（39,260 B）、Flash 60.5%（951,868 B，增长因内嵌页更新为 R1.0.22 全量页面）
- 页面冻结算法零改动：check_algo 12/12 MATCH；smoke ALL PASS
- ⚠ 未实施项（有意跳过）：①图像管线 Float64→Float32（触碰冻结算法契约，需专项回归）；②OTA begin 整槽同步擦除改异步（收益小、改动大）；③saveCfg 每键全量写合并（风险大于收益）

## [page R1.0.21 + fw 不变] 2026-09-18

### 修改
- **留白四方向排版重构**：`.padGrid` 由 flex-wrap（窄屏挤成 3+1 错行）改为 grid 卡片式布局——每边一个圆角小卡（勾选框+方向字+数值框），宽屏 4 列、≤520px 自动 2×2；`applyPad`/启动回显的 display 切换同步 `"flex"`→`"grid"`。
- **删除模式副标题**：移除分段控件下方的 `modeDesc` 说明行及 `MODE_DEF` 定义（拍立得/便签描述文案整链删除），切换模式不再显示任何副标题。
- **步骤条按模式构建**：`updateSteps()` 重写为模式感知——拍立得保持「① 选图 → ② 裁剪调整 → ③ 上传」；便签改为「① 编辑文字 → ② 上传」（原便签错误显示「裁剪调整」步骤），便签下存在非空文字对象时自动高亮第②步；`objAdd`/`objDel` 操作后联动刷新。
- **便签底色行合并**：便签模式下「文字底色」「屏幕底色」两个 select 合并到同一行（`.pair` 包裹保证窄屏折行时标签与控件不拆散），删除原独占一行的 `tbgRow`。
- **残留单位清理（上轮遗漏）**：裁剪「旋转」output（`o-rot`）去掉 `°`、风格「色彩强度」output（`o-core`）去掉 `%`，全部纯数值显示。

### 修复
- 无（本轮为排版/交互优化）。

### 涉及文件
- `moink/page/index.html`（版本号 → R1.0.21）
- `moink/tools/smoke_page.js`（版本门禁递增 + 3 项 R1.0.21 结构检查：modeDesc/MODE_DEF 移除、步骤条模式化、padGrid grid 布局、底色行合并）

### 影响范围与注意事项
- 纯 HTML/CSS/展示层 JS 改动，渲染管线/打包/算法零触碰；`check_algo.py` 12/12 MATCH。
- 回退：`moink/backups/index_pageR1.0.20.bak.html`。

---

## [page R1.0.20 + fw 不变] 2026-09-18

### 修复
- page：**高级滑杆百分比显示错误（旧 bug）**——显示公式把滑杆值（0~100）又除了 sc(100)，
  百分比类参数（饱和度/冷色抑制/冷色去饱和/暖色吸引/锐化/抖动强度）只能显示 0 或 1；
  `fmtCtrl` 修正为百分比乘 100（显示 0~100），伽马保持 1.54 形式。该 bug 早于 R1.0.19 存在，
  本次格式化重构时暴露。
- page：**高级滑杆数值改为纯数值**——去掉 °/%/× 单位后缀，统一数值表示
  （亮度/对比度保留正负号标识方向）。
- page：**便签模式点文字输入框无反应**——R1.0.19 取消自动建框后，无选中对象时
  `syncSel` 仍禁用输入框形成死锁；改为输入框永久可编辑（兼作「＋添加」草稿框），
  无选中时不再清空草稿，仅字体/大小/颜色等参数控件保持选中才可用。

### 修改
- page：**留白改为四方向独立勾选**——勾选「留白」展开 上/下/左/右 四个复选框
  （`padTOn/padBOn/padLOn/padROn`，默认全不勾选），勾选某边即按默认值生效
  （上下 200 / 左右 100，数值框可改，勾选时数值为 0 自动填默认），取消勾选该边为 0；
  `applyPad` 重写为 `padSideVal()` 逐边计算，老配置（仅 padT/B/L/R 值）启动时按
  值>0 自动回显勾选状态，无需迁移。

### 涉及文件
- `moink/page/index.html`（页面级）
- `moink/tools/smoke_page.js`（版本锚点 R1.0.20 + 留白勾选/纯数值/输入框 3 项新检查，共 54 项）

### 影响范围
- 仅页面，**固件零改动**（fw 维持 R1.0.7），热更上传即可，无 api 变化。
- 回退：`backups/index_pageR1.0.19.bak.html`。
- 验证：smoke 54/54 PASS、check_algo 12/12 MATCH、node --check 通过、
  agent-browser 实测（sat60→60 / gamma154→1.54 / wcenter35→35、
  padTOn 勾选→200/取消→0、便签输入框 disabled=false 且添加成功）✅。

---

## [page R1.0.19 + fw 不变] 2026-09-18

### 新增
- page：**抖动算法动态说明**——抖动下拉下方新增一行动态 hint（`#dmodeHint`），
  8 个算法各配一句优缺点说明，随选择实时更新（`refreshDefMarks` 内同步）。
- page：**文字删除柄**——选中文字框左上角新增红色（#e5484d）× 删除柄，点按直接删除
  （无二次确认）；`odDown` 拦截 `data-a="del"`。
- page：**四色底色/描边**（⑩ 确认项）——屏幕底色 白/黑/黄/红（值 0~3，旧值语义不变）、
  描边颜色 黑/白/黄/红边（值 0~3）、文字底色 无/白/黑/黄/红（值 0~4）；
  渲染统一改走 PAL 调色板映射（`drawBase` 便签底、`drawObjs` 对象底与描边），
  所见即所得直出设备四色。`normObjs` clamp 范围同步放宽（bg 0..4、strokeC 0..3）。

### 修改
- page：**模式副标题定稿**——拍立得「像拍立得一样，晒出喜欢的照片」、
  便签「写点想说的，贴在身边」（HTML 静态 + `MODE_DEF` 两处同步）。
- page：**留白默认边距**——勾选「留白」立即按默认生效：上下 200px / 左右 100px
  （仅当从未设置过时填默认），四框按 上/下/左/右 排序、预填数值、旁显 px；
  老配置已存值优先。启动时补齐 pad 输入框从 cfg 回显（顺带修复旧版输入框不回显的隐患）。
- page：**高级图像数值统一**——输出格式化走 `fmtCtrl()`：伽马带 `×`、
  亮度/对比度带正负号（如 `+10`），角度 `°`、比例 `%` 保持；纯显示层，算法零改动。
- page：**屏幕设置竖排**——拆为 屏幕下拉 / 左右镜像 / 保存 三行，与热点设置风格一致；
  「系统维护与升级」内部维持现状。
- page：**文字手柄重排**——右下缩放(↘)、右上旋转(↻)、左下宽度(↔)统一橙色，
  图标用 CSS ::after 字符区分；右中宽度柄删除（`h-wl/h-wr` → 单 `h-w`，
  `odMove` 仅保留 `wl` 分支）。

### 修复
- page：**「图像 选图·裁剪·上传」标题删除**（信息与步骤条重复）；分段控件上方间距微调。
- page：**系统维护提示精简**——删除「离线客户端导出为实验性功能…?lab=1」后半句；
  `?lab=1` 功能保留（仅不再宣传）。

### 删除
- page：**停止输入 3 秒自动上传**——UI 行、`autoPush` 配置项、`scheduleAutoPush()`
  及 `pushTimer` 全部移除（保留手动「上传并刷新屏幕」；旧存储 autoPush 键自然失效）。
- page：**文字自动创建**——勾选「添加文字」/切便签模式不再自动塞空文字框；
  「＋添加/删除所选」按钮移到输入框下方；添加规则=无选中或选中已有内容→新建、
  选中空对象→就地填入；空内容点添加→提示「请先输入文字」。`newObj` 默认文本改为空。

### 涉及文件
- `moink/page/index.html`（60.8KB→约 113KB 区间，页面级）
- `moink/tools/smoke_page.js`（版本锚点 R1.0.19 + 10 项新结构检查，共 51 项）

### 影响范围
- 仅页面，**固件零改动**（fw 维持 R1.0.7），热更上传即可，无 api 变化。
- 回退：`backups/index_pageR1.0.18.bak.html`。
- 验证：smoke 51/51 PASS、check_algo 12/12 MATCH、node --check 通过、
  agent-browser 离线实测（手机/桌面截图、齿轮/返回、四色底像素 idx 1/0/2/3、
  手柄红×/橙↻/橙↔/橙↘、添加规则、留白默认 200/100）✅。

---

## [page R1.0.18 + fw 不变] 2026-09-18

### 新增
- page：**齿轮入口式导航**——删除首页「图像/设备」页签栏；主页即创作页，右上角齿轮按钮
  进入设备设置；设置页左上角「← 设备设置」返回按钮，返回即回主页；每次打开页面默认停在主页。
- page：**创作模式分段控件**——拍立得/便签改为居中 iOS 风格分段控件（灰底白滑块），
  带相机/便签 SVG 图标，触摸目标 ≥44px。
- page：**步骤指示条**——「① 选图 → ② 裁剪调整 → ③ 上传」，随图片加载/模式切换自动高亮
  （`updateSteps()` 挂在 `preview()`/`setMode()` 末尾，零管线侵入）。
- page：**响应式双栏**——≥900px 桌面端编辑区左右分栏（左控制/右预览+上传按钮 sticky），
  `main` 放宽到 1020px；<900px 保持单列。预览/上传 DOM 移入 `#editRight`（id 不变，JS 零改动）。

### 修改
- page：**首页信息瘦身**——头部删去「固件/页面/接口」版本行（`i-fw/i-page/i-api` 元素与
  `refreshInfo` 对应三行赋值一并移除），版本信息只在设备设置页「设备信息」网格显示；
  连接状态改为带圆点的胶囊（绿=已连接/灰=未连接）；副标题改为「把喜欢的瞬间，放在身边」。
- page：**设备设置页重组**——8 项状态改为两列「设备信息」网格；休眠唤醒/热点/屏幕/维护
  四组改为 `details` 折叠条；「恢复出厂」保留底部独立危险区。
- page：**文案清理（9 处）**——「预览已跑通」→「预览完成，可以上传了」；「预览还没跑通…」→
  「预览生成中，请稍候再上传」；预览下方四色占比+耗时调试行移除（拖动时显示「正在生成预览…」，
  成功后留空）；「（已阻止上传）」→「，请重试」；切换模式 toast 删除；MODE_DEF 两模式描述、
  留白说明、文字手柄说明、高级设置注记全部改为贴近使用场景的措辞。

### 修复
- （无逻辑缺陷修复，本版为纯 UI/文案版）

### 涉及文件
- `moink/page/index.html`（HTML 结构重排 + CSS 新增 + tab JS 重写 + 9 处文案；
  渲染管线/打包/算法函数零改动）、`moink/tools/smoke_page.js`（版本锚点 R1.0.18 +
  10 项结构检查）、`moink/backups/index_pageR1.0.17.bak.html`（回退点）、
  交付副本 `moink/page/page-R1.0.18.html`。

### 影响范围与注意事项
- **纯页面级改动，固件零编译，api 不变**；热更上传 `page-R1.0.18.html` 即可。
- 门禁：smoke_page 42/42 PASS（新增 10 项）、check_algo.py 12/12 MATCH、
  node --check 主脚本通过、agent-browser 双视口（390×844 / 1280×900）截图验证
  齿轮进入/返回交互/分段控件/双栏 sticky 均正常。
- 回退：`backups/index_pageR1.0.17.bak.html` 热更回传即可。
- 已知既有行为（非本版引入）：未选图时裁剪工具行（90°/铺满/居中/旋转滑杆）在拍立得模式常显。

---

## [page R1.0.17 + fw 不变] 2026-09-17

### 修复
- page：**上传照片底图方向躺倒（EXIF 失效）**——手机直拍照片靠 EXIF orientation 摆正，
  浏览器原生 `<img>` 会应用，但内嵌 Cropper.js 的 `checkOrientation` 依赖 XHR 读文件
  解析 EXIF，在 `file://` 等场景会**静默失败**，导致缩略图正、裁剪区/设备输出躺倒。
  修复：`loadFile` 对 JPEG 轻量解析 EXIF orientation（约 30 行零依赖，仅扫段头），
  方向标记为 2~8 时经 canvas 重绘把 EXIF **烤进像素**（drawImage 在 from-image 内核
  上已按 EXIF 摆正）再交 Cropper；其余图片（PNG/已摆正 JPEG）走原路**零额外成本**。
  重编码 q0.95，不做缩放（守住不预缩教训）；烤制失败兜底走原图。
- page：**取消勾选「添加文字」后文字不消失**——`renderComposite`/`liveDraw` 画文字层
  时不看 `cfg.textOn` 开关，取消勾选只藏了编辑面板与手柄层，画布仍无条件烤入
  `cfg.objsImg`。修复：两处调用按 `cfg.textOn` 过滤（勾选对象仍保留，重新勾选即恢复）。
- page：**换图继承上一张的裁剪旋转**——`cfg.cropRot` 持久化并在 `initCrop` ready 时
  无条件 `cr.rotate(curRot)`，上一张转过 90° 后每张新图都先被转 90°。修复：换图时
  重置 `curRot/cfg.cropRot = 0` 并同步滑杆 UI（旋转针对当前图，不跨图记忆）。

### 涉及文件
- `moink/page/index.html`（meta 版本、loadFile 重构 + exifOrientation/adoptImg、
  renderComposite/liveDraw 文字过滤）
- `moink/tools/smoke_page.js`（版本门禁 R1.0.17 + 3 项新检查，36 项全 PASS）
- 测试样张：`moink/tools/_exif_test.jpg`（EXIF orientation 6 回归样张）、
  `moink/tools/_test_image.png`（四色样张）
- 备份：`moink/backups/index_pageR1.0.16.bak.html`（回退 = 直接热更此文件）

### 影响范围与注意事项
- 仅页面级改动，**固件零编译**（fw 维持 R1.0.7）；算法冻结区零改动（check_algo 12/12 MATCH）。
- 浏览器离线实测：EXIF 样张 Cropper 内部位图由 300x200（躺倒）变 200x300（摆正）；
  取消勾选文字预览暗像素 29119 → 19814（文字真正移除）；设 cropRot=90 后换图自动归零。
- 带 EXIF 旋转的照片上传时会多一次 canvas 重绘+重编码（手机约 0.2~0.5 秒，一次性）。



### 新增
- page：**竖屏编辑空间（以竖屏为主要使用形态）**——编辑/预览空间改为 552x768 竖屏
  （新增常量 `EW/EH`），预览画布、裁剪框比例（Cropper `aspectRatio` 自动跟随）、
  留白、文字对象坐标全部天然竖屏；`packFull` 输出前经 `rotateCW()` 顺时针转 90°
  变回设备帧 768x552。**`PANEL`/`packIdx`/`frameWithHeader` 一字未动**（设备帧
  契约与冻结算法零改动，check_algo 12/12 MATCH），固件零感知。旧文字对象坐标做
  一次性逆时针迁移（`cfg.m16rot` 防重入），设备输出不变。
  ⚠ 旋转方向需上机核对：用非对称测试图（左上角红块）看竖持观感，若相反改
  `rotateCW` 一行即可。
- page：**文字框宽度调节（左右边中柄）**——文字对象左右两侧中点新增拖拽柄，横向
  拖动实时改变换行宽度 `o.wrap`（位移投影到文字局部 x 轴，随旋转一起转，竖排
  90° 时同样直觉）；配合 R1.0.15 liveDraw 拖动中逐帧重排所见即所得。拖到满宽
  （≥EW-8）恢复默认 0.94x 屏宽（wrap=0）；最小宽度 0.7x 字号。手柄框（实测包围
  盒）随换行实时变化。

### 修改
- page：**UI 卡片顺序按操作流重排**——选图/裁剪 → **风格**（从页面尾部独立卡片
  移入主卡片，section→div + h3）→ **留白**（从 pickCard 内移出）→ 添加文字 →
  预览上传；纯 DOM 位置移动，控件均按 id 绑定，逻辑零改动。

### 涉及文件
- `moink/page/index.html`（EW/EH 常量、编辑空间引用切换、rotateCW/packFull、
  canvas 竖屏属性、loadCfg m16rot 迁移、styleCard/padCard 移位、边柄 CSS/创建/
  odDown/odMove 分支、提示文案）
- `moink/tools/smoke_page.js`（版本门禁 R1.0.16 + 6 项新检查：设备帧/竖屏/
  rotateCW 映射/桥接/边柄/卡片顺序/迁移，33 项全 PASS）
- 备份：`moink/backups/index_pageR1.0.15.bak.html`（回退 = 直接热更此文件）

### 影响范围与注意事项
- 仅页面级改动，**固件零编译**（fw 维持 R1.0.7）。
- 浏览器离线实测：竖屏画布 552x768；拖右边柄 wrap 519→322、行数 7→12 实时重排、
  框高随动；旋转 90° 后向下拖右边柄 wrap 322→493（局部轴投影正确）；packFull
  恒定 105,984 B；截图确认手柄紧贴、无重影。
## [page R1.0.15 + fw 不变] 2026-09-17

### 修改
- page：**文字编辑架构重构为「画布唯一视觉源」（Fabric.js 模式轻量版）**——DOM 文字框
  永久透明（连拖动中也不再显示 DOM 版），只保留虚线框与手柄做交互；文字一律由预览
  画布矢量绘制。R1.0.12~R1.0.14 系列的双层渲染不一致问题（重影/其他对象消失/贴边
  换行/手柄偏远）连根移除。
- page：**拖动实时重绘**——手势开始用 `renderBase()` 把无文字底图（L0+L1，含风格化
  量化图像层）量化一次缓存为 ImageData，拖动中每帧 `putImageData` + 全部文字矢量
  重画（rAF 节流），所见即所得；松手做一次全量合成（snapIdx 就近吸附恢复锐利边缘）。
  `renderComposite` 重构出 `drawBase` 共用底图逻辑，删除手势期 `objEditing` 过滤。
- page：**手柄贴合实测包围盒**——新增 `objMetrics()`（wrapText + measureText 实测
  文字渲染尺寸），画布绘制与 DOM 手柄框共用同一几何，手柄永远紧贴文字；删除 R1.0.14
  的固定换行宽度补丁与 webkitTextStroke 逻辑。
- page：**文字底色默认改回透明**——撤销 R1.0.13 的白底默认：`newObj` 默认
  `bg:0`；删除 `m13bg` 白底一次性迁移（已被迁移成白底的旧对象保持不变，可逐对象改回）。

### 涉及文件
- `moink/page/index.html`（meta 版本、.tobj CSS、objMetrics/drawObjs/drawBase/
  renderBase/liveDraw/startLive、renderComposite、relayoutOne、odDown/odMove/odUp、
  newObj、loadCfg）
- `moink/tools/smoke_page.js`（版本门禁 R1.0.15，23 项全 PASS）
- 备份：`moink/backups/index_pageR1.0.14.bak.html`（回退 = 直接热更此文件）

### 影响范围与注意事项
- 仅页面级改动，**固件零编译**；上传合成 / previewOK 门禁 / eink-warm 算法冻结区零改动。
- 性能：拖动中每帧仅底图贴回 + 文字矢量绘制；手势开始多一次全分辨率底图量化
  （取代原半分辨率快合成）。
- 浏览器离线实测：手柄框与实测包围盒完全一致（160/160 px）；拖动中画布暗像素 1470
  ≈ 松手后 1535（所见即所得，仅吸附锐利化差异）；拖到右缘行数恒 1（不换行）；
  新对象 bg=0（透明）。

---

## [page R1.0.14 + fw 不变] 2026-09-17

### 修复
- page：**调节某文字对象时其余文字对象消失**（R1.0.13 回归）——编辑手势期间画布改为只排除
  **正在编辑的那一个**对象（`objs.filter(k !== od.i)`），其余文字照常烤入画布保持可见
  （且显示设备真实量化效果）；DOM 层规则不变（仍仅被拖对象可见，防重影）。
- page：**文字拖到边缘自动换行、松手后恢复**（DOM 与画布排版模型不一致）——DOM 文字框改为
  **固定换行宽度**（`o.wrap` 优先，否则 0.94×屏宽，与画布 wrapText 同宽），位置不再影响换行；
  覆盖层 `overflow:hidden` 按预览边界裁剪，与画布裁剪行为对齐（贴边时手柄可能被裁一半，属预期）。

### 涉及文件
- `moink/page/index.html`（meta 版本、renderComposite 两处调用、relayoutOne 固定宽度、objLayer CSS）
- `moink/tools/smoke_page.js`（版本门禁 R1.0.14，23 项全 PASS）
- 备份：`moink/backups/index_pageR1.0.13.bak.html`（回退 = 直接热更此文件）

### 影响范围与注意事项
- 仅页面级改动，**固件零编译**；性能不变（合成次数与 R1.0.13 一致）。
- 浏览器离线实测：双对象场景拖 A 时 B 暗像素持续可见、贴边行高 42px（未翻倍=无换行）、
  DOM 宽度锁定 363px、松手全部恢复。

---

## [page R1.0.13 + fw 不变] 2026-09-17

### 修复
- page：**文字拖动/旋转/缩放手势期间「重影」**——此前预览画布（量化烤入的文字）与 DOM 覆盖层（编辑用
  文字）同时可见，手势只移动 DOM 层，画布旧文字原位不动直至松手才重合成，造成拖动时出现两份文字。
  修复为「编辑期间单一视觉源」：手势开始置 `objEditing` 并立即半分辨率重合成**跳过文字层**（画布清空
  文字，DOM 版为唯一可见文字，补染 `-webkit-text-stroke` 描边）；静止时反向——DOM 文字透明，
  画面只显示画布量化版（= 设备真实输出）。上传合成与 previewOK 门禁零影响。

### 修改
- page：**文字旋转 90° 贴合**——与裁剪旋转同规则（±3° 阈值吸附到 90° 整数倍），拖动右上旋转柄与
  面板「方向」滑杆均生效（滑杆值即时回写吸附结果）。
- page：**文字底色默认白底**——`newObj` 默认 `bg:1`（拍立得/便签一致）；
  `loadCfg` 一次性迁移旧默认透明底对象为白底（`cfg.m13bg` 防重入，仅 bg===0 的既有对象）。
- tools：`smoke_page.js` 版本门禁更新 R1.0.13（23 项全 PASS）。

### 涉及文件
- `moink/page/index.html`（meta 版本、renderComposite 文字层守卫、objLayer pointerdown/odUp/
  relayoutOne 编辑态切换、odMove+tRot 旋转吸附、newObj/loadCfg 白底默认与迁移）
- `moink/tools/smoke_page.js`（版本门禁）
- 备份：`moink/backups/index_pageR1.0.12.bak.html`（回退 = 直接热更此文件）

### 影响范围与注意事项
- 仅页面级改动，**固件零编译**（fw 维持 R1.0.7），页面热更即可生效。
- 每次拖动手势新增 2 次合成（开始半分辨率 + 结束全分辨率）；图像层有 cropCache，实测 PC 端单次
  约 30-80ms，手机端可接受。
- 编辑手势瞬间画布文字短暂消失属预期行为（松手即回）；若热更后见「静止时文字发虚/重边」，为
  R1.0.12 遗留现象，本版已一并消除。

---

## [page R1.0.12 + fw 不变] 2026-09-17

### 新增
- page：图像管线重构为**「拍立得 / 便签」双模式**——拍立得以图为主（裁剪 → 可选留白、文字叠加），
  便签以文字为主（自由摆放，可调字体/颜色/底色，无图像无抖动）。
- page：**内嵌 Cropper.js v1.6.2**（MIT，min 37,369B + css 3,795B，存档于 `page/vendor/`）——
  裁剪支持双指捏合缩放、拖动移动、自由旋转（滑杆 + ±90° 按钮）、**90° 整数倍自动贴合**（±3° 阈值）；
  `checkOrientation` 自动校正手机照片 EXIF 方向。
- page：**留白**——勾选后可按 px 指定上/右/下/左四边留白，裁剪框比例随内容区（屏幕内缩）自动变形，
  留白区保持纯白、**不参与风格化**（避免暖调污染白边）。
- page：**文字对象系统**——替代原单条 cfg.text；支持多对象、画布内拖动 / 右下柄缩放 / 右上柄旋转、
  字体/大小/颜色/方向调节；拍立得模式强制**透明底 + 可调描边**（白/黑边），便签模式可选对象底色
  与屏幕底色（白/黑）。预览画布上有可交互覆盖层，控制面板作用于选中对象。

### 修改
- page：`renderComposite` 分层合成——L0 白底（含留白区）→ L1 图像层（风格化+抖动只作用此层，
  由 Cropper `getCroppedCanvas` 供图并缓存）→ L2 文字对象（调色板纯色透明叠加，读回 snapIdx 吸附）。
- page：便签模式隐藏「风格」面板；旧版整列文字排版（textMetrics）退役。
- page：旋转角持久化 `cfg.cropRot`（-180..180）；新增 cfg：padOn/padT/R/B/L、textOn、objsImg/objsNote。
- page：旧版 `cfg.text` 一次性迁移为单个文字对象（拍立得/便签各一份，textOn 自动勾选）。
- tools：`smoke_page.js` 适配双 script 块（闭合符防线 1→2）并新增 8 项结构检查；
  `check_algo.py` 冻结比对移除已退役的 drawCropInto（12/12 MATCH）。

### 修复
- （无独立修复项；裁剪体验差/EXIF 方向问题由 Cropper 内嵌一并解决）

### 涉及文件
- `page/index.html`（60,788B → 110,896B）、`page/vendor/cropper.min.js`、`page/vendor/cropper.min.css`（新增存档）、
  `tools/apply_r1012.py`（手术脚本）、`tools/smoke_page.js`、`tools/check_algo.py`；
  备份 `backups/index_pageR1.0.11.bak.html`。

### 影响范围与注意事项
- **仅页面改动，固件零改动**（api=1 不变，帧格式不变）；页面热更即可生效，无需刷机。
- web 分区占用约 110.9KB / 960KB，充裕；后续固化进固件时 app.bin 约 +50KB，Flash 仍有富余。
- 回退：热更 `backups/index_pageR1.0.11.bak.html` 即可恢复 R1.0.11。
- 已知取舍：iOS 超大图裁剪内存上限（Cropper 官方提示）首版不做预缩，上机如有问题再评估。

---

## [page R1.0.11 + fw R1.0.7] 2026-09-17

### 新增
- page：页面重构为**双标签页**——「图像」（选图/裁剪/风格/上传）与「设备」分离，顶部标签栏切换。
- page：「设备」标签内设置项归类为四组小节——**休眠与唤醒 / 热点设置 / 屏幕设置 / 系统维护**；
  状态区新增**固件版本、页面版本、API 版本**三行显示。
- page：「休眠与唤醒」增加**保存按钮**（不再随下拉框变更即时保存，保存后显示「已保存 ✓」反馈）。
- page：「下载离线客户端」从维护区隐藏，转为**实验性功能**——地址栏追加 `?lab=1` 刷新后显示
  （导出逻辑保留，绑定不受影响）。

### 修复
- fw：**构建依赖修复**——PIO IDF 构建不跟踪 `version.h` 隐式依赖，`ota_web.c.o` 未随版本号重编，
  导致 `/api/info` 的 page 版本 fallback 串陈旧（R1.0.10）；CMakeLists 显式为全部源文件声明
  `version.h` 的 OBJECT_DEPENDS。fw R1.0.6 从未上机，被本版取代。

### 涉及文件
`page/index.html`、`src/index_html.h`（再生成）、`src/CMakeLists.txt`、`src/version.h`、`src/version.h` 相关 `src/*.c.o`

### 影响范围与注意事项
- 纯页面改动可直接热更 `page-R1.0.11.html`；fw R1.0.7 仅修构建依赖与 fallback 版本串，可随下次 OTA 顺带升级，无急迫性。
- 回退：`backups/page-R1.0.10.html.bak`（页面）、`backups/main.c.R1.0.5.bak`；基线快照 releases/ 不受影响。

---

## [fw R1.0.6 + page R1.0.10] 2026-09-17 ★基线版本（上机验证通过，已固化至 releases/）

### 修复
- fw：跨源上传预检 404——esp_http_server 默认 URI 精确匹配导致 `OPTIONS *` 通配路由从未生效，
  非简单请求（如 .bin 的 octet-stream）跨源上传被浏览器拦截报「net」。
  `main.c` 加 `cfg.uri_match_fn = httpd_uri_match_wildcard;`。
- page：OTA 请求体包 `text/plain` Blob 变为简单请求，**免预检、兼容旧固件**（R1.0.3 也能直接 OTA）。

### 涉及文件
`src/main.c`、`page/index.html`、`src/version.h`

### 影响范围与注意事项
- OPTIONS 通配路由自此真正生效，所有 API 的跨源访问可用；现有精确路由不受影响。
- 对旧固件发起本地 OTA 时，页面可能显示「失败：net」但**升级实际成功**（旧固件响应无 CORS 头），
  以设备重启和刷新后版本为准；新固件下状态显示正常。

---

## [fw R1.0.5 + page R1.0.9] 2026-09-17

### 新增
- page：OTA 目标地址固定 `http://192.168.4.1/api/ota`（纯 SoftAP，IP 恒定）——页面从任意来源打开
  （设备内嵌 / 离线客户端 / 本地文件）都能直接升级固件，不再依赖 curl。
- page：固件上传成功提示「约 45 秒内勿断电」；失败提示注明热点检查。

### 修改
- fw：`/api/ota` 成功响应加 `Access-Control-Allow-Origin: *`（跨源时浏览器才能读到成功状态）。
- page：`postFile` 拆出 `postFileTo(url,…)`；本地预览模式（file:// 无 MOINK_BASE）上传给出明确提示
  而非「net」；连接状态显示「本地预览（未连设备）」。

### 涉及文件
`page/index.html`、`src/ota_web.c`、`src/version.h`

### 影响范围与注意事项
- 仅 OTA 路径行为变化；图片/页面热更上传仍走相对地址。
- 已知遗留：本地页面 OTA 对 **R1.0.3/R1.0.4** 固件仍会报 net（预检 404，见 R1.0.6）。

---

## [fw R1.0.4] 2026-09-17

### 修复
- **web 分区页面静默损坏**：web_handler 增量擦除以 `written % 4096 == 0` 为条件，而 `httpd_req_recv`
  返回块大小任意 → 块偏离 4K 边界后写入跨越到未擦除扇区 → flash 数据被静默按位与坏
  （页面头部幸存、脚本中段损坏，表现为页面成"静态壳"）。
  改为**按扇区对齐拆分写入**（块跨扇区时切开，每扇区首次写入前先擦）。
- `ota_web_has_page()` 升级为长度 + CRC32 双重校验：web 分区页面损坏时**自动回退内嵌页**（自愈）。

### 涉及文件
`src/ota_web.c`

### 影响范围与注意事项
- 修复后页面热更写入才真正可靠；旧固件 R1.0.3 上传页面存在损坏风险，勿用。

---

## [fw R1.0.3 + page R1.0.7] 2026-09-17

### 修复
- fw：**恢复出厂不再清除页面热更标记**——原 `nvs_erase_all` 会把同命名空间的
  web_len/web_crc/page_ver 连带擦掉导致回退内嵌页；改为逐键擦设置键
  （panel/hflip/sleep_s/wake_s/ap_ssid/ap_pass）。
- fw：**电池未连接检测**——开发板未接电池时 ADC 悬空读数乱漂（实测 3.2/3.3/17.6V 交替）；
  跨请求状态机：读数须在单节锂电物理范围（2400~4600mV）且连续 3 次轮询有效才返回电压，
  否则返回 -1。
- page：电池栏对无效读数显示「未连接」。

### 涉及文件
`src/settings.c`、`src/power.c`、`page/index.html`、`src/version.h`

### 影响范围与注意事项
- 恢复出厂后页面热更保留；清除页面请用维护区「恢复内置页面」。

---

## [page R1.0.6] 2026-09-17

### 修复
- **移除预压缩**：`createImageBitmap` 的 resizeWidth/resizeHeight 是强制绝对尺寸（非长边上限），
  竖图被拉成 2048×2048 方图变形；loadFile 回归 M7 状态（保留 URL 保活 + 预览锁）。
- **预览图被文字底色盖住**：drawTextLayer 无条件整屏 fillRect；加 noBg 参数，
  图像模式叠加文字时透明底。
- **文字与图像处理分离**：渲染管线重排为 renderComposite——图像层单独 warmMap+quantize
  （抖动/色调只作用图像），文字以纯调色板色最后叠加，读回 snapIdx 就近吸附（文字无抖动）；
  删除 drawLogical；底色选项仅便签模式显示。

### 涉及文件
`page/index.html`、`src/index_html.h`（再生成）

### 影响范围与注意事项
- 文字便签模式不再做风格化（底色+文字直绘）；风格板块只对图像生效。
- 风格参数对合成结果的映射由「图像量化后文字就近吸附」实现，文字边缘干净无抖动噪点。

---

## [fw R1.0.2 + page R1.0.3~R1.0.5] 2026-09-17

### 修复
- fw R1.0.2：**web_handler/ota_handler 栈溢出**——httpd 任务栈仅 4KB，handler 栈上放
  buf[4096]+head[8192]（12KB）导致 /api/web 上传断连「net」；收包缓冲改文件级静态共享
  （s_buf/s_head），整片预擦改逐扇区（该增量擦除的边界 bug 由 R1.0.4 完成收尾）。
- page R1.0.2：图片 blob URL 不再在 onload 里立即 revoke（部分内核 drawImage 画不出、缩略图裂图），
  改为换图时吊销。
- page R1.0.3：**预览门禁**——预览成功（previewOK）才解锁上传按钮，落实「先离线跑通再上传/OTA」。
- page R1.0.5：**图像白板真根因**——舞台 `#src` 误写为 `<img>`（应为 `<canvas>`），
  renderStage 调 getContext 抛错致整条图像管线从第一步死亡；恢复 canvas。

### 涉及文件
`src/ota_web.c`、`src/main.c`（HTTPD_STACK 注释）、`page/index.html`、`src/index_html.h`、`src/version.h`

### 影响范围与注意事项
- page R1.0.4 的 createImageBitmap 预压缩后被 R1.0.6 移除（变形），仅 R1.0.4 版本短暂存在。

---

## [page R1.0.1] 2026-09-16

### 修复
- 离线客户端导出函数的 JS 字符串含字面量 `</script>`，导致页面主脚本被浏览器提前终结
  （页面底部漏源码、启动初始化与设置加载失效）；转义为 `<\/script>`。
- smoke_page.js 新增静态防线：全文件 `</script>` 计数必须为 1、启动块必须完整。

### 涉及文件
`page/index.html`、`tools/smoke_page.js`、`src/index_html.h`

---

## [fw R1.0.0 + page R1.0.0] 2026-09-16

### 新增
- **R1 首版**：固件全新重写（epd_drv 锁屏驱动 / settings / netif_ap 纯 SoftAP / captive /
  frame 帧接收 / power 深睡唤醒 / ota_web / version），删除 STA 配网、拉图、局部刷新、引导条、蓝牙；
  页面全新重写（eink-warm 算法逐行冻结 + M5 式 90° 裁剪 + 文字便签）。
- 帧格式 v1（16B 头 + CRC16-CCITT-FALSE + 2bpp 载荷 105,984B）；契约文档 `docs/CONTRACT.md`。
- 工具链：make_index_header / check_frame / smoke_page / check_algo / package_bins / flash_moink。

### 涉及文件
`moink/` 全目录（src/、page/、tools/、docs/）

### 影响范围与注意事项
- 首刷基线；分区表 nvs 16K + otadata 8K + phy 4K + ota_0/1 各 1.5M + web 960K。
- 占用：RAM 静态 10.1%、Flash 56.0%。
