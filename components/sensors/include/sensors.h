// 传感器层：建 I2C 总线、初始化 SHT41 和 SCD30，在自己的任务里每秒读一次写进 readings。
// 设置操作和周期读取共用一把锁，避免两个多步 I2C 事务交错。
#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "esp_err.h"

// 两个传感器都可热插拔：没接的读数为 NAN，接上后一两秒内恢复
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
// 阻塞约 1.1 s；之后一分钟温湿度发布为 NAN，因为传感器还热着
esp_err_t sensors_sht4x_heat(void);
