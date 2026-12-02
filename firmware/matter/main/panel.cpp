#include "panel.h"

#include <atomic>

#include <driver/gpio.h>
#include <esp_check.h>
#include <esp_matter.h>
#include <esp_timer.h>
#include <led_strip.h>

namespace {

constexpr char TAG[] = "openroom_panel";
constexpr gpio_num_t BOOT_PIN = GPIO_NUM_9;
constexpr gpio_num_t RGB_PIN = GPIO_NUM_8;
constexpr uint64_t DEBOUNCE_US = 40000;
constexpr uint64_t RESET_HOLD_US = 10000000;
constexpr uint64_t BLINK_HALF_PERIOD_US = 250000;

enum class Indicator { Unknown, Off, Identify, ResetReady };

led_strip_handle_t rgb;
Indicator shown = Indicator::Unknown;
std::atomic<bool> identifying{false};
bool raw_pressed;
bool stable_pressed;
uint64_t raw_changed_at;
uint64_t pressed_at;

// RMT nadaje ramkę do wbudowanej WS2812 tylko przy zmianie koloru.
void show(Indicator indicator)
{
    if (indicator == shown) {
        return;
    }

    const uint32_t red = indicator == Indicator::ResetReady ? 32 : 0;
    const uint32_t green = indicator == Indicator::ResetReady ? 12 : 0;
    const uint32_t blue = indicator == Indicator::Identify ? 24 : 0;
    esp_err_t result = led_strip_set_pixel(rgb, 0, red, green, blue);
    if (result == ESP_OK) {
        result = led_strip_refresh(rgb);
    }
    if (result == ESP_OK) {
        shown = indicator;
    } else {
        ESP_ERROR_CHECK_WITHOUT_ABORT(result);
    }
}

} // namespace

// Konfiguruje BOOT dopiero w aplikacji i rezerwuje jeden kanał TX RMT dla WS2812.
esp_err_t panel::init()
{
    gpio_config_t button{};
    button.pin_bit_mask = UINT64_C(1) << BOOT_PIN;
    button.mode = GPIO_MODE_INPUT;
    button.pull_up_en = GPIO_PULLUP_ENABLE;
    ESP_RETURN_ON_ERROR(gpio_config(&button), TAG, "configure BOOT");
    raw_pressed = stable_pressed = gpio_get_level(BOOT_PIN) == 0;
    raw_changed_at = esp_timer_get_time();

    led_strip_config_t strip_config{};
    strip_config.strip_gpio_num = RGB_PIN;
    strip_config.max_leds = 1;
    strip_config.led_model = LED_MODEL_WS2812;
    strip_config.color_component_format = LED_STRIP_COLOR_COMPONENT_FMT_GRB;
    led_strip_rmt_config_t rmt_config{};
    rmt_config.resolution_hz = 10000000;

    led_strip_handle_t strip = nullptr;
    ESP_RETURN_ON_ERROR(led_strip_new_rmt_device(&strip_config, &rmt_config, &strip), TAG, "allocate RGB RMT");
    const esp_err_t result = led_strip_clear(strip);
    if (result != ESP_OK) {
        led_strip_del(strip);
        return result;
    }
    rgb = strip;
    // Po starcie stosu pętla panelu prześle stan jeszcze raz. Pierwsze czyszczenie
    // jest przed startem Matter i nie powinno być podstawą pominięcia tej ramki.
    shown = Indicator::Unknown;
    return ESP_OK;
}

// Przekazuje decyzję stosu Matter do pętli panelu bez operacji GPIO lub RMT w callbacku.
void panel::set_identifying(bool active)
{
    identifying.store(active);
}

// Po 10 s pokazuje bursztynowy sygnał. Stabilne puszczenie po sygnale potwierdza reset.
void panel::poll(uint64_t now_us)
{
    if (!rgb) {
        return;
    }

    const bool pressed = gpio_get_level(BOOT_PIN) == 0;
    if (pressed != raw_pressed) {
        raw_pressed = pressed;
        raw_changed_at = now_us;
    }
    if (raw_pressed != stable_pressed && now_us - raw_changed_at >= DEBOUNCE_US) {
        stable_pressed = raw_pressed;
        if (stable_pressed) {
            pressed_at = raw_changed_at;
        } else {
            const bool confirmed = pressed_at != 0 && shown == Indicator::ResetReady;
            pressed_at = 0;
            if (confirmed) {
                show(Indicator::Off);
                ESP_LOGI(TAG, "Factory reset confirmed by BOOT");
                ESP_ERROR_CHECK_WITHOUT_ABORT(esp_matter::factory_reset());
                return;
            }
        }
    }

    // Podczas filtrowania puszczenia utrzymujemy sygnał potwierdzenia aż do stabilnej zmiany.
    if (stable_pressed && pressed_at != 0 &&
        (shown == Indicator::ResetReady || (raw_pressed && now_us - pressed_at >= RESET_HOLD_US))) {
        show(Indicator::ResetReady);
        return;
    }

    const bool blink_on = (now_us / BLINK_HALF_PERIOD_US) % 2 == 0;
    show(identifying.load() && blink_on ? Indicator::Identify : Indicator::Off);
}
