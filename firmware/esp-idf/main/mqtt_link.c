#include "mqtt_link.h"

#include <stdlib.h>
#include <stdio.h>
#include <stdatomic.h>
#include <string.h>
#include <time.h>

#include "esp_check.h"
#include "esp_netif.h"
#include "esp_netif_sntp.h"
#include "esp_random.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include "local_controller.h"
#include "mbedtls/x509_crt.h"
#include "mqtt_client.h"
#include "mqtt5_client.h"
#include "nvs.h"
#include "wifi_setup.h"

static const char *const TAG = "mqtt_link";
static const char SETTINGS[] = "openroom_wifi";
static const char STATUS_TOPIC[] = "lab/openroom/status";
static const char COMMAND_TOPIC[] = "lab/openroom/cmd";
static const char RESULT_TOPIC[] = "lab/openroom/result";
static const char STATE_TOPIC[] = "lab/openroom/state";

enum {
    MQTT_CONFIG_VERSION = 1,
    MQTT_PORT = 8883,
    MAX_CA_BYTES = 1600,
    MIN_CLOCK_YEAR = 2025,
    TELEMETRY_PERIOD_MS = 5000,
    COMMAND_TIMEOUT_MS = 3000,
    MQTT_RETRY_INITIAL_MS = 1000,
    MQTT_RETRY_MAX_MS = 30000,
    MQTT_RETRY_JITTER_MS = 250,
    MQTT_KEEPALIVE_S = 15,
};

/** @brief Rekord NVS zawierający adres, dane logowania i publiczny certyfikat CA w DER. */
typedef struct {
    uint16_t version;
    uint16_t ca_length;
    char host[16];
    char username[32];
    char password[64];
    uint8_t ca[MAX_CA_BYTES];
} mqtt_settings_t;

/** @brief Stan odbioru jednej konfiguracji w ramach sesji BLE. */
static struct {
    uint8_t bytes[sizeof(mqtt_settings_t)];
    size_t used;
    uint32_t session;
    bool receiving;
    bool complete;
    mqtt_settings_t settings;
} incoming;
static mqtt_settings_t active;

/** @brief Przekazuje zweryfikowane żądanie MQTT wraz z sesją i ID do zadania sieciowego. */
typedef struct {
    uint32_t session;
    uint8_t id;
    controller_command_t action;
} mqtt_command_t;

static QueueHandle_t commands;
static atomic_uint connection_session;
static atomic_uint disconnect_sequence;
static uint32_t session_sequence;
static int availability_message = -1;

/** @brief Sprawdza pola rekordu, w tym adres IPv4 przez publiczne API ESP-NETIF i certyfikat CA. */
static bool config_valid(const mqtt_settings_t *settings)
{
    esp_ip4_addr_t address;
    if (settings->version != MQTT_CONFIG_VERSION || settings->ca_length == 0 ||
        settings->ca_length > sizeof(settings->ca) ||
        memchr(settings->host, 0, sizeof(settings->host)) == NULL ||
        esp_netif_str_to_ip4(settings->host, &address) != ESP_OK || address.addr == 0 ||
        settings->username[0] == 0 || memchr(settings->username, 0, sizeof(settings->username)) == NULL ||
        settings->password[0] == 0 || memchr(settings->password, 0, sizeof(settings->password)) == NULL) {
        return false;
    }

    mbedtls_x509_crt cert;
    mbedtls_x509_crt_init(&cert);
    const int result = mbedtls_x509_crt_parse_der(&cert, settings->ca, settings->ca_length);
    const bool valid = result == 0 && mbedtls_x509_crt_get_ca_istrue(&cert) == 1;
    mbedtls_x509_crt_free(&cert);
    return valid;
}

/** @brief Odczytuje jedno pole zakończone NUL i przesuwa wskaźnik na kolejne pole. */
static bool read_field(const uint8_t **data, size_t *remaining, char *output, size_t capacity)
{
    const uint8_t *end = memchr(*data, 0, *remaining);
    if (end == NULL) {
        return false;
    }
    const size_t size = (size_t)(end - *data) + 1;
    if (size > capacity) {
        return false;
    }
    memcpy(output, *data, size);
    *data += size;
    *remaining -= size;
    return true;
}

/** @brief Łączy pola tekstowe i certyfikat z odebranej konfiguracji, zanim trafi ona do NVS. */
static bool finish_config(void)
{
    const uint8_t *data = incoming.bytes;
    size_t remaining = incoming.used;
    mqtt_settings_t *settings = &incoming.settings;
    if (!read_field(&data, &remaining, settings->host, sizeof(settings->host)) ||
        !read_field(&data, &remaining, settings->username, sizeof(settings->username)) ||
        !read_field(&data, &remaining, settings->password, sizeof(settings->password)) ||
        remaining > sizeof(settings->ca)) {
        return false;
    }
    settings->version = MQTT_CONFIG_VERSION;
    settings->ca_length = remaining;
    memcpy(settings->ca, data, remaining);
    return config_valid(settings);
}

/** @brief Odbiera polecenia Begin, Append i Finish oraz zwraca status bez treści konfiguracji. */
esp_err_t mqtt_config_receive(uint32_t session_id, const uint8_t *input, ssize_t length,
                              uint8_t **output, ssize_t *output_length, void *context)
{
    (void)context;
    uint8_t status = 1;
    if (length == 1 && input[0] == 0) {
        mqtt_config_discard();
        incoming.session = session_id;
        incoming.receiving = true;
        status = 0;
    } else if (length > 0 && incoming.receiving && session_id == incoming.session) {
        const size_t fragment = (size_t)length - 1;
        if (input[0] == 1 && fragment != 0 && fragment <= sizeof(incoming.bytes) - incoming.used) {
            memcpy(incoming.bytes + incoming.used, input + 1, fragment);
            incoming.used += fragment;
            status = 0;
        } else if (input[0] == 2 && length == 1 && finish_config()) {
            incoming.receiving = false;
            incoming.complete = true;
            status = 0;
        } else {
            mqtt_config_discard();
        }
    }
    *output = malloc(1);
    if (*output == NULL) {
        return ESP_ERR_NO_MEM;
    }
    **output = status;
    *output_length = 1;
    return ESP_OK;
}

/** @brief Zapisuje tylko kompletny, zwalidowany rekord. Brak danych zachowuje poprzedni rekord. */
esp_err_t mqtt_config_commit(void)
{
    if (!incoming.complete) {
        return ESP_OK;
    }
    nvs_handle_t handle;
    ESP_RETURN_ON_ERROR(nvs_open(SETTINGS, NVS_READWRITE, &handle), TAG, "open MQTT configuration");
    esp_err_t result = nvs_set_blob(handle, MQTT_CONFIG_KEY, &incoming.settings, sizeof(incoming.settings));
    if (result == ESP_OK) {
        result = nvs_commit(handle);
    }
    nvs_close(handle);
    if (result == ESP_OK) {
        ESP_LOGI(TAG, "MQTT configuration saved");
    }
    return result;
}

/** @brief Czyści bufor odbiorczy po zamknięciu provisioningu albo rozpoczęciu nowej konfiguracji. */
void mqtt_config_discard(void)
{
    memset(&incoming, 0, sizeof(incoming));
}

/** @brief Koduje wynik aplikacji na temat odpowiedzi, bez echa treści otrzymanego żądania. */
static void publish_result(esp_mqtt_client_handle_t client, int id, const char *result)
{
    char payload[64];
    if (id < 0) {
        snprintf(payload, sizeof(payload), "{\"id\":null,\"result\":\"%s\"}", result);
    } else {
        snprintf(payload, sizeof(payload), "{\"id\":\"%02X\",\"result\":\"%s\"}", (unsigned)id, result);
    }
    if (esp_mqtt_client_enqueue(client, RESULT_TOPIC, payload, 0, 1, 0, true) < 0) {
        ESP_LOGW(TAG, "could not queue MQTT command result");
    }
}

/** @brief Dekoduje jedną cyfrę ID. Kontrakt MQTT używa wielkich cyfr szesnastkowych. */
static int hex_digit(char digit)
{
    if (digit >= '0' && digit <= '9') {
        return digit - '0';
    }
    return digit >= 'A' && digit <= 'F' ? digit - 'A' + 10 : -1;
}

/** @brief Odrzuca retained i niepełne ramki. Poprawną komendę kopiuje do kolejki bez czekania. */
static void receive_command(esp_mqtt_event_handle_t event)
{
    if (event->current_data_offset != 0 || event->topic_len != (int)(sizeof(COMMAND_TOPIC) - 1) ||
        memcmp(event->topic, COMMAND_TOPIC, sizeof(COMMAND_TOPIC) - 1) != 0) {
        return;
    }
    if (event->retain && event->total_data_len == 0) {
        return; // Pusta wiadomość retained usuwa zapisany temat z brokera.
    }
    if (event->data_len != event->total_data_len || event->data_len < 5 || event->data_len > 7) {
        publish_result(event->client, -1, "invalid_format");
        return;
    }

    const char *const data = event->data;
    const int high = hex_digit(data[0]);
    const int low = hex_digit(data[1]);
    if (high < 0 || low < 0 || data[2] != ' ') {
        publish_result(event->client, -1, "invalid_format");
        return;
    }
    mqtt_command_t command = {
        .session = atomic_load(&connection_session),
        .id = (uint8_t)(high * 16 + low),
    };
    if (event->retain) {
        publish_result(event->client, command.id, "retained");
        return;
    }
    if (event->data_len == 7 && memcmp(data + 3, "AUTO", 4) == 0) {
        command.action = CONTROLLER_USE_AUTO;
    } else if (event->data_len == 6 && memcmp(data + 3, "OFF", 3) == 0) {
        command.action = CONTROLLER_MANUAL_OFF;
    } else if (event->data_len == 5 && memcmp(data + 3, "ON", 2) == 0) {
        command.action = CONTROLLER_MANUAL_ON;
    } else {
        publish_result(event->client, command.id, "invalid_command");
        return;
    }
    if (xQueueSend(commands, &command, 0) != pdPASS) {
        publish_result(event->client, command.id, "busy");
    }
}

/** @brief Subskrybuje komendy i przekazuje zdarzenie rozłączenia do zadania ponawiania. */
static void mqtt_event(void *context, esp_event_base_t base, int32_t id, void *data)
{
    (void)context;
    (void)base;
    const esp_mqtt_event_handle_t event = data;
    if (id == MQTT_EVENT_CONNECTED) {
        if (++session_sequence == 0) {
            ++session_sequence;
        }
        atomic_store(&connection_session, session_sequence);
        ESP_LOGI(TAG, "MQTT connected");
        const esp_mqtt5_subscribe_property_config_t options = {.retain_as_published_flag = true};
        if (esp_mqtt5_client_set_subscribe_property(event->client, &options) != ESP_OK ||
            esp_mqtt_client_subscribe(event->client, COMMAND_TOPIC, 1) < 0) {
            ESP_LOGW(TAG, "could not subscribe to MQTT commands");
        }
        availability_message = esp_mqtt_client_enqueue(event->client, STATUS_TOPIC, "online", 0, 1, 1, true);
        if (availability_message < 0) {
            ESP_LOGW(TAG, "could not queue MQTT availability");
        }
    } else if (id == MQTT_EVENT_DATA) {
        receive_command(event);
    } else if (id == MQTT_EVENT_SUBSCRIBED) {
        ESP_LOGI(TAG, "MQTT command subscription acknowledged");
    } else if (id == MQTT_EVENT_PUBLISHED && event->msg_id == availability_message) {
        availability_message = -1;
        ESP_LOGI(TAG, "MQTT publication acknowledged");
    } else if (id == MQTT_EVENT_DISCONNECTED) {
        atomic_store(&connection_session, 0);
        atomic_fetch_add(&disconnect_sequence, 1);
        ESP_LOGW(TAG, "MQTT disconnected");
    } else if (id == MQTT_EVENT_ERROR && event->error_handle != NULL) {
        ESP_LOGW(TAG, "MQTT connection error: type=%d tls_flags=0x%x broker_code=%d",
                 (int)event->error_handle->error_type,
                 (unsigned)event->error_handle->esp_tls_cert_verify_flags,
                 (int)event->error_handle->connect_return_code);
    }
}

/** @brief Publikuje migawkę kontrolera. Nieważny pomiar jest reprezentowany jako null. */
static void publish_state(esp_mqtt_client_handle_t client, const local_controller_snapshot_t *state)
{
    char temperature[24] = "null";
    if (state->sample_valid) {
        snprintf(temperature, sizeof(temperature), "%.2f", state->temperature_c);
    }
    char payload[96];
    snprintf(payload, sizeof(payload), "{\"mode\":\"%s\",\"led\":%s,\"temperature_c\":%s}",
             state->manual ? "MANUAL" : "AUTO", state->led_on ? "true" : "false", temperature);
    esp_mqtt_client_publish(client, STATE_TOPIC, payload, 0, 0, 1);
}

/** @brief Obsługuje komendy i ponawia MQTT po sygnale gotowości IP od modułu Wi-Fi. */
static void run_mqtt_commands(esp_mqtt_client_handle_t client)
{
    bool used_ids[256] = {0};
    uint32_t session = 0;
    int pending_id = -1;
    TickType_t pending_at = 0;
    TickType_t last_publish = 0;
    unsigned seen_disconnects = 0;
    uint32_t retry_backoff_ms = MQTT_RETRY_INITIAL_MS;
    TickType_t retry_started = 0;
    TickType_t retry_delay = 0;
    const TickType_t period = pdMS_TO_TICKS(TELEMETRY_PERIOD_MS);
    for (;;) {
        mqtt_command_t command;
        const bool received = xQueueReceive(commands, &command, pdMS_TO_TICKS(100)) == pdPASS;
        const unsigned disconnects = atomic_load(&disconnect_sequence);
        const uint32_t current = atomic_load(&connection_session);
        const TickType_t now = xTaskGetTickCount();
        if (session != current) {
            session = current;
            pending_id = -1;
            last_publish = now - period;
            memset(used_ids, 0, sizeof(used_ids));
            if (session != 0) {
                retry_backoff_ms = MQTT_RETRY_INITIAL_MS;
                retry_delay = 0;
                seen_disconnects = disconnects;
            }
        }
        if (session == 0) {
            if (disconnects != seen_disconnects) {
                seen_disconnects = disconnects;
                const uint32_t delay_ms = retry_backoff_ms + esp_random() % (MQTT_RETRY_JITTER_MS + 1);
                retry_started = now;
                retry_delay = pdMS_TO_TICKS(delay_ms);
                ESP_LOGI(TAG, "MQTT retry scheduled in %u ms (requires Wi-Fi IP)", (unsigned)delay_ms);
                retry_backoff_ms *= 2;
                if (retry_backoff_ms > MQTT_RETRY_MAX_MS) {
                    retry_backoff_ms = MQTT_RETRY_MAX_MS;
                }
            }
            if (retry_delay != 0 && now - retry_started >= retry_delay && wifi_setup_has_ip()) {
                const esp_err_t result = esp_mqtt_client_reconnect(client);
                if (result == ESP_OK) {
                    retry_delay = 0;
                    ESP_LOGI(TAG, "MQTT retry requested");
                } else {
                    retry_started = now;
                    retry_delay = pdMS_TO_TICKS(MQTT_RETRY_INITIAL_MS);
                    ESP_LOGW(TAG, "Could not start MQTT retry: %s", esp_err_to_name(result));
                }
            }
            continue;
        }

        const local_controller_snapshot_t state = local_controller_read_snapshot();
        if (pending_id >= 0 && state.result_session == session && state.result_request_id == pending_id) {
            publish_result(client, pending_id, state.result_code == 1 ? "applied" : "no_sample");
            pending_id = -1;
        } else if (pending_id >= 0 && now - pending_at >= pdMS_TO_TICKS(COMMAND_TIMEOUT_MS)) {
            publish_result(client, pending_id, "timeout");
            pending_id = -1;
        }

        if (received && command.session == session) {
            if (used_ids[command.id]) {
                publish_result(client, command.id, "duplicate");
            } else if (pending_id >= 0 ||
                       !local_controller_request_command(command.action, session, command.id)) {
                publish_result(client, command.id, "busy");
            } else {
                used_ids[command.id] = true;
                pending_id = command.id;
                pending_at = now;
            }
        }
        if (now - last_publish >= period) {
            publish_state(client, &state);
            last_publish = xTaskGetTickCount();
        }
    }
}

/** @brief Uruchamia MQTT 5 po sygnale gotowości IP i synchronizacji czasu. */
static void mqtt_start_task(void *context)
{
    (void)context;
    while (!wifi_setup_has_ip()) {
        vTaskDelay(pdMS_TO_TICKS(500));
    }

    const esp_sntp_config_t clock = ESP_NETIF_SNTP_DEFAULT_CONFIG("pool.ntp.org");
    const esp_err_t clock_result = esp_netif_sntp_init(&clock);
    if (clock_result != ESP_OK) {
        ESP_LOGE(TAG, "could not initialize SNTP: %s", esp_err_to_name(clock_result));
        vTaskDelete(NULL);
        return;
    }
    ESP_LOGI(TAG, "Waiting for system time for TLS");
    for (;;) {
        time_t now = time(NULL);
        struct tm utc;
        if (gmtime_r(&now, &utc) != NULL && utc.tm_year + 1900 >= MIN_CLOCK_YEAR) {
            break;
        }
        esp_netif_sntp_sync_wait(pdMS_TO_TICKS(10000));
    }
    ESP_LOGI(TAG, "System time ready for TLS");

    const esp_mqtt_client_config_t config = {
        .broker.address.hostname = active.host,
        .broker.address.port = MQTT_PORT,
        .broker.address.transport = MQTT_TRANSPORT_OVER_SSL,
        .broker.verification.certificate = (const char *)active.ca,
        .broker.verification.certificate_len = active.ca_length,
        .credentials.username = active.username,
        .credentials.authentication.password = active.password,
        .session.protocol_ver = MQTT_PROTOCOL_V_5,
        .session.keepalive = MQTT_KEEPALIVE_S,
        .session.last_will = {.topic = STATUS_TOPIC, .msg = "offline", .qos = 1, .retain = true},
        .outbox.limit = 4096,
        .network.disable_auto_reconnect = true,
    };
    commands = xQueueCreate(8, sizeof(mqtt_command_t));
    if (commands == NULL) {
        ESP_LOGE(TAG, "could not allocate MQTT command queue");
        vTaskDelete(NULL);
        return;
    }
    const esp_mqtt_client_handle_t client = esp_mqtt_client_init(&config);
    if (client == NULL) {
        ESP_LOGE(TAG, "could not allocate MQTT client");
    } else {
        esp_err_t result = esp_mqtt_client_register_event(client, ESP_EVENT_ANY_ID, mqtt_event, NULL);
        if (result == ESP_OK) {
            result = esp_mqtt_client_start(client);
        }
        if (result != ESP_OK) {
            ESP_LOGE(TAG, "could not start MQTT: %s", esp_err_to_name(result));
            esp_mqtt_client_destroy(client);
        } else {
            run_mqtt_commands(client);
        }
    }
    vQueueDelete(commands);
    vTaskDelete(NULL);
}

/** @brief Weryfikuje zapis NVS. Brak lub niepoprawny rekord pozostawia MQTT wyłączone. */
esp_err_t mqtt_link_start(void)
{
    nvs_handle_t handle;
    esp_err_t result = nvs_open(SETTINGS, NVS_READONLY, &handle);
    if (result == ESP_OK) {
        size_t length = sizeof(active);
        result = nvs_get_blob(handle, MQTT_CONFIG_KEY, &active, &length);
        nvs_close(handle);
        if (result == ESP_OK && (length != sizeof(active) || !config_valid(&active))) {
            result = ESP_ERR_INVALID_ARG;
        }
    }
    if (result == ESP_ERR_NVS_NOT_FOUND) {
        ESP_LOGI(TAG, "MQTT setup not configured");
        return ESP_OK;
    }
    ESP_RETURN_ON_ERROR(result, TAG, "read MQTT settings");
    return xTaskCreate(mqtt_start_task, "mqtt_init", 4096, NULL, 4, NULL) == pdPASS
        ? ESP_OK : ESP_ERR_NO_MEM;
}
