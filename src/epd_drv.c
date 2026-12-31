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
#define SPI_HZ        4000000
#define BUSY_TIMEOUT_REFRESH_MS 45000
#define BUSY_TIMEOUT_INIT_MS    10000
#define BUSY_TIMEOUT_LONG_MS    180000  /* A1：这块屏很慢 */
/* 行缓冲按最宽的合法帧分配：当前最大帧宽 768 -> 192 字节。 */
#define MAX_ROW_BYTES (EPD_A1_W / 4)  /* 192 */

/* ---------------- R1.5.5：A1 按参考实现用控制器额定画布 ----------------
 *
 * 参考项目 panyihang/3.98Inch-ESP32C3-EPD（JD79665）不做「裁到可见区」的折中，
 * 而是老老实实写满控制器的 800x600x2bit 画布：可见 768x552 图像嵌在
 * (x = EPD_PHYS_X_OFFSET = 32, y = 0)，其余补白 0x55（白）。
 * 这一组常量就是它的 EPD_PHYS_* 在本仓的落点。
 */
#define A1_PHYS_W      800
#define A1_PHYS_H      600
#define A1_VIS_XOFF    32                 /* 可见区在控制器画布上的列偏移 */
#define A1_PAD_BYTES   (A1_VIS_XOFF / 4)  /* 32 px = 8 字节（2bpp） */
#define MAX_PHYS_ROW_BYTES (A1_PHYS_W / 4) /* 200 */
/* 补白落在行首（参考实现 strip_phys_line(): memcpy(out + 8, strip, 192)）。
   若真机出现 32 px 白条 / 整幅平移，把这里改成 0 即补白落到行尾 —— 只改这一行。 */
#define A1_PAD_AT_ROW_START 1

/* 把一行 192 B 可见像素放进控制器 200 B 物理行；pad_fill 决定补白区的「动作/颜色」。 */
static void a1_phys_row(uint8_t *dst, const uint8_t *img192, uint8_t pad_fill)
{
    if (A1_PAD_AT_ROW_START) {
        memset(dst, pad_fill, A1_PAD_BYTES);
        memcpy(dst + A1_PAD_BYTES, img192, MAX_ROW_BYTES);
    } else {
        memcpy(dst, img192, MAX_ROW_BYTES);
        memset(dst + MAX_ROW_BYTES, pad_fill, 1u * A1_PAD_BYTES);
    }
}

const epd_profile_t EPD_PROFILES[EPD_PANEL_COUNT] = {
    [EPD_PANEL_A0] = { EPD_A0_W, EPD_A0_H, EPD_A0_W / 4 * EPD_A0_H, -1, 0 },
    [EPD_PANEL_A1] = { EPD_A1_W, EPD_A1_H, EPD_A1_W / 4 * EPD_A1_H,  0, 1 },
};

static const epd_profile_t *s_prof = &EPD_PROFILES[EPD_PANEL_A0];
static epd_panel_t s_panel = EPD_PANEL_A0;
static int8_t s_lower_y_base = -1;
/* 上下颠倒：true 时整帧/局部刷都改走「直写」分支（面板自带 180° 与之相抵）。 */
static bool s_vrot = false;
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
 * 本帧的面板侧几何（TRES / 整窗 / 刷新区间都用它）。
 * A1（R1.5.5 起按参考实现）：TRES 恒 800x600 —— 控制器额定画布，可见 768x552 图像
 * 由 32 px 补白嵌在 (32, 0)，多出来的 48 条栅极 + 32 列源线落在不可见边框区。
 */
static int s_out_w = EPD_MAX_W;
static int s_out_h = EPD_MAX_H;

static void prepare_geom(uint16_t fw, uint16_t fh)
{
    (void)fw; (void)fh;
    if (s_panel == EPD_PANEL_A1) {
        s_out_w = A1_PHYS_W;
        s_out_h = A1_PHYS_H;
    } else {
        s_out_w = EPD_PROFILES[EPD_PANEL_A0].w;
        s_out_h = EPD_PROFILES[EPD_PANEL_A0].h;
    }
    ESP_LOGD(TAG, "geom: panel %dx%d", s_out_w, s_out_h);
}


const epd_profile_t *epd_profile(void) { return s_prof; }

void epd_set_vrot(bool on)
{
    s_vrot = on;
    ESP_LOGI(TAG, "vertical rotate (180) = %d", (int)on);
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
 * R1.4.2 的「先等下降沿再等释放」保留了判据，但 R1.5.2 把它拆成
 * epd_wait_edge()（≤2 s，等真开始驱动）+ epd_refresh_poll()（长等待交给调用方
 * 轮询，不再占死 CPU）。两个老函数（epd_wait_drive 的阻塞版）已无调用点，删除。
 */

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

/*
 * 任意矩形窗口（R1.5.4，照搬参考实现 epd_set_visible_window() 的镜像换算）。
 *
 * 本驱动的坐标系换算只有一句话：**传送字节 i 对应玻璃列 4i**（行内已做完
 * row_mirror，所以传送顺序与玻璃列同向递增）。控制器 PTL 地址是 RAM 地址，
 * 而 RAM 与玻璃是镜像关系 glass = 767 - ram，于是
 *     玻璃 [x, x+w)  ->  RAM [768-x-w, 767-x]
 * 这正是参考实现 `x0 = PHYS_W - XOFF - x - w` 在本仓常量下的展开形式
 * （参考实现 XOFF=32 是它自己整帧补白的偏移，本仓整帧不补白，故为 0）。
 *
 * 竖直方向与整帧同一条已验证映射，不做任何换算：玻璃行 g 取 payload 行 551-g。
 */
static void epd_set_window_rect(int ram_x0, int ram_x1, int ys, int ye)
{
    if (ram_x0 < 0) ram_x0 = 0;
    if (ram_x1 > EPD_A1_W - 1) ram_x1 = EPD_A1_W - 1;
    uint8_t d[9] = {
        (uint8_t)((ram_x0 >> 8) & 0xFF), (uint8_t)(ram_x0 & 0xFF),
        (uint8_t)((ram_x1 >> 8) & 0xFF), (uint8_t)(ram_x1 & 0xFF),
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
 * A1 整帧 · 控制器额定画布 800x600（R1.5.5，按参考项目 panyihang/3.98Inch-ESP32C3-EPD）：
 *   窗口 (0..799, 0..599) -> 单次 0x10 连发 600 行 x 200 B + 整帧 CS 包络。
 *   每行 = 8 B 补白（0x55 白）+ 192 B 可见像素；可见像素的行序/行内变换与 R1.2.2
 *   真机验收路径**逐字节一致**（面板第 j 行 <- payload 第 (551-j) 行 + 整行 180°），
 *   所以画面不变，只是把控制器的 800x600 RAM 全部写满（原先右侧 32 列、底部 48 行是
 *   上电随机值，从不写）。
 *
 * 行内固定整行镜像：真机对照确认这块屏只有镜像后才正向（与 A0 同向）。
 * 本档不看任何镜像开关：vrot 见 epd_set_vrot()。
 */
static int epd_write_frame_a1_phys(const uint8_t *buf)
{
    static uint8_t img[MAX_ROW_BYTES];          /* 192：可见像素 */
    static uint8_t row[MAX_PHYS_ROW_BYTES];     /* 200：控制器物理行 */
    const int H = EPD_A1_H, RB = EPD_A1_W / 4;  /* 552 / 192 */
    uint8_t z = 0x00;

    epd_cmd(0x04, &z, 0);                       /* 上电（同参考驱动顺序） */
    if (epd_wait_busy(BUSY_TIMEOUT_REFRESH_MS) != 0) return -1;

    epd_set_window(A1_PHYS_W, 0, A1_PHYS_H - 1);/* 窗口 (0..799, 0..599) */
    epd_cmd(0x10, NULL, 0);                     /* 写 RAM */

    gpio_set_level(s_pin_dc, 1);
    gpio_set_level(s_pin_cs, 0);
    esp_err_t err = ESP_OK;
    for (int j = 0; j < H && err == ESP_OK; j++) {
        /* 默认（vrot 关）：缓冲自下而上存储，面板第 j 行取缓冲第 H-1-j 行并整行镜像。
           vrot 开：面板自带的那次 180° 与用户的 180° 相抵 → 直写。 */
        if (s_vrot) memcpy(img, buf + (size_t)j * RB, RB);
        else        row_mirror(img, buf + (size_t)(H - 1 - j) * RB, RB, false);
        a1_phys_row(row, img, 0x55);            /* 补白 = 白 */
        err = spi_tx(row, sizeof(row));
    }
    /* 图像之后的 48 行（552..599）整行补白，凑满 600 行控制器帧 —— 参考实现同样补。 */
    memset(row, 0x55, sizeof(row));
    for (int j = H; j < A1_PHYS_H && err == ESP_OK; j++) {
        err = spi_tx(row, sizeof(row));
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
        /* A1 只有「800x600 控制器画布 + 32 px 补白」一种路径（R1.5.5，按参考实现）。 */
        return epd_write_frame_a1_phys(buf);
    }

    for (int j = 0; j < H; j++) {
        int flippedY = s_vrot ? j : (H - 1 - j);
        const uint8_t *src = buf + (size_t)flippedY * row_bytes;
        int ys = (j < H / 2) ? (j * 2)
                             : (2 * (H - j) + s_lower_y_base);
        if (ys < 0) ys = 0;
        if (ys > H - 1) ys = H - 1;

        epd_set_window(W, ys, ys);
        epd_cmd(0x10, &z, 0);                   /* 写 RAM */

        /* vrot：面板的 180° 与用户的 180° 相抵，行内也不再镜像（直写）。 */
        if (s_vrot) memcpy(row, src, row_bytes);
        else        row_mirror(row, src, row_bytes, false);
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

/* 一次局部刷的驱动帧数（定义在下面的局部快刷段，这里先声明：
   波形时长期望要按它算）。 */
static int s_part_frames;

/* ---------------- R1.5.2：start/poll 两段式刷新 + 波形时长校验 ---------------- */

#define RF_KIND_FULL 0
#define RF_KIND_PART 1

/* 局部快刷每帧约 8.4 ms（参考配方 18 帧 ≈ 151 ms）。 */
#define PART_FRAME_MS 8.4f

static epd_refresh_stats_t s_rf_stats;
static bool     s_rf_active;
static uint8_t  s_rf_kind;
static int64_t  s_rf_t0;
static uint32_t s_rf_timeout_ms;
static uint32_t s_rf_lo, s_rf_hi, s_rf_expect;

/* 期望区间：局部按 LUT 帧数算，整屏按画像给固定区间（A1 实测 14.7 s）。 */
static void rf_expect(uint8_t kind)
{
    if (kind == RF_KIND_PART) {
        uint32_t nominal = (uint32_t)(PART_FRAME_MS * (float)s_part_frames);
        s_rf_lo     = nominal / 2;                 /* 明显偏快 = 波形没真正驱动 */
        s_rf_hi     = nominal * 3 + 200;           /* 明显偏慢 = LUT 没装上，退回 OTP */
        s_rf_expect = nominal;
    } else if (s_prof->linear) {
        s_rf_lo = 8000;  s_rf_hi = 40000;  s_rf_expect = 14700;   /* A1 实测 */
    } else {
        s_rf_lo = 5000;  s_rf_hi = 30000;  s_rf_expect = 15000;   /* A0 */
    }
}

static void rf_record(uint32_t ms)
{
    const bool in_range = (ms >= s_rf_lo && ms <= s_rf_hi);
    s_rf_stats.last_ms        = ms;
    s_rf_stats.last_expect_ms = s_rf_expect;
    s_rf_stats.last_kind      = s_rf_kind;
    s_rf_stats.last_in_range  = in_range ? 1 : 0;
    if (in_range) {
        if (s_rf_stats.ok_count < 0xFFFF) s_rf_stats.ok_count++;
        ESP_LOGI(TAG, "refresh %s %lu ms (expect %lu..%lu) ok",
                 s_rf_kind == RF_KIND_PART ? "partial" : "full",
                 (unsigned long)ms, (unsigned long)s_rf_lo, (unsigned long)s_rf_hi);
    } else {
        if (s_rf_stats.warn_count < 0xFFFF) s_rf_stats.warn_count++;
        /* ★ 这条必须看得见（生产构建只放 ERROR/WARN）：波形异常是「屏看起来不对」
           的根因，用户不用连串口就该在日志里留下证据。 */
        ESP_LOGW(TAG, "refresh %s %lu ms OUT OF WINDOW %lu..%lu (expect ~%lu) — "
                      "waveform truncated / LUT not applied?",
                 s_rf_kind == RF_KIND_PART ? "partial" : "full",
                 (unsigned long)ms, (unsigned long)s_rf_lo, (unsigned long)s_rf_hi,
                 (unsigned long)s_rf_expect);
    }
}

const epd_refresh_stats_t *epd_refresh_stats(void) { return &s_rf_stats; }

/* 只做大屏区间需要的那一小段等待（下降沿 ≤2 s），真正的 15 s 交给 poll。 */
static int epd_wait_edge(uint32_t edge_ms)
{
    int64_t t0 = esp_timer_get_time();
    while (gpio_get_level(s_pin_busy) != 0) {
        int64_t waited_us = esp_timer_get_time() - t0;
        if (waited_us > (int64_t)edge_ms * 1000) {
            /* 极快的局部刷 / BUSY 常高：不当失败，交给 poll 的 busy 判据兜底。 */
            ESP_LOGW(TAG, "no BUSY falling edge within %lu ms (BUSY=%d)",
                     (unsigned long)edge_ms, gpio_get_level(s_pin_busy));
            return 0;
        }
        if (waited_us < 10000) esp_rom_delay_us(50);
        else vTaskDelay(pdMS_TO_TICKS(1));
    }
    return 0;
}

static int epd_refresh_begin_kind(uint8_t kind, uint32_t busy_ms)
{
    if (s_rf_active) return -1;                 /* 上一轮还没收尾，别叠着发 0x12 */

    uint8_t z = 0x00;
    s_rf_kind       = kind;
    s_rf_timeout_ms = busy_ms;
    s_rf_t0         = now_ms();
    rf_expect(kind);

    if (epd_cmd(0x12, &z, 1) != ESP_OK) return -1;
    epd_wait_edge(2000);
    s_rf_active = true;
    return 0;
}

int epd_refresh_begin(void)
{
    /* A1 整屏实测十几秒，给足 180 s；A0 保持 45 s。 */
    return epd_refresh_begin_kind(RF_KIND_FULL,
                                  s_prof->linear ? BUSY_TIMEOUT_LONG_MS
                                                 : BUSY_TIMEOUT_REFRESH_MS);
}

int epd_refresh_poll(void)
{
    if (!s_rf_active) return -1;
    if (gpio_get_level(s_pin_busy) == 0) {          /* 仍在驱动 */
        if (now_ms() - s_rf_t0 > (int64_t)s_rf_timeout_ms) {
            ESP_LOGE(TAG, "refresh BUSY timeout after %lld ms",
                     (long long)(now_ms() - s_rf_t0));
            s_rf_active = false;
            uint8_t z = 0x00;
            (void)epd_cmd(0x02, &z, 1);             /* 尽力断电，别把面板一直挂着 */
            return -1;
        }
        return 0;
    }
    s_rf_active = false;
    rf_record((uint32_t)(now_ms() - s_rf_t0));
    return 1;
}

/* 兼容旧调用点（epd_clear_cycles）：阻塞版，内部自己 poll。 */
static int epd_refresh(void)
{
    if (epd_refresh_begin() != 0) return -1;
    int r;
    while ((r = epd_refresh_poll()) == 0) vTaskDelay(pdMS_TO_TICKS(5));
    return (r == 1) ? 0 : -1;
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
   帧数越多驱动越充分（黑更黑、白更白），代价是时间线性增加。
   ★ 声明提前到了「波形时长校验」之前（R1.5.2），此处只赋初值。 */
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

/*
 * 局部黑白快刷的数据写入（R1.5.5：按参考项目写满 800x600 控制器画布）。
 *
 * 几何口径与整帧 `epd_write_frame_a1_phys()` 完全一致，不再另立一套：
 *   控制器 TRES = 800x600（32 px 补白 + 768x552 可见区），窗口铺满 (0..799, 0..599)
 *   面板第 j 行 <- payload 第 (H-1-j) 行，整行 180°（row_mirror）
 *   每行按 200 B 物理行发出，补白区填 0x00（不动位），不参与波形
 *
 * 之前几轮在驱动里自造「屏幕坐标 → 面板窗口」换算，每轮错一个轴；
 * R1.5.5 起统一采用参考项目 panyihang/3.98Inch-ESP32C3-EPD 的坐标系，
 * 换算只剩一条（整屏镜像 PTL），且窗口坐标不参与行内容计算。
 *
 * 整屏带宽（600 × 200 B = 120 KB @ 8 MHz ≈ 0.13 s）+ LUT 18 帧 × 8.4 ms ≈ 150 ms，
 * 总时长仍 ~150 ms 量级；多出来的只是补白行的 SPI 传输。
 *
 * 回调约定：y 用 **payload 空间**（0 = 图片最上一行，与页面打包进帧的坐标一致），
 * 每像素 2 bit：00 = 不动   01 = 驱到黑   10 = 驱到白。
 */
int epd_partial_apply(epd_partial_row_fn fn, void *ctx)
{
    if (!s_prof->linear) return -1;                 /* 目前只有 A1 验证过 */
    if (!fn) return -1;

    if (epd_part_profile_install() != 0) return -1;

    const int H = EPD_A1_H, RB = EPD_A1_W / 4;      /* 552 / 192 */
    static uint8_t src[MAX_ROW_BYTES];              /* 回调给出的动作位 */
    static uint8_t mir[MAX_ROW_BYTES];              /* 行内 180° 之后 */
    static uint8_t row[MAX_PHYS_ROW_BYTES];         /* 200：控制器物理行 */

    for (int pass = 0; pass < 2; pass++) {
        /* R1.5.5：TRES 已是 800x600，窗口必须跟着铺满 800 列，否则数据与 RAM 错位。
           补白区用 0x00（不动位），不让那 32 列参与波形。 */
        epd_set_window(A1_PHYS_W, 0, H - 1);
        if (epd_cmd(0x10, NULL, 0) != ESP_OK) return -1;

        gpio_set_level(s_pin_dc, 1);
        gpio_set_level(s_pin_cs, 0);
        esp_err_t err = ESP_OK;
        for (int j = 0; j < H && err == ESP_OK; j++) {
            /* 与整帧完全相同的变换（含 vrot）：取 payload 的对应行 + 行内 180°。 */
            memset(src, 0, RB);
            fn(s_vrot ? j : (H - 1 - j), src, ctx);
            if (s_vrot) memcpy(mir, src, RB);
            else        row_mirror(mir, src, RB, false);
            a1_phys_row(row, mir, 0x00);
            err = spi_tx(row, sizeof(row));
        }
        gpio_set_level(s_pin_cs, 1);
        if (err != ESP_OK) return -1;

        /* 刷新前把窗口再设一次：绝不能让 DRF 扫到别的范围。 */
        epd_set_window(A1_PHYS_W, 0, H - 1);
        /* R1.5.2：改用 start/poll，波形时长进统计（局部刷越界 = LUT 没装上）。 */
        if (epd_refresh_begin_kind(RF_KIND_PART, 30000) != 0) return -1;
        int pr;
        while ((pr = epd_refresh_poll()) == 0) vTaskDelay(pdMS_TO_TICKS(1));
        if (pr != 1) return -1;
    }
    return 0;
}

/* ---------------- R1.5.4：PTL 真窗口 ROI 局部刷 ----------------
 *
 * 与 epd_partial_apply() 只差「开不开窗」：动作位、LUT、两遍 pass 完全一致。
 * 开窗后只传送 w/4 字节 × h 行（240x120 -> 7.2 KB，整屏是 106 KB），驱动也只在
 * 窗内发生：窗外像素不参与波形，番茄钟这类「一角数字」的局刷不再把整块玻璃扫一遍。
 * 换算照搬参考实现的镜像 PTL（见 epd_set_window_rect 注释），本仓不再自造轴。
 * 位置正确性只能人眼确认，所以生产默认仍是整屏窗，本函数由 /api/ptest?roi= 触发。
 */
int epd_partial_apply_rect(int x, int y, int w, int h, epd_partial_row_fn fn,
                           void *ctx)
{
    if (!s_prof->linear) return -1;                  /* 只有 A1 有这套波形 */
    if (!fn) return -1;
    if (s_vrot) return -1;                           /* vrot 档轴向相反，未验证 */
    const int W = EPD_A1_W, H = EPD_A1_H, RB = W / 4;
    if (w <= 0 || h <= 0 || (x & 3) || (w & 3)) return -1;
    if (x < 0 || y < 0 || x + w > W || y + h > H) return -1;

    if (epd_part_profile_install() != 0) return -1;

    /* 玻璃 [x, x+w) -> RAM [PHYS_W-x-w, +w-1]。
       推导：TRES=800 时镜像基准是 RAM 宽度（glass = 799 - ram），可见区占 RAM 32..799，
       所以 glass x 对应 ram 799-x，glass x+w-1 对应 ram 800-x-w。
       （参考实现的 ROI 式子 800-32-x-w 是「无补白」口径，和它自己的整帧不自洽，这里按整帧口径写。） */
    const int ram_x0  = A1_PHYS_W - x - w;
    const int ram_x1  = ram_x0 + w - 1;
    const int tx_j0   = H - y - h;                   /* 传送行范围 */
    const int tx_j1   = H - 1 - y;
    /* 物理行里可见像素的起始字节：补白在行首时整体后移 8 字节。 */
    const int slice   = (A1_PAD_AT_ROW_START ? A1_PAD_BYTES : 0) + x / 4;

    static uint8_t src[MAX_ROW_BYTES];
    static uint8_t mir[MAX_ROW_BYTES];
    static uint8_t row[MAX_PHYS_ROW_BYTES];

    for (int pass = 0; pass < 2; pass++) {
        epd_set_window_rect(ram_x0, ram_x1, tx_j0, tx_j1);
        if (epd_cmd(0x10, NULL, 0) != ESP_OK) return -1;

        gpio_set_level(s_pin_dc, 1);
        gpio_set_level(s_pin_cs, 0);
        esp_err_t err = ESP_OK;
        for (int j = tx_j0; j <= tx_j1 && err == ESP_OK; j++) {
            memset(src, 0, RB);
            fn(H - 1 - j, src, ctx);                   /* payload 行号 */
            row_mirror(mir, src, RB, false);
            a1_phys_row(row, mir, 0x00);
            /* 传送字节 i <-> 玻璃列 4i：切片直接按 x/4 取，不涉及第二条换算。 */
            err = spi_tx(row + slice, (size_t)(w / 4));
        }
        gpio_set_level(s_pin_cs, 1);
        if (err != ESP_OK) return -1;

        /* 刷新前把窗再设一次：绝不让 0x12 扫到别的范围。 */
        epd_set_window_rect(ram_x0, ram_x1, tx_j0, tx_j1);
        if (epd_refresh_begin_kind(RF_KIND_PART, 30000) != 0) return -1;
        int pr;
        while ((pr = epd_refresh_poll()) == 0) vTaskDelay(pdMS_TO_TICKS(1));
        if (pr != 1) return -1;
    }
    return 0;
}

/* ---- 自检图案 ---- */
typedef struct {
    int invert;
    int rot;          /* 0..3：图案顺时针预旋转 90°×rot */
} part_test_ctx_t;

/* 默认 3 = 图案侧顺时针预旋转 270°：实测这块屏在 0xF9 波形下把内容绕中心
   顺时针转了 90°（大块 左上->右上、中块 左下->左上、小块 右上->右下，三点全部吻合），
   所以送出去之前先转 270° 抵消。可用 /api/ptest?rot=N 现场改。 */
static int s_test_rot = 3;

void epd_partial_set_rot(int rot)
{
    s_test_rot = rot & 3;
    ESP_LOGI(TAG, "partial selftest rot -> %d", s_test_rot);
}

/*
 * 自检图案：以图片中心为基准、**320x160 的非正方形**白底（正方形分不出「旋转」和
 * 「转置」，所以刻意做成长方形），内含三个大小各不相同的黑块：
 *   左上 48x48（大）、右上 24x24（小）、右下 32x32（中）。
 *
 * rot：先在图案侧顺时针预旋转 rot×90° 再送。旋转 90° 时图案变成 160x320，
 * 若面板侧确实也是 90° 旋转，屏幕上就还原成 320x160 —— 「长宽是否换回来」
 * 正是判断「旋转」还是「转置」的关键证据。
 */
static void part_test_row(int y, uint8_t *row, void *ctx)
{
    enum { HW = 160, HH = 80, BIG = 48, SMALL = 24, MID = 32 };   /* 半宽/半高 */
    part_test_ctx_t *c = (part_test_ctx_t *)ctx;
    const int cx = EPD_A1_W / 2, cy = EPD_A1_H / 2;   /* 384, 276 */

    for (int x = 0; x < EPD_A1_W; x++) {
        int u = x - cx, v = y - cy;
        int su = u, sv = v;
        switch (c->rot & 3) {                        /* 逆变换：输出像素 -> 图案坐标 */
        case 1: su = v;  sv = -u; break;             /* 图案顺时针 90° */
        case 2: su = -u; sv = -v; break;
        case 3: su = -v; sv = u;  break;
        default: break;
        }
        if (su < -HW || su >= HW || sv < -HH || sv >= HH) continue;   /* 0 = 不动 */

        uint8_t act = 2;                                                  /* 白底 */
        if (su < -HW + BIG && sv < -HH + BIG) act = 1;                    /* 左上 · 大 48 */
        else if (su >= HW - SMALL && sv < -HH + SMALL) act = 1;           /* 右上 · 小 24 */
        else if (su >= HW - MID && sv >= HH - MID) act = 1;               /* 右下 · 中 32 */

        if (c->invert) act = (uint8_t)(act == 1 ? 2 : 1);
        row[x / 4] |= (uint8_t)(act << (6 - 2 * (x & 3)));
    }
}

/*
 * 驱动层自检：见 part_test_row 的图案说明。正常结果 = 正中白底里的
 * 大块在左上、小块在右上、中块在左下。
 * invert=1 时黑白互换，用来确认「驱黑 / 驱白」两条 lane 都在工作。
 */
int epd_partial_selftest(int invert)
{
    part_test_ctx_t ctx = { .invert = invert, .rot = s_test_rot };

    if (epd_panel_init() != 0) return -1;    /* 唤醒 + 上电（默认 PSR/OTP LUT） */
    epd_power_off();                         /* 装 LUT 前先断电，与参考顺序一致 */

    int r = epd_part_profile_install();
    if (r == 0) {
        uint8_t z = 0x00;
        if (epd_cmd(0x04, &z, 0) != ESP_OK || epd_wait_busy(BUSY_TIMEOUT_REFRESH_MS) != 0) {
            r = -1;
        }
    }
    if (r == 0) r = epd_partial_apply(part_test_row, &ctx);

    epd_power_off();
    epd_panel_deep_sleep();
    return r;
}

/* ---- R1.5.4：ROI 自检（在给定矩形里铺一块纯黑/纯白） ----
 * 这是唯一能一眼看出「窗口位置对不对」的证据：矩形必须严丝合缝长在 (x,y,w,h)，
 * 不多一列、不少一行。invert=1 时铺白，用来确认驱白 lane 也在窗内工作。
 */
typedef struct {
    int x, y, w, h, invert;
} part_rect_ctx_t;

static void part_rect_row(int y, uint8_t *row, void *ctx)
{
    part_rect_ctx_t *c = (part_rect_ctx_t *)ctx;
    if (y < c->y || y >= c->y + c->h) return;
    const uint8_t act = c->invert ? 2 : 1;             /* 2 = 驱白, 1 = 驱黑 */
    for (int x = c->x; x < c->x + c->w; x++) {
        row[x / 4] |= (uint8_t)(act << (6 - 2 * (x & 3)));
    }
}

int epd_partial_rect_selftest(int x, int y, int w, int h, int invert)
{
    if (s_vrot) {
        ESP_LOGW(TAG, "rect selftest skipped: vrot on (axial mapping unverified)");
        return -1;
    }
    part_rect_ctx_t ctx = { .x = x, .y = y, .w = w, .h = h, .invert = invert };

    if (epd_panel_init() != 0) return -1;
    epd_power_off();                                   /* 装 LUT 前先断电，同参考顺序 */

    int r = epd_part_profile_install();
    if (r == 0) {
        uint8_t z = 0x00;
        if (epd_cmd(0x04, &z, 0) != ESP_OK || epd_wait_busy(BUSY_TIMEOUT_REFRESH_MS) != 0) {
            r = -1;
        }
    }
    if (r == 0) r = epd_partial_apply_rect(x, y, w, h, part_rect_row, &ctx);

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

        /* R1.5.2：整屏刷新也走 start/poll —— 15 s 的死等改成每 5 ms 让一次 CPU，
           刷屏期间心跳/按键/HTTP 照旧跑，波形时长同时进统计。 */
        t0 = now_ms();
        if (epd_refresh_begin() != 0) continue;
        int pr;
        while ((pr = epd_refresh_poll()) == 0) vTaskDelay(pdMS_TO_TICKS(5));
        if (pr != 1) continue;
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

