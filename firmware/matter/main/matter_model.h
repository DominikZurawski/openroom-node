#pragma once

#include <esp_err.h>

#include "controller.h"

namespace matter_model {
void create_endpoints(controller_t &controller);
void log_endpoints();

// Po starcie Matter wywołujący musi trzymać blokadę stosu CHIP.
esp_err_t publish_led();
void publish_temperature();
void publish_pressure(double hpa, esp_err_t read_result);
}
