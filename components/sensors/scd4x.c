#include "scd4x.h"

#include <string.h>
#include <unistd.h>

#include "esp_timer.h"
#include "sensirion.h"

#define SCD4X_GET_SENSOR_VARIANT 0x202F
#define SCD4X_GET_DATA_READY 0xE4B8
#define SCD4X_READ_MEASUREMENT 0xEC05
#define SCD4X_GET_ASC 0x2313
#define SCD4X_SET_ASC 0x2416
#define SCD4X_GET_ALTITUDE 0x2322
#define SCD4X_SET_ALTITUDE 0x2427
#define SCD4X_FRC 0x362F

static i2c_master_dev_handle_t dev;
static int64_t started_us, last_sample_us;

void scd4x_init(i2c_master_bus_handle_t bus)
{
    i2c_device_config_t cfg = {.device_address = 0x62, .scl_speed_hz = 100000};
    ESP_ERROR_CHECK(i2c_master_bus_add_device(bus, &cfg, &dev));
}

static esp_err_t stop_and_identify(const char **model)
{
    // 主控复位不一定让传感器断电；周期测量中不能查询型号或配置。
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
    *model = names[type];
    return ESP_OK;
}

static esp_err_t start_periodic(void)
{
    const uint8_t start[] = {0x21, 0xB1};
    esp_err_t err = sensirion_write(dev, start, sizeof start);
    if (err == ESP_OK) {
        started_us = last_sample_us = esp_timer_get_time();
    }
    return err;
}

static esp_err_t load_settings(co2_settings_t *out)
{
    // 从 EEPROM 重载，避免上一次写入中断后把 RAM 里的值当成已保存。
    const uint8_t reinit[] = {0x36, 0x46};
    esp_err_t err = sensirion_write(dev, reinit, sizeof reinit);
    if (err != ESP_OK) {
        return err;
    }
    usleep(30000);
    uint16_t asc;
    err = scd_read_cmd(dev, SCD4X_GET_ASC, &asc, 1);
    if (err != ESP_OK) {
        return err;
    }
    if (asc > 1) {
        return ESP_ERR_INVALID_STATE;
    }
    out->asc = asc;
    return scd_read_cmd(dev, SCD4X_GET_ALTITUDE, &out->altitude_m, 1);
}

esp_err_t scd4x_start(co2_settings_t *settings)
{
    esp_err_t err = stop_and_identify(&settings->model);
    if (err == ESP_OK) {
        err = load_settings(settings);
    }
    return err == ESP_OK ? start_periodic() : err;
}

esp_err_t scd4x_data_ready(bool *ready)
{
    uint16_t status;
    esp_err_t err = scd_read_cmd(dev, SCD4X_GET_DATA_READY, &status, 1);
    if (err == ESP_OK) {
        *ready = (status & 0x07FF) != 0;
    }
    return err;
}

esp_err_t scd4x_read(float *co2_ppm, float *temp_c, float *rh)
{
    bool ready;
    esp_err_t err = scd4x_data_ready(&ready);
    if (err != ESP_OK) {
        return err;
    }
    if (!ready) {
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

static esp_err_t save_settings(const co2_settings_t *current, const co2_settings_t *next)
{
    esp_err_t err = ESP_OK;
    if (next->asc != current->asc) {
        err = sensirion_write_word(dev, SCD4X_SET_ASC, next->asc);
        usleep(1000);
    }
    if (err == ESP_OK && next->altitude_m != current->altitude_m) {
        err = sensirion_write_word(dev, SCD4X_SET_ALTITUDE, next->altitude_m);
        usleep(1000);
    }
    if (err != ESP_OK) {
        return err;
    }
    // EEPROM 写入次数有限，同一次修改只持久化一次。
    const uint8_t persist[] = {0x36, 0x15};
    err = sensirion_write(dev, persist, sizeof persist);
    if (err != ESP_OK) {
        return err;
    }
    usleep(800000);
    co2_settings_t saved;
    err = load_settings(&saved);
    if (err != ESP_OK) {
        return err;
    }
    return saved.asc == next->asc && saved.altitude_m == next->altitude_m ? ESP_OK : ESP_ERR_INVALID_STATE;
}

static esp_err_t force_recalibration(uint16_t ppm)
{
    esp_err_t err = sensirion_write_word(dev, SCD4X_FRC, ppm);
    if (err != ESP_OK) {
        return err;
    }
    uint16_t correction;
    err = sensirion_receive(dev, 400000, &correction, 1);
    return err == ESP_OK && correction == 0xFFFF ? ESP_ERR_INVALID_STATE : err;
}

esp_err_t scd4x_apply(const co2_settings_t *current, const co2_settings_t *next, uint16_t ppm)
{
    if (ppm && last_sample_us - started_us < 180000000) {
        return ESP_ERR_NOT_ALLOWED;
    }
    const char *model;
    esp_err_t err = stop_and_identify(&model);
    if (err != ESP_OK) {
        return err;
    }
    if (strcmp(model, current->model) != 0) {
        return ESP_ERR_NOT_FOUND;
    }
    err = ppm ? force_recalibration(ppm) : save_settings(current, next);
    return err == ESP_OK ? start_periodic() : err;
}
