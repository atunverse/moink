/* 天气数据类型。
 *
 * manual_canvas 的天气图标只需要 weather_condition_t 这一个枚举，这里只保留
 * 最小定义，实际取数逻辑在 netdata.c（走 wttr.in，免 Key）。
 */
#ifndef MOINK_WEATHER_CLIENT_H
#define MOINK_WEATHER_CLIENT_H

#include <stdbool.h>
#include <stdint.h>

typedef enum {
    WEATHER_UNKNOWN = 0,
    WEATHER_CLEAR,
    WEATHER_PARTLY_CLOUDY,
    WEATHER_OVERCAST,
    WEATHER_RAIN,
    WEATHER_THUNDER,
    WEATHER_SNOW,
    WEATHER_HAZE,
} weather_condition_t;

typedef struct {
    int16_t temperature_c10;      /* 温度 ×10，例如 215 = 21.5℃ */
    int16_t feels_like_c10;       /* 体感温度 ×10；-1000 = 未知 */
    uint8_t humidity;             /* 相对湿度 0..100 */
    weather_condition_t condition;
    char    city[32];             /* 观测点名称（用户填的城市，Open-Meteo） */
    char    summary[24];          /* 天气摘要（英文，来自 WMO 码映射） */
    /* 明/后两日预报（Open-Meteo daily；取不到保持 -1000/UNKNOWN/false）。
       [0]=明日 [1]=后日；温度取当日最高。 */
    int16_t fc_hi_c10[2];
    weather_condition_t fc_cond[2];
    bool    fc_valid;
    uint64_t updated_unix;        /* 取到数据的时间 */
    bool    valid;
} weather_data_t;

#endif /* MOINK_WEATHER_CLIENT_H */
