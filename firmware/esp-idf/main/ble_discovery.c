#include "ble_discovery.h"

#include "esp_check.h"
#include "host/ble_hs.h"
#include "host/util/util.h"
#include "nimble/nimble_port.h"
#include "nimble/nimble_port_freertos.h"
#include "nvs_flash.h"
#include "services/gap/ble_svc_gap.h"
#include "services/gatt/ble_svc_gatt.h"

static const char *const TAG = "openroom_ble";
static const char DEVICE_NAME[] = "OpenRoom Node";
static uint8_t address_type;

// Canonical UUID: 612b6500-4e0a-43bb-923a-adc378e2c6c4.
static const ble_uuid128_t SERVICE_UUID = BLE_UUID128_INIT(
    0xc4, 0xc6, 0xe2, 0x78, 0xc3, 0xad, 0x3a, 0x92,
    0xbb, 0x43, 0x0a, 0x4e, 0x00, 0x65, 0x2b, 0x61
);

static const struct ble_gatt_svc_def services[] = {
    {
        .type = BLE_GATT_SVC_TYPE_PRIMARY,
        .uuid = &SERVICE_UUID.u,
    },
    {0},
};

static int gap_event(struct ble_gap_event *event, void *arg);

static void start_advertising(void)
{
    const struct ble_hs_adv_fields advertisement = {
        .flags = BLE_HS_ADV_F_DISC_GEN | BLE_HS_ADV_F_BREDR_UNSUP,
        .uuids128 = &SERVICE_UUID,
        .num_uuids128 = 1,
        .uuids128_is_complete = 1,
    };
    const struct ble_hs_adv_fields scan_response = {
        .name = (const uint8_t *)DEVICE_NAME,
        .name_len = sizeof(DEVICE_NAME) - 1,
        .name_is_complete = 1,
    };
    const struct ble_gap_adv_params params = {
        .conn_mode = BLE_GAP_CONN_MODE_UND,
        .disc_mode = BLE_GAP_DISC_MODE_GEN,
    };

    int result = ble_gap_adv_set_fields(&advertisement);
    if (result == 0) {
        result = ble_gap_adv_rsp_set_fields(&scan_response);
    }
    if (result == 0) {
        result = ble_gap_adv_start(address_type, NULL, BLE_HS_FOREVER, &params, gap_event, NULL);
    }
    if (result == 0) {
        ESP_LOGI(TAG, "Advertising as %s", DEVICE_NAME);
    } else {
        ESP_LOGE(TAG, "Advertising failed: NimBLE status %d", result);
    }
}

static int gap_event(struct ble_gap_event *event, void *arg)
{
    (void)arg;
    switch (event->type) {
    case BLE_GAP_EVENT_CONNECT:
        if (event->connect.status == 0) {
            ESP_LOGI(TAG, "Connected");
        } else {
            ESP_LOGW(TAG, "Connection failed: NimBLE status %d", event->connect.status);
            start_advertising();
        }
        break;
    case BLE_GAP_EVENT_DISCONNECT:
        ESP_LOGI(TAG, "Disconnected: NimBLE reason %d", event->disconnect.reason);
        start_advertising();
        break;
    case BLE_GAP_EVENT_ADV_COMPLETE:
        start_advertising();
        break;
    default:
        break;
    }
    return 0;
}

static void host_sync(void)
{
    int result = ble_hs_util_ensure_addr(0);
    if (result == 0) {
        result = ble_hs_id_infer_auto(0, &address_type);
    }
    if (result == 0) {
        start_advertising();
    } else {
        ESP_LOGE(TAG, "BLE identity setup failed: NimBLE status %d", result);
    }
}

static void host_reset(int reason)
{
    ESP_LOGW(TAG, "NimBLE host reset: reason %d", reason);
}

static void host_task(void *arg)
{
    (void)arg;
    nimble_port_run();
    nimble_port_freertos_deinit();
}

esp_err_t ble_discovery_start(void)
{
    ESP_RETURN_ON_ERROR(nvs_flash_init(), TAG, "initialize NVS");
    ESP_RETURN_ON_ERROR(nimble_port_init(), TAG, "initialize NimBLE");

    ble_svc_gap_init();
    ble_svc_gatt_init();

    int result = ble_svc_gap_device_name_set(DEVICE_NAME);
    if (result == 0) {
        result = ble_gatts_count_cfg(services);
    }
    if (result == 0) {
        result = ble_gatts_add_svcs(services);
    }
    if (result != 0) {
        ESP_LOGE(TAG, "GATT registration failed: NimBLE status %d", result);
        nimble_port_deinit();
        return ESP_FAIL;
    }

    ble_hs_cfg.reset_cb = host_reset;
    ble_hs_cfg.sync_cb = host_sync;
    nimble_port_freertos_init(host_task);
    return ESP_OK;
}
