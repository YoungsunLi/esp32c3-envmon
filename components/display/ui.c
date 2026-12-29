#include "ui.h"

#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "comfort.h"
#include "devtime.h"
#include "esp_app_desc.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "history.h"
#include "lvgl.h"
#include "readings.h"
#include "sdkconfig.h"
#include "wifi.h"

LV_FONT_DECLARE(barlow_60);
LV_FONT_DECLARE(barlow_40);
LV_FONT_DECLARE(barlow_34);
LV_FONT_DECLARE(barlow_28);
LV_FONT_DECLARE(barlow_16);
LV_FONT_DECLARE(noto_16);
LV_FONT_DECLARE(noto_16_medium);

// 色板和网页一致（环境读数正常一律白、出区才着色），只有底和卡片按 LCD 调深了
#define C_BG 0x000000 // 网页是 #0a0b0d，LCD 上近黑只会发灰
#define C_SURFACE 0x0b0d10 // 网页是 #212326
#define C_INK 0xe6e9ee
#define C_MUTED 0x868c94
#define C_LINE 0x363a3f
#define C_FAIR 0xe0b33a
#define C_HIGH 0xef8446
#define C_BAD 0xe25560
#define C_COLD 0x4f9ff0
#define C_COOL 0x7fc3e6
#define C_ZONE 0xd6d9de // 轨道的舒适段：白就是正常

#define PAD 10
#define NAME_BASE 22 // 名称行基线（卡片内）
#define TRACK_H 6
#define PAGES 2
#define MESSAGE_W 224 // 避开屏幕圆角
#define SETUP_SSID CONFIG_ENVMON_DEVICE_NAME "-setup"
#define SETUP_IP "192.168.4.1"

static bool english;
static const char *const CO2_WORDS[][4] = {{"良好", "一般", "偏高", "请通风"}, {"Good", "Fair", "High", "Ventilate"}};
static const uint32_t CO2_COLORS[] = {C_INK, C_FAIR, C_HIGH, C_BAD};
static const uint32_t CO2_TRACK[] = {C_ZONE, C_FAIR, C_HIGH, C_BAD};
static const float CO2_BOUNDS[] = {0, 0.25f, 0.375f, 0.6875f, 1}; // 400–2000 上的 800/1000/1500，分段边界也是刻度位置
static const char *const TEMP_WORDS[][5] = {{"偏冷", "稍冷", "舒适", "稍热", "偏热"}, {"Cold", "Cool", "OK", "Warm", "Hot"}};
static const uint32_t TEMP_COLORS[] = {C_COLD, C_COOL, C_INK, C_FAIR, C_HIGH};
static const uint32_t TEMP_TRACK[] = {C_COLD, C_COOL, C_ZONE, C_FAIR, C_HIGH};
static const char *const RH_WORDS[][5] = {{"太干", "偏干", "舒适", "偏湿", "太湿"}, {"Too dry", "Dry", "OK", "Humid", "Too humid"}};
static const uint32_t RH_COLORS[] = {C_HIGH, C_FAIR, C_INK, C_COOL, C_COLD};
static const uint32_t RH_TRACK[] = {C_HIGH, C_FAIR, C_ZONE, C_COOL, C_COLD};
static const char *const WEEKDAYS[][7] = {{"周日", "周一", "周二", "周三", "周四", "周五", "周六"}, {"Sun", "Mon", "Tue", "Wed", "Thu", "Fri", "Sat"}};

static const char *tr(const char *zh, const char *en)
{
    return english ? en : zh;
}

// 游标：轨道下的小三角，颜色靠 recolor
static const uint8_t TRI_DATA[] = {
    0x00, 0x00, 0x00, 0x80, 0x80, 0x00, 0x00, 0x00, //
    0x00, 0x00, 0x40, 0xff, 0xff, 0x40, 0x00, 0x00, //
    0x00, 0x20, 0xff, 0xff, 0xff, 0xff, 0x20, 0x00, //
    0x00, 0xc0, 0xff, 0xff, 0xff, 0xff, 0xc0, 0x00, //
    0x80, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0x80, //
};
static const lv_image_dsc_t TRI = {
    .header = {.magic = LV_IMAGE_HEADER_MAGIC, .cf = LV_COLOR_FORMAT_A8, .w = 8, .h = 5, .stride = 8},
    .data_size = sizeof TRI_DATA,
    .data = TRI_DATA,
};

typedef struct {
    lv_obj_t *card, *state, *value, *unit, *track, *tri, *seg[5], *zl[5];
    int w, track_y, zl_base;
    int decimals;
    float shown, target, lo, hi; // 正在显示的值（动画中间值）、动画目标、轨道两端
} card_t;

// 翻页只替换卡片，切换分辨率时才重建时钟和底栏。
static lv_obj_t *page, *clock_group, *clock_time, *clock_sec, *clock_wd, *clock_date, *setup_hint, *message, *dots[PAGES];
static int page_no, height;

// 第一页
static card_t co2, temp, rh;
static lv_obj_t *ext;
static comfort_zone_t zone;
static int ticks;

// 系统页
static lv_obj_t *net_state, *net_addr, *net_sub, *dev_val[4];

// 标签按基线定位；w > 0 时定宽并按 align 对齐
static lv_obj_t *label(lv_obj_t *parent, const lv_font_t *font, uint32_t color, int x, int baseline, int w, lv_text_align_t align)
{
    lv_obj_t *l = lv_label_create(parent);
    lv_obj_set_style_text_font(l, font, 0);
    lv_obj_set_style_text_color(l, lv_color_hex(color), 0);
    int h = lv_font_get_line_height(font);
    lv_obj_set_pos(l, x, baseline - (h - font->base_line));
    if (w > 0) {
        lv_obj_set_size(l, w, h);
        lv_label_set_long_mode(l, LV_LABEL_LONG_MODE_DOTS);
        lv_obj_set_style_text_align(l, align, 0);
    }
    return l;
}

static lv_obj_t *box(lv_obj_t *parent, int x, int y, int w, int h, uint32_t color, int radius)
{
    lv_obj_t *o = lv_obj_create(parent);
    lv_obj_remove_style_all(o);
    lv_obj_remove_flag(o, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_pos(o, x, y);
    lv_obj_set_size(o, w, h);
    lv_obj_set_style_bg_color(o, lv_color_hex(color), 0);
    lv_obj_set_style_bg_opa(o, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(o, radius, 0);
    return o;
}

// 字体里只有 ASCII 和页面用到的汉字，别的 SSID 画不出来
static bool ascii_only(const char *s)
{
    for (; *s; s++) {
        if ((unsigned char)*s >= 0x80) {
            return false;
        }
    }
    return true;
}

static lv_obj_t *card_box(lv_align_t align, int x, int w, int h)
{
    int pad = height == 320 ? 5 : 0;
    lv_obj_t *card = box(page, x, 0, w, h + 2 * pad, C_SURFACE, 10);
    lv_obj_set_align(card, align);
    lv_obj_set_style_pad_ver(card, pad, 0);
    return card;
}

// 卡片：名称行（名称 + 右侧状态词）、大数字 + 单位、轨道、游标；刻度和分段由 scale() 加
static void card_create(card_t *c, lv_align_t align, int x, int w, int h, const char *name, const lv_font_t *font, int value_base,
                        int track_y, int zl_base)
{
    *c = (card_t){.w = w, .track_y = track_y, .zl_base = zl_base, .shown = NAN, .target = INFINITY}; // target 先取个不可能的值，第一次一定画
    c->card = card_box(align, x, w, h);
    lv_label_set_text(label(c->card, &noto_16, C_MUTED, PAD, NAME_BASE, 0, 0), name);
    c->state = label(c->card, &noto_16_medium, C_INK, w - PAD - 90, NAME_BASE, 90, LV_TEXT_ALIGN_RIGHT);
    c->value = label(c->card, font, C_INK, PAD, value_base, 0, 0);
    c->unit = label(c->card, &barlow_16, C_MUTED, PAD, value_base, 0, 0);
    c->track = box(c->card, PAD, track_y, w - 2 * PAD, TRACK_H, C_LINE, TRACK_H / 2);
    lv_obj_set_style_clip_corner(c->track, true, 0);
    c->tri = lv_image_create(c->card);
    lv_image_set_src(c->tri, &TRI);
    lv_obj_set_style_image_recolor_opa(c->tri, LV_OPA_COVER, 0);
    lv_obj_set_y(c->tri, track_y + TRACK_H + 2);
}

// 轨道分成 nseg 段着色，bounds 是 0~1 的分界；刻度文字居中在 pos 处再挪 shift 像素，贴边和挨得近的靠它错开
static void scale(card_t *c, int nseg, const float *bounds, const uint32_t *colors, int nlab, const float *pos, const char *const *text,
                  const int *shift)
{
    int tw = c->w - 2 * PAD;
    for (int i = 0; i < 5; i++) { // 温湿度的分段和刻度随季节变，重建前先删
        if (c->seg[i] != NULL) {
            lv_obj_delete(c->seg[i]);
            c->seg[i] = NULL;
        }
        if (c->zl[i] != NULL) {
            lv_obj_delete(c->zl[i]);
            c->zl[i] = NULL;
        }
    }
    for (int i = 0; i < nseg; i++) {
        int x0 = lroundf(bounds[i] * tw), x1 = lroundf(bounds[i + 1] * tw);
        c->seg[i] = box(c->track, x0, 0, x1 - x0, TRACK_H, colors[i], 0);
    }
    for (int i = 0; i < nlab; i++) {
        const int lw = 40;
        int cx = PAD + lroundf(pos[i] * tw) + shift[i];
        c->zl[i] = label(c->card, &barlow_16, C_MUTED, cx - lw / 2, c->zl_base, lw, LV_TEXT_ALIGN_CENTER);
        lv_label_set_text(c->zl[i], text[i]);
    }
}

// 温湿度：轨道 lo~hi 之外的 tlo~thi 是"偏/太"，舒适区两边各留 margin 的"稍"段
static void scale5(card_t *c, float tlo, float thi, int lo, int hi, float margin, const uint32_t *colors)
{
    c->lo = tlo;
    c->hi = thi;
    float p[6] = {0, (lo - margin - tlo) / (thi - tlo), (lo - tlo) / (thi - tlo), (hi - tlo) / (thi - tlo), (hi + margin - tlo) / (thi - tlo), 1};
    char t1[8], t2[8];
    snprintf(t1, sizeof t1, "%d", lo);
    snprintf(t2, sizeof t2, "%d", hi);
    const char *const text[] = {t1, t2};
    static const int shift[] = {0, 0};
    scale(c, 5, p, colors, 2, &p[2], text, shift);
}

static void card_value(card_t *c, const char *value)
{
    lv_label_set_text(c->value, value);
    lv_obj_update_layout(c->value);
    lv_obj_set_x(c->unit, PAD + lv_obj_get_width(c->value) + 5);
}

static void card_draw(card_t *c)
{
    char buf[16];
    snprintf(buf, sizeof buf, "%.*f", c->decimals, c->shown);
    card_value(c, buf);
    float pct = fminf(fmaxf((c->shown - c->lo) / (c->hi - c->lo), 0), 1);
    lv_obj_set_x(c->tri, PAD + lroundf(pct * (c->w - 2 * PAD)) - 4);
}

static void on_anim(void *var, int32_t v)
{
    card_t *c = var;
    c->shown = v / 100.0f;
    card_draw(c);
}

static void card_set(card_t *c, float value, const char *word, uint32_t color)
{
    bool has = !isnan(value);
    // 传感器刚接入、还没出首帧时，数值仍为 NAN，但状态词已变。
    if (has ? value == c->target : isnan(c->target) && strcmp(lv_label_get_text(c->state), word) == 0) {
        return; // 目标没变，正在跑的动画接着跑
    }
    c->target = value;
    lv_color_t col = lv_color_hex(has ? color : C_MUTED);
    lv_obj_set_style_text_color(c->value, col, 0);
    lv_label_set_text(c->state, word);
    lv_obj_set_style_text_color(c->state, col, 0);
    lv_anim_delete(c, on_anim);
    if (!has) {
        c->shown = NAN;
        card_value(c, "—");
        lv_obj_add_flag(c->tri, LV_OBJ_FLAG_HIDDEN);
        return;
    }
    lv_obj_set_style_image_recolor(c->tri, col, 0);
    lv_obj_remove_flag(c->tri, LV_OBJ_FLAG_HIDDEN);
    if (isnan(c->shown)) { // 第一次直接显示
        c->shown = value;
        card_draw(c);
        return;
    }
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, c);
    lv_anim_set_exec_cb(&a, on_anim);
    lv_anim_set_values(&a, lroundf(c->shown * 100), lroundf(value * 100));
    lv_anim_set_duration(&a, 2000);
    lv_anim_set_path_cb(&a, lv_anim_path_ease_out);
    lv_anim_start(&a);
}

static int band5(float v, int lo, int hi, float margin)
{
    return v < lo - margin ? 0 : v < lo ? 1 : v <= hi ? 2 : v <= hi + margin ? 3 : 4;
}

// 近 24 小时的二氧化碳极值（放不下 "24h" 前缀，只显示范围）
static void extremes(void)
{
    enum { N = 288 }; // 5 分钟一桶
    history_point_t *pts = malloc(N * sizeof *pts);
    assert(pts != NULL);
    history_query(1440, pts, N);
    float lo = INFINITY, hi = -INFINITY;
    int first = -1;
    for (int i = 0; i < N; i++) {
        if (!isnan(pts[i].co2_ppm)) {
            if (first < 0) {
                first = i;
            }
            lo = fminf(lo, pts[i].co2_ppm);
            hi = fmaxf(hi, pts[i].co2_ppm);
        }
    }
    free(pts);
    char buf[32] = "";
    if (first >= 0) {
        snprintf(buf, sizeof buf, "%.0f–%.0f", lo, hi);
    }
    lv_label_set_text(ext, buf);
}

// 第一页：二氧化碳、温度、湿度三张读数卡
static void page1_create(void)
{
    card_create(&co2, LV_ALIGN_TOP_LEFT, 6, 228, 112, tr("二氧化碳", "CO2"), &barlow_60, 72, 80, 108);
    co2.lo = 400;
    co2.hi = 2000;
    ext = label(co2.card, &barlow_16, C_MUTED, PAD + (english ? 32 : 64) + 8, NAME_BASE, 0, 0);
    static const char *const text[] = {"400", "800", "1000", "1500", "2000"};
    static const int shift[] = {12, -5, 5, 0, -16}; // 两端的贴轨道边；800 和 1000 居中会重叠，各错开 5 px
    scale(&co2, 4, CO2_BOUNDS, CO2_TRACK, 5, CO2_BOUNDS, text, shift);
    card_create(&temp, LV_ALIGN_BOTTOM_LEFT, 6, 111, 95, tr("温度", "Temp"), &barlow_40, 58, 64, 92);
    card_create(&rh, LV_ALIGN_BOTTOM_LEFT, 123, 111, 95, tr("湿度", "RH"), &barlow_40, 58, 64, 92);
    temp.decimals = 1;
    lv_label_set_text(co2.unit, "ppm");
    lv_label_set_text(temp.unit, "°C");
    lv_label_set_text(rh.unit, "%RH");
    zone = (comfort_zone_t){0}; // 新建的卡还没有分段和极值，第一次刷新要全画
    ticks = 0;
}

static void page1_update(void)
{
    comfort_zone_t z = comfort_zone();
    if (memcmp(&z, &zone, sizeof z) != 0) {
        zone = z;
        scale5(&temp, z.t_lo - 6, z.t_hi + 6, z.t_lo, z.t_hi, 2, TEMP_TRACK);
        scale5(&rh, 0, 100, z.rh_lo, z.rh_hi, 10, RH_TRACK);
        temp.target = rh.target = INFINITY; // 区间变了，值没变状态词和游标也要重画
    }
    readings_t r = readings_get();
    bool has = !isnan(r.co2_ppm);
    int b = has ? (r.co2_ppm < 800 ? 0 : r.co2_ppm < 1000 ? 1 : r.co2_ppm < 1500 ? 2 : 3) : 0;
    const char *pending = r.co2_sensor ? r.co2_sensor : tr("未接传感器", "No sensor");
    card_set(&co2, r.co2_ppm, has ? CO2_WORDS[english][b] : pending, CO2_COLORS[b]);
    has = !isnan(r.temp_c);
    b = has ? band5(r.temp_c, z.t_lo, z.t_hi, 2) : 0;
    card_set(&temp, r.temp_c, has ? TEMP_WORDS[english][b] : "—", TEMP_COLORS[b]);
    has = !isnan(r.rh);
    b = has ? band5(r.rh, z.rh_lo, z.rh_hi, 10) : 0;
    card_set(&rh, r.rh, has ? RH_WORDS[english][b] : "—", RH_COLORS[b]);
    if (ticks++ % 300 == 0) {
        extremes();
    }
}

static int text_width(const char *s)
{
    lv_point_t size;
    lv_text_get_size(&size, s, &noto_16, 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
    return size.x;
}

static lv_obj_t *system_title(lv_obj_t *card, const char *name, const lv_font_t *font)
{
    lv_label_set_text(label(card, &noto_16, C_MUTED, PAD, NAME_BASE, 0, 0), name);
    int x = PAD + text_width(name) + 8;
    return label(card, font, C_INK, x, NAME_BASE, 228 - PAD - x, LV_TEXT_ALIGN_RIGHT);
}

static void system_create(void)
{
    lv_obj_t *card = card_box(LV_ALIGN_TOP_LEFT, 6, 228, 84);
    net_state = system_title(card, tr("网络", "Wi-Fi"), &noto_16_medium);
    net_addr = label(card, &barlow_28, C_INK, PAD, 54, 0, 0);
    net_sub = label(card, &noto_16, C_MUTED, PAD, 76, 228 - 2 * PAD, LV_TEXT_ALIGN_LEFT);

    card = card_box(LV_ALIGN_BOTTOM_LEFT, 6, 228, 123);
    lv_label_set_text(system_title(card, tr("设备", "Device"), &barlow_16), esp_app_get_description()->version);
    static const char *const KEYS[][4] = {{"已运行", "空闲内存", "历史数据", "对时"}, {"Uptime", "Free memory", "History", "Clock sync"}};
    for (int i = 0; i < 4; i++) {
        lv_label_set_text(label(card, &noto_16, C_MUTED, PAD, 46 + 23 * i, 0, 0), KEYS[english][i]);
        dev_val[i] = label(card, &noto_16, C_INK, PAD, 46 + 23 * i, 228 - 2 * PAD, LV_TEXT_ALIGN_RIGHT);
    }
}

static void system_update(const wifi_status_t *w)
{
    char buf[64];
    if (w->current >= 0) {
        const char *ssid = w->saved[w->current].ssid;
        lv_label_set_text(net_state, ascii_only(ssid) ? ssid : tr("已连接", "Connected"));
        lv_obj_set_style_text_color(net_state, lv_color_hex(C_INK), 0);
        lv_label_set_text(net_addr, w->ip);
        const char *rating = w->rssi > -60 ? tr("良好", "Good") : w->rssi > -70 ? tr("一般", "Fair") : tr("弱", "Weak");
        int n = snprintf(buf, sizeof buf, "%s.local · −%d dBm", CONFIG_ENVMON_DEVICE_NAME, -w->rssi);
        snprintf(buf + n, sizeof buf - n, " · %s", rating);
        if (text_width(buf) > 228 - 2 * PAD) {
            buf[n] = '\0';
        }
        lv_label_set_text(net_sub, buf);
    } else { // 设备状态词着色，和底部提示一致
        lv_label_set_text(net_state, w->ap ? tr("热点", "Hotspot") : tr("未连接", "Offline"));
        lv_obj_set_style_text_color(net_state, lv_color_hex(C_FAIR), 0);
        lv_label_set_text(net_addr, w->ap ? SETUP_IP : "—");
        lv_label_set_text(net_sub, w->ap ? SETUP_SSID : "");
    }

    int64_t up = esp_timer_get_time() / 1000000;
    int d = up / 86400, h = up % 86400 / 3600, m = up % 3600 / 60;
    if (d > 0) {
        snprintf(buf, sizeof buf, english ? "%dd %dh" : "%d 天 %d 小时", d, h);
    } else if (h > 0) {
        snprintf(buf, sizeof buf, english ? "%dh %dm" : "%d 小时 %d 分", h, m);
    } else {
        snprintf(buf, sizeof buf, english ? "%dm" : "%d 分", m);
    }
    lv_label_set_text(dev_val[0], buf);
    snprintf(buf, sizeof buf, "%lu KB", (unsigned long)(esp_get_free_heap_size() / 1024));
    lv_label_set_text(dev_val[1], buf);
    int days = history_days();
    snprintf(buf, sizeof buf, english ? (days == 1 ? "%d day" : "%d days") : "已存 %d 天", days);
    lv_label_set_text(dev_val[2], buf);
    const char *src = devtime_source();
    lv_label_set_text(dev_val[3], src == NULL ? tr("未对时", "Not synced") : strcmp(src, "sntp") == 0 ? "SNTP" : tr("手机校时", "Browser"));
}

static void clear_cards(lv_obj_t *parent)
{
    lv_anim_delete(NULL, on_anim); // 读数卡的动画还指着要删的对象
    lv_obj_clean(parent);
}

static void page_create(void)
{
    clear_cards(page);
    if (page_no == 0) {
        page1_create();
    } else {
        system_create();
    }
}

static void clock_create(lv_obj_t *scr, int top, int bottom)
{
    if (height == 240) {
        // 方屏把时钟和日期分列在页码两侧，给读数卡留足高度。
        setup_hint = NULL;
        clock_group = box(scr, 0, bottom, 240, height - bottom, C_BG, 0);
        clock_time = label(clock_group, &barlow_16, C_INK, 16, 17, 0, 0);
        clock_sec = label(clock_group, &barlow_16, C_MUTED, 60, 17, 0, 0);
        clock_wd = label(clock_group, &noto_16, C_MUTED, 136, 17, 40, LV_TEXT_ALIGN_RIGHT);
        clock_date = label(clock_group, &barlow_16, C_MUTED, 184, 17, 40, LV_TEXT_ALIGN_RIGHT);
        return;
    }
    // 首次配网时方屏还在按默认 280 行绘制，底栏不可见。
    setup_hint = label(scr, &noto_16, C_FAIR, (240 - MESSAGE_W) / 2, top / 2 - 2, MESSAGE_W, LV_TEXT_ALIGN_CENTER);
    lv_obj_set_height(setup_hint, 32);
    lv_obj_add_flag(setup_hint, LV_OBJ_FLAG_HIDDEN);
    clock_group = box(scr, 0, (top - 42) / 2, 240, 42, C_BG, 0);
    clock_time = label(clock_group, &barlow_34, C_INK, 0, 34, 0, 0);
    lv_label_set_text(clock_time, "00:00");
    clock_sec = label(clock_group, &barlow_28, C_INK, 0, 34, 0, 0);
    lv_label_set_text(clock_sec, "00");
    lv_obj_update_layout(clock_group);
    int wt = lv_obj_get_width(clock_time), ws = lv_obj_get_width(clock_sec);
    int x = (240 - (wt + 4 + ws + 8 + 40)) / 2;
    lv_obj_set_x(clock_time, x);
    lv_obj_set_x(clock_sec, x + wt + 4);
    clock_wd = label(clock_group, &noto_16, C_MUTED, x + wt + 4 + ws + 8, 22, 0, 0);
    clock_date = label(clock_group, &barlow_16, C_MUTED, x + wt + 4 + ws + 8, 36, 0, 0);
}

void ui_create(void)
{
    lv_obj_t *scr = lv_screen_active();
    clear_cards(scr);
    lv_obj_remove_style_all(scr);
    lv_obj_remove_flag(scr, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_style_bg_color(scr, lv_color_hex(C_BG), 0);
    lv_obj_set_style_bg_opa(scr, LV_OPA_COVER, 0);

    height = lv_display_get_vertical_resolution(NULL);
    int top = height == 240 ? 4 : height == 280 ? 42 : 54;
    int bottom = top + (height == 320 ? 237 : 213);
    page = box(scr, 0, top, 240, bottom - top, C_BG, 0);
    clock_create(scr, top, bottom);
    int center = (height + bottom) / 2;
    message = label(scr, &noto_16, C_FAIR, (240 - MESSAGE_W) / 2, center + 8, MESSAGE_W, LV_TEXT_ALIGN_CENTER);
    int dot_y = height == 240 ? center - 3 : center;
    for (int i = 0; i < PAGES; i++) {
        dots[i] = box(scr, 120 - 6 * PAGES + 3 + 12 * i, dot_y, 6, 6, C_MUTED, 3);
    }
}

void ui_update(bool use_english)
{
    if (lv_obj_get_child_count(page) == 0 || english != use_english) {
        english = use_english;
        page_create();
    }
    time_t now = time(NULL);
    bool synced = now > 1700000000;
    if (synced) {
        struct tm tm = devtime_local(now);
        char buf[8];
        strftime(buf, sizeof buf, "%H:%M", &tm);
        lv_label_set_text(clock_time, buf);
        strftime(buf, sizeof buf, "%S", &tm);
        lv_label_set_text(clock_sec, buf);
        lv_label_set_text(clock_wd, WEEKDAYS[english][tm.tm_wday]);
        strftime(buf, sizeof buf, "%m-%d", &tm);
        lv_label_set_text(clock_date, buf);
    } else {
        lv_label_set_text(clock_time, "--:--");
        lv_label_set_text(clock_sec, "--");
        lv_label_set_text(clock_wd, "");
        lv_label_set_text(clock_date, "");
    }

    wifi_status_t w;
    wifi_get_status(&w);
    bool setup = setup_hint && w.ap && w.count == 0 && !synced;
    if (setup_hint) {
        lv_obj_set_flag(setup_hint, LV_OBJ_FLAG_HIDDEN, !setup);
    }
    char msg[64] = "";
    if (setup) {
        const char *title = tr("热点 " SETUP_SSID, "AP " SETUP_SSID);
        lv_label_set_text_fmt(setup_hint, "%s\n" SETUP_IP, text_width(title) <= MESSAGE_W ? title : SETUP_SSID);
    } else if (w.ap) {
        const char *compact = SETUP_SSID " " SETUP_IP;
        snprintf(msg, sizeof msg, "%s " SETUP_SSID " · " SETUP_IP, tr("热点", "AP"));
        if (text_width(msg) > MESSAGE_W) { // 地址放不下时只在系统页显示，避免截断 IP
            strcpy(msg, text_width(compact) <= MESSAGE_W ? compact : SETUP_SSID);
        }
    } else if (w.target[0] != '\0') {
        if (ascii_only(w.target)) {
            snprintf(msg, sizeof msg, "%s %s…", tr("连接", "Joining"), w.target);
        } else {
            strcpy(msg, tr("连接中…", "Connecting…"));
        }
    } else if (w.current < 0) {
        strcpy(msg, tr("未连接网络", "Offline")); // 扫描的几秒里 target 是空的，不能看起来像连着
    }
    lv_label_set_text(message, msg);
    lv_obj_set_flag(clock_group, LV_OBJ_FLAG_HIDDEN, setup || (height == 240 && msg[0]));
    for (int i = 0; i < PAGES; i++) {
        lv_obj_set_style_bg_color(dots[i], lv_color_hex(i == page_no ? C_INK : C_MUTED), 0);
        lv_obj_set_flag(dots[i], LV_OBJ_FLAG_HIDDEN, msg[0] != '\0');
    }

    if (page_no == 0) {
        page1_update();
    } else {
        system_update(&w);
    }
}

void ui_next_page(void)
{
    page_no = (page_no + 1) % PAGES;
    page_create();
    ui_update(english);
}
