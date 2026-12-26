#pragma once

#include "driver/i2c_master.h"

void scd4x_init(i2c_master_bus_handle_t bus);
esp_err_t scd4x_start(const char **model);
esp_err_t scd4x_read(float *co2_ppm, float *temp_c, float *rh);
