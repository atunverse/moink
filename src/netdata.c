#include "netdata.h"
#include "uapis_ca.h"

#include <stdlib.h>
#include <string.h>
#include <sys/time.h>

#include "esp_http_client.h"
#include "esp_log.h"
#include "esp_netif_sntp.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"

static const char *TAG = "netdata";

/* 时间早于这个值（2023-11）就认为还没校时过。 */
#define TIME_SANE_UNIX  1700000000ULL

static bool s_sntp_started;
static bool s_time_from_page;
static weather_data_t s_wx;
static SemaphoreHandle_t s_wx_lock;   /* 主任务轮询和刷屏流程可能同时取天气 */

/* 诊断（R1.4.3-19）：没串口时只能靠 /api/weather 的这几个字段定位取数失败原因。
   err = 最终返回码 / eno = 底层 errno 或 HTTP 状态码 / note = 停在哪个源的哪一步
   / src = 本次到底走了哪个源成功。 */
static volatile int s_wx_err;
static volatile int s_wx_eno;
static char s_wx_note[40];
static char s_wx_src[12];

void netdata_weather_diag(int *err, int *eno, const char **note, const char **src)
{
    if (err) *err = s_wx_err;
    if (eno) *eno = s_wx_eno;
    if (note) *note = s_wx_note;
    if (src) *src = s_wx_src;
}

void netdata_init(void)
{
    /* 中国标准时，无夏令时。tzset 之后 localtime_r 才给出本地时间。 */
    setenv("TZ", "CST-8", 1);
    tzset();
    memset(&s_wx, 0, sizeof(s_wx));
    s_wx.temperature_c10 = -1000;
    s_wx.feels_like_c10 = -1000;
    s_wx_lock = xSemaphoreCreateMutex();
}

bool netdata_time_valid(void)
{
    const time_t now = time(NULL);
    return s_time_from_page || (uint64_t)now > TIME_SANE_UNIX;
}

void netdata_get_tm(struct tm *out)
{
    if (!out) return;
    const time_t now = time(NULL);
    localtime_r(&now, out);
}

void netdata_set_unix(uint64_t sec)
{
    if (sec < TIME_SANE_UNIX) return;
    struct timeval tv = { .tv_sec = (time_t)sec, .tv_usec = 0 };
    settimeofday(&tv, NULL);
    s_time_from_page = true;
    ESP_LOGI(TAG, "time set by page: %llu", (unsigned long long)sec);
}

int netdata_sync_time(uint32_t wait_ms)
{
    if (!s_sntp_started) {
        esp_sntp_config_t cfg = ESP_NETIF_SNTP_DEFAULT_CONFIG("ntp.aliyun.com");
        if (esp_netif_sntp_init(&cfg) != ESP_OK) {
            ESP_LOGW(TAG, "sntp init failed");
            return -1;
        }
        s_sntp_started = true;
    }
    if (esp_netif_sntp_sync_wait(pdMS_TO_TICKS(wait_ms)) != ESP_OK) {
        ESP_LOGW(TAG, "sntp timeout");
        return -1;
    }
    struct tm tm;
    netdata_get_tm(&tm);
    ESP_LOGI(TAG, "sntp ok: %04d-%02d-%02d %02d:%02d",
             tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday, tm.tm_hour, tm.tm_min);
    return 0;
}

const weather_data_t *netdata_weather(void)
{
    return &s_wx;
}

/* 极简 HTTP 取文本（只跑 http://，Open-Meteo / ip-api 都支持，省掉证书包）。 */
static int http_text_ex(const char *url, char *buf, size_t cap, const char *ca_pem)
{
    esp_http_client_config_t cfg = {
        .url = url,
        .timeout_ms = 9000,
        .buffer_size = 512,
        .buffer_size_tx = 256,
        .cert_pem = ca_pem,      /* https 用钉住的根证书；http 传 NULL */
    };
    esp_http_client_handle_t h = esp_http_client_init(&cfg);
    if (!h) return -1;

    int r = -1;
    const esp_err_t oe = esp_http_client_open(h, 0);
    if (oe != ESP_OK) {
        /* 连不上 / TLS 握手失败：errno 最有诊断价值（0x7xxx 段是 mbedTLS 报的）。 */
        s_wx_eno = esp_http_client_get_errno(h);
        ESP_LOGW(TAG, "open failed (%s) eno=%d", esp_err_to_name(oe), s_wx_eno);
    } else {
        (void)esp_http_client_fetch_headers(h);
        const int status = esp_http_client_get_status_code(h);
        s_wx_eno = status;                       /* 诊断：非 200 一眼可见 */
        if (status != 200) {
            ESP_LOGW(TAG, "http status %d", status);
        } else {
            /* 响应经常超过单个缓冲，必须循环读（wttr 时代只读一次是凑合）。 */
            int n, total = 0;
            while ((n = esp_http_client_read(h, buf + total, (int)cap - 1 - total)) > 0) {
                total += n;
                if (total >= (int)cap - 1) break;
            }
            if (total > 0) {
                buf[total] = '\0';
                r = total;
            }
        }
        esp_http_client_close(h);
    }
    esp_http_client_cleanup(h);
    return r;
}

/* http 明文版（Open-Meteo / ip-api 用，无需证书）。 */
static int http_text(const char *url, char *buf, size_t cap)
{
    return http_text_ex(url, buf, cap, NULL);
}

/* ---------- 天气兜底源：Open-Meteo（免 Key、免注册，非商业免费）----------
   wttr.in 国内经常超时/被墙，换成 Open-Meteo：
   ① 定坐标：填了城市 → geocoding-api.open-meteo.com 查经纬度；
      没填 → ip-api.com 按设备网络的出口 IP 定位（都免 Key、纯 http）。
   ② api.open-meteo.com /v1/forecast 的 current 块拿
      温度 / 湿度 / 体感 / WMO 天气码，码值映射回本项目的天气枚举。 */

#define WX_BODY_CAP  4096
static char s_wx_body[WX_BODY_CAP];   /* 静态缓冲：uapis 带 7 天预报约 2.6 KB */

static void url_escape(const char *in, char *out, size_t cap)
{
    static const char hex[] = "0123456789ABCDEF";
    size_t o = 0;
    for (const unsigned char *p = (const unsigned char *)in; *p && o + 4 < cap; p++) {
        const unsigned char c = *p;
        if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') ||
            c == '-' || c == '.' || c == '_' || c == '~')
            out[o++] = (char)c;
        else {
            out[o++] = '%';
            out[o++] = hex[c >> 4];
            out[o++] = hex[c & 0xF];
        }
    }
    out[o] = '\0';
}

/* 找 "key": 后面的数字；字符串值（如 current_units 里的 "°C"）不算命中。 */
static bool json_num_after(const char *s, const char *key, double *out)
{
    char pat[40];
    snprintf(pat, sizeof(pat), "\"%s\":", key);
    const char *p = strstr(s, pat);
    if (!p) return false;
    p += strlen(pat);
    while (*p == ' ') p++;
    if (*p != '-' && (*p < '0' || *p > '9')) return false;
    *out = strtod(p, NULL);
    return true;
}

/* 找 "key":[n,n,n] 数字数组第 idx 个（0 起）；字符串值不算命中。 */
static bool json_arr_num(const char *s, const char *key, int idx, double *out)
{
    char pat[40];
    snprintf(pat, sizeof(pat), "\"%s\":[", key);
    const char *p = strstr(s, pat);
    if (!p) return false;
    p += strlen(pat);
    for (int i = 0; i < idx; i++) {
        p = strchr(p, ',');
        if (!p) return false;
        p++;
    }
    while (*p == ' ') p++;
    if (*p != '-' && (*p < '0' || *p > '9')) return false;
    *out = strtod(p, NULL);
    return true;
}

/* WMO 天气码 → 枚举（0 晴 / 1-2 少云 / 3 阴 / 45,48 雾 /
   51-67,80-82 雨 / 71-77,85,86 雪 / 95+ 雷雨）。 */
static weather_condition_t map_wmo(int code)
{
    if (code == 0) return WEATHER_CLEAR;
    if (code <= 2) return WEATHER_PARTLY_CLOUDY;
    if (code == 3) return WEATHER_OVERCAST;
    if (code == 45 || code == 48) return WEATHER_HAZE;
    if ((code >= 51 && code <= 67) || (code >= 80 && code <= 82)) return WEATHER_RAIN;
    if ((code >= 71 && code <= 77) || code == 85 || code == 86) return WEATHER_SNOW;
    if (code >= 95) return WEATHER_THUNDER;
    return WEATHER_UNKNOWN;
}

/* 码值 → 英文摘要（ASCII，字库 95 个 ASCII 字形全覆盖）。 */
static const char *wmo_summary(int code)
{
    if (code == 0) return "Clear";
    if (code == 1) return "Mostly clear";
    if (code == 2) return "Partly cloudy";
    if (code == 3) return "Overcast";
    if (code == 45 || code == 48) return "Fog";
    if ((code >= 51 && code <= 57) || (code >= 80 && code <= 82)) return "Showers";
    if (code >= 61 && code <= 67) return "Rain";
    if ((code >= 71 && code <= 77) || code == 85 || code == 86) return "Snow";
    if (code >= 95) return "Thunder";
    return "";
}

/* ---------- 天气主源：uapis.cn（免 Key，国内直连）----------
   2026-12-07：Open-Meteo 在用户网络下频繁拉不到（WiFi 已连也超时），
   换国内 uapis：https + 钉住的 Let's Encrypt 根证书（ISRG Root YR，有效到 2032），
   省掉整包证书库的 ~60 KB Flash；失败自动回落 Open-Meteo（纯 http）。
   extended=true 给体感温度，forecast=true 给 7 天预报（取明日/后日）。 */

/* 中文天气文本 → 枚举（uapis 的 weather / weather_day 不是固定枚举）。 */
static weather_condition_t map_cn_text(const char *s)
{
    if (!s || !*s) return WEATHER_UNKNOWN;
    if (strstr(s, "雷")) return WEATHER_THUNDER;
    if (strstr(s, "雪") || strstr(s, "冰雹")) return WEATHER_SNOW;
    if (strstr(s, "雨")) return WEATHER_RAIN;
    if (strstr(s, "雾") || strstr(s, "霾") || strstr(s, "沙") || strstr(s, "尘"))
        return WEATHER_HAZE;
    if (strstr(s, "阴")) return WEATHER_OVERCAST;
    if (strstr(s, "云")) return WEATHER_PARTLY_CLOUDY;
    if (strstr(s, "晴")) return WEATHER_CLEAR;
    return WEATHER_UNKNOWN;
}

/* 枚举 → 英文摘要（ASCII，字库 95 个 ASCII 全覆盖，不依赖中文字形）。 */
static const char *cond_summary(weather_condition_t c)
{
    switch (c) {
    case WEATHER_CLEAR:         return "Clear";
    case WEATHER_PARTLY_CLOUDY: return "Partly cloudy";
    case WEATHER_OVERCAST:      return "Overcast";
    case WEATHER_RAIN:          return "Rain";
    case WEATHER_THUNDER:       return "Thunder";
    case WEATHER_SNOW:          return "Snow";
    case WEATHER_HAZE:          return "Haze";
    default:                    return "";
    }
}

/* 找 "key":"字符串"，原样拷到 out（UTF-8 不转码，只做枚举映射用）。 */
static bool json_str_after(const char *s, const char *key, char *out, size_t cap)
{
    char pat[40];
    snprintf(pat, sizeof(pat), "\"%s\":\"", key);
    const char *p = strstr(s, pat);
    if (!p) return false;
    p += strlen(pat);
    const char *e = strchr(p, '"');
    if (!e) return false;
    size_t n = (size_t)(e - p);
    if (n >= cap) n = cap - 1;
    memcpy(out, p, n);
    out[n] = '\0';
    return true;
}

static int16_t celsius10(double v)
{
    const int t = (int)(v * 10.0);
    return (int16_t)(t > 600 ? 600 : (t < -600 ? -600 : t));
}

static int fetch_uapis(const char *city)
{
    char url[256], esc[96];
    snprintf(s_wx_note, sizeof(s_wx_note), "uapis:req");
    if (city && city[0]) {
        url_escape(city, esc, sizeof(esc));
        snprintf(url, sizeof(url),
                 "https://uapis.cn/api/v1/misc/weather?extended=true&forecast=true&city=%s", esc);
    } else {
        snprintf(url, sizeof(url),
                 "https://uapis.cn/api/v1/misc/weather?extended=true&forecast=true");
    }

    const int n = http_text_ex(url, s_wx_body, WX_BODY_CAP, UAPIS_ROOT_CA);
    if (n <= 0) {
        snprintf(s_wx_note, sizeof(s_wx_note), "uapis:net");
        ESP_LOGW(TAG, "uapis http failed (%d)", n);
        return -1;
    }

    double t = 0, hum = 50, feel = 0;
    if (!json_num_after(s_wx_body, "temperature", &t)) {
        snprintf(s_wx_note, sizeof(s_wx_note), "uapis:parse");
        ESP_LOGW(TAG, "uapis: no temperature field");
        return -2;
    }
    json_num_after(s_wx_body, "humidity", &hum);      /* 顶层湿度先于 forecast 出现 */
    const bool has_feel = json_num_after(s_wx_body, "feels_like", &feel);

    char wtext[24] = "";
    json_str_after(s_wx_body, "weather", wtext, sizeof(wtext));

    /* forecast 数组：[0]=今天 [1]=明日 [2]=后日；每项都有 temp_max / weather_day。 */
    s_wx.fc_valid = false;
    const char *fc = strstr(s_wx_body, "\"forecast\":[");
    if (fc) {
        int16_t hi[2] = { -1000, -1000 };
        weather_condition_t cd[2] = { WEATHER_UNKNOWN, WEATHER_UNKNOWN };
        int got = 0;
        const char *p = fc;
        for (int i = 0; i < 3 && got < 2; i++) {
            double hiv = 0;
            char wt[24] = "";
            if (!json_num_after(p, "temp_max", &hiv)) break;
            json_str_after(p, "weather_day", wt, sizeof(wt));
            if (i > 0) {
                hi[got] = celsius10(hiv);
                cd[got] = map_cn_text(wt);
                got++;
            }
            const char *nx = strstr(p, "\"date\":");
            if (!nx) break;
            p = nx + 7;
        }
        if (got == 2) {
            for (int i = 0; i < 2; i++) {
                s_wx.fc_hi_c10[i] = hi[i];
                s_wx.fc_cond[i] = cd[i];
            }
            s_wx.fc_valid = true;
        }
    }

    s_wx.temperature_c10 = celsius10(t);
    s_wx.feels_like_c10 = has_feel ? celsius10(feel) : -1000;
    s_wx.humidity = (uint8_t)(hum < 0 ? 0 : (hum > 100 ? 100 : hum));
    s_wx.condition = map_cn_text(wtext);
    snprintf(s_wx.summary, sizeof(s_wx.summary), "%s", cond_summary(s_wx.condition));
    if (city && city[0]) snprintf(s_wx.city, sizeof(s_wx.city), "%s", city);
    s_wx.updated_unix = (uint64_t)time(NULL);
    s_wx.valid = true;

    ESP_LOGI(TAG, "uapis: %.1fC feel=%d hum=%.0f%% '%s' fc=%d",
             t, (int)s_wx.feels_like_c10, hum, wtext, (int)s_wx.fc_valid);
    snprintf(s_wx_src, sizeof(s_wx_src), "uapis");
    return 0;
}

/* 从 "高温 22℃" / "-3℃" 这类文本里取第一个数字。 */
static double first_num(const char *s)
{
    while (*s && (*s < '0' || *s > '9') && *s != '-') s++;
    return strtod(s, NULL);
}

/* 找 "key":"12.3" 形式的数字字符串（itboy 的 wendu / shidu 都是带引号的字符串）。 */
static bool json_numstr_after(const char *s, const char *key, double *out)
{
    char v[24];
    if (!json_str_after(s, key, v, sizeof(v)) || !v[0]) return false;
    *out = strtod(v, NULL);
    return true;
}

/* ---------- 兜底源 2：t.weather.itboy.net（纯 HTTP、CDN 加速、免 Key）----------
   ★ 为什么非要有这一路：Open-Meteo / ip-api 在国内部分网络（用户这条 WiFi
   2026-12 实测）直连直接回空，而 uapis 只走 HTTPS。只要 TLS 这一环出问题，
   整条链路就彻底没数据。这个源是纯 HTTP，不需要证书、不需要对时。
   代价：没有体感温度（保持 -1000，界面显示 --）。 */
static int fetch_itboy(const char *city)
{
    /* 常用城市 → 中国天气网城市码（前缀匹配，「德阳市」也能对上「德阳」）。 */
    static const struct { const char *name; const char *code; } ct[] = {
        { "德阳", "101272001" }, { "成都", "101270101" }, { "绵阳", "101270401" },
        { "北京", "101010100" }, { "上海", "101020100" }, { "广州", "101280101" },
        { "深圳", "101280601" }, { "重庆", "101040100" }, { "西安", "101110101" },
        { "杭州", "101210101" }, { "武汉", "101200101" }, { "南京", "101190101" },
        { "长沙", "101250101" }, { "郑州", "101180101" }, { "天津", "101030100" },
        { "苏州", "101190401" }, { "青岛", "101120201" }, { "厦门", "101230201" },
    };
    const char *code = "101272001";          /* 默认德阳（用户常驻地） */
    if (city && city[0])
        for (size_t i = 0; i < sizeof(ct) / sizeof(ct[0]); i++)
            if (strncmp(city, ct[i].name, strlen(ct[i].name)) == 0) {
                code = ct[i].code;
                break;
            }

    char url[128];
    snprintf(url, sizeof(url), "http://t.weather.itboy.net/api/weather/city/%s", code);

    snprintf(s_wx_note, sizeof(s_wx_note), "itboy:req");
    if (http_text(url, s_wx_body, WX_BODY_CAP) <= 0) {
        snprintf(s_wx_note, sizeof(s_wx_note), "itboy:net");
        return -1;
    }

    double wendu = 0, hum = 50;
    if (!json_numstr_after(s_wx_body, "wendu", &wendu)) {
        snprintf(s_wx_note, sizeof(s_wx_note), "itboy:parse");
        return -2;
    }
    json_numstr_after(s_wx_body, "shidu", &hum);

    /* forecast 数组每项字段是扁平的（date/high/low/ymd/…/type/notice），
       没有 weather_mini 那种嵌套 yesterday，所以按 high → type 顺序扫即可。 */
    s_wx.fc_valid = false;
    weather_condition_t today_cond = WEATHER_UNKNOWN;
    const char *fc = strstr(s_wx_body, "\"forecast\":[");
    if (fc) {
        int16_t hi[2] = { -1000, -1000 };
        weather_condition_t cd[2] = { WEATHER_UNKNOWN, WEATHER_UNKNOWN };
        int got = 0;
        const char *p = fc;
        for (int i = 0; i < 3; i++) {
            const char *hp = strstr(p, "\"high\":\"");
            if (!hp) break;
            const double hiv = first_num(hp + 8);          /* "高温 22℃" → 22 */
            const char *tp = strstr(hp, "\"type\":\"");
            char wt[24] = "";
            if (tp) json_str_after(tp, "type", wt, sizeof(wt));
            if (i == 0) {
                today_cond = map_cn_text(wt);
            } else {
                hi[got] = celsius10(hiv);
                cd[got] = map_cn_text(wt);
                got++;
            }
            const char *nx = strstr(tp ? tp : hp, "\"date\":\"");
            if (!nx) break;
            p = nx;
        }
        if (got == 2) {
            for (int i = 0; i < 2; i++) {
                s_wx.fc_hi_c10[i] = hi[i];
                s_wx.fc_cond[i] = cd[i];
            }
            s_wx.fc_valid = true;
        }
    }

    s_wx.temperature_c10 = celsius10(wendu);
    s_wx.feels_like_c10 = -1000;             /* 该源不提供体感 */
    s_wx.humidity = (uint8_t)(hum < 0 ? 0 : (hum > 100 ? 100 : hum));
    s_wx.condition = today_cond;
    snprintf(s_wx.summary, sizeof(s_wx.summary), "%s", cond_summary(today_cond));
    if (city && city[0]) snprintf(s_wx.city, sizeof(s_wx.city), "%s", city);
    s_wx.updated_unix = (uint64_t)time(NULL);
    s_wx.valid = true;

    ESP_LOGI(TAG, "itboy: %.1fC hum=%.0f%% cond=%d fc=%d",
             wendu, hum, (int)today_cond, (int)s_wx.fc_valid);
    snprintf(s_wx_src, sizeof(s_wx_src), "itboy");
    return 0;
}

/* 兜底：Open-Meteo（纯 http，无需证书）。 */
static int fetch_openmeteo(const char *city)
{
    double lat = 0, lon = 0;
    snprintf(s_wx_note, sizeof(s_wx_note), "om:req");
    static double s_lat, s_lon;
    static char s_city_key[32];

    if (city && city[0]) {
        if (strcmp(city, s_city_key) != 0) {
            /* 城市名（可能中文，UTF-8）→ 百分号编码再查坐标；成功后缓存。 */
            char esc[96], gurl[224];
            url_escape(city, esc, sizeof(esc));
            snprintf(gurl, sizeof(gurl),
                     "http://geocoding-api.open-meteo.com/v1/search?name=%s"
                     "&count=1&language=zh&format=json", esc);
            if (http_text(gurl, s_wx_body, WX_BODY_CAP) <= 0 ||
                !strstr(s_wx_body, "\"results\"") ||
                !json_num_after(s_wx_body, "latitude", &lat) ||
                !json_num_after(s_wx_body, "longitude", &lon)) {
                ESP_LOGW(TAG, "geocode failed: %s", city);
                return -1;
            }
            s_lat = lat;
            s_lon = lon;
            snprintf(s_city_key, sizeof(s_city_key), "%s", city);
        } else {
            lat = s_lat;
            lon = s_lon;
        }
    } else {
        /* 没填城市：出口 IP 定位；失败兜底德阳坐标（不拒绝服务）。 */
        if (http_text("http://ip-api.com/json/?fields=status,lat,lon",
                      s_wx_body, WX_BODY_CAP) > 0 &&
            strstr(s_wx_body, "\"status\":\"success\"") &&
            json_num_after(s_wx_body, "lat", &lat) &&
            json_num_after(s_wx_body, "lon", &lon)) {
            /* 定位成功 */
        } else {
            ESP_LOGW(TAG, "ip locate failed, fallback Deyang");
            lat = 31.13;
            lon = 104.40;
        }
        s_city_key[0] = '\0';
    }

    char url[384];
    snprintf(url, sizeof(url),
             "http://api.open-meteo.com/v1/forecast?latitude=%.4f&longitude=%.4f"
             "&current=temperature_2m,relative_humidity_2m,apparent_temperature,weather_code"
             "&daily=weather_code,temperature_2m_max&forecast_days=3"
             "&timezone=Asia%%2FShanghai", lat, lon);
    const int n = http_text(url, s_wx_body, WX_BODY_CAP);
    if (n <= 0) {
        ESP_LOGW(TAG, "forecast http failed (%d)", n);
        return -2;
    }

    /* 只在 current 对象里找字段：current_units 里同名键的值是字符串（"°C"）。 */
    const char *cur = strstr(s_wx_body, "\"current\":{");
    if (!cur) return -3;

    double t2 = 0, hum = 50, feel = 0, code = -1;
    if (!json_num_after(cur, "temperature_2m", &t2)) return -3;
    json_num_after(cur, "relative_humidity_2m", &hum);
    json_num_after(cur, "apparent_temperature", &feel);
    json_num_after(cur, "weather_code", &code);

    /* 明/后两日预报：daily 数组 [0]=今天 [1]=明日 [2]=后日。 */
    const char *daily = strstr(s_wx_body, "\"daily\":{");
    s_wx.fc_valid = false;
    if (daily) {
        double hi[2], cd[2];
        bool ok = true;
        for (int i = 0; i < 2; i++) {
            ok &= json_arr_num(daily, "temperature_2m_max", i + 1, &hi[i]);
            ok &= json_arr_num(daily, "weather_code", i + 1, &cd[i]);
        }
        if (ok) {
            for (int i = 0; i < 2; i++) {
                s_wx.fc_hi_c10[i] = celsius10(hi[i]);
                s_wx.fc_cond[i] = map_wmo((int)cd[i]);
            }
            s_wx.fc_valid = true;
        }
    }

    s_wx.temperature_c10 = celsius10(t2);
    s_wx.feels_like_c10 = celsius10(feel);
    s_wx.humidity = (uint8_t)(hum < 0 ? 0 : (hum > 100 ? 100 : hum));
    s_wx.condition = map_wmo((int)code);
    snprintf(s_wx.summary, sizeof(s_wx.summary), "%s", wmo_summary((int)code));
    if (city && city[0]) snprintf(s_wx.city, sizeof(s_wx.city), "%s", city);
    s_wx.updated_unix = (uint64_t)time(NULL);
    s_wx.valid = true;

    ESP_LOGI(TAG, "open-meteo: %.1fC feel=%.1f hum=%.0f%% code=%.0f",
             t2, feel, hum, code);
    snprintf(s_wx_src, sizeof(s_wx_src), "openmeteo");
    return 0;
}

int netdata_weather_fetch(const char *city)
{
    if (!s_wx_lock || !xSemaphoreTake(s_wx_lock, pdMS_TO_TICKS(45000)))
        return -5;                       /* 别处正在取，本轮放弃 */

    s_wx_eno = 0;
    s_wx_src[0] = '\0';
    snprintf(s_wx_note, sizeof(s_wx_note), "start");

    /* 三路依次尝试：uapis（HTTPS，字段最全）→ itboy（纯 HTTP，国内稳）
       → Open-Meteo（纯 HTTP，海外可用）。任何一路成功就收手。 */
    int r = fetch_uapis(city);
    if (r != 0) {
        const int e1 = s_wx_eno;
        ESP_LOGW(TAG, "uapis failed (%d eno=%d), try itboy", r, e1);
        r = fetch_itboy(city);
        if (r != 0) {
            ESP_LOGW(TAG, "itboy failed (%d), try open-meteo", r);
            r = fetch_openmeteo(city);
        }
    }

    s_wx_err = r;
    xSemaphoreGive(s_wx_lock);
    return r;
}
