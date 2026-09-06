// 装配层：初始化 NVS，按顺序启动 BLE、Wi-Fi、对时、HTTP、历史记录、传感器、屏幕。接线和地址见 README。
#include "ble_adv.h"
#include "devtime.h"
#include "display.h"
#include "esp_event.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_ota_ops.h"
#include "history.h"
#include "nvs_flash.h"
#include "sensors.h"
#include "webui.h"
#include "wifi.h"

static const char *TAG = "envmon";

// OTA 后的新固件以待验证状态启动，连上网才算可用，否则下次复位由 bootloader 回滚
static void on_got_ip(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    esp_ota_img_states_t state;
    if (esp_ota_get_state_partition(esp_ota_get_running_partition(), &state) == ESP_OK &&
        state == ESP_OTA_IMG_PENDING_VERIFY) {
        ESP_ERROR_CHECK(esp_ota_mark_app_valid_cancel_rollback());
        ESP_LOGI(TAG, "new firmware confirmed");
    }
}

void app_main(void)
{
    ESP_ERROR_CHECK(nvs_flash_init()); // 射频校准数据存在 NVS，BLE/WiFi 启动前必须就绪
    ble_adv_start();
    wifi_start();
    ESP_ERROR_CHECK(esp_event_handler_register(IP_EVENT, IP_EVENT_STA_GOT_IP, on_got_ip, NULL));
    devtime_start();
    webui_start();
    history_start();
    sensors_start();
    display_start();
}
