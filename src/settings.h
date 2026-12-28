#ifndef MOINK_SETTINGS_H
#define MOINK_SETTINGS_H

#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>
#include "esp_err.h"

/*
 * 持久化设置（NVS 命名空间 "moink"）。页面所有画面参数（风格 / 强度 / 文字 /
 * 旋转…）都留在手机 localStorage，固件只存会影响「传输与电源」的这几项。
 *
 * ★ R1.2.2：升级**不再强制重置设置** —— 只清理本版已废弃的键
 * （settings_reset_for_upgrade()），屏型 / 功率 / GPIO 接法 / 休眠 / 唤醒 /
 * 热点凭据全部原样保留。读取时仍不做「历史值归一」，越界值一律回落默认档。
 *
 * ★ R1.5.0：GPIO 不再运行时选择 —— 硬件版本在编译期固定（见 board_variant.h），
 *   引脚表 / 自锁 / 排线老新 / 系统 LED 都由固件变体决定，页面不再提供设置。
 */

#define SETT_SSID_MAX 33
#define SETT_PASS_MAX 65

/* ---------------- 远程图槽（R1.4.0） ----------------
 *
 * 设备定时唤醒后，可以不走本地 8 槽，而是从 HTTP 目录 / WebDAV 拉一张 .bin
 * 直接刷屏（零 flash 写）。两种模式：
 *
 *   SETT_REMOTE_URL  remote_url 直接指向一个 .bin（最简单）
 *   SETT_REMOTE_MF   remote_url 指向目录，读其中的 moink.mf 清单逐张轮播
 *
 * 只支持 http://（v1 不做 TLS：+80~110 KB flash 与握手 RAM，C3 不划算）。
 * 上传（页面「存到远程」）要求服务端支持 PUT —— 即 WebDAV 类服务。
 */
#define SETT_URL_MAX    193
#define SETT_USER_MAX   65
#define SETT_RPASS_MAX  65

#define SETT_REMOTE_OFF 0   /* 关闭（默认，升级后行为与旧固件一致） */
#define SETT_REMOTE_URL 1   /* 单张 .bin */
#define SETT_REMOTE_MF  2   /* 目录 + moink.mf 清单 */

/* ---------------- 多 WiFi 记忆（R1.3.5） ----------------
 *
 * 设备最多记住 SETT_WIFI_MAX 个上游 WiFi。唤醒/开机时按
 * 「上次连上的优先，其余按保存顺序」依次尝试，任一成功即停。
 * 整块以 blob 存 NVS（键 "wlist"，784 B）+ 一个 u8 计数（键 "wn"），
 * 避免 16 个键的读写循环；与既有逐键设置互不干扰。
 *
 * sett_wifi_t 必须是纯 char 数组（无 padding），才能整块 memcpy 进 blob。
 * 改字段请同步确认 sizeof(sett_wifi_t) == SETT_SSID_MAX + SETT_PASS_MAX。
 */
#define SETT_WIFI_MAX 8

typedef struct {
    char ssid[SETT_SSID_MAX];
    char pass[SETT_PASS_MAX];
} sett_wifi_t;


/* 休眠时长档位（秒）。0 = 不休眠。 */
#define SETT_SLEEP_OFF    0
#define SETT_SLEEP_1MIN   60
#define SETT_SLEEP_3MIN   180
#define SETT_SLEEP_5MIN   300

/* 定时自动唤醒档位（秒）。0 = 关闭。 */
#define SETT_WAKE_OFF     0
#define SETT_WAKE_1H      3600
#define SETT_WAKE_12H     43200
#define SETT_WAKE_1D      86400

/* 超时动作（R1.3.3）：空闲达到「超时」时长后执行什么。
   R1.5.0：没有自锁电路的硬件（飞线版 / 新整合板）只允许 SLEEP；固件会把旧 NVS
   里的 OFF 强制改成 SLEEP，页面也不提供「关机」选项。 */
#define SETT_ACTION_SLEEP 0   /* 进入深睡（可配自动唤醒） */
#define SETT_ACTION_OFF   1   /* 释放自锁断电（仅 MOINK_HAS_SELF_LOCK 硬件） */


/* WiFi 发射功率档位。高 = 18dBm；中 = 10dBm；低 = 8.5dBm（R1.3.3 起为默认档）。 */
#define SETT_WIFI_PWR_HIGH  0
#define SETT_WIFI_PWR_MID   1
#define SETT_WIFI_PWR_LOW   2

/* ---------------- 引脚表（编译器固定，R1.5.0） ----------------
 *
 * ESP32-C3 的硬边界（Espressif 官方 GPIO 表）：
 *   可用 GPIO        0..10、20、21（11..17 为片内 SPI flash，18/19 为 USB-JTAG）；
 *                    本项目只使用 0..10。
 *   电池 ADC         只有 ADC1 可用：GPIO0..4 = ADC1_CH0..CH4。
 *   深睡唤醒         只有 RTC 域 GPIO0..5 支持。
 *   自锁脚           GPIO2（仅有自锁的硬件：FPC 老/新排线、老整合板）。
 *   系统 LED         GPIO2（仅新整合板，低电平点亮；无自锁）。
 * 具体引脚见 src/board_variant.h 的 MOINK_PIN_* 宏。
 */

/* 8 个功能的引脚索引（数组顺序固定，供 epd_drv / power 使用）。 */
enum {
    PIN_IDX_ADC  = 0,   /* 电池 ADC */
    PIN_IDX_WAKE,       /* 深睡唤醒键 / 复用按键 */
    PIN_IDX_SCK,
    PIN_IDX_MOSI,
    PIN_IDX_CS,
    PIN_IDX_DC,
    PIN_IDX_RST,
    PIN_IDX_BUSY,
    PIN_IDX_COUNT
};

typedef struct { uint8_t v[PIN_IDX_COUNT]; } pin_cfg_t;

/* 取本固件的固定引脚表（编译期决定，永不为 NULL）。 */
const pin_cfg_t *settings_pins(void);

typedef struct {
    uint8_t  panel;      /* EPD_PANEL_A0 / EPD_PANEL_A1 */
    uint8_t  vrot;       /* 0 = 正向；1 = 上下颠倒（装反了用）。
                            ★ 由**固件**统一处理：整帧、局部刷、将来设备端渲染的日历都走同一条，
                            页面不再自己转 180°。这样设备端生成的内容也能跟着正确朝向。 */
    uint8_t  wifi_pwr;   /* SETT_WIFI_PWR_HIGH / MID / LOW */
    uint32_t sleep_s;    /* 空闲超时时长；0 = 不超时（既不睡也不关） */
    uint8_t  timeout_action; /* SETT_ACTION_SLEEP / SETT_ACTION_OFF（无自锁硬件恒为 SLEEP） */
    uint32_t wake_s;     /* 定时自动唤醒间隔；0 = 关闭 */
    uint8_t  wake_show;  /* 定时唤醒后自动切到下一张；1 = 是（默认，R1.3.3） */
    char     ap_ssid[SETT_SSID_MAX];  /* 空 = 用默认 MoInk-XXXX */
    char     ap_pass[SETT_PASS_MAX];  /* 空 = 热点开放 */

    /* R1.3.5：上游 WiFi 记忆与联网开关 */
    uint8_t     wifi_n;                       /* 已保存网络数 0..SETT_WIFI_MAX */
    sett_wifi_t wifi[SETT_WIFI_MAX];          /* [0..wifi_n-1] 有效 */
    uint8_t     wifi_last;                    /* 上次连上的下标；越界 = 无记录 */
    uint8_t     net_on;                       /* 1 = 允许连上游 WiFi */
    uint8_t     napt_on;                      /* 1 = 热点流量经 STA 转发（NAPT） */

    /* R1.4.0：远程图槽 */
    uint8_t     remote_mode;                  /* SETT_REMOTE_OFF / URL / MF */
    uint8_t     remote_slot;                  /* 上次显示的清单序号；0xFF = 无记录 */
    uint32_t    remote_crc;                   /* 上次显示的载荷 CRC32；0 = 未知 */
    char        remote_url[SETT_URL_MAX];
    char        remote_user[SETT_USER_MAX];
    char        remote_pass[SETT_RPASS_MAX];

    /* R1.4.1：首次引导完成标记（NVS 键 "setup"）。
       0 = 从未配置过 → 控制页打开时弹引导层；1 = 已配置。
       ★ 不需要单独的「重置引导」逻辑：恢复出厂走 nvs_erase_all()，
       这个键会被一起擦掉，下次打开页面自然回到引导。 */
    uint8_t     setup_done;
} moink_settings_t;

void settings_init(void);
const moink_settings_t *settings_get(void);

/* 各 setter 立即写 NVS；失败仅告警不影响 RAM 态。 */
esp_err_t settings_set_panel(uint8_t v);
esp_err_t settings_set_vrot(uint8_t v);
esp_err_t settings_set_wifi_pwr(uint8_t v);
esp_err_t settings_set_sleep(uint32_t v);
esp_err_t settings_set_wake(uint32_t v);
/* R1.3.3：空闲超时后的动作（休眠 / 关机断电）。
   R1.5.0：没有自锁的硬件只接受 SLEEP（传 OFF 会被归到 SLEEP）。 */
esp_err_t settings_set_timeout_action(uint8_t v);
/* R1.3.3：定时唤醒后是否自动切图（默认 1）。 */
esp_err_t settings_set_wake_show(uint8_t v);
/* FB-014①：ssid / pass 任一为 NULL = 保持当前值；pass 为空串 = 清除密码（热点开放）。 */
esp_err_t settings_set_ap(const char *ssid, const char *pass);

/* ---------------- 多 WiFi 记忆（R1.3.5） ---------------- */

/* 已保存网络数（0..SETT_WIFI_MAX）。 */
int settings_wifi_count(void);

/* 取第 i 个网络；越界返回 NULL。 */
const sett_wifi_t *settings_wifi_at(int i);

/*
 * 添加或更新一个网络：
 *   - 已存在同名 SSID → 只更新密码，并移到列表首位（下次优先尝试）；
 *   - 列表已满   → 挤掉最后一个；
 *   - ssid 为空或超长 → ESP_ERR_INVALID_ARG。
 * 返回 ESP_OK 后调用方需自行触发重连（netif_sta_reconnect）。
 */
esp_err_t settings_wifi_add(const char *ssid, const char *pass);

/* 删除第 i 个网络（后续元素前移）。越界返回 ESP_ERR_INVALID_ARG。 */
esp_err_t settings_wifi_remove(int i);

/* 清空全部已保存网络。 */
esp_err_t settings_wifi_clear(void);

/* 记录「第 i 个网络连接成功」，下次优先尝试它。 */
void settings_wifi_mark_ok(int i);

/* 联网总开关 / 热点转发开关。 */
esp_err_t settings_set_net(uint8_t on);
esp_err_t settings_set_napt(uint8_t on);

/* 首次引导完成标记（1 = 已完成）。只由引导页在最后一步写入。 */
esp_err_t settings_set_setup_done(uint8_t v);

/* ---------------- 实验项与远程图槽（R1.4.0） ---------------- */

/* 实验：120 Hz 高速刷新开关（0 = 驱动默认动态帧率，1 = 固定 120 Hz）。
 * 调用方负责再调 epd_set_pll() 让寄存器立即生效。 */

/* 远程图槽模式（SETT_REMOTE_OFF / URL / MF）。 */
esp_err_t settings_set_remote_mode(uint8_t v);

/* 远程根地址。传 NULL = 保持当前值；空串 = 清除。 */
esp_err_t settings_set_remote_url(const char *url);

/* 远程认证（Basic）。任一为 NULL = 保持当前值；空串 = 清除。 */
esp_err_t settings_set_remote_auth(const char *user, const char *pass);

/* 记录「第 slot 张、载荷 CRC32 = crc 已成功显示」，清单模式下据此跳过重复下载。 */
void settings_remote_mark(uint8_t slot, uint32_t crc);

/* 恢复出厂：擦除整个 NVS 命名空间（含热点凭据与页面热更标记）；调用方负责重启。 */
void settings_factory_reset(void);

/*
 * 固件升级收尾：**只清理已废弃的键**，不再重置用户设置（R1.2.2）。
 *   - 清理：a1_mode（A1 档位已删除）、a11_var（A1.1 诊断变体已删除）等旧版遗留键。
 *   - 保留：panel / vrot / wifi_pwr / sleep_s / wake_s / ap_ssid / ap_pass ——
 *     它们描述屏幕型号与用户偏好，重置会把人挡在门外。
 *   - R1.5.0 起 GPIO 改由固件变体固定，旧版的 gpio_preset / p_* / line_v 键一并清掉。
 *   - 页面热更标记（web_len / web_crc / page_ver）已随 R1.4.0 取消页面分区一并移除，
 *     老设备上残留的同名键会在下次「恢复出厂」时被整体擦除。
 * 调用方在固件校验通过、确定要切槽重启之后调用。
 */
void settings_reset_for_upgrade(void);

#endif /* MOINK_SETTINGS_H */
