#include "ble_status_led.h"

#include <stdbool.h>
#include <stdint.h>

#include "driver/gpio.h"
#include "esp_err.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "led_strip.h"

static const char *const TAG = "ble_status_led";
static led_strip_handle_t strip;
static TaskHandle_t indicator_task;

static const struct {
    uint8_t red;
    uint8_t green;
    uint8_t blue;
    unsigned half_period_ms;
} patterns[] = {
    [BLE_LED_OFF] = {0, 0, 0, 0},
    [BLE_LED_ADVERTISING] = {0, 0, 16, 500},
    [BLE_LED_CONNECTED] = {0, 12, 12, 200},
    [BLE_LED_SECURING] = {16, 8, 0, 100},
    [BLE_LED_SECURE] = {0, 16, 0, 0},
    [BLE_LED_ERROR] = {16, 0, 0, 200},
    [BLE_LED_WIFI_RETRY] = {16, 8, 0, 500},
};

// Odświeża RGB w osobnym zadaniu. Nowy stan przerywa oczekiwanie na kolejny błysk.
static void run_indicator(void *unused)
{
    (void)unused;
    ble_status_led_state_t state = BLE_LED_OFF;
    bool lit = true;
    for (;;) {
        esp_err_t result = led_strip_set_pixel(strip, 0, lit ? patterns[state].red : 0,
                                               lit ? patterns[state].green : 0,
                                               lit ? patterns[state].blue : 0);
        if (result == ESP_OK) {
            result = led_strip_refresh(strip);
        }

        TickType_t wait = portMAX_DELAY;
        if (result != ESP_OK) {
            ESP_LOGW(TAG, "LED update failed: %s", esp_err_to_name(result));
        } else if (patterns[state].half_period_ms != 0) {
            wait = pdMS_TO_TICKS(patterns[state].half_period_ms);
        }
        uint32_t next;
        if (xTaskNotifyWait(0, 0, &next, wait) == pdTRUE) {
            state = (ble_status_led_state_t)next;
            lit = true;
        } else {
            lit = !lit;
        }
    }
}

// Przydziela kanał TX RMT dla pojedynczej diody WS2812 na DevKitC-1.
// Awaria sygnalizacji nie zatrzymuje Bluetooth ani kontrolera temperatury.
void ble_status_led_start(void)
{
    const led_strip_config_t config = {
        .strip_gpio_num = GPIO_NUM_8,
        .max_leds = 1,
    };
    const led_strip_rmt_config_t rmt = {.resolution_hz = 10000000};
    const esp_err_t result = led_strip_new_rmt_device(&config, &rmt, &strip);
    if (result != ESP_OK) {
        ESP_LOGW(TAG, "Status LED unavailable: %s", esp_err_to_name(result));
        return;
    }
    if (xTaskCreate(run_indicator, "ble_led", 3072, NULL, 2, &indicator_task) != pdPASS) {
        led_strip_del(strip);
        indicator_task = NULL;
        ESP_LOGW(TAG, "Could not start status LED task");
    }
}

// Zastępuje oczekujący stan, bo dioda ma pokazywać bieżący etap połączenia.
void ble_status_led_set(ble_status_led_state_t state)
{
    if (indicator_task != NULL) {
        xTaskNotify(indicator_task, state, eSetValueWithOverwrite);
    }
}
