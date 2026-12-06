#ifndef MOINK_NETDATA_H
#define MOINK_NETDATA_H

#include <stdbool.h>
#include <stdint.h>
#include <time.h>

#include "weather_client.h"

/* 时间与天气的数据层：NTP 对时 + wttr.in 取数（免 Key）。
 * 全部在 net_up 之后调用；失败只降级，不阻塞界面。 */

void netdata_init(void);

/* 时间 */
bool netdata_time_valid(void);
void netdata_get_tm(struct tm *out);
void netdata_set_unix(uint64_t sec);               /* 页面手填时间 */
int  netdata_sync_time(uint32_t wait_ms);          /* 启动 SNTP 并等待，0 = 成功 */

/* 天气 */
const weather_data_t *netdata_weather(void);        /* 可能 valid=false */
int  netdata_weather_fetch(const char *city);       /* 0 = 成功，<0 = 失败 */

/* 诊断（页面「取天气」失败时用来定位）：err=返回码 / eno=errno 或 HTTP 状态码
   / note=停在哪个源哪一步 / src=本次成功的源（uapis|itboy|openmeteo）。 */
void netdata_weather_diag(int *err, int *eno, const char **note, const char **src);

#endif /* MOINK_NETDATA_H */
