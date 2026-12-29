// ST7789 竖屏，接线和支持的分辨率见 README。
#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "esp_err.h"

typedef struct {
    bool on;                      // 熄屏时背光和面板输出都关，页面照常刷新
    uint8_t brightness;           // 0~100
    uint8_t night_brightness;     // 0~100
    uint8_t night_from, night_to; // 夜间时段的整点，from 到 to 不含 to，可跨午夜；相同表示不启用
    bool flip;                    // 转 180°，屏幕倒着装时用
    bool invert;                  // INVON，IPS 模组要开
    bool english;
    uint16_t height;
    bool bgr; // 面板初始化时读取，重启后生效
} display_settings_t;

static inline bool display_height_valid(int height)
{
    return height == 240 || height == 280 || height == 320;
}

// 需要 readings、history、wifi 都已启动；每秒刷新
void display_start(void);
display_settings_t display_get(void);
// 未指定亮屏开关时保留按键设置的最新状态。
esp_err_t display_set(display_settings_t s, bool set_power);
