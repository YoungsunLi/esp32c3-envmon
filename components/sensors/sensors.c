#include "sensors.h"

#include <assert.h>
#include <math.h>

#include "board_pins.h"
#include "driver/i2c_master.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "readings.h"
#include "scd30.h"
#include "sht4x.h"

static const char *TAG = "sensors";

static SemaphoreHandle_t lock;
static i2c_master_dev_handle_t sht4x, scd30;
static bool scd30_present; // 读取任务维护：没接时每秒试着启动，读被 NACK 即视为拔掉，以此支持热插拔
static int64_t sht4x_settle_until_us;

#define LOCKED(expr) ({ xSemaphoreTake(lock, portMAX_DELAY); esp_err_t err_ = (expr); xSemaphoreGive(lock); err_; })

// 没接时事务被 NACK，对外统一成 ESP_ERR_NOT_FOUND
static esp_err_t scd30_status(esp_err_t err)
{
    return err == ESP_ERR_INVALID_RESPONSE ? ESP_ERR_NOT_FOUND : err;
}

static void task(void *arg)
{
    while (true) {
        xSemaphoreTake(lock, portMAX_DELAY);
        readings_t r = readings_get();
        if (esp_timer_get_time() >= sht4x_settle_until_us) {
            esp_err_t err = sht4x_measure(sht4x, &r.temp_c, &r.rh);
            if (err != ESP_OK) {
                ESP_LOGW(TAG, "SHT41 read failed: %s", esp_err_to_name(err));
                r.temp_c = r.rh = NAN;
            }
        }
        if (!scd30_present && scd30_start(scd30) == ESP_OK) {
            scd30_present = true;
            ESP_LOGI(TAG, "SCD30 attached");
        }
        if (scd30_present) {
            float unused_t, unused_rh; // 温湿度以 SHT41 为准
            esp_err_t err = scd30_read(scd30, &r.co2_ppm, &unused_t, &unused_rh);
            if (err == ESP_ERR_INVALID_RESPONSE) {
                scd30_present = false;
                ESP_LOGW(TAG, "SCD30 detached");
                r.co2_ppm = NAN;
            } else if (err != ESP_OK && err != ESP_ERR_NOT_FINISHED) { // 没新数据时沿用上一次的 CO2
                ESP_LOGW(TAG, "SCD30 read failed: %s", esp_err_to_name(err));
                r.co2_ppm = NAN;
            }
        }
        readings_set(&r);
        xSemaphoreGive(lock);
        ESP_LOGI(TAG, "%.2f C %.1f %%RH %.0f ppm", r.temp_c, r.rh, r.co2_ppm);
        vTaskDelay(pdMS_TO_TICKS(1000)); // 比 SCD30 的 2 s 测量间隔快，由 data-ready 把关，不会漏帧
    }
}

void sensors_start(void)
{
    lock = xSemaphoreCreateMutex();
    assert(lock != NULL);
    i2c_master_bus_config_t bus_cfg = {
        .i2c_port = I2C_NUM_0,
        .scl_io_num = ENVMON_SCL,
        .sda_io_num = ENVMON_SDA,
        .clk_source = I2C_CLK_SRC_DEFAULT,
        .glitch_ignore_cnt = 7, // IDF 推荐值
        .flags.enable_internal_pullup = true, // 约 45 kΩ 的弱上拉，传感器板没带上拉时兜底；100 kHz 短线实测可用
    };
    i2c_master_bus_handle_t bus;
    ESP_ERROR_CHECK(i2c_new_master_bus(&bus_cfg, &bus));
    ESP_ERROR_CHECK(sht4x_init(bus, &sht4x));
    ESP_ERROR_CHECK(scd30_init(bus, &scd30));
    BaseType_t ok = xTaskCreate(task, "sensors", 4096, NULL, 5, NULL);
    assert(ok == pdPASS);
}

esp_err_t sensors_scd30_get(scd30_settings_t *out)
{
    xSemaphoreTake(lock, portMAX_DELAY);
    esp_err_t err = scd30_get_asc(scd30, &out->asc);
    if (err == ESP_OK) {
        err = scd30_get_altitude(scd30, &out->altitude_m);
    }
    xSemaphoreGive(lock);
    return scd30_status(err);
}

esp_err_t sensors_scd30_set_asc(bool on)
{
    return scd30_status(LOCKED(scd30_set_asc(scd30, on)));
}

esp_err_t sensors_scd30_set_altitude(uint16_t meters)
{
    return scd30_status(LOCKED(scd30_set_altitude(scd30, meters)));
}

esp_err_t sensors_scd30_frc(uint16_t ppm)
{
    return scd30_status(LOCKED(scd30_force_recalibration(scd30, ppm)));
}

esp_err_t sensors_sht4x_heat(void)
{
    xSemaphoreTake(lock, portMAX_DELAY);
    readings_t r = readings_get();
    esp_err_t err = ESP_ERR_NOT_ALLOWED;
    if (r.temp_c < 65) { // 冷却中或断开时温度为 NAN，也不能加热
        r.temp_c = r.rh = NAN;
        readings_set(&r);
        err = sht4x_heat(sht4x);
        // 即使回读失败，传感器也可能已经加热。
        sht4x_settle_until_us = esp_timer_get_time() + 60 * 1000000;
    }
    xSemaphoreGive(lock);
    return err;
}
