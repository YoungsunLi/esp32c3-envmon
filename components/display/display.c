#include "display.h"

#include <assert.h>
#include <stddef.h>
#include <string.h>
#include <time.h>

#include "board_pins.h"
#include "devtime.h"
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

#define LONG_PRESS 25 // 20 ms 一次采样，0.5 s
#define H_RES 240
#define BUF_LINES 40 // 双缓冲共 38 KB
// 新字段单独存，升级和回滚时都能读原长度的屏幕配置。
#define SCREEN_BYTES offsetof(display_settings_t, english)

static esp_lcd_panel_handle_t panel;
static nvs_handle_t nvs;
// settings 在 LVGL 任务（每秒的 on_tick）和 HTTP 任务（display_set）之间共享，读写都在 LVGL 锁里
static display_settings_t settings = {.on = true, .brightness = 70, .night_brightness = 20, .night_from = 22, .night_to = 7, .invert = true, .height = 280};
static bool lit; // 第一帧画完才开背光，不闪显存里的随机内容

static bool is_night(void)
{
    time_t now = time(NULL);
    if (now < 1700000000 || settings.night_from == settings.night_to) { // 没对上时间不知道几点
        return false;
    }
    int h = devtime_local(now).tm_hour, from = settings.night_from, to = settings.night_to;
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
    // 方屏用显存前 240 行，翻转后从另一端寻址；280 行屏居中。
    int height = lv_display_get_vertical_resolution(NULL);
    int gap = height == 240 ? (settings.flip ? 80 : 0) : (320 - height) / 2;
    ESP_ERROR_CHECK(esp_lcd_panel_set_gap(panel, 0, gap));
    ESP_ERROR_CHECK(esp_lcd_panel_mirror(panel, settings.flip, settings.flip));
    ESP_ERROR_CHECK(esp_lcd_panel_disp_on_off(panel, settings.on));
    lv_obj_invalidate(lv_screen_active());
}

static void on_tick(lv_timer_t *timer)
{
    if (lv_display_get_vertical_resolution(NULL) != settings.height) {
        lv_display_set_resolution(NULL, H_RES, settings.height);
        apply_panel(); // esp_lvgl_port 在分辨率变化时会重设镜像方向
        ui_create();
    }
    ui_update(settings.english);
    apply_backlight(); // 夜间时段到点自动切
}

static void set_on(bool on)
{
    display_settings_t s = settings;
    s.on = on;
    ESP_ERROR_CHECK(display_set(s, true));
}

// 按住够 2 次采样才算按下（消抖），松手算短按：翻页，熄屏时只点亮；按住满 LONG_PRESS 当场算长按：熄屏或点亮，之后松手不再算
static void on_button(lv_timer_t *timer)
{
    static int held;
    if (gpio_get_level(ENVMON_BUTTON) == 0) {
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

static bool load_flag(const char *key)
{
    uint8_t value;
    esp_err_t err = nvs_get_u8(nvs, key, &value);
    if (err == ESP_ERR_NVS_NOT_FOUND) {
        return false;
    }
    ESP_ERROR_CHECK(err);
    return value == 1;
}

void display_start(void)
{
    ESP_ERROR_CHECK(nvs_open("envmon", NVS_READWRITE, &nvs));
    display_settings_t saved = settings;
    size_t len = SCREEN_BYTES;
    if (nvs_get_blob(nvs, "screen", &saved, &len) == ESP_OK && len == SCREEN_BYTES && saved.brightness <= 100 &&
        saved.night_brightness <= 100 && saved.night_from <= 23 && saved.night_to <= 23) {
        settings = saved;
    }
    settings.english = load_flag("screen_en");
    settings.bgr = load_flag("screen_bgr");
    uint16_t height;
    esp_err_t err = nvs_get_u16(nvs, "screen_h", &height);
    if (err != ESP_ERR_NVS_NOT_FOUND) {
        ESP_ERROR_CHECK(err);
        if (display_height_valid(height)) {
            settings.height = height;
        }
    }

    ledc_timer_config_t timer = {.speed_mode = LEDC_LOW_SPEED_MODE, .duty_resolution = LEDC_TIMER_8_BIT, .timer_num = LEDC_TIMER_0,
                                 .freq_hz = 5000, .clk_cfg = LEDC_AUTO_CLK};
    ESP_ERROR_CHECK(ledc_timer_config(&timer));
    ledc_channel_config_t channel = {.gpio_num = ENVMON_LCD_BLK, .speed_mode = LEDC_LOW_SPEED_MODE, .channel = LEDC_CHANNEL_0, .timer_sel = LEDC_TIMER_0};
    ESP_ERROR_CHECK(ledc_channel_config(&channel));
    gpio_config_t button = {.pin_bit_mask = 1ULL << ENVMON_BUTTON, .mode = GPIO_MODE_INPUT, .pull_up_en = GPIO_PULLUP_ENABLE};
    ESP_ERROR_CHECK(gpio_config(&button));

    spi_bus_config_t bus = {.sclk_io_num = ENVMON_LCD_SCLK, .mosi_io_num = ENVMON_LCD_MOSI, .miso_io_num = -1, .quadwp_io_num = -1, .quadhd_io_num = -1,
                            .max_transfer_sz = H_RES * BUF_LINES * 2};
    ESP_ERROR_CHECK(spi_bus_initialize(SPI2_HOST, &bus, SPI_DMA_CH_AUTO));
    esp_lcd_panel_io_handle_t io;
    esp_lcd_panel_io_spi_config_t io_cfg = {.cs_gpio_num = ENVMON_LCD_CS, .dc_gpio_num = ENVMON_LCD_DC, .pclk_hz = SPI_MASTER_FREQ_40M,
                                            .lcd_cmd_bits = 8, .lcd_param_bits = 8, .trans_queue_depth = 10};
    ESP_ERROR_CHECK(esp_lcd_new_panel_io_spi(SPI2_HOST, &io_cfg, &io));
    esp_lcd_panel_dev_config_t panel_cfg = {.reset_gpio_num = ENVMON_LCD_RST, .bits_per_pixel = 16,
                                            .rgb_ele_order = settings.bgr ? LCD_RGB_ELEMENT_ORDER_BGR : LCD_RGB_ELEMENT_ORDER_RGB};
    ESP_ERROR_CHECK(esp_lcd_new_panel_st7789(io, &panel_cfg, &panel));
    ESP_ERROR_CHECK(esp_lcd_panel_reset(panel));
    ESP_ERROR_CHECK(esp_lcd_panel_init(panel));

    lvgl_port_cfg_t port_cfg = ESP_LVGL_PORT_INIT_CONFIG();
    port_cfg.task_stack = 8192; // 刷新时要读 littlefs 里的历史
    ESP_ERROR_CHECK(lvgl_port_init(&port_cfg));
    lvgl_port_display_cfg_t disp_cfg = {.io_handle = io, .panel_handle = panel, .buffer_size = H_RES * BUF_LINES, .double_buffer = true,
                                        .hres = H_RES, .vres = settings.height, .color_format = LV_COLOR_FORMAT_RGB565,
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

static esp_err_t commit_if_ok(esp_err_t err)
{
    return err == ESP_OK ? nvs_commit(nvs) : err;
}

static esp_err_t save_flag(const char *key, bool *current, bool value)
{
    if (*current == value) {
        return ESP_OK;
    }
    esp_err_t err = commit_if_ok(nvs_set_u8(nvs, key, value));
    if (err == ESP_OK) {
        *current = value;
    }
    return err;
}

esp_err_t display_set(display_settings_t s, bool set_power)
{
    lvgl_port_lock(0);
    if (!set_power) {
        s.on = settings.on;
    }
    // NVS 不支持跨键回滚，第二个键写入失败时第一个键也必须生效。
    esp_err_t err = ESP_OK;
    if (memcmp(&settings, &s, SCREEN_BYTES) != 0) {
        err = commit_if_ok(nvs_set_blob(nvs, "screen", &s, SCREEN_BYTES));
        if (err == ESP_OK) {
            memcpy(&settings, &s, SCREEN_BYTES);
            apply_panel();
            apply_backlight();
        }
    }
    if (err == ESP_OK) {
        err = save_flag("screen_en", &settings.english, s.english);
    }
    if (err == ESP_OK) {
        err = save_flag("screen_bgr", &settings.bgr, s.bgr);
    }
    if (err == ESP_OK && settings.height != s.height) {
        err = commit_if_ok(nvs_set_u16(nvs, "screen_h", s.height));
        if (err == ESP_OK) {
            settings.height = s.height;
        }
    }
    lvgl_port_unlock();
    return err;
}
