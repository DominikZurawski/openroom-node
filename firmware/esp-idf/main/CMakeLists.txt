set(ble_sources)
if(CONFIG_OPENROOM_BLE_DISCOVERY)
    set(ble_sources "ble_discovery.c" "ble_status_led.c")
endif()

set(network_sources)
if(CONFIG_OPENROOM_WIFI_PROVISIONING)
    set(network_sources "wifi_setup.c" "mqtt_link.c")
    list(APPEND ble_sources "ble_status_led.c")
endif()

# ESP-IDF odczytuje zależności komponentów przed załadowaniem konfiguracji Kconfig.
idf_component_register(
    SRCS "main.c" "gpio_lab.c" "debug_lab.c" "lps25hb.c" "ds18b20.c" "light_adc.c" ${ble_sources} ${network_sources}
    PRIV_REQUIRES esp_system log esp_driver_gpio esp_driver_i2c esp_timer esp_adc bt nvs_flash
                  esp_event esp_hw_support esp_netif esp_wifi wifi_provisioning mqtt mbedtls
)

if(CONFIG_OPENROOM_LOCAL_CONTROLLER OR CONFIG_OPENROOM_BLE_DISCOVERY OR CONFIG_OPENROOM_WIFI_PROVISIONING)
    set(controller_dir "${CMAKE_CURRENT_LIST_DIR}/../../../shared/controller")
    target_sources(${COMPONENT_LIB} PRIVATE "local_controller.c" "rtos_experiments.c" "${controller_dir}/controller.c")
    target_include_directories(${COMPONENT_LIB} PRIVATE "${controller_dir}")
endif()
