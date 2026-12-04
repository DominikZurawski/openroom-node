#include "ble_radio.h"
#include "ble_service.h"
#include "board_io.h"
#include "button.h"
#include "controller_runtime.h"

#include <zephyr/sys/printk.h>

/* Inicjalizuje GPIO i przycisk, a potem oddaje główny wątek kontrolerowi. */
int main(void)
{
    int result = board_io_init();
    if (result == 0) {
        result = button_start();
    }
    if (result == 0) {
        controller_runtime_init();
        int ble_result = ble_radio_start();
        if (ble_result != 0) {
            printk("OpenRoom BLE: startup failed (%d)\n", ble_result);
        }
        printk("OpenRoom Node: Zephyr controller ready\n");
        result = controller_runtime_run(ble_service_state_changed);
        (void)board_led_set(false);
    }

    printk("OpenRoom controller failed: %d\n", result);
    return result;
}
