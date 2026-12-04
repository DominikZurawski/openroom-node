cmake_minimum_required(VERSION 3.28.0)
find_package(Zephyr REQUIRED HINTS $ENV{ZEPHYR_BASE})
project(openroom_zephyr LANGUAGES C)

set(controller_dir "${CMAKE_CURRENT_LIST_DIR}/../../shared/controller")

target_sources(app PRIVATE
    src/main.c
    src/ble_radio.c
    src/ble_service.c
    src/board_io.c
    src/button.c
    src/controller_runtime.c
    src/temperature.c
    "${controller_dir}/controller.c"
)
target_include_directories(app PRIVATE "${controller_dir}")
