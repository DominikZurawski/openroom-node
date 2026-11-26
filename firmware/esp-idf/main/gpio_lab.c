#include "gpio_lab.h"

#include <stdbool.h>
#include <stdint.h>

#include "driver/gpio.h"
#include "esp_check.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

static const char *const TAG = "gpio_lab";
static const gpio_num_t LED_PIN = GPIO_NUM_10;
static const gpio_num_t BUTTON_PIN = GPIO_NUM_11;
static const int64_t DEBOUNCE_US = 30000;

esp_err_t gpio_lab_run(void)
{
    const gpio_config_t led = {
        .pin_bit_mask = 1ULL << LED_PIN,
        .mode = GPIO_MODE_OUTPUT,
    };
    const gpio_config_t button = {
        .pin_bit_mask = 1ULL << BUTTON_PIN,
        .mode = GPIO_MODE_INPUT,
        .pull_up_en = GPIO_PULLUP_ENABLE,
    };

    ESP_RETURN_ON_ERROR(gpio_config(&led), TAG, "configure LED");
    ESP_RETURN_ON_ERROR(gpio_set_level(LED_PIN, 0), TAG, "turn LED off");
    ESP_RETURN_ON_ERROR(gpio_config(&button), TAG, "configure button");

    bool led_on = false;
    bool stable_pressed = gpio_get_level(BUTTON_PIN) == 0;
    bool candidate_pressed = stable_pressed;
    int64_t candidate_since = esp_timer_get_time();

    for (;;) {
        vTaskDelay(1);
        const bool pressed = gpio_get_level(BUTTON_PIN) == 0;
        const int64_t now = esp_timer_get_time();

        if (pressed != candidate_pressed) {
            candidate_pressed = pressed;
            candidate_since = now;
            ESP_LOGI(TAG, "Raw input: %s", pressed ? "pressed" : "released");
        }

        if (stable_pressed == candidate_pressed || now - candidate_since < DEBOUNCE_US) {
            continue;
        }

        stable_pressed = candidate_pressed;
        if (stable_pressed) {
            led_on = !led_on;
            ESP_RETURN_ON_ERROR(gpio_set_level(LED_PIN, led_on), TAG, "update LED");
        }
        ESP_LOGI(TAG, "Stable input: %s, LED: %s",
                 stable_pressed ? "pressed" : "released", led_on ? "on" : "off");
    }
}
