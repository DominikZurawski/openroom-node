# Prototype connections

The tested board is an ESP32-C6-DevKitC-1 with a WROOM-1 module and 8 MB flash.
GPIO numbers below refer to the ESP32-C6. Use a common ground.

| Part | ESP32-C6 connection | Evidence and constraints |
| --- | --- | --- |
| External LED | GPIO10 through 470 Ω to anode, cathode to GND | Active high in the controller builds. |
| External button | GPIO11 to GND when pressed | Active low with internal pull-up. |
| DS18B20 probe | DQ to GPIO18, VDD to 3V3, GND to GND | 4.7 kΩ from DQ to 3V3. Verify the lead order for your probe. |
| Pololu 2867 LPS25HB | SDA to GPIO22, SCL to GPIO23, VIN to 3V3, GND to GND | Default 7-bit I²C address `0x5D`. The module has pull-ups to VIN. |
| Photoresistor | Planned divider on GPIO2 / ADC1_CH2 | Hardware trial pending. Omit from the verified setup. |

The board has separate native USB and USB–UART connections. Use native USB
for built-in JTAG and the CP210x connection for the UART procedure.

[ESP32-C6 board guide](https://docs.espressif.com/projects/esp-dev-kits/en/latest/esp32c6/esp32-c6-devkitc-1/user_guide.html) · [DS18B20 datasheet](https://www.analog.com/media/en/technical-documentation/data-sheets/DS18B20.pdf) · [Pololu 2867 module](https://www.pololu.com/product/2867#using)
