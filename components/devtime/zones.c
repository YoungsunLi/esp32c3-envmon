#include "devtime.h"

#include <stdbool.h>
#include <stdlib.h>
#include <string.h>

#define FIXED(id, offset) {id, offset, DST_NONE}

const devtime_zone_t devtime_zones[] = {
    FIXED("UTC-12:00", -720), FIXED("UTC-11:00", -660), FIXED("UTC-10:00", -600), FIXED("UTC-09:30", -570),
    FIXED("UTC-09:00", -540), FIXED("UTC-08:00", -480), FIXED("UTC-07:00", -420), FIXED("UTC-06:00", -360),
    FIXED("UTC-05:00", -300), FIXED("UTC-04:00", -240), FIXED("UTC-03:30", -210), FIXED("UTC-03:00", -180),
    FIXED("UTC-02:00", -120), FIXED("UTC-01:00", -60), FIXED("UTC", 0),
    FIXED("UTC+01:00", 60), FIXED("UTC+02:00", 120), FIXED("UTC+03:00", 180), FIXED("UTC+03:30", 210),
    FIXED("UTC+04:00", 240), FIXED("UTC+04:30", 270), FIXED("UTC+05:00", 300), FIXED("UTC+05:30", 330),
    FIXED("UTC+05:45", 345), FIXED("UTC+06:00", 360), FIXED("UTC+06:30", 390), FIXED("UTC+07:00", 420),
    FIXED("UTC+08:00", 480), FIXED("UTC+08:45", 525), FIXED("UTC+09:00", 540), FIXED("UTC+09:30", 570),
    FIXED("UTC+10:00", 600), FIXED("UTC+10:30", 630), FIXED("UTC+11:00", 660), FIXED("UTC+12:00", 720),
    FIXED("UTC+12:45", 765), FIXED("UTC+13:00", 780), FIXED("UTC+13:45", 825), FIXED("UTC+14:00", 840),
    {"America/Anchorage", -540, DST_US},
    {"America/Los_Angeles", -480, DST_US},
    {"America/Denver", -420, DST_US},
    {"America/Chicago", -360, DST_US},
    {"America/New_York", -300, DST_US},
    {"America/Toronto", -300, DST_US},
    {"America/Halifax", -240, DST_US},
    {"America/St_Johns", -210, DST_US},
    {"Europe/London", 0, DST_EU},
    {"Europe/Paris", 60, DST_EU},
    {"Europe/Berlin", 60, DST_EU},
    {"Europe/Helsinki", 120, DST_EU},
    FIXED("Asia/Kolkata", 330),
    FIXED("Asia/Kathmandu", 345),
    FIXED("Asia/Shanghai", 480),
    FIXED("Asia/Singapore", 480),
    FIXED("Asia/Tokyo", 540),
    {"Australia/Adelaide", 570, DST_AU},
    {"Australia/Sydney", 600, DST_AU},
    {"Pacific/Auckland", 720, DST_NZ},
    {0},
};

const devtime_zone_t *devtime_find_zone(const char *name)
{
    for (const devtime_zone_t *z = devtime_zones; z->name; z++) {
        if (strcmp(z->name, name) == 0) {
            return z;
        }
    }
    return NULL;
}

// 切换点统一用当地标准时表示，避免秋季回拨时同一个钟点出现两次。
static bool since_sunday(const struct tm *tm, int month, int first_day, int hour)
{
    if (tm->tm_mon + 1 != month) {
        return tm->tm_mon + 1 > month;
    }
    int sunday = tm->tm_mday - tm->tm_wday;
    if (tm->tm_wday == 0 && tm->tm_hour < hour) {
        sunday -= 7;
    }
    return sunday >= first_day;
}

static struct tm at_offset(time_t now, int minutes)
{
    time_t local = now + minutes * 60;
    struct tm tm;
    if (!gmtime_r(&local, &tm)) {
        abort();
    }
    return tm;
}

int devtime_offset_min(const devtime_zone_t *zone, time_t now)
{
    int offset = zone->minutes;
    if (zone->dst == DST_NONE) {
        return offset;
    }
    struct tm tm = at_offset(now, offset);
    bool summer;
    switch (zone->dst) {
    case DST_US:
        summer = since_sunday(&tm, 3, 8, 2) && !since_sunday(&tm, 11, 1, 1);
        break;
    case DST_EU: {
        int hour = 1 + offset / 60; // 欧洲在 UTC 01:00 同步切换，3 月和 10 月的最后一个周日不早于 25 日。
        summer = since_sunday(&tm, 3, 25, hour) && !since_sunday(&tm, 10, 25, hour);
        break;
    }
    case DST_AU:
        summer = since_sunday(&tm, 10, 1, 2) || !since_sunday(&tm, 4, 1, 2);
        break;
    case DST_NZ:
        summer = since_sunday(&tm, 9, 24, 2) || !since_sunday(&tm, 4, 1, 2);
        break;
    default:
        abort();
    }
    return offset + (summer ? 60 : 0);
}

struct tm devtime_local(time_t now)
{
    const devtime_zone_t *zone = devtime_current_zone();
    int offset = devtime_offset_min(zone, now);
    struct tm local = at_offset(now, offset);
    local.tm_isdst = offset != zone->minutes;
    return local;
}
