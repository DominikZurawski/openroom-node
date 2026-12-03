#pragma once

#include <stdbool.h>

void app_io_init(void);
void app_io_start_tasks(void);
/* Wywołać z kontekstu callbacku ZCL. */
bool app_io_remote_light(bool on);
