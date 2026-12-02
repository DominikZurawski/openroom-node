cmake_minimum_required(VERSION 3.16)

if(NOT DEFINED ENV{ESP_MATTER_PATH})
    message(FATAL_ERROR "Uruchom export.sh z przypiętego ESP-Matter.")
endif()

set(ESP_MATTER_PATH "$ENV{ESP_MATTER_PATH}")
set(MATTER_SDK_PATH "${ESP_MATTER_PATH}/connectedhomeip/connectedhomeip")
set(ENV{ESP_MATTER_DEVICE_PATH} "${ESP_MATTER_PATH}/device_hal/device/esp32c6_devkit_c")

# ESP-Matter examples/light definiuje flash 4 MB, tablicę partycji pod 0xC000 i BLE do commissioning.
# Profil c6_thread włącza OpenThread na natywnym radiu ESP32-C6 i wyłącza stację Wi-Fi.
# Lokalny sdkconfig.defaults zwiększa limit do czterech (root, LED, temperatura i ciśnienie).
set(SDKCONFIG_DEFAULTS
    "${ESP_MATTER_PATH}/examples/light/sdkconfig.defaults"
    "${ESP_MATTER_PATH}/examples/light/sdkconfig.defaults.c6_thread"
    "${CMAKE_CURRENT_LIST_DIR}/sdkconfig.defaults")

# GN buduje bibliotekę connectedhomeip. Podpowiedź wskazuje narzędzie z instalacji SDK
# także wtedy, gdy VS Code uruchomiono bez wykonania export.sh w powłoce.
find_program(GN_EXECUTABLE NAMES gn
    HINTS "${MATTER_SDK_PATH}/.environment/cipd/packages/pigweed")

if(NOT DEFINED IDF_TARGET AND NOT DEFINED ENV{IDF_TARGET})
    set(IDF_TARGET esp32c6)
endif()

include($ENV{IDF_PATH}/tools/cmake/project.cmake)
include($ENV{ESP_MATTER_DEVICE_PATH}/esp_matter_device.cmake)

list(APPEND EXTRA_COMPONENT_DIRS
    "${MATTER_SDK_PATH}/config/esp32/components"
    "${ESP_MATTER_PATH}/components"
    "${ESP_MATTER_PATH}/device_hal/device"
    ${extra_components_dirs_append}
    "${CMAKE_CURRENT_LIST_DIR}/../../shared/controller")

project(openroom_matter)

if(CONFIG_ESP_MATTER_MAX_DYNAMIC_ENDPOINT_COUNT LESS 4)
    message(FATAL_ERROR "W sdkconfig ustaw CONFIG_ESP_MATTER_MAX_DYNAMIC_ENDPOINT_COUNT=4 dla root, LED, temperatury i ciśnienia.")
endif()

idf_build_set_property(CXX_COMPILE_OPTIONS "-std=gnu++17;-Os;-DCHIP_HAVE_CONFIG_H;-Wno-overloaded-virtual" APPEND)
idf_build_set_property(C_COMPILE_OPTIONS "-Os" APPEND)
idf_build_set_property(COMPILE_OPTIONS "-Wno-format-nonliteral;-Wno-format-security" APPEND)
