#include "ble_service.h"

#include <errno.h>
#include <math.h>
#include <string.h>

#include "controller_runtime.h"
#include <zephyr/bluetooth/att.h>
#include <zephyr/bluetooth/bluetooth.h>
#include <zephyr/bluetooth/gatt.h>
#include <zephyr/kernel.h>
#include <zephyr/sys/atomic.h>
#include <zephyr/sys/byteorder.h>
#include <zephyr/sys/printk.h>

enum {
    TEMPERATURE_LENGTH = 3, STATE_LENGTH = 5, THRESHOLDS_LENGTH = 4,
    THRESHOLDS_WRITE_LENGTH = 5, COMMAND_WRITE_LENGTH = 2,
    MIN_THRESHOLD = -5500, MAX_THRESHOLD = 12500,
    ATT_INVALID_REQUEST = 0x80, ATT_QUEUE_FULL = 0x81,
};

static struct bt_uuid_128 service_uuid = BT_UUID_INIT_128(OPENROOM_UUID_BYTES);
static struct bt_uuid_128 temperature_uuid =
    BT_UUID_INIT_128(BT_UUID_128_ENCODE(0x612b6501, 0x4e0a, 0x43bb, 0x923a, 0xadc378e2c6c4));
static struct bt_uuid_128 state_uuid =
    BT_UUID_INIT_128(BT_UUID_128_ENCODE(0x612b6502, 0x4e0a, 0x43bb, 0x923a, 0xadc378e2c6c4));
static struct bt_uuid_128 thresholds_uuid =
    BT_UUID_INIT_128(BT_UUID_128_ENCODE(0x612b6503, 0x4e0a, 0x43bb, 0x923a, 0xadc378e2c6c4));

static struct bt_uuid_128 command_uuid =
    BT_UUID_INIT_128(BT_UUID_128_ENCODE(0x612b6504, 0x4e0a, 0x43bb, 0x923a, 0xadc378e2c6c4));

/* Koduje temperaturę w setnych stopnia. Brak próbki daje trzy bajty zerowe. */
static void encode_temperature(const controller_t *snapshot, uint8_t value[TEMPERATURE_LENGTH])
{
    value[0] = snapshot->sample_valid;
    int16_t temperature = snapshot->sample_valid ? (int16_t)lround(snapshot->temperature_c * 100.0) : 0;
    sys_put_le16((uint16_t)temperature, &value[1]);
}

/* Zwraca tryb i flagi oraz wynik ostatniego zapisu tylko dla bieżącej sesji. */
static void encode_state(const controller_snapshot_t *snapshot, uint8_t value[STATE_LENGTH])
{
    value[0] = snapshot->state.mode == CONTROLLER_MANUAL;
    value[1] = (snapshot->state.output_on ? BIT(0) : 0) |
               (snapshot->state.sample_valid ? BIT(1) : 0);
    memset(&value[2], 0, STATE_LENGTH - 2);
    if (snapshot->result.session == controller_runtime_session()) {
        value[2] = snapshot->result.id;
        value[3] = snapshot->result.kind;
        value[4] = snapshot->result.code;
    }
}

/* Czyta temperaturę z migawki. Helper GATT obsługuje długość i offset. */
static ssize_t read_temperature(struct bt_conn *conn, const struct bt_gatt_attr *attr,
                                void *buf, uint16_t len, uint16_t offset)
{
    controller_snapshot_t snapshot = controller_runtime_snapshot();
    uint8_t value[TEMPERATURE_LENGTH];
    encode_temperature(&snapshot.state, value);
    return bt_gatt_attr_read(conn, attr, buf, len, offset, value, sizeof(value));
}

/* Udostępnia aktualny tryb i flagi kontrolera w kontrakcie etapu 3. */
static ssize_t read_state(struct bt_conn *conn, const struct bt_gatt_attr *attr,
                          void *buf, uint16_t len, uint16_t offset)
{
    controller_snapshot_t snapshot = controller_runtime_snapshot();
    uint8_t value[STATE_LENGTH];
    encode_state(&snapshot, value);
    return bt_gatt_attr_read(conn, attr, buf, len, offset, value, sizeof(value));
}

/* Zwraca próg dolny i górny jako dwa signed int16 w kolejności little-endian. */
static ssize_t read_thresholds(struct bt_conn *conn, const struct bt_gatt_attr *attr,
                               void *buf, uint16_t len, uint16_t offset)
{
    controller_snapshot_t snapshot = controller_runtime_snapshot();
    uint8_t value[THRESHOLDS_LENGTH];
    sys_put_le16((uint16_t)(int16_t)lround(snapshot.state.config.lower_c * 100.0), &value[0]);
    sys_put_le16((uint16_t)(int16_t)lround(snapshot.state.config.upper_c * 100.0), &value[2]);
    return bt_gatt_attr_read(conn, attr, buf, len, offset, value, sizeof(value));
}

/* Kontrakt dopuszcza zwykły zapis z odpowiedzią i pełną, krótką ramkę. */
static int validate_write(uint16_t len, uint16_t offset, uint8_t flags, uint16_t expected)
{
    if (offset != 0) {
        return BT_GATT_ERR(BT_ATT_ERR_INVALID_OFFSET);
    }
    if (flags != 0) {
        return BT_GATT_ERR(BT_ATT_ERR_WRITE_NOT_PERMITTED);
    }
    return len == expected ? 0 : BT_GATT_ERR(BT_ATT_ERR_INVALID_ATTRIBUTE_LEN);
}

/* Dekoduje progi w setnych stopnia. Decyzję i wynik pozostawia kontrolerowi. */
static ssize_t write_thresholds(struct bt_conn *conn, const struct bt_gatt_attr *attr,
                                const void *buf, uint16_t len, uint16_t offset, uint8_t flags)
{
    ARG_UNUSED(conn);
    ARG_UNUSED(attr);
    int status = validate_write(len, offset, flags, THRESHOLDS_WRITE_LENGTH);
    if (status != 0) {
        return status;
    }

    const uint8_t *frame = buf;
    int16_t lower = (int16_t)sys_get_le16(&frame[1]);
    int16_t upper = (int16_t)sys_get_le16(&frame[3]);
    if (lower < MIN_THRESHOLD || upper > MAX_THRESHOLD || lower >= upper) {
        return BT_GATT_ERR(ATT_INVALID_REQUEST);
    }
    const controller_request_t request = {
        .session = controller_runtime_session(), .id = frame[0],
        .kind = CONTROLLER_REQUEST_THRESHOLDS,
        .thresholds = {.lower = lower, .upper = upper},
    };
    return controller_runtime_post_request(&request) == 0 ? len : BT_GATT_ERR(ATT_QUEUE_FULL);
}

/* Sprawdza kod i zleca komendę bez modyfikowania wyjścia w callbacku BLE. */
static ssize_t write_command(struct bt_conn *conn, const struct bt_gatt_attr *attr,
                             const void *buf, uint16_t len, uint16_t offset, uint8_t flags)
{
    ARG_UNUSED(conn);
    ARG_UNUSED(attr);
    int status = validate_write(len, offset, flags, COMMAND_WRITE_LENGTH);
    if (status != 0) {
        return status;
    }

    static const controller_command_t commands[] = {
        CONTROLLER_USE_AUTO, CONTROLLER_MANUAL_OFF, CONTROLLER_MANUAL_ON,
    };
    const uint8_t *frame = buf;
    if (frame[1] >= ARRAY_SIZE(commands)) {
        return BT_GATT_ERR(ATT_INVALID_REQUEST);
    }
    const controller_request_t request = {
        .session = controller_runtime_session(), .id = frame[0],
        .kind = CONTROLLER_REQUEST_COMMAND, .command = commands[frame[1]],
    };
    return controller_runtime_post_request(&request) == 0 ? len : BT_GATT_ERR(ATT_QUEUE_FULL);
}

enum { SEND_INITIAL_TEMPERATURE = BIT(0), SEND_INITIAL_STATE = BIT(1) };
static atomic_t initial_notifications;

/* Nowy subskrybent otrzymuje aktualną temperaturę także wtedy, gdy się nie zmieniła. */
static void temperature_ccc_changed(const struct bt_gatt_attr *attr, uint16_t value)
{
    ARG_UNUSED(attr);
    if (value == BT_GATT_CCC_NOTIFY) {
        atomic_or(&initial_notifications, SEND_INITIAL_TEMPERATURE);
        ble_service_state_changed();
    }
}

/* Nowy subskrybent otrzymuje bieżący stan bez naciskania przycisku. */
static void state_ccc_changed(const struct bt_gatt_attr *attr, uint16_t value)
{
    ARG_UNUSED(attr);
    if (value == BT_GATT_CCC_NOTIFY) {
        atomic_or(&initial_notifications, SEND_INITIAL_STATE);
        ble_service_state_changed();
    }
}

BT_GATT_SERVICE_DEFINE(openroom_service,
    BT_GATT_PRIMARY_SERVICE(&service_uuid.uuid),
    BT_GATT_CHARACTERISTIC(&temperature_uuid.uuid, BT_GATT_CHRC_READ | BT_GATT_CHRC_NOTIFY,
                           BT_GATT_PERM_READ, read_temperature, NULL, NULL),
    BT_GATT_CCC(temperature_ccc_changed, BT_GATT_PERM_READ | BT_GATT_PERM_WRITE),
    BT_GATT_CHARACTERISTIC(&state_uuid.uuid, BT_GATT_CHRC_READ | BT_GATT_CHRC_NOTIFY,
                           BT_GATT_PERM_READ, read_state, NULL, NULL),
    BT_GATT_CCC(state_ccc_changed, BT_GATT_PERM_READ | BT_GATT_PERM_WRITE),
    BT_GATT_CHARACTERISTIC(&thresholds_uuid.uuid, BT_GATT_CHRC_READ | BT_GATT_CHRC_WRITE,
                           BT_GATT_PERM_READ | BT_GATT_PERM_WRITE_ENCRYPT, read_thresholds,
                           write_thresholds, NULL),
    BT_GATT_CHARACTERISTIC(&command_uuid.uuid, BT_GATT_CHRC_WRITE,
                           BT_GATT_PERM_WRITE_ENCRYPT, NULL, write_command, NULL)
);

/* Powiadamia subskrybentów CCCD po zmianie ramki lub włączeniu subskrypcji. */
static void notify_changed(const struct bt_uuid *uuid, const uint8_t *value,
                           uint8_t *last_value, uint16_t length, bool initial)
{
    if (!initial && memcmp(value, last_value, length) == 0) {
        return;
    }
    const struct bt_gatt_attr *attr = bt_gatt_find_by_uuid(
        openroom_service.attrs, openroom_service.attr_count, uuid);
    int result = bt_gatt_notify(NULL, attr, value, length);
    if (result == 0 || result == -ENOTCONN) {
        memcpy(last_value, value, length);
    } else {
        printk("OpenRoom BLE: notify failed (%d)\n", result);
    }
}

/* Wysyła ostatnią migawkę z workqueue, po zwolnieniu blokady i poza wątkiem LED. */
static void notify_worker(struct k_work *work)
{
    ARG_UNUSED(work);

    static uint8_t last_temperature[TEMPERATURE_LENGTH];
    static uint8_t last_state[STATE_LENGTH];
    uint8_t temperature[TEMPERATURE_LENGTH];
    uint8_t state[STATE_LENGTH];
    controller_snapshot_t snapshot = controller_runtime_snapshot();
    encode_temperature(&snapshot.state, temperature);
    encode_state(&snapshot, state);
    atomic_val_t initial = atomic_set(&initial_notifications, 0);
    notify_changed(&temperature_uuid.uuid, temperature, last_temperature, sizeof(temperature),
                   (initial & SEND_INITIAL_TEMPERATURE) != 0);
    notify_changed(&state_uuid.uuid, state, last_state, sizeof(state),
                   (initial & SEND_INITIAL_STATE) != 0);
}

K_WORK_DEFINE(notify_work, notify_worker);

/* Zleca aktualizację powiadomień bez blokowania kontrolera. */
void ble_service_state_changed(void)
{
    if (bt_is_ready()) {
        (void)k_work_submit(&notify_work);
    }
}
