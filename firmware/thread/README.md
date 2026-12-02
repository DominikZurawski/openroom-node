# OpenRoom Node — Thread lab

This application provides a UART OpenThread console on the ESP32-C6. It uses the chip's native IEEE 802.15.4 radio to join a Thread mesh. An OpenThread Border Router on the LAN routes IPv6 between the mesh and infrastructure network. Use this application to inspect roles, neighbors, IPv6 addresses, and reachability before adding an application protocol.

## Build and run

Open the [VS Code workspace](../../docs/OpenRoomNode.code-workspace) and use **Tasks: Run Task → OpenRoom Thread: Build**. Select the correct serial port in the Flash and Monitor tasks before using them.

For a terminal build, activate ESP-IDF v5.5.6 and run the following from the repository root. Replace `PORT` with the board's UART serial port.

```sh
cd firmware/thread
idf.py -B build-c6-thread -D IDF_TARGET=esp32c6 build
idf.py -B build-c6-thread -p PORT flash monitor
```

## Join a network

Load the authorized network's Active Operational Dataset using `ot dataset set active DATASET_HEX` in the local UART console with logging off. It contains network keys and should stay out of logs and version control. Then run the following in the `openroom-thread>` console.

```text
ot ifconfig up
ot thread start
ot state
ot ipaddr
ot neighbor table
```

The dataset persists in NVS. This lab leaves the interface and Thread startup under manual control. Use the same two startup commands after reboot to rejoin with the saved dataset.

[ESP-IDF v5.5.6 OpenThread documentation](https://docs.espressif.com/projects/esp-idf/en/v5.5.6/esp32c6/api-guides/openthread.html)
