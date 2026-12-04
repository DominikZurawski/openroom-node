#include "zigbee_endpoints.h"
#include "app_io.h"
#include "esp_err.h"
#include "esp_log.h"
#include "esp_zigbee.h"
#include "ezbee/zha.h"
#include "ezbee/zcl/cluster/pressure_measurement_desc.h"

static const char *TAG = "zigbee_endpoints";
/* Łańcuchy ZCL zawierają długość w pierwszym bajcie. */
static uint8_t manufacturer[] = "\x08" "OpenRoom";
static uint8_t model[] = "\x0b" "OpenRoom-ZB";

/* Zapisuje wartość atrybutu ZCL i loguje błąd aktualizacji. */
/* Zmienia atrybut serwera. Raportowanie ZCL korzysta z konfiguracji
 * odbiorcy i bindingu. Błąd pozostawia wartość do ponownego zapisu. */
static bool write_attribute(uint8_t endpoint, uint16_t cluster, uint16_t attr, void *value)
{
    ezb_zcl_status_t status = ezb_zcl_set_attr_value(
        endpoint, cluster, EZB_ZCL_CLUSTER_SERVER, attr, EZB_ZCL_STD_MANUF_CODE, value, false);
    if (status != EZB_ZCL_STATUS_SUCCESS) {
        ESP_LOGW(TAG, "ZCL update failed: ep=%u cluster=0x%04x attr=0x%04x status=0x%02x",
                 endpoint, cluster, attr, status);
    }
    return status == EZB_ZCL_STATUS_SUCCESS;
}


/* Udostępnia aktualny stan fizycznej LED do odczytu i raportowania ZCL. */
bool zigbee_endpoints_set_light(bool on)
{
    uint8_t level = on;
    return write_attribute(ZIGBEE_LIGHT_ENDPOINT, EZB_ZCL_CLUSTER_ID_ON_OFF,
                           EZB_ZCL_ATTR_ON_OFF_ON_OFF_ID, &level);
}

/* Udostępnia pomiar w setnych stopnia lub znacznik braku danych. */
bool zigbee_endpoints_set_temperature(int16_t value)
{
    return write_attribute(ZIGBEE_TEMPERATURE_ENDPOINT, EZB_ZCL_CLUSTER_ID_TEMPERATURE_MEASUREMENT,
                           EZB_ZCL_ATTR_TEMPERATURE_MEASUREMENT_MEASURED_VALUE_ID, &value);
}

/* MeasuredValue w Pressure Measurement ma krok 1 hPa. */
bool zigbee_endpoints_set_pressure(int16_t value)
{
    return write_attribute(ZIGBEE_PRESSURE_ENDPOINT, EZB_ZCL_CLUSTER_ID_PRESSURE_MEASUREMENT,
                           EZB_ZCL_ATTR_PRESSURE_MEASUREMENT_MEASURED_VALUE_ID, &value);
}

/* Przekazuje żądanie z Zigbee do kontrolera. Korektę atrybutu wykonuje
 * zadanie przycisku po powrocie callbacku, poza trwającą operacją ZCL. */
static void handle_zcl_action(ezb_zcl_core_action_callback_id_t id, void *data)
{
    if (id != EZB_ZCL_CORE_SET_ATTR_VALUE_CB_ID || data == NULL) {
        return;
    }
    ezb_zcl_set_attr_value_message_t *message = data;
    const ezb_zcl_attribute_t *attr = &message->in.attribute;
    if (message->info.status != EZB_ZCL_STATUS_SUCCESS ||
        message->info.dst_ep != ZIGBEE_LIGHT_ENDPOINT ||
        message->info.cluster_id != EZB_ZCL_CLUSTER_ID_ON_OFF ||
        attr->id != EZB_ZCL_ATTR_ON_OFF_ON_OFF_ID || attr->data.value == NULL ||
        attr->data.size != sizeof(uint8_t)) {
        return;
    }
    bool on = *(const uint8_t *)attr->data.value != 0;
    if (!app_io_remote_light(on)) {
        message->out.result = EZB_ZCL_STATUS_FAIL;
    }
}
/* Definiuje urządzenie Pressure Sensor z serwerami Basic, Identify i Pressure Measurement. */
static void add_pressure_endpoint(ezb_af_device_desc_t device)
{
    const ezb_af_ep_config_t config = {
        .ep_id = ZIGBEE_PRESSURE_ENDPOINT,
        .app_profile_id = EZB_AF_HA_PROFILE_ID,
        .app_device_id = EZB_ZHA_PRESSURE_SENSOR_DEVICE_ID,
    };
    const ezb_zcl_basic_cluster_server_config_t basic = {
        .zcl_version = EZB_ZCL_BASIC_ZCL_VERSION_DEFAULT_VALUE,
        .power_source = EZB_ZCL_BASIC_POWER_SOURCE_DEFAULT_VALUE,
    };
    const ezb_zcl_identify_cluster_server_config_t identify = {
        .identify_time = EZB_ZCL_IDENTIFY_IDENTIFY_TIME_DEFAULT_VALUE,
    };
    const ezb_zcl_pressure_measurement_cluster_server_config_t pressure = {
        .measured_value = EZB_ZCL_PRESSURE_MEASUREMENT_MEASURED_VALUE_DEFAULT_VALUE,
        .min_measured_value = ZIGBEE_PRESSURE_MIN_HPA,
        .max_measured_value = ZIGBEE_PRESSURE_MAX_HPA,
    };
    ezb_af_ep_desc_t endpoint = ezb_af_create_endpoint_desc(&config);
    ESP_ERROR_CHECK(ezb_af_endpoint_add_cluster_desc(endpoint,
        ezb_zcl_basic_create_cluster_desc(&basic, EZB_ZCL_CLUSTER_SERVER)));
    ESP_ERROR_CHECK(ezb_af_endpoint_add_cluster_desc(endpoint,
        ezb_zcl_identify_create_cluster_desc(&identify, EZB_ZCL_CLUSTER_SERVER)));
    ESP_ERROR_CHECK(ezb_af_endpoint_add_cluster_desc(endpoint,
        ezb_zcl_pressure_measurement_create_cluster_desc(&pressure, EZB_ZCL_CLUSTER_SERVER)));
    ESP_ERROR_CHECK(ezb_af_device_add_endpoint_desc(device, endpoint));
}

/**
 * @brief Rejestruje model OpenRoom-ZB w profilu Home Automation (0x0104).
 *
 * Koordynator widzi jeden węzeł i trzy logiczne endpointy:
 * - 1, On/Off Light (0x0100), genOnOff (0x0006): atrybut OnOff steruje
 *   wyjściem LED przez wspólny kontroler. Klaster Basic zawiera producenta
 *   OpenRoom i identyfikator modelu OpenRoom-ZB używany przez Zigbee2MQTT.
 * - 2, Temperature Sensor (0x0302), msTemperatureMeasurement (0x0402):
 *   MeasuredValue = 2262 oznacza 22,62°C.
 * - 3, Pressure Sensor (0x0305), msPressureMeasurement (0x0403):
 *   MeasuredValue = 1027 oznacza 1027 hPa.
 *
 * Dla obu pomiarów 0x8000 oznacza niedostępną wartość. Własne numery
 * endpointów wskazują funkcje węzła i nie odpowiadają numerom GPIO.
 * Wywołać po inicjalizacji stosu, przed jego startem. Rejestracja udostępnia
 * model do interview. Binding i interwały raportów konfiguruje odbiorca,
 * a encje HA ogłasza konwerter Zigbee2MQTT.
 */
void zigbee_endpoints_register(void)
{
    ezb_af_device_desc_t device = ezb_af_create_device_desc();
    ezb_zha_on_off_light_config_t light = EZB_ZHA_ON_OFF_LIGHT_CONFIG();
    ezb_af_ep_desc_t endpoint = ezb_zha_create_on_off_light(ZIGBEE_LIGHT_ENDPOINT, &light);
    ezb_zcl_cluster_desc_t basic = ezb_af_endpoint_get_cluster_desc(
        endpoint, EZB_ZCL_CLUSTER_ID_BASIC, EZB_ZCL_CLUSTER_SERVER);

    ESP_ERROR_CHECK(ezb_zcl_basic_cluster_desc_add_attr(
        basic, EZB_ZCL_ATTR_BASIC_MANUFACTURER_NAME_ID, manufacturer));
    ESP_ERROR_CHECK(ezb_zcl_basic_cluster_desc_add_attr(
        basic, EZB_ZCL_ATTR_BASIC_MODEL_IDENTIFIER_ID, model));
    ESP_ERROR_CHECK(ezb_af_device_add_endpoint_desc(device, endpoint));
    ezb_zha_temperature_sensor_config_t temperature = EZB_ZHA_TEMPERATURE_SENSOR_CONFIG();
    temperature.temp_meas_cfg.measured_value = INT16_MIN;
    temperature.temp_meas_cfg.min_measured_value = -5500;
    temperature.temp_meas_cfg.max_measured_value = 12500;
    ezb_af_ep_desc_t sensor = ezb_zha_create_temperature_sensor(ZIGBEE_TEMPERATURE_ENDPOINT, &temperature);
    ESP_ERROR_CHECK(ezb_af_device_add_endpoint_desc(device, sensor));
    add_pressure_endpoint(device);
    ESP_ERROR_CHECK(ezb_af_device_desc_register(device));
    ezb_zcl_core_action_handler_register(handle_zcl_action);
}
