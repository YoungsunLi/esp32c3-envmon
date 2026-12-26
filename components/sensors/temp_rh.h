#pragma once

#include "driver/i2c_master.h"
#include "readings.h"

void temp_rh_init(i2c_master_bus_handle_t bus);
void temp_rh_sample(readings_t *r);
esp_err_t temp_rh_heat(void);
