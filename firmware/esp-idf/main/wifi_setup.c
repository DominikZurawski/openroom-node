#include "wifi_setup.h"

#include <stdatomic.h>

#include "ble_status_led.h"
#include "esp_check.h"
#include "esp_event.h"
#include "esp_netif.h"
#include "esp_random.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/event_groups.h"
#include "freertos/task.h"
#include "local_controller.h"
#include "mqtt_link.h"
#include "nvs_flash.h"
#include "wifi_provisioning/manager.h"
#include "wifi_provisioning/scheme_ble.h"

static const char *const TAG = "wifi_setup";
static const char SETTINGS[] = "openroom_wifi";
static const char ACCEPTED[] = "accepted";
static const char WIFI_BACKUP[] = "wifi_backup_v1";
static const char RESET_PENDING[] = "reset_pending";
static const char KEYS_PARTITION[] = "prov_keys";
static char salt[16];
static char verifier[384];
static wifi_prov_security2_params_t security;
static atomic_bool ip_ready;

enum {
    PROVISIONING_ENDED = BIT0,
    PROVISIONING_WINDOW_MS = 300000,
    WIFI_RETRY_INITIAL_MS = 1000,
    WIFI_RETRY_MAX_MS = 30000,
    WIFI_RETRY_JITTER_MS = 250,
    RECONFIGURE_HOLD_MS = 3000,
    FACTORY_RESET_HOLD_MS = 8000,
    FACTORY_CONFIRM_MS = 5000,
    BUTTON_POLL_MS = 50,
};

/** @brief Kontekst callbacku. Zmiana sieci ma kopię poprzednich ustawień do zatwierdzenia. */
typedef struct {
    EventGroupHandle_t events;
    bool reconfigure;
} provisioning_context_t;

/** @brief Akcja serwisowa rozpoznawana wyłącznie podczas startu płytki. */
typedef enum {
    BOOT_NORMAL,
    BOOT_RECONFIGURE,
    BOOT_FACTORY_RESET,
} boot_action_t;

/** @brief Powiadomienia przekazywane do zadania ponawiania połączenia. */
typedef enum {
    WIFI_RETRY_CONNECT = 1,
    WIFI_RETRY_DISCONNECTED,
    WIFI_RETRY_GOT_IP,
} wifi_retry_event_t;

/** @brief Odczytuje znacznik pierwszego potwierdzonego połączenia z trwałej pamięci. */
static esp_err_t read_accepted(bool *accepted)
{
    nvs_handle_t handle;
    esp_err_t result = nvs_open(SETTINGS, NVS_READONLY, &handle);
    uint8_t value = 0;
    if (result == ESP_OK) {
        result = nvs_get_u8(handle, ACCEPTED, &value);
        nvs_close(handle);
    }
    *accepted = result == ESP_OK && value == 1;
    return result == ESP_ERR_NVS_NOT_FOUND ? ESP_OK : result;
}

/** @brief Zatwierdza zapis Wi-Fi dopiero po zdarzeniu sukcesu menedżera. */
static esp_err_t save_accepted(void)
{
    nvs_handle_t handle;
    ESP_RETURN_ON_ERROR(nvs_open(SETTINGS, NVS_READWRITE, &handle), TAG, "open Wi-Fi state");
    esp_err_t result = nvs_set_u8(handle, ACCEPTED, 1);
    if (result == ESP_OK) {
        result = nvs_commit(handle);
    }
    nvs_close(handle);
    return result;
}

/** @brief Zapisuje poprzednią konfigurację przed uruchomieniem menedżera provisioningu. */
static esp_err_t save_wifi_backup(void)
{
    wifi_config_t config = {0};
    ESP_RETURN_ON_ERROR(esp_wifi_get_config(WIFI_IF_STA, &config), TAG, "read previous Wi-Fi");
    ESP_RETURN_ON_FALSE(config.sta.ssid[0] != 0, ESP_ERR_INVALID_STATE, TAG, "missing previous Wi-Fi");
    nvs_handle_t handle;
    ESP_RETURN_ON_ERROR(nvs_open(SETTINGS, NVS_READWRITE, &handle), TAG, "open Wi-Fi backup");
    esp_err_t result = nvs_set_blob(handle, WIFI_BACKUP, &config, sizeof(config));
    if (result == ESP_OK) {
        result = nvs_commit(handle);
    }
    nvs_close(handle);
    return result;
}

/** @brief Usuwa kopię dopiero po sukcesie nowego Wi-Fi lub trwałym przywróceniu poprzedniego. */
static esp_err_t clear_wifi_backup(void)
{
    nvs_handle_t handle;
    ESP_RETURN_ON_ERROR(nvs_open(SETTINGS, NVS_READWRITE, &handle), TAG, "open Wi-Fi backup");
    esp_err_t result = nvs_erase_key(handle, WIFI_BACKUP);
    if (result == ESP_OK) {
        result = nvs_commit(handle);
    }
    nvs_close(handle);
    return result;
}

/** @brief Jeśli pozostała kopia, zapisuje poprzednie Wi-Fi do pamięci przed startem stacji. */
static esp_err_t restore_wifi_backup(void)
{
    nvs_handle_t handle;
    esp_err_t result = nvs_open(SETTINGS, NVS_READONLY, &handle);
    if (result == ESP_ERR_NVS_NOT_FOUND) {
        return ESP_OK;
    }
    ESP_RETURN_ON_ERROR(result, TAG, "open Wi-Fi backup");
    wifi_config_t config;
    size_t length = sizeof(config);
    result = nvs_get_blob(handle, WIFI_BACKUP, &config, &length);
    nvs_close(handle);
    if (result == ESP_ERR_NVS_NOT_FOUND) {
        return ESP_OK;
    }
    ESP_RETURN_ON_ERROR(result, TAG, "read Wi-Fi backup");
    ESP_RETURN_ON_FALSE(length == sizeof(config) && config.sta.ssid[0] != 0,
                        ESP_ERR_INVALID_SIZE, TAG, "invalid Wi-Fi backup");
    ESP_RETURN_ON_ERROR(esp_wifi_stop(), TAG, "stop Wi-Fi before restoring settings");
    ESP_RETURN_ON_ERROR(esp_wifi_set_storage(WIFI_STORAGE_FLASH), TAG, "select flash storage");
    ESP_RETURN_ON_ERROR(esp_wifi_set_config(WIFI_IF_STA, &config), TAG, "restore previous Wi-Fi");
    ESP_RETURN_ON_ERROR(clear_wifi_backup(), TAG, "close Wi-Fi backup");
    ESP_LOGI(TAG, "Previous Wi-Fi configuration restored");
    return ESP_OK;
}

/** @brief Rozróżnia zmianę sieci od dwustopniowego potwierdzenia kasowania ustawień. */
static boot_action_t read_boot_action(void)
{
    for (unsigned elapsed = 0; elapsed < FACTORY_RESET_HOLD_MS; elapsed += BUTTON_POLL_MS) {
        if (!local_controller_button_pressed()) {
            return elapsed >= RECONFIGURE_HOLD_MS ? BOOT_RECONFIGURE : BOOT_NORMAL;
        }
        if (elapsed == RECONFIGURE_HOLD_MS) {
            ESP_LOGI(TAG, "Release the user button for Wi-Fi reconfiguration");
        }
        vTaskDelay(pdMS_TO_TICKS(BUTTON_POLL_MS));
    }
    if (!local_controller_button_pressed()) {
        return BOOT_RECONFIGURE;
    }

    ESP_LOGW(TAG, "Factory reset armed: release, then press again within 5 seconds");
    ble_status_led_set(BLE_LED_ERROR);
    bool released = false;
    for (unsigned elapsed = 0; elapsed < FACTORY_CONFIRM_MS; elapsed += BUTTON_POLL_MS) {
        const bool pressed = local_controller_button_pressed();
        if (released && pressed) {
            vTaskDelay(pdMS_TO_TICKS(BUTTON_POLL_MS));
            if (local_controller_button_pressed()) {
                return BOOT_FACTORY_RESET;
            }
        } else if (!pressed) {
            released = true;
        }
        vTaskDelay(pdMS_TO_TICKS(BUTTON_POLL_MS));
    }
    ESP_LOGI(TAG, "Factory reset cancelled");
    return BOOT_NORMAL;
}

/** @brief Utrwala zamiar kasowania ustawień Wi-Fi i MQTT, także po utracie zasilania. */
static esp_err_t apply_factory_reset(bool requested)
{
    nvs_handle_t handle;
    esp_err_t result = nvs_open(SETTINGS, requested ? NVS_READWRITE : NVS_READONLY, &handle);
    if (!requested && result == ESP_ERR_NVS_NOT_FOUND) {
        return ESP_OK;
    }
    ESP_RETURN_ON_ERROR(result, TAG, "open factory reset state");
    if (requested) {
        result = nvs_set_u8(handle, RESET_PENDING, 1);
        if (result == ESP_OK) {
            result = nvs_commit(handle);
        }
    } else {
        uint8_t pending;
        result = nvs_get_u8(handle, RESET_PENDING, &pending);
        if (result == ESP_OK && pending != 1) {
            result = ESP_ERR_INVALID_STATE;
        }
    }
    nvs_close(handle);
    if (!requested && result == ESP_ERR_NVS_NOT_FOUND) {
        return ESP_OK;
    }
    ESP_RETURN_ON_ERROR(result, TAG, "read or reserve factory reset");
    ESP_RETURN_ON_ERROR(wifi_prov_mgr_reset_provisioning(), TAG, "erase Wi-Fi settings");
    ESP_RETURN_ON_ERROR(nvs_open(SETTINGS, NVS_READWRITE, &handle), TAG, "open network settings");
    result = nvs_erase_key(handle, ACCEPTED);
    if (result == ESP_OK || result == ESP_ERR_NVS_NOT_FOUND) {
        result = nvs_erase_key(handle, WIFI_BACKUP);
    }
    if (result == ESP_OK || result == ESP_ERR_NVS_NOT_FOUND) {
        result = nvs_erase_key(handle, MQTT_CONFIG_KEY);
    }
    if (result == ESP_OK || result == ESP_ERR_NVS_NOT_FOUND) {
        result = nvs_commit(handle);
    }
    if (result == ESP_OK) {
        result = nvs_erase_key(handle, RESET_PENDING);
    }
    if (result == ESP_OK) {
        result = nvs_commit(handle);
    }
    nvs_close(handle);
    if (result == ESP_OK) {
        ESP_LOGI(TAG, "Factory reset complete: Wi-Fi settings cleared");
    }
    return result;
}

/** @brief Odczytuje materiał SRP z osobnej partycji. Bufory są ważne przez całą sesję. */
static esp_err_t load_identity(void)
{
    ESP_RETURN_ON_ERROR(nvs_flash_init_partition(KEYS_PARTITION), TAG, "initialize provisioning identity");
    nvs_handle_t handle;
    ESP_RETURN_ON_ERROR(nvs_open_from_partition(KEYS_PARTITION, "install", NVS_READONLY, &handle),
                        TAG, "open provisioning identity");
    size_t salt_length = sizeof(salt);
    size_t verifier_length = sizeof(verifier);
    esp_err_t result = nvs_get_blob(handle, "salt", salt, &salt_length);
    if (result == ESP_OK) {
        result = nvs_get_blob(handle, "verifier", verifier, &verifier_length);
    }
    nvs_close(handle);
    if (result != ESP_OK) {
        return result;
    }
    if (salt_length != sizeof(salt) || verifier_length != sizeof(verifier)) {
        return ESP_ERR_INVALID_SIZE;
    }

    security = (wifi_prov_security2_params_t){
        .salt = salt,
        .salt_len = salt_length,
        .verifier = verifier,
        .verifier_len = verifier_length,
    };
    return ESP_OK;
}

/** @brief Zapisuje konfigurację MQTT po połączeniu Wi-Fi i sygnalizuje zamknięcie BLE. */
static void provisioning_event(void *context, esp_event_base_t base, int32_t id, void *data)
{
    provisioning_context_t *provisioning = context;
    (void)base;
    (void)data;
    if (id == WIFI_PROV_START) {
        ble_status_led_set(BLE_LED_ADVERTISING);
    } else if (id == WIFI_PROV_CRED_RECV) {
        ble_status_led_set(BLE_LED_CONNECTED);
    } else if (id == WIFI_PROV_CRED_FAIL) {
        const esp_err_t result = wifi_prov_mgr_reset_sm_state_on_failure();
        ble_status_led_set(result == ESP_OK ? BLE_LED_ADVERTISING : BLE_LED_ERROR);
        ESP_LOGW(TAG, "Wi-Fi credentials rejected, retry setup: %s", esp_err_to_name(result));
    } else if (id == WIFI_PROV_CRED_SUCCESS) {
        esp_err_t result = mqtt_config_commit();
        if (result == ESP_OK) {
            result = provisioning->reconfigure ? clear_wifi_backup() : save_accepted();
        }
        if (result == ESP_OK) {
            ESP_LOGI(TAG, "Wi-Fi setup accepted");
        } else {
            ESP_LOGE(TAG, "Could not save setup result: %s", esp_err_to_name(result));
        }
    } else if (id == WIFI_PROV_END) {
        xEventGroupSetBits(provisioning->events, PROVISIONING_ENDED);
    }
}

/** @brief Zapamiętuje gotowość IP i włącza zieloną RGB po uzyskaniu adresu. */
static void ip_event(void *context, esp_event_base_t base, int32_t id, void *data)
{
    (void)context;
    (void)data;
    if (base == WIFI_EVENT) {
        if (id == WIFI_EVENT_STA_DISCONNECTED || id == WIFI_EVENT_STA_STOP) {
            atomic_store(&ip_ready, false);
        }
        return;
    }
    if (id == IP_EVENT_STA_LOST_IP) {
        atomic_store(&ip_ready, false);
        return;
    }
    atomic_store(&ip_ready, true);
    ble_status_led_set(BLE_LED_SECURE);
    ESP_LOGI(TAG, "Wi-Fi got IP");
}

/** @brief Udostępnia zadaniu MQTT aktualny stan IP bez odpytywania sterownika radiowego. */
bool wifi_setup_has_ip(void)
{
    return atomic_load(&ip_ready);
}

/** @brief Przekazuje ostatnią zmianę stanu do zadania Wi-Fi i loguje kod rozłączenia. */
static void retry_event(void *context, esp_event_base_t base, int32_t id, void *data)
{
    wifi_retry_event_t state = WIFI_RETRY_GOT_IP;
    if (base == WIFI_EVENT && id == WIFI_EVENT_STA_DISCONNECTED) {
        const wifi_event_sta_disconnected_t *event = data;
        ESP_LOGW(TAG, "Wi-Fi disconnected: reason=%u", (unsigned)event->reason);
        state = WIFI_RETRY_DISCONNECTED;
    }
    xTaskNotify((TaskHandle_t)context, state, eSetValueWithOverwrite);
}

/** @brief Ponawia połączenie poza pętlą zdarzeń i sygnalizuje próbę oraz oczekiwanie. */
static void wifi_retry_task(void *context)
{
    (void)context;
    uint32_t backoff_ms = WIFI_RETRY_INITIAL_MS;
    TickType_t wait_ticks = portMAX_DELAY;

    for (;;) {
        uint32_t event;
        if (xTaskNotifyWait(0, 0, &event, wait_ticks) == pdTRUE) {
            if (event == WIFI_RETRY_GOT_IP) {
                backoff_ms = WIFI_RETRY_INITIAL_MS;
                wait_ticks = portMAX_DELAY;
                continue;
            }
            if (event == WIFI_RETRY_DISCONNECTED) {
                const uint32_t delay_ms = backoff_ms + esp_random() % (WIFI_RETRY_JITTER_MS + 1);
                ble_status_led_set(BLE_LED_WIFI_RETRY);
                ESP_LOGI(TAG, "Wi-Fi retry in %u ms", (unsigned)delay_ms);
                wait_ticks = pdMS_TO_TICKS(delay_ms);
                backoff_ms *= 2;
                if (backoff_ms > WIFI_RETRY_MAX_MS) {
                    backoff_ms = WIFI_RETRY_MAX_MS;
                }
                continue;
            }
        }

        ble_status_led_set(BLE_LED_CONNECTED);
        ESP_LOGI(TAG, "Wi-Fi connection attempt");
        const esp_err_t result = esp_wifi_connect();
        wait_ticks = portMAX_DELAY;
        if (result != ESP_OK) {
            ESP_LOGW(TAG, "Could not start Wi-Fi connection: %s", esp_err_to_name(result));
            xTaskNotify(xTaskGetCurrentTaskHandle(), WIFI_RETRY_DISCONNECTED, eSetValueWithoutOverwrite);
        }
    }
}

/** @brief Włącza reconnect po zatwierdzeniu konfiguracji, po zakończeniu zarządzania przez BLE. */
static esp_err_t start_wifi_retry(void)
{
    TaskHandle_t task;
    ESP_RETURN_ON_FALSE(xTaskCreate(wifi_retry_task, "wifi_retry", 3072, NULL, 4, &task) == pdPASS,
                        ESP_ERR_NO_MEM, TAG, "create Wi-Fi retry task");

    esp_event_handler_instance_t ip_handler;
    esp_err_t result = esp_event_handler_instance_register(
        IP_EVENT, IP_EVENT_STA_GOT_IP, retry_event, task, &ip_handler);
    if (result != ESP_OK) {
        vTaskDelete(task);
        return result;
    }
    result = esp_event_handler_register(WIFI_EVENT, WIFI_EVENT_STA_DISCONNECTED, retry_event, task);
    if (result != ESP_OK) {
        esp_event_handler_instance_unregister(IP_EVENT, IP_EVENT_STA_GOT_IP, ip_handler);
        vTaskDelete(task);
        return result;
    }
    wifi_ap_record_t access_point;
    if (esp_wifi_sta_get_ap_info(&access_point) != ESP_OK) {
        xTaskNotify(task, WIFI_RETRY_CONNECT, eSetValueWithoutOverwrite);
    }
    return ESP_OK;
}

/** @brief Otwiera Security 2 z dodatkowym endpointem MQTT, do końca konfiguracji lub limitu czasu. */
static esp_err_t run_provisioning(bool reconfigure)
{
    ESP_RETURN_ON_ERROR(load_identity(), TAG, "provisioning identity unavailable");
    const wifi_prov_mgr_config_t config = {
        .scheme = wifi_prov_scheme_ble,
        .scheme_event_handler = WIFI_PROV_EVENT_HANDLER_NONE,
    };
    ESP_RETURN_ON_ERROR(wifi_prov_mgr_init(config), TAG, "initialize provisioning");
    esp_err_t result = wifi_prov_mgr_endpoint_create("custom-data");
    if (result != ESP_OK) {
        wifi_prov_mgr_deinit();
        return result;
    }

    provisioning_context_t provisioning = {
        .events = xEventGroupCreate(),
        .reconfigure = reconfigure,
    };
    if (provisioning.events == NULL) {
        wifi_prov_mgr_deinit();
        return ESP_ERR_NO_MEM;
    }

    esp_event_handler_instance_t handler;
    result = esp_event_handler_instance_register(
        WIFI_PROV_EVENT, ESP_EVENT_ANY_ID, provisioning_event, &provisioning, &handler);
    if (result == ESP_OK) {
        result = wifi_prov_mgr_start_provisioning(WIFI_PROV_SECURITY_2, &security,
                                                "OpenRoom Setup", NULL);
        if (result == ESP_OK) {
            result = wifi_prov_mgr_endpoint_register("custom-data", mqtt_config_receive, NULL);
            if (result != ESP_OK) {
                wifi_prov_mgr_stop_provisioning();
                xEventGroupWaitBits(provisioning.events, PROVISIONING_ENDED, pdFALSE, pdTRUE, portMAX_DELAY);
            } else {
                ESP_LOGI(TAG, "BLE provisioning open (Security 2)");
                const EventBits_t ended = xEventGroupWaitBits(
                    provisioning.events, PROVISIONING_ENDED, pdFALSE, pdTRUE,
                    pdMS_TO_TICKS(PROVISIONING_WINDOW_MS));
                if ((ended & PROVISIONING_ENDED) == 0) {
                    ESP_LOGI(TAG, "Provisioning window expired");
                    wifi_prov_mgr_stop_provisioning();
                    xEventGroupWaitBits(provisioning.events, PROVISIONING_ENDED, pdFALSE, pdTRUE, portMAX_DELAY);
                }
            }
            ESP_LOGI(TAG, "BLE provisioning closed");
        }
        esp_event_handler_instance_unregister(WIFI_PROV_EVENT, ESP_EVENT_ANY_ID, handler);
    }
    wifi_prov_mgr_deinit();
    mqtt_config_discard();
    vEventGroupDelete(provisioning.events);
    return result;
}

/** @brief Rejestruje zdarzenia IP i uruchamia reconnect Wi-Fi przed startem MQTT. */
esp_err_t wifi_setup_start(void)
{
    ESP_RETURN_ON_ERROR(nvs_flash_init(), TAG, "initialize NVS");
    ESP_RETURN_ON_ERROR(esp_netif_init(), TAG, "initialize network interface");
    ESP_RETURN_ON_ERROR(esp_event_loop_create_default(), TAG, "initialize event loop");
    ESP_RETURN_ON_FALSE(esp_netif_create_default_wifi_sta(), ESP_ERR_NO_MEM, TAG, "create Wi-Fi STA");
    const wifi_init_config_t config = WIFI_INIT_CONFIG_DEFAULT();
    ESP_RETURN_ON_ERROR(esp_wifi_init(&config), TAG, "initialize Wi-Fi");
    ESP_RETURN_ON_ERROR(esp_event_handler_register(IP_EVENT, IP_EVENT_STA_GOT_IP, ip_event, NULL),
                        TAG, "register IP event");
    ESP_RETURN_ON_ERROR(esp_event_handler_register(IP_EVENT, IP_EVENT_STA_LOST_IP, ip_event, NULL),
                        TAG, "register lost IP event");
    ESP_RETURN_ON_ERROR(esp_event_handler_register(WIFI_EVENT, ESP_EVENT_ANY_ID, ip_event, NULL),
                        TAG, "register Wi-Fi IP loss events");

    const boot_action_t action = read_boot_action();
    ESP_RETURN_ON_ERROR(apply_factory_reset(action == BOOT_FACTORY_RESET),
                        TAG, "complete factory reset");
    ESP_RETURN_ON_ERROR(esp_wifi_set_mode(WIFI_MODE_STA), TAG, "select station mode after reset check");
    bool accepted;
    ESP_RETURN_ON_ERROR(read_accepted(&accepted), TAG, "read Wi-Fi state");
    if (!accepted) {
        ESP_RETURN_ON_ERROR(run_provisioning(false), TAG, "run provisioning");
        ESP_RETURN_ON_ERROR(read_accepted(&accepted), TAG, "read provisioning result");
        if (!accepted) {
            ble_status_led_set(BLE_LED_ERROR);
            return ESP_OK;
        }
        ESP_RETURN_ON_ERROR(start_wifi_retry(), TAG, "start Wi-Fi retry");
        return mqtt_link_start();
    }
    ESP_RETURN_ON_ERROR(restore_wifi_backup(), TAG, "recover interrupted Wi-Fi setup");
    if (action == BOOT_RECONFIGURE) {
        ESP_RETURN_ON_ERROR(save_wifi_backup(), TAG, "preserve previous Wi-Fi");
        ESP_LOGI(TAG, "Wi-Fi reconfiguration requested");
        const esp_err_t setup = run_provisioning(true);
        if (setup != ESP_OK) {
            ESP_LOGW(TAG, "Reconfiguration could not run: %s", esp_err_to_name(setup));
        }
        ESP_RETURN_ON_ERROR(restore_wifi_backup(), TAG, "recover previous Wi-Fi after setup");
    }
    ESP_RETURN_ON_ERROR(esp_wifi_start(), TAG, "start Wi-Fi");
    ESP_RETURN_ON_ERROR(start_wifi_retry(), TAG, "start Wi-Fi retry");
    return mqtt_link_start();
}
