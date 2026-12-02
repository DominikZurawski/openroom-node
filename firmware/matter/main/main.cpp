#include <cmath>

#include <app/CommandHandler.h>
#include <app/clusters/temperature-measurement-server/TemperatureMeasurementCluster.h>
#include <app/data-model/Decode.h>
#include <app/server/Server.h>
#include <data_model_provider/esp_matter_data_model_provider.h>
#include <data_model_provider/clusters/pressure_measurement/integration.h>
#include <driver/gpio.h>
#include <esp_check.h>
#include <esp_matter.h>
#include <esp_matter_console.h>
#include <esp_timer.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <nvs_flash.h>
#include <platform/ESP32/OpenthreadLauncher.h>

#include "controller.h"
#include "panel.h"

extern "C" {
#include "sensor_labs.h"
}

namespace {

using namespace esp_matter;
namespace OnOff = chip::app::Clusters::OnOff;
namespace TemperatureMeasurement = chip::app::Clusters::TemperatureMeasurement;
namespace PressureMeasurement = chip::app::Clusters::PressureMeasurement;
using chip::Protocols::InteractionModel::Status;

constexpr char TAG[] = "openroom_matter";
constexpr gpio_num_t LED_PIN = GPIO_NUM_10;
constexpr gpio_num_t BUTTON_PIN = GPIO_NUM_11;
constexpr uint64_t BUTTON_DEBOUNCE_US = 40000;
constexpr uint64_t BUTTON_LONG_PRESS_US = 1000000;
constexpr int16_t MIN_PRESSURE_HPA = 260;
constexpr int16_t MAX_PRESSURE_HPA = 1260;

// Po starcie stosu zarówno callbacki, jak i zadania używają jego blokady.
controller_t controller;
uint16_t led_endpoint;
uint16_t temperature_endpoint;
uint16_t pressure_endpoint;

// Najpierw aktualizuje fizyczną LED, potem publikuje stan po decyzji kontrolera.
esp_err_t publish_led()
{
    ESP_RETURN_ON_ERROR(gpio_set_level(LED_PIN, controller.output_on), TAG, "set LED");
    auto value = esp_matter_bool(controller.output_on);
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
    if (controller.sample_valid) {
        temperature.SetNonNull(static_cast<int16_t>(std::lround(controller.temperature_c * 100.0)));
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

// Zmiana atrybutu przez SDK nie może ominąć decyzji kontrolera i zmienić stanu widocznego w HA.
esp_err_t attribute_update(attribute::callback_type_t type, uint16_t endpoint_id,
                           uint32_t cluster_id, uint32_t attribute_id,
                           esp_matter_attr_val_t *value, void *)
{
    if (type == attribute::PRE_UPDATE && endpoint_id == led_endpoint &&
        cluster_id == OnOff::Id && attribute_id == OnOff::Attributes::OnOff::Id &&
        value->val.b != controller.output_on) {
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

    const bool was_valid = controller.sample_valid;
    const bool accepted = controller_command(&controller, ControllerCommand, esp_timer_get_time());
    const esp_err_t output = publish_led();
    if (was_valid != controller.sample_valid) {
        publish_temperature();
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

// Rejestruje lampę, temperaturę i ciśnienie. Dodaje ciśnienie na końcu, aby zachować istniejące ID.
void create_endpoints()
{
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

// Czyta oba czujniki poza blokadą Matter. Jedynie ważność temperatury wpływa na wyjście LED.
void sample_task(void *)
{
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
            lock::ScopedChipStackLock guard(portMAX_DELAY);
            if (result == ESP_OK) {
                controller_sample(&controller, celsius, measured_at, esp_timer_get_time());
            } else {
                controller_fault(&controller);
            }
            ESP_ERROR_CHECK_WITHOUT_ABORT(publish_led());
            publish_temperature();
            publish_pressure(hpa, pressure_result);
        }
        vTaskDelayUntil(&cycle, pdMS_TO_TICKS(2000));
    }
}

// Obsługuje przycisk kontrolera, ważność próbki i panel BOOT/RGB w jednej pętli.
void run_inputs()
{
    bool stable_pressed = gpio_get_level(BUTTON_PIN) == 0;
    bool last_pressed = stable_pressed;
    bool observed_press = false;
    uint64_t changed_at = esp_timer_get_time();
    uint64_t pressed_at = 0;
    for (;;) {
        const uint64_t now = esp_timer_get_time();
        const bool pressed = gpio_get_level(BUTTON_PIN) == 0;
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
            lock::ScopedChipStackLock guard(portMAX_DELAY);
            const bool was_valid = controller.sample_valid;
            const uint64_t event_time = esp_timer_get_time();
            controller_tick(&controller, event_time);
            if (released) {
                const auto button_command = changed_at - pressed_at >= BUTTON_LONG_PRESS_US
                    ? CONTROLLER_USE_AUTO : CONTROLLER_MANUAL_TOGGLE;
                controller_command(&controller, button_command, event_time);
            }
            if (released || was_valid != controller.sample_valid) {
                ESP_ERROR_CHECK_WITHOUT_ABORT(publish_led());
            }
            if (was_valid != controller.sample_valid) {
                publish_temperature();
            }
        }
        panel::poll(esp_timer_get_time());
        vTaskDelay(pdMS_TO_TICKS(20));
    }
}

// Zgłasza przejścia commissioning bez wypisywania kodów ani danych sieci.
void matter_event(const chip::DeviceLayer::ChipDeviceEvent *event, intptr_t)
{
    using namespace chip::DeviceLayer::DeviceEventType;
    if (event->Type == kCommissioningWindowOpened) {
        ESP_LOGI(TAG, "Commissioning window opened");
    } else if (event->Type == kCommissioningComplete) {
        ESP_LOGI(TAG, "Commissioning complete");
    }
}

// Przygotowuje niski stan LED i wejście przycisku z podciąganiem.
void init_gpio()
{
    ESP_ERROR_CHECK(gpio_set_level(LED_PIN, 0));
    gpio_config_t led{};
    led.pin_bit_mask = UINT64_C(1) << LED_PIN;
    led.mode = GPIO_MODE_OUTPUT;
    ESP_ERROR_CHECK(gpio_config(&led));

    gpio_config_t button{};
    button.pin_bit_mask = UINT64_C(1) << BUTTON_PIN;
    button.mode = GPIO_MODE_INPUT;
    button.pull_up_en = GPIO_PULLUP_ENABLE;
    ESP_ERROR_CHECK(gpio_config(&button));
}

} // namespace

// Uruchamia panel BOOT/RGB oraz Matter na natywnym radiu. Zgłasza stan okna dodawania.
extern "C" void app_main()
{
    init_gpio();
    ESP_ERROR_CHECK_WITHOUT_ABORT(panel::init());
    controller_init(&controller);
    ESP_ERROR_CHECK(nvs_flash_init());
    create_endpoints();

    esp_openthread_platform_config_t thread_config = {
        .radio_config = {.radio_mode = RADIO_MODE_NATIVE},
        .host_config = {.host_connection_mode = HOST_CONNECTION_MODE_NONE},
        .port_config = {.storage_partition_name = "nvs", .netif_queue_size = 10, .task_queue_size = 10},
    };
    ESP_ERROR_CHECK(set_openthread_platform_config(&thread_config));
    ESP_ERROR_CHECK(esp_matter::start(matter_event));

    {
        lock::ScopedChipStackLock guard(portMAX_DELAY);
        auto &server = chip::Server::GetInstance();
        ESP_LOGI(TAG, "Commissioning at boot: fabrics=%u, window=%s",
                 static_cast<unsigned>(server.GetFabricTable().FabricCount()),
                 server.GetCommissioningWindowManager().IsCommissioningWindowOpen() ? "open" : "closed");
    }
    ESP_ERROR_CHECK_WITHOUT_ABORT(esp_matter::console::init());
    ESP_LOGI(TAG, "LED endpoint %u, temperature endpoint %u, pressure endpoint %u",
             led_endpoint, temperature_endpoint, pressure_endpoint);
    ESP_ERROR_CHECK(xTaskCreate(sample_task, "openroom_sample", 4096, nullptr, 3, nullptr) == pdPASS
                        ? ESP_OK : ESP_ERR_NO_MEM);
    run_inputs();
}
