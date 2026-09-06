#include "webui.h"

#include <math.h>
#include <stdio.h>

#include "esp_http_server.h"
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

void webui_start(void)
{
    httpd_config_t cfg = HTTPD_DEFAULT_CONFIG();
    httpd_handle_t server;
    ESP_ERROR_CHECK(httpd_start(&server, &cfg));
    httpd_uri_t readings = {.uri = "/api/readings", .method = HTTP_GET, .handler = on_readings};
    ESP_ERROR_CHECK(httpd_register_uri_handler(server, &readings));
}
