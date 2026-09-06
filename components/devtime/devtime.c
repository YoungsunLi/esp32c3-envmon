#include "devtime.h"

#include <stdbool.h>
#include <stdlib.h>
#include <sys/time.h>

#include "esp_netif_sntp.h"

static bool synced_by_sntp, set_by_browser;

// sntp_get_sync_status() 读一次就复位，所以用回调记住
static void on_sntp_sync(struct timeval *tv)
{
    synced_by_sntp = true;
}

void devtime_start(void)
{
    setenv("TZ", "CST-8", 1); // 东八区，无夏令时
    tzset();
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
