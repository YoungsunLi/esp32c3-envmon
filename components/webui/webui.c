#include "webui.h"

#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "cJSON.h"
#include "devtime.h"
#include "esp_app_desc.h"
#include "esp_http_server.h"
#include "esp_netif.h"
#include "esp_ota_ops.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "history.h"
#include "nvs.h"
#include "readings.h"
#include "sdkconfig.h"
#include "sensors.h"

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

// 传感器操作的错误映射：没接 404，其余 500
static esp_err_t sensor_error(httpd_req_t *req, esp_err_t err)
{
    if (err == ESP_ERR_NOT_FOUND) {
        return httpd_resp_send_err(req, HTTPD_404_NOT_FOUND, "SCD30 not connected");
    }
    return httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, esp_err_to_name(err));
}

static esp_err_t on_readings(httpd_req_t *req)
{
    readings_t r = readings_get();
    char t[16], h[16], c[16], body[96];
    snprintf(body, sizeof body, "{\"temp_c\":%s,\"rh\":%s,\"co2_ppm\":%s}", number(t, r.temp_c, 2),
             number(h, r.rh, 1), number(c, r.co2_ppm, 0));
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
    wifi_ap_record_t ap = {0};
    if (esp_wifi_sta_get_ap_info(&ap) != ESP_OK) {
        ap.ssid[0] = '\0'; // 未连接
    }
    char ssid[80];
    json_string(ssid, sizeof ssid, (const char *)ap.ssid);
    esp_netif_ip_info_t ip = {0};
    ESP_ERROR_CHECK(esp_netif_get_ip_info(esp_netif_get_handle_from_ifkey("WIFI_STA_DEF"), &ip));
    const char *src = devtime_source();
    char src_json[16] = "null";
    if (src != NULL) {
        snprintf(src_json, sizeof src_json, "\"%s\"", src);
    }
    char body[448];
    snprintf(body, sizeof body,
             "{\"name\":\"" CONFIG_ENVMON_DEVICE_NAME "\",\"version\":\"%s\",\"built\":\"%s %s\",\"partition\":\"%s\",\"uptime_s\":%lld,\"free_heap\":%lu,"
             "\"history_days\":%d,\"history_max_days\":%d,\"time\":%lld,\"time_source\":%s,"
             "\"ssid\":\"%s\",\"ip\":\"" IPSTR "\",\"rssi\":%d}",
             app->version, app->date, app->time, esp_ota_get_running_partition()->label,
             (long long)(esp_timer_get_time() / 1000000), (unsigned long)esp_get_free_heap_size(), history_days(),
             HISTORY_DAYS, (long long)time(NULL), src_json, ssid, IP2STR(&ip.ip), ap.rssi);
    return send_json(req, body, HTTPD_RESP_USE_STRLEN);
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

// 季节舒适区存在 NVS：0 自动、1 夏季、2 冬季
static const char *const SEASONS[] = {"auto", "summer", "winter"};

static uint8_t season_load(void)
{
    nvs_handle_t nvs;
    uint8_t v = 0;
    if (nvs_open("envmon", NVS_READONLY, &nvs) == ESP_OK) { // 没存过时命名空间不存在，按自动
        nvs_get_u8(nvs, "season", &v);
        nvs_close(nvs);
    }
    return v;
}

static esp_err_t season_save(uint8_t v)
{
    nvs_handle_t nvs;
    esp_err_t err = nvs_open("envmon", NVS_READWRITE, &nvs);
    if (err != ESP_OK) {
        return err;
    }
    err = nvs_set_u8(nvs, "season", v);
    if (err == ESP_OK) {
        err = nvs_commit(nvs);
    }
    nvs_close(nvs);
    return err;
}

static esp_err_t send_settings(httpd_req_t *req)
{
    scd30_settings_t s;
    esp_err_t err = sensors_scd30_get(&s);
    if (err != ESP_OK && err != ESP_ERR_NOT_FOUND) {
        return sensor_error(req, err);
    }
    char scd30[48] = "null";
    if (err == ESP_OK) {
        snprintf(scd30, sizeof scd30, "{\"asc\":%s,\"altitude_m\":%u}", s.asc ? "true" : "false", s.altitude_m);
    }
    char body[96];
    snprintf(body, sizeof body, "{\"scd30\":%s,\"season\":\"%s\"}", scd30, SEASONS[season_load()]);
    return send_json(req, body, HTTPD_RESP_USE_STRLEN);
}

// 请求体 JSON，字段都可选：asc（布尔）、altitude_m（0~5000）、season（auto|summer|winter）
static esp_err_t on_settings_post(httpd_req_t *req)
{
    char body[128];
    if (read_body(req, body, sizeof body) < 0) {
        return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "body too long or missing");
    }
    cJSON *json = cJSON_Parse(body);
    if (json == NULL) {
        return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "invalid JSON");
    }
    esp_err_t err = ESP_OK;
    const char *bad = NULL;
    cJSON *asc = cJSON_GetObjectItem(json, "asc"), *alt = cJSON_GetObjectItem(json, "altitude_m"),
          *season = cJSON_GetObjectItem(json, "season");
    if (asc != NULL) {
        if (!cJSON_IsBool(asc)) {
            bad = "asc must be true or false";
        } else {
            err = sensors_scd30_set_asc(cJSON_IsTrue(asc));
        }
    }
    if (err == ESP_OK && bad == NULL && alt != NULL) {
        if (!cJSON_IsNumber(alt) || alt->valuedouble < 0 || alt->valuedouble > 5000) {
            bad = "altitude_m must be 0~5000";
        } else {
            err = sensors_scd30_set_altitude(alt->valueint);
        }
    }
    if (err == ESP_OK && bad == NULL && season != NULL) {
        bad = "season must be auto|summer|winter";
        for (uint8_t i = 0; cJSON_IsString(season) && i < 3; i++) {
            if (strcmp(season->valuestring, SEASONS[i]) == 0) {
                err = season_save(i);
                bad = NULL;
                break;
            }
        }
    }
    cJSON_Delete(json);
    if (bad != NULL) {
        return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, bad);
    }
    if (err != ESP_OK) {
        return sensor_error(req, err);
    }
    return send_settings(req);
}

// 请求体 {"ppm":420}，以当前读数为该浓度做强制校准
static esp_err_t on_frc(httpd_req_t *req)
{
    char body[32];
    if (read_body(req, body, sizeof body) < 0) {
        return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "body too long or missing");
    }
    cJSON *json = cJSON_Parse(body);
    cJSON *ppm = cJSON_GetObjectItem(json, "ppm");
    bool ok = cJSON_IsNumber(ppm) && ppm->valueint >= 400 && ppm->valueint <= 2000;
    int value = ok ? ppm->valueint : 0;
    cJSON_Delete(json);
    if (!ok) {
        return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "ppm must be 400~2000");
    }
    esp_err_t err = sensors_scd30_frc(value);
    return err == ESP_OK ? httpd_resp_sendstr(req, "ok") : sensor_error(req, err);
}

static esp_err_t on_heat(httpd_req_t *req)
{
    esp_err_t err = sensors_sht4x_heat();
    return err == ESP_OK ? httpd_resp_sendstr(req, "ok") : sensor_error(req, err);
}

static esp_err_t on_index(httpd_req_t *req)
{
    httpd_resp_set_type(req, "text/html; charset=utf-8");
    return httpd_resp_send(req, (const char *)index_html_start, index_html_end - index_html_start);
}

static esp_err_t on_font(httpd_req_t *req)
{
    httpd_resp_set_type(req, "font/woff2");
    httpd_resp_set_hdr(req, "Cache-Control", "max-age=31536000, immutable");
    return httpd_resp_send(req, (const char *)num_woff2_start, num_woff2_end - num_woff2_start);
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
    httpd_config_t cfg = HTTPD_DEFAULT_CONFIG();
    cfg.max_uri_handlers = 12;
    httpd_handle_t server;
    ESP_ERROR_CHECK(httpd_start(&server, &cfg));
    const httpd_uri_t routes[] = {
        {.uri = "/", .method = HTTP_GET, .handler = on_index},
        {.uri = "/num.woff2", .method = HTTP_GET, .handler = on_font},
        {.uri = "/api/readings", .method = HTTP_GET, .handler = on_readings},
        {.uri = "/api/history", .method = HTTP_GET, .handler = on_history},
        {.uri = "/api/status", .method = HTTP_GET, .handler = on_status},
        {.uri = "/api/time", .method = HTTP_POST, .handler = on_time},
        {.uri = "/api/settings", .method = HTTP_GET, .handler = send_settings},
        {.uri = "/api/settings", .method = HTTP_POST, .handler = on_settings_post},
        {.uri = "/api/scd30/frc", .method = HTTP_POST, .handler = on_frc},
        {.uri = "/api/sht4x/heat", .method = HTTP_POST, .handler = on_heat},
        {.uri = "/api/ota", .method = HTTP_POST, .handler = on_ota},
    };
    for (size_t i = 0; i < sizeof routes / sizeof routes[0]; i++) {
        ESP_ERROR_CHECK(httpd_register_uri_handler(server, &routes[i]));
    }
}
