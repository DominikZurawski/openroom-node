#include "app_tasks.h"

#include <esp_err.h>
#include <esp_matter.h>
#include <esp_timer.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>

#include "board_io.h"
#include "matter_model.h"
#include "panel.h"

extern "C" {
#include "sensor_labs.h"
}

namespace {

constexpr uint64_t BUTTON_DEBOUNCE_US = 40000;
constexpr uint64_t BUTTON_LONG_PRESS_US = 1000000;

// Czyta oba czujniki poza blokadą Matter. Jedynie ważność temperatury wpływa na wyjście LED.
void sample_task(void *context)
{
    auto &controller = *static_cast<controller_t *>(context);
    const esp_err_t init = temperature_lab_init();
    ESP_ERROR_CHECK_WITHOUT_ABORT(init);
    const esp_err_t pressure_init = pressure_lab_init();
    ESP_ERROR_CHECK_WITHOUT_ABORT(pressure_init);
    TickType_t cycle = xTaskGetTickCount();
    for (;;) {
        double celsius;
        int64_t conversion_ms;
        const esp_err_t result = init == ESP_OK ? ds18b20_read_celsius(&celsius, &conversion_ms) : init;
        const uint64_t measured_at = esp_timer_get_time();
        double hpa = 0;
        const esp_err_t pressure_result = pressure_init == ESP_OK ? lps25hb_read_hpa(&hpa) : pressure_init;
        {
            esp_matter::lock::ScopedChipStackLock guard(portMAX_DELAY);
            if (result == ESP_OK) {
                controller_sample(&controller, celsius, measured_at, esp_timer_get_time());
            } else {
                controller_fault(&controller);
            }
            ESP_ERROR_CHECK_WITHOUT_ABORT(matter_model::publish_led());
            matter_model::publish_temperature();
            matter_model::publish_pressure(hpa, pressure_result);
        }
        vTaskDelayUntil(&cycle, pdMS_TO_TICKS(2000));
    }
}

} // namespace

namespace app_tasks {

// Tworzy próbnik. Przekazany stan musi istnieć do końca działania aplikacji.
void start_sampling(controller_t &controller)
{
    ESP_ERROR_CHECK(xTaskCreate(sample_task, "openroom_sample", 4096, &controller, 3, nullptr) == pdPASS
                        ? ESP_OK : ESP_ERR_NO_MEM);
}

// Obsługuje przycisk kontrolera, ważność próbki i panel BOOT/RGB w jednej pętli.
void run(controller_t &controller)
{
    bool stable_pressed = board_io::button_pressed();
    bool last_pressed = stable_pressed;
    bool observed_press = false;
    uint64_t changed_at = esp_timer_get_time();
    uint64_t pressed_at = 0;
    for (;;) {
        const uint64_t now = esp_timer_get_time();
        const bool pressed = board_io::button_pressed();
        if (pressed != last_pressed) {
            last_pressed = pressed;
            changed_at = now;
        }
        const bool edge = pressed != stable_pressed && now - changed_at >= BUTTON_DEBOUNCE_US;
        const bool released = edge && !pressed && observed_press;
        if (edge) {
            stable_pressed = pressed;
            if (pressed) {
                pressed_at = changed_at;
            }
            observed_press = pressed;
        }

        {
            esp_matter::lock::ScopedChipStackLock guard(portMAX_DELAY);
            const bool was_valid = controller.sample_valid;
            const uint64_t event_time = esp_timer_get_time();
            controller_tick(&controller, event_time);
            if (released) {
                const auto button_command = changed_at - pressed_at >= BUTTON_LONG_PRESS_US
                    ? CONTROLLER_USE_AUTO : CONTROLLER_MANUAL_TOGGLE;
                controller_command(&controller, button_command, event_time);
            }
            if (released || was_valid != controller.sample_valid) {
                ESP_ERROR_CHECK_WITHOUT_ABORT(matter_model::publish_led());
            }
            if (was_valid != controller.sample_valid) {
                matter_model::publish_temperature();
            }
        }
        panel::poll(esp_timer_get_time());
        vTaskDelay(pdMS_TO_TICKS(20));
    }
}

} // namespace app_tasks
