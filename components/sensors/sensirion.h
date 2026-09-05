// Sensirion I2C 传感器共用的帧格式：命令按大端字节发送，应答按 16 位字返回，每个字后跟 1 字节 CRC-8。
#pragma once

#include <stddef.h>
#include <stdint.h>

#include "driver/i2c_master.h"

esp_err_t sensirion_write(i2c_master_dev_handle_t dev, const uint8_t *cmd, size_t cmd_len);

// 发送命令，等 delay_us 后读 n 个字；CRC 不符返回 ESP_ERR_INVALID_CRC，其余错误来自 I2C 驱动
esp_err_t sensirion_read(i2c_master_dev_handle_t dev, const uint8_t *cmd, size_t cmd_len, uint32_t delay_us,
                         uint16_t *words, size_t n);
