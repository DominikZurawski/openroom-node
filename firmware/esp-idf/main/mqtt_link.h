#pragma once

#include "protocomm.h"

#define MQTT_CONFIG_KEY "mqtt_config_v1"

/** @brief Odbiera fragmenty konfiguracji MQTT przez uwierzytelniony endpoint. */
esp_err_t mqtt_config_receive(uint32_t session_id, const uint8_t *input, ssize_t length,
                              uint8_t **output, ssize_t *output_length, void *context);
/** @brief Zatwierdza pełną konfigurację MQTT po udanym połączeniu z Wi-Fi. */
esp_err_t mqtt_config_commit(void);
/** @brief Odrzuca niezatwierdzoną konfigurację po zakończeniu okna BLE. */
void mqtt_config_discard(void);
/** @brief Uruchamia klienta MQTT w osobnym zadaniu po uzyskaniu IP i czasu. */
esp_err_t mqtt_link_start(void);
