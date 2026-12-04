#pragma once

#include <esp_err.h>

namespace board_io {
void init();
bool button_pressed();
esp_err_t set_led(bool on);
}
