#include "webui.h"

#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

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
#include "readings.h"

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
    char body[400];
    snprintf(body, sizeof body,
             "{\"version\":\"%s\",\"built\":\"%s %s\",\"partition\":\"%s\",\"uptime_s\":%lld,\"free_heap\":%lu,"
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
    char body[24] = "";
    int n = httpd_req_recv(req, body, sizeof body - 1);
    if (n <= 0) {
        return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "empty body");
    }
    body[n] = '\0';
    long long now = strtoll(body, NULL, 10);
    if (now < 1700000000) {
        return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "body must be Unix seconds");
    }
    devtime_set(now);
    return httpd_resp_sendstr(req, "ok");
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
        {.uri = "/api/readings", .method = HTTP_GET, .handler = on_readings},
        {.uri = "/api/history", .method = HTTP_GET, .handler = on_history},
        {.uri = "/api/status", .method = HTTP_GET, .handler = on_status},
        {.uri = "/api/time", .method = HTTP_POST, .handler = on_time},
        {.uri = "/api/ota", .method = HTTP_POST, .handler = on_ota},
    };
    for (size_t i = 0; i < sizeof routes / sizeof routes[0]; i++) {
        ESP_ERROR_CHECK(httpd_register_uri_handler(server, &routes[i]));
    }
}
