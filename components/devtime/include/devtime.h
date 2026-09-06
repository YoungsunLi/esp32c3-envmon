// 设备时间：SNTP 对时，时区固定东八区；没有外网时由网页推送浏览器时间兜底。
#pragma once

#include <time.h>

// 启动 SNTP，需要网络栈已初始化；连上网之前会一直重试
void devtime_start(void);
// 时间来源："sntp"、"browser"，还没对过时返回 NULL
const char *devtime_source(void);
// 网页兜底校时
void devtime_set(time_t now);
