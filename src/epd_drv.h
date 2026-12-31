#ifndef EPD_DRV_H
#define EPD_DRV_H

#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>

/*
 * JDY79668 协议四色电子墨水屏驱动（K/W/R/Y，2bpp，4 像素/字节）。
 * 从社区 InkSight 适配移植（epd_driver.cpp + 屏幕修改适配驱动/epd7in3g-A0.cpp）。
 *
 * 两种拆机屏运行时切换（无需重刷）：
 *   A0 - 768 x 552，隔行半屏 Y 映射（已在真机验证）
 *   A1 - 可见区 768 x 552（与 A0 外观一致）、TRES 768 x 600，完整 JD79665
 *        式初始化，单帧一次 0x83 布防。移植自 InkSight_adapt_HUAWEI_eink
 *        firmware/src/epd_driver.cpp (EPD_PANEL_38_JD79665_BWRY)，华为手机壳
 *        A1 版本；真机确认栅极为顺序寻址，768x552 帧顺序直写即 1:1 铺满可见区。
 *        编号同为 A1、但刷新分两半且有接缝的「A1.1 批次」也选 A1：
 *        R1.2.0 已删除 A1.1 专属画像与诊断变体（参数与 A1 完全相同）。
 *        R1.2.2 删除 800x600 对照诊断档，A1 只剩 768x552 顺序一种策略。
 *
 * epd_display_2bpp() / epd_display_2bpp_wh() 期望的帧缓冲布局：
 *   行 r 存逻辑行 y = H-1-r（缓冲自下而上存储），
 *   每字节 4 像素、MSB 优先，像素 x 在位 (6 - 2*(x%4))，
 *   色码 0x00=黑 0x01=白 0x02=黄 0x03=红（A0 实测）。
 */

typedef enum {
    EPD_PANEL_A0 = 0,
    EPD_PANEL_A1 = 1,
    EPD_PANEL_COUNT
} epd_panel_t;

typedef struct {
    uint16_t w;
    uint16_t h;
    uint32_t buf_len;        /* w/4*h 字节的 2bpp 载荷 */
    int8_t   lower_y_base;   /* 下半屏 Y 映射偏移（A0: -1） */
    uint8_t  linear;         /* 1 = 整窗 + 单次线性 0x10 写入 */
} epd_profile_t;

extern const epd_profile_t EPD_PROFILES[EPD_PANEL_COUNT];

/* 静态帧缓冲按 800x600/4 = 120000 字节分配（沿用旧上限，留出余量）；
   A0 / A1 的 768x552 帧（105984）用同一块缓冲的前段。 */
#define EPD_MAX_W         800
#define EPD_MAX_H         600
#define EPD_MAX_BUF_LEN   (EPD_MAX_W / 4 * EPD_MAX_H)   /* 120000 */
#define EPD_A0_W          768
#define EPD_A0_H          552
#define EPD_A1_W          768       /* A1 可见区 / 768x552 帧 */
#define EPD_A1_H          552
#define EPD_A1_GATES      600       /* A1 TRES / 刷新窗栅极行数（可见 552 + 边框 48） */

/*
 * 引脚映射（R1.2.2 起运行时可配，见 settings.h 的 pin_cfg_t / PIN_PRESETS）：
 *   ADC / 唤醒 / SCK / MOSI / CS / DC / RST / BUSY 八脚由设置决定，
 *   默认档 = SCK4 MOSI6 CS7 DC1 RST3 BUSY10、唤醒 5、ADC 0。
 *   另有「排线」「整合板」两档预设与用户自定义档；改引脚需重启生效。
 *   另有一个固件固定的自锁脚 GPIO2（MOS 一键开机），不在此表中。
 */

/* 初始化 SPI 总线 + GPIO（引脚取自 settings_pins()）。成功返回 0。 */
int epd_init(void);

/* 选择活动屏画像。成功返回 0。 */
int epd_set_panel(epd_panel_t panel);

/*
 * ★ A1 驱动策略（R1.2.2 起只有一种，不再可切换）。
 *
 *   FB-013 真机定案（2026-09-23，fw R1.1.2）：这块玻璃的**可见区恒为 768x552**
 *   （外观与 A0 一致），帧里多出来的行列**不显示**；且栅极是**顺序寻址**的
 *   ——顺序写栅极 0..599 得到的是**连续完整**的画面（无上下穿插、无横向条纹），
 *   只是右 32 列 / 下 48 行被可见区裁掉。因此此前由卖家固件取证反推的
 *   「两 bank 交错栅极」模型作废，交错映射路径（旧 2 / 3 / 4 档）已整体删除。
 *
 *   R1.2.2：真机验收通过后，只保留唯一正解——
 *       帧 768x552，TRES/刷新窗 768x600，写入窗口 (0..767, 0..551) +
 *       单次 0x10 连发 552 行 x 192 B，栅极号 = 行号（顺序）。
 *       1:1 铺满可见区：不裁切、不重采样、无白边。行内固定整行镜像。
 *   原「2 NATIVE800」800x600 对照诊断档连同其接收路径一并删除（api 仍为 2：
 *   帧头格式零变动，只是不再接受该对照几何）。
 */

/* 当前画像（永不为 NULL）。 */
const epd_profile_t *epd_profile(void);

/* 画像显示名（"A0" / "A1"）。 */
const char *epd_panel_name(epd_panel_t panel);

/*
 * 上下颠倒（180°）开关 —— 供「设备装反了」的用户用。
 *
 * ★ 为什么放在固件里：面板本身写入就带一次 180°（行倒序 + 行内镜像），
 *   本开关再叠一次 180°，两次相抵等于**直写**；整帧、局部黑白快刷、
 *   将来设备端渲染的日历都走同一条分支，所以朝向永远一致。
 *   页面不再自己转 —— 否则设备端生成的内容就没人管朝向。
 *
 * 立即生效，不需要重启；不需要重刷当前画面（下次刷新即按新朝向）。
 */
void epd_set_vrot(bool on);

/*
 * 完整显示周期，最多尝试 3 次：
 * reset -> PSR/TRES/上电 -> 写 2bpp 帧 -> 刷新 -> 断电。
 * `frame` 必须为 epd_profile()->buf_len 字节。成功返回 0。
 */

/* 同 epd_display_2bpp()，但显式给出本帧几何（当前只接受 768x552）。 */
int epd_display_2bpp_wh(const uint8_t *frame, uint16_t w, uint16_t h);

/*
 * 校验帧几何是否被当前画像接受。
 *   A0 / A1：都只接受 768x552，载荷长度必须与几何自洽。
 *   （R1.2.2 起 A1 的 800x600 对照档与接收路径已删除。）
 */
bool epd_frame_geom_ok(uint16_t w, uint16_t h, uint32_t len);

/*
 * 残影清理：整屏填单色并刷新 `cycles` 次（黑/白交替）。
 * 每次约一次全刷新（本屏约 15~25 秒）。
 */
int epd_clear_cycles(int cycles);

/* ---------------- R1.4.2：局部黑白快刷（驱动层） ----------------
 *
 * 只做「黑白」：把指定像素驱动到黑或白，2 遍 pass ≈ 150 ms，对比整屏 10~40 s。
 * 原理是把 PSR 切到寄存器 LUT（0x4B 0xF9）+ 写 2048 B 自定义波形（0x20），
 * 再用每像素 2 bit 的**动作位**选 lane。
 *
 * ★★ 坐标约定：**窗口永远是整屏，行序与整帧完全相同**。
 *   整帧路径是「面板第 j 行 ← payload 第 (551-j) 行 + 整行 180°」，页面打包时
 *   又预旋转 180°，两者相抵所以屏幕正向。本模块一个字都不改地复用这条映射，
 *   因此**不涉及任何窗口坐标换算**（前面几轮在窗口上反复猜轴，全部失败，故废弃）。
 *   回调收到的 y 就是 **payload 空间**的行号 —— 与页面打包进帧的坐标完全一致。
 *
 * 三条明确限制：
 *   1. **只出黑白** —— 被驱动的像素原来的黄/红会丢失，不适合照片；适合白底黑字
 *      的时钟 / 日历 / 倒计时 / 角标这类局部更新。
 *   2. **只有 A1 画像**（linear / JD79665 完整初始化）支持，A0 返回 -1。
 *   3. 调用前面板必须已 epd_panel_init()（唤醒 + 上电），刷完由调用方 0x02 断电。
 *
 * 回调：y = payload 行号（0 = 图片最上一行），row 需填满 192 B，
 *       每像素 2 bit：00 = 不动   01 = 驱到黑   10 = 驱到白。
 *       调用前驱动会先把 row 清零，所以「不动」的像素不用显式写。
 */
typedef void (*epd_partial_row_fn)(int y, uint8_t *row, void *ctx);

/* 执行一次局部黑白刷（两遍 pass）。成功返回 0。 */
int epd_partial_apply(epd_partial_row_fn fn, void *ctx);

/* ---------------- R1.5.4：PTL 真窗口 ROI 局部刷 ----------------
 *
 * 与 epd_partial_apply() 同一套动作位 / LUT / 两遍 pass，区别只有两点：
 *   · 0x83 开的是**目标矩形**而不是整屏：玻璃 [x,x+w) -> RAM [768-x-w, 767-x]，
 *     竖直方向沿用整帧映射（玻璃行 g = payload 行 551-g）；
 *   · 每行只传送 w/4 字节（240x120 的窗 = 7.2 KB，整屏是 106 KB）。
 * 换算与参考实现 epd_set_visible_window() 一致，本仓不再自造轴向。
 *
 * 约束：x / w 必须 4 的倍数（2bpp 整字节对齐）；不支持 vrot 档与 A0 画像；
 * 位置正确性需要人眼确认，生产路径默认仍走整屏窗，本接口供 /api/ptest?roi= 使用。
 */
int epd_partial_apply_rect(int x, int y, int w, int h, epd_partial_row_fn fn,
                           void *ctx);

/* ROI 自检：在 (x,y,w,h) 内铺纯黑（invert=1 铺纯白），自带唤醒/上电/断电/深睡。 */
int epd_partial_rect_selftest(int x, int y, int w, int h, int invert);

/* ---------------- R1.5.2：刷新健康统计 + start/poll 两段式 ----------------
 *
 * 为什么拆两段：整屏刷新的「等 BUSY」以前是一个 10 ms 轮询的死等循环，一占就是
 * 15 s。拆成 begin / poll 之后，调用方每轮自己 vTaskDelay，刷新期间 CPU 还能跑
 * 心跳、按键、HTTP —— 观感上就是「刷屏时设备不再假死」。
 *
 * 波形时长校验：0x12 到 BUSY 释放的时长是唯一能**不需要肉眼**判断波形是否
 * 正常工作的信号——
 *   · 局部快刷走的是自定义 LUT（18 帧 ≈ 151 ms），若 LUT 没装进去，控制器会
 *     退回 OTP 整波形，时长会从 ~150 ms 跳到秒级；
 *   · 整屏刷新的正常区间是 8~40 s（A1 实测 14.7 s），明显偏短意味着波形被
 *     中途 0x02 断电截断，偏长意味着控制器卡在驱动里。
 * 越界只告警不判失败（数据收集优先），计数通过 epd_refresh_stats() 暴露给
 * /api/info，方便远程看「这台屏最近刷得对不对」。
 */
typedef struct {
    uint32_t last_ms;        /* 最近一次刷新的 0x12 -> BUSY 释放时长 */
    uint32_t last_expect_ms; /* 该次刷新的期望时长（区间中值） */
    uint16_t ok_count;       /* 落在期望区间的次数 */
    uint16_t warn_count;     /* 越界次数 */
    uint8_t  last_kind;      /* 0 = 整屏, 1 = 局部 */
    uint8_t  last_in_range;  /* 1 = 最近一次在区间内 */
} epd_refresh_stats_t;

const epd_refresh_stats_t *epd_refresh_stats(void);

/* 两段式刷新：begin 下发 0x12 并等 BUSY 下降沿（≤2 s）；
   poll 返回 0 = 仍在驱动、1 = 完成、-1 = 超时或状态错乱。 */
int epd_refresh_begin(void);
int epd_refresh_poll(void);

/* 调整驱动帧数（12~48，默认 18；每帧约 8.4 ms）。帧数越多黑白越纯，时间线性增加。
 * 下次局部刷生效（会重装 LUT）。 */
void epd_partial_set_frames(int frames);

/* 驱动层自检：正中 240x240 白底，左上 48x48 大块 + 右上 24x24 小块 + 左下 32x32 中块，
 * invert 黑白互换。自带唤醒 / 上电 / 断电 / 深睡，不依赖页面。 */
int epd_partial_selftest(int invert);

/* 自检图案侧预旋转（0..3 = 顺时针 90°×N），用来抵消面板侧的实际旋转。
 * 真机发现输出方向不对时用它试 4 个值，确定后页面照抄同一角度。 */
void epd_partial_set_rot(int rot);

/* 发送面板深睡命令（0x07 0xA5）。用完可安全调用。 */
void epd_panel_deep_sleep(void);

/* R30H（PLL）固定用原厂动态帧率档 0x08：低 3 位 = 帧率档位，
   bit3 = 动态帧率使能。空闲自动降频最省电；A0 初始化序列不发 0x30，
   只有 A1 会下发。曾试过 120 Hz 档（0x07 / 0x0F），实测整屏刷新
   两种档位都是 ~15 s，没有收益，已整体移除（2026-11-16）。 */
#define EPD_PLL_DYNAMIC  0x08

#endif /* EPD_DRV_H */
