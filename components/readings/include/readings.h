// 最新一组读数：传感器任务写，BLE、屏幕、web 等输出各自来取，输出方不依赖具体传感器。
#pragma once

typedef struct {
    float temp_c;   // 没有有效值时为 NAN，下同
    float rh;
    float co2_ppm;
    const char *temp_rh_sensor; // 静态名称，未识别时为 NULL，下同
    const char *co2_sensor;
} readings_t;

void readings_set(const readings_t *r);
readings_t readings_get(void);
