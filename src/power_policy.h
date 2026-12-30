#ifndef POWER_POLICY_H
#define POWER_POLICY_H

/*
 * 省电策略（Issue #21 阶段一）
 *
 * 边界：
 *   power.c 管「深睡 / 唤醒源 / 自锁 / 电池 ADC」这些**硬动作**；
 *   power_policy.c 管「C3 自己怎么省电」这些**策略**：CPU 频率（DFS）、
 *   自动 light sleep、WiFi 省电模式（modem sleep）。两者分开，避免 power.c
 *   继续膨胀成什么都装的文件。
 *
 * 编译期开关：
 *   CONFIG_PM_ENABLE 未开时，本模块全部降级为空操作，只打一条日志 ——
 *   老配置（sdkconfig 未开 PM）仍可原样编译、原样运行。
 */

/* app_main 里 WiFi 起来之前调用一次：按编译期配置下发 CPU DFS / light sleep。 */
void power_policy_boot(void);

/* netif_ap_init() 之后调一次：WiFi 已启动，显式设定 modem sleep 策略。
   必须在 esp_wifi_start() 之后，否则返回 ESP_ERR_WIFI_NOT_STARTED。 */
void power_policy_wifi_started(void);

/* 当前生效的省电状态（供日志/诊断用，1 = 已生效）。 */
int power_policy_dfs_active(void);
int power_policy_wifi_ps_active(void);

#endif /* POWER_POLICY_H */
