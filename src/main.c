/*
 * 墨印 · MoInk — 固件主装配（R 系列，重构版）
 *
 * 职责一句话：固件只做「热点 / 可选 STA 联网 / 接收 / 刷图 / 休眠 / 唤醒 / OTA」，
 * 画面全部由页面在浏览器里合成。没有固件端图像处理、没有拉图、没有云端协议。
 *
 * 模块分工：
 *   epd_drv   屏驱动（A0/A1；引脚 R1.2.2 起运行时可配）
 *   settings  持久化：面板 / 翻转 / GPIO 引脚 / 休眠 / 唤醒 / 热点凭据 / 上游 WiFi 列表
 *   netif_ap  SoftAP（默认开放，SSID 默认 MoInk-XXXX）+ 可选 STA（R1.3.5）
 *   captive   DNS 劫持 + OS 探测劫持（连上即弹控制页）
 *   frame     帧接收（16B 头 + CRC16 校验）+ 显示触发
 *   power     电池 ADC / 深睡 / 唤醒源 / 空闲休眠
 *   ota_web   OTA 双槽升级入口（R1.4.0 起只管固件，页面随固件走）
 *
 * 路由：
 *   GET  /                控制页（内嵌 gzip，R1.4.0 起唯一来源）
 *   GET  /api/info        状态（版本 / 接口 / 面板 / 堆 / 电量 / 客户端数 / 联网）
 *   GET/POST /api/settings 读写设置
 *   GET/POST /api/net     上游 WiFi 列表与热点转发状态（R1.3.5）
 *   GET  /api/scan        扫描附近 WiFi（配网用，阻塞 1~2 s）
 *   GET/POST /api/remote  远程图槽状态 / 立即同步 / 探测清单（R1.4.0）
 *   POST /api/frame       传图
 *   POST /api/upload      ★唯一升级入口（只收 .bin 固件）
 *   GET  /api/ptest       局部黑白快刷自检（R1.4.2，调试用）
 *   POST /api/clear       残影清理
 *   POST /api/reboot      重启设备（GPIO 设置改后由页面调用）
 *   POST /api/factory     恢复出厂
 */
#include <string.h>
#include <stdlib.h>
#include <time.h>
#include <stdio.h>
#include <stdlib.h>
#include <inttypes.h>
#include <stdbool.h>

#include "driver/gpio.h"
#include "esp_log.h"
#include "esp_system.h"
#include "esp_heap_caps.h"
#include "esp_timer.h"
#include "esp_wifi.h"
#include "esp_sleep.h"
#include "nvs_flash.h"
#include "esp_http_server.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/queue.h"

#include "version.h"
#include "epd_drv.h"
#include "settings.h"
#include "netdata.h"
#include "screen.h"
#include "netif_ap.h"
#include "captive.h"
#include "frame.h"
#include "power.h"
#include "ota_web.h"
#include "store.h"
#include "net_fetch.h"

#include "index_html.h"     /* 由 tools/make_index_header.py 固化，改页必重跑 */
#include "diag.h"           /* 临时诊断（MOINK_DIAG），定位完置 0 */

static const char *TAG = "main";

#define HOLD_RESET_S    20         /* 长按恢复出厂（R1.3.2：5 s -> 20 s） */
/* 板载蓝灯反馈：GPIO8 低电平亮；只在唤醒键按下沿闪一下。
   唤醒脚由设置运行时给出（默认 GPIO5 / 排线·整合板 GPIO1），此处不写死。 */
#define KEY_LED_GPIO    8
#define KEY_LED_MS      100
#define HTTPD_STACK     8192       /* R1.3.1：轮播 list 组装 base64 需要更大栈 */
#define HTTPD_MAX_URI   32         /* R1.3.1：16 条业务路由 + OTA + captive 兜底约 19 个，
                                       默认 8 会满（ESP_ERR_HTTPD_HANDLERS_FULL → abort 循环） */

/* ---------------- 按键识别参数（R1.3.2） ----------------
   BTN_SAMPLE_MS 采样周期；BTN_DEBOUNCE_N 次一致才认电平变化（60 ms 消抖）。
   BTN_DOUBLE_MS 双击第二击的间隔上限；BTN_WAKE_ARM_MS 唤醒宽限窗口（见 button_task）。 */
#define BTN_SAMPLE_MS     20
#define BTN_DEBOUNCE_N    3
#define BTN_DOUBLE_MS     400
#define BTN_WAKE_ARM_MS   1500     /* 唤醒后补认双击的窗口（R1.3.2：2.5 s -> 1.5 s） */
#define UI_QUEUE_LEN      4

/* ---------------- 本次启动的唤醒来源（R1.3.2） ----------------
   深睡唤醒每次都会重跑 app_main，所以这里记录的就是「本次醒来」的原因；
   设备持续运行期间保持不变。后续按来源分流功能（例如定时唤醒自动轮播、
   按键唤醒才响应双击）统一读 wake_src()，不要再各自调 esp_sleep_*，
   避免多处判断分叉。 */
typedef enum {
    WAKE_SRC_POWER_ON = 0,   /* 上电 / 复位 / OTA 重启：并非从深睡醒来 */
    WAKE_SRC_BUTTON,         /* 按键（GPIO）唤醒 */
    WAKE_SRC_TIMER,          /* RTC 定时自动唤醒 */
    WAKE_SRC_OTHER,          /* 其他唤醒源（预留） */
} wake_src_t;

static wake_src_t s_wake_src  = WAKE_SRC_POWER_ON;
static uint32_t   s_wake_bits = 0;

/* 位图 -> 单一来源。两源同时命中时按键优先：用户在场，按键语义更该生效。 */
static wake_src_t wake_src_from_bits(uint32_t bits)
{
    if (bits & (1u << ESP_SLEEP_WAKEUP_GPIO))  return WAKE_SRC_BUTTON;
    if (bits & (1u << ESP_SLEEP_WAKEUP_TIMER)) return WAKE_SRC_TIMER;
    if (bits == 0)                             return WAKE_SRC_POWER_ON;
    return WAKE_SRC_OTHER;
}

static const char *wake_src_name(wake_src_t s)
{
    switch (s) {
    case WAKE_SRC_BUTTON: return "button";
    case WAKE_SRC_TIMER:  return "timer";
    case WAKE_SRC_OTHER:  return "other";
    default:              return "power_on";
    }
}

/* ---------------- 显示事件队列（R1.3.2） ----------------
   按键等触发源只负责「投事件」，刷屏统一由 display_task 串行执行。
   这样按键采样不会被 2~4 s 的整屏刷新阻塞（长按计时才准），
   后续新增其它刷屏触发源（定时轮播、页面按钮、传感器等）
   也只需 ui_post() 一个事件，不必碰按键逻辑。
   R1.3.5：新增 UI_EV_CAROUSEL_SHOW（页面预览「显示到屏幕」），
   队列元素从纯 enum 改为「事件 + 槽号」结构体。 */
typedef enum {
    UI_EV_CAROUSEL_NEXT = 0,     /* 切到下一张轮播 */
    UI_EV_CAROUSEL_SHOW,         /* 切到指定一张（页面预览窗口「显示到屏幕」） */
} ui_event_t;

typedef struct {
    ui_event_t ev;
    int        slot;             /* 仅 UI_EV_CAROUSEL_SHOW 使用 */
} ui_msg_t;

static QueueHandle_t s_ui_q = NULL;

/* 投递成功返回 true；队列未建或已满返回 false（事件被丢弃）。 */
static bool ui_post_msg(ui_event_t ev, int slot)
{
    if (!s_ui_q) return false;
    ui_msg_t m = { .ev = ev, .slot = slot };
    if (xQueueSend(s_ui_q, &m, 0) != pdTRUE) {
        ESP_LOGW(TAG, "ui queue full, drop event %d", (int)ev);
        return false;
    }
    return true;
}

static void ui_post(ui_event_t ev)
{
    ui_post_msg(ev, -1);
}

/* ---------------- 请求小工具 ---------------- */

static void url_decode(char *s)
{
    char *r = s, *w = s;
    while (*r) {
        if (*r == '+') { *w++ = ' '; r++; }
        else if (*r == '%' && r[1] && r[2]) {
            int hi = 0, lo = 0;
            char h = r[1], l = r[2];
            hi = (h <= '9') ? h - '0' : ((h | 0x20) - 'a' + 10);
            lo = (l <= '9') ? l - '0' : ((l | 0x20) - 'a' + 10);
            *w++ = (char)((hi << 4) | lo);
            r += 3;
        } else { *w++ = *r++; }
    }
    *w = '\0';
}

/* 从 key=value&... 串里取值，命中返回 1，值经 URL 解码写入 out。 */
static int kv_get(const char *qs, const char *key, char *out, size_t outlen)
{
    size_t klen = strlen(key);
    const char *p = qs;
    while (p && *p) {
        const char *amp = strchr(p, '&');
        size_t seg = amp ? (size_t)(amp - p) : strlen(p);
        if (seg > klen && strncmp(p, key, klen) == 0 && p[klen] == '=') {
            size_t vlen = seg - klen - 1;
            if (vlen >= outlen) vlen = outlen - 1;
            memcpy(out, p + klen + 1, vlen);
            out[vlen] = '\0';
            url_decode(out);
            return 1;
        }
        p = amp ? amp + 1 : NULL;
    }
    return 0;
}

/* 读请求体到栈缓冲（限长），成功返回长度。
   R1.0.8：httpd_req_recv 单次可能短读（TCP 分段），必须循环收满；
   超出缓冲的部分读走丢弃，避免残体污染 keep-alive 的下一个请求。 */
static int read_body(httpd_req_t *req, char *buf, size_t n)
{
    size_t len = req->content_len;
    if (len == 0) return 0;
    size_t cap = (len > n - 1) ? n - 1 : len;
    size_t got = 0;
    while (got < len) {
        if (got < cap) {
            int k = httpd_req_recv(req, buf + got, cap - got);
            if (k <= 0) break;
            got += (size_t)k;
        } else {
            char sink[64];                    /* 溢出部分丢弃 */
            int k = httpd_req_recv(req, sink, sizeof(sink));
            if (k <= 0) break;
            got += (size_t)k;
        }
    }
    if (got == 0) return 0;
    size_t kept = (got < cap) ? got : cap;
    buf[kept] = '\0';
    return (int)kept;
}

/* ---------------- 控制页 ---------------- */

/* ---- 临时诊断（2026-11-16）---- */
volatile unsigned g_req_count;
void diag_req(const char *uri)
{
#if MOINK_DIAG
    g_req_count++;
    DIAG_E(TAG, "req %s heap=%u", uri, (unsigned)esp_get_free_heap_size());
#else
    (void)uri;
#endif
}

static esp_err_t page_handler(httpd_req_t *req)
{
    diag_req("GET /");
    power_activity();

    /* R1.4.0：页面只有内嵌这一份（web 分区已从分区表删除）。
       浏览器缓存会让人误判「没生效」——必须禁缓存。 */
    httpd_resp_set_type(req, "text/html; charset=utf-8");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");

    /* 页面以 gzip 内嵌（238 KB -> ~55 KB）。手机浏览器都会发 Accept-Encoding: gzip；
       真遇到不支持的客户端就明说，别发一堆它解不开的二进制。 */
    char enc[64];
    bool gz_ok = false;
    if (httpd_req_get_hdr_value_str(req, "Accept-Encoding", enc, sizeof(enc)) == ESP_OK)
        gz_ok = (strstr(enc, "gzip") != NULL);
    if (!gz_ok) {
        return httpd_resp_sendstr(req,
            "<!doctype html><meta name=viewport content='width=device-width,initial-scale=1'>"
            "<p style='font:16px/1.7 -apple-system,sans-serif;padding:28px'>"
            "此页面需要浏览器支持 gzip 压缩，请用手机自带浏览器或 Chrome / Safari 打开。");
    }
    httpd_resp_set_hdr(req, "Content-Encoding", "gzip");
    DIAG_E(TAG, "page gz %u B (raw %u)", index_html_gz_len, index_html_raw_len);
    return httpd_resp_send(req, (const char *)index_html_gz, index_html_gz_len);
}


/* ---------------- /api/info ---------------- */

/* R1.4.1：清残影后台任务状态（见 clear_handler）。放在这里是为了 info_handler
   能读到 —— 页面据此判断「清理完成」而不是靠猜秒数。 */
static volatile bool s_clearing = false;

static esp_err_t info_handler(httpd_req_t *req)
{
    diag_req("GET /api/info");
    power_activity();
    const moink_settings_t *s = settings_get();
    char buf[800];

    /* ver = 统一版本号 = 当前生效页面版本（热更页优先，否则等于固件编译号）。
       fw  = 固件编译进去的号：仅供排障，以及判断「热更控制页是否落后于固件」
             （ver < fw 时页面给黄色警示），界面只显示 ver。
       api 仍是帧格式契约号，与发布版本号解耦，页面状态栏另起一行显示。
       store_slots / store_count / store_cur：轮播容量与当前状态（R1.3.0）。
       wake_reason / wake_bits：本次启动的唤醒来源（R1.3.2），见 wake_src_t。
       net_on / napt / sta_*：上游 WiFi 与热点转发状态（R1.3.5）。 */
    int caro_count = 0, caro_cur = 0;
    store_meta_get(&caro_count, &caro_cur);
    int n = snprintf(buf, sizeof(buf),
        "{\"ver\":\"%s\",\"fw\":\"%s\",\"api\":%d,"
        "\"panel\":\"%s\",\"gpio_preset\":%u,\"heap\":%lu,\"bat_mv\":%d,"
        "\"sleep_s\":%lu,\"wake_s\":%lu,\"clients\":%d,"
        "\"ssid\":\"%s\",\"uptime\":%lld,\"store_slots\":%d,"
        "\"store_count\":%d,\"store_cur\":%d,"
        "\"wake_reason\":\"%s\",\"wake_bits\":%lu,"
        "\"net_on\":%u,\"napt\":%s,\"sta_connected\":%s,"
        "\"sta_ssid\":\"%s\",\"sta_ip\":\"%s\",\"sta_rssi\":%d,\"usb\":%s,"
        "\"disp\":%s,\"clearing\":%s,\"setup_done\":%u}",
        MOINK_VERSION, MOINK_VERSION, MOINK_API_VERSION,
        epd_panel_name((epd_panel_t)s->panel), (unsigned)s->gpio_preset,
        (unsigned long)esp_get_free_heap_size(), power_battery_mv(),
        (unsigned long)s->sleep_s, (unsigned long)s->wake_s,
        netif_ap_client_count(), netif_ap_ssid(),
        (long long)(esp_timer_get_time() / 1000000), store_slots(),
        caro_count, caro_cur,
        wake_src_name(s_wake_src), (unsigned long)s_wake_bits,
        s->net_on, netif_napt_active() ? "true" : "false",
        netif_sta_connected() ? "true" : "false",
        netif_sta_ssid(), netif_sta_ip(), netif_sta_rssi(),
        power_usb_powered() ? "true" : "false",
        frame_displaying() ? "true" : "false",
        s_clearing ? "true" : "false",
        s->setup_done);
    if (n < 0 || n >= (int)sizeof(buf)) buf[sizeof(buf) - 1] = '\0';

    httpd_resp_set_type(req, "application/json");
    return httpd_resp_send(req, buf, strlen(buf));
}

/* ---------------- /api/settings ---------------- */

static void json_esc(const char *in, char *out, size_t n);   /* 定义在下方 */

static esp_err_t settings_get_handler(httpd_req_t *req)
{
    diag_req("GET /api/settings");
    power_activity();
    const moink_settings_t *s = settings_get();

    /* 放 static：R1.4.0 加了 url / 用户名后最长约 500 B，httpd 任务栈只有 4 KB。 */
    static char buf[1024];
    char url[SETT_URL_MAX * 2], usr[SETT_USER_MAX * 2];
    json_esc(s->remote_url, url, sizeof(url));
    json_esc(s->remote_user, usr, sizeof(usr));

    int off = snprintf(buf, sizeof(buf),
        "{\"panel\":%u,\"vrot\":%u,\"wifi_pwr\":%u,\"gpio_preset\":%u,"
        "\"pins\":[%u,%u,%u,%u,%u,%u,%u,%u],"
        "\"sleep_s\":%lu,\"timeout_action\":%u,\"line_v\":%u,"
        "\"wake_s\":%lu,\"wake_show\":%u,"
        "\"ssid\":\"%s\",\"pass_set\":%s,"
        "\"r_mode\":%u,\"r_url\":\"%s\",\"r_user\":\"%s\","
        "\"r_pass_set\":%s,\"r_slot\":%d,\"r_count\":%d,\"setup_done\":%u}",
        s->panel, s->vrot, s->wifi_pwr, s->gpio_preset,
        s->pins.v[0], s->pins.v[1], s->pins.v[2], s->pins.v[3],
        s->pins.v[4], s->pins.v[5], s->pins.v[6], s->pins.v[7],
        (unsigned long)s->sleep_s, s->timeout_action, s->line_ver,
        (unsigned long)s->wake_s, s->wake_show,
        s->ap_ssid, s->ap_pass[0] ? "true" : "false",
        s->remote_mode, url, usr,
        s->remote_pass[0] ? "true" : "false",
        s->remote_slot == 0xFF ? -1 : (int)s->remote_slot,
        net_fetch_count(), s->setup_done);
    if (off > (int)sizeof(buf) - 1) off = (int)sizeof(buf) - 1;

    httpd_resp_set_type(req, "application/json");
    return httpd_resp_send(req, buf, (size_t)off);
}

/* FB-014②：AP 配置延迟应用 —— 先把 200 应答发回给页面，300ms 后再把新配置
   应用到热点。改名 / 改密码会立刻踢掉手机连接，若「先应用后应答」，页面大概率
   收不到 200，成败只能靠回读猜；应答先行后，保存判定走正常成功路径。
   esp_timer 一次性回调，绝不在 httpd 任务栈里等。 */
static esp_timer_handle_t s_ap_timer;

static void ap_apply_timer_cb(void *arg)
{
    (void)arg;
    netif_ap_apply();
}

static esp_err_t settings_post_handler(httpd_req_t *req)
{
    diag_req("POST /api/settings");
    power_activity();
    char body[512];
    read_body(req, body, sizeof(body));

    char v[SETT_PASS_MAX];
    bool ap_changed = false;
    bool panel_changed = false, vrot_changed = false;

    if (kv_get(body, "panel", v, sizeof(v))) {
        settings_set_panel((uint8_t)atoi(v));
        panel_changed = true;
    }
    /* 上下颠倒（R1.4.2 由页面搬进固件）：整帧 / 局部刷 / 设备端渲染共用同一条分支。 */
    if (kv_get(body, "vrot", v, sizeof(v))) {
        settings_set_vrot((uint8_t)atoi(v));
        vrot_changed = true;
    }
    /* GPIO 设置（R1.2.2）：preset 0/1/2 用固定预设，3 = 自定义（须带 8 个引脚）。
       引脚变更只落盘、不改运行时——SPI 总线与 ADC 通道在启动时按引脚初始化，
       运行中重映射会把屏驱动搞死；由页面引导用户重启生效。 */
    bool gpio_changed = false;
    if (kv_get(body, "gpio_preset", v, sizeof(v))) {
        uint8_t preset = (uint8_t)atoi(v);
        if (preset == GPIO_PRESET_CUSTOM) {
            static const char *PK[PIN_IDX_COUNT] = {
                "p_adc", "p_wake", "p_sck", "p_mosi", "p_cs", "p_dc", "p_rst", "p_busy"
            };
            pin_cfg_t c;
            bool have = true;
            for (int i = 0; i < PIN_IDX_COUNT; i++) {
                char pv[8];
                if (!kv_get(body, PK[i], pv, sizeof(pv))) { have = false; break; }
                c.v[i] = (uint8_t)atoi(pv);
            }
            if (!have)
                return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "custom pins incomplete");
            if (settings_set_gpio(GPIO_PRESET_CUSTOM, &c) != ESP_OK)
                return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "invalid pin map");
        } else if (settings_set_gpio(preset, NULL) != ESP_OK) {
            return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "bad gpio preset");
        }
        gpio_changed = true;
    }
    if (kv_get(body, "wifi_pwr", v, sizeof(v))) {
        settings_set_wifi_pwr((uint8_t)atoi(v));
        netif_ap_apply_tx_power();
    }
    if (kv_get(body, "sleep_s", v, sizeof(v))) {
        settings_set_sleep((uint32_t)atoi(v));
    }
    if (kv_get(body, "timeout_action", v, sizeof(v))) {
        settings_set_timeout_action((uint8_t)atoi(v));
    }
    if (kv_get(body, "wake_s", v, sizeof(v))) {
        settings_set_wake((uint32_t)atoi(v));
        power_schedule_reset();   /* R1.4.3-17：唤醒间隔改了，旧档期作废 */
    }
    if (kv_get(body, "wake_show", v, sizeof(v))) {
        settings_set_wake_show((uint8_t)atoi(v));
        /* R1.4.3-15 互斥（以最后设置为主）：开「唤醒后切图」→ 自动关看板节奏。
           screen_set_auto 只清开关、保留 wake_s 定时链，切图接着用。 */
        if (atoi(v)) screen_set_auto(false);
    }
    if (kv_get(body, "line_v", v, sizeof(v))) {
        settings_set_line_ver((uint8_t)atoi(v));
    }
    /* R1.4.1：首次引导完成标记。引导页最后一步写 1；恢复出厂会整体擦掉。 */
    if (kv_get(body, "setup_done", v, sizeof(v))) {
        settings_set_setup_done((uint8_t)atoi(v));
    }

    /* R1.4.0 远程图槽：模式 / 地址 / 认证。
       r_url 传空串 = 清除；缺省 = 保持。r_pass 空串 = 清除密码。 */
    char rurl[SETT_URL_MAX];
    if (kv_get(body, "r_mode", v, sizeof(v))) {
        if (settings_set_remote_mode((uint8_t)atoi(v)) != ESP_OK)
            return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "bad r_mode");
    }
    if (kv_get(body, "r_url", rurl, sizeof(rurl))) {
        if (settings_set_remote_url(rurl) != ESP_OK)
            return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "url too long");
    }
    {
        char ruser[SETT_USER_MAX], rpass[SETT_RPASS_MAX];
        bool have_user = kv_get(body, "r_user", ruser, sizeof(ruser));
        bool have_rpass = kv_get(body, "r_pass", rpass, sizeof(rpass));
        if (have_user || have_rpass) {
            if (settings_set_remote_auth(have_user ? ruser : NULL,
                                         have_rpass ? rpass : NULL) != ESP_OK)
                return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "auth too long");
        }
    }

    /* 热点凭据（FB-014①）：单字段可改 —— pass 键缺省 = 保持当前密码，
       pass 空串 = 清除密码（热点转开放）；ssid 键缺省 = 保持当前热点名。
       页面据此区分「留空不动」与「勾选清除」。 */
    char ssid[SETT_SSID_MAX], pass[SETT_PASS_MAX];
    bool have_ssid = kv_get(body, "ssid", ssid, sizeof(ssid));
    bool have_pass = kv_get(body, "pass", pass, sizeof(pass));
    if (have_ssid || have_pass) {
        settings_set_ap(have_ssid ? ssid : NULL, have_pass ? pass : NULL);
        ap_changed = true;
    }

    /* 应用到运行时。 */
    if (panel_changed) epd_set_panel((epd_panel_t)settings_get()->panel);
    if (vrot_changed) epd_set_vrot(settings_get()->vrot != 0);

    httpd_resp_set_type(req, "text/plain");
    esp_err_t err = httpd_resp_sendstr(req, gpio_changed ? "OK GPIO" : "OK");

    /* 应答已发出，再延迟应用 AP 配置（FB-014②）。 */
    if (ap_changed) {
        if (!s_ap_timer) {
            const esp_timer_create_args_t targs = {
                .callback = &ap_apply_timer_cb,
                .arg = NULL,
                .dispatch_method = ESP_TIMER_TASK,
                .name = "ap_apply",
            };
            esp_timer_create(&targs, &s_ap_timer);
        } else {
            esp_timer_stop(s_ap_timer);     /* 连续保存：重置 300ms 窗口 */
        }
        esp_timer_start_once(s_ap_timer, 300 * 1000);
    }
    return err;
}

/* ---------------- /api/net（R1.3.5：上游 WiFi 与热点转发） ----------------
 *
 * GET  返回联网状态 + 已保存网络列表（绝不回传密码）
 * POST body 三种形态：
 *   action=add&ssid=..&pass=..   添加/更新一个网络（同名则更新密码并置顶）
 *   action=del&idx=N             删除第 N 个
 *   action=clear                 清空全部
 *   on=1&napt=1                  改开关（无 action 时）
 */

/* 极简 JSON 转义：SSID 可能出现引号/反斜杠；控制字符替换为空格。 */
static void json_esc(const char *in, char *out, size_t n)
{
    size_t o = 0;
    for (const char *p = in; *p && o + 3 < n; p++) {
        unsigned char c = (unsigned char)*p;
        if (c == '"' || c == '\\') { out[o++] = '\\'; out[o++] = (char)c; }
        else if (c < 0x20)         { out[o++] = ' '; }
        else                       { out[o++] = (char)c; }
    }
    out[o] = '\0';
}

static esp_err_t net_get_handler(httpd_req_t *req)
{
    power_activity();
    const moink_settings_t *s = settings_get();

    /* 放 static：8 个网络的 JSON 最长约 1.1 KB，httpd 任务栈只有 4 KB。 */
    static char buf[1280];
    int off = 0;

    off += snprintf(buf + off, sizeof(buf) - (size_t)off,
        "{\"on\":%u,\"napt_on\":%u,\"napt\":%s,\"connected\":%s,"
        "\"ssid\":\"%s\",\"ip\":\"%s\",\"rssi\":%d,\"trying\":%d,"
        "\"reason\":%d,\"count\":%d,\"list\":[",
        s->net_on, netif_napt_active() ? 1 : 0, netif_napt_active() ? "true" : "false",
        netif_sta_connected() ? "true" : "false",
        netif_sta_ssid(), netif_sta_ip(), netif_sta_rssi(),
        netif_sta_trying(), netif_sta_reason(), settings_wifi_count());

    for (int i = 0; i < settings_wifi_count(); i++) {
        const sett_wifi_t *w = settings_wifi_at(i);
        if (!w) break;
        if (off > (int)sizeof(buf) - 120) break;   /* 余量不足就收尾 */

        char esc[SETT_SSID_MAX * 2 + 4];
        json_esc(w->ssid, esc, sizeof(esc));
        off += snprintf(buf + off, sizeof(buf) - (size_t)off,
                        "%s{\"ssid\":\"%s\",\"has_pass\":%s}",
                        i ? "," : "", esc, w->pass[0] ? "true" : "false");
    }
    if (off < (int)sizeof(buf) - 4)
        off += snprintf(buf + off, sizeof(buf) - (size_t)off, "]}");
    if (off > (int)sizeof(buf) - 1) off = (int)sizeof(buf) - 1;

    httpd_resp_set_type(req, "application/json");
    return httpd_resp_send(req, buf, (size_t)off);
}

static esp_err_t net_post_handler(httpd_req_t *req)
{
    power_activity();
    char body[512];
    read_body(req, body, sizeof(body));

    char v[SETT_PASS_MAX];
    char act[16] = "";
    kv_get(body, "action", act, sizeof(act));

    if (strcmp(act, "add") == 0) {
        char ssid[SETT_SSID_MAX], pass[SETT_PASS_MAX];
        if (!kv_get(body, "ssid", ssid, sizeof(ssid)))
            return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "missing ssid");
        if (!kv_get(body, "pass", pass, sizeof(pass))) pass[0] = '\0';
        if (settings_wifi_add(ssid, pass) != ESP_OK)
            return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "bad ssid");
        netif_sta_reconnect();
        return httpd_resp_sendstr(req, "OK ADD");
    }

    if (strcmp(act, "del") == 0) {
        if (!kv_get(body, "idx", v, sizeof(v)))
            return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "missing idx");
        if (settings_wifi_remove(atoi(v)) != ESP_OK)
            return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "bad idx");
        netif_sta_reconnect();
        return httpd_resp_sendstr(req, "OK DEL");
    }

    if (strcmp(act, "clear") == 0) {
        settings_wifi_clear();
        netif_sta_reconnect();
        return httpd_resp_sendstr(req, "OK CLEAR");
    }

    /* 无 action：改开关。napt 变化只重估转发，不打断已建立的连接。 */
    bool changed = false, napt_changed = false, net_changed = false;
    if (kv_get(body, "on", v, sizeof(v))) {
        settings_set_net((uint8_t)atoi(v));
        changed = net_changed = true;
    }
    if (kv_get(body, "napt", v, sizeof(v))) {
        settings_set_napt((uint8_t)atoi(v));
        changed = napt_changed = true;
    }
    if (!changed)
        return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "no action");

    if (napt_changed) netif_napt_refresh();
    if (net_changed)  netif_sta_reconnect();
    return httpd_resp_sendstr(req, "OK");
}

/* ---------------- /api/scan（R1.3.5 配网：扫描附近 AP） ----------------
 *
 * GET 返回 {"n":N,"list":[{"ssid":"..","rssi":-45,"lock":1}, ...]}
 * 一次性阻塞 1~2 s，前端点「扫描」才调，别做成轮询。
 */
static esp_err_t scan_get_handler(httpd_req_t *req)
{
    power_activity();
    wifi_mode_t mode = WIFI_MODE_NULL;
    if (esp_wifi_get_mode(&mode) == ESP_OK &&
        mode != WIFI_MODE_STA && mode != WIFI_MODE_APSTA) {
        /* 纯 AP 模式下扫描会被驱动拒绝，直接给明确错误，别让页面干等。 */
        return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "wifi not in sta mode");
    }

    /* 16 条结果足够（页面也就显示一屏）。结构体放栈上 640 B，JSON 放 static。 */
    netif_scan_t found[16];
    int n = netif_sta_scan(found, 16);
    if (n < 0) {
        return httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "scan failed");
    }

    static char buf[1800];
    int off = snprintf(buf, sizeof(buf), "{\"n\":%d,\"list\":[", n);

    for (int i = 0; i < n; i++) {
        if (off > (int)sizeof(buf) - 96) break;      /* 余量不足就收尾 */
        char esc[SETT_SSID_MAX * 2 + 4];
        json_esc(found[i].ssid, esc, sizeof(esc));
        off += snprintf(buf + off, sizeof(buf) - (size_t)off,
                        "%s{\"ssid\":\"%s\",\"rssi\":%d,\"lock\":%u}",
                        i ? "," : "", esc, (int)found[i].rssi,
                        (unsigned)found[i].lock);
    }
    if (off < (int)sizeof(buf) - 4)
        off += snprintf(buf + off, sizeof(buf) - (size_t)off, "]}");
    if (off > (int)sizeof(buf) - 1) off = (int)sizeof(buf) - 1;

    httpd_resp_set_type(req, "application/json");
    return httpd_resp_send(req, buf, (size_t)off);
}

/* ---------------- /api/remote（R1.4.0 远程图槽） ----------------
 *
 * GET  {"mode":0|1|2,"url":"..","count":N,"slot":N,"busy":bool,"err":N,"online":bool}
 * POST act=sync   立即同步一次（起任务，异步刷屏，不阻塞 httpd）
 *      act=probe  只拉清单，返回 {"count":N,"err":N}；等 STA 最长 15 s
 *
 * 只手动触发，不做轮询：同步会刷整屏（2~45 s），轮询等于把设备钉在刷屏里。
 */
static esp_err_t remote_get_handler(httpd_req_t *req)
{
    power_activity();
    const moink_settings_t *s = settings_get();
    static char buf[512];
    char url[SETT_URL_MAX * 2];
    json_esc(s->remote_url, url, sizeof(url));

    int off = snprintf(buf, sizeof(buf),
        "{\"mode\":%u,\"url\":\"%s\",\"count\":%d,\"slot\":%d,"
        "\"busy\":%s,\"err\":%d,\"online\":%s}",
        s->remote_mode, url, net_fetch_count(),
        s->remote_slot == 0xFF ? -1 : (int)s->remote_slot,
        net_fetch_busy() ? "true" : "false",
        net_fetch_last_err(), netif_sta_connected() ? "true" : "false");
    if (off > (int)sizeof(buf) - 1) off = (int)sizeof(buf) - 1;

    httpd_resp_set_type(req, "application/json");
    return httpd_resp_send(req, buf, (size_t)off);
}

static esp_err_t remote_post_handler(httpd_req_t *req)
{
    power_activity();
    char body[256];
    read_body(req, body, sizeof(body));

    char act[16] = "";
    kv_get(body, "act", act, sizeof(act));

    if (strcmp(act, "sync") == 0) {
        int r = net_fetch_sync_async();
        if (r == NF_ERR_BUSY){
            /* IDF 6.1 的 httpd_err_code_t 没有 409 项（send_err 是 switch 枚举），
               显式设状态行才能守住 CONTRACT 的「同步忙时 409」。 */
            httpd_resp_set_status(req, "409 Conflict");
            httpd_resp_set_type(req, HTTPD_TYPE_TEXT);
            return httpd_resp_send(req, "busy", HTTPD_RESP_USE_STRLEN);
        }
        if (r != 0)
            return httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "no mem");
        return httpd_resp_sendstr(req, "OK SYNC");
    }
    if (strcmp(act, "probe") == 0) {
        /* R1.4.1：未连上游时不再在这里干等 15 s。net_fetch_probe() 内部的
           wait_online() 会阻塞 httpd 单任务，而「探测」是页面上随手就能点的
           按钮 —— 一按整站就哑 15 s，正在传的图也被拖到前端超时。 */
        if (!netif_sta_connected()) {
            static char b0[48];
            int o0 = snprintf(b0, sizeof(b0), "{\"count\":-1,\"err\":%d}", NF_ERR_OFF);
            httpd_resp_set_type(req, "application/json");
            return httpd_resp_send(req, b0, (size_t)o0);
        }
        int n = net_fetch_probe();
        static char b[64];
        int off = snprintf(b, sizeof(b), "{\"count\":%d,\"err\":%d}",
                          n < 0 ? -1 : n, net_fetch_last_err());
        httpd_resp_set_type(req, "application/json");
        return httpd_resp_send(req, b, (size_t)off);
    }
    return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "bad action");
}

/* ---------------- /api/clear / /api/factory ---------------- */

/* R1.4.1：清残影**改为后台执行**。
 * 2~4 轮整屏清屏最长约 60 s，而 IDF 的 httpd 是单任务 select 循环 ——
 * handler 不返回，整个网页（包括上传）就全部无响应，前端只能等到超时再来一次，
 * 看起来就是「一直卡在上传中」。现在立即回 202，清屏在独立任务里持帧锁做。
 * 页面侧因此把文案从「已完成」改成「已开始」。 */
static void clear_task(void *arg)
{
    int cycles = (int)(intptr_t)arg;
    int r = frame_clear_cycles(cycles);   /* 内部持帧锁，防与传图并发互踩 */
    ESP_LOGI(TAG, "ghost clear x%d -> %d", cycles, r);
    s_clearing = false;
    vTaskDelete(NULL);
}

static esp_err_t clear_handler(httpd_req_t *req)
{
    power_activity();
    int cycles = 2;
    char v[16];
    if (kv_get(req->uri, "cycles", v, sizeof(v))) cycles = atoi(v);
    if (cycles < 1) cycles = 1;
    if (cycles > 4) cycles = 4;

    httpd_resp_set_type(req, "text/plain");
    if (s_clearing) {
        httpd_resp_set_status(req, "202 Accepted");
        return httpd_resp_sendstr(req, "BUSY CLEARING");
    }
    s_clearing = true;
    if (xTaskCreate(clear_task, "ghostclr", 4096,
                    (void *)(intptr_t)cycles, 4, NULL) != pdPASS) {
        s_clearing = false;
        return httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "no mem");
    }
    ESP_LOGI(TAG, "ghost clear x%d queued", cycles);
    httpd_resp_set_status(req, "202 Accepted");
    return httpd_resp_sendstr(req, "OK CLEARING");
}

/* ---------------- /api/ptest（R1.4.2 调试：局部快刷自检） ----------------
 *
 * 只在 A1 画像有效：在左上角 (24,24) 画 240x120 黑白块（左黑右白），每次调用反相。
 * 同样走「立即 202 + 后台任务」，不让 1~2 s 的面板初始化堵住 httpd 单任务循环。
 * 这是驱动层验证入口，页面暂不接；确认链路后再做设备端渲染的时钟/日历。
 */
static volatile bool s_ptest;
static int s_ptest_rot;        /* 自检图案预旋转（0..3），只在调试接口里用 */
static int s_ptest_frames = 18;/* 自检驱动帧数 */

static void ptest_task(void *arg)
{
    (void)arg;
    int r = frame_partial_selftest();     /* 内部持帧锁 + power_busy */
    ESP_LOGI(TAG, "partial selftest -> %d", r);
    s_ptest = false;
    vTaskDelete(NULL);
}

static esp_err_t ptest_handler(httpd_req_t *req)
{
    power_activity();
    /* ★ kv_get 只认 "k=v&k=v" 这份查询串，必须先把 '?' 之前的路径切掉。
       之前直接把 req->uri 传进去，前缀 "/api/ptest?" 永远匹配不上，
       于是 ?f= / ?rot= 全部静默失效（四个角度画面一模一样就是这个原因）。 */
    char v[16];
    const char *q = strchr(req->uri, '?');
    if (q) {
        /* ?f=NN 调驱动帧数（12~48）：18 是参考配方，想更黑更白就往上调，代价是线性增加。 */
        if (kv_get(q + 1, "f", v, sizeof(v))) {
            s_ptest_frames = atoi(v);
            frame_partial_set_frames(s_ptest_frames);
        }
        /* ?rot=N（0..3）：自检图案顺时针预旋转 90°×N，用来抵消面板侧的实际旋转。 */
        if (kv_get(q + 1, "rot", v, sizeof(v))) {
            s_ptest_rot = atoi(v) & 3;
            frame_partial_set_rot(s_ptest_rot);
        }
    }
    httpd_resp_set_type(req, "text/plain");
    if (s_ptest) {
        httpd_resp_set_status(req, "202 Accepted");
        return httpd_resp_send(req, "BUSY", HTTPD_RESP_USE_STRLEN);
    }
    s_ptest = true;
    if (xTaskCreate(ptest_task, "ptest", 4096, NULL, 4, NULL) != pdPASS) {
        s_ptest = false;
        return httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "no mem");
    }
    /* 回显参数：能在浏览器里直接确认这次请求到底有没有被接受。 */
    char msg[48];
    snprintf(msg, sizeof(msg), "OK PARTIAL rot=%d f=%d", s_ptest_rot, s_ptest_frames);
    httpd_resp_set_status(req, "202 Accepted");
    return httpd_resp_send(req, msg, HTTPD_RESP_USE_STRLEN);
}

/* ---------------- /api/time · /api/weather · /api/screen（R1.4.3 自动刷新） ---------
 *
 * 契约（细节见 docs/CONTRACT.md）：
 *   GET  /api/time                      → 当前时间与可信标志
 *   POST /api/time   unix=<秒> | hh=&mm= → 页面或 App 手填时间
 *   GET  /api/weather [?city=..&fetch=1] → 天气快照；fetch=1 触发后台拉取
 *   GET  /api/screen                     → 模板 / 自动刷新配置
 *   POST /api/screen tpl=&auto=&min=&city=&apply=1
 *
 * 为什么天气拉取要异步：httpd 是单任务 select 循环，一次 HTTP GET 最长 9 s，
 * 同步做会把整站卡死 9 s（页面轮询也跟着停）。这里统一 202 + 轮询。
 */

static char s_wx_city[32];
static volatile bool s_wx_busy;

/* R1.4.3-21：一个任务两种用法 —— 页面点「取天气」传 0（立刻取，失败就失败）；
   开机传等待毫秒数（等 STA 建链，连上再取，顺手补一次对时）。
   开机不另开任务、不另算栈：这条路径本来就带着 8 KB 栈。 */
static void wx_task(void *arg)
{
    const uint32_t wait_ms = (uint32_t)(uintptr_t)arg;
    for (uint32_t i = 0; i < wait_ms && !netif_sta_connected(); i += 500)
        vTaskDelay(pdMS_TO_TICKS(500));
    if (wait_ms && !netif_sta_connected()) {
        ESP_LOGW(TAG, "boot wx: sta not connected, skip");
        vTaskDelete(NULL);
        return;
    }
    if (wait_ms && !netdata_time_valid()) (void)netdata_sync_time(8000);
    const int r = netdata_weather_fetch(s_wx_city[0] ? s_wx_city : screen_city());
    ESP_LOGI(TAG, "weather fetch -> %d (%s)", r, wait_ms ? "boot" : "page");
    if (!wait_ms) s_wx_busy = false;   /* 只有页面那条路径维护这个标志 */
    vTaskDelete(NULL);
}

static esp_err_t time_handler(httpd_req_t *req)
{
    power_activity();

    if (req->method == HTTP_POST) {
        char body[96] = { 0 };
        read_body(req, body, sizeof(body));
        char v[24];
        if (kv_get(body, "unix", v, sizeof(v))) {
            netdata_set_unix(strtoull(v, NULL, 10));
        } else {
            char hh[8] = { 0 }, mm[8] = { 0 };
            if (kv_get(body, "hh", hh, sizeof(hh)) & kv_get(body, "mm", mm, sizeof(mm))) {
                struct tm tm;
                netdata_get_tm(&tm);
                tm.tm_hour = atoi(hh);
                tm.tm_min = atoi(mm);
                tm.tm_sec = 0;
                netdata_set_unix((uint64_t)mktime(&tm));
            }
        }
    }

    struct tm tm;
    netdata_get_tm(&tm);
    char out[192];
    snprintf(out, sizeof(out),
             "{\"ok\":true,\"valid\":%s,\"unix\":%lld,\"y\":%d,\"mo\":%d,\"d\":%d,"
             "\"h\":%d,\"mi\":%d,\"wd\":%d,\"tz\":\"CST-8\"}",
             netdata_time_valid() ? "true" : "false",
             (long long)time(NULL), tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday,
             tm.tm_hour, tm.tm_min, (tm.tm_wday + 6) % 7);
    httpd_resp_set_type(req, "application/json");
    return httpd_resp_send(req, out, HTTPD_RESP_USE_STRLEN);
}

static esp_err_t weather_handler(httpd_req_t *req)
{
    power_activity();

    char city[32] = { 0 }, f[8] = { 0 };
    const char *q = strchr(req->uri, '?');
    if (q) {
        kv_get(q + 1, "city", city, sizeof(city));
        kv_get(q + 1, "fetch", f, sizeof(f));
    }

    int started = 0;
    if (strcmp(f, "1") == 0 && !s_wx_busy) {
        snprintf(s_wx_city, sizeof(s_wx_city), "%s", city);
        s_wx_busy = true;
        if (xTaskCreate(wx_task, "wx", 8192, NULL, 4, NULL) == pdPASS) {
            started = 1;
        } else {
            s_wx_busy = false;
        }
    }

    const weather_data_t *w = netdata_weather();
    /* 描述里可能带引号，进 JSON 前先过滤成空格 */
    char summary[24];
    snprintf(summary, sizeof(summary), "%s", w->summary);
    for (char *c = summary; *c; c++) if (*c == '"' || *c == '\\') *c = ' ';

    char out[288];
    int wx_err = 0, wx_eno = 0;
    const char *wx_note = "", *wx_src = "";
    netdata_weather_diag(&wx_err, &wx_eno, &wx_note, &wx_src);
    snprintf(out, sizeof(out),
             "{\"ok\":true,\"busy\":%s,\"started\":%d,\"valid\":%s,\"temp\":%d,"
             "\"hum\":%u,\"cond\":%d,\"summary\":\"%s\",\"age\":%lld,"
             "\"src\":\"%s\",\"err\":%d,\"eno\":%d,\"note\":\"%s\"}",
             s_wx_busy ? "true" : "false", started,
             w->valid ? "true" : "false", w->temperature_c10 / 10,
             (unsigned)w->humidity, (int)w->condition, summary,
             w->valid ? (long long)(time(NULL) - (time_t)w->updated_unix) : -1LL,
             wx_src, wx_err, wx_eno, wx_note);
    httpd_resp_set_type(req, "application/json");
    return httpd_resp_send(req, out, HTTPD_RESP_USE_STRLEN);
}

static esp_err_t screen_handler(httpd_req_t *req)
{
    power_activity();

    if (req->method == HTTP_POST) {
        char body[192] = { 0 };
        read_body(req, body, sizeof(body));

        char v[32];
        int tpl = screen_template();
        bool auto_on = screen_auto_enabled();
        int minutes = screen_auto_minutes();
        char city[32];
        snprintf(city, sizeof(city), "%s", screen_city());
        bool changed = false, apply = false;

        if (kv_get(body, "tpl", v, sizeof(v))) { tpl = atoi(v); changed = true; }
        if (kv_get(body, "auto", v, sizeof(v))) { auto_on = atoi(v) != 0; changed = true; }
        if (kv_get(body, "min", v, sizeof(v))) { minutes = atoi(v); changed = true; }
        if (kv_get(body, "city", v, sizeof(v))) { snprintf(city, sizeof(city), "%.31s", v); changed = true; }
        if (kv_get(body, "apply", v, sizeof(v))) { apply = atoi(v) != 0; }

        if (changed) screen_configure(tpl, auto_on, minutes, city);

        if (apply) {
            int r = screen_apply_async(tpl == UI_TPL_NONE ? UI_TPL_CAL_PORT : tpl);
            httpd_resp_set_status(req, r == 0 ? "202 Accepted" : "409 Conflict");
        }
    }

    char out[192];
    snprintf(out, sizeof(out),
             "{\"ok\":true,\"tpl\":%d,\"auto\":%s,\"min\":%d,\"city\":\"%s\","
             "\"busy\":%s,\"time_ok\":%s,\"weather_ok\":%s}",
             screen_template(), screen_auto_enabled() ? "true" : "false",
             screen_auto_minutes(), screen_city(),
             screen_busy() ? "true" : "false",
             netdata_time_valid() ? "true" : "false",
             netdata_weather()->valid ? "true" : "false");
    httpd_resp_set_type(req, "application/json");
    return httpd_resp_send(req, out, HTTPD_RESP_USE_STRLEN);
}

static esp_err_t factory_handler(httpd_req_t *req)
{
    settings_factory_reset();
    httpd_resp_set_type(req, "text/plain");
    httpd_resp_sendstr(req, "OK");
    vTaskDelay(pdMS_TO_TICKS(500));
    power_restart();
    return ESP_OK;
}

/* R1.3.0：清空轮播（只清元数据，不擦 flash，槽位留待下次写入覆盖）。 */
static esp_err_t clear_carousel_handler(httpd_req_t *req)
{
    power_activity();
    store_clear();
    httpd_resp_set_type(req, "text/plain");
    return httpd_resp_sendstr(req, "OK");
}

/* ---------------- R1.3.1 轮播管理：list / delete / full ---------------- */

/* base64 分块编码并逐块发送：源数据按 3 字节/块编码为 4 字符，
   缓冲固定 ~5.5KB，避免为整图开 40KB 堆缓冲（C3 堆余量 8~26KB）。 */
static void b64_send_chunked(httpd_req_t *req, const uint8_t *in, size_t n)
{
    static const char T[] =
        "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    char buf[4096 * 4 / 3 + 8];
    size_t off = 0;
    while (off < n) {
        size_t cnt = n - off;
        if (cnt > 4095) cnt = 4095;    /* 3 的倍数，避免跨块截断三元组 */
        size_t i = 0, o = 0;
        while (i + 3 <= cnt) {
            uint32_t v = ((uint32_t)in[off+i] << 16) | ((uint32_t)in[off+i+1] << 8) |
                         in[off+i+2];
            buf[o++] = T[(v >> 18) & 63]; buf[o++] = T[(v >> 12) & 63];
            buf[o++] = T[(v >> 6) & 63];  buf[o++] = T[v & 63];
            i += 3;
        }
        if (i + 1 == cnt) {
            uint32_t v = (uint32_t)in[off+i] << 16;
            buf[o++] = T[(v >> 18) & 63]; buf[o++] = T[(v >> 12) & 63];
            buf[o++] = '='; buf[o++] = '=';
        } else if (i + 2 == cnt) {
            uint32_t v = ((uint32_t)in[off+i] << 16) | ((uint32_t)in[off+i+1] << 8);
            buf[o++] = T[(v >> 18) & 63]; buf[o++] = T[(v >> 12) & 63];
            buf[o++] = T[(v >> 6) & 63];  buf[o++] = '=';
        }
        httpd_resp_send_chunk(req, buf, o);
        off += cnt;
    }
}

static esp_err_t carousel_list_handler(httpd_req_t *req)
{
    diag_req("GET /api/carousel/list");
    power_activity();
    int count = 0, cur = 0;
    store_meta_get(&count, &cur);

    char head[96];
    snprintf(head, sizeof(head), "{\"slots\":%d,\"count\":%d,\"cur\":%d,\"items\":[",
             store_slots(), count, cur);
    httpd_resp_set_type(req, "application/json");
    httpd_resp_send_chunk(req, head, strlen(head));

    char item[160];
    for (int i = 0; i < count; i++) {
        int fmt = 1, tw = 0, th = 0;
        uint32_t tlen = 0;
        const uint8_t *payload = NULL;
        uint8_t *dyn = NULL;

        /* 路径 A：预存缩略（R1.3.2/3）。直接读缩略头拿 fmt/tlen，
           按实际大小 malloc，避免按 20KB 上限一次性分配 */
        const esp_partition_t *sp = store_part();
        /* R1.3.4：i 是逻辑序号，物理槽允许留空洞（删除不再搬移），
           必须换算后再算偏移，否则图库缩略图会整体错位。 */
        int phys = store_slot_phys(i);
        uint32_t off = (uint32_t)(phys < 0 ? i : phys) * STORE_SLOT_SZ;
        uint8_t fhdr[16], thdr[16];
        int has_pre = 0;
        uint32_t flen = 0;
        if (sp &&
            esp_partition_read(sp, off, fhdr, sizeof(fhdr)) == ESP_OK &&
            fhdr[0] == STORE_MAGIC0 && fhdr[1] == STORE_MAGIC1) {
            flen = ((uint32_t)fhdr[8] << 24) | ((uint32_t)fhdr[9] << 16) |
                   ((uint32_t)fhdr[10] << 8) | fhdr[11];
            if (flen && flen <= STORE_FRAME_MAX &&
                esp_partition_read(sp, off + 16 + flen, thdr,
                                   sizeof(thdr)) == ESP_OK &&
                thdr[0] == STORE_MAGIC0 && thdr[1] == STORE_MAGIC1) {
                uint32_t tl = ((uint32_t)thdr[8] << 24) | ((uint32_t)thdr[9] << 16) |
                              ((uint32_t)thdr[10] << 8) | thdr[11];
                uint32_t lim = (thdr[2] == 2) ? STORE_THUMB_JPEG_MAX
                                               : STORE_THUMB_LEN;
                if (tl && tl <= lim) {
                    fmt = (thdr[2] == 2) ? 2 : 1;
                    tw = (int)((thdr[4] << 8) | thdr[5]);
                    th = (int)((thdr[6] << 8) | thdr[7]);
                    tlen = tl;
                    has_pre = 1;
                }
            }
        }
        if (!has_pre) {
            /* 路径 B：回退固件现算 2bit 缩略 */
            dyn = malloc(STORE_THUMB_ENTRY);
            if (!dyn) { fmt = 1; tw = 0; th = 0; tlen = 0; }
            else {
                int n = store_thumb_frame(i, dyn, STORE_THUMB_ENTRY);
                if (n <= 16) {
                    free(dyn); dyn = NULL;
                    fmt = 1; tw = 0; th = 0; tlen = 0;
                } else {
                    fmt = 1;
                    tw = (int)((dyn[4] << 8) | dyn[5]);
                    th = (int)((dyn[6] << 8) | dyn[7]);
                    tlen = (uint32_t)(n - 16);
                    payload = dyn + 16;
                }
            }
        } else {
            /* 路径 A：按实际 tlen 分配并读载荷 */
            dyn = malloc(tlen);
            if (!dyn || esp_partition_read(sp, off + 16 + flen + 16,
                                           dyn, tlen) != ESP_OK) {
                free(dyn); dyn = NULL;
                tw = 0; th = 0; tlen = 0;
            } else {
                payload = dyn;
            }
        }

        if (!tlen) {
            snprintf(item, sizeof(item), "%s{\"slot\":%d,\"fmt\":1,\"w\":0,\"h\":0,\"len\":0,\"data\":\"\"}",
                     i ? "," : "", i);
            httpd_resp_send_chunk(req, item, strlen(item));
        } else {
            snprintf(item, sizeof(item), "%s{\"slot\":%d,\"fmt\":%d,\"w\":%d,\"h\":%d,\"len\":%lu,\"data\":\"",
                     i ? "," : "", i, fmt, tw, th, (unsigned long)tlen);
            httpd_resp_send_chunk(req, item, strlen(item));
            b64_send_chunked(req, payload, tlen);
            httpd_resp_send_chunk(req, "\"}", 2);
        }
        free(dyn);
    }
    httpd_resp_send_chunk(req, "]}", 2);
    httpd_resp_send_chunk(req, NULL, 0);
    return ESP_OK;
}

/* POST /api/carousel/delete?slot=N：删除并紧凑前移。
   R1.3.4（FB-020）：错误不再一律 400——越界 404 / 忙 503 / 搬移失败 500，
   控制页据此给出可读原因；串口日志带 slot 与 count 便于定位。 */
static esp_err_t carousel_delete_handler(httpd_req_t *req)
{
    power_activity();
    char qbuf[40], vs[8];
    if (httpd_req_get_url_query_len(req) <= 0 ||
        httpd_req_get_url_query_len(req) >= (int)sizeof(qbuf) ||
        httpd_req_get_url_query_str(req, qbuf, sizeof(qbuf)) != ESP_OK ||
        !kv_get(qbuf, "slot", vs, sizeof(vs))) {
        ESP_LOGW(TAG, "delete: 缺少 slot 参数");
        return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "bad query");
    }
    int slot = atoi(vs);

    int count = 0, cur = 0;
    store_meta_get(&count, &cur);
    if (slot < 0 || slot >= count) {
        ESP_LOGW(TAG, "delete: slot %d 越界（count=%d，前端索引可能已过期）",
                 slot, count);
        return httpd_resp_send_err(req, HTTPD_404_NOT_FOUND, "no such slot");
    }

    int r = store_delete_slot(slot);
    if (r != STORE_DEL_OK) {
        ESP_LOGE(TAG, "delete: slot %d 失败 err=%d（count=%d）", slot, r, count);
        if (r == STORE_DEL_EBUSY) {
            httpd_resp_set_status(req, "503 Service Unavailable");
            httpd_resp_set_type(req, "text/plain");
            return httpd_resp_sendstr(req, "busy");
        }
        if (r == STORE_DEL_EIO)
            return httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR,
                                       "move failed");
        return httpd_resp_send_err(req, HTTPD_404_NOT_FOUND, "no such slot");
    }

    httpd_resp_set_type(req, "text/plain");
    return httpd_resp_sendstr(req, "OK");
}

/* GET /api/carousel/full?slot=N：返回整帧二进制（16B 头 + 2bpp 载荷），
   供网页「点击缩略图 → 大图预览」。流式读 flash 分块发送：
   不整帧 malloc（120KB 在堆紧张时失败导致 500），只开 4KB 小块缓冲。 */
static esp_err_t carousel_full_handler(httpd_req_t *req)
{
    power_activity();
    char qbuf[40], vs[8];
    if (httpd_req_get_url_query_len(req) <= 0 ||
        httpd_req_get_url_query_len(req) >= (int)sizeof(qbuf) ||
        httpd_req_get_url_query_str(req, qbuf, sizeof(qbuf)) != ESP_OK ||
        !kv_get(qbuf, "slot", vs, sizeof(vs)))
        return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "bad query");
    int slot = atoi(vs);
    /* R1.3.4：slot 是逻辑序号；越界（含已删除的空洞）统一 404。 */
    int phys = store_slot_phys(slot);
    if (phys < 0)
        return httpd_resp_send_err(req, HTTPD_404_NOT_FOUND, "no such slot");

    const esp_partition_t *sp = store_part();
    if (!sp)
        return httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "store off");
    uint32_t off = (uint32_t)phys * STORE_SLOT_SZ;

    uint8_t hdr[16];
    if (esp_partition_read(sp, off, hdr, sizeof(hdr)) != ESP_OK ||
        hdr[0] != STORE_MAGIC0 || hdr[1] != STORE_MAGIC1)
        return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "bad slot");
    uint32_t len = ((uint32_t)hdr[8] << 24) | ((uint32_t)hdr[9] << 16) |
                   ((uint32_t)hdr[10] << 8) | hdr[11];
    if (len == 0 || len > STORE_FRAME_MAX)
        return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "bad slot");

    httpd_resp_set_type(req, "application/octet-stream");
    if (httpd_resp_send_chunk(req, (const char *)hdr, sizeof(hdr)) != ESP_OK)
        return ESP_FAIL;

    uint8_t *chunk = malloc(4096);
    if (!chunk)
        return httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "oom");
    uint32_t sent = 0;
    while (sent < len) {
        uint32_t k = (len - sent > 4096) ? 4096 : len - sent;
        if (esp_partition_read(sp, off + 16 + sent, chunk, k) != ESP_OK) {
            free(chunk);
            return httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR,
                                       "read fail");
        }
        if (httpd_resp_send_chunk(req, (const char *)chunk, k) != ESP_OK) {
            free(chunk);
            return ESP_FAIL;
        }
        sent += k;
    }
    httpd_resp_send_chunk(req, NULL, 0);
    free(chunk);
    return ESP_OK;
}

/* POST /api/carousel/show?slot=N：切到第 N 张（页面大图预览里的「显示到屏幕」）。
   只校验并投事件，刷屏由 display_task 异步执行（四色整屏 2~45 s），应答不等刷屏完成。
   ★ 越界（含已删除留下的空洞）一律 404 —— 用 store_slot_phys 校验，
     与 carousel_full_handler 同口径；页面据此提示「这张图已不在」。 */
static esp_err_t carousel_show_handler(httpd_req_t *req)
{
    diag_req("POST /api/carousel/show");
    power_activity();
    char qbuf[40], vs[8];
    if (httpd_req_get_url_query_len(req) <= 0 ||
        httpd_req_get_url_query_len(req) >= (int)sizeof(qbuf) ||
        httpd_req_get_url_query_str(req, qbuf, sizeof(qbuf)) != ESP_OK ||
        !kv_get(qbuf, "slot", vs, sizeof(vs)))
        return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "bad query");
    int slot = atoi(vs);

    if (slot < 0 || store_slot_phys(slot) < 0) {
        ESP_LOGW(TAG, "show: slot %d 无效（空槽或越界，页面索引可能已过期）", slot);
        return httpd_resp_send_err(req, HTTPD_404_NOT_FOUND, "no such slot");
    }

    if (!ui_post_msg(UI_EV_CAROUSEL_SHOW, slot)) {
        httpd_resp_set_status(req, "503 Service Unavailable");
        httpd_resp_set_type(req, "text/plain");
        return httpd_resp_sendstr(req, "busy");
    }

    httpd_resp_set_type(req, "text/plain");
    return httpd_resp_sendstr(req, "OK");
}

/* R1.2.2：改 GPIO 后由页面调用 —— SPI 总线与 ADC 通道只能在启动时按引脚
   初始化，因此引脚生效的唯一途径是重启。先应答再重启，避免页面收不到 200。 */
static esp_err_t reboot_handler(httpd_req_t *req)
{
    power_activity();
    httpd_resp_set_type(req, "text/plain");
    httpd_resp_sendstr(req, "OK rebooting");
    ESP_LOGW(TAG, "reboot requested by page");
    vTaskDelay(pdMS_TO_TICKS(500));
    power_restart();
    return ESP_OK;
}

/* ---------------- CORS 预检（离线客户端走 file://） ---------------- */

static esp_err_t options_handler(httpd_req_t *req)
{
    httpd_resp_set_hdr(req, "Access-Control-Allow-Origin", "*");
    httpd_resp_set_hdr(req, "Access-Control-Allow-Methods", "GET, POST, OPTIONS");
    httpd_resp_set_hdr(req, "Access-Control-Allow-Headers", "Content-Type");
    httpd_resp_send(req, NULL, 0);
    return ESP_OK;
}

/* ---------------- HTTP 服务器 ---------------- */

static httpd_handle_t start_server(void)
{
    httpd_config_t cfg = HTTPD_DEFAULT_CONFIG();
    /* 默认是精确匹配，OPTIONS * 通配路由永远不触发 → 跨源预检 404 →
       离线/本地页面的上传被浏览器拦截。启用通配匹配后预检正常。 */
    cfg.uri_match_fn = httpd_uri_match_wildcard;
    cfg.stack_size = HTTPD_STACK;
    cfg.max_uri_handlers = HTTPD_MAX_URI;
    /* ★ 容量账（R1.4.2 重算）：帧数据改流式后 post-net 堆约 180 KB（改前 71 KB）。
       每条 TCP 按 (TCP_SND_BUF + TCP_WND) = 11.5 KB 计（5760 + 5760），
       10 条满配约 115 KB —— 但这是「10 条同时满载」的上界，实际只有上传那 1 条会跑满，
       其余只是空闲长连接（keep-alive 5 s 自动关）。
       为什么要 10：一部手机开页面 + 若干 XHR + 心跳会占 3~4 条，8 条时第二部手机
       只能靠 lru_purge 抢别人正在用的 socket，表现就是「连不上」。
       LWIP_MAX_SOCKETS=16，留 ~6 条给 DNS / 远程抓图 / NAPT，仍有余量。 */
    cfg.max_open_sockets = 10;
    cfg.lru_purge_enable = true;
    cfg.recv_wait_timeout = 10;
    cfg.send_wait_timeout = 10;
    /* ★ 「刷新几次就打不开」的治本项：浏览器每开一次页面会新建 4~6 条连接，
       每条关闭后还要在 TIME_WAIT 挂 2xMSL，PCB 一旦堆到 LWIP_MAX_ACTIVE_TCP
       就再也建不了新连接。开长连接复用后，一次加载只建 2~3 条，idle 5 s 到点自关。 */
    cfg.keep_alive_enable = true;
    cfg.keep_alive_idle = 5;
    cfg.keep_alive_interval = 3;
    cfg.keep_alive_count = 2;

    httpd_handle_t server = NULL;
    if (httpd_start(&server, &cfg) != ESP_OK) {
        ESP_LOGE(TAG, "httpd_start failed");
        return NULL;
    }

    httpd_uri_t routes[] = {
        { .uri = "/",               .method = HTTP_GET,    .handler = page_handler,         .user_ctx = NULL },
        { .uri = "/api/ptest",      .method = HTTP_GET,    .handler = ptest_handler,        .user_ctx = NULL },
        { .uri = "/api/time",        .method = HTTP_GET,    .handler = time_handler,         .user_ctx = NULL },
        { .uri = "/api/time",        .method = HTTP_POST,   .handler = time_handler,         .user_ctx = NULL },
        { .uri = "/api/weather",     .method = HTTP_GET,    .handler = weather_handler,      .user_ctx = NULL },
        { .uri = "/api/screen",      .method = HTTP_GET,    .handler = screen_handler,       .user_ctx = NULL },
        { .uri = "/api/screen",      .method = HTTP_POST,   .handler = screen_handler,       .user_ctx = NULL },
        { .uri = "/api/info",       .method = HTTP_GET,    .handler = info_handler,         .user_ctx = NULL },
        { .uri = "/api/settings",   .method = HTTP_GET,    .handler = settings_get_handler, .user_ctx = NULL },
        { .uri = "/api/settings",   .method = HTTP_POST,   .handler = settings_post_handler,.user_ctx = NULL },
        { .uri = "/api/net",        .method = HTTP_GET,    .handler = net_get_handler,      .user_ctx = NULL },
        { .uri = "/api/net",        .method = HTTP_POST,   .handler = net_post_handler,     .user_ctx = NULL },
        { .uri = "/api/scan",       .method = HTTP_GET,    .handler = scan_get_handler,     .user_ctx = NULL },
        { .uri = "/api/remote",     .method = HTTP_GET,    .handler = remote_get_handler,   .user_ctx = NULL },
        { .uri = "/api/remote",     .method = HTTP_POST,   .handler = remote_post_handler,  .user_ctx = NULL },
        { .uri = "/api/frame",      .method = HTTP_POST,   .handler = frame_upload_handler, .user_ctx = NULL },
        { .uri = "/api/carousel/clear", .method = HTTP_POST, .handler = clear_carousel_handler, .user_ctx = NULL },
        { .uri = "/api/carousel/list",  .method = HTTP_GET,  .handler = carousel_list_handler,  .user_ctx = NULL },
        { .uri = "/api/carousel/delete",.method = HTTP_POST, .handler = carousel_delete_handler,.user_ctx = NULL },
        { .uri = "/api/carousel/full",  .method = HTTP_GET,  .handler = carousel_full_handler,  .user_ctx = NULL },
        { .uri = "/api/carousel/show",  .method = HTTP_POST, .handler = carousel_show_handler,  .user_ctx = NULL },
        { .uri = "/api/clear",      .method = HTTP_POST,   .handler = clear_handler,        .user_ctx = NULL },
        { .uri = "/api/reboot",     .method = HTTP_POST,   .handler = reboot_handler,       .user_ctx = NULL },
        { .uri = "/api/factory",    .method = HTTP_POST,   .handler = factory_handler,      .user_ctx = NULL },
        { .uri = "/hotspot-detect.html", .method = HTTP_GET, .handler = captive_apple_landing, .user_ctx = NULL },
        { .uri = "/library/test/success.html", .method = HTTP_GET, .handler = captive_apple_landing, .user_ctx = NULL },
        { .uri = "*",               .method = HTTP_OPTIONS,.handler = options_handler,      .user_ctx = NULL },
    };
    for (size_t i = 0; i < sizeof(routes) / sizeof(routes[0]); i++) {
        if (httpd_register_uri_handler(server, &routes[i]) != ESP_OK) {
            ESP_LOGE(TAG, "register %s %d failed", routes[i].uri, routes[i].method);
        }
    }

    ota_web_register(server);

    /* 必须在所有业务路由之后注册：OS 探测路径此前直接 404，根本进不了首页。
       兜底 GET 同时覆盖带查询参数的探测与厂商自定义路径。 */
    const httpd_uri_t captive = {
        .uri = "/*", .method = HTTP_GET, .handler = captive_redirect, .user_ctx = NULL,
    };
    ESP_ERROR_CHECK(httpd_register_uri_handler(server, &captive));
    return server;
}

/* ---------------- 任务 ---------------- */

static void frame_task(void *arg)
{
    (void)arg;
    for (;;) {
        frame_wait();
        if (frame_display_now() == 0) {
            power_activity();
        }
    }
}

#if MOINK_DIAG
/* 临时诊断：每 3 秒一行心跳。芯片活着但 httpd 卡住时，这里会继续刷；
   若心跳也停了，说明是 CPU 侧死了（死循环 / 死锁 / 掉电）。 */
static void diag_hb_task(void *arg)
{
    (void)arg;
    int64_t t0 = esp_timer_get_time() / 1000;
    for (;;) {
        vTaskDelay(pdMS_TO_TICKS(3000));
        DIAG_E(TAG, "[hb] up=%llds heap=%u min=%u blk=%u req=%u pll=%02X",
               (long long)((esp_timer_get_time() / 1000 - t0) / 1000),
               (unsigned)esp_get_free_heap_size(),
               (unsigned)esp_get_minimum_free_heap_size(),
               (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_8BIT),
               (unsigned)g_req_count);
    }
}
#endif

static void idle_monitor_task(void *arg)
{
    (void)arg;
    for (;;) {
        vTaskDelay(pdMS_TO_TICKS(1000));
        if (!power_should_sleep()) continue;

        const moink_settings_t *st = settings_get();
        /* R1.3.6：老排线在电池供电下禁止休眠。
           深睡期间插 USB，芯片没有能力发现（C3 的 ULP 访问不到 SAR ADC），
           而 GPIO2 被 hold 在高电平、MOS 一直导通 ⇒ 5 V 会持续倒灌电池。
           既然不能安全休眠，就按「关机」处理：释放自锁断电。
           USB 供电（未自锁）时不拦 —— 此时电池已隔离，睡下去也安全。
           新排线（CH213K 反向阻断）不受此限。 */
        bool no_sleep = (st->gpio_preset == GPIO_PRESET_LINE &&
                         st->line_ver == LINE_VER_OLD &&
                         power_self_locked());

        /* 超时动作（R1.3.3）：默认休眠；选「关机」则释放自锁断电。
           两条路径都不返回。 */
        if (st->timeout_action == SETT_ACTION_OFF || no_sleep) {
            power_self_lock_off();
        }
        power_enter_deep_sleep();
    }
}

/* R1.3.0 轮播：切到第 slot 张（读 store 槽并整屏显示）。越界或空槽时无动作。
   R1.3.2：只在 display_task 里调用，与按键采样彻底解耦。
   刷屏前先刷新活动计时：整屏刷新耗时 2~4 s，避免刚起手就撞上空闲深睡。 */
static void carousel_show(int slot)
{
    int count = 0, cur = 0;
    store_meta_get(&count, &cur);
    if (slot < 0 || slot >= count || store_slot_phys(slot) < 0) {
        ESP_LOGW(TAG, "carousel: slot %d out of range (count %d)", slot, count);
        return;
    }

    power_activity();
    if (frame_display_slot(slot) != 0) {
        /* R1.3.2：刷屏失败不推进 cur，否则下次按键会「跳过一张」。
           旧实现先写 NVS 再刷屏，失败也照样前移。 */
        ESP_LOGW(TAG, "carousel: slot %d display failed, keep cur %d", slot, cur);
        return;
    }
    store_meta_set(count, slot);
    ESP_LOGI(TAG, "carousel: show slot %d (count %d)", slot, count);
}

/* 切到下一张。count<=0 时无动作。
   R1.4.0：开了远程图槽就先取远程，取不到一律回退本地 —— 绝不允许「远程失败
   就什么都不显示」。远程下载全程持帧缓冲锁（5~30 s），期间上传会 5 s 超时
   返回 busy，这是刻意接受的副作用。 */
static void carousel_next(void)
{
    const moink_settings_t *st = settings_get();
    if (st->remote_mode != SETT_REMOTE_OFF && st->remote_url[0]) {
        if (net_fetch_display() == 0) {
            ESP_LOGI(TAG, "carousel: remote frame shown");
            return;
        }
        ESP_LOGW(TAG, "carousel: remote failed (err %d), fall back to local",
                 net_fetch_last_err());
    }

    int count = 0, cur = 0;
    store_meta_get(&count, &cur);
    if (count <= 0) return;
    carousel_show((cur + 1) % count);
}

/* R1.3.2 显示任务：固件里唯一执行「UI 触发刷屏」的任务（按键动作经队列进到这里）。
   上传帧的刷屏仍走 frame_task，两者由帧缓冲互斥量串行。 */
static void display_task(void *arg)
{
    (void)arg;
    if (s_ui_q == NULL) {
        ESP_LOGE(TAG, "no ui queue, display task exits");
        vTaskDelete(NULL);
        return;
    }
    ui_msg_t m;
    for (;;) {
        if (xQueueReceive(s_ui_q, &m, portMAX_DELAY) != pdTRUE) continue;
        switch (m.ev) {
        case UI_EV_CAROUSEL_NEXT:
            carousel_next();
            break;
        case UI_EV_CAROUSEL_SHOW:
            carousel_show(m.slot);
            break;
        default:
            break;
        }
        power_activity();
        /* R1.4.3-15：定时唤醒的自动切图完成 → 立即允许回睡。
           必须放在 power_activity() 之后：activity 会重置空闲计时，
           完成标记要在它后面拨满才有效；期间有 HTTP 请求会再次重置，
           用户在线时不会被踢去睡觉。 */
        if (m.ev == UI_EV_CAROUSEL_NEXT && s_wake_src == WAKE_SRC_TIMER)
            power_auto_work_done();
    }
}

/* 板载蓝灯：低电平亮。GPIO8 是 strapping 脚（复位瞬间被采样），
   必须等 app_main 跑起来才配置为输出；上电默认输出高 = 灭，不影响启动模式。
   唤醒键本身仍是设置里的 PIN_IDX_WAKE，与蓝灯脚无关。 */
static void key_led_init(void)
{
    gpio_config_t c = {
        .pin_bit_mask = 1ULL << KEY_LED_GPIO,
        .mode = GPIO_MODE_OUTPUT,
        .pull_up_en = GPIO_PULLUP_DISABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_DISABLE,
    };
    ESP_ERROR_CHECK(gpio_config(&c));
    gpio_set_level((gpio_num_t)KEY_LED_GPIO, 1);   /* 灭 */
}
/* 非阻塞闪烁：只在按下沿拉低一次，由按键任务循环里的到期检查恢复高。 */
static TickType_t s_key_led_off_at = 0;
static void key_led_flash(void)
{
    gpio_set_level((gpio_num_t)KEY_LED_GPIO, 0);
    s_key_led_off_at = xTaskGetTickCount() + pdMS_TO_TICKS(KEY_LED_MS);
}
static void key_led_tick(void)
{
    if (s_key_led_off_at && (int32_t)(xTaskGetTickCount() - s_key_led_off_at) >= 0){
        gpio_set_level((gpio_num_t)KEY_LED_GPIO, 1);
        s_key_led_off_at = 0;
    }
}

/* ---------------- 按键识别（R1.3.2 重写） ----------------
   只做识别，不做任何刷屏动作；与刷屏解耦后采样不会被整屏刷新阻塞。

   动作定义：
     单击  按下-松开，BTN_DOUBLE_MS 内没有第二击 → 只唤醒（重置空闲计时），不刷图
     双击  两次按下间隔 ≤ BTN_DOUBLE_MS        → 投 UI_EV_CAROUSEL_NEXT（切图）
     长按  持续 HOLD_RESET_S 秒                 → 恢复出厂并重启

   唤醒语义：被按键唤醒时，那一击已经被「唤醒」这件事消耗掉。
     · 任务启动瞬间键已松开 —— 第一击完整发生在启动期，
       此后 BTN_WAKE_ARM_MS 内的第一次单击视为「第二击」，直接切图；
     · 任务启动瞬间键仍按住 —— 按着的这一下就是第一击本身，松手只算单击。
   注：深睡唤醒到本任务启动之间约 0.3 s 内按键无法采样，若两击都落在该窗口，
       只能识别为单击 —— 属启动时序的物理限制。 */
static void button_task(void *arg)
{
    (void)arg;
    const gpio_num_t btn = (gpio_num_t)settings_pins()->v[PIN_IDX_WAKE];

    enum { ST_IDLE = 0, ST_DOWN, ST_WAIT_SECOND };
    int st = ST_IDLE;

    int raw_prev = gpio_get_level(btn);
    int stable = raw_prev;
    int agree = 0;
    bool second = false;              /* 本次按下是双击的第二击 */
    bool long_warned = false;
    TickType_t t_down = 0, t_release = 0;

    const bool woken_by_btn = (s_wake_src == WAKE_SRC_BUTTON);
    bool wake_armed = woken_by_btn && (stable != 0);
    TickType_t wake_deadline = xTaskGetTickCount() + pdMS_TO_TICKS(BTN_WAKE_ARM_MS);
    if (woken_by_btn) {
        ESP_LOGI(TAG, "btn: woken by key, level %s",
                 stable == 0 ? "low(held)" : "high(released)");
        key_led_flash();   /* 深睡唤醒那一击也闪一下，按键任务启动前就能看到 */
    }

    for (;;) {
        vTaskDelay(pdMS_TO_TICKS(BTN_SAMPLE_MS));
        TickType_t now = xTaskGetTickCount();
        key_led_tick();
        int raw = gpio_get_level(btn);

        /* 消抖：同一电平连续 BTN_DEBOUNCE_N 次采样才认为稳定 */
        if (raw != raw_prev) {
            raw_prev = raw;
            agree = 0;
        } else if (++agree >= BTN_DEBOUNCE_N && stable != raw) {
            stable = raw;
            agree = 0;
            if (stable == 0) {
                /* 按下沿：蓝灯闪一下，让"键有没有生效"看得见 */
                key_led_flash();
                t_down = now;
                long_warned = false;
                second = (st == ST_WAIT_SECOND);
                st = ST_DOWN;
            } else if (st == ST_DOWN) {
                /* 松开沿 */
                if (second) {
                    second = false;
                    st = ST_IDLE;
                    ESP_LOGI(TAG, "btn: double click -> carousel next");
                    ui_post(UI_EV_CAROUSEL_NEXT);
                } else if (wake_armed) {
                    wake_armed = false;
                    st = ST_IDLE;
                    ESP_LOGI(TAG, "btn: wake + click -> carousel next");
                    ui_post(UI_EV_CAROUSEL_NEXT);
                } else {
                    st = ST_WAIT_SECOND;
                    t_release = now;
                }
            }
        }

        if (st == ST_DOWN) {
            /* 按住期间持续刷新活动计时：否则空闲休眠可能先把设备睡掉，
               20 s 长按永远走不完。 */
            power_activity();
            TickType_t held = now - t_down;
            if (!long_warned && held >= pdMS_TO_TICKS((HOLD_RESET_S - 3) * 1000)) {
                long_warned = true;
                ESP_LOGW(TAG, "keep holding %d s more to factory reset", 3);
            }
            if (held >= pdMS_TO_TICKS(HOLD_RESET_S * 1000)) {
                ESP_LOGW(TAG, "long press %d s: factory reset + reboot", HOLD_RESET_S);
                settings_factory_reset();
                vTaskDelay(pdMS_TO_TICKS(300));
                power_restart();
            }
        } else if (st == ST_WAIT_SECOND) {
            if ((now - t_release) >= pdMS_TO_TICKS(BTN_DOUBLE_MS)) {
                st = ST_IDLE;
                ESP_LOGI(TAG, "btn: single click (wake only)");
                power_activity();       /* 单击也算有人在用：重置空闲计时 */
            }
        }

        if (wake_armed && (int32_t)(now - wake_deadline) >= 0) {
            wake_armed = false;
        }
    }
}

/* ---------------- 主入口 ---------------- */

void app_main(void)
{
    /* ★ 自锁脚先定态、不导通（R1.3.6）：栅极有下拉，复位后 MOS 本就是断的，
       这里只给一个确定的低电平。要不要导通交给下面的电源判据 —— 插着 USB 时
       若照旧无条件拉高，VSYS 的 5 V 会经 MOS 直接倒灌进电池（3~4 A，无 CC/CV）。
       详见 docs/方案-USB供电防倒灌-自锁门控.md 与 CONTRACT §5.4。 */
    power_lock_gpio_init();

    /* ★ 帧缓冲必须在这里抢（R1.3.5 修启动 OOM）：NVS / settings / 任务栈 /
       WiFi 初始化会把 DRAM 大块切碎，实测到 frame_init() 时最大连续块只剩
       118,784 B < 120,000 B，直接 abort 进重启循环。此刻最大块 126,976 B，
       是全程唯一还够用的时刻。 */
    frame_prealloc();

    ESP_LOGI(TAG, "=== MoInk %s | 4-color | ap + unified upgrade ===", MOINK_VERSION);
    /* 诊断（R1.3.5）：日志级别被压到 ERROR，这里用 LOGE 保证能看见。
       三处采样点 = 最早 / 分配帧缓冲前 / 起 WiFi 后，用来定位内存被谁吃掉。 */
    ESP_LOGE(TAG, "[heap] boot    free=%u largest=%u min=%u",
             (unsigned)esp_get_free_heap_size(),
             (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_8BIT),
             (unsigned)esp_get_minimum_free_heap_size());

    /* NVS */
    esp_err_t err = nvs_flash_init();
    if (err == ESP_ERR_NVS_NO_FREE_PAGES || err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_ERROR_CHECK(nvs_flash_erase());
        ESP_ERROR_CHECK(nvs_flash_init());
    }

    settings_init();
    netdata_init();     /* 时区 + 天气数据层（R1.4.3） */
    screen_init();      /* 模板 / 自动刷新配置（独立 NVS 键） */

    /* ★ 电源判据（R1.3.6）：必须在 settings_init() 之后 —— 判据要读运行时解析
       出来的唤醒脚。冷启动只认按键（按键松 = 有外部电源 = 不自锁），运行中靠
       200 ms 轮询。 */
    bool self_locked = power_lock_boot();
    ESP_LOGE(TAG, "[pwr] self_lock=%d usb=%d reason=%d",
             (int)self_locked, (int)power_usb_powered(), (int)esp_reset_reason());

    /* 唤醒来源：GPIO = 按键，TIMER = 定时自动唤醒，位图 0 = 上电/复位。
       放在 settings_init() 之后，日志才能打出运行时解析出的唤醒脚。 */
    s_wake_bits = power_wakeup_causes();
    s_wake_src  = wake_src_from_bits(s_wake_bits);
    /* ★ 仅在「会休眠」时才启用自动唤醒档：power_restart() 用定时深睡唤醒模拟重启，
       醒来 s_wake_src 恒为 TIMER。若 sleep_s==0（用户设定「不休眠」），auto_wake 会让
       power_should_sleep() 套用 180s 窗口，软重启 3 分钟后把本应常在线的设备强制深睡。 */
    power_set_auto_wake(s_wake_src == WAKE_SRC_TIMER && settings_get()->sleep_s != 0);
    /* R1.4.3-17：按键唤醒只是看一眼 → 保留原定刷新的剩余档期，不把节奏推后。 */
    if (s_wake_src == WAKE_SRC_BUTTON) power_keep_auto_schedule();
    switch (s_wake_src) {
    case WAKE_SRC_BUTTON:
        ESP_LOGI(TAG, "wake src: button (GPIO%u)", settings_pins()->v[PIN_IDX_WAKE]);
        /* 这一击只用于唤醒、不自动切图；语义见 button_task 顶部注释。 */
        break;
    case WAKE_SRC_TIMER:
        ESP_LOGI(TAG, "wake src: timer (auto wake)");
        break;
    case WAKE_SRC_POWER_ON:
        ESP_LOGI(TAG, "wake src: power-on/reset (reset reason %d)",
                 (int)esp_reset_reason());
        break;
    default:
        ESP_LOGI(TAG, "wake src: other (bits 0x%lx)", (unsigned long)s_wake_bits);
        break;
    }

    power_init();       /* 配好按键脚与电池 ADC，按键任务依赖它 */
    key_led_init();     /* 蓝灯只在运行期驱动，复位瞬间 GPIO8 仍为输入态 */
    power_usb_monitor_start();   /* 2026-11-17：仅 FPC 老排线建 200 ms USB 轮询 */

    /* 按键识别尽早启动（上电后约 0.3 s）：双击的第二击才来得及被采样到。
       本任务只投事件、不刷屏，display_task 就绪前投来的事件先在队列里排着。 */
    s_ui_q = xQueueCreate(UI_QUEUE_LEN, sizeof(ui_msg_t));
    if (s_ui_q == NULL) {
        ESP_LOGE(TAG, "ui queue create failed");
    }
    xTaskCreate(button_task, "button", 3072, NULL, 6, NULL);

    store_init();       /* 轮播存储底座（FB-017 第一部分）：只探测，不写入 */

    if (epd_init() != 0) {
        ESP_LOGE(TAG, "EPD init failed");
    }
    epd_set_panel((epd_panel_t)settings_get()->panel);
    epd_set_vrot(settings_get()->vrot != 0);

    ESP_LOGE(TAG, "[heap] pre-fb  free=%u largest=%u min=%u",
             (unsigned)esp_get_free_heap_size(),
             (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_8BIT),
             (unsigned)esp_get_minimum_free_heap_size());

    frame_init();
    netif_ap_init();
    /* R1.3.5：STA 连接任务独立跑，连不上只影响「能否上网」，不影响热点与本地功能。 */
    netif_sta_start();
    captive_dns_start();

    ESP_LOGE(TAG, "[heap] post-net free=%u largest=%u min=%u",
             (unsigned)esp_get_free_heap_size(),
             (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_8BIT),
             (unsigned)esp_get_minimum_free_heap_size());

    if (start_server() == NULL) {
        ESP_LOGE(TAG, "HTTP server failed to start");
    }

    /* R1.4.3-21：开机等 STA 建链后取一次天气 —— 复用页面「取天气」那个任务，
       只多传一个等待时长。看板节奏开着时 screen_task 自己会取；按键唤醒不取。 */
    if (s_wake_src != WAKE_SRC_BUTTON && !screen_auto_enabled() &&
        settings_get()->net_on && settings_wifi_count() > 0) {
        if (xTaskCreate(wx_task, "wx", 8192, (void *)(uintptr_t)20000, 4, NULL) != pdPASS)
            ESP_LOGW(TAG, "boot wx task create failed");
    }

    xTaskCreate(frame_task, "frame", 4096, NULL, 5, NULL);
    xTaskCreate(idle_monitor_task, "idle_mon", 3072, NULL, 4, NULL);
#if MOINK_DIAG
    xTaskCreate(diag_hb_task, "diag_hb", 3072, NULL, 1, NULL);   /* 临时诊断 */
#endif
    /* 刷屏任务最后启动：store / epd / frame 全部就绪后才可能消费到切图事件 */
    /* R1.4.0：display_task 现在可能直接跑远程取图（HTTP 客户端 + 帧校验），
       4 KB 栈不够，提到 6 KB。 */
    xTaskCreate(display_task, "display", 6144, NULL, 4, NULL);

    /* R1.3.3：定时唤醒后自动切到下一张（默认开启，页面可关）。
       事件先入队，display_task 起来即消费；图库为空时 carousel_next 自行返回。 */
    if (s_wake_src == WAKE_SRC_TIMER && settings_get()->wake_show) {
        if (screen_auto_enabled()) {
            ESP_LOGI(TAG, "timer wake: auto screen template");
        } else {
            ESP_LOGI(TAG, "timer wake: auto carousel next");
            ui_post(UI_EV_CAROUSEL_NEXT);
        }
    }

    /* 自动刷新：等 WiFi 就绪后对时、取天气、渲染、整帧刷新。
       R1.4.3-17：**按键唤醒不重绘** —— 用户只是看一眼屏，水墨屏本来就留着上一帧；
       按键唤醒时 WiFi 还没连上，重绘只会把天气刷成「等待更新」，观感更差。
       定时唤醒（自动刷新） / 上电复位照旧渲染。 */
    if (s_wake_src != WAKE_SRC_BUTTON) {
        screen_boot();
    } else {
        ESP_LOGI(TAG, "button wake: keep last frame, skip auto render");
    }

    ota_web_confirm();

    ESP_LOGI(TAG, "ready: %s @ http://192.168.4.1 (heap %lu)",
             netif_ap_ssid(), (unsigned long)esp_get_free_heap_size());
}
