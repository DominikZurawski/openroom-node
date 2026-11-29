#include "local_controller.h"

#include <inttypes.h>

#include "controller.h"
#include "driver/gpio.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include "sensor_labs.h"
#include "rtos_experiments.h"
#include "sdkconfig.h"

enum {
    WAKE_EVENT = 1,
    WAKE_OVERFLOW = 2,
    LED_PIN = GPIO_NUM_10,
    BUTTON_PIN = GPIO_NUM_11,
    QUEUE_LENGTH = 8,
    REPORT_INTERVAL = 10,
};

typedef enum { SAMPLE, SENSOR_FAULT, COMMAND } event_kind_t;

typedef struct {
    event_kind_t kind;
    uint64_t at_us;
    union {
        double temperature_c;
        controller_command_t command;
        esp_err_t error;
    };
} event_t;

static const char *const TAG = "controller";
static QueueHandle_t events;
static TaskHandle_t owner;
static TaskHandle_t sampler;
static TaskHandle_t button;
static uint32_t rejected_events;
static UBaseType_t max_depth;

// Zwraca czas w mikrosekundach do oznaczania zdarzeń i sprawdzania wieku próbek.
static uint64_t now_us(void)
{
    return (uint64_t)esp_timer_get_time();
}

// Wysyła zdarzenie do kolejki bez czekania i budzi kontroler. Osobne powiadomienie
// sygnalizuje przepełnienie nawet wtedy, gdy w kolejce brakuje miejsca.
static void publish(event_t event)
{
    if (xQueueSend(events, &event, 0) != pdPASS) {
        ++rejected_events;
        xTaskNotify(owner, WAKE_OVERFLOW, eSetBits);
        return;
    }
    const UBaseType_t depth = uxQueueMessagesWaiting(events);
    if (depth > max_depth) {
        max_depth = depth;
    }
    xTaskNotify(owner, WAKE_EVENT, eSetBits);
}

// Obsługuje DS18B20 i co dwie sekundy przekazuje odczyt lub błąd czujnika.
static void sample_task(void *unused)
{
    (void)unused;
    TickType_t deadline = xTaskGetTickCount();
    const esp_err_t init = temperature_lab_init();
    uint64_t previous_start = 0;
    unsigned sample_number = 0;
    bool overflow_injected = false;
    for (;;) {
        const uint64_t start = now_us();
        int64_t conversion_ms = 0;
        double temperature_c;
        const esp_err_t result = init == ESP_OK
            ? ds18b20_read_celsius(&temperature_c, &conversion_ms) : init;
        if (result == ESP_OK) {
            publish((event_t){.kind = SAMPLE, .at_us = now_us(), .temperature_c = temperature_c});
            if (CONFIG_OPENROOM_RTOS_EXPERIMENT == 4 && !overflow_injected) {
                overflow_injected = true;
                publish((event_t){.kind = COMMAND, .at_us = now_us(), .command = CONTROLLER_MANUAL_ON});
                // Queue entries are deliberately held until the independent overflow signal.
                const event_t queued_command = {.kind = COMMAND, .at_us = now_us(),
                                                .command = CONTROLLER_MANUAL_ON};
                for (unsigned i = 0; i < QUEUE_LENGTH; ++i) {
                    ESP_ERROR_CHECK(xQueueSend(events, &queued_command, 0) == pdPASS ? ESP_OK : ESP_FAIL);
                }
                publish(queued_command);
            }
        } else {
            publish((event_t){.kind = SENSOR_FAULT, .at_us = now_us(), .error = result});
        }
        if (++sample_number % REPORT_INTERVAL == 0 && previous_start != 0) {
            ESP_LOGI(TAG, "start-start=%" PRIu64 " us conversion=%" PRId64 " ms",
                     start - previous_start, conversion_ms);
        }
        previous_start = start;
        vTaskDelayUntil(&deadline, pdMS_TO_TICKS(2000));
    }
}

// Odpytuje przycisk i filtruje drgania styków. Po puszczeniu wysyła komendę
// przełączenia wyjścia w MANUAL przy krótkim naciśnięciu lub powrotu do AUTO przy długim.
static void button_task(void *unused)
{
    (void)unused;
    bool stable = gpio_get_level(BUTTON_PIN) == 0;
    bool candidate = stable;
    uint64_t changed_at = now_us();
    uint64_t pressed_at = changed_at;
    bool observed_press = false;
    for (;;) {
        vTaskDelay(1);
        const bool pressed = gpio_get_level(BUTTON_PIN) == 0;
        const uint64_t now = now_us();
        if (pressed != candidate) {
            candidate = pressed;
            changed_at = now;
        }
        if (stable == candidate || now - changed_at < 30000) {
            continue;
        }
        stable = candidate;
        if (stable) {
            pressed_at = now;
            observed_press = true;
        } else if (observed_press) {
            observed_press = false;
            publish((event_t){
                .kind = COMMAND,
                .at_us = now,
                .command = now - pressed_at >= 1000000
                    ? CONTROLLER_USE_AUTO : CONTROLLER_MANUAL_TOGGLE,
            });
        }
    }
}

// Loguje opóźnienie obsługi zdarzenia, użycie kolejki, wolny heap i minimalny zapas stosu zadań.
static void report_metrics(uint64_t latency_us)
{
    ESP_LOGI(TAG, "event latency=%" PRIu64 " us, queue peak=%u, rejected=%" PRIu32
             ", heap=%zu, min heap=%zu, stack min owner=%u sample=%u button=%u B",
             latency_us, (unsigned)max_depth, rejected_events,
             heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT),
             heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT),
             (unsigned)uxTaskGetStackHighWaterMark(NULL),
             sampler ? (unsigned)uxTaskGetStackHighWaterMark(sampler) : 0,
             button ? (unsigned)uxTaskGetStackHighWaterMark(button) : 0);
}

// Zaokrągla pozostały czas ważności próbki w górę do pełnych ticków RTOS.
// Kontroler obudzi się po upływie tego czasu także przy pustej kolejce.
static TickType_t ticks_until_expiry(const controller_t *state)
{
    if (!state->sample_valid) {
        return portMAX_DELAY;
    }
    const uint64_t elapsed = now_us() - state->sample_at_us;
    if (elapsed >= CONTROLLER_SAMPLE_MAX_AGE_US) {
        return 0;
    }
    const uint64_t remaining = CONTROLLER_SAMPLE_MAX_AGE_US - elapsed;
    return (remaining * configTICK_RATE_HZ + 999999) / 1000000;
}

// Zarządza stanem kontrolera i LED po starcie. Odbiera zdarzenia z kolejki
// i gasi LED po błędzie czujnika, wygaśnięciu próbki lub przepełnieniu kolejki.
static void controller_task(void *unused)
{
    (void)unused;
    controller_t state;
    controller_init(&state);
    unsigned events_handled = 0;

    for (;;) {
        uint32_t signals = 0;
        xTaskNotifyWait(0, UINT32_MAX, &signals, ticks_until_expiry(&state));
        if (signals & WAKE_OVERFLOW) {
            controller_fault(&state);
            gpio_set_level(LED_PIN, 0);
            xQueueReset(events);
            ESP_LOGW(TAG, "Queue overflow: LED off and pending events discarded");
            continue;
        }

        bool previous_output = state.output_on;
        const bool was_valid = state.sample_valid;
        controller_tick(&state, now_us());
        if (was_valid && !state.sample_valid) {
            gpio_set_level(LED_PIN, 0);
            const uint64_t overdue = now_us() - state.sample_at_us - CONTROLLER_SAMPLE_MAX_AGE_US;
            ESP_LOGW(TAG, "Sample expired, off latency=%" PRIu64 " us", overdue);
            previous_output = false;
        }

        event_t event;
        while (xQueueReceive(events, &event, 0) == pdPASS) {
            const uint64_t now = now_us();
            switch (event.kind) {
            case SAMPLE:
                controller_sample(&state, event.temperature_c, event.at_us, now);
                break;
            case SENSOR_FAULT:
                controller_fault(&state);
                break;
            case COMMAND:
                if (!controller_command(&state, event.command, now)) {
                    ESP_LOGW(TAG, "Command rejected: no valid sample");
                }
                break;
            }

            if (state.output_on != previous_output) {
                gpio_set_level(LED_PIN, state.output_on);
                const uint64_t latency = now_us() - event.at_us;
                const char *output = state.output_on ? "on" : "off";
                const char *mode = state.mode == CONTROLLER_AUTO ? "AUTO" : "MANUAL";
                if (state.sample_valid) {
                    ESP_LOGI(TAG, "LED %s, mode=%s, temperature=%.4f C, event-to-write=%" PRIu64 " us",
                             output, mode, state.temperature_c, latency);
                } else {
                    ESP_LOGI(TAG, "LED %s, mode=%s, event-to-write=%" PRIu64 " us",
                             output, mode, latency);
                }
                previous_output = state.output_on;
            }
            if (event.kind == SENSOR_FAULT) {
                ESP_LOGW(TAG, "DS18B20: %s", esp_err_to_name(event.error));
            }
            if (++events_handled % REPORT_INTERVAL == 0) {
                report_metrics(now_us() - event.at_us);
            }
        }
    }
}

// Uruchamia samodzielny eksperyment RTOS, jeśli wybrano taki wariant.
// W trybie kontrolera konfiguruje GPIO, gasi LED i tworzy kolejkę oraz trzy zadania.
void local_controller_start(void)
{
    if (rtos_experiment_start(CONFIG_OPENROOM_RTOS_EXPERIMENT)) {
        return;
    }

    const gpio_config_t led_config = {.pin_bit_mask = 1ULL << LED_PIN, .mode = GPIO_MODE_OUTPUT};
    const gpio_config_t button_config = {
        .pin_bit_mask = 1ULL << BUTTON_PIN,
        .mode = GPIO_MODE_INPUT,
        .pull_up_en = GPIO_PULLUP_ENABLE,
    };
    ESP_ERROR_CHECK(gpio_config(&led_config));
    ESP_ERROR_CHECK(gpio_set_level(LED_PIN, 0));
    ESP_ERROR_CHECK(gpio_config(&button_config));
    events = xQueueCreate(QUEUE_LENGTH, sizeof(event_t));
    ESP_ERROR_CHECK(events ? ESP_OK : ESP_ERR_NO_MEM);
    ESP_ERROR_CHECK(xTaskCreate(controller_task, "controller", 4096, NULL, 6, &owner)
                    == pdPASS ? ESP_OK : ESP_ERR_NO_MEM);
    ESP_ERROR_CHECK(xTaskCreate(button_task, "button", 2048, NULL, 5, &button)
                    == pdPASS ? ESP_OK : ESP_ERR_NO_MEM);
    ESP_ERROR_CHECK(xTaskCreate(sample_task, "sample", 4096, NULL, 4, &sampler)
                    == pdPASS ? ESP_OK : ESP_ERR_NO_MEM);
}
