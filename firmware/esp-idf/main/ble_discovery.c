#include "ble_discovery.h"
#include "ble_status_led.h"

#include <math.h>
#include <string.h>

#include "esp_check.h"
#include "host/ble_hs.h"
#include "host/ble_store.h"
#include "host/util/util.h"
#include "local_controller.h"
#include "nimble/nimble_port.h"
#include "nimble/nimble_port_freertos.h"
#include "nvs_flash.h"
#include "os/os_mbuf.h"
#include "services/gap/ble_svc_gap.h"
#include "services/gatt/ble_svc_gatt.h"

static const char *const TAG = "openroom_ble";
static const char DEVICE_NAME[] = "OpenRoom Node";
static uint8_t address_type;
static uint32_t connection_session;
static bool bond_recovery_armed;
static struct ble_npl_callout notify_timer;
static uint16_t temperature_value_handle;
static uint16_t state_value_handle;
static uint16_t notify_conn_handle;
static bool temperature_subscribed;
static bool state_subscribed;
static uint8_t last_temperature[3];
static uint8_t last_state[5];

enum {
    ATT_INVALID_VALUE = 0x80,
    ATT_EVENT_QUEUE_FULL = 0x81,
};

/** @brief Funkcja SDK inicjalizująca magazyn kluczy parowania NimBLE. */
void ble_store_config_init(void);

// UUID w zapisie używanym przez telefon: 612b6500-4e0a-43bb-923a-adc378e2c6c4.
// Makro NimBLE oczekuje bajtów od najmniej znaczącego.
static const ble_uuid128_t SERVICE_UUID = BLE_UUID128_INIT(
    0xc4, 0xc6, 0xe2, 0x78, 0xc3, 0xad, 0x3a, 0x92,
    0xbb, 0x43, 0x0a, 0x4e, 0x00, 0x65, 0x2b, 0x61
);

static const ble_uuid128_t TEMPERATURE_UUID = BLE_UUID128_INIT(
    0xc4, 0xc6, 0xe2, 0x78, 0xc3, 0xad, 0x3a, 0x92,
    0xbb, 0x43, 0x0a, 0x4e, 0x01, 0x65, 0x2b, 0x61
);

static const ble_uuid128_t STATE_UUID = BLE_UUID128_INIT(
    0xc4, 0xc6, 0xe2, 0x78, 0xc3, 0xad, 0x3a, 0x92,
    0xbb, 0x43, 0x0a, 0x4e, 0x02, 0x65, 0x2b, 0x61
);

static const ble_uuid128_t THRESHOLDS_UUID = BLE_UUID128_INIT(
    0xc4, 0xc6, 0xe2, 0x78, 0xc3, 0xad, 0x3a, 0x92,
    0xbb, 0x43, 0x0a, 0x4e, 0x03, 0x65, 0x2b, 0x61
);

static const ble_uuid128_t COMMAND_UUID = BLE_UUID128_INIT(
    0xc4, 0xc6, 0xe2, 0x78, 0xc3, 0xad, 0x3a, 0x92,
    0xbb, 0x43, 0x0a, 0x4e, 0x04, 0x65, 0x2b, 0x61
);

static const ble_uuid16_t USER_DESCRIPTION_UUID = BLE_UUID16_INIT(0x2901);

/** @brief Koduje temperaturę lub próg w setnych °C, od najmniej znaczącego bajtu. */
static void encode_celsius(uint8_t value[2], double temperature_c)
{
    const uint16_t encoded = (uint16_t)(int16_t)lround(temperature_c * 100.0);
    value[0] = (uint8_t)encoded;
    value[1] = (uint8_t)(encoded >> 8);
}

/** @brief Buduje wspólną wartość dla Read i Notify z istniejącej próbki kontrolera. */
static void encode_temperature(uint8_t value[3])
{
    const local_controller_snapshot_t state = local_controller_read_snapshot();
    memset(value, 0, 3);
    if (state.sample_valid) {
        value[0] = 1;
        encode_celsius(&value[1], state.temperature_c);
    }
}

/** @brief Zwraca zakodowaną próbkę przez ATT bez czekania na konwersję DS18B20. */
static int read_temperature(uint16_t conn_handle, uint16_t attr_handle,
                            struct ble_gatt_access_ctxt *ctxt, void *arg)
{
    (void)conn_handle;
    (void)attr_handle;
    (void)arg;
    if (ctxt->op != BLE_GATT_ACCESS_OP_READ_CHR) {
        return BLE_ATT_ERR_READ_NOT_PERMITTED;
    }

    uint8_t value[3];
    encode_temperature(value);
    return os_mbuf_append(ctxt->om, value, sizeof(value)) == 0
        ? 0 : BLE_ATT_ERR_INSUFFICIENT_RES;
}

/** @brief Koduje tryb, flagi i wynik ostatniego zapisu BLE z bieżącej sesji dla Read i Notify. */
static void encode_state(uint8_t value[5])
{
    const local_controller_snapshot_t state = local_controller_read_snapshot();
    value[0] = state.manual ? 1 : 0;
    value[1] = (state.led_on ? 0x01 : 0) | (state.sample_valid ? 0x02 : 0);
    memset(&value[2], 0, 3);
    if (state.result_code != 0 && state.result_session == connection_session) {
        value[2] = state.result_request_id;
        value[3] = state.result_kind;
        value[4] = state.result_code;
    }
}

/** @brief Planuje następne sprawdzenie subskrybowanych wartości w zadaniu hosta NimBLE. */
static void schedule_notify(void)
{
    const int result = ble_npl_callout_reset(&notify_timer,
                                            ble_npl_time_ms_to_ticks32(250));
    if (result != 0) {
        ESP_LOGW(TAG, "Notify timer failed: %d", result);
    }
}

/**
 * @brief Wysyła zmienione bajty do jedynego połączonego klienta. NimBLE przejmuje
 * bufor, a wartość odniesienia aktualizujemy po przyjęciu wysyłki przez stos.
 */
static void notify_if_changed(uint16_t value_handle, const uint8_t *value,
                              uint8_t *previous, uint16_t length)
{
    if (memcmp(value, previous, length) == 0) {
        return;
    }

    struct os_mbuf *payload = ble_hs_mbuf_from_flat(value, length);
    if (payload != NULL && ble_gatts_notify_custom(notify_conn_handle, value_handle, payload) == 0) {
        memcpy(previous, value, length);
    }
}

/** @brief Sprawdza aktywne subskrypcje na podstawie migawki, bez uruchamiania czujnika. */
static void check_notifications(struct ble_npl_event *event)
{
    (void)event;
    if (temperature_subscribed) {
        uint8_t value[sizeof(last_temperature)];
        encode_temperature(value);
        notify_if_changed(temperature_value_handle, value, last_temperature, sizeof(value));
    }
    if (state_subscribed) {
        uint8_t value[sizeof(last_state)];
        encode_state(value);
        notify_if_changed(state_value_handle, value, last_state, sizeof(value));
    }
    if (temperature_subscribed || state_subscribed) {
        schedule_notify();
    }
}

/** @brief Czyści lokalne subskrypcje po rozłączeniu lub resecie hosta i zatrzymuje timer. */
static void stop_notifications(void)
{
    temperature_subscribed = false;
    state_subscribed = false;
    ble_npl_callout_stop(&notify_timer);
}

/**
 * @brief Aktualizuje subskrypcję wskazaną przez CCCD. Pierwsza migawka jest punktem
 * odniesienia. Wspólny timer działa, dopóki klient subskrybuje co najmniej jedną wartość.
 */
static void update_subscription(const struct ble_gap_event *event)
{
    const bool was_active = temperature_subscribed || state_subscribed;
    const bool enabled = event->subscribe.cur_notify;
    if (event->subscribe.attr_handle == temperature_value_handle) {
        temperature_subscribed = enabled;
        if (enabled) {
            encode_temperature(last_temperature);
        }
    } else if (event->subscribe.attr_handle == state_value_handle) {
        state_subscribed = enabled;
        if (enabled) {
            encode_state(last_state);
        }
    } else {
        return;
    }

    if (!temperature_subscribed && !state_subscribed) {
        ble_npl_callout_stop(&notify_timer);
    } else if (!was_active) {
        notify_conn_handle = event->subscribe.conn_handle;
        schedule_notify();
    }
}

/** @brief Zwraca przez ATT te same pięć bajtów, które wysyła Notify stanu. */
static int read_state(uint16_t conn_handle, uint16_t attr_handle,
                      struct ble_gatt_access_ctxt *ctxt, void *arg)
{
    (void)conn_handle;
    (void)attr_handle;
    (void)arg;
    if (ctxt->op != BLE_GATT_ACCESS_OP_READ_CHR) {
        return BLE_ATT_ERR_READ_NOT_PERMITTED;
    }

    uint8_t value[sizeof(last_state)];
    encode_state(value);
    return os_mbuf_append(ctxt->om, value, sizeof(value)) == 0
        ? 0 : BLE_ATT_ERR_INSUFFICIENT_RES;
}

/** @brief Dekoduje dwa bajty little-endian jako liczbę ze znakiem w setnych °C. */
static int32_t decode_celsius(const uint8_t value[2])
{
    const int32_t encoded = (int32_t)value[0] | ((int32_t)value[1] << 8);
    return encoded < 0x8000 ? encoded : encoded - 0x10000;
}

/**
 * @brief Loguje dotarcie zapisu, sprawdza długość i zakres ramki, a zmianę progów
 * zostawia kontrolerowi. Kody ATT są zwracane bez czekania na wykonanie.
 */
static int write_thresholds(struct os_mbuf *payload)
{
    uint8_t value[5];
    const unsigned length = OS_MBUF_PKTLEN(payload);
    ESP_LOGI(TAG, "Threshold write received: %u byte(s)", length);
    if (length != sizeof(value) ||
        ble_hs_mbuf_to_flat(payload, value, sizeof(value), NULL) != 0) {
        ESP_LOGW(TAG, "Threshold write rejected: invalid length or unreadable payload");
        return BLE_ATT_ERR_INVALID_ATTR_VALUE_LEN;
    }

    const int32_t lower = decode_celsius(&value[1]);
    const int32_t upper = decode_celsius(&value[3]);
    if (lower < -5500 || upper > 12500 || lower >= upper) {
        ESP_LOGW(TAG, "Threshold write rejected: invalid range or order");
        return ATT_INVALID_VALUE;
    }
    if (!local_controller_request_thresholds(lower / 100.0, upper / 100.0,
                                             connection_session, value[0])) {
        ESP_LOGW(TAG, "Threshold write rejected: controller queue full");
        return ATT_EVENT_QUEUE_FULL;
    }
    ESP_LOGI(TAG, "Threshold write queued: id=0x%02X", (unsigned)value[0]);
    return 0;
}

/** @brief Odczytuje aktywne progi lub przyjmuje zapis wymagający szyfrowania. */
static int access_thresholds(uint16_t conn_handle, uint16_t attr_handle,
                             struct ble_gatt_access_ctxt *ctxt, void *arg)
{
    (void)conn_handle;
    (void)attr_handle;
    (void)arg;
    if (ctxt->op == BLE_GATT_ACCESS_OP_WRITE_CHR) {
        return write_thresholds(ctxt->om);
    }
    if (ctxt->op != BLE_GATT_ACCESS_OP_READ_CHR) {
        return BLE_ATT_ERR_READ_NOT_PERMITTED;
    }

    const local_controller_snapshot_t state = local_controller_read_snapshot();
    uint8_t value[4];
    encode_celsius(&value[0], state.lower_c);
    encode_celsius(&value[2], state.upper_c);
    return os_mbuf_append(ctxt->om, value, sizeof(value)) == 0
        ? 0 : BLE_ATT_ERR_INSUFFICIENT_RES;
}

/**
 * @brief Sprawdza dwubajtową komendę i przekazuje ją do kontrolera. NimBLE wymaga
 * szyfrowania przed wywołaniem callbacku. Wynik komendy klient odczytuje ze stanu.
 */
static int write_command(uint16_t conn_handle, uint16_t attr_handle,
                         struct ble_gatt_access_ctxt *ctxt, void *arg)
{
    (void)conn_handle;
    (void)attr_handle;
    (void)arg;
    if (ctxt->op != BLE_GATT_ACCESS_OP_WRITE_CHR) {
        return BLE_ATT_ERR_READ_NOT_PERMITTED;
    }

    uint8_t value[2];
    if (OS_MBUF_PKTLEN(ctxt->om) != sizeof(value) ||
        ble_hs_mbuf_to_flat(ctxt->om, value, sizeof(value), NULL) != 0) {
        return BLE_ATT_ERR_INVALID_ATTR_VALUE_LEN;
    }

    static const controller_command_t commands[] = {
        CONTROLLER_USE_AUTO, CONTROLLER_MANUAL_OFF, CONTROLLER_MANUAL_ON,
    };
    if (value[1] >= sizeof(commands) / sizeof(commands[0])) {
        return ATT_INVALID_VALUE;
    }
    return local_controller_request_command(commands[value[1]], connection_session, value[0])
        ? 0 : ATT_EVENT_QUEUE_FULL;
}

/** @brief Udostępnia tekst UTF-8 deskryptora 0x2901 do odczytu, bez końcowego bajtu NUL. */
static int read_user_description(uint16_t conn_handle, uint16_t attr_handle,
                                 struct ble_gatt_access_ctxt *ctxt, void *arg)
{
    (void)conn_handle;
    (void)attr_handle;
    if (ctxt->op != BLE_GATT_ACCESS_OP_READ_DSC) {
        return BLE_ATT_ERR_WRITE_NOT_PERMITTED;
    }

    const char *description = arg;
    return os_mbuf_append(ctxt->om, description, strlen(description)) == 0
        ? 0 : BLE_ATT_ERR_INSUFFICIENT_RES;
}

static struct ble_gatt_dsc_def temperature_descriptors[] = {
    {
        .uuid = &USER_DESCRIPTION_UUID.u,
        .att_flags = BLE_ATT_F_READ,
        .access_cb = read_user_description,
        .arg = "Temperatura",
    },
    {0},
};

static struct ble_gatt_dsc_def state_descriptors[] = {
    {
        .uuid = &USER_DESCRIPTION_UUID.u,
        .att_flags = BLE_ATT_F_READ,
        .access_cb = read_user_description,
        .arg = "Stan",
    },
    {0},
};

static struct ble_gatt_dsc_def threshold_descriptors[] = {
    {
        .uuid = &USER_DESCRIPTION_UUID.u,
        .att_flags = BLE_ATT_F_READ,
        .access_cb = read_user_description,
        .arg = "Progi",
    },
    {0},
};

static struct ble_gatt_dsc_def command_descriptors[] = {
    {
        .uuid = &USER_DESCRIPTION_UUID.u,
        .att_flags = BLE_ATT_F_READ,
        .access_cb = read_user_description,
        .arg = "Sterowanie",
    },
    {0},
};

static const struct ble_gatt_chr_def characteristics[] = {
    {
        .uuid = &TEMPERATURE_UUID.u,
        .access_cb = read_temperature,
        .descriptors = temperature_descriptors,
        .val_handle = &temperature_value_handle,
        .flags = BLE_GATT_CHR_F_READ | BLE_GATT_CHR_F_NOTIFY,
    },
    {
        .uuid = &STATE_UUID.u,
        .access_cb = read_state,
        .descriptors = state_descriptors,
        .val_handle = &state_value_handle,
        .flags = BLE_GATT_CHR_F_READ | BLE_GATT_CHR_F_NOTIFY,
    },
    {
        .uuid = &THRESHOLDS_UUID.u,
        .access_cb = access_thresholds,
        .descriptors = threshold_descriptors,
        .flags = BLE_GATT_CHR_F_READ | BLE_GATT_CHR_F_WRITE | BLE_GATT_CHR_F_WRITE_ENC,
    },
    {
        .uuid = &COMMAND_UUID.u,
        .access_cb = write_command,
        .descriptors = command_descriptors,
        .flags = BLE_GATT_CHR_F_WRITE | BLE_GATT_CHR_F_WRITE_ENC,
    },
    {0},
};

// Rejestruje usługę, telemetrię, progi oraz komendy sterujące.
static const struct ble_gatt_svc_def services[] = {
    {
        .type = BLE_GATT_SVC_TYPE_PRIMARY,
        .uuid = &SERVICE_UUID.u,
        .characteristics = characteristics,
    },
    {0},
};

/** @brief Callback GAP przekazywany przy uruchamianiu rozgłaszania. */
static int gap_event(struct ble_gap_event *event, void *arg);

/**
 * @brief Sprawdza, czy NimBLE ma rekord powiązania dla aktualnego urządzenia.
 * Raportuje wyłącznie istnienie rekordu i status odczytu.
 */
static void log_peer_bond(uint16_t handle)
{
    struct ble_gap_conn_desc connection;
    int result = ble_gap_conn_find(handle, &connection);
    if (result != 0) {
        ESP_LOGW(TAG, "Peer bond lookup unavailable: status=%d", result);
        return;
    }

    const struct ble_store_key_sec key = {.peer_addr = connection.peer_id_addr};
    struct ble_store_value_sec bond;
    result = ble_store_read_peer_sec(&key, &bond);
    if (result == 0 || result == BLE_HS_ENOENT) {
        ESP_LOGI(TAG, "Peer bond record: %s", result == 0 ? "present" : "absent");
    } else {
        ESP_LOGW(TAG, "Peer bond lookup failed: status=%d", result);
    }
}

/**
 * @brief Usuwa co najwyżej jeden rekord w bieżącym połączeniu. Wymaga przycisku przy
 * połączeniu i przy ponownym parowaniu oraz zachowania poziomu zabezpieczeń.
 */
static int recover_peer_bond(const struct ble_gap_repeat_pairing *pairing)
{
    if (!bond_recovery_armed || !local_controller_button_pressed()) {
        ESP_LOGW(TAG, "Repeat pairing refused: hold user button while connecting and pairing");
        return BLE_GAP_REPEAT_PAIRING_IGNORE;
    }
    if (!pairing->new_bonding || !pairing->new_sc ||
        pairing->new_key_size < pairing->cur_key_size ||
        (pairing->cur_authenticated && !pairing->new_authenticated)) {
        ESP_LOGW(TAG, "Bond recovery refused: replacement pairing security requirements not met");
        return BLE_GAP_REPEAT_PAIRING_IGNORE;
    }

    struct ble_gap_conn_desc connection;
    int result = ble_gap_conn_find(pairing->conn_handle, &connection);
    if (result == 0) {
        bond_recovery_armed = false;
        result = ble_store_util_delete_peer(&connection.peer_id_addr);
        if (result == 0) {
            ESP_LOGI(TAG, "Bond recovery: connected peer record removed; retrying pairing");
            return BLE_GAP_REPEAT_PAIRING_RETRY;
        }
    }
    ESP_LOGE(TAG, "Bond recovery failed: status=%d", result);
    return BLE_GAP_REPEAT_PAIRING_IGNORE;
}

/**
 * @brief Rozgłasza UUID w pakiecie advertising. Nazwę wysyła w osobnym scan response,
 * żeby oba pakiety zmieściły się w limicie legacy advertising. Sygnalizuje wynik na RGB.
 */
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
        ble_status_led_set(BLE_LED_ADVERTISING);
        ESP_LOGI(TAG, "Advertising as %s", DEVICE_NAME);
    } else {
        ble_status_led_set(BLE_LED_ERROR);
        ESP_LOGE(TAG, "Advertising failed: NimBLE status %d", result);
    }
}

/**
 * @brief NimBLE wywołuje tę funkcję przy zdarzeniach połączenia i rozgłaszania.
 * Nadaje numer sesji i prosi central o zabezpieczenie połączenia od razu po jego nawiązaniu.
 * Raportuje szyfrowanie, zapisane powiązanie i próby ponownego parowania.
 * Przycisk przy nawiązaniu połączenia zezwala na pojedyncze odzyskanie tego powiązania.
 * Aktualizuje RGB i subskrypcje GATT. Po rozłączeniu wznawia advertising.
 */
static int gap_event(struct ble_gap_event *event, void *arg)
{
    (void)arg;
    switch (event->type) {
    case BLE_GAP_EVENT_CONNECT:
        if (event->connect.status == 0) {
            ++connection_session;
            bond_recovery_armed = local_controller_button_pressed();
            ble_status_led_set(BLE_LED_CONNECTED);
            ESP_LOGI(TAG, "Connected");
            if (bond_recovery_armed) {
                ESP_LOGI(TAG, "Bond recovery armed for this connection");
            }
            log_peer_bond(event->connect.conn_handle);
            const int security = ble_gap_security_initiate(event->connect.conn_handle);
            if (security == 0 || security == BLE_HS_EALREADY) {
                ble_status_led_set(BLE_LED_SECURING);
                ESP_LOGI(TAG, "GAP security requested: status=%d", security);
            } else {
                ble_status_led_set(BLE_LED_ERROR);
                ESP_LOGW(TAG, "GAP security request failed: status=%d", security);
            }
        } else {
            ESP_LOGW(TAG, "Connection failed: NimBLE status %d", event->connect.status);
            start_advertising();
        }
        break;
    case BLE_GAP_EVENT_DISCONNECT:
        stop_notifications();
        bond_recovery_armed = false;
        ESP_LOGI(TAG, "Disconnected: NimBLE reason %d", event->disconnect.reason);
        start_advertising();
        break;
    case BLE_GAP_EVENT_SUBSCRIBE:
        update_subscription(event);
        break;
    case BLE_GAP_EVENT_ENC_CHANGE: {
        struct ble_gap_conn_desc connection;
        if (ble_gap_conn_find(event->enc_change.conn_handle, &connection) == 0) {
            ble_status_led_set(event->enc_change.status == 0
                ? (connection.sec_state.encrypted ? BLE_LED_SECURE : BLE_LED_CONNECTED)
                : BLE_LED_ERROR);
            ESP_LOGI(TAG, "Encryption changed: status=%d encrypted=%u authenticated=%u bonded=%u",
                     event->enc_change.status, (unsigned)connection.sec_state.encrypted,
                     (unsigned)connection.sec_state.authenticated, (unsigned)connection.sec_state.bonded);
        } else {
            ble_status_led_set(BLE_LED_ERROR);
            ESP_LOGW(TAG, "Encryption changed: status=%d, connection unavailable",
                     event->enc_change.status);
        }
        break;
    }
    case BLE_GAP_EVENT_REPEAT_PAIRING:
        return recover_peer_bond(&event->repeat_pairing);
    case BLE_GAP_EVENT_PASSKEY_ACTION:
        ESP_LOGW(TAG, "Unexpected pairing IO action: %u",
                 (unsigned)event->passkey.params.action);
        break;
    case BLE_GAP_EVENT_ADV_COMPLETE:
        start_advertising();
        break;
    default:
        break;
    }
    return 0;
}

/** @brief Wybiera adres BLE i zaczyna rozgłaszanie po synchronizacji hosta z radiem. */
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

/** @brief Zatrzymuje powiadomienia i sygnalizuje reset hosta diodą RGB oraz logiem. */
static void host_reset(int reason)
{
    stop_notifications();
    ble_status_led_set(BLE_LED_ERROR);
    ESP_LOGW(TAG, "NimBLE host reset: reason %d", reason);
}

/** @brief Uruchamia pętlę NimBLE w zadaniu FreeRTOS i zwalnia zadanie po jej zakończeniu. */
static void host_task(void *arg)
{
    (void)arg;
    nimble_port_run();
    nimble_port_freertos_deinit();
}

/**
 * @brief Inicjalizuje NVS i NimBLE, ustawia parowanie Just Works z bondingiem,
 * rejestruje usługi GATT, przygotowuje wspólny timer Notify i uruchamia zadania RGB i hosta.
 * Advertising rusza w host_sync(), po synchronizacji stosu z radiem.
 */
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

    result = ble_npl_callout_init(&notify_timer, nimble_port_get_dflt_eventq(),
                                  check_notifications, NULL);
    if (result != 0) {
        ESP_LOGE(TAG, "Notify timer init failed: %d", result);
        nimble_port_deinit();
        return ESP_FAIL;
    }

    ble_hs_cfg.reset_cb = host_reset;
    ble_hs_cfg.sync_cb = host_sync;
    ble_hs_cfg.sm_io_cap = BLE_HS_IO_NO_INPUT_OUTPUT;
    ble_hs_cfg.sm_bonding = 1;
    ble_hs_cfg.sm_mitm = 0;
    ble_hs_cfg.sm_sc = 1;
    ble_hs_cfg.sm_our_key_dist = BLE_SM_PAIR_KEY_DIST_ENC | BLE_SM_PAIR_KEY_DIST_ID;
    ble_hs_cfg.sm_their_key_dist = BLE_SM_PAIR_KEY_DIST_ENC | BLE_SM_PAIR_KEY_DIST_ID;
    ble_store_config_init();
    ble_status_led_start();
    nimble_port_freertos_init(host_task);
    return ESP_OK;
}
