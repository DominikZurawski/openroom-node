#pragma once

typedef enum {
    BLE_LED_OFF,
    BLE_LED_ADVERTISING,
    BLE_LED_CONNECTED,
    BLE_LED_SECURING,
    BLE_LED_SECURE,
    BLE_LED_ERROR,
    BLE_LED_WIFI_RETRY,
} ble_status_led_state_t;

// Przygotowuje pokładową RGB i uruchamia zadanie sygnalizacji.
void ble_status_led_start(void);

// Przekazuje najnowszy stan radia bez czekania na zmianę światła.
void ble_status_led_set(ble_status_led_state_t state);
