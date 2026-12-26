#include "temp_rh.h"

#include <math.h>
#include <stdbool.h>
#include <unistd.h>

#include "esp_log.h"
#include "esp_timer.h"
#include "sensirion.h"

#define HDC1080_ADDR 0x40
#define TIMEOUT_MS 50

static const char *TAG = "temp_rh";
static const uint8_t addresses[] = {0x44, 0x45, 0x46, HDC1080_ADDR};
static i2c_master_bus_handle_t bus;
static i2c_master_dev_handle_t dev;
static int64_t settle_until_us;

typedef enum { NONE, SHT4X, SHT3X, HDC1080 } model_t;
static const char *const names[] = {[SHT4X] = "SHT4x", [SHT3X] = "SHT3x", [HDC1080] = "HDC1080"};
static model_t active;

void temp_rh_init(i2c_master_bus_handle_t master)
{
    bus = master;
    i2c_device_config_t cfg = {.device_address = addresses[0], .scl_speed_hz = 100000};
    ESP_ERROR_CHECK(i2c_master_bus_add_device(bus, &cfg, &dev));
}

static esp_err_t sht_measure(model_t model, readings_t *r)
{
    const uint8_t sht4x[] = {0xFD};
    // 不用 SHT3x 的 0x2400：同地址换成 SHT4x 时，首字节 0x24 是加热命令。
    const uint8_t sht3x[] = {0x2C, 0x06};
    uint16_t raw[2];
    esp_err_t err = model == SHT4X ? sensirion_read(dev, sht4x, sizeof sht4x, 10000, raw, 2)
                                  : sensirion_read(dev, sht3x, sizeof sht3x, 20000, raw, 2);
    if (err != ESP_OK) {
        return err;
    }
    sensirion_temp_rh(raw, &r->temp_c, &r->rh);
    if (model == SHT4X) {
        r->rh = fminf(100, fmaxf(0, -6 + 1.25f * r->rh));
    }
    return ESP_OK;
}

static uint16_t be16(const uint8_t *bytes)
{
    return (uint16_t)bytes[0] << 8 | bytes[1];
}

static esp_err_t hdc1080_start(void)
{
    // 先查器件 ID：厂商 ID 的寄存器地址 0xFE 会复位同地址的 Si7021。
    const uint16_t ids[] = {0x1050, 0x5449};
    for (int i = 0; i < 2; i++) {
        uint8_t reg = 0xFF - i, bytes[2];
        esp_err_t err = i2c_master_transmit_receive(dev, &reg, 1, bytes, sizeof bytes, TIMEOUT_MS);
        if (err != ESP_OK) {
            return err;
        }
        if (be16(bytes) != ids[i]) {
            return ESP_ERR_NOT_FOUND;
        }
    }
    const uint8_t config[] = {0x02, 0x10, 0x00}; // 一次触发顺序测量温湿度，均为 14 位
    return i2c_master_transmit(dev, config, sizeof config, TIMEOUT_MS);
}

static esp_err_t hdc1080_measure(readings_t *r)
{
    uint8_t reg = 0, bytes[4];
    esp_err_t err = i2c_master_transmit(dev, &reg, 1, TIMEOUT_MS);
    if (err != ESP_OK) {
        return err;
    }
    usleep(20000);
    err = i2c_master_receive(dev, bytes, sizeof bytes, TIMEOUT_MS);
    if (err != ESP_OK) {
        return err;
    }
    // 两个 14 位结果的低两位恒为零，可识别读取中途断开时的全高电平。
    if ((bytes[1] | bytes[3]) & 3) {
        return ESP_ERR_INVALID_RESPONSE;
    }
    r->temp_c = 165.0f * be16(bytes) / 65536.0f - 40;
    r->rh = 100.0f * be16(bytes + 2) / 65536.0f;
    return ESP_OK;
}

static esp_err_t measure(model_t model, readings_t *r)
{
    return model == HDC1080 ? hdc1080_measure(r) : sht_measure(model, r);
}

// 同地址器件收到不支持的命令，可能 NACK，也可能返回不符合协议的数据。
static bool protocol_mismatch(esp_err_t err)
{
    return err == ESP_ERR_INVALID_RESPONSE || err == ESP_ERR_INVALID_CRC;
}

static esp_err_t detect(readings_t *r)
{
    esp_err_t last = ESP_ERR_NOT_FOUND;
    for (size_t i = 0; i < sizeof addresses; i++) {
        uint8_t addr = addresses[i];
        esp_err_t err = i2c_master_probe(bus, addr, TIMEOUT_MS);
        if (err == ESP_ERR_NOT_FOUND) {
            continue;
        }
        if (err != ESP_OK) {
            return err;
        }
        err = i2c_master_device_change_address(dev, addr, TIMEOUT_MS);
        if (err != ESP_OK) {
            return err;
        }
        // SHT3x 使用双字节命令；在共享地址先发 SHT4x 的单字节 0xFD 可能卡住总线。
        model_t model = addr == 0x46 ? SHT4X : SHT3X;
        if (addr == HDC1080_ADDR) {
            err = hdc1080_start();
            if (err != ESP_OK) {
                return err;
            }
            model = HDC1080;
        }
        err = measure(model, r);
        if (model == SHT3X && protocol_mismatch(err)) {
            // SHT4x 拒绝双字节命令后，立即发测量命令也可能被 NACK。
            usleep(1000);
            model = SHT4X;
            err = sht_measure(model, r);
        }
        if (err == ESP_OK) {
            active = model;
            ESP_LOGI(TAG, "%s attached at 0x%02x", names[model], addr);
            return ESP_OK;
        }
        if (!protocol_mismatch(err)) {
            return err;
        }
        last = err;
    }
    return last;
}

void temp_rh_sample(readings_t *r)
{
    if (esp_timer_get_time() < settle_until_us) {
        r->temp_c = r->rh = NAN;
    } else {
        esp_err_t err = active == NONE ? detect(r) : measure(active, r);
        if (err == ESP_ERR_NOT_FOUND) {
            return; // 仅确认没有独立传感器时才保留 CO₂ 模块的温湿度。
        }
        if (err != ESP_OK) {
            ESP_LOGW(TAG, "read failed: %s", esp_err_to_name(err));
            active = NONE;
            r->temp_c = r->rh = NAN;
        }
    }
    r->temp_rh_sensor = names[active];
}

esp_err_t temp_rh_heat(void)
{
    readings_t r = readings_get();
    if (active != SHT4X || !(r.temp_c < 65)) {
        return ESP_ERR_NOT_ALLOWED;
    }
    r.temp_c = r.rh = NAN;
    readings_set(&r);
    uint8_t cmd = 0x39;
    uint16_t raw[2];
    esp_err_t err = sensirion_read(dev, &cmd, 1, 1100000, raw, 2);
    // 即使回读失败，传感器也可能已经加热。
    settle_until_us = esp_timer_get_time() + 60 * 1000000;
    return err;
}
