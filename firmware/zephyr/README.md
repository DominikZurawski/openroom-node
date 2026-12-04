# OpenRoom Zephyr

ESP32-C6 variant of OpenRoom Node using Zephyr. The application uses a DS18B20 reading and a push button to drive an external LED
through the shared OpenRoom controller.

The workspace manifest pins Zephyr v4.5.0. Use Zephyr SDK 1.0.1 with the
RISC-V toolchain and select `esp32c6_devkitc/esp32c6/hpcore`. From an
initialized west workspace, build with:

```bash
west build -b esp32c6_devkitc/esp32c6/hpcore -d /path/to/OpenRoomNode/firmware/zephyr/build /path/to/OpenRoomNode/firmware/zephyr
```

`app.overlay` describes the LED and push button wiring. `src/board_io.c`
configures and accesses those pins through the Zephyr GPIO API.
`src/main.c` initializes board I/O and starts the controller loop.
`src/button.c` debounces GPIO edges in the system workqueue.
`src/controller_runtime.c` owns the controller and routes events from the message queue.

`src/temperature.c` reads the DS18B20 through the Zephyr Sensor API in a
dedicated thread.
