#include "scd4x.h"

#include <unistd.h>

#include "esp_timer.h"
#include "sensirion.h"

#define SCD4X_GET_SENSOR_VARIANT 0x202F
#define SCD4X_GET_DATA_READY 0xE4B8
#define SCD4X_READ_MEASUREMENT 0xEC05

static i2c_master_dev_handle_t dev;
static int64_t last_sample_us;

void scd4x_init(i2c_master_bus_handle_t bus)
{
    i2c_device_config_t cfg = {.device_address = 0x62, .scl_speed_hz = 100000};
    ESP_ERROR_CHECK(i2c_master_bus_add_device(bus, &cfg, &dev));
}

esp_err_t scd4x_start(const char **model)
{
    // 主控复位不一定让传感器断电；周期测量中不能查询型号。
    const uint8_t stop[] = {0x3F, 0x86};
    esp_err_t err = sensirion_write(dev, stop, sizeof stop);
    if (err != ESP_OK) {
        return err;
    }
    usleep(500000);
    uint16_t variant;
    err = scd_read_cmd(dev, SCD4X_GET_SENSOR_VARIANT, &variant, 1);
    if (err != ESP_OK) {
        return err;
    }
    static const char *const names[] = {"SCD40", "SCD41"};
    unsigned type = variant >> 12;
    if (type >= sizeof names / sizeof names[0]) {
        return ESP_ERR_NOT_SUPPORTED;
    }
    const uint8_t start[] = {0x21, 0xB1};
    err = sensirion_write(dev, start, sizeof start);
    if (err == ESP_OK) {
        *model = names[type];
        last_sample_us = esp_timer_get_time();
    }
    return err;
}

esp_err_t scd4x_read(float *co2_ppm, float *temp_c, float *rh)
{
    uint16_t ready;
    esp_err_t err = scd_read_cmd(dev, SCD4X_GET_DATA_READY, &ready, 1);
    if (err != ESP_OK) {
        return err;
    }
    if (!(ready & 0x07FF)) {
        // 两次轮询之间断电重接，器件可能一直应答但已退出周期测量。
        return esp_timer_get_time() - last_sample_us > 12000000 ? ESP_ERR_TIMEOUT : ESP_ERR_NOT_FINISHED;
    }
    uint16_t words[3];
    err = scd_read_cmd(dev, SCD4X_READ_MEASUREMENT, words, 3);
    if (err != ESP_OK) {
        return err;
    }
    // 故障时也可能返回 CRC 正确的零值，不能把它当作空气良好。
    if (words[0] == 0 || words[0] > 40000) {
        return ESP_ERR_INVALID_STATE;
    }
    *co2_ppm = words[0];
    sensirion_temp_rh(words + 1, temp_c, rh);
    last_sample_us = esp_timer_get_time();
    return ESP_OK;
}
