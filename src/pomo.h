#ifndef POMO_H
#define POMO_H

#include <stdbool.h>

/* 番茄钟（设备端渲染 + 局部黑白快刷）
 *
 * 第一版范围：
 *   - 专注倒计时，每秒局刷数字区（纯黑白，只有数字变化 → 其余像素一律「不动」）
 *   - 启动时整帧显示一次完整界面（含中文标题、进度条、番茄计数）
 *   - 结束时回到 idle 界面
 *
 * 为什么不用页面传图：
 *   局刷需要 106 KB 整屏动作位图，每秒传一次不现实；所以由固件自己按
 *   逻辑坐标直接生成动作位（与页面打包坐标一致）。
 */

void pomo_init(void);

/* 启动一次专注（minutes 分钟）。异步：立即返回，渲染在后台任务里做。 */
int pomo_start(int minutes);

/* 停止并回到 idle。 */
void pomo_stop(void);

bool pomo_running(void);

/* 当前剩余秒数（未运行为 -1） */
int pomo_left(void);

/* 最近一次失败的原因码（0 = 无错误）：-1 整帧失败、-2 局刷初始化失败、-3 单次局刷失败 */
int pomo_last_err(void);

/* 掉电保留的最后阶段（1..6，见 pomo.c） */
int pomo_stage(void);

#endif
