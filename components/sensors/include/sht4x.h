// SHT4x 温湿度传感器（SHT40/41/45 的 0x44 地址版本），协议见 Sensirion SHT4x Datasheet。
#pragma once

#include "driver/i2c_master.h"

// 把传感器挂到总线上，不与传感器通信；首次读取失败即说明接线或地址不对
esp_err_t sht4x_init(i2c_master_bus_handle_t bus, i2c_master_dev_handle_t *dev);

// 高精度单次测量，阻塞 10~20 ms（等待按 FreeRTOS tick 取整）。
// temp_c 单位 °C，rh 单位 %RH（原始换算值，可能略超出 0~100）
esp_err_t sht4x_measure(i2c_master_dev_handle_t dev, float *temp_c, float *rh);

// 200 mW 加热 1 s，结露或长期高湿后用来恢复湿度精度；阻塞约 1.1 s
esp_err_t sht4x_heat(i2c_master_dev_handle_t dev);
