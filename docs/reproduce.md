# Reproduce the build on Ubuntu

Run the commands from a clean checkout. Use separate build directories and
keep Wi-Fi credentials, TLS private keys, Thread datasets, and commissioning
data outside Git. The [CI workflow](../.github/workflows/ci.yml) builds without
device credentials or access to a board.

## ESP-IDF profiles

Install ESP-IDF v5.5.6 with ESP32-C6 tools, then source its `export.sh` in Bash.
Check the version with `idf.py --version`. See the [ESP-IDF v5.5.6 setup
guide](https://docs.espressif.com/projects/esp-idf/en/v5.5.6/esp32c6/get-started/index.html).
From the repository root:

```bash
repo="$PWD"
(
  cd "$repo/firmware/esp-idf"
  mkdir -p build-controller
  printf '%s\n' CONFIG_OPENROOM_LOCAL_CONTROLLER=y > build-controller/controller.defaults
  idf.py -B build-labs -D SDKCONFIG=build-labs/sdkconfig -D IDF_TARGET=esp32c6 build
  idf.py -B build-controller -D SDKCONFIG=build-controller/sdkconfig \
    '-DSDKCONFIG_DEFAULTS=sdkconfig.defaults;build-controller/controller.defaults' \
    -D IDF_TARGET=esp32c6 build
  idf.py -B build-ble -D SDKCONFIG=sdkconfig.ble.local \
    '-DSDKCONFIG_DEFAULTS=sdkconfig.defaults;sdkconfig.ble' -D IDF_TARGET=esp32c6 build
  idf.py -B build-wifi -D SDKCONFIG=sdkconfig.wifi.local \
    '-DSDKCONFIG_DEFAULTS=sdkconfig.defaults;sdkconfig.wifi' -D IDF_TARGET=esp32c6 build
)
(cd "$repo/firmware/thread" && idf.py -B build-c6-thread build)
(cd "$repo/firmware/zigbee" && idf.py -B build-c6-zigbee build)
```

These commands compile the images. For flashing and the BLE and MQTT setup
procedures, see the [ESP-IDF](../firmware/esp-idf/README.md),
[Thread](../firmware/thread/README.md), and [Zigbee](../firmware/zigbee/README.md)
application READMEs.

## Matter over Thread

Use ESP-IDF v5.5.6 and ESP-Matter commit
`71d5d9b787f71e9c3795bcadd19dd0a506b51b2c`. With ESP-IDF active:

```bash
repo="$PWD"
export ESP_MATTER_PATH="$HOME/esp-sdks/esp-matter-v1.6"
export OPENROOM_IDF_ACTIVATE="$IDF_PATH/export.sh"
git clone https://github.com/espressif/esp-matter.git "$ESP_MATTER_PATH"
(
  cd "$ESP_MATTER_PATH"
  git checkout --detach 71d5d9b787f71e9c3795bcadd19dd0a506b51b2c
  git submodule update --init --depth 1
  (cd connectedhomeip/connectedhomeip && ./scripts/checkout_submodules.py --platform esp32 linux --shallow)
  ./install.sh --no-host-tool
)
bash "$repo/tools/matter/build.sh"
```

Install the host dependencies listed by the [pinned ESP-Matter checkout](https://github.com/espressif/esp-matter/tree/71d5d9b787f71e9c3795bcadd19dd0a506b51b2c).
Use the [Matter application README](../firmware/matter/README.md) for flash
and monitor commands.

## Zephyr

Install Ubuntu host packages as listed by the CI workflow. From the repository
root, create a workspace for the pinned manifest:

```bash
repo="$PWD"
ws="$HOME/openroom-zephyr"
mkdir -p "$ws/manifest"
python3 -m venv "$ws/.venv"
source "$ws/.venv/bin/activate"
python -m pip install west==1.5.0
cp "$repo/firmware/zephyr/west.yml" "$ws/manifest/"
cd "$ws"
west init -l manifest
west update
west packages pip --install
west blobs fetch hal_espressif
west zephyr-export
west sdk install --version 1.0.1 --gnu-toolchains riscv64-zephyr-elf
west build -b esp32c6_devkitc/esp32c6/hpcore \
  -d "$repo/firmware/zephyr/build" "$repo/firmware/zephyr"
west twister -T "$repo/firmware/zephyr/tests/controller" \
  -p native_sim/native/64 --outdir "$repo/firmware/zephyr/build/twister"
```

The manifest selects Zephyr v4.5.0. West manages its modules and build commands.
Twister runs the tests on the Linux host. The [Zephyr README](../firmware/zephyr/README.md)
covers the target and board workflow.

## Gateway and test clients

Use Home Assistant with Matter Server and the Android Companion app for
Matter commissioning. For Zigbee, use the Raspberry Pi with Mosquitto and
Zigbee2MQTT, then connect Home Assistant to the broker. The Yocto images are
maintained in a [separate gateway repository](https://github.com/DominikZurawski/yocto-rpi-thread-border-router).
Thread uses the PMG24 as an OpenThread RCP. Zigbee uses it as an Ember
coordinator. Keep the Thread dataset backed up before changing lab modes.
Use nRF Connect on Android for the custom BLE service.
