// SCD30 NDIR CO2 传感器模块（地址 0x61），协议见 Sensirion "Interface Description SCD30"。
#pragma once

#include <stdbool.h>

#include "driver/i2c_master.h"

// 只挂到总线，不与传感器通信
esp_err_t scd30_init(i2c_master_bus_handle_t bus, i2c_master_dev_handle_t *dev);
// 启动连续测量；没有气压计，气压参数填 0，测量间隔沿用传感器里保存的设置（出厂 2 s）。
// 没接或上电未满 2 s 时被 NACK，返回 ESP_ERR_INVALID_RESPONSE
esp_err_t scd30_start(i2c_master_dev_handle_t dev);

// 取最近一次测量。尚无新数据返回 ESP_ERR_NOT_FINISHED，调用方应稍后再试。
// co2_ppm 单位 ppm；temp_c、rh 来自模块内置的温湿度传感器，模块用它做内部补偿，与独立温湿度计会有偏差
esp_err_t scd30_read(i2c_master_dev_handle_t dev, float *co2_ppm, float *temp_c, float *rh);

// 以下设置存在传感器自己的 NVM 里，断电不丢
esp_err_t scd30_get_asc(i2c_master_dev_handle_t dev, bool *on);
esp_err_t scd30_set_asc(i2c_master_dev_handle_t dev, bool on);
esp_err_t scd30_get_altitude(i2c_master_dev_handle_t dev, uint16_t *meters);
esp_err_t scd30_set_altitude(i2c_master_dev_handle_t dev, uint16_t meters);
// 以当前读数为 ppm 做强制校准，会覆盖 ASC 学到的参数；ppm 取值 400~2000
esp_err_t scd30_force_recalibration(i2c_master_dev_handle_t dev, uint16_t ppm);
