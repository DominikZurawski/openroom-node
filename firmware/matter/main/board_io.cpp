#include "board_io.h"

#include <driver/gpio.h>
#include <esp_err.h>

namespace {
constexpr gpio_num_t LED_PIN = GPIO_NUM_10;
constexpr gpio_num_t BUTTON_PIN = GPIO_NUM_11;
}

namespace board_io {

// Przygotowuje niski stan LED i wejście przycisku z podciąganiem.
void init()
{
    ESP_ERROR_CHECK(gpio_set_level(LED_PIN, 0));
    gpio_config_t led{};
    led.pin_bit_mask = UINT64_C(1) << LED_PIN;
    led.mode = GPIO_MODE_OUTPUT;
    ESP_ERROR_CHECK(gpio_config(&led));

    gpio_config_t button{};
    button.pin_bit_mask = UINT64_C(1) << BUTTON_PIN;
    button.mode = GPIO_MODE_INPUT;
    button.pull_up_en = GPIO_PULLUP_ENABLE;
    ESP_ERROR_CHECK(gpio_config(&button));
}

// Zwraca stan aktywnego niskim poziomem przycisku na GPIO11.
bool button_pressed()
{
    return gpio_get_level(BUTTON_PIN) == 0;
}

// Zapisuje wyjście GPIO10 zgodnie z decyzją wspólnego kontrolera.
esp_err_t set_led(bool on)
{
    return gpio_set_level(LED_PIN, on);
}

} // namespace board_io
