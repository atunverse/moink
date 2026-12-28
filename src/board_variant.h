#ifndef MOINK_BOARD_VARIANT_H
#define MOINK_BOARD_VARIANT_H

/*
 * 硬件版本（R1.5.0）—— 编译期固定，一套固件只服务一种接线。
 *
 * 为什么改成编译期：硬件已经分叉成 6 种（飞线 / FPC 老 / FPC 新 / FPC 12月改版 /
 * 老整合板 / 新整合板），自锁、唤醒脚、CH213K、系统 LED 完全不同。以前在页面里选接法 +
 * 重启生效，刷错一次就「屏不亮 / 按键无反应」，恢复路径又依赖屏或按键。
 * 现在由刷机脚本先问硬件版本，直接写入对应镜像；固件里不再有 GPIO 设置。
 *
 * 取值由 PlatformIO env 的 build_flags 传入：-DMOINK_HW=<编号>。
 */

#define MOINK_HW_FLY        1   /* 飞线版：无自锁 */
#define MOINK_HW_FPC_OLD    2   /* 免飞线 FPC 老排线：无 CH213K，有自锁 */
#define MOINK_HW_FPC_NEW    3   /* 免飞线 FPC 新排线：带 CH213K 反向阻断，有自锁 */
#define MOINK_HW_BOARD_OLD  4   /* 老整合板：有自锁（现役老硬件） */
#define MOINK_HW_BOARD_NEW  5   /* 新整合板（2026-12-24）：无自锁，GPIO2 系统 LED */
#define MOINK_HW_FPC_DEC    6   /* 免飞线 FPC 2026-12 改版：带 CH213K，GPIO1/GPIO2 互换 */

#ifndef MOINK_HW
#error "MOINK_HW not defined — build via a PlatformIO hardware env (moink_fly / moink_fpc_old / moink_fpc_new / moink_fpc_dec / moink_board_old / moink_board_new)"
#endif

#if MOINK_HW == MOINK_HW_FLY
  #define MOINK_HW_ID        "fly"
  #define MOINK_HW_NAME      "飞线版"
  #define MOINK_HAS_SELF_LOCK 0
  #define MOINK_HAS_SYSTEM_LED 0
  #define MOINK_HAS_KEY_LED  1   /* SuperMini 板载蓝灯 GPIO8（低电平亮） */
  #define MOINK_FPC_OLD      0
  /* 飞线 = 原「默认」预设：ADC0 WAKE5 SCK4 MOSI6 CS7 DC1 RST3 BUSY10 */
  #define MOINK_PIN_ADC      0
  #define MOINK_PIN_WAKE     5
  #define MOINK_PIN_SCK      4
  #define MOINK_PIN_MOSI     6
  #define MOINK_PIN_CS       7
  #define MOINK_PIN_DC       1
  #define MOINK_PIN_RST      3
  #define MOINK_PIN_BUSY     10
#elif MOINK_HW == MOINK_HW_FPC_OLD
  #define MOINK_HW_ID        "fpc_old"
  #define MOINK_HW_NAME      "FPC 老排线"
  #define MOINK_HAS_SELF_LOCK 1
  #define MOINK_HAS_SYSTEM_LED 0
  #define MOINK_HAS_KEY_LED  0
  #define MOINK_FPC_OLD      1
  /* 排线：ADC0 WAKE1 SCK7 MOSI10 CS6 DC5 RST4 BUSY3，自锁 GPIO2 */
  #define MOINK_PIN_ADC      0
  #define MOINK_PIN_WAKE     1
  #define MOINK_PIN_SCK      7
  #define MOINK_PIN_MOSI     10
  #define MOINK_PIN_CS       6
  #define MOINK_PIN_DC       5
  #define MOINK_PIN_RST      4
  #define MOINK_PIN_BUSY     3
#elif MOINK_HW == MOINK_HW_FPC_NEW
  #define MOINK_HW_ID        "fpc_new"
  #define MOINK_HW_NAME      "FPC 新排线"
  #define MOINK_HAS_SELF_LOCK 1
  #define MOINK_HAS_SYSTEM_LED 0
  #define MOINK_HAS_KEY_LED  0
  #define MOINK_FPC_OLD      0
  #define MOINK_PIN_ADC      0
  #define MOINK_PIN_WAKE     1
  #define MOINK_PIN_SCK      7
  #define MOINK_PIN_MOSI     10
  #define MOINK_PIN_CS       6
  #define MOINK_PIN_DC       5
  #define MOINK_PIN_RST      4
  #define MOINK_PIN_BUSY     3
#elif MOINK_HW == MOINK_HW_BOARD_OLD
  #define MOINK_HW_ID        "board_old"
  #define MOINK_HW_NAME      "老整合板"
  #define MOINK_HAS_SELF_LOCK 1
  #define MOINK_HAS_SYSTEM_LED 0
  #define MOINK_HAS_KEY_LED  0
  #define MOINK_FPC_OLD      0
  /* 整合板：ADC0 WAKE1 SCK4 MOSI3 CS5 DC6 RST7 BUSY10，自锁 GPIO2 */
  #define MOINK_PIN_ADC      0
  #define MOINK_PIN_WAKE     1
  #define MOINK_PIN_SCK      4
  #define MOINK_PIN_MOSI     3
  #define MOINK_PIN_CS       5
  #define MOINK_PIN_DC       6
  #define MOINK_PIN_RST      7
  #define MOINK_PIN_BUSY     10
#elif MOINK_HW == MOINK_HW_BOARD_NEW
  #define MOINK_HW_ID        "board_new"
  #define MOINK_HW_NAME      "新整合板"
  #define MOINK_HAS_SELF_LOCK 0
  #define MOINK_HAS_SYSTEM_LED 1
  #define MOINK_HAS_KEY_LED  0   /* 新整合板 LED 在 GPIO2（系统 LED），不是 GPIO8 */
  #define MOINK_FPC_OLD      0
  /* 新整合板（2026-12-24）：接法同老整合板；无自锁；GPIO2 改系统 LED（低电平亮） */
  #define MOINK_PIN_ADC      0
  #define MOINK_PIN_WAKE     1
  #define MOINK_PIN_SCK      4
  #define MOINK_PIN_MOSI     3
  #define MOINK_PIN_CS       5
  #define MOINK_PIN_DC       6
  #define MOINK_PIN_RST      7
  #define MOINK_PIN_BUSY     10
#elif MOINK_HW == MOINK_HW_FPC_DEC
  #define MOINK_HW_ID        "fpc_dec"
  #define MOINK_HW_NAME      "FPC 12月改版"
  #define MOINK_HAS_SELF_LOCK 1
  #define MOINK_HAS_SYSTEM_LED 0
  #define MOINK_HAS_KEY_LED  0
  #define MOINK_FPC_OLD      0
  /* 免飞线 FPC 2026-12 改版（立创 oshwhub.com/atunverse/project_vsdyxtvl）：
     带 CH213K；GPIO1 与 GPIO2 互换 → 唤醒键 GPIO2、自锁 GPIO1；其余引脚同 FPC 新排线 */
  #define MOINK_PIN_ADC      0
  #define MOINK_PIN_WAKE     2
  #define MOINK_PIN_SCK      7
  #define MOINK_PIN_MOSI     10
  #define MOINK_PIN_CS       6
  #define MOINK_PIN_DC       5
  #define MOINK_PIN_RST      4
  #define MOINK_PIN_BUSY     3
#else
  #error "unknown MOINK_HW value"
#endif

/* 有自锁的硬件：自锁 MOS 栅极。
   FPC 2026-12 改版把 GPIO1/GPIO2 互换（自锁 GPIO1、唤醒 GPIO2）；
   其它自锁变体是 GPIO2；新整合板没有自锁，GPIO2 是系统 LED（低电平点亮）。 */
#if MOINK_HW == MOINK_HW_FPC_DEC
#define MOINK_PIN_SELF_LOCK 1
#else
#define MOINK_PIN_SELF_LOCK 2
#endif
#define MOINK_PIN_LED       2
/* 飞线版（SuperMini）板载蓝灯：GPIO8，低电平亮。其它硬件版本没有 GPIO8 LED，
   新整合板的 LED 是 GPIO2 系统 LED（见 MOINK_HAS_SYSTEM_LED）。 */
#define MOINK_PIN_KEY_LED   8

/* 固件内嵌的唯一硬件变体标记：OTA 升级时用同一段字节校验镜像是否属于本硬件
   版本，普通页面/文档里不会出现这个字符串。 */
#define MOINK_HW_MARKER    "MOINK_HW_VARIANT:" MOINK_HW_ID

#endif /* MOINK_BOARD_VARIANT_H */
