#include "app_io.h"

#include <math.h>

#include "controller.h"
#include "board_io.h"
#include "esp_err.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "esp_zigbee.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "sensor_labs.h"
#include "zigbee_endpoints.h"

enum {
    BUTTON_POLL_MS = 20,
    BUTTON_STABLE_READS = 3,
    SENSOR_PERIOD_MS = 2000,
};

static const char *TAG = "openroom_io";
/* Zadania chronią kontroler blokadą stosu. Callback ZCL działa w kontekście stosu. */
static controller_t controller;
static bool published_led;
static bool sync_led;
static int16_t published_temperature = INT16_MIN;
static int16_t published_pressure = INT16_MIN;

/* Uzgadnia stan wyjścia i ZCL po decyzji kontrolera, również po utracie sondy. */
static void publish_output(void)
{
    uint8_t level = controller.output_on;
    if (!sync_led && published_led == level) {
        return;
    }
    board_led_set(level);
    if (zigbee_endpoints_set_light(level)) {
        published_led = level;
        sync_led = false;
    }
}

/* Zapisuje setne stopnia Celsjusza lub standardową wartość „brak pomiaru”. */
static void publish_temperature(void)
{
    int16_t value = controller.sample_valid
        ? (int16_t)lround(controller.temperature_c * 100.0)
        : INT16_MIN;
    if (value != published_temperature &&
        zigbee_endpoints_set_temperature(value)) {
        published_temperature = value;
    }
}

/* Publikuje ciśnienie niezależnie od kontrolera temperatury i stanu LED. */
static void publish_pressure(double hpa, esp_err_t result)
{
    if (result == ESP_ERR_NOT_FINISHED) {
        return;
    }
    bool valid = result == ESP_OK && hpa >= ZIGBEE_PRESSURE_MIN_HPA &&
                 hpa <= ZIGBEE_PRESSURE_MAX_HPA;
    int16_t value = valid ? (int16_t)lround(hpa) : INT16_MIN;
    if (value != published_pressure && zigbee_endpoints_set_pressure(value)) {
        published_pressure = value;
    }
}

/* W kontekście callbacku stosu podejmuje decyzję i od razu ustawia GPIO.
 * Zadanie przycisku synchronizuje atrybut po zakończeniu bieżącej operacji ZCL. */
bool app_io_remote_light(bool on)
{
    bool accepted = controller_command(&controller,
        on ? CONTROLLER_MANUAL_ON : CONTROLLER_MANUAL_OFF, esp_timer_get_time());
    board_led_set(controller.output_on);
    sync_led = true;
    ESP_LOGI(TAG, "Zigbee command: requested=%s accepted=%d LED=%d",
             on ? "ON" : "OFF", accepted, controller.output_on);
    return accepted;
}

/* Czyta DS18B20 i LPS25HB poza blokadą stosu, a wyniki publikuje w jednym cyklu. */
static void sensor_task(void *arg)
{
    (void)arg;
    esp_err_t init = temperature_lab_init();
    esp_err_t pressure_init = pressure_lab_init();
    TickType_t cycle = xTaskGetTickCount();

    for (;;) {
        double celsius;
        int64_t conversion_ms;
        esp_err_t result = init == ESP_OK ? ds18b20_read_celsius(&celsius, &conversion_ms) : init;
        uint64_t measured_at = esp_timer_get_time();
        double hpa = 0;
        esp_err_t pressure_result = pressure_init == ESP_OK
            ? lps25hb_read_hpa(&hpa) : pressure_init;

        if (esp_zigbee_lock_acquire(portMAX_DELAY)) {
            if (result == ESP_OK) {
                controller_sample(&controller, celsius, measured_at, esp_timer_get_time());
            } else {
                controller_fault(&controller);
            }
            publish_output();
            publish_temperature();
            publish_pressure(hpa, pressure_result);
            esp_zigbee_lock_release();
        }

        if (result == ESP_OK) {
            ESP_LOGI(TAG, "DS18B20: %.2f C (conversion %lld ms)", celsius, (long long)conversion_ms);
        } else {
            ESP_LOGW(TAG, "DS18B20 read failed: %s", esp_err_to_name(result));
        }
        if (pressure_result == ESP_OK) {
            ESP_LOGI(TAG, "LPS25HB: %.2f hPa", hpa);
        } else if (pressure_result != ESP_ERR_NOT_FINISHED) {
            ESP_LOGW(TAG, "LPS25HB read failed: %s", esp_err_to_name(pressure_result));
        }
        vTaskDelayUntil(&cycle, pdMS_TO_TICKS(SENSOR_PERIOD_MS));
    }
}

/* Odfiltrowuje drgania styku i przełącza LED raz na naciśnięcie.
 * W tym samym cyklu sprawdza ważność ostatniej próbki. */
static void button_task(void *arg)
{
    (void)arg;
    bool stable = board_button_pressed();
    unsigned different_reads = 0;
    for (;;) {
        bool pressed = board_button_pressed();
        bool toggle = false;
        if (pressed == stable) {
            different_reads = 0;
        } else if (++different_reads >= BUTTON_STABLE_READS) {
            stable = pressed;
            different_reads = 0;
            toggle = pressed;
        }
        if (esp_zigbee_lock_acquire(portMAX_DELAY)) {
            uint64_t now = esp_timer_get_time();
            controller_tick(&controller, now);
            if (toggle) {
                bool accepted = controller_command(&controller, CONTROLLER_MANUAL_TOGGLE, now);
                ESP_LOGI(TAG, "Button: accepted=%d LED=%d", accepted, controller.output_on);
            }
            publish_output();
            publish_temperature();
            esp_zigbee_lock_release();
        }
        vTaskDelay(pdMS_TO_TICKS(BUTTON_POLL_MS));
    }
}

/* Przygotowuje GPIO i stan kontrolera przed uruchomieniem zadań. */
void app_io_init(void)
{
    board_io_init();
    controller_init(&controller);
}

/* Rozdziela odczyt sondy od odpytywania przycisku, aby konwersja nie opóźniała reakcji GPIO. */
void app_io_start_tasks(void)
{
    ESP_ERROR_CHECK(xTaskCreate(sensor_task, "sensors", 4096, NULL, 4, NULL)
                    == pdPASS ? ESP_OK : ESP_ERR_NO_MEM);
    ESP_ERROR_CHECK(xTaskCreate(button_task, "button", 3072, NULL, 4, NULL)
                    == pdPASS ? ESP_OK : ESP_ERR_NO_MEM);
}
