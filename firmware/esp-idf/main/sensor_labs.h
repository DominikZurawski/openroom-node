#pragma once

#include "esp_err.h"

esp_err_t pressure_lab_init(void);
esp_err_t pressure_lab_sample(void);
esp_err_t temperature_lab_init(void);
esp_err_t temperature_lab_sample(void);
esp_err_t light_lab_init(void);
esp_err_t light_lab_sample(void);
