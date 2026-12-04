#include <app/server/Server.h>
#include <esp_check.h>
#include <esp_matter.h>
#include <esp_matter_console.h>
#include <freertos/FreeRTOS.h>
#include <nvs_flash.h>
#include <platform/ESP32/OpenthreadLauncher.h>

#include "app_tasks.h"
#include "board_io.h"
#include "controller.h"
#include "matter_model.h"
#include "panel.h"

namespace {

constexpr char TAG[] = "openroom_matter";
// Stan żyje przez cały czas działania programu. Dostęp serializuje blokada CHIP.
controller_t controller;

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

} // namespace

// Uruchamia panel BOOT/RGB oraz Matter na natywnym radiu. Zgłasza stan okna dodawania.
extern "C" void app_main()
{
    board_io::init();
    ESP_ERROR_CHECK_WITHOUT_ABORT(panel::init());
    controller_init(&controller);
    ESP_ERROR_CHECK(nvs_flash_init());
    matter_model::create_endpoints(controller);

    esp_openthread_platform_config_t thread_config = {
        .radio_config = {.radio_mode = RADIO_MODE_NATIVE},
        .host_config = {.host_connection_mode = HOST_CONNECTION_MODE_NONE},
        .port_config = {.storage_partition_name = "nvs", .netif_queue_size = 10, .task_queue_size = 10},
    };
    ESP_ERROR_CHECK(set_openthread_platform_config(&thread_config));
    ESP_ERROR_CHECK(esp_matter::start(matter_event));

    {
        esp_matter::lock::ScopedChipStackLock guard(portMAX_DELAY);
        auto &server = chip::Server::GetInstance();
        ESP_LOGI(TAG, "Commissioning at boot: fabrics=%u, window=%s",
                 static_cast<unsigned>(server.GetFabricTable().FabricCount()),
                 server.GetCommissioningWindowManager().IsCommissioningWindowOpen() ? "open" : "closed");
    }
    ESP_ERROR_CHECK_WITHOUT_ABORT(esp_matter::console::init());
    matter_model::log_endpoints();
    app_tasks::start_sampling(controller);
    app_tasks::run(controller);
}
