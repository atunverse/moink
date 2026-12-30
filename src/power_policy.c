/*
 * 省电策略实现（Issue #21 阶段一）
 *
 * 三件事，全部是「C3 自身」的省电开关，不含深睡（那是 power.c 的活）：
 *   1. CPU DFS：空闲降频到 80 MHz，有活再上 160 MHz；
 *   2. 自动 light sleep：所有任务空转时进 light sleep（**默认关闭**，见下）；
 *   3. WiFi modem sleep：显式设为 WIFI_PS_MIN_MODEM，不再依赖 IDF 默认值。
 *
 * ★ 为什么自动 light sleep 默认关闭：
 *   本项目有「USB-Serial-JTAG 控制台日志」「200 ms USB 防倒灌轮询（老排线）」
 *   「20 ms 按键采样」三条对时序敏感的通路，light sleep 会在空转间隙关掉
 *   部分域，需在真机上逐条验证唤醒延迟与日志完整性后才允许默认打开。
 *   打开方式：把下面 MOINK_PM_LIGHT_SLEEP 改成 1，并在 sdkconfig 里同时开
 *   CONFIG_FREERTOS_USE_TICKLESS_IDLE=y，然后按 docs/方案-驱动移植评估与模块化
 *   省电路线.md 的真机验证清单跑一遍。
 */
#include "sdkconfig.h"

#include "esp_err.h"
#include "esp_log.h"

#if CONFIG_PM_ENABLE
#include "esp_pm.h"
#endif

#include "esp_wifi.h"

#include "power_policy.h"

static const char *TAG = "pwrpol";

/* 0 = 只开 DFS（本阶段默认，风险最低）；1 = 再开自动 light sleep（需真机验证）。 */
#define MOINK_PM_LIGHT_SLEEP   0

/* CPU 频率档：C3 只有 80 / 160 MHz 两档，写死不用配置项。 */
#define MOINK_CPU_MAX_MHZ      160
#define MOINK_CPU_MIN_MHZ      80

static int s_dfs_active = 0;
static int s_wifi_ps_active = 0;

int power_policy_dfs_active(void)     { return s_dfs_active; }
int power_policy_wifi_ps_active(void) { return s_wifi_ps_active; }

void power_policy_boot(void)
{
#if CONFIG_PM_ENABLE
    esp_pm_config_t cfg = {
        .max_freq_mhz = MOINK_CPU_MAX_MHZ,
        .min_freq_mhz = MOINK_CPU_MIN_MHZ,
        .light_sleep_enable = (MOINK_PM_LIGHT_SLEEP != 0),
    };
    esp_err_t err = esp_pm_configure(&cfg);
    if (err == ESP_OK) {
        s_dfs_active = 1;
        /* 用 ESP_LOGE 打：本工程日志默认级别是 ERROR（见 sdkconfig.moink），
           [hw]/[heap]/[pwr] 这批开机动线全部走 E，省电状态必须同样可见，
           否则现场插上 USB 串口看不到 PM 到底开没开。 */
        ESP_LOGE(TAG, "[pm] dfs %d/%d MHz light_sleep=%d",
                 MOINK_CPU_MIN_MHZ, MOINK_CPU_MAX_MHZ, MOINK_PM_LIGHT_SLEEP);
    } else {
        ESP_LOGE(TAG, "[pm] configure FAILED (%s), cpu stays %d MHz",
                 esp_err_to_name(err), MOINK_CPU_MAX_MHZ);
    }
#else
    /* 编译期没开 PM：esp_pm_configure() 不存在，CPU 恒定 160 MHz。
       要省电就把 sdkconfig.moink + sdkconfig.defaults 的 CONFIG_PM_ENABLE 打开
       （两份必须一起改，见 AGENT-GUIDE 与 sdkconfig.defaults 顶部说明）。 */
    ESP_LOGE(TAG, "[pm] CONFIG_PM_ENABLE off, cpu %d MHz", MOINK_CPU_MAX_MHZ);
#endif
}

void power_policy_wifi_started(void)
{
    /* MIN_MODEM：只在 DTIM 窗口醒来收 beacon，是「还能及时响应页面」与「省电」
       的折中档；MAX_MODEM 更省但页面请求会明显变慢，不适合本项目的交互式控制页。 */
    esp_err_t err = esp_wifi_set_ps(WIFI_PS_MIN_MODEM);
    if (err == ESP_OK) {
        s_wifi_ps_active = 1;
        ESP_LOGE(TAG, "[wifi] ps = min_modem");
    } else {
        ESP_LOGE(TAG, "[wifi] set ps FAILED (%s)", esp_err_to_name(err));
    }
}
