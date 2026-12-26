#include "wifi.h"

#include <assert.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "esp_event.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_system.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/event_groups.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "mdns.h"
#include "nvs.h"
#include "sdkconfig.h"

static const char *TAG = "wifi";

#define AP_NAME CONFIG_ENVMON_DEVICE_NAME "-setup"
#define SCAN_MAX 20

#define BIT_STARTED BIT0
#define BIT_GOT_IP BIT1
#define BIT_OTHER_DISCONNECT BIT2
#define BIT_REQUEST BIT3
#define BIT_STOP BIT4
#define BIT_STOPPED BIT5
#define BIT_AUTH_FAILED BIT6
#define DISCONNECT_BITS (BIT_AUTH_FAILED | BIT_OTHER_DISCONNECT)

typedef struct {
    char ssid[33];
    char password[65];
    uint32_t last;
} net_t;

static EventGroupHandle_t events;
static SemaphoreHandle_t scan_lock; // 驱动同一时刻只能有一个扫描
static nvs_handle_t nvs;
static esp_netif_t *sta;

// 以下都由 lock 保护，只有连接任务写 current 和 target，所以任务自己读它们不加锁；nets 在 NVS 里有一份，其余只在内存
static SemaphoreHandle_t lock;
static net_t nets[WIFI_MAX_SAVED];
static size_t count;
static int current = -1; // 连着的网络在 nets 里的下标
static char target[33];  // 正在连接的网络，重试结束前不能删
static char request[33]; // 网页要求连的，任务取走后清空
static bool ap_on;

static void save(void)
{
    ESP_ERROR_CHECK(count ? nvs_set_blob(nvs, "wifi", nets, count * sizeof nets[0]) : nvs_erase_key(nvs, "wifi"));
    ESP_ERROR_CHECK(nvs_commit(nvs));
}

static void load(void)
{
    size_t len = sizeof nets;
    esp_err_t err = nvs_get_blob(nvs, "wifi", nets, &len);
    if (err == ESP_OK && len % sizeof nets[0] == 0) {
        count = len / sizeof nets[0];
    } else if (err != ESP_ERR_NVS_NOT_FOUND) {
        ESP_LOGW(TAG, "saved networks unreadable (%s, %u bytes), starting empty", esp_err_to_name(err), (unsigned)len);
    }
    if (count == 0 && CONFIG_ENVMON_WIFI_SSID[0] != '\0') { // menuconfig 里的凭据只做种子，之后在网页上管理
        strlcpy(nets[0].ssid, CONFIG_ENVMON_WIFI_SSID, sizeof nets[0].ssid);
        strlcpy(nets[0].password, CONFIG_ENVMON_WIFI_PASSWORD, sizeof nets[0].password);
        count = 1;
        save();
    }
}

static int find(const char *ssid)
{
    for (size_t i = 0; i < count; i++) {
        if (strcmp(nets[i].ssid, ssid) == 0) {
            return i;
        }
    }
    return -1;
}

// 记下连接时间；对上时间之前的值没意义，页面只显示到天，同一天不重复写 flash
static void touch(int idx)
{
    uint32_t now = time(NULL);
    if (now < 1700000000 || now / 86400 == nets[idx].last / 86400) {
        return;
    }
    nets[idx].last = now;
    save();
}

// 让任务去连；调用时持有 lock
static void ask(const char *ssid)
{
    strcpy(request, ssid);
    xEventGroupSetBits(events, BIT_REQUEST);
}

static void on_event(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    if (base == IP_EVENT) {
        ip_event_got_ip_t *e = data;
        ESP_LOGI(TAG, "got ip " IPSTR, IP2STR(&e->ip_info.ip));
        xEventGroupSetBits(events, BIT_GOT_IP);
    } else if (id == WIFI_EVENT_STA_START) {
        xEventGroupSetBits(events, BIT_STARTED);
    } else {
        wifi_event_sta_disconnected_t *e = data;
        ESP_LOGI(TAG, "disconnected from %.*s, reason %d", e->ssid_len, e->ssid, e->reason);
        bool auth_failed = e->reason == WIFI_REASON_AUTH_EXPIRE || e->reason == WIFI_REASON_AUTH_FAIL;
        xEventGroupSetBits(events, auth_failed ? BIT_AUTH_FAILED : BIT_OTHER_DISCONNECT);
    }
}

// 热点和 STA 同时工作，配网时手机不掉线
static void set_ap(bool on)
{
    if (on == ap_on) {
        return;
    }
    ESP_ERROR_CHECK(esp_wifi_set_mode(on ? WIFI_MODE_APSTA : WIFI_MODE_STA));
    if (on) {
        wifi_config_t cfg = {.ap = {.ssid = AP_NAME, .max_connection = 2, .authmode = WIFI_AUTH_OPEN}};
        ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_AP, &cfg));
        ESP_LOGW(TAG, "no saved network reachable, hotspot %s is up, open http://192.168.4.1/", AP_NAME);
    } else {
        ESP_LOGI(TAG, "hotspot down");
    }
    xSemaphoreTake(lock, portMAX_DELAY);
    ap_on = on;
    xSemaphoreGive(lock);
}

static void lost(void)
{
    xSemaphoreTake(lock, portMAX_DELAY);
    if (current >= 0) {
        touch(current);
        current = -1;
    }
    xSemaphoreGive(lock);
}

static void stop_task(void)
{
    xEventGroupSetBits(events, BIT_STOP);
    xEventGroupWaitBits(events, BIT_STOPPED, pdFALSE, pdFALSE, portMAX_DELAY);
}

// 只在不持锁、驱动调用已返回的等待点退出，不能在扫描或写 NVS 途中强删任务。
static EventBits_t wait_for(EventBits_t mask, BaseType_t clear, TickType_t timeout)
{
    EventBits_t bits = xEventGroupWaitBits(events, mask | BIT_STOP, clear, pdFALSE, timeout);
    if (bits & BIT_STOP) {
        xEventGroupSetBits(events, BIT_STOPPED);
        vTaskDelete(NULL);
    }
    return bits & mask;
}

static void disconnect(void)
{
    esp_err_t err = esp_wifi_disconnect();
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "disconnect: %s", esp_err_to_name(err));
    }
    wait_for(DISCONNECT_BITS, pdTRUE, pdMS_TO_TICKS(2000));
}

static bool connect_sta(wifi_config_t *cfg)
{
    TimeOut_t start;
    TickType_t remaining = pdMS_TO_TICKS(15000);
    for (int i = 0; i < 2; i++) {
        xSemaphoreTake(scan_lock, portMAX_DELAY); // connect 会中止正在进行的网页扫描
        if (i == 0) {
            xEventGroupClearBits(events, BIT_GOT_IP | DISCONNECT_BITS);
            ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_STA, cfg));
            vTaskSetTimeOutState(&start);
        } else if (xTaskCheckForTimeOut(&start, &remaining) != pdFALSE) {
            xSemaphoreGive(scan_lock);
            return false;
        } else {
            // 不重设 STA 配置，让驱动沿用失败后的扫描策略。
            ESP_LOGI(TAG, "retrying after authentication failure");
        }
        esp_err_t err = esp_wifi_connect();
        xSemaphoreGive(scan_lock);
        if (err != ESP_OK) {
            ESP_LOGW(TAG, "connect: %s", esp_err_to_name(err));
            return false;
        }
        EventBits_t bits = wait_for(BIT_GOT_IP | DISCONNECT_BITS, pdTRUE, remaining);
        if (bits == 0) {
            disconnect(); // 超时后须先终止驱动里的尝试，才能再次 connect
        }
        if (bits != BIT_AUTH_FAILED) {
            return bits == BIT_GOT_IP;
        }
    }
    return false;
}

static bool attempt(const char *ssid)
{
    wifi_config_t cfg = {0};
    xSemaphoreTake(lock, portMAX_DELAY);
    int idx = find(ssid);
    if (idx >= 0) {
        memcpy(cfg.sta.ssid, nets[idx].ssid, sizeof cfg.sta.ssid);
        memcpy(cfg.sta.password, nets[idx].password, sizeof cfg.sta.password);
        strcpy(target, ssid);
    }
    xSemaphoreGive(lock);
    if (idx < 0) {
        return false; // 排队期间被删了
    }
    cfg.sta.threshold.authmode = cfg.sta.password[0] ? WIFI_AUTH_WPA2_PSK : WIFI_AUTH_OPEN;
    ESP_LOGI(TAG, "connecting to %s", ssid);
    if (current >= 0) {
        vTaskDelay(pdMS_TO_TICKS(500)); // 切换是网页发起的，让那个请求的响应先发出去
        disconnect();
        lost();
    }
    if (!connect_sta(&cfg)) {
        ESP_LOGW(TAG, "%s failed", ssid);
        return false;
    }
    xSemaphoreTake(lock, portMAX_DELAY);
    current = find(ssid); // 尝试期间不能删 target，但删除其他条目会让下标移动
    touch(current);
    xSemaphoreGive(lock);
    ESP_LOGI(TAG, "connected to %s", ssid);
    return true;
}

// 扫描后按信号从强到弱试已保存的，扫不到的（隐藏网络）最后盲试
static bool try_saved(const char *tried_ssid)
{
    char saved[WIFI_MAX_SAVED][33];
    size_t n = 0;
    xSemaphoreTake(lock, portMAX_DELAY);
    for (size_t i = 0; i < count; i++) {
        if (strcmp(nets[i].ssid, tried_ssid) != 0) {
            strcpy(saved[n++], nets[i].ssid);
        }
    }
    xSemaphoreGive(lock);
    if (n < 2) {
        return n == 1 && attempt(saved[0]); // 无需排序，esp_wifi_connect 自己会扫描
    }
    wifi_ap_t found[SCAN_MAX];
    int seen = wifi_scan(found, SCAN_MAX);
    bool tried[WIFI_MAX_SAVED] = {0};
    for (int i = 0; i < seen; i++) {
        for (size_t j = 0; j < n; j++) {
            if (!tried[j] && strcmp(found[i].ssid, saved[j]) == 0) {
                tried[j] = true;
                if (attempt(saved[j])) {
                    return true;
                }
            }
        }
    }
    for (size_t j = 0; j < n; j++) {
        if (!tried[j] && attempt(saved[j])) {
            return true;
        }
    }
    return false;
}

// 网页指定的先试，连不上就退回按信号强度选
static bool connect_any(void)
{
    char want[33];
    xSemaphoreTake(lock, portMAX_DELAY);
    strcpy(want, request);
    strcpy(target, want);
    request[0] = '\0';
    xEventGroupClearBits(events, BIT_REQUEST);
    xSemaphoreGive(lock);
    bool ok = (want[0] != '\0' && attempt(want)) || try_saved(want);
    xSemaphoreTake(lock, portMAX_DELAY);
    target[0] = '\0';
    xSemaphoreGive(lock);
    return ok;
}

static void task(void *arg)
{
    wait_for(BIT_STARTED, pdTRUE, portMAX_DELAY);
    for (;;) {
        if (!connect_any()) {
            set_ap(true);
            wait_for(BIT_REQUEST, pdFALSE, pdMS_TO_TICKS(30000)); // 每 30 秒重试，有新请求就不等
            continue;
        }
        // 热点再留 10 秒，让配网页面拿到结果
        if (ap_on && !wait_for(DISCONNECT_BITS, pdFALSE, pdMS_TO_TICKS(10000))) {
            set_ap(false);
        }
        EventBits_t bits = wait_for(DISCONNECT_BITS | BIT_REQUEST, pdFALSE, portMAX_DELAY);
        if (bits & DISCONNECT_BITS) {
            xEventGroupClearBits(events, DISCONNECT_BITS);
            lost();
            ESP_LOGW(TAG, "connection lost, reconnecting");
        }
    }
}

void wifi_start(void)
{
    lock = xSemaphoreCreateMutex();
    scan_lock = xSemaphoreCreateMutex();
    events = xEventGroupCreate();
    ESP_ERROR_CHECK(nvs_open("envmon", NVS_READWRITE, &nvs));
    load();

    ESP_ERROR_CHECK(esp_netif_init());
    ESP_ERROR_CHECK(esp_event_loop_create_default());
    sta = esp_netif_create_default_wifi_sta();
    ESP_ERROR_CHECK(esp_netif_set_hostname(sta, CONFIG_ENVMON_DEVICE_NAME));
    esp_netif_create_default_wifi_ap();

    wifi_init_config_t init = WIFI_INIT_CONFIG_DEFAULT();
    ESP_ERROR_CHECK(esp_wifi_init(&init));
    ESP_ERROR_CHECK(esp_wifi_set_storage(WIFI_STORAGE_RAM)); // 凭据自己存，不让驱动每次 set_config 都写 flash
    ESP_ERROR_CHECK(esp_event_handler_register(WIFI_EVENT, WIFI_EVENT_STA_START, on_event, NULL));
    ESP_ERROR_CHECK(esp_event_handler_register(WIFI_EVENT, WIFI_EVENT_STA_DISCONNECTED, on_event, NULL));
    ESP_ERROR_CHECK(esp_event_handler_register(IP_EVENT, IP_EVENT_STA_GOT_IP, on_event, NULL));
    ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_STA));
    ESP_ERROR_CHECK(esp_wifi_start());

    ESP_ERROR_CHECK(mdns_init());
    ESP_ERROR_CHECK(mdns_hostname_set(CONFIG_ENVMON_DEVICE_NAME));
    if (xTaskCreate(task, "wifi", 4096, NULL, 3, NULL) != pdPASS) {
        abort();
    }
    // 关机回调逆序执行，须先让重连任务退出，否则 esp_wifi_stop 发出的掉线事件会触发重连。
    ESP_ERROR_CHECK(esp_register_shutdown_handler(stop_task));
}

void wifi_get_status(wifi_status_t *out)
{
    xSemaphoreTake(lock, portMAX_DELAY);
    strcpy(out->target, request[0] ? request : target); // 网页会把其他网络视为指定网络失败后的回退
    out->ap = ap_on;
    out->current = -1;
    wifi_ap_record_t ap;
    if (current >= 0 && esp_wifi_sta_get_ap_info(&ap) == ESP_OK) { // 掉线后到任务清掉 current 之前以驱动为准
        esp_netif_ip_info_t ip;
        ESP_ERROR_CHECK(esp_netif_get_ip_info(sta, &ip));
        out->current = current;
        out->rssi = ap.rssi;
        esp_ip4addr_ntoa(&ip.ip, out->ip, sizeof out->ip);
    }
    out->count = count;
    for (size_t i = 0; i < count; i++) {
        strcpy(out->saved[i].ssid, nets[i].ssid);
        out->saved[i].last = nets[i].last;
    }
    xSemaphoreGive(lock);
}

int wifi_scan(wifi_ap_t *out, size_t max)
{
    xSemaphoreTake(scan_lock, portMAX_DELAY);
    int n = -1;
    esp_err_t err = esp_wifi_scan_start(NULL, true);
    if (err == ESP_OK) {
        uint16_t got = 30;
        wifi_ap_record_t *recs = malloc(got * sizeof *recs);
        assert(recs != NULL);
        ESP_ERROR_CHECK(esp_wifi_scan_get_ap_records(&got, recs)); // 顺便释放驱动里的扫描结果
        n = 0;
        for (uint16_t i = 0; i < got && (size_t)n < max; i++) { // 驱动已按信号排序，同名只留第一个
            const char *ssid = (const char *)recs[i].ssid;
            bool dup = ssid[0] == '\0';
            for (int j = 0; j < n && !dup; j++) {
                dup = strcmp(out[j].ssid, ssid) == 0;
            }
            if (!dup) {
                strlcpy(out[n].ssid, ssid, sizeof out[n].ssid);
                out[n++].rssi = recs[i].rssi;
            }
        }
        free(recs);
    } else if (err != ESP_ERR_WIFI_STATE && err != ESP_ERR_WIFI_NOT_STARTED) {
        ESP_ERROR_CHECK(err);
    }
    xSemaphoreGive(scan_lock);
    return n;
}

esp_err_t wifi_add(const char *ssid, const char *password)
{
    xSemaphoreTake(lock, portMAX_DELAY);
    int i = find(ssid);
    esp_err_t err = ESP_OK;
    if (i < 0 && count == WIFI_MAX_SAVED) {
        err = ESP_ERR_NO_MEM;
    } else {
        if (i < 0) {
            i = count++;
            nets[i] = (net_t){0};
            strcpy(nets[i].ssid, ssid);
        }
        strcpy(nets[i].password, password);
        save();
        ask(ssid);
    }
    xSemaphoreGive(lock);
    return err;
}

esp_err_t wifi_connect(const char *ssid)
{
    xSemaphoreTake(lock, portMAX_DELAY);
    int i = find(ssid);
    if (i >= 0) {
        ask(ssid);
    }
    xSemaphoreGive(lock);
    return i < 0 ? ESP_ERR_NOT_FOUND : ESP_OK;
}

esp_err_t wifi_remove(const char *ssid)
{
    xSemaphoreTake(lock, portMAX_DELAY);
    int i = find(ssid);
    bool busy = i == current || strcmp(target, ssid) == 0 || strcmp(request, ssid) == 0;
    esp_err_t err = i < 0 ? ESP_ERR_NOT_FOUND : busy ? ESP_ERR_INVALID_STATE : ESP_OK;
    if (err == ESP_OK) {
        memmove(&nets[i], &nets[i + 1], (--count - i) * sizeof nets[0]);
        if (i < current) {
            current--;
        }
        save();
    }
    xSemaphoreGive(lock);
    return err;
}
