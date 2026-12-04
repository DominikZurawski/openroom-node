#include "matter_model.h"

#include <cmath>

#include <app/CommandHandler.h>
#include <app/clusters/temperature-measurement-server/TemperatureMeasurementCluster.h>
#include <app/data-model/Decode.h>
#include <data_model_provider/esp_matter_data_model_provider.h>
#include <data_model_provider/clusters/pressure_measurement/integration.h>
#include <esp_check.h>
#include <esp_matter.h>

#include "board_io.h"
#include "panel.h"

namespace {

using namespace esp_matter;
namespace OnOff = chip::app::Clusters::OnOff;
namespace TemperatureMeasurement = chip::app::Clusters::TemperatureMeasurement;
namespace PressureMeasurement = chip::app::Clusters::PressureMeasurement;
using chip::Protocols::InteractionModel::Status;

constexpr char TAG[] = "openroom_matter";
constexpr int16_t MIN_PRESSURE_HPA = 260;
constexpr int16_t MAX_PRESSURE_HPA = 1260;

// Wskazuje na stan o czasie życia aplikacji przekazany przed startem Matter.
controller_t *controller;
uint16_t led_endpoint;
uint16_t temperature_endpoint;
uint16_t pressure_endpoint;

// Zmiana atrybutu przez SDK nie może ominąć decyzji kontrolera i zmienić stanu widocznego w HA.
esp_err_t attribute_update(attribute::callback_type_t type, uint16_t endpoint_id,
                           uint32_t cluster_id, uint32_t attribute_id,
                           esp_matter_attr_val_t *value, void *)
{
    if (type == attribute::PRE_UPDATE && endpoint_id == led_endpoint &&
        cluster_id == OnOff::Id && attribute_id == OnOff::Attributes::OnOff::Id &&
        value->val.b != controller->output_on) {
        return ESP_ERR_INVALID_STATE;
    }
    return ESP_OK;
}

// Obsługuje intencję On/Off/Toggle także przy braku zmiany atrybutu. Odpowiedź wysyła raz.
template <typename CommandPayload, controller_command_t ControllerCommand>
esp_err_t handle_led_command(const chip::app::ConcreteCommandPath &path,
                             chip::TLV::TLVReader &reader, void *context)
{
    auto &handler = *static_cast<chip::app::CommandHandler *>(context);
    CommandPayload payload;
    if (chip::app::DataModel::Decode(reader, payload) != CHIP_NO_ERROR) {
        handler.AddStatus(path, Status::InvalidCommand);
        return ESP_FAIL;
    }

    const bool was_valid = controller->sample_valid;
    const bool accepted = controller_command(controller, ControllerCommand, esp_timer_get_time());
    const esp_err_t output = matter_model::publish_led();
    if (was_valid != controller->sample_valid) {
        matter_model::publish_temperature();
    }
    Status status = accepted ? Status::Success : Status::InvalidInState;
    if (output != ESP_OK) {
        status = Status::Failure;
    }
    handler.AddStatus(path, status);

    // W przypiętym dyspozytorze inny wynik niż ESP_OK pomija domyślną obsługę komendy.
    return ESP_FAIL;
}

// Podmienia obsługę istniejących standardowych komend. SDK nadal sprawdza uprawnienia.
template <typename CommandPayload, controller_command_t ControllerCommand>
void bind_led_command()
{
    auto *entry = command::get(led_endpoint, OnOff::Id, CommandPayload::GetCommandId());
    ESP_ERROR_CHECK(entry ? ESP_OK : ESP_ERR_NOT_FOUND);
    command::set_user_callback(entry, handle_led_command<CommandPayload, ControllerCommand>);
}

// Przekazuje czasowy efekt Identify lampy do wbudowanej RGB obsługiwanej poza stosem.
esp_err_t identify(identification::callback_type_t type, uint16_t endpoint_id, uint8_t, uint8_t, void *)
{
    if (endpoint_id == led_endpoint && type != identification::EFFECT) {
        panel::set_identifying(type == identification::START);
    }
    return ESP_OK;
}

} // namespace

namespace matter_model {

// Rejestruje lampę, temperaturę i ciśnienie. Dodaje ciśnienie na końcu, aby zachować istniejące ID.
void create_endpoints(controller_t &state)
{
    controller = &state;
    node::config_t node_config;
    auto *root = node::create(&node_config, attribute_update, identify);
    ESP_ERROR_CHECK(root ? ESP_OK : ESP_ERR_NO_MEM);

    endpoint::on_off_light::config_t led_config;
    led_config.on_off.on_off = false;
    led_config.identify.identify_type = static_cast<uint8_t>(
        chip::app::Clusters::Identify::IdentifyTypeEnum::kVisibleIndicator);
    auto *led = endpoint::on_off_light::create(root, &led_config, ENDPOINT_FLAG_NONE, nullptr);
    ESP_ERROR_CHECK(led ? ESP_OK : ESP_ERR_NO_MEM);
    led_endpoint = endpoint::get_id(led);

    endpoint::temperature_sensor::config_t sensor_config;
    sensor_config.temperature_measurement.min_measured_value = int16_t{-5500};
    sensor_config.temperature_measurement.max_measured_value = int16_t{12500};
    auto *sensor = endpoint::temperature_sensor::create(root, &sensor_config, ENDPOINT_FLAG_NONE, nullptr);
    ESP_ERROR_CHECK(sensor ? ESP_OK : ESP_ERR_NO_MEM);
    temperature_endpoint = endpoint::get_id(sensor);

    endpoint::pressure_sensor::config_t pressure_config;
    pressure_config.pressure_measurement.min_measured_value = MIN_PRESSURE_HPA;
    pressure_config.pressure_measurement.max_measured_value = MAX_PRESSURE_HPA;
    auto *pressure = endpoint::pressure_sensor::create(root, &pressure_config, ENDPOINT_FLAG_NONE, nullptr);
    ESP_ERROR_CHECK(pressure ? ESP_OK : ESP_ERR_NO_MEM);
    pressure_endpoint = endpoint::get_id(pressure);

    bind_led_command<OnOff::Commands::On::DecodableType, CONTROLLER_MANUAL_ON>();
    bind_led_command<OnOff::Commands::Off::DecodableType, CONTROLLER_MANUAL_OFF>();
    bind_led_command<OnOff::Commands::Toggle::DecodableType, CONTROLLER_MANUAL_TOGGLE>();
}

// Najpierw aktualizuje fizyczną LED, potem publikuje stan po decyzji kontrolera.
esp_err_t publish_led()
{
    ESP_RETURN_ON_ERROR(board_io::set_led(controller->output_on), TAG, "set LED");
    auto value = esp_matter_bool(controller->output_on);
    return attribute::report(led_endpoint, OnOff::Id, OnOff::Attributes::OnOff::Id, &value);
}

// Serwer TemperatureMeasurement przechowuje MeasuredValue i powiadamia subskrybentów.
// Metoda klastra przyjmuje setne stopnia Celsjusza lub null dla nieważnego pomiaru.
void publish_temperature()
{
    auto *server = static_cast<chip::app::Clusters::TemperatureMeasurementCluster *>(
        data_model::provider::get_instance().registry().Get(
            chip::app::ConcreteClusterPath(temperature_endpoint, TemperatureMeasurement::Id)));
    if (server == nullptr) {
        ESP_LOGE(TAG, "TemperatureMeasurement server missing on endpoint %u", temperature_endpoint);
        return;
    }

    chip::app::DataModel::Nullable<int16_t> temperature;
    if (controller->sample_valid) {
        temperature.SetNonNull(static_cast<int16_t>(std::lround(controller->temperature_c * 100.0)));
    }
    const CHIP_ERROR result = server->SetMeasuredValue(temperature);
    if (result != CHIP_NO_ERROR) {
        ESP_LOGE(TAG, "TemperatureMeasurement SetMeasuredValue failed: %" CHIP_ERROR_FORMAT, result.Format());
    }
}

// MeasuredValue używa jednostki 0,1 kPa, czyli 1 hPa. Brak próbki publikuje null.
void publish_pressure(double hpa, esp_err_t read_result)
{
    chip::app::DataModel::Nullable<int16_t> pressure;
    if (read_result == ESP_OK && hpa >= MIN_PRESSURE_HPA && hpa <= MAX_PRESSURE_HPA) {
        pressure.SetNonNull(static_cast<int16_t>(std::lround(hpa)));
    }
    const CHIP_ERROR result = PressureMeasurement::SetMeasuredValue(pressure_endpoint, pressure);
    if (result != CHIP_NO_ERROR) {
        ESP_LOGE(TAG, "PressureMeasurement SetMeasuredValue failed: %" CHIP_ERROR_FORMAT, result.Format());
    }
}

// Raportuje faktyczne ID nadane przez SDK w kolejności rejestracji.
void log_endpoints()
{
    ESP_LOGI(TAG, "LED endpoint %u, temperature endpoint %u, pressure endpoint %u",
             led_endpoint, temperature_endpoint, pressure_endpoint);
}

} // namespace matter_model
