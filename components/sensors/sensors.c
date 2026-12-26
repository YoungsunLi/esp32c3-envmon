#include "sensors.h"

#include <assert.h>
#include <math.h>

#include "board_pins.h"
#include "driver/i2c_master.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "readings.h"
#include "scd30.h"
#include "scd4x.h"
#include "temp_rh.h"

static const char *TAG = "sensors";

static SemaphoreHandle_t lock;
static i2c_master_dev_handle_t scd30;
static enum { NO_CO2, SCD30, SCD4X } co2;

#define LOCKED(expr) ({ xSemaphoreTake(lock, portMAX_DELAY); esp_err_t err_ = (expr); xSemaphoreGive(lock); err_; })

#define WITH_SCD30(expr) LOCKED(co2 == SCD30 ? scd30_status(expr) : ESP_ERR_NOT_FOUND)

// 采样间隔内拔掉设备时，事务被 NACK。
static esp_err_t scd30_status(esp_err_t err)
{
    return err == ESP_ERR_INVALID_RESPONSE ? ESP_ERR_NOT_FOUND : err;
}

static esp_err_t start_co2(readings_t *r)
{
    esp_err_t err = scd30_start(scd30);
    if (err == ESP_OK) {
        co2 = SCD30;
        r->co2_sensor = "SCD30";
    } else if (err == ESP_ERR_INVALID_RESPONSE) {
        err = scd4x_start(&r->co2_sensor);
        if (err == ESP_OK) {
            co2 = SCD4X;
        }
    }
    return err;
}

static void sample_co2(readings_t *r)
{
    if (co2 == NO_CO2) {
        esp_err_t err = start_co2(r);
        if (err != ESP_OK) {
            if (err != ESP_ERR_INVALID_RESPONSE) {
                ESP_LOGW(TAG, "CO2 start failed: %s", esp_err_to_name(err));
            }
            return;
        }
        ESP_LOGI(TAG, "%s attached", r->co2_sensor);
    }
    esp_err_t err = co2 == SCD30 ? scd30_read(scd30, &r->co2_ppm, &r->temp_c, &r->rh)
                                 : scd4x_read(&r->co2_ppm, &r->temp_c, &r->rh);
    if (err == ESP_OK || err == ESP_ERR_NOT_FINISHED) {
        return;
    }
    ESP_LOGW(TAG, "%s read failed: %s", r->co2_sensor, esp_err_to_name(err));
    r->co2_ppm = r->temp_c = r->rh = NAN;
    if (err == ESP_ERR_INVALID_RESPONSE || err == ESP_ERR_TIMEOUT) {
        co2 = NO_CO2;
        r->co2_sensor = NULL;
    }
}

static void task(void *arg)
{
    // CO₂ 模块出数较慢，单独留存整帧，避免把独立温湿度读数当作内置读数沿用。
    readings_t scd = readings_get();
    while (true) {
        xSemaphoreTake(lock, portMAX_DELAY);
        sample_co2(&scd);
        readings_t r = scd;
        r.temp_rh_sensor = scd.co2_sensor;
        temp_rh_sample(&r);
        readings_set(&r);
        xSemaphoreGive(lock);
        ESP_LOGI(TAG, "%.2f C %.1f %%RH %.0f ppm", r.temp_c, r.rh, r.co2_ppm);
        vTaskDelay(pdMS_TO_TICKS(1000));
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
    temp_rh_init(bus);
    ESP_ERROR_CHECK(scd30_init(bus, &scd30));
    scd4x_init(bus);
    BaseType_t ok = xTaskCreate(task, "sensors", 4096, NULL, 5, NULL);
    assert(ok == pdPASS);
}

static esp_err_t read_settings(scd30_settings_t *out)
{
    esp_err_t err = scd30_get_asc(scd30, &out->asc);
    return err == ESP_OK ? scd30_get_altitude(scd30, &out->altitude_m) : err;
}

esp_err_t sensors_scd30_get(scd30_settings_t *out)
{
    return WITH_SCD30(read_settings(out));
}

esp_err_t sensors_scd30_set_asc(bool on)
{
    return WITH_SCD30(scd30_set_asc(scd30, on));
}

esp_err_t sensors_scd30_set_altitude(uint16_t meters)
{
    return WITH_SCD30(scd30_set_altitude(scd30, meters));
}

esp_err_t sensors_scd30_frc(uint16_t ppm)
{
    return WITH_SCD30(scd30_force_recalibration(scd30, ppm));
}

esp_err_t sensors_sht4x_heat(void)
{
    return LOCKED(temp_rh_heat());
}
