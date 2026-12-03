#include "zigbee_network.h"
#include "app_io.h"
#include "zigbee_endpoints.h"
#include "esp_err.h"
#include "esp_log.h"
#include "esp_zigbee.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

enum { ZIGBEE_CHANNELS_11_TO_26 = 0x07FFF800, KEEP_ALIVE_MS = 3000 };
static const char *TAG = "openroom_zigbee";

/* Zleca operację BDB z kontekstu stosu i raportuje także błąd samego zlecenia. */
static void start_commissioning(ezb_bdb_comm_mode_mask_t mode)
{
    ezb_err_t result = ezb_bdb_start_top_level_commissioning(mode);
    if (result != EZB_ERR_NONE) {
        ESP_LOGE(TAG, "Cannot start commissioning mode 0x%x: 0x%x",
                 (unsigned)mode, (unsigned)result);
    }
}

/* Śledzi start i przyłączenie. Po nieudanej próbie użytkownik może otworzyć
 * Permit join i ponowić próbę przez zwykły reset płytki. */
static bool handle_zigbee_signal(const ezb_app_signal_t *signal)
{
    ezb_app_signal_type_t type = ezb_app_signal_get_type(signal);

    switch (type) {
    case EZB_ZDO_SIGNAL_SKIP_STARTUP:
        start_commissioning(EZB_BDB_MODE_INITIALIZATION);
        break;
    case EZB_BDB_SIGNAL_DEVICE_FIRST_START:
    case EZB_BDB_SIGNAL_DEVICE_REBOOT: {
        const ezb_bdb_comm_status_t *status = ezb_app_signal_get_params(signal);
        if (*status != EZB_BDB_STATUS_SUCCESS) {
            ESP_LOGW(TAG, "Initialization or rejoin failed: 0x%x", (unsigned)*status);
        } else if (ezb_bdb_is_factory_new()) {
            ESP_LOGI(TAG, "Factory-new device: starting network steering");
            start_commissioning(EZB_BDB_MODE_NETWORK_STEERING);
        } else {
            ESP_LOGI(TAG, "Saved network restored, channel %u, short address 0x%04x",
                     (unsigned)ezb_nwk_get_current_channel(),
                     (unsigned)ezb_nwk_get_short_address());
        }
        break;
    }
    case EZB_BDB_SIGNAL_STEERING: {
        const ezb_bdb_comm_status_t *status = ezb_app_signal_get_params(signal);
        if (*status == EZB_BDB_STATUS_SUCCESS) {
            ESP_LOGI(TAG, "Joined Zigbee network, channel %u, short address 0x%04x",
                     (unsigned)ezb_nwk_get_current_channel(),
                     (unsigned)ezb_nwk_get_short_address());
        } else {
            ESP_LOGW(TAG, "Joining failed: 0x%x. Open Permit join and reset the board.",
                     (unsigned)*status);
        }
        break;
    }
    default:
        ESP_LOGD(TAG, "Zigbee signal: %s", ezb_app_signal_to_string(type));
        break;
    }
    return true;
}
/* Uruchamia natywne radio C6 jako End Device i oddaje zadanie pętli stosu. */
static void zigbee_task(void *arg)
{
    (void)arg;
    esp_zigbee_config_t config = {
        .device_config = {
            .device_type = EZB_NWK_DEVICE_TYPE_END_DEVICE,
            .zed_config = {
                .ed_timeout = EZB_NWK_ED_TIMEOUT_64MIN,
                .keep_alive = KEEP_ALIVE_MS,
            },
        },
        .platform_config = {
            .storage_partition_name = "nvs",
            .radio_config = { .radio_mode = ESP_ZIGBEE_RADIO_MODE_NATIVE },
        },
    };

    ESP_ERROR_CHECK(esp_zigbee_init(&config));
    ezb_nwk_set_rx_on_when_idle(true);
    ESP_ERROR_CHECK(ezb_bdb_set_primary_channel_set(ZIGBEE_CHANNELS_11_TO_26));
    ESP_ERROR_CHECK(ezb_app_signal_add_handler(handle_zigbee_signal));
    zigbee_endpoints_register();
    ESP_LOGI(TAG, "OpenRoom-ZB: LED endpoint %u, temperature endpoint %u, pressure endpoint %u",
             ZIGBEE_LIGHT_ENDPOINT, ZIGBEE_TEMPERATURE_ENDPOINT, ZIGBEE_PRESSURE_ENDPOINT);
    ESP_ERROR_CHECK(esp_zigbee_start(false));
    app_io_start_tasks();
    esp_zigbee_launch_mainloop();
    ESP_LOGE(TAG, "Zigbee main loop exited");
    esp_zigbee_deinit();
    vTaskDelete(NULL);
}

/* Tworzy jedyne zadanie prowadzące pętlę stosu i procedury dołączania. */
void zigbee_network_start(void)
{
    ESP_ERROR_CHECK(xTaskCreate(zigbee_task, "zigbee", 4096, NULL, 5, NULL)
                    == pdPASS ? ESP_OK : ESP_ERR_NO_MEM);
}
