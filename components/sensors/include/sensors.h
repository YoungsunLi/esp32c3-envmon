// 设置操作和周期读取共用一把锁，避免两个多步 I2C 事务交错。
#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "esp_err.h"

// 两个传感器都可热插拔，接入后等到首个有效样本才从 NAN 恢复
void sensors_start(void);

typedef struct {
    bool asc;
    uint16_t altitude_m;
} scd30_settings_t;

// SCD30 没接时以下都返回 ESP_ERR_NOT_FOUND
esp_err_t sensors_scd30_get(scd30_settings_t *out);
esp_err_t sensors_scd30_set_asc(bool on);
esp_err_t sensors_scd30_set_altitude(uint16_t meters);
esp_err_t sensors_scd30_frc(uint16_t ppm);
// 仅 SHT4x 且温度低于 65 °C 时可加热，否则返回 ESP_ERR_NOT_ALLOWED。加热后一分钟内温湿度为 NAN。
esp_err_t sensors_sht4x_heat(void);
