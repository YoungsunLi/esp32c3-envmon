// 读数历史：每分钟一个平均样本存进 storage 分区（littlefs），按天分文件，超过 HISTORY_DAYS 删最旧的。
#pragma once

#include <stddef.h>
#include <stdint.h>
#include <time.h>

#define HISTORY_DAYS 50

typedef struct {
    float co2_ppm; // 桶内没有样本时为 NAN，下同
    float temp_c;
    float rh;
} history_point_t;

// 挂载分区并启动采样任务；对上时间之前不记录
void history_start(void);
// 把最近 minutes 分钟均分成 n 个桶取平均，返回第一个桶的起始时间
time_t history_query(uint32_t minutes, history_point_t *out, size_t n);
// 已有样本文件的天数
int history_days(void);
