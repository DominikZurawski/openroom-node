#pragma once

#include <stdint.h>

#include "esp_err.h"

esp_err_t pressure_lab_init(void);
esp_err_t pressure_lab_sample(void);
esp_err_t lps25hb_read_hpa(double *pressure_hpa);
esp_err_t temperature_lab_init(void);
esp_err_t temperature_lab_sample(void);
esp_err_t ds18b20_read_celsius(double *temperature_c, int64_t *conversion_time_ms);
esp_err_t light_lab_init(void);
esp_err_t light_lab_sample(void);
