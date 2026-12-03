#include "board_io.h"

#include "driver/gpio.h"
#include "esp_err.h"

enum { LED_PIN = GPIO_NUM_10, BUTTON_PIN = GPIO_NUM_11 };

/* GPIO10 steruje LED, GPIO11 odczytuje przycisk zwierający do masy. */
void board_io_init(void)
{
    gpio_config_t led = {
        .pin_bit_mask = UINT64_C(1) << LED_PIN,
        .mode = GPIO_MODE_OUTPUT,
    };
    gpio_config_t button = {
        .pin_bit_mask = UINT64_C(1) << BUTTON_PIN,
        .mode = GPIO_MODE_INPUT,
        .pull_up_en = GPIO_PULLUP_ENABLE,
    };
    ESP_ERROR_CHECK(gpio_set_level(LED_PIN, 0));
    ESP_ERROR_CHECK(gpio_config(&led));
    ESP_ERROR_CHECK(gpio_config(&button));
}

/* Przycisk jest aktywny w stanie niskim dzięki podciąganiu do 3,3 V. */
bool board_button_pressed(void)
    {
    return gpio_get_level(BUTTON_PIN) == 0;
}

/* Ustawia fizyczną LED zgodnie z decyzją kontrolera. */
void board_led_set(bool on)
{
    ESP_ERROR_CHECK(gpio_set_level(LED_PIN, on));
}
