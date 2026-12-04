# OpenRoom Zigbee

ESP32-C6 firmware for the OpenRoom Node Zigbee variant. The device uses its
native IEEE 802.15.4 radio as a Zigbee End Device with its receiver enabled
while idle. It joins an existing Zigbee network and exposes an On/Off Light
endpoint with the model identifier `OpenRoom-ZB`.

## Build

Activate ESP-IDF **v5.5.6** and build from this directory:

```bash
idf.py build
```

The component manifest pins Espressif Zigbee SDK **2.1.0**. The project selects
`esp32c6` and expects **8 MiB** of flash. The partition table places the
application and Zigbee state in the upper half of flash.

Endpoint 1 exposes On/Off Light and drives the external LED. Endpoint 2
exposes Temperature Measurement using the DS18B20. Endpoint 3 exposes absolute
pressure from the LPS25HB in hPa. The shared controller
handles automatic and manual operation and keeps the output off when
a valid temperature sample is unavailable. The UART log records commands,
measurement results and sensor faults.

## Modules

- `main.c` initializes board I/O and persistent storage.
- `zigbee_network.c` starts the radio and handles joining and restart.
- `zigbee_endpoints.c` registers ZCL endpoints and maps On/Off requests.
- `app_io.c` serializes controller events and runs sensor and button tasks.
- `board_io.c` configures the GPIO pins and implements LED and button access.

The Zigbee2MQTT definition in `tools/zigbee/openroom-zb.mjs` configures binding
and reporting when Zigbee2MQTT provisions a matching device.

## Zigbee device model

One Zigbee node advertises three application endpoints under Home Automation
profile `0x0104`. The table lists the functional server cluster on each
endpoint.

| Endpoint | Device type | Server cluster | Example attribute |
| --- | --- | --- | --- |
| 1 | On/Off Light (`0x0100`) | On/Off (`0x0006`) | `OnOff = 1` for LED on |
| 2 | Temperature Sensor (`0x0302`) | Temperature Measurement (`0x0402`) | `MeasuredValue = 2262` for 22.62 °C |
| 3 | Pressure Sensor (`0x0305`) | Pressure Measurement (`0x0403`) | `MeasuredValue = 1027` for 1027 hPa |

The Basic cluster on endpoint 1 publishes manufacturer `OpenRoom` and
model identifier `OpenRoom-ZB`. The converter matches those two strings.
Zigbee2MQTT discovers the endpoint descriptors during interview and uses
the converter to configure reporting and announce entities to Home Assistant.
