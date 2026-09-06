// 装配层：启动 BLE、Wi-Fi、对时、HTTP、历史记录，然后在主任务里循环读传感器写进 readings。接线和地址见 README。
#include <math.h>

#include "ble_adv.h"
#include "devtime.h"
#include "driver/i2c_master.h"
#include "esp_event.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_ota_ops.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "history.h"
#include "nvs_flash.h"
#include "readings.h"
#include "scd30.h"
#include "sht4x.h"
#include "webui.h"
#include "wifi.h"

static const char *TAG = "envmon";

static void sensor_loop(void)
{
    i2c_master_bus_config_t bus_cfg = {
        .i2c_port = I2C_NUM_0,
        .scl_io_num = GPIO_NUM_3,
        .sda_io_num = GPIO_NUM_4,
        .clk_source = I2C_CLK_SRC_DEFAULT,
        .glitch_ignore_cnt = 7, // IDF 推荐值
        .flags.enable_internal_pullup = true, // 约 45 kΩ 的弱上拉，传感器板没带上拉时兜底；100 kHz 短线实测可用
    };
    i2c_master_bus_handle_t bus;
    ESP_ERROR_CHECK(i2c_new_master_bus(&bus_cfg, &bus));

    i2c_master_dev_handle_t sht4x, scd30;
    ESP_ERROR_CHECK(sht4x_init(bus, &sht4x));
    // SCD30 没接或没应答时只禁用它，不能让整机陷入重启循环
    esp_err_t err = scd30_init(bus, &scd30);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "SCD30 init failed, disabled: %s", esp_err_to_name(err));
        scd30 = NULL;
    }

    readings_t r = {NAN, NAN, NAN};
    while (true) {
        err = sht4x_measure(sht4x, &r.temp_c, &r.rh);
        if (err != ESP_OK) {
            ESP_LOGW(TAG, "SHT41 read failed: %s", esp_err_to_name(err));
            r.temp_c = r.rh = NAN;
        }
        if (scd30 != NULL) {
            float unused_t, unused_rh; // 温湿度以 SHT41 为准
            err = scd30_read(scd30, &r.co2_ppm, &unused_t, &unused_rh);
            if (err != ESP_OK && err != ESP_ERR_NOT_FINISHED) { // 没新数据时沿用上一次的 CO2
                ESP_LOGW(TAG, "SCD30 read failed: %s", esp_err_to_name(err));
                r.co2_ppm = NAN;
            }
        }
        readings_set(&r);
        ESP_LOGI(TAG, "%.2f C %.1f %%RH %.0f ppm", r.temp_c, r.rh, r.co2_ppm);
        vTaskDelay(pdMS_TO_TICKS(1000)); // 比 SCD30 的 2 s 测量间隔快，由 data-ready 把关，不会漏帧
    }
}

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
    if (wifi_start()) {
        ESP_ERROR_CHECK(esp_event_handler_register(IP_EVENT, IP_EVENT_STA_GOT_IP, on_got_ip, NULL));
        devtime_start();
        webui_start();
    }
    history_start();
    sensor_loop();
}
