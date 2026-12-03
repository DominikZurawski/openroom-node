#pragma once

#include <stdbool.h>

void board_io_init(void);
bool board_button_pressed(void);
void board_led_set(bool on);
