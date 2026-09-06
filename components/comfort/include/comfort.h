// 舒适区：GB/T 18883-2022 的季节区间，季节设置存 NVS，网页和屏幕共用。
#pragma once

#include "esp_err.h"

typedef enum { SEASON_AUTO, SEASON_SUMMER, SEASON_WINTER } season_t;

typedef struct {
    int t_lo, t_hi;   // °C
    int rh_lo, rh_hi; // %RH
} comfort_zone_t;

season_t comfort_season(void);
esp_err_t comfort_set_season(season_t season);
// 当前生效的区间：自动时 5–10 月按夏季，设备时间没对上时是 1970 年 1 月，按冬季
comfort_zone_t comfort_zone(void);
