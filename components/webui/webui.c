#include "webui.h"

#include <assert.h>
#include <math.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "cJSON.h"
#include "comfort.h"
#include "devtime.h"
#include "display.h"
#include "esp_app_desc.h"
#include "esp_http_server.h"
#include "esp_ota_ops.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "history.h"
#include "readings.h"
#include "sdkconfig.h"
#include "sensors.h"
#include "wifi.h"

// 页面和数字字体编译进固件，见 CMakeLists 的 EMBED_FILES
extern const uint8_t index_html_start[] asm("_binary_index_html_start");
extern const uint8_t index_html_end[] asm("_binary_index_html_end");
extern const uint8_t num_woff2_start[] asm("_binary_num_woff2_start");
extern const uint8_t num_woff2_end[] asm("_binary_num_woff2_end");

// JSON 没有 NaN，缺失值输出 null
static const char *number(char out[16], float v, int decimals)
{
    if (isnan(v)) {
        return "null";
    }
    snprintf(out, 16, "%.*f", decimals, v);
    return out;
}

// 仅用于固件内置的短名称，不转义外部输入。
static const char *name_or_null(char out[16], const char *name)
{
    if (name == NULL) {
        return "null";
    }
    snprintf(out, 16, "\"%s\"", name);
    return out;
}

// SSID 来自外部，引号和反斜杠要转义，控制字符丢弃
static void json_string(char *out, size_t cap, const char *s)
{
    size_t n = 0;
    for (; *s && n + 2 < cap; s++) {
        if (*s == '"' || *s == '\\') {
            out[n++] = '\\';
        } else if ((unsigned char)*s < 0x20) {
            continue;
        }
        out[n++] = *s;
    }
    out[n] = '\0';
}

static esp_err_t send_json(httpd_req_t *req, const char *body, ssize_t len)
{
    httpd_resp_set_type(req, "application/json");
    return httpd_resp_send(req, body, len);
}

// 读完整个请求体并加结束符；超长或读失败返回 -1
static int read_body(httpd_req_t *req, char *buf, size_t cap)
{
    if (req->content_len >= cap) {
        return -1;
    }
    size_t got = 0;
    while (got < req->content_len) {
        int n = httpd_req_recv(req, buf + got, req->content_len - got);
        if (n <= 0) {
            return -1;
        }
        got += n;
    }
    buf[got] = '\0';
    return got;
}

// cJSON 用 NUL 结束字符串，非法的 Unicode 转义也可能解成 NUL 并截断字段名或值。
static bool invalid_json_string(const char *s, size_t len)
{
    if (memchr(s, '\0', len)) {
        return true;
    }
    for (size_t i = 0; i < len; i++) {
        if (s[i] != '\\' || s[++i] != 'u') {
            continue;
        }
        const char *hex = s + i + 1;
        if (strspn(hex, "0123456789abcdefABCDEF") < 4 || memcmp(hex, "0000", 4) == 0) {
            return true;
        }
        i += 4;
    }
    return false;
}

// 读请求体并解析 JSON；失败时已回复 400，返回 NULL
static cJSON *parse_body(httpd_req_t *req, char *buf, size_t cap)
{
    int len = read_body(req, buf, cap);
    if (len < 0) {
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "body too long or missing");
        return NULL;
    }
    cJSON *json = invalid_json_string(buf, len) ? NULL : cJSON_Parse(buf);
    if (json == NULL) {
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "invalid JSON");
    }
    return json;
}

static esp_err_t sensor_error(httpd_req_t *req, esp_err_t err)
{
    if (err == ESP_ERR_NOT_FOUND) {
        return httpd_resp_send_err(req, HTTPD_404_NOT_FOUND, "指定的传感器未连接");
    }
    if (err == ESP_ERR_NOT_ALLOWED) {
        err = httpd_resp_set_status(req, "409 Conflict");
        return err == ESP_OK ? httpd_resp_sendstr(req, "请等 CO₂ 连续测量满 3 分钟且读数稳定后再校准") : err;
    }
    return httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, esp_err_to_name(err));
}

static esp_err_t on_readings(httpd_req_t *req)
{
    readings_t r = readings_get();
    char t[16], h[16], c[16], temp_rh[16], co2[16], body[160];
    snprintf(body, sizeof body, "{\"temp_c\":%s,\"rh\":%s,\"co2_ppm\":%s,\"temp_rh_sensor\":%s,\"co2_sensor\":%s}",
             number(t, r.temp_c, 2), number(h, r.rh, 1), number(c, r.co2_ppm, 0),
             name_or_null(temp_rh, r.temp_rh_sensor), name_or_null(co2, r.co2_sensor));
    return send_json(req, body, HTTPD_RESP_USE_STRLEN);
}

// range=1h|1d|3d|7d|30d|all，不认识返回 0
static uint32_t range_minutes(httpd_req_t *req)
{
    char query[16] = "", value[8] = "";
    httpd_req_get_url_query_str(req, query, sizeof query);
    httpd_query_key_value(query, "range", value, sizeof value);
    static const struct {
        const char *key;
        uint32_t minutes;
    } ranges[] = {{"1h", 60}, {"1d", 1440}, {"3d", 3 * 1440}, {"7d", 7 * 1440}, {"30d", 30 * 1440}, {"all", HISTORY_DAYS * 1440}};
    for (size_t i = 0; i < sizeof ranges / sizeof ranges[0]; i++) {
        if (strcmp(value, ranges[i].key) == 0) {
            return ranges[i].minutes;
        }
    }
    return 0;
}

// 一列数字："v1,v2,…"，first 指向第一个点的字段，后续点按 history_point_t 的 3 个 float 步进
static int put_series(char *buf, size_t cap, const float *first, size_t n, int decimals)
{
    int len = 0;
    for (size_t i = 0; i < n; i++) {
        char num[16];
        len += snprintf(buf + len, cap - len, "%s%s", i ? "," : "", number(num, first[i * 3], decimals));
    }
    return len;
}

static esp_err_t on_history(httpd_req_t *req)
{
    uint32_t minutes = range_minutes(req);
    if (minutes == 0) {
        return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "range must be 1h|1d|3d|7d|30d|all");
    }
    size_t n = minutes < 300 ? minutes : 300; // 页面最多画 300 点
    history_point_t *pts = malloc(n * sizeof *pts);
    const size_t cap = 10 * 1024; // 3 列 × 300 点，每个数最长 7 字节
    char *body = malloc(cap);
    assert(pts != NULL && body != NULL);
    time_t t0 = history_query(minutes, pts, n);
    int len = snprintf(body, cap, "{\"t0\":%lld,\"step\":%.1f,\"co2\":[", (long long)t0, minutes * 60.0 / n);
    len += put_series(body + len, cap - len, &pts[0].co2_ppm, n, 0);
    len += snprintf(body + len, cap - len, "],\"temp\":[");
    len += put_series(body + len, cap - len, &pts[0].temp_c, n, 2);
    len += snprintf(body + len, cap - len, "],\"rh\":[");
    len += put_series(body + len, cap - len, &pts[0].rh, n, 1);
    len += snprintf(body + len, cap - len, "]}");
    assert((size_t)len < cap);
    esp_err_t err = send_json(req, body, len);
    free(body);
    free(pts);
    return err;
}

static esp_err_t on_status(httpd_req_t *req)
{
    const esp_app_desc_t *app = esp_app_get_description();
    wifi_status_t w;
    wifi_get_status(&w);
    char net[128] = "\"ssid\":null,\"ip\":null,\"rssi\":null"; // 没连上时三项都是 null
    if (w.current >= 0) {
        char ssid[80];
        json_string(ssid, sizeof ssid, w.saved[w.current].ssid);
        snprintf(net, sizeof net, "\"ssid\":\"%s\",\"ip\":\"%s\",\"rssi\":%d", ssid, w.ip, w.rssi);
    }
    time_t now = time(NULL);
    const devtime_zone_t *zone = devtime_current_zone();
    int offset = devtime_offset_min(zone, now);
    char src[16], body[512];
    snprintf(body, sizeof body,
             "{\"name\":\"%s\",\"version\":\"%s\",\"built\":\"%s %s\",\"partition\":\"%s\",\"uptime_s\":%lld,\"free_heap\":%lu,"
             "\"history_days\":%d,\"history_max_days\":%d,\"time\":%lld,\"time_source\":%s,\"timezone\":\"%s\",\"utc_offset_min\":%d,%s,\"ap\":%s}",
             CONFIG_ENVMON_DEVICE_NAME, app->version, app->date, app->time, esp_ota_get_running_partition()->label,
             (long long)(esp_timer_get_time() / 1000000), (unsigned long)esp_get_free_heap_size(), history_days(),
             HISTORY_DAYS, (long long)now, name_or_null(src, devtime_source()), zone->name, offset, net, w.ap ? "true" : "false");
    return send_json(req, body, HTTPD_RESP_USE_STRLEN);
}

static esp_err_t on_timezones(httpd_req_t *req)
{
    char body[1024] = "[";
    size_t len = 1;
    for (const devtime_zone_t *z = devtime_zones; z->name; z++) {
        int n = snprintf(body + len, sizeof body - len, "%s\"%s\"", len == 1 ? "" : ",", z->name);
        if (n < 0 || (size_t)n >= sizeof body - len) {
            return httpd_resp_send_500(req);
        }
        len += n;
    }
    body[len++] = ']';
    return send_json(req, body, len);
}

// 请求体是 Unix 秒数，浏览器在没有外网时帮设备校时
static esp_err_t on_time(httpd_req_t *req)
{
    char body[24];
    if (read_body(req, body, sizeof body) <= 0) {
        return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "empty body");
    }
    long long now = strtoll(body, NULL, 10);
    if (now < 1700000000) {
        return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "body must be Unix seconds");
    }
    devtime_set(now);
    return httpd_resp_sendstr(req, "ok");
}

// 季节名字和 comfort.h 里 season_t 的顺序一致
static const char *const SEASONS[] = {"auto", "summer", "winter"};

static esp_err_t send_settings(httpd_req_t *req)
{
    co2_settings_t s;
    esp_err_t err = sensors_co2_get(&s);
    if (err != ESP_OK && err != ESP_ERR_NOT_FOUND) {
        return sensor_error(req, err);
    }
    char sensor[64];
    const char *scd30 = "null", *scd4x = "null";
    if (err == ESP_OK) {
        snprintf(sensor, sizeof sensor, "{\"model\":\"%s\",\"asc\":%s,\"altitude_m\":%u}", s.model, s.asc ? "true" : "false", s.altitude_m);
        if (strcmp(s.model, "SCD30") == 0) {
            scd30 = sensor;
        } else {
            scd4x = sensor;
        }
    }
    display_settings_t d = display_get();
    char body[384];
    snprintf(body, sizeof body,
             "{\"scd30\":%s,\"scd4x\":%s,\"season\":\"%s\",\"timezone\":\"%s\",\"screen\":{\"on\":%s,\"brightness\":%u,\"night_brightness\":%u,\"night_from\":%u,\"night_to\":%u,"
             "\"flip\":%s,\"invert\":%s,\"language\":\"%s\",\"height\":%u,\"bgr\":%s}}",
             scd30, scd4x, SEASONS[comfort_season()], devtime_current_zone()->name, d.on ? "true" : "false", d.brightness, d.night_brightness, d.night_from, d.night_to,
             d.flip ? "true" : "false", d.invert ? "true" : "false", d.english ? "en" : "zh", d.height, d.bgr ? "true" : "false");
    return send_json(req, body, HTTPD_RESP_USE_STRLEN);
}

// 屏幕设置的字段，都可选；不合法返回原因，没有屏幕字段时 changed 为 false
static const char *parse_screen(cJSON *json, display_settings_t *d, bool *changed, bool *set_power)
{
    static const struct {
        const char *key;
        uint8_t max;
        size_t offset;
    } NUMBERS[] = {{"brightness", 100, offsetof(display_settings_t, brightness)},
                   {"night_brightness", 100, offsetof(display_settings_t, night_brightness)},
                   {"night_from", 23, offsetof(display_settings_t, night_from)},
                   {"night_to", 23, offsetof(display_settings_t, night_to)}};
    static const struct {
        const char *key;
        size_t offset;
    } BOOLS[] = {{"on", offsetof(display_settings_t, on)}, {"flip", offsetof(display_settings_t, flip)},
                 {"invert", offsetof(display_settings_t, invert)}, {"bgr", offsetof(display_settings_t, bgr)}};
    static char reason[48];
    cJSON *language = cJSON_GetObjectItem(json, "language"), *height = cJSON_GetObjectItem(json, "height");
    *changed = language || height;
    if (height) {
        if (!cJSON_IsNumber(height) || height->valuedouble != height->valueint || !display_height_valid(height->valueint)) {
            return "height must be 240, 280 or 320";
        }
        d->height = height->valueint;
    }
    if (language) {
        const char *name = cJSON_GetStringValue(language);
        d->english = name && strcmp(name, "en") == 0;
        if (!name || (!d->english && strcmp(name, "zh") != 0)) {
            return "language must be zh or en";
        }
    }
    for (size_t i = 0; i < sizeof NUMBERS / sizeof NUMBERS[0]; i++) {
        cJSON *v = cJSON_GetObjectItem(json, NUMBERS[i].key);
        if (v == NULL) {
            continue;
        }
        if (!cJSON_IsNumber(v) || v->valueint < 0 || v->valueint > NUMBERS[i].max) {
            snprintf(reason, sizeof reason, "%s must be 0~%u", NUMBERS[i].key, NUMBERS[i].max);
            return reason;
        }
        *(uint8_t *)((char *)d + NUMBERS[i].offset) = v->valueint;
        *changed = true;
    }
    for (size_t i = 0; i < sizeof BOOLS / sizeof BOOLS[0]; i++) {
        cJSON *v = cJSON_GetObjectItem(json, BOOLS[i].key);
        if (v == NULL) {
            continue;
        }
        if (!cJSON_IsBool(v)) {
            snprintf(reason, sizeof reason, "%s must be true or false", BOOLS[i].key);
            return reason;
        }
        bool *field = (bool *)((char *)d + BOOLS[i].offset);
        *field = cJSON_IsTrue(v);
        if (field == &d->on) {
            *set_power = true;
        }
        *changed = true;
    }
    return NULL;
}

static esp_err_t on_settings_post(httpd_req_t *req)
{
    char body[320];
    cJSON *json = parse_body(req, body, sizeof body);
    if (json == NULL) {
        return ESP_OK;
    }
    const devtime_zone_t *zone = NULL;
    cJSON *tz = cJSON_GetObjectItem(json, "timezone");
    if (tz) {
        const char *name = cJSON_GetStringValue(tz);
        zone = name ? devtime_find_zone(name) : NULL;
        if (!zone) {
            cJSON_Delete(json);
            return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "unknown time zone");
        }
    }
    cJSON *asc = cJSON_GetObjectItem(json, "asc"), *alt = cJSON_GetObjectItem(json, "altitude_m"),
          *model = cJSON_GetObjectItem(json, "co2_sensor"), *season = cJSON_GetObjectItem(json, "season");
    display_settings_t d = display_get();
    bool changed, set_power = false;
    const char *bad = parse_screen(json, &d, &changed, &set_power);
    // 旧客户端不发型号，只能写 SCD30。
    const char *target = model ? cJSON_GetStringValue(model) : "SCD30";
    int max_alt = target && strcmp(target, "SCD30") == 0 ? 5000 : 3000;
    int season_index = 0;
    if (season) {
        const char *name = cJSON_GetStringValue(season);
        while (name && season_index < 3 && strcmp(name, SEASONS[season_index]) != 0) {
            season_index++;
        }
        if (!name || season_index == 3) {
            bad = "season must be auto|summer|winter";
        }
    }
    if (!target) {
        bad = "co2_sensor must be a model name";
    } else if (asc && !cJSON_IsBool(asc)) {
        bad = "asc must be true or false";
    } else if (alt && (!cJSON_IsNumber(alt) || alt->valuedouble != alt->valueint || alt->valueint < 0 || alt->valueint > max_alt)) {
        bad = "altitude_m must be an integer in 0~5000 (SCD30) or 0~3000 (SCD4x)";
    }
    if (bad) {
        cJSON_Delete(json);
        return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, bad);
    }
    esp_err_t err = ESP_OK;
    if (asc || alt) {
        bool on = cJSON_IsTrue(asc);
        uint16_t meters = alt ? alt->valueint : 0;
        err = sensors_co2_set(target, asc ? &on : NULL, alt ? &meters : NULL);
    }
    if (err == ESP_OK && season) {
        err = comfort_set_season(season_index);
    }
    if (err == ESP_OK && zone) {
        err = devtime_set_timezone(zone);
    }
    cJSON_Delete(json);
    if (err == ESP_OK && changed) {
        err = display_set(d, set_power);
    }
    return err == ESP_OK ? send_settings(req) : sensor_error(req, err);
}

static esp_err_t on_frc(httpd_req_t *req)
{
    char body[96];
    cJSON *json = parse_body(req, body, sizeof body);
    if (json == NULL) {
        return ESP_OK;
    }
    cJSON *ppm = cJSON_GetObjectItem(json, "ppm");
    const char *model = req->user_ctx ? req->user_ctx : cJSON_GetStringValue(cJSON_GetObjectItem(json, "co2_sensor"));
    if (!model || !cJSON_IsNumber(ppm) || ppm->valuedouble != ppm->valueint || ppm->valueint < 400 || ppm->valueint > 2000) {
        cJSON_Delete(json);
        return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "请指定传感器型号和 400–2000 ppm 的整数参考值");
    }
    esp_err_t err = sensors_co2_frc(model, ppm->valueint);
    cJSON_Delete(json);
    return err == ESP_OK ? httpd_resp_sendstr(req, "ok") : sensor_error(req, err);
}

static esp_err_t on_heat(httpd_req_t *req)
{
    esp_err_t err = sensors_sht4x_heat();
    if (err == ESP_ERR_NOT_ALLOWED) {
        err = httpd_resp_set_status(req, "409 Conflict");
        return err == ESP_OK ? httpd_resp_sendstr(req, "仅支持 SHT4x，请等温度读数恢复且低于 65 °C 后再试") : err;
    }
    return err == ESP_OK ? httpd_resp_sendstr(req, "ok") : sensor_error(req, err);
}

// 网络状态：target 是正在处理的网络（空表示空闲），saved 是已保存列表
static esp_err_t on_wifi(httpd_req_t *req)
{
    wifi_status_t w;
    wifi_get_status(&w);
    char body[768], s[80];
    json_string(s, sizeof s, w.target);
    int len = snprintf(body, sizeof body, "{\"target\":\"%s\",\"ap\":%s,\"saved\":[", s, w.ap ? "true" : "false");
    for (size_t i = 0; i < w.count; i++) {
        json_string(s, sizeof s, w.saved[i].ssid);
        len += snprintf(body + len, sizeof body - len, "%s{\"ssid\":\"%s\",\"connected\":%s,\"last\":%lu}", i ? "," : "", s,
                        (int)i == w.current ? "true" : "false", (unsigned long)w.saved[i].last);
    }
    len += snprintf(body + len, sizeof body - len, "]}");
    assert((size_t)len < sizeof body);
    return send_json(req, body, len);
}

static esp_err_t on_wifi_scan(httpd_req_t *req)
{
    const size_t max = 20, cap = 2048; // 每项最长 88 字节
    wifi_ap_t *found = malloc(max * sizeof *found);
    char *body = malloc(cap);
    assert(found != NULL && body != NULL);
    int n = wifi_scan(found, max);
    esp_err_t err;
    if (n < 0) {
        httpd_resp_set_status(req, "503 Service Unavailable");
        err = httpd_resp_sendstr(req, "connecting, retry in a few seconds");
    } else {
        int len = snprintf(body, cap, "[");
        for (int i = 0; i < n; i++) {
            char s[80];
            json_string(s, sizeof s, found[i].ssid);
            len += snprintf(body + len, cap - len, "%s{\"ssid\":\"%s\",\"rssi\":%d}", i ? "," : "", s, found[i].rssi);
        }
        len += snprintf(body + len, cap - len, "]");
        assert((size_t)len < cap);
        err = send_json(req, body, len);
    }
    free(found);
    free(body);
    return err;
}

// 请求体里的 ssid 字段，1~32 字节；不合法返回 NULL
static const char *json_ssid(cJSON *json)
{
    cJSON *s = cJSON_GetObjectItem(json, "ssid");
    if (!cJSON_IsString(s) || s->valuestring[0] == '\0' || strlen(s->valuestring) > 32) {
        return NULL;
    }
    return s->valuestring;
}

static esp_err_t wifi_error(httpd_req_t *req, esp_err_t err)
{
    switch (err) {
    case ESP_OK:
        return httpd_resp_sendstr(req, "ok");
    case ESP_ERR_NOT_FOUND:
        return httpd_resp_send_err(req, HTTPD_404_NOT_FOUND, "not a saved network");
    case ESP_ERR_NO_MEM: {
        char full[48];
        snprintf(full, sizeof full, "at most %d networks, delete one first", WIFI_MAX_SAVED);
        return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, full);
    }
    case ESP_ERR_INVALID_STATE:
        return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "network in use, switch to another first");
    default:
        return httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, esp_err_to_name(err));
    }
}

// 请求体 {"ssid":"…","password":"…"}，密码可省略或留空；存入后立即尝试连接
static esp_err_t on_wifi_add(httpd_req_t *req)
{
    char body[256];
    cJSON *json = parse_body(req, body, sizeof body);
    if (json == NULL) {
        return ESP_OK;
    }
    const char *ssid = json_ssid(json);
    cJSON *pw = cJSON_GetObjectItem(json, "password");
    const char *password = cJSON_IsString(pw) ? pw->valuestring : "";
    size_t n = strlen(password);
    const char *bad = ssid == NULL ? "ssid must be 1~32 bytes" : (n != 0 && (n < 8 || n > 63)) ? "password must be empty or 8~63 bytes" : NULL;
    esp_err_t err = bad != NULL ? httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, bad) : wifi_error(req, wifi_add(ssid, password));
    cJSON_Delete(json);
    return err;
}

// 请求体 {"ssid":"…"}，交给 wifi_connect / wifi_remove
static esp_err_t with_ssid(httpd_req_t *req, esp_err_t (*op)(const char *))
{
    char body[96];
    cJSON *json = parse_body(req, body, sizeof body);
    if (json == NULL) {
        return ESP_OK;
    }
    const char *ssid = json_ssid(json);
    esp_err_t err = ssid == NULL ? httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "ssid must be 1~32 bytes") : wifi_error(req, op(ssid));
    cJSON_Delete(json);
    return err;
}

static esp_err_t on_wifi_connect(httpd_req_t *req)
{
    return with_ssid(req, wifi_connect);
}

static esp_err_t on_wifi_delete(httpd_req_t *req)
{
    return with_ssid(req, wifi_remove);
}

static esp_err_t send_asset(httpd_req_t *req, const char *type, const uint8_t *start, const uint8_t *end)
{
    esp_err_t err = httpd_resp_set_type(req, type);
    return err == ESP_OK ? httpd_resp_send(req, (const char *)start, end - start) : err;
}

static esp_err_t on_index(httpd_req_t *req)
{
    return send_asset(req, "text/html; charset=utf-8", index_html_start, index_html_end);
}

static esp_err_t on_font(httpd_req_t *req)
{
    esp_err_t err = httpd_resp_set_hdr(req, "Cache-Control", "max-age=31536000, immutable");
    return err == ESP_OK ? send_asset(req, "font/woff2", num_woff2_start, num_woff2_end) : err;
}

// 请求体就是固件镜像，写进另一个 OTA 分区后重启；镜像头部由 esp_ota_write 校验
static esp_err_t on_ota(httpd_req_t *req)
{
    const esp_partition_t *target = esp_ota_get_next_update_partition(NULL);
    esp_ota_handle_t ota;
    esp_err_t err = esp_ota_begin(target, OTA_WITH_SEQUENTIAL_WRITES, &ota);
    if (err != ESP_OK) {
        return httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, esp_err_to_name(err));
    }
    char buf[1024];
    for (size_t remaining = req->content_len; remaining > 0;) {
        int n = httpd_req_recv(req, buf, remaining < sizeof buf ? remaining : sizeof buf);
        if (n <= 0) {
            esp_ota_abort(ota);
            return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "body truncated");
        }
        err = esp_ota_write(ota, buf, n);
        if (err != ESP_OK) {
            esp_ota_abort(ota);
            return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, esp_err_to_name(err));
        }
        remaining -= n;
    }
    err = esp_ota_end(ota);
    if (err == ESP_OK) {
        err = esp_ota_set_boot_partition(target);
    }
    if (err != ESP_OK) {
        return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, esp_err_to_name(err));
    }
    httpd_resp_sendstr(req, "ok, rebooting\n");
    vTaskDelay(pdMS_TO_TICKS(500)); // 让响应先发出去
    esp_restart();
}

void webui_start(void)
{
    const httpd_uri_t routes[] = {
        {.uri = "/", .method = HTTP_GET, .handler = on_index},
        {.uri = "/num.woff2", .method = HTTP_GET, .handler = on_font},
        {.uri = "/api/readings", .method = HTTP_GET, .handler = on_readings},
        {.uri = "/api/history", .method = HTTP_GET, .handler = on_history},
        {.uri = "/api/status", .method = HTTP_GET, .handler = on_status},
        {.uri = "/api/time", .method = HTTP_POST, .handler = on_time},
        {.uri = "/api/timezones", .method = HTTP_GET, .handler = on_timezones},
        {.uri = "/api/settings", .method = HTTP_GET, .handler = send_settings},
        {.uri = "/api/settings", .method = HTTP_POST, .handler = on_settings_post},
        {.uri = "/api/scd30/frc", .method = HTTP_POST, .handler = on_frc, .user_ctx = "SCD30"},
        {.uri = "/api/co2/frc", .method = HTTP_POST, .handler = on_frc},
        {.uri = "/api/sht4x/heat", .method = HTTP_POST, .handler = on_heat},
        {.uri = "/api/wifi", .method = HTTP_GET, .handler = on_wifi},
        {.uri = "/api/wifi", .method = HTTP_POST, .handler = on_wifi_add},
        {.uri = "/api/wifi/scan", .method = HTTP_POST, .handler = on_wifi_scan},
        {.uri = "/api/wifi/connect", .method = HTTP_POST, .handler = on_wifi_connect},
        {.uri = "/api/wifi/delete", .method = HTTP_POST, .handler = on_wifi_delete},
        {.uri = "/api/ota", .method = HTTP_POST, .handler = on_ota},
    };
    httpd_config_t cfg = HTTPD_DEFAULT_CONFIG();
    cfg.lru_purge_enable = true;
    cfg.max_uri_handlers = sizeof routes / sizeof routes[0];
    httpd_handle_t server;
    ESP_ERROR_CHECK(httpd_start(&server, &cfg));
    for (size_t i = 0; i < cfg.max_uri_handlers; i++) {
        ESP_ERROR_CHECK(httpd_register_uri_handler(server, &routes[i]));
    }
}
