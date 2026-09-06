#include "display.h"

#include <assert.h>
#include <time.h>

#include "driver/gpio.h"
#include "driver/ledc.h"
#include "driver/spi_master.h"
#include "esp_lcd_panel_io.h"
#include "esp_lcd_panel_ops.h"
#include "esp_lcd_panel_vendor.h"
#include "esp_lvgl_port.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "nvs.h"
#include "ui.h"

// SPI 的三根线走 IOMUX 引脚才能跑 80 MHz；RES 用的 GPIO2 是启动引脚，板上要有上拉
#define PIN_SCL 6
#define PIN_SDA 7
#define PIN_CS 10
#define PIN_DC 5
#define PIN_RST 2
#define PIN_BLK 1
#define PIN_BUTTON 9 // 按下拉低，内部上拉；这是启动引脚，复位时被拉低进下载模式，开机后才当按键
#define LONG_PRESS 25 // 20 ms 一次采样，0.5 s
#define H_RES 240
#define V_RES 280
#define BUF_LINES 40 // 双缓冲共 38 KB

static esp_lcd_panel_handle_t panel;
static nvs_handle_t nvs;
// settings 在 LVGL 任务（每秒的 on_tick）和 HTTP 任务（display_set）之间共享，读写都在 LVGL 锁里
static display_settings_t settings = {.on = true, .brightness = 70, .night_brightness = 20, .night_from = 22, .night_to = 7, .invert = true};
static bool lit; // 第一帧画完才开背光，不闪显存里的随机内容

static bool is_night(void)
{
    time_t now = time(NULL);
    if (now < 1700000000 || settings.night_from == settings.night_to) { // 没对上时间不知道几点
        return false;
    }
    struct tm tm;
    localtime_r(&now, &tm);
    int h = tm.tm_hour, from = settings.night_from, to = settings.night_to;
    return from < to ? h >= from && h < to : h >= from || h < to;
}

// 亮度按平方映射到占空比，滑条中段才有变化感；只要不是 0 就至少给 2 级，最低档不能变成全黑
static void apply_backlight(void)
{
    int b = lit && settings.on ? (is_night() ? settings.night_brightness : settings.brightness) : 0;
    ESP_ERROR_CHECK(ledc_set_duty(LEDC_LOW_SPEED_MODE, LEDC_CHANNEL_0, b ? 2 + b * b * 253 / 10000 : 0));
    ESP_ERROR_CHECK(ledc_update_duty(LEDC_LOW_SPEED_MODE, LEDC_CHANNEL_0));
}

static void apply_panel(void)
{
    ESP_ERROR_CHECK(esp_lcd_panel_invert_color(panel, settings.invert));
    ESP_ERROR_CHECK(esp_lcd_panel_mirror(panel, settings.flip, settings.flip)); // 显存 320 行里可见的 280 行居中，翻转后偏移仍是 20
    ESP_ERROR_CHECK(esp_lcd_panel_disp_on_off(panel, settings.on));
    lv_obj_invalidate(lv_screen_active());
}

static void on_tick(lv_timer_t *timer)
{
    ui_update();
    apply_backlight(); // 夜间时段到点自动切
}

static void set_on(bool on)
{
    display_settings_t s = settings;
    s.on = on;
    ESP_ERROR_CHECK(display_set(s));
}

// 按住够 2 次采样才算按下（消抖），松手算短按：翻页，熄屏时只点亮；按住满 LONG_PRESS 当场算长按：熄屏或点亮，之后松手不再算
static void on_button(lv_timer_t *timer)
{
    static int held;
    if (gpio_get_level(PIN_BUTTON) == 0) {
        if (held < LONG_PRESS && ++held == LONG_PRESS) {
            set_on(!settings.on);
        }
        return;
    }
    if (held >= 2 && held < LONG_PRESS) {
        if (settings.on) {
            ui_next_page();
        } else {
            set_on(true);
        }
    }
    held = 0;
}

void display_start(void)
{
    ESP_ERROR_CHECK(nvs_open("envmon", NVS_READWRITE, &nvs));
    display_settings_t saved;
    size_t len = sizeof saved;
    if (nvs_get_blob(nvs, "screen", &saved, &len) == ESP_OK && len == sizeof saved && saved.brightness <= 100 &&
        saved.night_brightness <= 100 && saved.night_from <= 23 && saved.night_to <= 23) { // 没存过、结构变了或值越界都用默认值
        settings = saved;
    }

    ledc_timer_config_t timer = {.speed_mode = LEDC_LOW_SPEED_MODE, .duty_resolution = LEDC_TIMER_8_BIT, .timer_num = LEDC_TIMER_0,
                                 .freq_hz = 5000, .clk_cfg = LEDC_AUTO_CLK};
    ESP_ERROR_CHECK(ledc_timer_config(&timer));
    ledc_channel_config_t channel = {.gpio_num = PIN_BLK, .speed_mode = LEDC_LOW_SPEED_MODE, .channel = LEDC_CHANNEL_0, .timer_sel = LEDC_TIMER_0};
    ESP_ERROR_CHECK(ledc_channel_config(&channel));
    gpio_config_t button = {.pin_bit_mask = 1ULL << PIN_BUTTON, .mode = GPIO_MODE_INPUT, .pull_up_en = GPIO_PULLUP_ENABLE};
    ESP_ERROR_CHECK(gpio_config(&button));

    spi_bus_config_t bus = {.sclk_io_num = PIN_SCL, .mosi_io_num = PIN_SDA, .miso_io_num = -1, .quadwp_io_num = -1, .quadhd_io_num = -1,
                            .max_transfer_sz = H_RES * BUF_LINES * 2};
    ESP_ERROR_CHECK(spi_bus_initialize(SPI2_HOST, &bus, SPI_DMA_CH_AUTO));
    esp_lcd_panel_io_handle_t io;
    esp_lcd_panel_io_spi_config_t io_cfg = {.cs_gpio_num = PIN_CS, .dc_gpio_num = PIN_DC, .pclk_hz = 80 * 1000 * 1000,
                                            .lcd_cmd_bits = 8, .lcd_param_bits = 8, .trans_queue_depth = 10};
    ESP_ERROR_CHECK(esp_lcd_new_panel_io_spi(SPI2_HOST, &io_cfg, &io));
    esp_lcd_panel_dev_config_t panel_cfg = {.reset_gpio_num = PIN_RST, .rgb_ele_order = LCD_RGB_ELEMENT_ORDER_RGB, .bits_per_pixel = 16};
    ESP_ERROR_CHECK(esp_lcd_new_panel_st7789(io, &panel_cfg, &panel));
    ESP_ERROR_CHECK(esp_lcd_panel_reset(panel));
    ESP_ERROR_CHECK(esp_lcd_panel_init(panel));
    ESP_ERROR_CHECK(esp_lcd_panel_set_gap(panel, 0, 20));

    lvgl_port_cfg_t port_cfg = ESP_LVGL_PORT_INIT_CONFIG();
    port_cfg.task_stack = 8192; // 刷新时要读 littlefs 里的历史
    ESP_ERROR_CHECK(lvgl_port_init(&port_cfg));
    lvgl_port_display_cfg_t disp_cfg = {.io_handle = io, .panel_handle = panel, .buffer_size = H_RES * BUF_LINES, .double_buffer = true,
                                        .hres = H_RES, .vres = V_RES, .color_format = LV_COLOR_FORMAT_RGB565,
                                        .flags = {.buff_dma = true, .swap_bytes = true}};
    lv_display_t *disp = lvgl_port_add_disp(&disp_cfg);
    assert(disp != NULL);

    lvgl_port_lock(0);
    ui_create();
    lv_timer_ready(lv_timer_create(on_tick, 1000, NULL)); // 第一次刷新也在 LVGL 任务里跑，读历史要它那 8 KB 的栈
    lv_timer_create(on_button, 20, NULL);
    apply_panel();
    lvgl_port_unlock();
    vTaskDelay(pdMS_TO_TICKS(200));
    lvgl_port_lock(0);
    lit = true;
    apply_backlight();
    lvgl_port_unlock();
}

display_settings_t display_get(void)
{
    lvgl_port_lock(0);
    display_settings_t s = settings;
    lvgl_port_unlock();
    return s;
}

esp_err_t display_set(display_settings_t s)
{
    esp_err_t err = nvs_set_blob(nvs, "screen", &s, sizeof s);
    if (err == ESP_OK) {
        err = nvs_commit(nvs);
    }
    if (err != ESP_OK) {
        return err;
    }
    lvgl_port_lock(0);
    settings = s;
    apply_panel();
    apply_backlight();
    lvgl_port_unlock();
    return ESP_OK;
}
