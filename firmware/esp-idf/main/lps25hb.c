#include "sensor_labs.h"

#include <stdbool.h>

#include "driver/i2c_master.h"
#include "esp_check.h"

static const char *const TAG = "lps25hb";
static const int TRANSFER_TIMEOUT_MS = 50;
static i2c_master_dev_handle_t sensor;

enum {
    DEVICE_ADDRESS = 0x5D,
    WHO_AM_I = 0x0F,
    EXPECTED_ID = 0xBD,
    CTRL_REG1 = 0x20,
    STATUS_REG = 0x27,
    PRESS_OUT_XL = 0x28,
    AUTO_INCREMENT = 0x80,
    POWER_ON = 0x80,
    ODR_1_HZ = 0x10,
    BLOCK_DATA_UPDATE = 0x04,
    PRESSURE_READY = 0x02,
};

// Uruchamia I²C na GPIO22/23 i rejestruje LPS25HB pod adresem 0x5D.
esp_err_t pressure_lab_init(void)
{
    const i2c_master_bus_config_t bus_config = {
        .i2c_port = I2C_NUM_0,
        .sda_io_num = GPIO_NUM_22,
        .scl_io_num = GPIO_NUM_23,
        .clk_source = I2C_CLK_SRC_DEFAULT,
        .glitch_ignore_cnt = 7,
    };
    const i2c_device_config_t device_config = {
        .dev_addr_length = I2C_ADDR_BIT_LEN_7,
        .device_address = DEVICE_ADDRESS,
        .scl_speed_hz = 100000,
    };
    i2c_master_bus_handle_t bus;
    ESP_RETURN_ON_ERROR(i2c_new_master_bus(&bus_config, &bus), TAG, "create bus");
    const esp_err_t result = i2c_master_bus_add_device(bus, &device_config, &sensor);
    if (result != ESP_OK) {
        i2c_del_master_bus(bus);
    }
    return result;
}

// Odczytuje rejestry przez pojedynczą transakcję I²C z ograniczonym czasem oczekiwania.
static esp_err_t read_registers(uint8_t reg, uint8_t *data, size_t size)
{
    return i2c_master_transmit_receive(sensor, &reg, 1, data, size, TRANSFER_TIMEOUT_MS);
}

// Konfiguruje LPS25HB po sprawdzeniu WHO_AM_I i odczytuje gotową próbkę jako liczbę ze znakiem.
static esp_err_t read_pressure_raw(int32_t *raw, uint8_t bytes[3])
{
    static bool configured;
    uint8_t status;
    esp_err_t result;

    if (!configured) {
        uint8_t id;
        ESP_RETURN_ON_ERROR(read_registers(WHO_AM_I, &id, 1), TAG, "read WHO_AM_I");
        ESP_LOGI(TAG, "WHO_AM_I=0x%02X", id);
        if (id != EXPECTED_ID) {
            return ESP_ERR_INVALID_RESPONSE;
        }

        const uint8_t config[] = {CTRL_REG1, POWER_ON | ODR_1_HZ | BLOCK_DATA_UPDATE};
        ESP_RETURN_ON_ERROR(i2c_master_transmit(sensor, config, sizeof(config),
                                               TRANSFER_TIMEOUT_MS), TAG, "configure sensor");
        configured = true;
    }

    result = read_registers(STATUS_REG, &status, 1);
    if (result == ESP_OK) {
        if (!(status & PRESSURE_READY)) {
            return ESP_ERR_NOT_FINISHED;
        }
        result = read_registers(PRESS_OUT_XL | AUTO_INCREMENT, bytes, 3);
        if (result == ESP_OK) {
            const uint32_t bits = (uint32_t)bytes[2] << 16 | (uint32_t)bytes[1] << 8 | bytes[0];
            *raw = (int32_t)bits - ((bits & 0x800000) ? 0x1000000 : 0);
        }
    }

    if (result != ESP_OK) {
        configured = false;
    }
    return result;
}

// Przekazuje ciśnienie bezwzględne w hPa. Brak nowej próbki zwraca ESP_ERR_NOT_FINISHED.
esp_err_t lps25hb_read_hpa(double *pressure_hpa)
{
    uint8_t bytes[3];
    int32_t raw;
    const esp_err_t result = read_pressure_raw(&raw, bytes);
    if (result == ESP_OK) {
        *pressure_hpa = raw / 4096.0;
    }
    return result;
}

// Laboratorium wypisuje przeliczone ciśnienie oraz trzy bajty rejestru do porównania.
esp_err_t pressure_lab_sample(void)
{
    uint8_t bytes[3];
    int32_t raw;
    const esp_err_t result = read_pressure_raw(&raw, bytes);
    if (result == ESP_OK) {
        ESP_LOGI(TAG, "Pressure %.2f hPa, bytes %02X %02X %02X",
                 raw / 4096.0, bytes[0], bytes[1], bytes[2]);
    }
    return result == ESP_ERR_NOT_FINISHED ? ESP_OK : result;
}
