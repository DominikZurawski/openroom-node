#include "debug_lab.h"
#include "esp_err.h"
#include "esp_log.h"
#include "gpio_lab.h"
#include "esp_system.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "sensor_labs.h"
#include "sdkconfig.h"

#if CONFIG_OPENROOM_BLE_DISCOVERY
#include "ble_discovery.h"
#endif
#if CONFIG_OPENROOM_WIFI_PROVISIONING
#include "ble_status_led.h"
#include "wifi_setup.h"
#endif
#if CONFIG_OPENROOM_LOCAL_CONTROLLER || CONFIG_OPENROOM_BLE_DISCOVERY || CONFIG_OPENROOM_WIFI_PROVISIONING
#include "local_controller.h"
#endif

static const char *const TAG = "openroom";

// Zamienia kod przyczyny resetu z ESP-IDF na opis do logu startowego.
static const char *reset_reason_name(esp_reset_reason_t reason)
{
    switch (reason) {
    case ESP_RST_POWERON:
        return "power-on";
    case ESP_RST_EXT:
        return "external reset";
    case ESP_RST_SW:
        return "software restart";
    case ESP_RST_PANIC:
        return "panic";
    case ESP_RST_INT_WDT:
        return "interrupt watchdog";
    case ESP_RST_TASK_WDT:
        return "task watchdog";
    case ESP_RST_WDT:
        return "other watchdog";
    case ESP_RST_DEEPSLEEP:
        return "deep sleep";
    case ESP_RST_BROWNOUT:
        return "brownout";
    default:
        return "other or unknown";
    }
}

#if !CONFIG_OPENROOM_LOCAL_CONTROLLER && !CONFIG_OPENROOM_BLE_DISCOVERY && !CONFIG_OPENROOM_WIFI_PROVISIONING
// Zapisuje błąd w logu, dzięki czemu pozostałe próby mogą trwać dalej.
static void report_error(const char *lab, esp_err_t result)
{
    if (result != ESP_OK) {
        ESP_LOGW(TAG, "%s: %s", lab, esp_err_to_name(result));
    }
}

// Uruchamia próbę LED i przycisku w osobnym zadaniu obok pętli pomiarowej.
static void gpio_task(void *argument)
{
    (void)argument;
    report_error("GPIO", gpio_lab_run());
    vTaskDelete(NULL);
}

#endif

// ESP-IDF wywołuje app_main w zadaniu FreeRTOS. Poniższe #if wybiera kod
// aplikacji podczas kompilacji.
// W VS Code otwórz ESP-IDF: SDK Configuration Editor, a następnie OpenRoom Node.
// Do zwykłej pracy kontrolera włącz „Start local controller”
// i ustaw „RTOS experiment” na 0. Opcje definiuje main/Kconfig.projbuild,
// a edytor zapisuje wybór w firmware/esp-idf/sdkconfig w standardowym buildzie.
// W wariancie Wi-Fi uruchamia kontroler i RGB przed siecią. Błędy sieci nie resetują płytki.
void app_main(void)
{
    const esp_reset_reason_t reason = esp_reset_reason();
    ESP_LOGI(TAG, "OpenRoom Node started (ESP-IDF %s)", esp_get_idf_version());
    ESP_LOGI(TAG, "Reset reason: %s (%d)", reset_reason_name(reason), (int)reason);
#if CONFIG_OPENROOM_BLE_DISCOVERY
    local_controller_start();
    ESP_ERROR_CHECK(ble_discovery_start());
#elif CONFIG_OPENROOM_WIFI_PROVISIONING
    local_controller_start();
    ble_status_led_start();
    const esp_err_t wifi = wifi_setup_start();
    if (wifi != ESP_OK) {
        ble_status_led_set(BLE_LED_ERROR);
        ESP_LOGW(TAG, "Wi-Fi setup unavailable: %s", esp_err_to_name(wifi));
    }
#elif CONFIG_OPENROOM_LOCAL_CONTROLLER
    local_controller_start();
#else
    if (xTaskCreate(gpio_task, "gpio_lab", 3072, NULL, 5, NULL) != pdPASS) {
        ESP_LOGE(TAG, "Could not start GPIO task");
    }

    const esp_err_t pressure = pressure_lab_init();
    const esp_err_t temperature = temperature_lab_init();
    const esp_err_t light = light_lab_init();
    report_error("I2C init", pressure);
    report_error("1-Wire init", temperature);
    report_error("ADC init", light);

    for (unsigned sample = 0;; ++sample) {
        debug_lab_step(sample);
        if (pressure == ESP_OK) {
            report_error("LPS25HB", pressure_lab_sample());
        }
        if (temperature == ESP_OK) {
            report_error("DS18B20", temperature_lab_sample());
        }
        if (light == ESP_OK) {
            report_error("ADC", light_lab_sample());
        }
        vTaskDelay(pdMS_TO_TICKS(1000));
    }
#endif
}
