#include "comfort.h"

#include <time.h>

#include "nvs.h"

static const comfort_zone_t SUMMER = {22, 28, 40, 80}, WINTER = {16, 24, 30, 60};
static season_t season = SEASON_AUTO;
static bool loaded; // 屏幕每秒问一次，NVS 只在第一次读

season_t comfort_season(void)
{
    if (!loaded) {
        nvs_handle_t nvs;
        uint8_t v = SEASON_AUTO;
        if (nvs_open("envmon", NVS_READONLY, &nvs) == ESP_OK) { // 没存过时命名空间不存在，按自动
            nvs_get_u8(nvs, "season", &v);
            nvs_close(nvs);
        }
        season = v <= SEASON_WINTER ? v : SEASON_AUTO; // flash 里的值不可信，越界按自动
        loaded = true;
    }
    return season;
}

esp_err_t comfort_set_season(season_t s)
{
    nvs_handle_t nvs;
    esp_err_t err = nvs_open("envmon", NVS_READWRITE, &nvs);
    if (err != ESP_OK) {
        return err;
    }
    err = nvs_set_u8(nvs, "season", s);
    if (err == ESP_OK) {
        err = nvs_commit(nvs);
    }
    nvs_close(nvs);
    if (err == ESP_OK) {
        season = s;
        loaded = true;
    }
    return err;
}

comfort_zone_t comfort_zone(void)
{
    season_t s = comfort_season();
    if (s == SEASON_AUTO) {
        time_t now = time(NULL);
        struct tm tm;
        int month = localtime_r(&now, &tm)->tm_mon + 1;
        s = month >= 5 && month <= 10 ? SEASON_SUMMER : SEASON_WINTER;
    }
    return s == SEASON_SUMMER ? SUMMER : WINTER;
}
