#ifndef ACTIONS_H
#define ACTIONS_H

#include <stdint.h>
#include <stdbool.h>

/*
 * 设备动作层（Issue #21 阶段一：从 main.c 抽出的「固件动作」）
 *
 * 职责：把「设备自己会做的事」集中在一处 ——
 *   · 上传帧刷屏任务（frame_task）
 *   · UI 事件串行执行任务（display_task：按键 / 页面按钮 / 定时唤醒的切图动作）
 *   · 按键识别（button_task：单击唤醒 / 双击切图 / 长按 20 s 恢复出厂）
 *   · 空闲回睡 / 超时关机（idle_monitor_task）
 *   · 轮播动作本身（carousel_show / carousel_next）
 *
 * 边界：
 *   只依赖 settings / store / frame / net_fetch / power / status_led；
 *   **不 include httpd**，HTTP 层只能通过 actions_post_*() 投事件，不能直接刷屏。
 *
 * 唤醒来源也归这里：深睡唤醒每次都会重跑 app_main，来源在一次启动内不变，
 * 由 actions_set_wake() 记录一次，动作层与 /api/info 都读同一份，避免多处判断分叉。
 */

/* 本次启动的唤醒来源（等价于旧 main.c 的 wake_src_t）。 */
typedef enum {
    ACT_WAKE_POWER_ON = 0,   /* 上电 / 复位 / OTA 重启：并非从深睡醒来 */
    ACT_WAKE_BUTTON,         /* 按键（GPIO）唤醒 */
    ACT_WAKE_TIMER,          /* RTC 定时自动唤醒 */
    ACT_WAKE_OTHER,          /* 其他唤醒源（预留） */
} act_wake_t;

/* app_main 拿到 power_wakeup_causes() 并判完软重启后调用一次；
   bits 传 0 即按「上电 / 复位」处理（软重启走这条）。 */
void       actions_set_wake(uint32_t sleep_bits);
act_wake_t actions_wake(void);
uint32_t   actions_wake_bits(void);
const char *actions_wake_name(void);       /* "power_on" / "button" / "timer" / "other" */

/* 建 UI 事件队列。必须在任何 actions_start_*() 之前调用；失败返回 false
   （任务仍会起，但 display_task 收到空队列会自行退出 —— 与旧行为一致）。 */
bool actions_queue_init(void);

/* 投递事件。成功返回 true；队列未建或已满返回 false（事件被丢弃）。 */
bool actions_post_next(void);
bool actions_post_show(int slot);

/* 起任务。启动时机与旧 main.c 完全一致（按键最早，display 最后）。 */
void actions_start_button_task(void);
void actions_start_frame_task(void);
void actions_start_idle_task(void);
void actions_start_display_task(void);

#endif /* ACTIONS_H */
