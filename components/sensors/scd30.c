#include "scd30.h"

#include <string.h>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "sensirion.h"

#define SCD30_ADDR 0x61
#define SCD30_CMD_START_CONTINUOUS_MEASUREMENT 0x0010
#define SCD30_CMD_GET_DATA_READY 0x0202
#define SCD30_CMD_READ_MEASUREMENT 0x0300
#define SCD30_CMD_ALTITUDE 0x5102
#define SCD30_CMD_FORCED_RECALIBRATION 0x5204
#define SCD30_CMD_ASC 0x5306

static esp_err_t read_cmd(i2c_master_dev_handle_t dev, uint16_t cmd, uint16_t *words, size_t n)
{
    uint8_t buf[] = {cmd >> 8, cmd};
    return sensirion_read(dev, buf, sizeof buf, 3000, words, n); // Sensirion 官方驱动在写命令和读结果之间留 3 ms
}

// SCD30 的测量值是大端 IEEE 754 float，拆成两个字返回
static float words_to_float(const uint16_t w[2])
{
    uint32_t bits = (uint32_t)w[0] << 16 | w[1];
    float f;
    memcpy(&f, &bits, sizeof f);
    return f;
}

esp_err_t scd30_init(i2c_master_bus_handle_t bus, i2c_master_dev_handle_t *dev)
{
    i2c_device_config_t cfg = {
        .device_address = SCD30_ADDR,
        .scl_speed_hz = 100000,
        .scl_wait_us = 200000, // 内部校准时时钟拉伸最长 150 ms，IDF 驱动默认只等 2 ms
    };
    esp_err_t err = i2c_master_bus_add_device(bus, &cfg, dev);
    if (err != ESP_OK) {
        return err;
    }
    // 启动命令的参数是气压（mBar）；没有气压计填 0，传感器改用 NVM 里的海拔补偿。上电后最多 2 s 才应答
    const TickType_t deadline = xTaskGetTickCount() + pdMS_TO_TICKS(3000);
    while ((err = sensirion_write_word(*dev, SCD30_CMD_START_CONTINUOUS_MEASUREMENT, 0)) != ESP_OK &&
           xTaskGetTickCount() < deadline) {
        vTaskDelay(pdMS_TO_TICKS(100));
    }
    if (err != ESP_OK) {
        ESP_ERROR_CHECK(i2c_master_bus_rm_device(*dev));
    }
    return err;
}

esp_err_t scd30_read(i2c_master_dev_handle_t dev, float *co2_ppm, float *temp_c, float *rh)
{
    // 只在有新数据时读，否则拿到的是上一次的值
    uint16_t ready;
    esp_err_t err = read_cmd(dev, SCD30_CMD_GET_DATA_READY, &ready, 1);
    if (err != ESP_OK) {
        return err;
    }
    if (!ready) {
        return ESP_ERR_NOT_FINISHED;
    }
    uint16_t w[6];
    err = read_cmd(dev, SCD30_CMD_READ_MEASUREMENT, w, 6);
    if (err != ESP_OK) {
        return err;
    }
    *co2_ppm = words_to_float(&w[0]);
    *temp_c = words_to_float(&w[2]);
    *rh = words_to_float(&w[4]);
    return ESP_OK;
}

esp_err_t scd30_get_asc(i2c_master_dev_handle_t dev, bool *on)
{
    uint16_t v;
    esp_err_t err = read_cmd(dev, SCD30_CMD_ASC, &v, 1);
    if (err == ESP_OK) {
        *on = v != 0;
    }
    return err;
}

esp_err_t scd30_set_asc(i2c_master_dev_handle_t dev, bool on)
{
    return sensirion_write_word(dev, SCD30_CMD_ASC, on);
}

esp_err_t scd30_get_altitude(i2c_master_dev_handle_t dev, uint16_t *meters)
{
    return read_cmd(dev, SCD30_CMD_ALTITUDE, meters, 1);
}

esp_err_t scd30_set_altitude(i2c_master_dev_handle_t dev, uint16_t meters)
{
    return sensirion_write_word(dev, SCD30_CMD_ALTITUDE, meters);
}

esp_err_t scd30_force_recalibration(i2c_master_dev_handle_t dev, uint16_t ppm)
{
    return sensirion_write_word(dev, SCD30_CMD_FORCED_RECALIBRATION, ppm);
}
