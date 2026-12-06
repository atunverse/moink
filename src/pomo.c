#include "pomo.h"

#include <string.h>
#include <stdio.h>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_timer.h"
#include "esp_log.h"
#include "esp_attr.h"
#include "esp_heap_caps.h"
#include "esp_system.h"

#include "canvas.h"
#include "epd_drv.h"
#include "frame.h"
#include "power.h"

static const char *TAG = "pomo";

#define POMO_W        768
#define POMO_SCR_H    552

/* 局刷热区：数字所在范围（含少量余量）。坐标是逻辑坐标，左上原点。 */
#define PZ_X          120
#define PZ_Y          170
#define PZ_W          528
#define PZ_H          200
#define PZ_STRIDE     (PZ_W / 8)

typedef enum {
    POMO_IDLE = 0,
    POMO_FOCUS,
} pomo_state_t;

static struct {
    pomo_state_t st;
    int total_sec;
    int left_sec;
    int done;
    int err;
    esp_timer_handle_t tmr;
} s_p;

static TaskHandle_t s_task;

/* 掉电/重启后仍保留：崩溃时用它定位停在哪一步。
   1 启动 2 整帧完成 3 局刷初始化完成 4 进入循环 5 单次局刷 6 正常结束 */
RTC_NOINIT_ATTR static int s_stage;

static uint8_t s_canvas_buf[POMO_W / 8 * POMO_SCR_H];      /* 52,992 B */
static uint8_t s_zone_prev[PZ_STRIDE * PZ_H];              /* 13,200 B */
static uint8_t s_zone_cur[PZ_STRIDE * PZ_H];
static cv_t    s_cv;

/* ---------------- 绘制 ---------------- */

/* 把 mm:ss 画进局刷区（白底黑字） */
static void draw_zone(uint8_t *zbuf)
{
    cv_t z;
    cv_init(&z, zbuf, PZ_W, PZ_H);
    cv_clear(&z, 0);

    int left = s_p.left_sec < 0 ? 0 : s_p.left_sec;
    char s[16];
    snprintf(s, sizeof(s), "%02d:%02d", left / 60, left % 60);

    /* 数字字模：每位 110 宽，冒号 44 → 4 位 + 冒号 = 484 */
    int w = 110 * 4 + 44;
    int x = (PZ_W - w) / 2;
    cv_num_str(&z, s, x, (PZ_H - 168) / 2, 168);
}

/* 把局刷区贴到全屏画布上（保证两条路径像素完全一致） */
static void stamp_zone(cv_t *c)
{
    cv_t z;
    cv_init(&z, s_zone_cur, PZ_W, PZ_H);
    for (int y = 0; y < PZ_H; y++)
        for (int x = 0; x < PZ_W; x++)
            cv_px(c, PZ_X + x, PZ_Y + y, cv_get(&z, x, y));
}

/* 全屏界面 */
static void draw_full(void)
{
    cv_t *c = &s_cv;
    cv_clear(c, 0);

    /* 顶部 */
    cv_text(c, "POMODORO", 32, 26, 20);
    char right[24];
    snprintf(right, sizeof(right), "%d", s_p.done);
    cv_text(c, "已完成", POMO_W - 32 - 96, 26, 20);
    cv_text(c, right, POMO_W - 32 - 32, 26, 20);

    cv_fill(c, 32, 62, POMO_W - 64, 2, 1);

    if (s_p.st == POMO_FOCUS) {
        cv_text(c, "正在专注", 32, 84, 32);
        cv_text(c, "写安全周报", 32, 124, 32);

        draw_zone(s_zone_cur);
        stamp_zone(c);

        /* 进度条 */
        int y0 = 372;
        cv_box(c, 32, y0, POMO_W - 64, 22, 2);
        int pct = s_p.total_sec > 0
                  ? (s_p.total_sec - s_p.left_sec) * 100 / s_p.total_sec : 0;
        int fw = (POMO_W - 64 - 8) * pct / 100;
        if (fw > 0) cv_fill(c, 36, y0 + 4, fw, 14, 1);

        /* 状态 */
        cv_box(c, 32, 414, 168, 46, 3);
        cv_text(c, "专注中", 56, 422, 32);

        /* 番茄计数 */
        for (int i = 0; i < 6; i++) {
            int bx = 32 + i * 42;
            if (i < s_p.done) cv_fill(c, bx, 492, 30, 30, 1);
            else              cv_box(c, bx, 492, 30, 30, 2);
        }
    } else {
        cv_text(c, "番茄钟", 32, 84, 32);
        cv_text(c, "等待开始 · 25 分钟", 32, 124, 32);

        int keep = s_p.left_sec;
        s_p.left_sec = 25 * 60;
        draw_zone(s_zone_cur);
        s_p.left_sec = keep;
        stamp_zone(c);

        cv_box(c, 32, 414, 168, 46, 3);
        cv_text(c, "待机", 56, 422, 32);
        for (int i = 0; i < 6; i++)
            cv_box(c, 32 + i * 42, 492, 30, 30, 2);
    }

    memcpy(s_zone_prev, s_zone_cur, sizeof(s_zone_prev));
}

/* 全屏整帧：1bpp → 2bpp 流式写 scratch → 显示（约 30 s） */
static int show_full(void)
{
    const uint32_t payload = (uint32_t)(POMO_W / 4 * POMO_SCR_H);
    if (frame_blob_begin(FRAME_HDR_LEN + payload) != 0) return -1;

    uint8_t hdr[FRAME_HDR_LEN];
    memset(hdr, 0, sizeof(hdr));
    hdr[0] = FRAME_MAGIC0;
    hdr[1] = FRAME_MAGIC1;
    hdr[2] = FRAME_FMT_VERSION;
    hdr[3] = 1;
    hdr[4] = (uint8_t)(POMO_W >> 8); hdr[5] = (uint8_t)POMO_W;
    hdr[6] = (uint8_t)(POMO_SCR_H >> 8); hdr[7] = (uint8_t)POMO_SCR_H;
    hdr[8]  = (uint8_t)(payload >> 24); hdr[9]  = (uint8_t)(payload >> 16);
    hdr[10] = (uint8_t)(payload >> 8);  hdr[11] = (uint8_t)payload;
    if (frame_blob_append(hdr, FRAME_HDR_LEN) != 0) { frame_blob_abort(); return -1; }

    uint8_t row[POMO_W / 4];
    for (int r = 0; r < POMO_SCR_H; r++) {
        int y = POMO_SCR_H - 1 - r;        /* 缓冲自下而上 */
        memset(row, 0, sizeof(row));
        for (int x = 0; x < POMO_W; x++) {
            /* ★ 与页面 packIdx 完全一致：行倒序 + 行内 180°（左右镜像）。
               驱动发屏时还会再做一次镜像，两者相抵屏幕才是正向；
               少了这一步，画面会整体翻转 180°。 */
            int sx = POMO_W - 1 - x;
            int v = cv_get(&s_cv, sx, y) ? 0x00 : 0x01;   /* 0=黑 1=白 */
            row[x >> 2] |= (uint8_t)(v << (6 - 2 * (x & 3)));
        }
        if (frame_blob_append(row, sizeof(row)) != 0) { frame_blob_abort(); return -1; }
    }
    /* 保持面板 POF 不深睡：紧接着要进入连续局刷（与参考项目一致） */
    return frame_blob_commit_display_pw(POMO_W, POMO_SCR_H, true);
}

/* 局刷回调：只对热区内变化像素给动作位（1=驱黑 2=驱白），其余 00 不动 */
static void pomo_row(int y, uint8_t *row, void *ctx)
{
    (void)ctx;
    /* 回调给的是 payload 行号（与页面打包进帧一致）：0 = payload 第一行
       = 逻辑最下面一行。热区按逻辑坐标定义，这里换算过去。 */
    int ly = POMO_SCR_H - 1 - y;
    int zy = ly - PZ_Y;
    if (zy < 0 || zy >= PZ_H) return;

    for (int i = 0; i < PZ_W; i++) {
        int old = (s_zone_prev[zy * PZ_STRIDE + (i >> 3)] >> (7 - (i & 7))) & 1;
        int neu = (s_zone_cur[zy * PZ_STRIDE + (i >> 3)] >> (7 - (i & 7))) & 1;
        if (old == neu) continue;
        int lx = PZ_X + i;
        int px = POMO_W - 1 - lx;          /* payload x = 镜像后的列 */
        row[px >> 2] |= (uint8_t)((neu ? 1 : 2) << (6 - 2 * (px & 3)));
    }
}

/* 只把变化推到屏上（面板已在 begin 里上电，这里不再复位） */
static int flush_zone(void)
{
    int r = epd_partial_apply(pomo_row, NULL);
    if (r == 0) memcpy(s_zone_prev, s_zone_cur, sizeof(s_zone_prev));
    return r;
}

/* ---------------- 任务 ---------------- */

/* esp_timer 回调只发通知，绝不在这里刷屏：
   刷屏耗时超过看门狗时间，会连带 esp_timer 任务一起被判死重启。 */
static void pomo_tick(void *arg)
{
    (void)arg;
    if (s_task) xTaskNotifyGive(s_task);
}

static void pomo_task(void *arg)
{
    int minutes = (int)(intptr_t)arg;
    bool ok = true;

    s_stage = 1;
    s_p.st = POMO_FOCUS;
    s_p.total_sec = minutes * 60;
    s_p.left_sec = s_p.total_sec;

    power_busy_begin();
    draw_full();
    s_stage = 2;
    if (show_full() != 0) {
        ESP_LOGE(TAG, "full refresh failed");
        s_p.err = -1;
        ok = false;
    }
    s_stage = 3;
    if (ok) {
        int br = epd_partial_begin();
        if (br != 0) {
            ESP_LOGE(TAG, "partial begin retry, first=%d", br);
            vTaskDelay(pdMS_TO_TICKS(300));
            br = epd_partial_begin();
        }
        if (br != 0) {
            ESP_LOGE(TAG, "partial begin failed: %d", br);
            s_p.err = -2;
            ok = false;
        }
    }
    power_busy_end();

    if (!ok) {
        s_p.st = POMO_IDLE;
        s_p.left_sec = -1;
        s_task = NULL;
        vTaskDelete(NULL);
        return;
    }

    s_stage = 4;
    ESP_LOGI(TAG, "focus running: %d min", minutes);
    if (s_p.tmr) esp_timer_start_periodic(s_p.tmr, 1000000ULL);

    while (s_p.st == POMO_FOCUS) {
        if (ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(5000)) == 0) continue;
        if (s_p.st != POMO_FOCUS) break;      /* stop() 唤醒后立即退出，不白刷一帧 */

        if (s_p.left_sec > 0) s_p.left_sec--;

        s_stage = 5;
        power_busy_begin();
        draw_zone(s_zone_cur);
        int r = flush_zone();
        power_busy_end();
        if (r != 0) { ESP_LOGE(TAG, "partial flush failed: %d", r); s_p.err = -3; }

        if (s_p.left_sec == 0) break;
    }

    if (s_p.tmr) esp_timer_stop(s_p.tmr);
    epd_partial_end();

    if (s_p.left_sec == 0) s_p.done++;
    s_p.st = POMO_IDLE;
    s_p.left_sec = -1;
    s_task = NULL;
    s_stage = 6;
    ESP_LOGI(TAG, "focus ended, done=%d", s_p.done);
    vTaskDelete(NULL);
}

void pomo_init(void)
{
    cv_init(&s_cv, s_canvas_buf, POMO_W, POMO_SCR_H);

    const esp_timer_create_args_t ta = {
        .callback = &pomo_tick,
        .arg = NULL,
        .dispatch_method = ESP_TIMER_TASK,
        .name = "pomo_tick",
    };
    if (esp_timer_create(&ta, &s_p.tmr) != ESP_OK) s_p.tmr = NULL;

    s_p.st = POMO_IDLE;
    s_p.left_sec = -1;
    ESP_LOGI(TAG, "ready");
}

int pomo_start(int minutes)
{
    if (minutes < 1) minutes = 1;
    if (minutes > 99) minutes = 99;
    if (s_p.st == POMO_FOCUS) return -1;      /* 已在运行 */

    s_p.err = 0;
    s_p.st = POMO_FOCUS;                       /* 先占位，防重复 start */
    /* 栈 6 KB 足够：pomo_task 里最大的栈对象是 show_full() 的 192 B 行缓冲。
       之前调到 16384 B 后，堆只剩 ~33 KB，xTaskCreate 直接失败 ——
       表现就是「点开始没反应」（/api/pomo 回 409、屏完全不动）。 */
    if (xTaskCreate(pomo_task, "pomo", 6144,
                    (void *)(intptr_t)minutes, 5, &s_task) != pdPASS) {
        ESP_LOGE(TAG, "task create failed, free=%u largest=%u",
                 (unsigned)esp_get_free_heap_size(),
                 (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_8BIT));
        s_p.err = -4;
        s_p.st = POMO_IDLE;
        s_task = NULL;
        return -1;
    }
    return 0;
}

void pomo_stop(void)
{
    if (s_p.st != POMO_FOCUS) return;
    s_p.st = POMO_IDLE;
    s_p.left_sec = -1;
    if (s_task) xTaskNotifyGive(s_task);
}

bool pomo_running(void) { return s_p.st == POMO_FOCUS; }
int  pomo_left(void)    { return s_p.left_sec; }
int  pomo_last_err(void) { return s_p.err; }
/* 上电后 RTC_NOINIT 是随机值，越界一律当 0 报，免得上位机看到怪数字 */
int  pomo_stage(void)    { return (s_stage >= 0 && s_stage <= 6) ? s_stage : 0; }
