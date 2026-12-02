# OpenRoom Node — ESP-IDF labs and controller

## Architecture

This ESP-IDF application contains the peripheral labs and the FreeRTOS controller variants. The local, BLE, and Wi-Fi variants use the same portable C controller. Select a variant at build time.

```mermaid
flowchart LR
    subgraph board["ESP32-C6"]
        labs["Peripheral labs<br/>GPIO, 1-Wire, I2C, ADC"]
        tasks["FreeRTOS<br/>Sensor and button tasks"]
        queue["Controller event queue"]
        control["Controller task<br/>Shared C logic: AUTO, MANUAL, hysteresis"]
        gatt["Custom GATT service<br/>BLE variant"]
        mqtt["MQTT client<br/>Wi-Fi variant"]
        tasks --> queue --> control
        gatt -->|Commands and thresholds| queue
        mqtt -->|Commands| queue
        control -->|Snapshot and results| gatt
        control -->|State and results| mqtt
    end

    dev["Laptop debugger and serial monitor"] -->|USB JTAG and UART| labs
    pressure["LPS25HB pressure sensor"] -->|I2C| labs
    temp["DS18B20 temperature sensor"] -->|1-Wire| tasks
    button["Physical button"] --> tasks
    control --> led["External LED"]
    phone["Phone with BLE client"] <-->|GATT read, write, notify| gatt
    broker["Mosquitto broker"] <-->|MQTT over TLS| mqtt
```

### Wi-Fi setup and reconnection

The Wi-Fi variant uses a dedicated BLE setup service. The local controller starts independently and continues running throughout setup and network outages.

```mermaid
flowchart TD
    boot["Start local controller and initialize networking"] --> saved{"Accepted settings in NVS?"}
    saved -->|No| setup["Open BLE provisioning<br/>Espressif Security 2"]
    saved -->|Yes| wifi["Connect to Wi-Fi and obtain an IP address"]
    client["Setup client"] -->|Wi-Fi credentials and MQTT settings| setup
    setup --> check["Validate MQTT settings and test Wi-Fi connection"]
    check -->|Accepted| store["Keep settings in NVS and close BLE provisioning"]
    store --> mqtt
    wifi --> mqtt["Verify broker certificate and connect with TLS"]
    mqtt --> online["Subscribe to commands and publish status and state"]
    online -->|Wi-Fi lost| wifiRetry["Retry Wi-Fi with backoff"]
    wifiRetry --> wifi
    online -->|Broker connection lost| mqttRetry["Retry MQTT with backoff once Wi-Fi has an IP"]
    mqttRetry --> mqtt
    saved -->|Reconfiguration requested at boot| setup
    saved -->|Confirmed factory reset at boot| reset["Clear Wi-Fi and MQTT settings"]
    reset --> setup
```

## Hardware

These connections are for the ESP32-C6-DevKitC-1 and share a common ground.

| Component | Connections |
| --- | --- |
| LED | GPIO10 through a 470 Ω series resistor, cathode to GND |
| Push button | GPIO11 to GND, with the internal pull-up enabled |
| DS18B20 | DQ to GPIO18, VDD to 3V3, GND to GND. Add a 4.7 kΩ pull-up between DQ and 3V3. |
| LPS25HB (Pololu 2867) | SDA to GPIO22, SCL to GPIO23, VIN to 3V3, GND to GND |

## Build and run

Open [the VS Code workspace](../../docs/OpenRoomNode.code-workspace) and select **esp-idf (firmware)** in the ESP-IDF extension. For a terminal build, activate ESP-IDF **v5.5.6** and run these commands from the repository root.

```sh
cd firmware/esp-idf
idf.py set-target esp32c6
idf.py build
```

Connect the board through its UART port. Substitute your serial port for `PORT` when uploading the firmware and opening its serial monitor.

```sh
idf.py -p PORT flash monitor
```

The default build runs the peripheral labs for GPIO, 1-Wire, I²C, ADC, and RISC-V debugging.

To run the local controller, enable **OpenRoom Node → Start local controller** in the ESP-IDF SDK Configuration Editor or `idf.py menuconfig`. Set **RTOS experiment** to `0` and rebuild.

### BLE controller

From `firmware/esp-idf`, build the BLE variant in a separate directory and flash it over UART. Replace `PORT` with the board's serial port.

```sh
idf.py -B build-ble "-DSDKCONFIG=sdkconfig.ble.local" "-DSDKCONFIG_DEFAULTS=sdkconfig.defaults;sdkconfig.ble" "-DIDF_TARGET=esp32c6" build
idf.py -B build-ble -p PORT flash monitor
```

The ESP32-C6 advertises as **OpenRoom Node**. The custom GATT service at `612b6500-4e0a-43bb-923a-adc378e2c6c4` exposes temperature and controller state through Read and Notify, thresholds through Read and Write Request, and control commands through Write Request. Use a BLE client such as nRF Connect for Mobile to discover the service and subscribe to notifications.

Writes require an encrypted link. The prototype uses LE Secure Connections Just Works with bonding. Just Works provides no protection against an active man-in-the-middle during initial pairing.

### Wi-Fi and MQTT controller

The Wi-Fi variant uses Espressif Unified Provisioning Security 2 over BLE to configure Wi-Fi and MQTT. The device verifies the broker's TLS certificate, including its identity and validity dates. Local temperature control and the physical button work independently of Wi-Fi and the broker. The provisioning identity, broker credentials, and generated TLS files are local to the lab.

Build from `firmware/esp-idf` using the separate Wi-Fi configuration. Replace `PORT` with the board's serial port.

```sh
idf.py -B build-wifi "-DSDKCONFIG=sdkconfig.wifi.local" "-DSDKCONFIG_DEFAULTS=sdkconfig.defaults;sdkconfig.wifi" "-DIDF_TARGET=esp32c6" build
idf.py -B build-wifi -p PORT flash monitor
```

With a local TLS broker configured, subscribe to `lab/openroom/state`, `lab/openroom/status`, and `lab/openroom/result`. Publish `01 ON` on `lab/openroom/cmd` when a valid temperature measurement is available. The controller reports `applied` with the same request ID and the next state reflects the LED output. While the broker is unavailable, the button and local controller remain available.
