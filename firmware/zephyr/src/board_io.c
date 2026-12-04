#include "board_io.h"

#include <errno.h>
#include <zephyr/drivers/gpio.h>

static const struct gpio_dt_spec led =
    GPIO_DT_SPEC_GET(DT_NODELABEL(openroom_led), gpios);
static const struct gpio_dt_spec button =
    GPIO_DT_SPEC_GET(DT_NODELABEL(openroom_button), gpios);

/* Konfiguruje połączenia z overlayu i uruchamia wyjście w stanie OFF. */
int board_io_init(void)
{
    if (!gpio_is_ready_dt(&led) || !gpio_is_ready_dt(&button)) {
        return -ENODEV;
    }

    int result = gpio_pin_configure_dt(&led, GPIO_OUTPUT_INACTIVE);
    if (result != 0) {
        return result;
    }
    return gpio_pin_configure_dt(&button, GPIO_INPUT);
}

/* Zwraca logiczne 1 po naciśnięciu. Flaga GPIO_ACTIVE_LOW obsługuje inwersję. */
int board_button_read(void)
{
    return gpio_pin_get_dt(&button);
}

/* Ustawia logiczny stan wyjścia, stosując polaryzację z Devicetree. */
int board_led_set(bool on)
{
    return gpio_pin_set_dt(&led, on);
}

static struct gpio_callback button_callback;
static void (*button_on_edge)(void);

/* Przekazuje zdarzenie wyłącznie do funkcji przystosowanej do kontekstu ISR. */
static void button_gpio_isr(const struct device *port, struct gpio_callback *callback,
                            gpio_port_pins_t pins)
{
    ARG_UNUSED(port);
    ARG_UNUSED(callback);
    ARG_UNUSED(pins);
    button_on_edge();
}

/* Rejestruje callback przed odblokowaniem obu zboczy wejścia. */
int board_button_enable_edges(void (*on_edge)(void))
{
    button_on_edge = on_edge;
    gpio_init_callback(&button_callback, button_gpio_isr, BIT(button.pin));
    int result = gpio_add_callback(button.port, &button_callback);
    if (result != 0) {
        return result;
    }

    result = gpio_pin_interrupt_configure_dt(&button, GPIO_INT_EDGE_BOTH);
    if (result != 0) {
        gpio_remove_callback(button.port, &button_callback);
    }
    return result;
}
