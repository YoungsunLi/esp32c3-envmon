#include "history.h"

#include <assert.h>
#include <dirent.h>
#include <stdbool.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "devtime.h"
#include "esp_littlefs.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "readings.h"

static const char *TAG = "history";

#define ROOT "/storage"
#define NONE_U16 0xFFFF
#define NONE_I16 INT16_MIN

// 磁盘上的样本，10 字节，文件名是 minute / 1440
typedef struct __attribute__((packed)) {
    uint32_t minute; // 自 1970 年起的分钟数
    uint16_t co2;    // ppm，NONE_U16 表示缺失
    int16_t temp;    // 0.01 °C，NONE_I16 表示缺失
    uint16_t rh;     // 0.01 %RH，NONE_U16 表示缺失
} sample_t;

static void day_path(char *buf, size_t size, uint32_t day)
{
    snprintf(buf, size, ROOT "/%lu", (unsigned long)day);
}

// 只认全数字的文件名，分区里可能留有别的固件的文件
static bool is_day_name(const char *name)
{
    for (; *name; name++) {
        if (*name < '0' || *name > '9') {
            return false;
        }
    }
    return true;
}

// 样本文件数和最旧的一天；打不开目录时返回 -1
static int scan(uint32_t *oldest)
{
    DIR *dir = opendir(ROOT);
    if (dir == NULL) {
        ESP_LOGE(TAG, "opendir " ROOT " failed");
        return -1;
    }
    int count = 0;
    *oldest = UINT32_MAX;
    for (struct dirent *e; (e = readdir(dir)) != NULL;) {
        if (!is_day_name(e->d_name)) {
            continue;
        }
        uint32_t day = strtoul(e->d_name, NULL, 10);
        count++;
        if (day < *oldest) {
            *oldest = day;
        }
    }
    closedir(dir);
    return count;
}

static void prune(void)
{
    uint32_t oldest;
    while (scan(&oldest) > HISTORY_DAYS) {
        char path[32];
        day_path(path, sizeof path, oldest);
        if (unlink(path) != 0) {
            ESP_LOGE(TAG, "unlink %s failed", path);
            return;
        }
    }
}

static void append(const sample_t *s)
{
    char path[32];
    day_path(path, sizeof path, s->minute / 1440);
    FILE *f = fopen(path, "ab");
    if (f == NULL) {
        ESP_LOGE(TAG, "open %s failed", path);
        return;
    }
    if (fwrite(s, sizeof *s, 1, f) != 1) {
        ESP_LOGE(TAG, "write %s failed", path);
    }
    fclose(f);
}

// 每秒累加读数，分钟变化时写入这一分钟的平均值
static void task(void *arg)
{
    struct {
        double co2, temp, rh;
        int nco2, ntemp, nrh;
    } acc = {0};
    uint32_t minute = 0;
    while (true) {
        vTaskDelay(pdMS_TO_TICKS(1000));
        if (devtime_source() == NULL) {
            continue;
        }
        uint32_t now = time(NULL) / 60;
        if (minute == 0 || now == minute) {
            readings_t r = readings_get();
            if (!isnan(r.co2_ppm)) { acc.co2 += r.co2_ppm; acc.nco2++; }
            if (!isnan(r.temp_c)) { acc.temp += r.temp_c; acc.ntemp++; }
            if (!isnan(r.rh)) { acc.rh += r.rh; acc.nrh++; }
            minute = now;
            continue;
        }
        sample_t s = {
            .minute = minute,
            .co2 = acc.nco2 ? lround(acc.co2 / acc.nco2) : NONE_U16,
            .temp = acc.ntemp ? lround(acc.temp / acc.ntemp * 100) : NONE_I16,
            .rh = acc.nrh ? lround(acc.rh / acc.nrh * 100) : NONE_U16,
        };
        append(&s);
        if (now / 1440 != minute / 1440) {
            prune();
        }
        memset(&acc, 0, sizeof acc);
        minute = now;
    }
}

void history_start(void)
{
    esp_vfs_littlefs_conf_t conf = {
        .base_path = ROOT,
        .partition_label = "storage",
        .format_if_mount_failed = true,
    };
    ESP_ERROR_CHECK(esp_vfs_littlefs_register(&conf));
    BaseType_t ok = xTaskCreate(task, "history", 4096, NULL, 3, NULL);
    assert(ok == pdPASS);
}

time_t history_query(uint32_t minutes, history_point_t *out, size_t n)
{
    struct {
        float co2, temp, rh;
        uint16_t nco2, ntemp, nrh;
    } *acc = calloc(n, sizeof *acc);
    assert(acc != NULL);
    uint32_t now = time(NULL) / 60, start = now - minutes + 1; // 含当前这一分钟
    for (uint32_t day = start / 1440; day <= now / 1440; day++) {
        char path[32];
        day_path(path, sizeof path, day);
        FILE *f = fopen(path, "rb");
        if (f == NULL) {
            continue; // 那天没有数据
        }
        sample_t buf[32];
        for (size_t cnt; (cnt = fread(buf, sizeof buf[0], 32, f)) > 0;) {
            for (size_t i = 0; i < cnt; i++) {
                const sample_t *s = &buf[i];
                if (s->minute < start || s->minute > now) {
                    continue;
                }
                size_t b = (uint64_t)(s->minute - start) * n / minutes;
                if (s->co2 != NONE_U16) { acc[b].co2 += s->co2; acc[b].nco2++; }
                if (s->temp != NONE_I16) { acc[b].temp += s->temp / 100.0f; acc[b].ntemp++; }
                if (s->rh != NONE_U16) { acc[b].rh += s->rh / 100.0f; acc[b].nrh++; }
            }
        }
        fclose(f);
    }
    for (size_t i = 0; i < n; i++) {
        out[i].co2_ppm = acc[i].nco2 ? acc[i].co2 / acc[i].nco2 : NAN;
        out[i].temp_c = acc[i].ntemp ? acc[i].temp / acc[i].ntemp : NAN;
        out[i].rh = acc[i].nrh ? acc[i].rh / acc[i].nrh : NAN;
    }
    free(acc);
    return (time_t)start * 60;
}

int history_days(void)
{
    uint32_t oldest;
    int count = scan(&oldest);
    return count < 0 ? 0 : count;
}
