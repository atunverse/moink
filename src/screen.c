#include "screen.h"

#include <stdlib.h>
#include <string.h>

#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "nvs.h"

#include "display_driver.h"
#include "netdata.h"
#include "netif_ap.h"
#include "power.h"
#include "settings.h"

static const char *TAG = "screen";

#define NVS_NS       "moink"
#define KEY_TPL      "tpl"
#define KEY_AUTO     "autoon"
#define KEY_MIN      "automin"
#define KEY_CITY     "wxcity"

#define AUTO_MIN_DEF 60
#define AUTO_MIN_MIN 5
#define AUTO_MIN_MAX 1440

static struct {
    int  tpl;
    bool auto_on;
    int  minutes;
    char city[32];
} s_cfg = { UI_TPL_NONE, false, AUTO_MIN_DEF, "" };

static nvs_handle_t s_nvs;
static bool s_nvs_ok;
static volatile bool s_busy;
static TaskHandle_t s_task;

static uint8_t get_u8(const char *key, uint8_t def)
{
    uint8_t v = def;
    if (s_nvs_ok) (void)nvs_get_u8(s_nvs, key, &v);
    return v;
}

void screen_init(void)
{
    s_nvs_ok = (nvs_open(NVS_NS, NVS_READWRITE, &s_nvs) == ESP_OK);

    s_cfg.tpl = get_u8(KEY_TPL, UI_TPL_NONE);
    s_cfg.auto_on = get_u8(KEY_AUTO, 0) != 0;   /* R1.4.3-14：默认不自动换页，选了间隔才开 */
    s_cfg.minutes = get_u8(KEY_MIN, AUTO_MIN_DEF);
    if (s_cfg.minutes < AUTO_MIN_MIN || s_cfg.minutes > AUTO_MIN_MAX)
        s_cfg.minutes = AUTO_MIN_DEF;

    size_t len = sizeof(s_cfg.city);
    if (s_nvs_ok) (void)nvs_get_str(s_nvs, KEY_CITY, s_cfg.city, &len);

    /* R1.4.3-16 自愈：节奏开着但唤醒间隔是 0（历史版本/异常路径清过）→
       设备睡了就永远醒不来（用户实测「等了 15 分钟不刷新」的根因之一）。
       按当前间隔重新挂上定时链。 */
    if (s_cfg.auto_on && settings_get()->wake_s == 0) {
        settings_set_wake((uint32_t)s_cfg.minutes * 60u);
        settings_set_timeout_action(SETT_ACTION_SLEEP);
        ESP_LOGW(TAG, "rhythm on but wake_s=0: re-armed every %u min", s_cfg.minutes);
    }

    ESP_LOGI(TAG, "tpl=%d auto=%d min=%d city='%s'",
             s_cfg.tpl, (int)s_cfg.auto_on, s_cfg.minutes, s_cfg.city);
}

int screen_template(void)      { return s_cfg.tpl; }
const char *screen_city(void)  { return s_cfg.city; }
bool screen_auto_enabled(void) { return s_cfg.auto_on; }
int screen_auto_minutes(void)  { return s_cfg.minutes; }
bool screen_busy(void)         { return s_busy; }

/* R1.4.3-15 互斥（以最后设置为主）：只开关看板节奏本身。
   ★ 别在这里动 wake_s / timeout_action —— 「唤醒后切图」开启时走这里关节奏，
     定时唤醒链要留给轮播切图继续用；看板页面自己的关闭流程才清 wake_s。 */
void screen_set_auto(bool on)
{
    if (s_cfg.auto_on == on) return;
    s_cfg.auto_on = on;
    if (s_nvs_ok) {
        (void)nvs_set_u8(s_nvs, KEY_AUTO, on ? 1 : 0);
        (void)nvs_commit(s_nvs);
    }
    ESP_LOGI(TAG, "auto rhythm -> %d (last-set rule)", (int)on);
}

int screen_configure(int tpl, bool auto_on, int minutes, const char *city)
{
    if (tpl < UI_TPL_NONE || tpl > UI_TPL_WEA_THREE) tpl = UI_TPL_NONE;
    if (minutes < AUTO_MIN_MIN) minutes = AUTO_MIN_MIN;
    if (minutes > AUTO_MIN_MAX) minutes = AUTO_MIN_MAX;

    s_cfg.tpl = tpl;
    s_cfg.auto_on = auto_on;
    s_cfg.minutes = minutes;
    if (city) {
        snprintf(s_cfg.city, sizeof(s_cfg.city), "%.31s", city);
    }

    if (s_nvs_ok) {
        (void)nvs_set_u8(s_nvs, KEY_TPL, (uint8_t)tpl);
        (void)nvs_set_u8(s_nvs, KEY_AUTO, auto_on ? 1 : 0);
        (void)nvs_set_u8(s_nvs, KEY_MIN, (uint8_t)minutes);
        if (city) (void)nvs_set_str(s_nvs, KEY_CITY, s_cfg.city);
        (void)nvs_commit(s_nvs);
    }

    /* 自动刷新＝「空闲即深睡，定时唤醒重绘」。
       ★ 复用既有电源流程：唤醒间隔写进 settings.wake_s，超时动作改成休眠，
       这样不必新增一条深睡分支，自锁 / 唤醒源 / 面板深睡全部走原路径。 */
    if (auto_on) {
        settings_set_wake((uint32_t)minutes * 60u);
        settings_set_timeout_action(SETT_ACTION_SLEEP);
        power_schedule_reset();          /* R1.4.3-17：间隔改了，旧档期作废 */
        /* R1.4.3-15 互斥（以最后设置为主）：开看板节奏 → 关「唤醒后切图」，
           两条定时链只能活一条，最后设置的那个说了算。 */
        settings_set_wake_show(0);
    } else {
        settings_set_wake(SETT_WAKE_OFF);
        power_schedule_reset();
    }

    ESP_LOGI(TAG, "configure tpl=%d auto=%d min=%d city='%s'",
             s_cfg.tpl, (int)s_cfg.auto_on, s_cfg.minutes, s_cfg.city);
    return 0;
}

static int tpl_needs_weather(int tpl)
{
    /* 七套模板里只有台历/月历/极简不显示天气，其余都要。
       不过取天气很便宜，统一在联网时拉一次，界面才知道显示什么。 */
    return true;
}

int screen_refresh_weather(void)
{
    return netdata_weather_fetch(s_cfg.city);
}

int screen_show(int tpl)
{
    ui_data_t d;
    memset(&d, 0, sizeof(d));

    netdata_get_tm(&d.now);
    d.time_valid = netdata_time_valid();
    const weather_data_t *w = netdata_weather();
    if (w) d.weather = *w;
    d.wifi_online = netif_sta_connected();

    const int r = ui_emit_frame(tpl, &d);
    ESP_LOGW(TAG, "render tpl=%d -> %d", tpl, r);
    return r;
}

static void screen_task(void *arg)
{
    int tpl = (int)(intptr_t)arg;

    /* 等上游 WiFi（最多 15 s）：没网也能出页面，只是时间和天气用占位。 */
    for (int i = 0; i < 30 && !netif_sta_connected(); i++)
        vTaskDelay(pdMS_TO_TICKS(500));

    if (netif_sta_connected()) {
        (void)netdata_sync_time(8000);
        if (tpl_needs_weather(tpl)) (void)netdata_weather_fetch(s_cfg.city);
    }

    (void)screen_show(tpl);

    /* R1.4.3-15：定时唤醒的看板重绘完成 → 立即允许回睡（非定时唤醒是空操作）。 */
    power_auto_work_done();

    s_busy = false;
    s_task = NULL;
    vTaskDelete(NULL);
}

int screen_apply_async(int tpl)
{
    if (s_busy) return -1;
    s_busy = true;
    if (xTaskCreate(screen_task, "screen", 8192, (void *)(intptr_t)tpl, 4, &s_task) != pdPASS) {
        s_busy = false;
        s_task = NULL;
        return -1;
    }
    return 0;
}

void screen_boot(void)
{
    if (!s_cfg.auto_on) return;
    const int tpl = (s_cfg.tpl == UI_TPL_NONE) ? UI_TPL_CAL_PORT : s_cfg.tpl;
    (void)screen_apply_async(tpl);
}
