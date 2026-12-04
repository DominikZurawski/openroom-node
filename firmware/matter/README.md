# OpenRoom Node — Matter over Thread

This application exposes temperature, absolute pressure, and an external LED as standard Matter endpoints for Home Assistant. BLE carries initial commissioning, and Thread carries operational Matter traffic over IPv6 through an OpenThread Border Router.

| Function | Matter interface | Hardware |
| --- | --- | --- |
| Temperature | Temperature Sensor with Temperature Measurement. `MeasuredValue` uses hundredths of a degree Celsius or `null` when unavailable. | DS18B20 on GPIO18 |
| Pressure | Pressure Sensor with Pressure Measurement. `MeasuredValue` uses 0.1 kPa steps (1 hPa) or `null` when unavailable. | LPS25HB over I²C on GPIO22/GPIO23 |
| LED | On/Off Light with `On`, `Off`, and `Toggle`. `OnOff` reflects the output state. | External LED on GPIO10 |
| Local control | The physical button changes the controller state. A short press toggles the LED in MANUAL. Hold for at least one second and release to resume AUTO. | Active-low button on GPIO11 |
| Identify | The onboard RGB indicator blinks blue for the requested interval. | Onboard RGB on GPIO8 |
| Factory reset | After boot, hold BOOT until the onboard RGB indicator turns amber (10 s), then release. This clears Matter membership and local Thread settings. | Onboard BOOT on GPIO9 |

The ESP-Matter adapter uses C++ to call the connectedhomeip data model and command APIs. The portable [controller](../../shared/controller), [DS18B20 driver](../esp-idf/main/ds18b20.c), and [LPS25HB driver](../esp-idf/main/lps25hb.c) remain in C. The controller applies temperature hysteresis in AUTO and turns the output off when temperature is invalid. The adapter reports the accepted output state to subscribers. Pressure is independent telemetry.

## Source layout

- `main.cpp` starts the panel, shared controller, NVS, and Matter over Thread.
- `matter_model.cpp` defines the endpoints, handles Matter commands, and reports attributes.
- `app_tasks.cpp` samples the sensors, debounces the button, and checks sample validity.
- `board_io.cpp` owns the external LED and button GPIO. `panel.cpp` owns BOOT and the onboard RGB LED.

Sensor reads run outside the CHIP stack lock. The tasks take that lock for
controller updates and attribute reporting, which serializes those operations
with the Matter command callbacks.

## Build on Ubuntu

Install ESP-IDF **v5.5.6** and prepare [ESP-Matter at revision `71d5d9b`](https://github.com/espressif/esp-matter/tree/71d5d9b787f71e9c3795bcadd19dd0a506b51b2c), including its host tools. Open the [VS Code workspace](../../docs/OpenRoomNode.code-workspace) and run **Tasks: Run Task → OpenRoom Matter: Build**. For a terminal build, run this from the repository root.

```bash
bash tools/matter/build.sh
```

The task and script use `build-c6-thread`. They look for ESP-Matter at `$HOME/esp-sdks/esp-matter-v1.6` and the ESP-IDF activation script at `$HOME/.espressif/tools/activate_idf_v5.5.6.sh`. Override these locations with `ESP_MATTER_PATH` and `OPENROOM_IDF_ACTIVATE` if needed.

To build through the ESP-IDF extension, run **ESP-IDF: Pick a Workspace Folder**, choose **matter (firmware)**, and select the v5.5.6 setup. Then use **ESP-IDF: Build your Project**. The folder settings point the extension to the same build directory and the default ESP-Matter checkout. Update `idf.customExtraVars.ESP_MATTER_PATH` in the folder settings if your checkout is elsewhere.

## Upload and monitor on Ubuntu

Use **Tasks: Run Task → OpenRoom Matter: Flash** to upload the existing build and **OpenRoom Matter: Monitor** to open UART at 115200. Enter the board's serial port in each task. In the ESP-IDF extension, select the Matter folder and the serial port, then use **ESP-IDF: Flash (UART) Your Project** and **ESP-IDF: Monitor Device**.

The image uses a 4 MB flash layout with two OTA slots and a separate NVS partition. When switching between applications, check flash layout and stored device settings before uploading. Commission the OpenRoom Node image into Home Assistant using a Thread-capable Matter setup. Keep commissioning codes and Thread credentials private.

[ESP-IDF extension guide for multiple projects](https://docs.espressif.com/projects/vscode-esp-idf-extension/en/latest/additionalfeatures/multiple-projects.html) · [ESP-IDF v5.5.6 partition tables](https://docs.espressif.com/projects/esp-idf/en/v5.5.6/esp32c6/api-guides/partition-tables.html)
