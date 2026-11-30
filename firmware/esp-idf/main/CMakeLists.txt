set(ble_sources)
if(CONFIG_OPENROOM_BLE_DISCOVERY)
    set(ble_sources "ble_discovery.c" "ble_status_led.c")
endif()

idf_component_register(
    SRCS "main.c" "gpio_lab.c" "debug_lab.c" "lps25hb.c" "ds18b20.c" "light_adc.c" ${ble_sources}
    PRIV_REQUIRES esp_system log esp_driver_gpio esp_driver_i2c esp_timer esp_adc bt nvs_flash
)

if(CONFIG_OPENROOM_LOCAL_CONTROLLER OR CONFIG_OPENROOM_BLE_DISCOVERY)
    set(controller_dir "${CMAKE_CURRENT_LIST_DIR}/../../../shared/controller")
    target_sources(${COMPONENT_LIB} PRIVATE "local_controller.c" "rtos_experiments.c" "${controller_dir}/controller.c")
    target_include_directories(${COMPONENT_LIB} PRIVATE "${controller_dir}")
endif()
