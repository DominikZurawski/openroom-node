#pragma once

#include <stdbool.h>
#include <stdint.h>

enum { ZIGBEE_LIGHT_ENDPOINT = 1, ZIGBEE_TEMPERATURE_ENDPOINT = 2, ZIGBEE_PRESSURE_ENDPOINT = 3 };

enum { ZIGBEE_PRESSURE_MIN_HPA = 260, ZIGBEE_PRESSURE_MAX_HPA = 1260 };

void zigbee_endpoints_register(void);
/* Wywołać z blokadą stosu lub z jego callbacku. */
bool zigbee_endpoints_set_light(bool on);
bool zigbee_endpoints_set_temperature(int16_t value);
bool zigbee_endpoints_set_pressure(int16_t value);
