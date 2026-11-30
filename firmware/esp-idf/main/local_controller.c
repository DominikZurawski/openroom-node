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

/** @brief Rodzaj zdarzenia wyznacza, które pole unii odczyta zadanie kontrolera. */
typedef enum { SAMPLE, SENSOR_FAULT, COMMAND, THRESHOLDS, BLE_COMMAND } event_kind_t;

/** @brief Zdarzenie kopiowane do kolejki wraz z czasem jego powstania w mikrosekundach. */
typedef struct {
    event_kind_t kind;
    uint64_t at_us;
    union {
        double temperature_c;
        controller_command_t command;
        esp_err_t error;
        /** @brief Nowe progi i identyfikatory potrzebne do zwrócenia wyniku przez BLE. */
        struct {
            controller_config_t config;
            uint32_t session;
            uint8_t request_id;
        } thresholds;
        /** @brief Komenda BLE wraz z sesją połączenia i identyfikatorem żądania. */
        struct {
            controller_command_t command;
            uint32_t session;
            uint8_t request_id;
        } ble_command;
    };
} event_t;

static const char *const TAG = "controller";
static QueueHandle_t events;
static TaskHandle_t owner;
static TaskHandle_t sampler;
static TaskHandle_t button;
static uint32_t rejected_events;
static UBaseType_t max_depth;
static portMUX_TYPE metrics_lock = portMUX_INITIALIZER_UNLOCKED;

/** @brief Sprawdza fizyczne wciśnięcie przycisku po inicjalizacji GPIO przez kontroler. */
bool local_controller_button_pressed(void)
{
    return gpio_get_level(BUTTON_PIN) == 0;
}
#if CONFIG_OPENROOM_BLE_DISCOVERY || CONFIG_OPENROOM_WIFI_PROVISIONING
static portMUX_TYPE snapshot_lock = portMUX_INITIALIZER_UNLOCKED;
/** @brief Migawka dla NimBLE z czasem pomiaru. Oba pola chroni blokada snapshot_lock. */
static struct {
    local_controller_snapshot_t state;
    uint64_t at_us;
} controller_snapshot;
/** @brief Ostatni wynik zapisu BLE. Zadanie kontrolera kopiuje go do publikowanej migawki. */
static struct {
    uint32_t session;
    uint8_t request_id;
    uint8_t kind;
    uint8_t result;
} ble_result;

/** @brief Zapisuje wynik komendy zdalnej wraz z sesją i identyfikatorem żądania. */
static void record_ble_result(uint32_t session, uint8_t request_id, uint8_t kind, uint8_t result)
{
    ble_result.session = session;
    ble_result.request_id = request_id;
    ble_result.kind = kind;
    ble_result.result = result;
#if CONFIG_OPENROOM_WIFI_PROVISIONING
    ESP_LOGI(TAG, "MQTT request result: id=0x%02X kind=%u result=%u",
#else
    ESP_LOGI(TAG, "BLE request result: id=0x%02X kind=%u result=%u",
#endif
             (unsigned)request_id, (unsigned)kind, (unsigned)result);
}

// Tylko zadanie kontrolera zapisuje migawkę. Sekcja krytyczna zapobiega
// odczytaniu przez NimBLE pól pochodzących z różnych aktualizacji.
static void publish_snapshot(const controller_t *state)
{
    portENTER_CRITICAL(&snapshot_lock);
    controller_snapshot.state = (local_controller_snapshot_t){
        .temperature_c = state->temperature_c,
        .lower_c = state->config.lower_c,
        .upper_c = state->config.upper_c,
        .sample_valid = state->sample_valid,
        .manual = state->mode == CONTROLLER_MANUAL,
        .led_on = state->output_on,
        .result_session = ble_result.session,
        .result_request_id = ble_result.request_id,
        .result_kind = ble_result.kind,
        .result_code = ble_result.result,
    };
    controller_snapshot.at_us = state->sample_at_us;
    portEXIT_CRITICAL(&snapshot_lock);
}

// Kopiuje stan dla odczytu przez BLE. Po zwolnieniu blokady sprawdza wiek
// próbki, więc odczyt nie zwróci starej temperatury jako ważnego pomiaru.
local_controller_snapshot_t local_controller_read_snapshot(void)
{
    portENTER_CRITICAL(&snapshot_lock);
    local_controller_snapshot_t snapshot = controller_snapshot.state;
    const uint64_t at_us = controller_snapshot.at_us;
    portEXIT_CRITICAL(&snapshot_lock);

    if ((uint64_t)esp_timer_get_time() - at_us >= CONTROLLER_SAMPLE_MAX_AGE_US) {
        snapshot.sample_valid = false;
    }
    return snapshot;
}
#endif

// Zwraca czas w mikrosekundach do oznaczania zdarzeń i sprawdzania wieku próbek.
static uint64_t now_us(void)
{
    return (uint64_t)esp_timer_get_time();
}

// Wysyła zdarzenie bez czekania i zwraca wynik zapisu do kolejki.
// W razie przepełnienia budzi kontroler osobnym powiadomieniem.
static bool publish(event_t event)
{
    if (xQueueSend(events, &event, 0) != pdPASS) {
        portENTER_CRITICAL(&metrics_lock);
        ++rejected_events;
        portEXIT_CRITICAL(&metrics_lock);
        xTaskNotify(owner, WAKE_OVERFLOW, eSetBits);
        return false;
    }
    const UBaseType_t depth = uxQueueMessagesWaiting(events);
    portENTER_CRITICAL(&metrics_lock);
    if (depth > max_depth) {
        max_depth = depth;
    }
    portEXIT_CRITICAL(&metrics_lock);
    xTaskNotify(owner, WAKE_EVENT, eSetBits);
    return true;
}

#if CONFIG_OPENROOM_BLE_DISCOVERY || CONFIG_OPENROOM_WIFI_PROVISIONING
// Przenosi wartości i identyfikator sesji. Dopiero odbiorca zmienia progi.
bool local_controller_request_thresholds(double lower_c, double upper_c,
                                         uint32_t session, uint8_t request_id)
{
    return publish((event_t){
        .kind = THRESHOLDS,
        .at_us = now_us(),
        .thresholds = {{.lower_c = lower_c, .upper_c = upper_c}, session, request_id},
    });
}

/** @brief Kolejkuje komendę i zachowuje sesję oraz identyfikator dla transportu zdalnego. */
bool local_controller_request_command(controller_command_t command,
                                      uint32_t session, uint8_t request_id)
{
    return publish((event_t){
        .kind = BLE_COMMAND,
        .at_us = now_us(),
        .ble_command = {command, session, request_id},
    });
}
#endif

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

// Kopiuje współdzielone liczniki, a następnie loguje opóźnienie i zapas pamięci.
static void report_metrics(uint64_t latency_us)
{
    portENTER_CRITICAL(&metrics_lock);
    const UBaseType_t depth = max_depth;
    const uint32_t rejected = rejected_events;
    portEXIT_CRITICAL(&metrics_lock);
    ESP_LOGI(TAG, "event latency=%" PRIu64 " us, queue peak=%u, rejected=%" PRIu32
             ", heap=%zu, min heap=%zu, stack min owner=%u sample=%u button=%u B",
             latency_us, (unsigned)depth, rejected,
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

// Odbiera pomiary, przycisk oraz konfigurację i komendy BLE. Jako jedyne zadanie zmienia stan
// kontrolera i GPIO LED. W wariancie BLE publikuje także migawkę do odczytu.
// Gasi LED po błędzie czujnika, wygaśnięciu próbki lub przepełnieniu kolejki.
static void controller_task(void *unused)
{
    (void)unused;
    controller_t state;
    controller_init(&state);
#if CONFIG_OPENROOM_BLE_DISCOVERY || CONFIG_OPENROOM_WIFI_PROVISIONING
    publish_snapshot(&state);
#endif
    unsigned events_handled = 0;

    for (;;) {
        uint32_t signals = 0;
        xTaskNotifyWait(0, UINT32_MAX, &signals, ticks_until_expiry(&state));
        if (signals & WAKE_OVERFLOW) {
            controller_fault(&state);
            gpio_set_level(LED_PIN, 0);
#if CONFIG_OPENROOM_BLE_DISCOVERY || CONFIG_OPENROOM_WIFI_PROVISIONING
            publish_snapshot(&state);
#endif
            xQueueReset(events);
            ESP_LOGW(TAG, "Queue overflow: LED off and pending events discarded");
            continue;
        }

        bool previous_output = state.output_on;
        const bool was_valid = state.sample_valid;
        controller_tick(&state, now_us());
        if (was_valid && !state.sample_valid) {
            gpio_set_level(LED_PIN, 0);
#if CONFIG_OPENROOM_BLE_DISCOVERY || CONFIG_OPENROOM_WIFI_PROVISIONING
            publish_snapshot(&state);
#endif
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
            case THRESHOLDS:
#if CONFIG_OPENROOM_BLE_DISCOVERY
                record_ble_result(event.thresholds.session, event.thresholds.request_id, 1,
                                  controller_configure(&state, event.thresholds.config, now) ? 1 : 3);
#endif
                break;
            case BLE_COMMAND:
#if CONFIG_OPENROOM_BLE_DISCOVERY || CONFIG_OPENROOM_WIFI_PROVISIONING
                record_ble_result(event.ble_command.session, event.ble_command.request_id, 2,
                                  controller_command(&state, event.ble_command.command, now) ? 1 : 2);
#endif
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
#if CONFIG_OPENROOM_BLE_DISCOVERY || CONFIG_OPENROOM_WIFI_PROVISIONING
            publish_snapshot(&state);
#endif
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
