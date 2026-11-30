#pragma once

#include <stdbool.h>

#include "esp_err.h"

/** @brief Łączy z zatwierdzonym Wi-Fi lub otwiera czasowe okno provisioningu BLE. */
esp_err_t wifi_setup_start(void);

/** @brief Zwraca stan gotowości IP aktualizowany przez zdarzenia Wi-Fi i ESP-NETIF. */
bool wifi_setup_has_ip(void);
