#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "controller.h"

void local_controller_start(void);

// Sprawdza poziom przycisku do fizycznego potwierdzenia operacji serwisowej.
bool local_controller_button_pressed(void);

typedef struct {
    double temperature_c;
    double lower_c;
    double upper_c;
    bool sample_valid;
    bool manual;
    bool led_on;
    uint32_t result_session;
    uint8_t result_request_id;
    uint8_t result_kind;
    uint8_t result_code;
} local_controller_snapshot_t;

// Kopiuje stan kontrolera i sprawdza ważność ostatniej próbki.
local_controller_snapshot_t local_controller_read_snapshot(void);

// Przekazuje przyjęty zapis progów do zadania kontrolera bez czekania.
bool local_controller_request_thresholds(double lower_c, double upper_c,
                                         uint32_t session, uint8_t request_id);

/** @brief Przekazuje zweryfikowaną komendę z BLE lub MQTT do kolejki kontrolera. */
bool local_controller_request_command(controller_command_t command,
                                      uint32_t session, uint8_t request_id);
