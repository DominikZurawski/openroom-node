#include "ble_radio.h"
#include "ble_service.h"
#include "controller_runtime.h"

#include <errno.h>
#include <zephyr/bluetooth/bluetooth.h>
#include <zephyr/bluetooth/conn.h>
#include <zephyr/bluetooth/uuid.h>
#include <zephyr/kernel.h>
#include <zephyr/settings/settings.h>
#include <zephyr/sys/printk.h>

static const struct bt_data advertising[] = {
    BT_DATA_BYTES(BT_DATA_FLAGS, BT_LE_AD_GENERAL | BT_LE_AD_NO_BREDR),
    BT_DATA_BYTES(BT_DATA_UUID128_ALL, OPENROOM_UUID_BYTES),
};

static const struct bt_data scan_response[] = {
    BT_DATA(BT_DATA_NAME_COMPLETE, CONFIG_BT_DEVICE_NAME, sizeof(CONFIG_BT_DEVICE_NAME) - 1),
};

/* Ogłasza UUID w advertising, a pełną nazwę w scan response. */
static int start_advertising(void)
{
    int result = bt_le_adv_start(BT_LE_ADV_CONN_FAST_1, advertising, ARRAY_SIZE(advertising),
                                 scan_response, ARRAY_SIZE(scan_response));
    if (result == 0) {
        printk("OpenRoom BLE: advertising\n");
    }
    return result;
}

/* Wznawia advertising po zwolnieniu slotu połączenia i zgłasza błąd na UART. */
static void restart_advertising(struct k_work *work)
{
    ARG_UNUSED(work);
    int result = start_advertising();
    if (result != 0 && result != -EALREADY) {
        printk("OpenRoom BLE: advertising failed (%d)\n", result);
    }
}

K_WORK_DEFINE(advertising_work, restart_advertising);

/* Odkłada ponowny start poza kontekst zwalniania obiektu połączenia. */
static void connection_recycled(void)
{
    (void)k_work_submit(&advertising_work);
}

/* Otwiera sesję wyników. Profil porównawczy żąda szyfrowania przed zapisem GATT. */
static void connected(struct bt_conn *conn, uint8_t error)
{
    if (error == 0) {
        controller_runtime_new_session();
        printk("OpenRoom BLE: connected\n");
        if (IS_ENABLED(CONFIG_OPENROOM_BLE_SECURITY_ON_CONNECT)) {
            int result = bt_conn_set_security(conn, BT_SECURITY_L2);
            printk("OpenRoom BLE: security request=%d\n", result);
        }
    } else {
        printk("OpenRoom BLE: connection failed (HCI 0x%02x)\n", (unsigned)error);
    }
}

/* Unieważnia żądania i wyniki rozłączonego klienta oraz zapisuje przyczynę HCI. */
static void disconnected(struct bt_conn *conn, uint8_t reason)
{
    ARG_UNUSED(conn);
    controller_runtime_new_session();
    printk("OpenRoom BLE: disconnected (HCI 0x%02x)\n", (unsigned)reason);
}

/* Raportuje ustalony poziom ochrony bez wypisywania kluczy. */
static void security_changed(struct bt_conn *conn, bt_security_t level, enum bt_security_err err)
{
    ARG_UNUSED(conn);
    printk("OpenRoom BLE: security level=%u result=%u\n", (unsigned)level, (unsigned)err);
}

BT_CONN_CB_DEFINE(openroom_connections) = {
    .connected = connected,
    .disconnected = disconnected,
    .recycled = connection_recycled,
    .security_changed = security_changed,
};

/* Uruchamia host, odtwarza zapisane bondy i CCCD, a potem reklamuje usługę. */
int ble_radio_start(void)
{
    int result = bt_enable(NULL);
    if (result == 0) {
        result = settings_load();
    }
    return result == 0 ? start_advertising() : result;
}
