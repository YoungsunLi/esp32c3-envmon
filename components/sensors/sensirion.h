// Sensirion I2C 传感器共用的帧格式：命令按大端字节发送，参数和应答都按 16 位字，每个字后跟 1 字节 CRC-8。
#pragma once

#include <stddef.h>
#include <stdint.h>

#include "driver/i2c_master.h"

esp_err_t sensirion_write(i2c_master_dev_handle_t dev, const uint8_t *cmd, size_t cmd_len);

// 16 位命令加一个带 CRC 的 16 位参数
esp_err_t sensirion_write_word(i2c_master_dev_handle_t dev, uint16_t cmd, uint16_t arg);

void sensirion_temp_rh(const uint16_t raw[2], float *temp_c, float *rh);

esp_err_t scd_read_cmd(i2c_master_dev_handle_t dev, uint16_t cmd, uint16_t *words, size_t n);

esp_err_t sensirion_receive(i2c_master_dev_handle_t dev, uint32_t delay_us, uint16_t *words, size_t n);

// 发送命令，等 delay_us 后读 n 个字；CRC 不符返回 ESP_ERR_INVALID_CRC，其余错误来自 I2C 驱动
esp_err_t sensirion_read(i2c_master_dev_handle_t dev, const uint8_t *cmd, size_t cmd_len, uint32_t delay_us,
                         uint16_t *words, size_t n);
