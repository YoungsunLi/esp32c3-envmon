#include "webui.h"

#include <math.h>
#include <stdio.h>

#include "esp_http_server.h"
#include "esp_ota_ops.h"
#include "esp_system.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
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

static esp_err_t on_readings(httpd_req_t *req)
{
    readings_t r = readings_get();
    char t[16], h[16], c[16], body[96];
    snprintf(body, sizeof body, "{\"temp_c\":%s,\"rh\":%s,\"co2_ppm\":%s}", number(t, r.temp_c, 2),
             number(h, r.rh, 1), number(c, r.co2_ppm, 0));
    httpd_resp_set_type(req, "application/json");
    return httpd_resp_send(req, body, HTTPD_RESP_USE_STRLEN);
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
    httpd_handle_t server;
    ESP_ERROR_CHECK(httpd_start(&server, &cfg));
    httpd_uri_t readings = {.uri = "/api/readings", .method = HTTP_GET, .handler = on_readings};
    ESP_ERROR_CHECK(httpd_register_uri_handler(server, &readings));
    httpd_uri_t ota = {.uri = "/api/ota", .method = HTTP_POST, .handler = on_ota};
    ESP_ERROR_CHECK(httpd_register_uri_handler(server, &ota));
}
