// Wi-Fi 凭据存 NVS，最多 WIFI_MAX_SAVED 个。开机和掉线时自动连接，有多个网络时按信号从强到弱依次试；
// 一个都连不上就开热点 <设备名>-setup（开放网络，192.168.4.1），连上后关掉。主机名和 mDNS 名都是设备名。
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "esp_err.h"

#define WIFI_MAX_SAVED 5

typedef struct {
    char ssid[33];
    int8_t rssi;
} wifi_ap_t;

typedef struct {
    char ssid[33];
    uint32_t last; // 上次连接的 Unix 秒数，没连过为 0
} wifi_saved_t;

typedef struct {
    char target[33]; // 正在尝试的网络，空表示没在连
    bool ap;         // 热点是否开着
    int current;     // 连着的网络在 saved 里的下标，没连是 -1，这时下面两项没有值
    char ip[16];
    int8_t rssi;
    size_t count;
    wifi_saved_t saved[WIFI_MAX_SAVED];
} wifi_status_t;

// 启动网络栈、Wi-Fi 和 mDNS，连接在后台任务里进行；没有保存过网络时用 menuconfig 里的凭据做种子
void wifi_start(void);
void wifi_get_status(wifi_status_t *out);
// 附近的网络按信号从强到弱，同名只留最强的，隐藏网络不列；正在连接时不能扫描，返回 -1
int wifi_scan(wifi_ap_t *out, size_t max);
// 存入（同名覆盖密码）并立即尝试连接；满了返回 ESP_ERR_NO_MEM
esp_err_t wifi_add(const char *ssid, const char *password);
// 切换到已保存的网络，连不上会退回；不存在返回 ESP_ERR_NOT_FOUND
esp_err_t wifi_connect(const char *ssid);
// 已连接、正在连接或排队中的网络不能删，返回 ESP_ERR_INVALID_STATE；不存在返回 ESP_ERR_NOT_FOUND
esp_err_t wifi_remove(const char *ssid);
