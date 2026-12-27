#pragma once

#include <time.h>

#include "esp_err.h"

typedef struct {
    const char *name;
    int minutes;
    enum { DST_NONE, DST_US, DST_EU, DST_AU, DST_NZ } dst;
} devtime_zone_t;

extern const devtime_zone_t devtime_zones[];

// 启动 SNTP，需要网络栈已初始化；连上网之前会一直重试
void devtime_start(void);
// 时间来源："sntp"、"browser"，还没对过时返回 NULL
const char *devtime_source(void);
void devtime_set(time_t now);

const devtime_zone_t *devtime_find_zone(const char *name);
const devtime_zone_t *devtime_current_zone(void);
int devtime_offset_min(const devtime_zone_t *zone, time_t now);
esp_err_t devtime_set_timezone(const devtime_zone_t *zone);
struct tm devtime_local(time_t now);
