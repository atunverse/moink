/*
 * JDY79668 四色电子墨水屏驱动（华为 nova14 拆机屏）。
 * 从社区 InkSight 适配移植：epd_driver.cpp (EPD_PANEL_75_JDY79668)
 * 与 屏幕修改适配驱动/epd7in3g-A0.cpp。序列保持 1:1：
 *   init:  RST 脉冲 -> 等 BUSY -> PSR(0x00 0x0B) -> TRES(w x h)
 *          -> PWR_ON(0x04) -> 等 BUSY
 *   frame: 逐行 0x83 部分窗（隔行半屏 Y 映射）+ 0x10 数据，
 *          行自下而上、列倒序、字节内 2bit 组亦倒
 *   refresh: 0x12 0x00 -> 等 BUSY（最长 45 s）
 *   power off: 0x02 0x00 -> 等 BUSY
 *   deep sleep: 0x07 0xA5
 * BUSY 低有效。
 *
 * A0 (768x552) 已在真机验证。800x600 社区 A1 画像旧项目 M6 已移除。
 *
 * A1 (恒 768x552 顺序直写) 是第二套社区适配——InkSight_adapt_HUAWEI_eink
 *（华为手机壳 A1 版本，EPD_PANEL_38_JD79665_BWRY）。与 A0 同物理玻璃、同可见区
 *（768x552），但控制器握手不同：更长的初始化块（0xAA 解锁、0x01 驱动输出、
 * 0x65/0x84 级联设置）。它还需要长得多的 BUSY 窗口（180 s）。
 *
 * R1.4.2（2026-12-03）：删掉「0x12 后 250 ms 内释放就固定睡 14 s」的猜时间做法。
 * 控制器接受 DRF 后会先报 READY、再开始真正驱动，于是 BUSY 有一个「先高后低」的
 * 假释放窗口；正确判据是**先等下降沿（≤2 s），再等释放**（参考项目 epd_wait_drive()）。
 * 原写法在真刷短于 14 s 时白等，长于 14 s 时会被 0x02 提前断电而截断波形。
 *
 * R1.1.0（FB-010）：A1 弃用「整窗 + 顺序线性写」（R1.0.8–R1.0.11 的做法，真机
 * 表现为纵向条纹 + 左右镜像）。
 * R1.1.2（FB-013）：真机定案可见区恒 768x552、栅极顺序寻址 ⇒ 默认档改为
 * 「768x552 顺序直写」；旧的「两 bank 交错」模型与交错映射路径整体删除。
 * R1.2.0（FB-015）：删除 A1.1 诊断变体与专属画像，A1.1 批次屏直接选 A1。
 * R1.2.2：真机验收通过后删除 800x600 对照诊断档，A1 只剩 768x552 顺序直写；
 *         引脚（SPI 六线 + BUSY）改为运行时从 settings_pins() 载入。
 */
#include "epd_drv.h"
#include "settings.h"

#include <string.h>

#include "driver/gpio.h"
#include "driver/spi_master.h"
#include "esp_log.h"
#include "esp_rom_sys.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

static const char *TAG = "epd";

/* R1.4.2：4 MHz -> 8 MHz。整帧 106 KB 传输 0.21 s -> 0.11 s，实测同款玻璃
   参考项目在 10 MHz 稳定；8 MHz 留一档余量给排线/杜邦线。 */
#define SPI_HZ        8000000
#define BUSY_TIMEOUT_REFRESH_MS 45000
#define BUSY_TIMEOUT_INIT_MS    10000
#define BUSY_TIMEOUT_LONG_MS    180000  /* A1：这块屏很慢 */
/* 行缓冲按最宽的合法帧分配：当前最大帧宽 768 -> 192 字节。 */
#define MAX_ROW_BYTES (EPD_A1_W / 4)  /* 192 */

const epd_profile_t EPD_PROFILES[EPD_PANEL_COUNT] = {
    [EPD_PANEL_A0] = { EPD_A0_W, EPD_A0_H, EPD_A0_W / 4 * EPD_A0_H, -1, 0 },
    [EPD_PANEL_A1] = { EPD_A1_W, EPD_A1_H, EPD_A1_W / 4 * EPD_A1_H,  0, 1 },
};

static const epd_profile_t *s_prof = &EPD_PROFILES[EPD_PANEL_A0];
static epd_panel_t s_panel = EPD_PANEL_A0;
static int8_t s_lower_y_base = -1;
static bool s_hflip = false;
static spi_device_handle_t s_spi;

/* R1.2.2：引脚改为运行时载入（epd_init() 从 settings_pins() 读取）。
   SPI 六线 + BUSY 缓存在本地，避免每次调用都走 settings_get()。 */
static uint8_t s_pin_sck, s_pin_mosi, s_pin_cs, s_pin_dc, s_pin_rst, s_pin_busy;

/* R1.4.2 局部快刷：自定义 PSR/PWR/PLL/LUT 是否已装。epd_panel_init() 的硬件复位
   会把它们清回 OTP 默认值，所以每次 init 都要把它置 false（声明放前面是为了让
   epd_panel_init() 能直接清）。 */
static bool s_part_profile;

static int64_t now_ms(void) { return esp_timer_get_time() / 1000; }

/* ---- profile ---- */

/* 依画像选活动 profile（R1.2.2 起 A1 只有一种策略，无分支）。 */
static void profile_apply(void)
{
    s_prof = &EPD_PROFILES[s_panel];
    s_lower_y_base = s_prof->lower_y_base;
}

int epd_set_panel(epd_panel_t panel)
{
    if (panel < 0 || panel >= EPD_PANEL_COUNT) return -1;
    s_panel = panel;
    profile_apply();
    ESP_LOGI(TAG, "panel profile: %s %ux%u, %lu bytes/frame, %s",
             epd_panel_name(panel),
             (unsigned)s_prof->w, (unsigned)s_prof->h,
             (unsigned long)s_prof->buf_len,
             s_prof->linear ? "linear write" : "interleaved write");
    return 0;
}

const char *epd_panel_name(epd_panel_t panel)
{
    switch (panel) {
    case EPD_PANEL_A0:  return "A0";
    case EPD_PANEL_A1:  return "A1";
    default:            return "?";
    }
}

/*
 * 本帧的面板侧几何（TRES / 整窗 / 刷新区间都用它）。R1.2.2 起 A1 只有
 * 768x552 一种帧：面板侧 TRES / 刷新窗恒 768x600（多扫的 48 条栅极落在
 * 不可见边框区），768x552 帧 1:1 落在栅极 0..551。
 */
static int s_out_w = EPD_MAX_W;
static int s_out_h = EPD_MAX_H;

static void prepare_geom(uint16_t fw, uint16_t fh)
{
    (void)fw; (void)fh;
    if (s_panel == EPD_PANEL_A1) {
        s_out_w = EPD_A1_W;
        s_out_h = EPD_A1_GATES;
    } else {
        s_out_w = EPD_PROFILES[EPD_PANEL_A0].w;
        s_out_h = EPD_PROFILES[EPD_PANEL_A0].h;
    }
    ESP_LOGD(TAG, "geom: panel %dx%d", s_out_w, s_out_h);
}


const epd_profile_t *epd_profile(void) { return s_prof; }

void epd_set_hflip(bool on)
{
    /* R1.2.2：唯一生效档（A1 800x600 对照档）已删除，本开关当前无生效对象；
       保留仅为兼容既有 NVS 键与调用点。A0 仍按 180° 缓冲契约处理。 */
    if (!s_prof->linear) on = false;
    s_hflip = on;
    ESP_LOGI(TAG, "horizontal flip = %d", (int)on);
}


/* ---- low level ---- */

static esp_err_t spi_tx(const uint8_t *data, size_t len)
{
    spi_transaction_t t = {
        .length = len * 8,
        .tx_buffer = data,
    };
    return spi_device_polling_transmit(s_spi, &t);
}

/* 命令字节（DC 低），可选数据字节（DC 高），CS 手动。 */
static esp_err_t epd_cmd(uint8_t cmd, const uint8_t *data, size_t len)
{
    esp_err_t err;
    gpio_set_level(s_pin_dc, 0);
    gpio_set_level(s_pin_cs, 0);
    err = spi_tx(&cmd, 1);
    if (err == ESP_OK && len > 0) {
        gpio_set_level(s_pin_dc, 1);
        err = spi_tx(data, len);
    }
    gpio_set_level(s_pin_cs, 1);
    return err;
}

static void epd_reset(void)
{
    vTaskDelay(pdMS_TO_TICKS(20));
    gpio_set_level(s_pin_rst, 0);
    vTaskDelay(pdMS_TO_TICKS(40));
    gpio_set_level(s_pin_rst, 1);
    vTaskDelay(pdMS_TO_TICKS(50));
}

static int epd_wait_busy(uint32_t timeout_ms)
{
    int64_t t0 = now_ms();
    while (gpio_get_level(s_pin_busy) == 0) {   /* LOW = 忙 */
        vTaskDelay(pdMS_TO_TICKS(10));
        if (now_ms() - t0 > (int64_t)timeout_ms) {
            ESP_LOGE(TAG, "BUSY timeout (%lu ms), BUSY=%d",
                     (unsigned long)timeout_ms, gpio_get_level(s_pin_busy));
            return -1;
        }
    }
    return 0;
}

/*
 * R1.4.2：等一次「刷新真正开始」——先等 BUSY 下降沿（≤ edge_ms），再等它释放。
 *
 * 背景：控制器收到 0x12 后可能有几百 ms 仍报 READY，然后才拉低 BUSY 开始驱动。
 * 老代码把这段当成「假释放」，补一个固定 14 s 睡眠：真刷 <14 s 时白等，
 * >14 s 时 0x02 会在波形中途断电（画面截断/发灰）。参考项目
 * panyihang/3.98Inch-ESP32C3-EPD 的 epd_wait_drive() 用的是等下降沿，这里照做。
 *
 * 没等到下降沿不当失败（可能是极快的局部刷新或 BUSY 常高），退回普通等释放，
 * 由 busy_ms 超时兜底 —— 宁可按老路走完，也不要在半路丢掉一次刷新。
 */
static int epd_wait_drive(uint32_t edge_ms, uint32_t busy_ms)
{
    int64_t t0 = esp_timer_get_time();
    while (gpio_get_level(s_pin_busy) != 0) {
        int64_t waited_us = esp_timer_get_time() - t0;
        if (waited_us > (int64_t)edge_ms * 1000) {
            ESP_LOGW(TAG, "no BUSY falling edge within %lu ms (BUSY=%d), wait release",
                     (unsigned long)edge_ms, gpio_get_level(s_pin_busy));
            return epd_wait_busy(busy_ms);
        }
        /* 前 10 ms 密集采样，之后交给 RTOS 让出 CPU */
        if (waited_us < 10000) esp_rom_delay_us(50);
        else vTaskDelay(pdMS_TO_TICKS(1));
    }
    return epd_wait_busy(busy_ms);
}

/* ---- panel commands ---- */

/* 部分窗设置，与参考驱动完全一致。 */
static void epd_set_window(int width, int ys, int ye)
{
    uint8_t d[9] = {
        0x00, 0x00,
        (uint8_t)(((width - 1) >> 8) & 0xFF), (uint8_t)((width - 1) & 0xFF),
        (uint8_t)((ys >> 8) & 0xFF), (uint8_t)(ys & 0xFF),
        (uint8_t)((ye >> 8) & 0xFF), (uint8_t)(ye & 0xFF),
        0x01,
    };
    epd_cmd(0x83, d, sizeof(d));
}

/* 长 A1 初始化块辅助宏（命令 + N 数据字节）。 */
#define EPD_C1(c, a)      do { uint8_t d[1] = { (a) }; epd_cmd((c), d, 1); } while (0)
#define EPD_C2(c, a, b)   do { uint8_t d[2] = { (a), (b) }; epd_cmd((c), d, 2); } while (0)
#define EPD_C3(c, a, b, e) do { uint8_t d[3] = { (a), (b), (e) }; epd_cmd((c), d, 3); } while (0)
#define EPD_C4(c, a, b, e, f) do { uint8_t d[4] = { (a), (b), (e), (f) }; \
                                   epd_cmd((c), d, 4); } while (0)
#define EPD_C6(c, a, b, e, f, g, i) do { uint8_t d[6] = { (a),(b),(e),(f),(g),(i) }; \
                                         epd_cmd((c), d, 6); } while (0)

/*
 * A1 初始化，1:1 移植自 InkSight 华为 A1 适配（EPD_PANEL_38_JD79665_BWRY）。
 * 顺序不可乱：0xAA 解锁扩展寄存器，0x65/0x84 配置级联，0x83 必须在 0x04 上电前布防。
 */
static void epd_panel_init_a1(void)
{
    epd_reset();
    epd_wait_busy(BUSY_TIMEOUT_LONG_MS);
    vTaskDelay(pdMS_TO_TICKS(30));

    EPD_C6(0xAA, 0x49, 0x55, 0x20, 0x08, 0x09, 0x18);
    EPD_C1(0x01, 0x3F);                 /* 驱动输出控制 */
    EPD_C2(0x00, 0x4B, 0x69);           /* PSR */
    EPD_C4(0x05, 0x40, 0x1F, 0x1F, 0x2C);
    EPD_C4(0x08, 0x6F, 0x1F, 0x1F, 0x22);
    EPD_C4(0x06, 0x6F, 0x1F, 0x14, 0x14);
    EPD_C4(0x03, 0x00, 0x54, 0x00, 0x44);
    EPD_C2(0x60, 0x02, 0x00);           /* TCON */
    EPD_C1(0x30, EPD_PLL_DYNAMIC);      /* PLL：原厂动态帧率档，空闲自动降频 */
    EPD_C1(0x50, 0x3F);                 /* VCOM */

    int h_active = s_out_h;             /* prepare_geom() 定：A1 恒 600 条栅极 */
    int tres_w = s_out_w;               /* 恒 768（A1 顺序直写） */
    uint8_t tres[4] = { (uint8_t)(tres_w >> 8), (uint8_t)(tres_w & 0xFF),
                        (uint8_t)(h_active >> 8), (uint8_t)(h_active & 0xFF) };
    epd_cmd(0x61, tres, 4);             /* TRES */

    EPD_C4(0x65, 0x10, 0x00, 0x20, 0x00);
    EPD_C1(0xE3, 0x2F);
    EPD_C1(0x84, 0x01);                 /* 级联配置 */
    epd_set_window(tres_w, 0, h_active - 1);
    epd_cmd(0x04, NULL, 0);             /* 上电 */
    epd_wait_busy(BUSY_TIMEOUT_LONG_MS);
}

static int epd_panel_init(void)
{
    uint8_t psr[1]  = { 0x0B };

    /* 复位会丢掉自定义 PSR 与 0x20 LUT，标记必须同步失效（在 s_part_* 之前声明处定义）。 */
    s_part_profile = false;
    uint8_t tres[4] = { (uint8_t)(s_prof->w >> 8), (uint8_t)(s_prof->w & 0xFF),
                        (uint8_t)(s_prof->h >> 8), (uint8_t)(s_prof->h & 0xFF) };
    uint8_t z = 0x00;

    epd_reset();
    if (epd_wait_busy(BUSY_TIMEOUT_INIT_MS) != 0) return -1;
    vTaskDelay(pdMS_TO_TICKS(30));

    if (s_prof->linear) {
        epd_panel_init_a1();
        return 0;
    }

    epd_cmd(0x00, psr, 1);        /* PSR */
    epd_cmd(0x61, tres, 4);       /* TRES w x h */
    epd_cmd(0x04, &z, 0);         /* 上电 */
    if (epd_wait_busy(BUSY_TIMEOUT_REFRESH_MS) != 0) return -1;
    return 0;
}

/*
 * 写入一帧 2bpp。1:1 移植自 epdWriteMapped2bpp()：
 *  - 行 j = H-1 .. 0，源行 = H-1-j（缓冲自下而上存储）
 *  - 窗 Y：上半 j*2，下半 2*(H-j) + lower_y_base
 *    （A0 用 base -1 -> 2*(H-j)-1 已验证）
 *  - 列倒序发送，字节内 2bit 组倒序
 * 越界窗 Y 值被夹进 0..H-1，A1 标定错时也优雅降级而非写越界。
 */
/* 字节倒序 + 字节内 4 个 2bit 组倒序（180° 翻转）。 */
static void row_mirror(uint8_t *dst, const uint8_t *src, int row_bytes, bool flip)
{
    for (int i = 0; i < row_bytes; i++) {
        uint8_t s = src[row_bytes - 1 - i];
        dst[i] = flip ? s
                      : (((s & 0x03) << 6) | ((s & 0x0C) << 2) |
                         ((s & 0x30) >> 2) | ((s & 0xC0) >> 6));
    }
}

/*
 * A1 顺序直写 · 552（★唯一路径，FB-013 真机定案）：
 * 帧 768x552 -> 写入窗口 (0..767, 0..551) -> 单次 0x10 连发 552 行 x 192 B，
 * 栅极号 = 行号（顺序 0..551）。整窗 + 单次 0x10 + 整帧 CS 包络，
 * 1:1 落在 552 条可见栅极上：不裁切、不重采样、无白边。
 *
 * 行内固定整行镜像：真机对照确认这块屏只有镜像后才正向（与 A0 同向）。
 * 本档不读 s_hflip。
 */
static int epd_write_frame_a1_seq552(const uint8_t *buf)
{
    static uint8_t row[MAX_ROW_BYTES];
    const int W = EPD_A1_W, H = EPD_A1_H, RB = EPD_A1_W / 4;   /* 768 / 552 / 192 */
    uint8_t z = 0x00;

    epd_cmd(0x04, &z, 0);                       /* 上电（同参考驱动顺序） */
    if (epd_wait_busy(BUSY_TIMEOUT_REFRESH_MS) != 0) return -1;

    epd_set_window(W, 0, H - 1);                /* 窗口 (0..767, 0..551) */
    epd_cmd(0x10, NULL, 0);                     /* 写 RAM */

    gpio_set_level(s_pin_dc, 1);
    gpio_set_level(s_pin_cs, 0);
    esp_err_t err = ESP_OK;
    for (int j = 0; j < H && err == ESP_OK; j++) {
        /* 缓冲自下而上存储（180° 契约）：面板第 j 行取缓冲第 H-1-j 行。 */
        row_mirror(row, buf + (size_t)(H - 1 - j) * RB, RB, false);
        err = spi_tx(row, RB);
    }
    gpio_set_level(s_pin_cs, 1);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "SPI tx failed: %s", esp_err_to_name(err));
        return -1;
    }
    return 0;
}

/*
 * 整帧写入面板 RAM。
 *
 * 必须每次都写整帧：只写变化行会让其余 RAM 保持控制器上电时的内容，
 * 下次刷新就在整块玻璃上变成随机噪点。4 MHz 下整帧约 0.25 s，不值得裁剪。
 */
static int epd_write_frame_2bpp(const uint8_t *buf)
{
    static uint8_t row[MAX_ROW_BYTES];
    const int W = s_prof->w, H = s_prof->h, row_bytes = s_prof->w / 4;
    uint8_t z = 0x00;

    epd_cmd(0x04, &z, 0);                       /* 上电（同参考） */
    if (epd_wait_busy(BUSY_TIMEOUT_REFRESH_MS) != 0) return -1;

    if (s_prof->linear) {
        /* A1 只有 768x552 顺序直写一种路径（R1.2.2）。 */
        return epd_write_frame_a1_seq552(buf);
    }

    for (int j = 0; j < H; j++) {
        int flippedY = H - 1 - j;
        const uint8_t *src = buf + (size_t)flippedY * row_bytes;
        int ys = (j < H / 2) ? (j * 2)
                             : (2 * (H - j) + s_lower_y_base);
        if (ys < 0) ys = 0;
        if (ys > H - 1) ys = H - 1;

        epd_set_window(W, ys, ys);
        epd_cmd(0x10, &z, 0);                   /* 写 RAM */

        row_mirror(row, src, row_bytes, s_hflip);
        gpio_set_level(s_pin_dc, 1);
        gpio_set_level(s_pin_cs, 0);
        esp_err_t err = spi_tx(row, row_bytes);
        gpio_set_level(s_pin_cs, 1);
        if (err != ESP_OK) {
            ESP_LOGE(TAG, "SPI tx failed: %s", esp_err_to_name(err));
            return -1;
        }
    }

    /* epd_cycle() 紧随其后把 0x12 窗开到整屏。 */
    return 0;
}

static int epd_refresh(void)
{
    uint8_t z = 0x00;
    /* A1 整屏实测十几秒，给足 180 s；A0 保持 45 s。 */
    uint32_t busy_ms = s_prof->linear ? BUSY_TIMEOUT_LONG_MS : BUSY_TIMEOUT_REFRESH_MS;
    int64_t t0 = now_ms();

    if (epd_cmd(0x12, &z, 1) != ESP_OK) return -1;
    /* 先等 BUSY 落下（真开始驱动），再等释放 —— 不再猜「假释放 + 固定 14 s」。 */
    if (epd_wait_drive(2000, busy_ms) != 0) {
        ESP_LOGE(TAG, "refresh BUSY timeout after %lld ms", (long long)(now_ms() - t0));
        return -1;
    }
    ESP_LOGI(TAG, "refresh done in %lld ms", (long long)(now_ms() - t0));
    return 0;
}

static int epd_power_off(void)
{
    uint8_t z = 0x00;
    epd_cmd(0x02, &z, 1);
    return epd_wait_busy(BUSY_TIMEOUT_REFRESH_MS);
}

void epd_panel_deep_sleep(void)
{
    uint8_t z = 0xA5;
    epd_cmd(0x07, &z, 1);
    vTaskDelay(pdMS_TO_TICKS(200));
}

/* ================= 局部黑白快刷（R1.4.2，驱动层） =================
 *
 * 来源：panyihang/3.98Inch-ESP32C3-EPD 逆向出的 JD79665 可写波形方案。
 * 同一块玻璃、同一颗控制器，做法是：
 *   1) 把 PSR 置 0x4B 0xF9（让控制器用寄存器里的 LUT，而不是 OTP 默认表）；
 *   2) 写 2048 B 自定义 LUT（0x20），只留「不动 / 驱到黑 / 驱到白」三条 lane；
 *   3) 0x83 只开目标 ROI，0x10 送「每像素 2 bit 的动作位」：
 *        00 = 不动   01 = 驱到黑   10 = 驱到白
 *   4) 0x12 刷新，2 遍，18 scan ≈ 150 ms。
 *
 * 限制（写进契约，别扩大使用范围）：
 *   - **只能出黑白**：ROI 内原来的黄/红会被打掉，所以不适合照片，只适合
 *     「白底 + 黑字」这类局部更新（时钟、日历、倒计时、状态角标）。
 *   - 只有 A1 画像（linear / JD79665 完整初始化）走这条路；A0 直接返回 -1。
 *   - 动作位由调用方算（浏览器或设备端渲染），驱动不持有旧帧。
 *   - x / w 必须是 4 的倍数（2bpp 整字节对齐），且 ROI 不得越界。
 *   - 调用前面板必须已 epd_panel_init()（唤醒 + 上电）；刷完由调用方 0x02 断电。
 */

#define PART_LUT_BYTES   2048
#define PART_LUT_HEADER  7
#define PART_LUT_LANE    88
#define PART_LUT_STATES  11

static uint8_t s_part_lut[PART_LUT_BYTES];
/* 一次局部刷的驱动帧数（每帧 ≈ 8.4 ms）。参考配方是 18：空闲 18 / 驱黑 6 / 驱白 12。
   帧数越多驱动越充分（黑更黑、白更白），代价是时间线性增加。 */
static int s_part_frames = 18;

/* LUT 里 8 个状态的位序是反的（逆向结论），原样照搬参考实现。 */
static uint8_t part_encode(uint8_t logical)
{
    static const uint8_t pos[8] = { 4, 7, 6, 1, 0, 3, 2, 5 };
    uint8_t wire = 0xFF;
    for (unsigned b = 0; b < 8; b++) {
        if (logical & (1u << b)) wire ^= (uint8_t)(1u << pos[b]);
    }
    return wire;
}

/* 一条 lane = 11 个相位字节：起始 / 两帧图 / 驱黑 / 空闲 / 空闲 / 结束 / 驱白 */
static void part_lane(unsigned lane, uint8_t image0, uint8_t image1,
                      uint8_t dark, uint8_t light, uint8_t phase)
{
    const uint8_t logical[PART_LUT_STATES] = {
        1, image0, image1, dark, 0, 0, 1, light, 0, 0, phase
    };
    uint8_t *p = s_part_lut + PART_LUT_HEADER + lane * PART_LUT_LANE;
    for (int i = 0; i < PART_LUT_STATES; i++) p[i] = part_encode(logical[i]);
}

/* 黑白配方 r27：lane0 = 不动（只做 18 次空扫，保持电荷平衡），
   lane2 = 驱到黑（+6），lane3 / lane5 = 驱到白（-12）。 */
static void part_lut_build_bw(void)
{
    const int total = s_part_frames;
    const int dark  = total / 3;          /* 18 -> 6  */
    const int light = total - dark;       /* 18 -> 12 */
    memset(s_part_lut, 0xFF, sizeof(s_part_lut));
    s_part_lut[6] = part_encode(1);
    part_lane(0, 0x00, 0x00, (uint8_t)total, 0, 0);
    part_lane(2, 0x40, 0x00, (uint8_t)dark, (uint8_t)light, 1);
    part_lane(3, 0x00, 0x80, (uint8_t)dark, (uint8_t)light, 1);
    part_lane(5, 0x00, 0x40, (uint8_t)dark, (uint8_t)light, 1);
}

/* 调整驱动帧数（12~48），下次局部刷生效。用来在真机上找「够黑够白又不拖沓」的点。 */
void epd_partial_set_frames(int frames)
{
    if (frames < 12) frames = 12;
    if (frames > 48) frames = 48;
    if (frames == s_part_frames) return;
    s_part_frames = frames;
    s_part_profile = false;               /* 强制重装 LUT */
    ESP_LOGI(TAG, "partial frames -> %d", frames);
}

static int epd_part_profile_install(void)
{
    if (s_part_profile) return 0;

    uint8_t psr[2] = { 0x4B, 0xF9 };        /* 用寄存器 LUT（0x69 是 OTP 默认表） */
    uint8_t pwr[6] = { 0x3F, 0x00, 0x14, 0x00, 0x50, 0x14 };
    uint8_t pll    = 0x07;                  /* 局部刷用固定帧率档 */

    part_lut_build_bw();

    if (epd_cmd(0x00, psr, sizeof(psr)) != ESP_OK) return -1;
    if (epd_cmd(0x01, pwr, sizeof(pwr)) != ESP_OK) return -1;
    if (epd_cmd(0x30, &pll, 1) != ESP_OK) return -1;
    if (epd_cmd(0x20, s_part_lut, sizeof(s_part_lut)) != ESP_OK) return -1;
    s_part_profile = true;
    ESP_LOGI(TAG, "partial BW profile installed (%u B LUT)", (unsigned)sizeof(s_part_lut));
    return 0;
}

/* ROI 窗口。★ 对外只认**屏幕坐标**（用户看到的左上原点、x 向右、y 向下），
   驱动内部负责换算成面板地址，调用方不用关心任何翻转。
 *
 * 换算依据（2026-12-03 两轮真机实测闭合）：
 *   - 整帧用 PSR 0x4B 0x69 时地址=屏幕坐标（正向）；局部刷为了用寄存器 LUT
 *     把 PSR 换成 0x4B 0xF9，控制器把**两个轴都镜像**了：
 *         屏幕 x = 767 - 地址 x      屏幕 y = 551 - 地址 y
 *   - 数据按**地址升序**填窗（首字节 -> (x0,y0)），不做任何行内变换。
 *   实测对照：
 *     y0=y、列镜像      -> 块在左下（第一轮）
 *     y0 镜像、行倒序   -> 块在右上、黑块在块内下方（第二轮）
 *     两轴镜像 + 自然序 -> 块在左上、黑块在块内左上方（本轮）
 *
 * 这是硬件映射常数，不是「驱动多转了一次」；用户级的「上下倒装」(cfg.vrot)
 * 仍由页面把坐标转好再发，固件不知道这个开关。 */
static int epd_set_window_rect(int x, int y, int w, int h)
{
    int x0 = EPD_A1_W - x - w;          /* 768 - x - w：x 镜像 */
    int x1 = x0 + w - 1;
    int y0 = EPD_A1_H - y - h;          /* 552 - y - h：y 镜像 */
    int y1 = y0 + h - 1;
    uint8_t d[9] = {
        (uint8_t)(x0 >> 8), (uint8_t)(x0 & 0xFF),
        (uint8_t)(x1 >> 8), (uint8_t)(x1 & 0xFF),
        (uint8_t)(y0 >> 8), (uint8_t)(y0 & 0xFF),
        (uint8_t)(y1 >> 8), (uint8_t)(y1 & 0xFF),
        0x01,
    };
    return epd_cmd(0x83, d, sizeof(d)) == ESP_OK ? 0 : -1;
}

/* 一块 ROI 的动作位：h 行 × (w/4) 字节，按**逻辑坐标**（左上原点、行自上而下）。
   内部负责行内镜像成面板顺序；垂直方向不需要翻转（面板栅极号 = 逻辑 y）。 */
int epd_partial_bw(int x, int y, int w, int h, const uint8_t *actions)
{
    if (!s_prof->linear) return -1;                    /* 目前只有 A1 验证过 */
    if (!actions || w <= 0 || h <= 0) return -1;
    if (x < 0 || y < 0 || (x & 3) || (w & 3)) return -1;
    if (x + w > EPD_A1_W || y + h > EPD_A1_H) return -1;

    if (epd_part_profile_install() != 0) return -1;

    const int rb = w / 4;
    for (int pass = 0; pass < 2; pass++) {
        if (epd_set_window_rect(x, y, w, h) != 0) return -1;
        if (epd_cmd(0x10, NULL, 0) != ESP_OK) return -1;

        gpio_set_level(s_pin_dc, 1);
        gpio_set_level(s_pin_cs, 0);
        esp_err_t err = ESP_OK;
        /* 数据按地址升序原样发：首行 -> 窗口第一行（屏幕最上一行），列也不镜像。
           窗口已在 epd_set_window_rect 里镜像过，这里再翻一次就翻回去了。 */
        for (int j = 0; j < h && err == ESP_OK; j++) {
            err = spi_tx(actions + (size_t)j * rb, rb);
        }
        gpio_set_level(s_pin_cs, 1);
        if (err != ESP_OK) return -1;

        /* 刷新前把窗口再设一次：0x10 之后窗口可能已被改宽，绝不能让 DRF 扫全屏。 */
        if (epd_set_window_rect(x, y, w, h) != 0) return -1;
        uint8_t z = 0x00;
        if (epd_cmd(0x12, &z, 1) != ESP_OK) return -1;
        if (epd_wait_drive(1500, 10000) != 0) return -1;
    }
    return 0;
}

/* 驱动层自检：在屏幕坐标 (24,24) 画 240x120 的**白底 + 左上角 40x40 黑块**。
   正常结果就是「黑块在 ROI 左上角」；落在其它角说明坐标换算还有问题：
     右上 = x 反；左下 = y 反；右下 = 差 180°（多半是用户开了「上下倒装」）。
   invert=1 时黑白互换，用来确认「驱黑 / 驱白」两条 lane 都在工作。 */
int epd_partial_selftest(int invert)
{
    enum { PT_X = 24, PT_Y = 24, PT_W = 240, PT_H = 120, MK = 40 };
    static uint8_t acts[PT_H * (PT_W / 4)];

    for (int j = 0; j < PT_H; j++) {
        for (int i = 0; i < PT_W / 4; i++) {
            uint8_t b = 0;
            for (int k = 0; k < 4; k++) {
                int px = i * 4 + k;
                int marker = (px < MK && j < MK);      /* 左上角方块 */
                int black = invert ? !marker : marker;
                uint8_t act = black ? 1u : 2u;         /* 1=驱黑 2=驱白 */
                b |= (uint8_t)(act << (6 - 2 * k));
            }
            acts[j * (PT_W / 4) + i] = b;
        }
    }

    if (epd_panel_init() != 0) return -1;    /* 唤醒 + 上电（默认 PSR/OTP LUT） */
    epd_power_off();                         /* 装 LUT 前先断电，与参考顺序一致 */

    int r = epd_part_profile_install();
    if (r == 0) {
        uint8_t z = 0x00;
        if (epd_cmd(0x04, &z, 0) != ESP_OK || epd_wait_busy(BUSY_TIMEOUT_REFRESH_MS) != 0) {
            r = -1;
        }
    }
    if (r == 0) r = epd_partial_bw(PT_X, PT_Y, PT_W, PT_H, acts);

    epd_power_off();
    epd_panel_deep_sleep();
    return r;
}

/* ---- public API ---- */

int epd_init(void)
{
    const pin_cfg_t *p = settings_pins();
    s_pin_sck  = p->v[PIN_IDX_SCK];
    s_pin_mosi = p->v[PIN_IDX_MOSI];
    s_pin_cs   = p->v[PIN_IDX_CS];
    s_pin_dc   = p->v[PIN_IDX_DC];
    s_pin_rst  = p->v[PIN_IDX_RST];
    s_pin_busy = p->v[PIN_IDX_BUSY];

    gpio_config_t out = {
        .pin_bit_mask = (1ULL << s_pin_cs) | (1ULL << s_pin_dc) |
                        (1ULL << s_pin_rst),
        .mode = GPIO_MODE_OUTPUT,
        .pull_up_en = GPIO_PULLUP_DISABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_DISABLE,
    };
    ESP_ERROR_CHECK(gpio_config(&out));
    gpio_set_level(s_pin_rst, 1);
    gpio_set_level(s_pin_cs, 1);
    gpio_set_level(s_pin_dc, 0);

    gpio_config_t in = {
        .pin_bit_mask = (1ULL << s_pin_busy),
        .mode = GPIO_MODE_INPUT,
        .pull_up_en = GPIO_PULLUP_DISABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_DISABLE,
    };
    ESP_ERROR_CHECK(gpio_config(&in));

    spi_bus_config_t bus = {
        .mosi_io_num = s_pin_mosi,
        .miso_io_num = -1,
        .sclk_io_num = s_pin_sck,
        .quadwp_io_num = -1,
        .quadhd_io_num = -1,
        .max_transfer_sz = 4096,
    };
    esp_err_t err = spi_bus_initialize(SPI2_HOST, &bus, SPI_DMA_CH_AUTO);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "spi_bus_initialize: %s", esp_err_to_name(err));
        return -1;
    }

    spi_device_interface_config_t dev = {
        .clock_speed_hz = SPI_HZ,
        .mode = 0,
        .spics_io_num = -1,          /* CS 手动驱动 */
        .queue_size = 1,
    };
    err = spi_bus_add_device(SPI2_HOST, &dev, &s_spi);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "spi_bus_add_device: %s", esp_err_to_name(err));
        return -1;
    }

    ESP_LOGI(TAG, "EPD ready: SPI2 %d Hz, SCK=%d MOSI=%d CS=%d DC=%d RST=%d BUSY=%d",
             SPI_HZ, s_pin_sck, s_pin_mosi, s_pin_cs,
             s_pin_dc, s_pin_rst, s_pin_busy);
    return 0;
}

/*
 * 一次显示周期：面板初始化 -> 整 RAM 写入 -> 0x12 -> 断电。
 * 无部分刷新路径。本屏两半隔行，逻辑行区间会散到零散的面板行上，
 * 控制器最终还是整块玻璃刷新；每次整 RAM 写入也保证玻璃内容正好等于所持帧。
 */
static int epd_cycle(const uint8_t *frame)
{
    for (int attempt = 0; attempt < 3; attempt++) {
        int64_t t0;
        ESP_LOGI(TAG, "display attempt %d/3 (BUSY=%d)", attempt + 1,
                 gpio_get_level(s_pin_busy));
        if (epd_panel_init() != 0) continue;

        t0 = now_ms();
        if (epd_write_frame_2bpp(frame) != 0) continue;
        ESP_LOGI(TAG, "frame written in %lld ms", (long long)(now_ms() - t0));

        epd_set_window(s_out_w, 0, s_out_h - 1);

        t0 = now_ms();
        if (epd_refresh() != 0) continue;
        ESP_LOGI(TAG, "refresh cycle %lld ms", (long long)(now_ms() - t0));

        epd_power_off();
        return 0;
    }
    ESP_LOGE(TAG, "display failed after 3 attempts");
    return -1;
}

int epd_display_2bpp_wh(const uint8_t *frame, uint16_t w, uint16_t h)
{
    prepare_geom(w, h);
    ESP_LOGI(TAG, "display %ux%u -> panel %dx%d",
             (unsigned)w, (unsigned)h, s_out_w, s_out_h);
    return epd_cycle(frame);
}


/*
 * 帧几何校验：A0 / A1 都只认各自的 768x552 画像尺寸。
 * （R1.2.2 起 A1 的 800x600 对照档与接收路径已删除。）
 */
bool epd_frame_geom_ok(uint16_t w, uint16_t h, uint32_t len)
{
    return (w == s_prof->w && h == s_prof->h && len == s_prof->buf_len);
}

int epd_clear_cycles(int cycles)
{
    static uint8_t row[MAX_ROW_BYTES];
    const int H = s_prof->h, row_bytes = s_prof->w / 4;
    if (cycles < 1) cycles = 1;
    if (cycles > 4) cycles = 4;

    /* 清理没有帧几何可参考：A1 按面板侧几何（768x600，覆盖全部栅极）清整屏，
       其余画像按自身尺寸。 */
    prepare_geom(s_prof->w, s_prof->h);

    for (int c = 0; c < cycles; c++) {
        /* 黑/白交替，两种色素极端都得到锻炼 */
        uint8_t col = (c % 2 == 0) ? 0x00 : 0x01;      /* 0=黑 1=白 */
        uint8_t packed = (uint8_t)((col << 6) | (col << 4) | (col << 2) | col);
        for (int i = 0; i < MAX_ROW_BYTES; i++) row[i] = packed;

        ESP_LOGI(TAG, "ghost clear %d/%d with colour %d", c + 1, cycles, col);
        if (epd_panel_init() != 0) return -1;

        if (s_prof->linear) {
            int h_active = s_out_h;
            int w = s_out_w;
            int tx_bytes = w / 4;
            epd_set_window(w, 0, h_active - 1);
            epd_cmd(0x10, NULL, 0);
            gpio_set_level(s_pin_dc, 1);
            gpio_set_level(s_pin_cs, 0);
            for (int j = 0; j < h_active; j++) spi_tx(row, tx_bytes);
            gpio_set_level(s_pin_cs, 1);
        } else {
            uint8_t z = 0x00;
            for (int j = 0; j < H; j++) {
                int ys = (j < H / 2) ? (j * 2) : (2 * (H - j) + s_lower_y_base);
                if (ys < 0) ys = 0;
                if (ys > H - 1) ys = H - 1;
                epd_set_window(s_prof->w, ys, ys);
                epd_cmd(0x10, &z, 0);
                gpio_set_level(s_pin_dc, 1);
                gpio_set_level(s_pin_cs, 0);
                spi_tx(row, row_bytes);
                gpio_set_level(s_pin_cs, 1);
            }
            epd_set_window(s_prof->w, 0, H - 1);
        }
        if (epd_refresh() != 0) return -1;
        epd_power_off();
    }
    return 0;
}

