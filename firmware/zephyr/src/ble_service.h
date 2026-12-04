#pragma once

#include <zephyr/bluetooth/uuid.h>

#define OPENROOM_UUID_BYTES BT_UUID_128_ENCODE(0x612b6500, 0x4e0a, 0x43bb, 0x923a, 0xadc378e2c6c4)

void ble_service_state_changed(void);
