#include "sensor_labs.h"

#include <inttypes.h>

#include "driver/gpio.h"
#include "esp_check.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "onewire_bus.h"
#include "onewire_crc.h"
#include "onewire_device.h"

static const char *const TAG = "ds18b20";
static const int64_t CONVERSION_TIMEOUT_US = 800000;
static onewire_bus_handle_t bus;
static onewire_device_address_t address;
static bool discovered;
// Set from GDB to exercise the error paths on an otherwise working bus.
static volatile bool debug_force_timeout;
static volatile bool debug_corrupt_scratchpad;

enum {
    DS18B20_FAMILY = 0x28,
    MATCH_ROM = 0x55,
    CONVERT_T = 0x44,
    READ_SCRATCHPAD = 0xBE,
};

esp_err_t temperature_lab_init(void)
{
    const onewire_bus_config_t config = {.bus_gpio_num = GPIO_NUM_18};
    const onewire_bus_rmt_config_t rmt = {.max_rx_bytes = 9};
    return onewire_new_bus_rmt(&config, &rmt, &bus);
}

static esp_err_t discover_sensor(void)
{
    onewire_device_iter_handle_t iterator;
    ESP_RETURN_ON_ERROR(onewire_new_device_iter(bus, &iterator), TAG, "create ROM iterator");

    onewire_device_t device;
    esp_err_t result;
    while ((result = onewire_device_iter_get_next(iterator, &device)) == ESP_OK) {
        if ((device.address & 0xFF) == DS18B20_FAMILY) {
            address = device.address;
            discovered = true;
            ESP_LOGI(TAG, "DS18B20 ROM %016" PRIx64, (uint64_t)address);
            break;
        }
    }
    onewire_del_device_iter(iterator);
    return result;
}

static esp_err_t send_sensor_command(uint8_t command)
{
    ESP_RETURN_ON_ERROR(onewire_bus_reset(bus), TAG, "presence pulse");

    uint8_t frame[10] = {MATCH_ROM};
    for (size_t i = 0; i < sizeof(address); ++i) {
        frame[i + 1] = (uint8_t)(address >> (8 * i));
    }
    frame[9] = command;
    return onewire_bus_write_bytes(bus, frame, sizeof(frame));
}

/* Potwierdza przejście DS18B20 z zajętego (0) do gotowego (1).
 * Podciągnięta, odłączona linia też daje 1, więc sam stan wysoki
 * nie potwierdza wykonania świeżej konwersji. */
static esp_err_t wait_for_conversion(int64_t start)
{
    bool seen_busy = false;
    while (esp_timer_get_time() - start < CONVERSION_TIMEOUT_US) {
        uint8_t ready;
        ESP_RETURN_ON_ERROR(onewire_bus_read_bit(bus, &ready), TAG, "poll conversion");
        if (!ready) {
            seen_busy = true;
        } else if (seen_busy && !debug_force_timeout) {
            return ESP_OK;
        }
        vTaskDelay(1);
    }
    if (!seen_busy) {
        ESP_LOGW(TAG, "No busy response after Convert T");
    }
    return ESP_ERR_TIMEOUT;
}

static esp_err_t read_temperature(double *temperature_c, int64_t *conversion_time_ms)
{
    ESP_RETURN_ON_ERROR(send_sensor_command(CONVERT_T), TAG, "start conversion");
    const int64_t start = esp_timer_get_time();
    ESP_RETURN_ON_ERROR(wait_for_conversion(start), TAG, "wait for conversion");
    *conversion_time_ms = (esp_timer_get_time() - start) / 1000;

    uint8_t scratchpad[9];
    ESP_RETURN_ON_ERROR(send_sensor_command(READ_SCRATCHPAD), TAG, "request scratchpad");
    ESP_RETURN_ON_ERROR(onewire_bus_read_bytes(bus, scratchpad, sizeof(scratchpad)),
                        TAG, "read scratchpad");
    if (debug_corrupt_scratchpad) {
        scratchpad[0] ^= 1;
    }
    if (onewire_crc8(0, scratchpad, sizeof(scratchpad) - 1) != scratchpad[8]) {
        return ESP_ERR_INVALID_CRC;
    }

    const int16_t raw = (int16_t)((uint16_t)scratchpad[1] << 8 | scratchpad[0]);
    *temperature_c = raw / 16.0;
    return ESP_OK;
}

esp_err_t ds18b20_read_celsius(double *temperature_c, int64_t *conversion_time_ms)
{
    if (!discovered) {
        ESP_RETURN_ON_ERROR(discover_sensor(), TAG, "find DS18B20");
    }

    const esp_err_t result = read_temperature(temperature_c, conversion_time_ms);
    if (result != ESP_OK) {
        discovered = false;
    }
    return result;
}

esp_err_t temperature_lab_sample(void)
{
    double temperature;
    int64_t conversion_ms;
    const esp_err_t result = ds18b20_read_celsius(&temperature, &conversion_ms);
    if (result == ESP_OK) {
        ESP_LOGI(TAG, "Temperature %.2f C, ready after %" PRId64 " ms",
                 temperature, conversion_ms);
    }
    return result;
}
