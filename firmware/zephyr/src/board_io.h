#pragma once

#include <stdbool.h>

int board_io_init(void);
int board_button_read(void);
int board_led_set(bool on);

int board_button_enable_edges(void (*on_edge)(void));
