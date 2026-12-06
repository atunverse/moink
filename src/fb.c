#include "display_driver.h"

#include <string.h>

#include "esp_log.h"
#include "frame.h"

static const char *TAG = "fb";

#define FB_W        DISPLAY_EPD_WIDTH
#define FB_H        DISPLAY_EPD_HEIGHT
#define FB_RB       (FB_W / 4)                      /* 192 B/行 */
#define FB_BYTES    (FB_RB * FB_H)                  /* 105,984 B */
#define STRIP_ROWS  FB_STRIP_ROWS                   /* 69 行 -> 552 = 8 x 69 */
#define STRIP_BYTES (FB_RB * STRIP_ROWS)            /* 13,248 B */

/* R1.4.3-1 条带帧缓冲。
 *
 * 原先整屏 105,984 B 静态分配，加上 WiFi 协议栈后联网空闲堆只剩 18 KB，
 * 网页上传 106 KB 帧与 OTA 都可能失败。改成条带：一次只保留 69 行（13 KB），
 * 整页重绘 8 次、每次只落属于自己的那一段，再按帧契约顺序流式写进 flash。
 * 参考项目 panyihang/3.98Inch-ESP32C3-EPD 的 clip_rows 就是为这种用法准备的，
 * 布局代码一行都不用改。
 *
 * 代价：绘制次数 × 条带数（每条约几毫秒），换来约 92.7 KB 堆；
 * 整帧画两遍（第一遍算 CRC，第二遍落帧），总计约 0.2 s。
 */
static uint8_t s_strip[STRIP_BYTES];
static int32_t s_y0;          /* 当前条带的起始原生行 */
static int32_t s_rows;        /* 当前条带行数（0 = 不在条带模式） */
static uint8_t s_row[FB_RB];  /* 镜像后的一行（落帧 / CRC 共用） */

void epd_fb_fill(uint8_t color)
{
    const uint8_t c = color & 0x03u;
    /* 条带本身就是「当前窗口」，越界的行由 set_pixel 丢掉，所以整条带全填。 */
    memset(s_strip, (uint8_t)((c << 6) | (c << 4) | (c << 2) | c), sizeof(s_strip));
}

void epd_fb_set_pixel(int32_t x, int32_t y, uint8_t color)
{
    if (x < 0 || x >= FB_W) return;
    if (y < s_y0 || y >= s_y0 + s_rows) return;
    uint8_t *p = &s_strip[(size_t)(y - s_y0) * FB_RB + (size_t)(x >> 2)];
    const int shift = 6 - 2 * (x & 3);
    *p = (uint8_t)((*p & ~(uint8_t)(0x03u << shift)) | ((color & 0x03u) << shift));
}

/* 一行 180°：字节倒序 + 字节内 4 个 2bit 组倒序（与页面 packIdx 的行内镜像一致）。 */
static void mirror_row(const uint8_t *src, uint8_t *dst)
{
    for (int b = 0; b < FB_RB; b++) {
        const uint8_t v = src[b];
        dst[FB_RB - 1 - b] = (uint8_t)(((v & 0x03u) << 6) | ((v & 0x0Cu) << 2) |
                                       ((v & 0x30u) >> 2) | ((v & 0xC0u) >> 6));
    }
}

static inline uint16_t crc16_byte(uint16_t crc, uint8_t d)
{
    crc ^= (uint16_t)d << 8;
    for (int b = 0; b < 8; b++)
        crc = (crc & 0x8000u) ? (uint16_t)((crc << 1) ^ 0x1021u)
                              : (uint16_t)(crc << 1);
    return crc;
}

/* 取第 y 原生行（必须落在当前条带里），镜像后写进 s_row。 */
static const uint8_t *packed_row(int32_t y)
{
    mirror_row(&s_strip[(size_t)(y - s_y0) * FB_RB], s_row);
    return s_row;
}

/* 按条带重绘整页并落成一次整帧刷新。
 *
 * 坐标契约（与页面 packFull 完全一致，勿改）：
 *   payload 第 r 行 = 原生第 (H-1-r) 行，且整行左右镜像。
 *   驱动写屏时再做一次同样的镜像，两者相抵，屏幕才是正向。
 *
 * 落帧顺序：payload 行号 r 递增对应原生行自下而上，所以必须从最下面那条开始；
 * 不足一条的余量留在顶端（最后一次画）。
 */
int fb_render_frame(fb_strip_fn fn)
{
    if (!fn) return -1;

    /* ---- 第一遍：只算 CRC（帧头要写在正文前面，正文还没生成） ---- */
    uint16_t crc = 0xFFFF;
    for (int32_t y0 = 0; y0 < FB_H; y0 += STRIP_ROWS) {
        int32_t rows = FB_H - y0;
        if (rows > STRIP_ROWS) rows = STRIP_ROWS;
        s_y0 = y0;
        s_rows = rows;
        fn(y0, rows);
        for (int32_t y = y0; y < y0 + rows; y++) {
            const uint8_t *r = packed_row(y);
            for (int i = 0; i < FB_RB; i++) crc = crc16_byte(crc, r[i]);
        }
    }

    if (frame_blob_begin((size_t)FRAME_HDR_LEN + FB_BYTES) != 0) {
        ESP_LOGE(TAG, "frame buffer busy");
        s_rows = 0;
        return -1;
    }

    uint8_t hdr[FRAME_HDR_LEN];
    memset(hdr, 0, sizeof(hdr));
    hdr[0] = FRAME_MAGIC0;
    hdr[1] = FRAME_MAGIC1;
    hdr[2] = FRAME_FMT_VERSION;
    hdr[3] = 1;
    hdr[4] = (uint8_t)(FB_W >> 8); hdr[5] = (uint8_t)FB_W;
    hdr[6] = (uint8_t)(FB_H >> 8); hdr[7] = (uint8_t)FB_H;
    hdr[8]  = (uint8_t)(FB_BYTES >> 24); hdr[9]  = (uint8_t)(FB_BYTES >> 16);
    hdr[10] = (uint8_t)(FB_BYTES >> 8);  hdr[11] = (uint8_t)FB_BYTES;
    hdr[12] = (uint8_t)(crc >> 8); hdr[13] = (uint8_t)crc;

    if (frame_blob_append(hdr, FRAME_HDR_LEN) != 0) {
        frame_blob_abort();
        s_rows = 0;
        return -1;
    }

    /* ---- 第二遍：自下而上逐条重绘、逐行落帧 ---- */
    int32_t y_end = FB_H;
    while (y_end > 0) {
        int32_t y0 = y_end - STRIP_ROWS;
        if (y0 < 0) y0 = 0;
        s_y0 = y0;
        s_rows = y_end - y0;
        fn(y0, s_rows);
        for (int32_t y = y_end - 1; y >= y0; y--) {
            if (frame_blob_append(packed_row(y), FB_RB) != 0) {
                frame_blob_abort();
                s_rows = 0;
                return -1;
            }
        }
        y_end = y0;
    }

    s_rows = 0;
    return frame_blob_commit_display(FB_W, FB_H);
}
