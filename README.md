# OpenRoom Node

OpenRoom Node is an embedded firmware portfolio project for the ESP32-C6. It uses a breadboard prototype to explore RISC-V debugging, sensor interfaces, local control with FreeRTOS, and Bluetooth Low Energy.

## Architecture

- `firmware/esp-idf` contains the ESP32-C6 application, hardware drivers, and selectable lab configurations.
- `shared/controller` contains a portable C controller and host tests. The controller handles automatic and manual modes, temperature hysteresis, and the safe output state when a measurement is invalid.

## Hardware

These connections are for the ESP32-C6-DevKitC-1 and share a common ground.

| Component | Connections |
| --- | --- |
| LED | GPIO10 through a 470 Ω series resistor, cathode to GND |
| Push button | GPIO11 to GND, with the internal pull-up enabled |
| DS18B20 | DQ to GPIO18, VDD to 3V3, GND to GND. Add a 4.7 kΩ pull-up between DQ and 3V3. |
| LPS25HB (Pololu 2867) | SDA to GPIO22, SCL to GPIO23, VIN to 3V3, GND to GND |

## Build and run

Activate ESP-IDF **v5.5.6**, then run these commands from the repository root.

```sh
cd firmware/esp-idf
idf.py set-target esp32c6
idf.py build
```

Connect the board through its UART port. Substitute your serial port for `PORT` when uploading the firmware and opening its serial monitor.

```sh
idf.py -p PORT flash monitor
```

The default build runs the peripheral labs. GPIO, DS18B20, and LPS25HB operation were verified on the board. The photoresistor ADC hardware test is pending.

To run the local controller, enable **OpenRoom Node → Start local controller** in the ESP-IDF SDK Configuration Editor or `idf.py menuconfig`. Set **RTOS experiment** to `0` and rebuild. Automatic and manual control, temperature hysteresis, and safe shutdown after sensor loss were verified on the board.

### BLE controller

From `firmware/esp-idf`, build the BLE variant in a separate directory and flash it over UART. Replace `PORT` with the board's serial port.

```sh
idf.py -B build-ble "-DSDKCONFIG=sdkconfig.ble.local" "-DSDKCONFIG_DEFAULTS=sdkconfig.defaults;sdkconfig.ble" "-DIDF_TARGET=esp32c6" build
idf.py -B build-ble -p PORT flash monitor
```

The ESP32-C6 advertises as **OpenRoom Node**. The custom GATT service at `612b6500-4e0a-43bb-923a-adc378e2c6c4` exposes temperature and controller state through Read and Notify, thresholds through Read and Write Request, and control commands through Write Request. nRF Connect for Mobile was used to verify discovery, control, notifications, and reconnection after a board restart.

Writes require an encrypted link. The prototype uses LE Secure Connections Just Works with bonding. Just Works provides no protection against an active man-in-the-middle during initial pairing.

## Host tests

From the repository root, use a host C compiler such as GCC to build and run the controller tests.

```sh
cc -std=c11 -Wall -Wextra -Ishared/controller shared/controller/controller.c shared/controller/tests/test_controller.c -lm -o controller-tests
./controller-tests
```
