/*
 * 设备动作层实现（Issue #21 阶段一）
 *
 * 本文件是从 main.c 原样搬出的「固件动作」：任务、轮播动作、按键识别、空闲回睡，
 * 以及本次启动的唤醒来源记录。搬运时保持行为逐条一致（R1.5.1 基线）：
 *   · 按键语义：单击只唤醒 / 双击切图 / 长按 20 s 恢复出厂；
 *   · 定时唤醒自动切图完成后立刻允许回睡（power_auto_work_done）；
 *   · 老排线（MOINK_FPC_OLD）电池供电下禁止深睡，超时直接释放自锁关机；
 *   · 刷屏前先 power_activity()，避免刚起手就撞上空闲深睡。
 * 唯一的变化是模块边界：HTTP 层不再直接刷屏，只能 actions_post_*() 投事件。
 */
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>

#include "driver/gpio.h"
#include "esp_log.h"
#include "esp_sleep.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"

#include "actions.h"
#include "board_variant.h"
#include "frame.h"
#include "net_fetch.h"
#include "power.h"
#include "settings.h"
#include "status_led.h"
#include "store.h"

static const char *TAG = "actions";

#define HOLD_RESET_S    20         /* 长按恢复出厂（R1.3.2：5 s -> 20 s） */

/* ---------------- 按键识别参数（R1.3.2） ----------------
   BTN_SAMPLE_MS 采样周期；BTN_DEBOUNCE_N 次一致才认电平变化（60 ms 消抖）。
   BTN_DOUBLE_MS 双击第二击的间隔上限；BTN_WAKE_ARM_MS 唤醒宽限窗口（见 button_task）。 */
#define BTN_SAMPLE_MS     20
#define BTN_DEBOUNCE_N    3
#define BTN_DOUBLE_MS     400
#define BTN_WAKE_ARM_MS   1500     /* 唤醒后补认双击的窗口（R1.3.2：2.5 s -> 1.5 s） */
#define UI_QUEUE_LEN      4

/* ---------------- 本次启动的唤醒来源（R1.3.2） ---------------- */
static act_wake_t s_wake_src  = ACT_WAKE_POWER_ON;
static uint32_t   s_wake_bits = 0;

/* 位图 -> 单一来源。两源同时命中时按键优先：用户在场，按键语义更该生效。 */
static act_wake_t wake_from_bits(uint32_t bits)
{
    if (bits & (1u << ESP_SLEEP_WAKEUP_GPIO))  return ACT_WAKE_BUTTON;
    if (bits & (1u << ESP_SLEEP_WAKEUP_TIMER)) return ACT_WAKE_TIMER;
    if (bits == 0)                             return ACT_WAKE_POWER_ON;
    return ACT_WAKE_OTHER;
}

void actions_set_wake(uint32_t sleep_bits)
{
    s_wake_bits = sleep_bits;
    s_wake_src  = wake_from_bits(sleep_bits);
}

act_wake_t actions_wake(void)       { return s_wake_src; }
uint32_t   actions_wake_bits(void)  { return s_wake_bits; }

const char *actions_wake_name(void)
{
    switch (s_wake_src) {
    case ACT_WAKE_BUTTON: return "button";
    case ACT_WAKE_TIMER:  return "timer";
    case ACT_WAKE_OTHER:  return "other";
    default:              return "power_on";
    }
}

/* ---------------- 显示事件队列（R1.3.2） ----------------
   按键等触发源只负责「投事件」，刷屏统一由 display_task 串行执行。
   这样按键采样不会被 2~4 s 的整屏刷新阻塞（长按计时才准），
   后续新增其它刷屏触发源（定时轮播、页面按钮、传感器等）
   也只需 actions_post_next() 一个事件，不必碰按键逻辑。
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

bool actions_queue_init(void)
{
    s_ui_q = xQueueCreate(UI_QUEUE_LEN, sizeof(ui_msg_t));
    if (s_ui_q == NULL) {
        ESP_LOGE(TAG, "ui queue create failed");
        return false;
    }
    return true;
}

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

bool actions_post_next(void)          { return ui_post_msg(UI_EV_CAROUSEL_NEXT, -1); }
bool actions_post_show(int slot)      { return ui_post_msg(UI_EV_CAROUSEL_SHOW, slot); }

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

void actions_start_frame_task(void)
{
    xTaskCreate(frame_task, "frame", 4096, NULL, 5, NULL);
}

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
#if MOINK_FPC_OLD
        /* FPC 老排线：电池供电下禁止休眠（休眠中插 USB 无法发现倒灌）→ 按关机处理 */
        bool no_sleep = power_self_locked();
#else
        bool no_sleep = false;
#endif

        /* 超时动作：有自锁硬件可选关机（释放自锁断电）；无自锁硬件恒为休眠。
           两条路径都不返回。 */
        if (st->timeout_action == SETT_ACTION_OFF || no_sleep) {
            power_self_lock_off();
        }
        power_enter_deep_sleep();
    }
}

void actions_start_idle_task(void)
{
    xTaskCreate(idle_monitor_task, "idle_mon", 3072, NULL, 4, NULL);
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
        if (m.ev == UI_EV_CAROUSEL_NEXT && s_wake_src == ACT_WAKE_TIMER)
            power_auto_work_done();
    }
}

void actions_start_display_task(void)
{
    /* R1.4.0：display_task 现在可能直接跑远程取图（HTTP 客户端 + 帧校验），
       4 KB 栈不够，提到 6 KB。 */
    xTaskCreate(display_task, "display", 6144, NULL, 4, NULL);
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

    const bool woken_by_btn = (s_wake_src == ACT_WAKE_BUTTON);
    bool wake_armed = woken_by_btn && (stable != 0);
    TickType_t wake_deadline = xTaskGetTickCount() + pdMS_TO_TICKS(BTN_WAKE_ARM_MS);
    if (woken_by_btn) {
        ESP_LOGI(TAG, "btn: woken by key, level %s",
                 stable == 0 ? "low(held)" : "high(released)");
        status_led_key_flash();   /* 深睡唤醒那一击也闪一下，按键任务启动前就能看到 */
    }

    for (;;) {
        vTaskDelay(pdMS_TO_TICKS(BTN_SAMPLE_MS));
        TickType_t now = xTaskGetTickCount();
        status_led_key_tick();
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
                status_led_key_flash();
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

void actions_start_button_task(void)
{
    /* 按键识别尽早启动（上电后约 0.3 s）：双击的第二击才来得及被采样到。
       本任务只投事件、不刷屏，display_task 就绪前投来的事件先在队列里排着。 */
    xTaskCreate(button_task, "button", 3072, NULL, 6, NULL);
}
