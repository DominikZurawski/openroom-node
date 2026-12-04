# OpenRoom Node

OpenRoom Node is an embedded systems portfolio project for the RISC-V ESP32-C6. A breadboard prototype connects sensors and local controls to BLE, MQTT over TLS, Matter over Thread, and Zigbee. The project keeps the control rules portable so that different firmware applications can reuse them.

## Firmware applications

Each application has its own entry point, SDK configuration, and firmware image. Select the application to build and load onto the ESP32-C6.

| Application | What it demonstrates | Implementation |
| --- | --- | --- |
| [ESP-IDF labs and controller](firmware/esp-idf/README.md) | Peripheral interfaces, RISC-V debugging, FreeRTOS, custom BLE GATT, and Wi-Fi/MQTT over TLS | C, ESP-IDF |
| [Thread lab](firmware/thread/README.md) | Joining a Thread network and diagnosing IPv6 connectivity through an OpenThread Border Router | C, ESP-IDF and OpenThread |
| [Matter over Thread](firmware/matter/README.md) | Standard temperature, pressure, and light endpoints for Home Assistant | C++ adapter with a C controller and drivers, ESP-IDF and ESP-Matter |
| [Zigbee](firmware/zigbee/README.md) | LED, temperature, and pressure in Home Assistant through Zigbee2MQTT | C, ESP-IDF and Espressif Zigbee SDK |
| [Zephyr](firmware/zephyr/README.md) | Portable controller, DS18B20, custom BLE service, and USB-JTAG debugging | C, Zephyr |

## Architecture

```mermaid
flowchart TB
    Inputs["Board I/O<br/>Button and supported sensors"]
    Adapters["Firmware adapter<br/>GPIO, sampling, queue, and protocol handlers"]
    Rules["Shared controller in C<br/>Mode, hysteresis, sample validity"]
    LED["Physical LED"]
    Client["Phone, MQTT client or Home Assistant"]
    Inputs --> Adapters
    Client <-->|"Selected firmware protocol"| Adapters
    Adapters -->|"Events and commands"| Rules
    Rules -->|"Output decision and state"| Adapters
    Adapters --> LED
```

The controller has no SDK, RTOS, or network dependency. Each controller
application owns its runtime and translates input into controller operations.
The Thread CLI is a connectivity lab. It runs independently of the controller.

## Shared code and host tools

- [`shared/controller`](shared/controller) provides the C rules for AUTO and MANUAL modes, temperature hysteresis, and safe output on sensor loss. Firmware links the library. It can also be compiled and tested on a laptop without the device SDK.
- [`tools`](tools) contains programs run on the development host, including build scripts and MQTT/TLS utilities.

## Thread and IPv6 routing

The Thread lab brings the ESP32-C6 onto the mesh and exposes an OpenThread console for inspecting roles, neighbors, and addresses. The Raspberry Pi routes IPv6 between the home LAN and Thread. Its USB radio handles IEEE 802.15.4 frames while OpenThread Border Router (OTBR) runs on the Pi's Yocto image.

```mermaid
flowchart LR
    Laptop["Ubuntu laptop<br/>IPv6 diagnostics"]
    subgraph Gateway["Thread border router"]
        Pi["Raspberry Pi<br/>Yocto and OTBR"]
        Radio["SONOFF PMG24<br/>Radio co-processor"]
        Pi <-->|"Spinel over USB serial"| Radio
    end
    C6["ESP32-C6<br/>OpenThread CLI and native radio"]

    Laptop <-->|"IPv6 over the Wi-Fi LAN"| Pi
    Radio <-->|"Thread over IEEE 802.15.4"| C6
```

An IPv6 ping from the laptop follows this route to the ESP32-C6. The same network path carries application traffic in the next stage.

## Matter over Thread

The Android Companion app uses Bluetooth Low Energy (BLE) for initial discovery and secure setup. Home Assistant's Matter Server adds the device to its fabric, the trust domain for Matter operations. Once the device joins Thread, operational discovery and Matter traffic use IPv6 through OTBR.

```mermaid
sequenceDiagram
    actor User
    participant Phone as Android Companion
    participant HA as Home Assistant Matter Server
    participant Pi as Raspberry Pi OTBR
    participant Node as ESP32-C6 OpenRoom Matter

    User->>Phone: Scan setup QR or enter code
    Phone->>Node: Discover over BLE and establish setup session
    Phone->>HA: Coordinate commissioning
    Note over Phone,Node: Attestation, fabric credentials, and Thread network settings
    Node->>Pi: Join Thread over IEEE 802.15.4
    Note over HA,Node: Operational discovery and IPv6 traffic via the LAN and OTBR
    HA->>Node: Establish secure operational session and complete commissioning
    HA->>Node: Send On/Off commands and subscribe to attributes
    Node-->>HA: Report temperature, pressure, and LED state
```

The DS18B20 supplies temperature for the shared controller. The LPS25HB reports absolute pressure independently. The external LED shows the controller output, and a local button can change the output and trigger a Matter report. This prototype uses development attestation credentials.

## Zigbee and Home Assistant

```mermaid
flowchart TB
    Node["ESP32-C6<br/>LED, temperature and pressure"]
    Radio["SONOFF PMG24<br/>Zigbee coordinator"]
    Z2M["Raspberry Pi<br/>Zigbee2MQTT and OpenRoom converter"]
    Broker["Mosquitto MQTT broker"]
    HA["Home Assistant<br/>MQTT discovery, state and controls"]
    Node <-->|"Zigbee commands and attribute reports"| Radio
    Radio <-->|"Ember protocol over USB serial"| Z2M
    Z2M <-->|"MQTT topics"| Broker
    Broker <-->|"MQTT topics"| HA
```

Zigbee2MQTT maps the device's Zigbee attributes to MQTT messages and publishes
the discovery configuration for Home Assistant. The OpenRoom converter defines
the supported endpoints and configures reporting.

## Development

See the [build and test setup](docs/reproduce.md) and
[prototype connections](hardware/connections.md). The
[VS Code workspace](docs/OpenRoomNode.code-workspace) groups the firmware
applications. The [verification matrix](docs/verification.md) records
the hardware evidence, CI results, and remaining gaps.

To run the portable controller tests from the repository root with a host C compiler:

```sh
cc -std=c11 -Wall -Wextra -Ishared/controller shared/controller/controller.c shared/controller/tests/test_controller.c -lm -o /tmp/openroom-controller-tests
/tmp/openroom-controller-tests
```

## Known limitations

- Each firmware variant is flashed separately. The lab uses one PMG24 adapter
  for Thread or Zigbee, with different adapter firmware for each.
- The standalone Thread CLI requires manual start after reboot.
- Matter uses development attestation credentials. The photoresistor ADC
  input has not been validated on hardware.

## License

OpenRoom Node's own code and documentation are available under the
[MIT License](LICENSE). Third-party SDKs, tools, and dependencies retain
their upstream licenses.
