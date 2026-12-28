#include "power.h"
#include "board_variant.h"
#include "status_led.h"
#include "epd_drv.h"
#include "netif_ap.h"     /* netif_shutdown_before_sleep() */
#include "settings.h"

#include "driver/gpio.h"
#include "esp_adc/adc_oneshot.h"
#include "esp_attr.h"
#include "esp_rom_sys.h"
#include "esp_rtc_time.h"
#include "esp_sleep.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "esp_wifi.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include <stdio.h>   /* snprintf：冷启动判据的诊断行 */

static const char *TAG = "power";

#define AUTO_WAKE_WINDOW_S 180   /* 定时唤醒后等人的窗口（秒） */

/* R1.4.3-17：下一次自动刷新的 RTC 时刻（µs，深睡期间 RTC 时钟不停，跨睡保留）。
   按键唤醒只是「看一眼」，不能把节奏重置 —— 回睡时按剩余档期补回去。
   否则每次手动唤醒都会把下一次刷新整体顺延一个唤醒窗口。 */
RTC_DATA_ATTR static uint64_t s_next_refresh_us;
static uint64_t s_keep_remaining_us;   /* 本次启动要补给下一次睡眠的剩余档期 */

/* Issue #15：软重启标记（RTC 内存跨深睡保留）。power_restart() 写入 32 位魔数，
   app_main 在判完唤醒源后立刻取走并清零 —— 软重启的醒来绝不能被当成定时唤醒
   （否则 auto_wake 套 180 s 窗口、自动切图、刷完立即回睡全都会误触发）。 */
#define SOFT_RESTART_MAGIC 0x4D4F494EU   /* 'MOIN' */
RTC_DATA_ATTR static uint32_t s_soft_restart_magic;

/* 电池分压 1M:1M => Vbat = Vpin * (1M+1M)/1M = Vpin * 2.0（比值与 100k:100k 相同）。
   ⚠️ 分压比是板级硬件事实：换板 / 改电阻必须同步改这里，否则电量整体偏移。
   ⚠️ 1M 高阻源（≈500k 输出阻抗）会让 ADC 读数偏低：ADC 端建议并联 100nF 到地，
      并在换板后按实测复核 BAT_FULLSCALE_MV。 */
#define BAT_DIV_NUM        200
#define BAT_DIV_DEN        100
#define BAT_ADC_MAX        4095
#define BAT_FULLSCALE_MV   3100   /* 12dB 满量程，按板实测标定（换分压后建议复核） */
/* 未连接判定：单节锂电物理范围 + 采样极差（见 power_battery_mv）。
   R1.3.4：改为「一次调用内多次采样」，见函数注释。 */
#define BAT_MV_MIN         2400
#define BAT_MV_MAX         4600
#define BAT_SAMPLES        12     /* 每次调用的采样点数（中位数抗单个坏点） */
#define BAT_SPREAD_MAX     500    /* mV：max-min 超过即判悬空（真实电池毫秒级不会跳这么多） */

static adc_oneshot_unit_handle_t s_adc;
static TickType_t s_last_activity;
static bool s_auto_wake = false;

/* R1.4.1：长阻塞操作计数（整屏刷新 / 清残影）。>0 时一律不判空闲超时。
   起因：一次刷新 10~40 s，而 frame_task 要等刷完才 power_activity()；
   用户把超时设成 1 分钟时，刷屏中途就可能被判「空闲」直接关机断电，
   屏正好停在半帧。这类操作必须自己把自己「钉住」。 */
static volatile int s_busy = 0;

#if MOINK_HAS_SELF_LOCK
/* R1.3.6 供电来源判定。RTC 内存跨深睡与软件复位存活、只有真断电才丢 ——
   正好用来区分「冷启动」与「运行中重启」。 */
#define LOCK_MAGIC        0x4D4F494EUL   /* "MOIN" */
/* 阈值 4.5 V：单节锂电满电 4.2 V，留 0.3 V 余量（4.6~4.8 V 的劣质电源也判得出）。
   电池带载通常 3.9~4.1 V，正常顶不到。 */
#define USB_MV_THRESHOLD  4500
#define USB_POLL_US       200000
#define USB_HITS_NEED     3              /* 连续 3 次（600 ms）才认，防单点噪声 */

RTC_DATA_ATTR static uint32_t s_lock_magic;
RTC_DATA_ATTR static uint8_t  s_lock_want;   /* 1 = 电池自锁，0 = USB 不自锁 */
static bool     s_usb_pwr = false;
#if MOINK_FPC_OLD
static uint8_t  s_usb_hits;
static esp_timer_handle_t s_usb_timer;

/* R1.4.2-11（A）：冷启动按键「补锁」监听（仅 FPC 老排线需要）。
   冷启动只采样一次 20 ms 太薄：板上电容能让设备多活一两百毫秒，跑到判据时
   手指可能还在按下行程里 / 已经松开，一次没读到低就永久定性成「USB 供电」，
   松手即断电 —— 用户看到的就是「必须一直按住开关」。
   现在：初始窗口放宽到 100 ms，并且启动后继续每 20 ms 巡一次候选脚，
   任何时刻读到低就立刻补锁。首启（还没配置）窗口给到 30 s。 */
#define KEY_WATCH_US        20000
#define KEY_WATCH_USB_US    10000000LL      /* 非首启：10 s */
#define KEY_WATCH_SETUP_US  30000000LL      /* 首启：30 s，留给用户反复按 */
static uint8_t  s_key_cand[4];
static int      s_key_nc;
static esp_timer_handle_t s_key_timer;
static int64_t  s_key_deadline;
#endif /* MOINK_FPC_OLD */

/* R1.2.2：唤醒脚与电池 ADC 脚改为运行时从 settings_pins() 取。
   ADC 通道与引脚在 ESP32-C3 上固定绑定：GPIO0..4 = ADC1_CH0..CH4。 */

#endif /* MOINK_HAS_SELF_LOCK */

static uint8_t s_wake_pin = 5;
static adc_channel_t s_adc_ch = ADC_CHANNEL_0;

/* 电池 ADC：只用 ADC1（ADC2 与 WiFi 共用，不可用），通道随引脚。
   幂等 —— power_lock_boot() 可能在 power_init() 之前就要读电压。 */
static void power_adc_init(void)
{
    if (s_adc != NULL) return;

    const pin_cfg_t *p = settings_pins();
    s_adc_ch = (adc_channel_t)p->v[PIN_IDX_ADC];

    adc_oneshot_unit_init_cfg_t u = {
        .unit_id = ADC_UNIT_1,
        .ulp_mode = ADC_ULP_MODE_DISABLE,
    };
    ESP_ERROR_CHECK(adc_oneshot_new_unit(&u, &s_adc));
    adc_oneshot_chan_cfg_t c = {
        .atten = ADC_ATTEN_DB_12,
        .bitwidth = ADC_BITWIDTH_12,
    };
    ESP_ERROR_CHECK(adc_oneshot_config_channel(s_adc, s_adc_ch, &c));
}

void power_init(void)
{
    const pin_cfg_t *p = settings_pins();
    s_wake_pin = p->v[PIN_IDX_WAKE];

    gpio_config_t btn = {
        .pin_bit_mask = 1ULL << s_wake_pin,
        .mode = GPIO_MODE_INPUT,
        .pull_up_en = GPIO_PULLUP_ENABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_DISABLE,
    };
    ESP_ERROR_CHECK(gpio_config(&btn));

    power_adc_init();

    ESP_LOGI(TAG, "wake btn GPIO%u, battery ADC GPIO%u (ADC1_CH%d)",
             s_wake_pin, p->v[PIN_IDX_ADC], (int)s_adc_ch);

    power_activity();
}

void power_activity(void)
{
    s_last_activity = xTaskGetTickCount();
    status_led_activity();      /* 新整合板系统 LED：有活动即闪烁；其它硬件空操作 */
}

void power_set_auto_wake(bool v) { s_auto_wake = v; }

bool power_take_soft_restart(void)
{
    const bool v = (s_soft_restart_magic == SOFT_RESTART_MAGIC);
    s_soft_restart_magic = 0;   /* 只消费一次，避免影响下一次真定时唤醒 */
    return v;
}

/* R1.4.3-17：按键唤醒时调用 —— 把「原定下一次刷新的剩余档期」算出来，
   回睡时按它挂定时器，节奏就不会被手动唤醒推后。 */
void power_keep_auto_schedule(void)
{
    if (!s_next_refresh_us) return;
    const uint64_t now = esp_rtc_get_time_us();
    uint64_t rem = (s_next_refresh_us > now) ? (s_next_refresh_us - now)
                                             : 60ULL * 1000000ULL;   /* 档期已过：1 分钟后补一次 */
    if (rem < 60ULL * 1000000ULL) rem = 60ULL * 1000000ULL;
    if (rem > 24ULL * 3600ULL * 1000000ULL) rem = 24ULL * 3600ULL * 1000000ULL;
    s_keep_remaining_us = rem;
    ESP_LOGI(TAG, "button wake: keep rhythm, next refresh in %llus",
             (unsigned long long)(rem / 1000000ULL));
}

/* 节奏 / 唤醒间隔被重新设置时调用：旧档期作废，按新值重新计时。 */
void power_schedule_reset(void)
{
    s_keep_remaining_us = 0;
    s_next_refresh_us = 0;
}

void power_auto_work_done(void){
    if (!s_auto_wake) return;            /* 只对定时唤醒生效 */
    const moink_settings_t *s = settings_get();
    uint32_t limit = s->sleep_s;
    if (limit == 0 || limit > AUTO_WAKE_WINDOW_S) limit = AUTO_WAKE_WINDOW_S;
    if (limit == 0) return;              /* 不超时模式永不自动睡 */
    /* 空闲计时直接拨满：下一次 idle_monitor 轮询（1 s 内）就回睡 */
    s_last_activity = xTaskGetTickCount() - pdMS_TO_TICKS(limit * 1000);
    ESP_LOGI(TAG, "auto work done, sleep in ~1s (window %lus)", (unsigned long)limit);
}

uint32_t power_wakeup_causes(void)
{
    return esp_sleep_get_wakeup_causes();
}

void power_busy_begin(void) { s_busy++; }
void power_busy_end(void)   { if (s_busy > 0) s_busy--; }

bool power_should_sleep(void)
{
    if (s_busy) return false;            /* 刷屏/清残影进行中，不许睡 */
    const moink_settings_t *s = settings_get();
    uint32_t limit = s->sleep_s;

    if (s_auto_wake) {
        /* 定时醒来：用短窗口等人，除非用户设了更短的空闲超时。 */
        if (limit == 0 || limit > AUTO_WAKE_WINDOW_S) limit = AUTO_WAKE_WINDOW_S;
    }
    if (limit == 0) return false;

    TickType_t idle = xTaskGetTickCount() - s_last_activity;
    return idle >= pdMS_TO_TICKS(limit * 1000);
}

void power_enter_deep_sleep(void)
{
    netif_shutdown_before_sleep();   /* 先撤 NAPT，再停 WiFi */
    esp_wifi_stop();
    epd_panel_deep_sleep();

    /* 唤醒键：内部上拉、按钮接 GND，低电平唤醒（RTC 域 GPIO0..5）。 */
    gpio_pullup_en((gpio_num_t)s_wake_pin);
    gpio_pulldown_dis((gpio_num_t)s_wake_pin);
    gpio_set_direction((gpio_num_t)s_wake_pin, GPIO_MODE_INPUT);
    ESP_ERROR_CHECK(esp_sleep_enable_gpio_wakeup_on_hp_periph_powerdown(
        1ULL << s_wake_pin, ESP_GPIO_WAKEUP_GPIO_LOW));

#if MOINK_HAS_SELF_LOCK
    /* 自锁脚：按当前电源状态锁存电平（R1.3.6）。
       USB 供电（未自锁）时必须锁「低」—— 若照旧无条件锁高，深睡期间插着线就会
       一直 5 V 倒灌电池，而芯片睡着时没有能力发现（C3 的 ULP 访问不到 SAR ADC）。 */
    gpio_hold_dis((gpio_num_t)MOINK_PIN_SELF_LOCK);
    gpio_set_direction((gpio_num_t)MOINK_PIN_SELF_LOCK, GPIO_MODE_OUTPUT);
    gpio_set_level((gpio_num_t)MOINK_PIN_SELF_LOCK, s_lock_want ? 1 : 0);
    gpio_hold_en((gpio_num_t)MOINK_PIN_SELF_LOCK);
    gpio_deep_sleep_hold_en();
#else
    /* 无自锁硬件：深睡前熄灭系统 LED（有 LED 的只有新整合板） */
    status_led_off();
#endif

    /* 超时动作 = 关机时不设定时唤醒：无自锁电路会退回深睡（见
       power_self_lock_off），若仍按 wake_s 挂定时器，「关机」会变成
       「定时开机」。只有「休眠」动作才需要定时唤醒。 */
    uint32_t wake_s = (settings_get()->timeout_action == SETT_ACTION_SLEEP)
                      ? settings_get()->wake_s : 0;
    uint32_t armed_s = wake_s;
    if (wake_s > 0) {
        uint64_t arm_us = (uint64_t)wake_s * 1000000ULL;
        /* R1.4.3-17：按键唤醒打岔过 → 按「原档期剩余」睡，节奏不重置。 */
        if (s_keep_remaining_us) {
            arm_us = s_keep_remaining_us;
            s_keep_remaining_us = 0;
        }
        armed_s = (uint32_t)(arm_us / 1000000ULL);
        s_next_refresh_us = esp_rtc_get_time_us() + arm_us;
        esp_sleep_enable_timer_wakeup(arm_us);
    } else {
        s_next_refresh_us = 0;           /* 没有定时链：档期一并作废 */
    }

#if MOINK_HAS_SELF_LOCK
    ESP_LOGI(TAG, "deep sleep (hw=%s, btn GPIO%u low, timer %lus, self-lock GPIO%d held=%d)",
             MOINK_HW_ID, s_wake_pin, (unsigned long)armed_s,
             MOINK_PIN_SELF_LOCK, s_lock_want ? 1 : 0);
#else
    ESP_LOGI(TAG, "deep sleep (hw=%s, btn GPIO%u low, timer %lus)",
             MOINK_HW_ID, s_wake_pin, (unsigned long)armed_s);
#endif
    vTaskDelay(pdMS_TO_TICKS(200));
    esp_deep_sleep_start();
}

#if MOINK_HAS_SELF_LOCK
void power_self_lock_off(void)
{
    ESP_LOGW(TAG, "timeout action = off: release self-lock GPIO%d", MOINK_PIN_SELF_LOCK);

    /* 自锁 = MOS 一键开机：GPIO2 输出高 → MOS 导通维持供电，拉低即断电。
       有自锁电路时约 100 ms 内失电，下面的代码不会执行到。
       深睡唤醒后 hold 可能仍生效，必须先解除，否则 set_level 静默无效。 */
    gpio_hold_dis((gpio_num_t)MOINK_PIN_SELF_LOCK);
    gpio_set_direction((gpio_num_t)MOINK_PIN_SELF_LOCK, GPIO_MODE_OUTPUT);
    gpio_set_level((gpio_num_t)MOINK_PIN_SELF_LOCK, 0);
    s_lock_want = 0;
    s_usb_pwr   = true;

    /* 无自锁电路（USB 供电 / 未装 MOS）时拉低无效：1 s 后退回深睡，
       避免设备一直空转耗电（此时 hold 会锁住低电平，MOS 若存在仍保持关断）。 */
    vTaskDelay(pdMS_TO_TICKS(1000));
    ESP_LOGW(TAG, "self-lock low did not cut power (no self-lock circuit?), "
                  "fallback to deep sleep");
    power_enter_deep_sleep();
}

#else  /* 无自锁硬件：没有「关机」动作，兜底按深睡处理 */
void power_self_lock_off(void)
{
    ESP_LOGW(TAG, "self-lock off requested on no-lock hw=%s -> deep sleep", MOINK_HW_ID);
    power_enter_deep_sleep();
}
#endif

/* ★ 2026-11-17：软重启绝不能再用 esp_restart()。
   系统复位会把数字域整体复位，自锁脚 GPIO2 的输出寄存器清零 → MOS 断开 →
   电池供电的设备当场失电，"重启"变成"关机"，自锁自然也就没了（表现为
   「网页点应用并重启后设备关机」）。
   深睡时 pad 电平由 LP 域保持，因此用「锁存自锁电平 + 深睡 + 定时唤醒」模拟
   一次复位：唤醒后 reset reason = DEEPSLEEP、RTC 内存里的 s_lock_want 完好，
   power_lock_boot() 走深睡分支，自锁不丢，其余初始化与冷启动完全一致。 */
#if MOINK_HAS_SELF_LOCK
void power_restart(void)
{
    ESP_LOGW(TAG, "soft restart via deep sleep (self_lock=%d)", s_lock_want);

    /* 其他唤醒源先清掉：按键 GPIO 唤醒若还挂着，理论上不会触发（键没按），
       但复位语义上应当干净。 */
    esp_sleep_disable_wakeup_source(ESP_SLEEP_WAKEUP_ALL);

    /* 顺序同 power_enter_deep_sleep：先写电平，再 hold。 */
    gpio_hold_dis((gpio_num_t)MOINK_PIN_SELF_LOCK);
    gpio_set_direction((gpio_num_t)MOINK_PIN_SELF_LOCK, GPIO_MODE_OUTPUT);
    gpio_set_level((gpio_num_t)MOINK_PIN_SELF_LOCK, s_lock_want ? 1 : 0);
    gpio_hold_en((gpio_num_t)MOINK_PIN_SELF_LOCK);
    gpio_deep_sleep_hold_en();

    s_soft_restart_magic = SOFT_RESTART_MAGIC;      /* 醒来后按上电复位处理 */
    esp_sleep_enable_timer_wakeup(100ULL * 1000);   /* 100 ms 后醒来 = 重启 */
    vTaskDelay(pdMS_TO_TICKS(60));                  /* 等日志与 HTTP 应答发完 */
    esp_deep_sleep_start();
}

#else  /* 无自锁硬件：esp_restart 不会切断供电，直接软复位最快 */
void power_restart(void)
{
    ESP_LOGW(TAG, "restart via esp_restart (hw=%s, no self-lock)", MOINK_HW_ID);
    s_soft_restart_magic = SOFT_RESTART_MAGIC;
    status_led_off();
    vTaskDelay(pdMS_TO_TICKS(60));
    esp_restart();
}
#endif

int power_battery_mv(void)
{
    /* R1.3.4（FB-019）：**一次调用内完成全部采样**。
       旧实现要求「跨请求连续 3 次有效」才返回数值，而 /api/info 每次只调本函数一次、
       控制页又只在打开时请求一次 ⇒ 计数器永远到不了 3，首次打开必显示「未连接」，
       必须手动刷新数次才偶发出值（实测复现）。
       新做法：
       1. 连采 BAT_SAMPLES 次，取**中位数**（单个坏点不影响结果）；
       2. 用**极差 max-min** 判悬空：ADC 悬空时读数靠杂散耦合乱漂
          （实测 3.2/3.3/17.6V 交替），极差远大于真实电池；
       3. 中位数越界或极差超限 → 返回 -1（页面显示「未连接」）。
       这样单次 /api/info 即可出稳定电压，页面无需轮询
       （轮询会让 power_activity() 不断续命、永不休眠）。 */
    int v[BAT_SAMPLES];
    int n = 0;

    for (int i = 0; i < BAT_SAMPLES; i++) {
        int raw = 0;
        if (adc_oneshot_read(s_adc, s_adc_ch, &raw) != ESP_OK) continue;
        /* 注意乘法顺序：先除再乘，避免 raw*3100*200 溢出 int */
        v[n++] = raw * BAT_FULLSCALE_MV / BAT_ADC_MAX * BAT_DIV_NUM / BAT_DIV_DEN;
    }
    if (n < 3) return -1;

    /* 插入排序（最多 12 个元素），取中位数与极差 */
    for (int i = 1; i < n; i++) {
        int t = v[i], j = i - 1;
        while (j >= 0 && v[j] > t) { v[j + 1] = v[j]; j--; }
        v[j + 1] = t;
    }
    int med = v[n / 2];
    int spread = v[n - 1] - v[0];

    if (med < BAT_MV_MIN || med > BAT_MV_MAX) return -1;
    if (spread > BAT_SPREAD_MAX) return -1;
    return med;
}


/* ---------------- 供电来源判定 / 自锁（R1.5.0 编译期硬件变体） ---------------- */

#if MOINK_HAS_SELF_LOCK

void power_lock_gpio_init(void)
{
    /* 运行中软重启（深睡 / OTA / 恢复出厂）时，自锁脚可能正被 hold 锁在高电平
       维持供电。此刻绝不能拉低 —— 电池供电会当场掉电。原样保留，交给
       power_lock_boot() 统一收尾；冷启动时 magic 无效，照旧先断开、等判据。 */
    if (s_lock_magic == LOCK_MAGIC) return;

    gpio_config_t c = {
        .pin_bit_mask = 1ULL << MOINK_PIN_SELF_LOCK,
        .mode = GPIO_MODE_OUTPUT,
        .pull_up_en = GPIO_PULLUP_DISABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_DISABLE,
    };
    gpio_config(&c);
    gpio_set_level((gpio_num_t)MOINK_PIN_SELF_LOCK, 0);   /* 先断开，等判据 */
}

/* 拉高自锁脚并同步状态。pin >= 0 时把触发脚写进日志。 */
static void power_key_latch(const char *why, int pin)
{
    s_lock_want = 1;
    s_usb_pwr   = false;
    gpio_hold_dis((gpio_num_t)MOINK_PIN_SELF_LOCK);
    gpio_set_direction((gpio_num_t)MOINK_PIN_SELF_LOCK, GPIO_MODE_OUTPUT);
    gpio_set_level((gpio_num_t)MOINK_PIN_SELF_LOCK, 1);
    if (pin >= 0)
        ESP_LOGE(TAG, "[pwr] self-lock ON (%s, G%d low)", why, pin);
    else
        ESP_LOGE(TAG, "[pwr] self-lock ON (%s)", why);
}

#if MOINK_FPC_OLD
/* FPC 老排线：冷启动只认按键的「补锁」监听。 */
static void key_watch_cb(void *arg)
{
    (void)arg;
    if (s_key_timer == NULL) return;
    if (s_lock_want) { esp_timer_stop(s_key_timer); return; }

    for (int i = 0; i < s_key_nc; i++) {
        if (gpio_get_level((gpio_num_t)s_key_cand[i]) == 0) {
            power_key_latch("late key", s_key_cand[i]);
            esp_timer_stop(s_key_timer);
            return;
        }
    }
    if (esp_timer_get_time() > s_key_deadline) {
        ESP_LOGE(TAG, "[pwr] key watch expired -> stay usb-powered");
        esp_timer_stop(s_key_timer);
    }
}
#endif /* MOINK_FPC_OLD */

bool power_lock_boot(void)
{
    esp_reset_reason_t rr = esp_reset_reason();
    bool fresh = (s_lock_magic != LOCK_MAGIC);
    s_lock_magic = LOCK_MAGIC;

    /* 深睡唤醒：hold 仍锁存着上次的电平，动它会直接改供电状态。 */
    if (!fresh && rr == ESP_RST_DEEPSLEEP) {
        s_usb_pwr = (s_lock_want == 0);
        /* 顺序修正：hold 生效期间写输出寄存器对外无效，因此必须
           「设方向 → 写电平 → 最后解除 hold」。 */
        gpio_set_direction((gpio_num_t)MOINK_PIN_SELF_LOCK, GPIO_MODE_OUTPUT);
        gpio_set_level((gpio_num_t)MOINK_PIN_SELF_LOCK, s_lock_want ? 1 : 0);
        gpio_hold_dis((gpio_num_t)MOINK_PIN_SELF_LOCK);
        gpio_deep_sleep_hold_dis();
        return s_lock_want != 0;
    }
    /* 软件复位 / WDT / OTA：设备本来就在跑，按键是松的，不能用按键判据。 */
    if (!fresh) {
        s_usb_pwr = (s_lock_want == 0);
        gpio_set_direction((gpio_num_t)MOINK_PIN_SELF_LOCK, GPIO_MODE_OUTPUT);
        gpio_set_level((gpio_num_t)MOINK_PIN_SELF_LOCK, s_lock_want ? 1 : 0);
        gpio_hold_dis((gpio_num_t)MOINK_PIN_SELF_LOCK);
        return s_lock_want != 0;
    }

    /* 冷启动 */
#if !MOINK_FPC_OLD
    /* FPC 新排线（CH213K 反向阻断）/ 老整合板：电源通路硬件已处理，直接自锁。 */
    power_key_latch("hw latch", -1);
    return true;
#else
    /* FPC 老排线：冷启动只认按键，不看电压。
       电池能到达 VSYS 的唯一路径是「按键按住」；USB 上电没人按键 ⇒ 判 USB。
       引脚在编译期固定为 MOINK_PIN_WAKE，不再需要多候选脚兜底。 */
    s_key_nc = 1;
    s_key_cand[0] = MOINK_PIN_WAKE;
    gpio_config_t btn = {
        .pin_bit_mask = 1ULL << s_key_cand[0],
        .mode = GPIO_MODE_INPUT,
        .pull_up_en = GPIO_PULLUP_ENABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_DISABLE,
    };
    gpio_config(&btn);
    esp_rom_delay_us(2000);   /* 等内部上拉把脚位拉稳 */

    bool pressed = false;
    int lv = 1;
    for (int tt = 0; tt < 100 && !pressed; tt++) {
        if (gpio_get_level((gpio_num_t)s_key_cand[0]) == 0) {
            lv = 0;
            pressed = true;
        }
        if (!pressed) esp_rom_delay_us(1000);
    }

    ESP_LOGE(TAG, "[pwr] cold key: G%u=%d pressed=%d", (unsigned)s_key_cand[0], lv, (int)pressed);
    s_lock_want = pressed ? 1 : 0;
    s_usb_pwr   = !pressed;
    gpio_set_level((gpio_num_t)MOINK_PIN_SELF_LOCK, pressed ? 1 : 0);

    if (!pressed) {
        const esp_timer_create_args_t ta = {
            .callback = &key_watch_cb,
            .arg = NULL,
            .dispatch_method = ESP_TIMER_TASK,
            .name = "key_watch",
        };
        if (s_key_timer == NULL && esp_timer_create(&ta, &s_key_timer) != ESP_OK)
            s_key_timer = NULL;
        if (s_key_timer != NULL) {
            s_key_deadline = esp_timer_get_time() +
                             (settings_get()->setup_done ? KEY_WATCH_USB_US : KEY_WATCH_SETUP_US);
            esp_timer_stop(s_key_timer);
            esp_timer_start_periodic(s_key_timer, KEY_WATCH_US);
            ESP_LOGE(TAG, "[pwr] key watch %llds (setup_done=%u)",
                     (long long)((s_key_deadline - esp_timer_get_time()) / 1000000),
                     (unsigned)settings_get()->setup_done);
        }
    }
    return pressed;
#endif
}

void power_lock_release(void)
{
    if (s_lock_want == 0) return;
    gpio_hold_dis((gpio_num_t)MOINK_PIN_SELF_LOCK);
    gpio_set_direction((gpio_num_t)MOINK_PIN_SELF_LOCK, GPIO_MODE_OUTPUT);
    gpio_set_level((gpio_num_t)MOINK_PIN_SELF_LOCK, 0);
    s_lock_want = 0;
    s_usb_pwr   = true;
}

bool power_self_locked(void) { return s_lock_want != 0; }
bool power_usb_powered(void) { return s_usb_pwr; }

int power_vsys_mv(void)
{
    if (s_adc == NULL) return -1;
    int raw = 0;
    if (adc_oneshot_read(s_adc, s_adc_ch, &raw) != ESP_OK) return -1;
    return raw * BAT_FULLSCALE_MV / BAT_ADC_MAX * BAT_DIV_NUM / BAT_DIV_DEN;
}

#if MOINK_FPC_OLD
/* 只在自锁态（电池供电）才查；只有 FPC 老排线没有硬件反向阻断，插 USB 只能靠
   ADC 发现后主动释放自锁，否则会倒灌电池。 */
static void usb_poll_cb(void *arg)
{
    (void)arg;
    if (s_lock_want == 0) {
        s_usb_hits = 0;
        return;
    }
    int mv = power_vsys_mv();
    if (mv < 0) return;
    if (mv > USB_MV_THRESHOLD) {
        if (++s_usb_hits >= USB_HITS_NEED) {
            s_usb_hits = 0;
            power_lock_release();
            ESP_LOGE(TAG, "[pwr] USB %d mV, release self-lock", mv);
        }
    } else {
        s_usb_hits = 0;
    }
}
#endif

void power_usb_monitor_start(void)
{
#if MOINK_FPC_OLD
    if (s_usb_timer != NULL) return;
    esp_timer_create_args_t a = {
        .callback = usb_poll_cb,
        .name     = "usb_poll",
    };
    if (esp_timer_create(&a, &s_usb_timer) != ESP_OK) {
        ESP_LOGE(TAG, "[pwr] usb timer create failed");
        return;
    }
    esp_timer_start_periodic(s_usb_timer, USB_POLL_US);
#else
    /* 其它硬件没有倒灌路径：不建 200 ms 轮询定时器（不额外耗电/不误断电池） */
#endif
}

#else /* !MOINK_HAS_SELF_LOCK —— 飞线版 / 新整合板 */

void power_lock_gpio_init(void)
{
#if MOINK_HAS_SYSTEM_LED
    status_led_init();          /* 新整合板：GPIO2 系统 LED（开机闪 2 下，空闲灭） */
#endif
}

bool power_lock_boot(void)
{
    /* 没有自锁电路：上电即在运行，无需供电判据 */
    return false;
}

void power_lock_release(void) {}
bool power_self_locked(void) { return false; }
bool power_usb_powered(void) { return false; }

int power_vsys_mv(void) { return -1; }

void power_usb_monitor_start(void) {}

#endif /* MOINK_HAS_SELF_LOCK */
