#include "sensirion.h"

#include <unistd.h>

// 整笔传输的软件超时，必须大于各设备的 scl_wait_us（SCD30 设为 200 ms），否则时钟拉伸期间会先被它打断
#define XFER_TIMEOUT_MS 1000

// Sensirion 全系通用的 CRC-8：多项式 0x31，初值 0xFF
static uint8_t crc8(const uint8_t data[2])
{
    uint8_t crc = 0xFF;
    for (int i = 0; i < 2; i++) {
        crc ^= data[i];
        for (int bit = 0; bit < 8; bit++) {
            crc = (crc & 0x80) ? (crc << 1) ^ 0x31 : crc << 1;
        }
    }
    return crc;
}

esp_err_t sensirion_write(i2c_master_dev_handle_t dev, const uint8_t *cmd, size_t cmd_len)
{
    return i2c_master_transmit(dev, cmd, cmd_len, XFER_TIMEOUT_MS);
}

esp_err_t sensirion_write_word(i2c_master_dev_handle_t dev, uint16_t cmd, uint16_t arg)
{
    uint8_t frame[5] = {cmd >> 8, cmd, arg >> 8, arg};
    frame[4] = crc8(&frame[2]);
    return sensirion_write(dev, frame, sizeof frame);
}

void sensirion_temp_rh(const uint16_t raw[2], float *temp_c, float *rh)
{
    *temp_c = -45.0f + 175.0f * raw[0] / 65535.0f;
    *rh = 100.0f * raw[1] / 65535.0f;
}

esp_err_t scd_read_cmd(i2c_master_dev_handle_t dev, uint16_t cmd, uint16_t *words, size_t n)
{
    uint8_t buf[] = {cmd >> 8, cmd};
    // SCD30 的官方驱动留 3 ms，SCD4x 的读数和状态命令只需 1 ms。
    return sensirion_read(dev, buf, sizeof buf, 3000, words, n);
}

esp_err_t sensirion_read(i2c_master_dev_handle_t dev, const uint8_t *cmd, size_t cmd_len, uint32_t delay_us,
                         uint16_t *words, size_t n)
{
    esp_err_t err = sensirion_write(dev, cmd, cmd_len);
    return err == ESP_OK ? sensirion_receive(dev, delay_us, words, n) : err;
}

esp_err_t sensirion_receive(i2c_master_dev_handle_t dev, uint32_t delay_us, uint16_t *words, size_t n)
{
    usleep(delay_us);
    uint8_t buf[3 * n];
    esp_err_t err = i2c_master_receive(dev, buf, sizeof buf, XFER_TIMEOUT_MS);
    if (err != ESP_OK) {
        return err;
    }
    for (size_t i = 0; i < n; i++) {
        const uint8_t *b = &buf[3 * i];
        if (crc8(b) != b[2]) {
            return ESP_ERR_INVALID_CRC;
        }
        words[i] = (uint16_t)b[0] << 8 | b[1];
    }
    return ESP_OK;
}
