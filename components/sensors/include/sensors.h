// 设置操作和周期读取共用一把锁，避免两个多步 I2C 事务交错。
#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "esp_err.h"

void sensors_start(void);

typedef struct {
    const char *model;
    bool asc;
    uint16_t altitude_m;
} co2_settings_t;

// 写操作指定目标型号，避免换传感器后误用旧页面的设置。
esp_err_t sensors_co2_get(co2_settings_t *out);
esp_err_t sensors_co2_set(const char *model, const bool *asc, const uint16_t *altitude_m);
esp_err_t sensors_co2_frc(const char *model, uint16_t ppm);
// 仅 SHT4x 且温度低于 65 °C 时可加热，否则返回 ESP_ERR_NOT_ALLOWED。加热后一分钟内温湿度为 NAN。
esp_err_t sensors_sht4x_heat(void);
