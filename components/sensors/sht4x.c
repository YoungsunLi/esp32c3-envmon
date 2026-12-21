#include "sht4x.h"

#include <math.h>

#include "sensirion.h"

#define SHT4X_ADDR 0x44
#define SHT4X_CMD_MEASURE_HIGH_PRECISION 0xFD
#define SHT4X_CMD_HEAT_200MW_1S 0x39

esp_err_t sht4x_init(i2c_master_bus_handle_t bus, i2c_master_dev_handle_t *dev)
{
    i2c_device_config_t cfg = {
        .device_address = SHT4X_ADDR,
        .scl_speed_hz = 100000,
    };
    return i2c_master_bus_add_device(bus, &cfg, dev);
}

esp_err_t sht4x_measure(i2c_master_dev_handle_t dev, float *temp_c, float *rh)
{
    uint8_t cmd = SHT4X_CMD_MEASURE_HIGH_PRECISION;
    uint16_t raw[2];
    // 高精度测量最长 8.3 ms，期间读取会被 NACK
    esp_err_t err = sensirion_read(dev, &cmd, sizeof cmd, 10000, raw, 2);
    if (err != ESP_OK) {
        return err;
    }
    *temp_c = -45.0f + 175.0f * raw[0] / 65535.0f;
    // 原始换算范围为 -6~119 %RH，历史记录和 BLE 都用无符号数表示湿度。
    float humidity = -6.0f + 125.0f * raw[1] / 65535.0f;
    *rh = fminf(100, fmaxf(0, humidity));
    return ESP_OK;
}

esp_err_t sht4x_heat(i2c_master_dev_handle_t dev)
{
    uint8_t cmd = SHT4X_CMD_HEAT_200MW_1S;
    uint16_t raw[2]; // 加热结束时传感器附带一次测量，读走即完成事务
    return sensirion_read(dev, &cmd, sizeof cmd, 1100000, raw, 2);
}
