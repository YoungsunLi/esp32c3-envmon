#include "sensors.h"

#include <assert.h>
#include <math.h>
#include <string.h>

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
// CO₂ 模块出数较慢，单独留存整帧，避免把独立温湿度读数当作内置读数沿用。
static readings_t scd;
// 读取 SCD4x 设置需要停测，网页只读接入或修改时的快照。
static co2_settings_t cached;

#define LOCKED(expr) ({ xSemaphoreTake(lock, portMAX_DELAY); esp_err_t err_ = (expr); xSemaphoreGive(lock); err_; })

static esp_err_t start_co2(void)
{
    esp_err_t err = scd30_start(scd30);
    if (err == ESP_OK) {
        co2 = SCD30;
        scd.co2_sensor = "SCD30";
    } else if (err == ESP_ERR_INVALID_RESPONSE) {
        err = scd4x_start(&cached);
        if (err == ESP_OK) {
            co2 = SCD4X;
            scd.co2_sensor = cached.model;
        }
    }
    return err;
}

static void clear_sample(bool detach)
{
    scd.co2_ppm = scd.temp_c = scd.rh = NAN;
    if (detach) {
        co2 = NO_CO2;
        scd.co2_sensor = NULL;
    }
}

static void sample_co2(void)
{
    if (co2 == NO_CO2) {
        esp_err_t err = start_co2();
        if (err != ESP_OK) {
            if (err != ESP_ERR_INVALID_RESPONSE) {
                ESP_LOGW(TAG, "CO2 start failed: %s", esp_err_to_name(err));
            }
            return;
        }
        ESP_LOGI(TAG, "%s attached", scd.co2_sensor);
    }
    esp_err_t err = co2 == SCD30 ? scd30_read(scd30, &scd.co2_ppm, &scd.temp_c, &scd.rh)
                                 : scd4x_read(&scd.co2_ppm, &scd.temp_c, &scd.rh);
    if (err == ESP_OK || err == ESP_ERR_NOT_FINISHED) {
        return;
    }
    ESP_LOGW(TAG, "%s read failed: %s", scd.co2_sensor, esp_err_to_name(err));
    clear_sample(err == ESP_ERR_INVALID_RESPONSE || err == ESP_ERR_TIMEOUT);
}

static void task(void *arg)
{
    while (true) {
        xSemaphoreTake(lock, portMAX_DELAY);
        sample_co2();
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
    clear_sample(true);
    BaseType_t ok = xTaskCreate(task, "sensors", 4096, NULL, 5, NULL);
    assert(ok == pdPASS);
}

static esp_err_t read_settings(co2_settings_t *out)
{
    if (co2 == NO_CO2) {
        return ESP_ERR_NOT_FOUND;
    }
    if (co2 == SCD4X) {
        *out = cached;
        return ESP_OK;
    }
    out->model = scd.co2_sensor;
    esp_err_t err = scd30_get_asc(scd30, &out->asc);
    return err == ESP_OK ? scd30_get_altitude(scd30, &out->altitude_m) : err;
}

static esp_err_t update_co2(const char *model, const bool *asc, const uint16_t *alt, uint16_t ppm)
{
    if (co2 == NO_CO2 || strcmp(model, scd.co2_sensor) != 0) {
        return ESP_ERR_NOT_FOUND;
    }
    if (co2 == SCD30) {
        if (ppm) {
            return scd30_force_recalibration(scd30, ppm);
        }
        esp_err_t err = asc ? scd30_set_asc(scd30, *asc) : ESP_OK;
        return err == ESP_OK && alt ? scd30_set_altitude(scd30, *alt) : err;
    }
    if (ppm && isnan(scd.co2_ppm)) {
        return ESP_ERR_NOT_ALLOWED;
    }
    co2_settings_t next = cached;
    if (asc) {
        next.asc = *asc;
    }
    if (alt) {
        next.altitude_m = *alt;
    }
    if (!ppm && next.asc == cached.asc && next.altitude_m == cached.altitude_m) {
        // 确认仍在线，不打断测量或消耗 EEPROM 写入次数。
        bool ready;
        return scd4x_data_ready(&ready);
    }
    esp_err_t err = scd4x_apply(&cached, &next, ppm);
    if (err == ESP_ERR_NOT_ALLOWED) {
        return err;
    }
    if (err == ESP_OK) {
        cached = next;
    }
    // 停测后旧帧不再有效；出错时让采样任务重新识别并启动。
    clear_sample(err != ESP_OK);
    readings_t r = readings_get();
    if (r.temp_rh_sensor && r.co2_sensor && strcmp(r.temp_rh_sensor, r.co2_sensor) == 0) {
        r.temp_c = r.rh = NAN;
        r.temp_rh_sensor = scd.co2_sensor;
    }
    r.co2_sensor = scd.co2_sensor;
    r.co2_ppm = NAN;
    readings_set(&r);
    return err;
}

// 采样间隔内拔掉设备时，事务被 NACK。
static esp_err_t co2_status(esp_err_t err)
{
    return err == ESP_ERR_INVALID_RESPONSE ? ESP_ERR_NOT_FOUND : err;
}

esp_err_t sensors_co2_get(co2_settings_t *out)
{
    return co2_status(LOCKED(read_settings(out)));
}

esp_err_t sensors_co2_set(const char *model, const bool *asc, const uint16_t *altitude_m)
{
    return co2_status(LOCKED(update_co2(model, asc, altitude_m, 0)));
}

esp_err_t sensors_co2_frc(const char *model, uint16_t ppm)
{
    return co2_status(LOCKED(update_co2(model, NULL, NULL, ppm)));
}

esp_err_t sensors_sht4x_heat(void)
{
    return LOCKED(temp_rh_heat());
}
