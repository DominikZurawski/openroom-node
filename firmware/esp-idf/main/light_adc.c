#include "sensor_labs.h"

#include "esp_adc/adc_cali.h"
#include "esp_adc/adc_cali_scheme.h"
#include "esp_adc/adc_oneshot.h"
#include "esp_check.h"

static const char *const TAG = "light_adc";
static const adc_channel_t CHANNEL = ADC_CHANNEL_2;
static const adc_atten_t ATTENUATION = ADC_ATTEN_DB_12;
static adc_oneshot_unit_handle_t adc;
static adc_cali_handle_t calibration;

esp_err_t light_lab_init(void)
{
    const adc_oneshot_unit_init_cfg_t unit = {.unit_id = ADC_UNIT_1};
    const adc_oneshot_chan_cfg_t channel = {
        .atten = ATTENUATION,
        .bitwidth = ADC_BITWIDTH_DEFAULT,
    };
    ESP_RETURN_ON_ERROR(adc_oneshot_new_unit(&unit, &adc), TAG, "create ADC unit");
    esp_err_t result = adc_oneshot_config_channel(adc, CHANNEL, &channel);
    if (result != ESP_OK) {
        adc_oneshot_del_unit(adc);
        return result;
    }

    const adc_cali_curve_fitting_config_t config = {
        .unit_id = ADC_UNIT_1,
        .chan = CHANNEL,
        .atten = ATTENUATION,
        .bitwidth = ADC_BITWIDTH_DEFAULT,
    };
    result = adc_cali_create_scheme_curve_fitting(&config, &calibration);
    if (result != ESP_OK) {
        ESP_LOGW(TAG, "Calibration unavailable: %s", esp_err_to_name(result));
    }
    return ESP_OK;
}

esp_err_t light_lab_sample(void)
{
    enum { SAMPLE_COUNT = 16 };
    int sum = 0;
    int minimum = 0;
    int maximum = 0;
    int first = 0;
    for (int i = 0; i < SAMPLE_COUNT; ++i) {
        int raw;
        ESP_RETURN_ON_ERROR(adc_oneshot_read(adc, CHANNEL, &raw), TAG, "read ADC");
        if (i == 0) {
            first = minimum = maximum = raw;
        }
        if (raw < minimum) {
            minimum = raw;
        }
        if (raw > maximum) {
            maximum = raw;
        }
        sum += raw;
    }
    const int average = (sum + SAMPLE_COUNT / 2) / SAMPLE_COUNT;
    if (calibration) {
        int millivolts;
        const esp_err_t result = adc_cali_raw_to_voltage(calibration, average, &millivolts);
        if (result == ESP_OK) {
            ESP_LOGI(TAG, "Raw first=%d range=%d..%d avg=%d, %d mV",
                     first, minimum, maximum, average, millivolts);
            return ESP_OK;
        }
    }
    ESP_LOGI(TAG, "Raw first=%d range=%d..%d avg=%d", first, minimum, maximum, average);
    return ESP_OK;
}
