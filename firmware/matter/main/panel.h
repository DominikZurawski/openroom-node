#pragma once

#include <cstdint>

#include <esp_err.h>

namespace panel {
esp_err_t init();
void set_identifying(bool active);
void poll(uint64_t now_us);
}
