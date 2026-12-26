#pragma once

#include "driver/i2c_master.h"
#include "sensors.h"

void scd4x_init(i2c_master_bus_handle_t bus);
esp_err_t scd4x_start(co2_settings_t *settings);
esp_err_t scd4x_data_ready(bool *ready);
esp_err_t scd4x_read(float *co2_ppm, float *temp_c, float *rh);
// ppm 非零时只做 FRC。未满足预热条件返回 ESP_ERR_NOT_ALLOWED，不停测；其他失败需重新接入。
esp_err_t scd4x_apply(const co2_settings_t *current, const co2_settings_t *next, uint16_t ppm);
