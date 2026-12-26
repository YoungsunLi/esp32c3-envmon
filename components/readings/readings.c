#include "readings.h"

#include <math.h>

#include "freertos/FreeRTOS.h"

static readings_t latest = {.temp_c = NAN, .rh = NAN, .co2_ppm = NAN};
static portMUX_TYPE lock = portMUX_INITIALIZER_UNLOCKED;

void readings_set(const readings_t *r)
{
    taskENTER_CRITICAL(&lock);
    latest = *r;
    taskEXIT_CRITICAL(&lock);
}

readings_t readings_get(void)
{
    taskENTER_CRITICAL(&lock);
    readings_t r = latest;
    taskEXIT_CRITICAL(&lock);
    return r;
}
