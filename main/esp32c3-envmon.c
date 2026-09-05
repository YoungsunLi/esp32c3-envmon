// 装配层：建 I2C 总线、初始化传感器、周期读取并打印。接线和地址见 README。
#include "driver/i2c_master.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "scd30.h"
#include "sht4x.h"

static const char *TAG = "envmon";

void app_main(void)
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

    while (true) {
        float temp, rh, co2;
        err = sht4x_measure(sht4x, &temp, &rh);
        if (err == ESP_OK) {
            ESP_LOGI(TAG, "SHT41 %.2f C %.1f %%RH", temp, rh);
        } else {
            ESP_LOGW(TAG, "SHT41 read failed: %s", esp_err_to_name(err));
        }
        if (scd30 != NULL) {
            err = scd30_read(scd30, &co2, &temp, &rh);
            if (err == ESP_OK) {
                ESP_LOGI(TAG, "SCD30 %.0f ppm %.2f C %.1f %%RH", co2, temp, rh);
            } else if (err != ESP_ERR_NOT_FINISHED) {
                ESP_LOGW(TAG, "SCD30 read failed: %s", esp_err_to_name(err));
            }
        }
        vTaskDelay(pdMS_TO_TICKS(1000)); // 比 SCD30 的 2 s 测量间隔快，由 data-ready 把关，不会漏帧
    }
}
