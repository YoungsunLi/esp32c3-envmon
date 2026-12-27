#include "devtime.h"

#include <stdatomic.h>
#include <stdbool.h>
#include <sys/time.h>

#include "esp_netif_sntp.h"
#include "nvs.h"

static bool synced_by_sntp, set_by_browser;
static nvs_handle_t nvs;
// 显示任务和 HTTP 任务共享不可变规则，不在运行时反复分配全局 TZ 环境变量。
static _Atomic(const devtime_zone_t *) current;

const devtime_zone_t *devtime_current_zone(void)
{
    return current;
}

esp_err_t devtime_set_timezone(const devtime_zone_t *zone)
{
    if (current == zone) {
        return ESP_OK;
    }
    esp_err_t err = nvs_set_str(nvs, "timezone", zone->name);
    if (err == ESP_OK) {
        err = nvs_commit(nvs);
    }
    if (err == ESP_OK) {
        current = zone;
    }
    return err;
}

// sntp_get_sync_status() 读一次就复位，所以用回调记住
static void on_sntp_sync(struct timeval *tv)
{
    synced_by_sntp = true;
}

void devtime_start(void)
{
    ESP_ERROR_CHECK(nvs_open("envmon", NVS_READWRITE, &nvs));
    char name[32];
    size_t len = sizeof name;
    esp_err_t err = nvs_get_str(nvs, "timezone", name, &len);
    if (err != ESP_ERR_NVS_NOT_FOUND && err != ESP_ERR_NVS_INVALID_LENGTH && err != ESP_ERR_NVS_TYPE_MISMATCH) {
        ESP_ERROR_CHECK(err);
    }
    const devtime_zone_t *zone = err == ESP_OK ? devtime_find_zone(name) : NULL;
    current = zone ? zone : devtime_find_zone("UTC+08:00");
    esp_sntp_config_t cfg = ESP_NETIF_SNTP_DEFAULT_CONFIG_MULTIPLE(2, ESP_SNTP_SERVER_LIST("ntp.aliyun.com", "cn.pool.ntp.org"));
    cfg.sync_cb = on_sntp_sync;
    ESP_ERROR_CHECK(esp_netif_sntp_init(&cfg));
}

const char *devtime_source(void)
{
    if (synced_by_sntp) {
        return "sntp";
    }
    return set_by_browser ? "browser" : NULL;
}

void devtime_set(time_t now)
{
    struct timeval tv = {.tv_sec = now};
    settimeofday(&tv, NULL);
    set_by_browser = true;
}
