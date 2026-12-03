# Wariant Zigbee używa tego samego sterowników 1-Wire i I²C oraz kontrolera co Matter.
set(sensor_dir "${CMAKE_CURRENT_LIST_DIR}/../../esp-idf/main")
idf_component_register(
    SRCS "main.c" "app_io.c" "board_io.c" "zigbee_network.c" "zigbee_endpoints.c" "${sensor_dir}/ds18b20.c" "${sensor_dir}/lps25hb.c"
    PRIV_INCLUDE_DIRS "${sensor_dir}"
    PRIV_REQUIRES controller esp_driver_gpio esp_driver_i2c esp_timer nvs_flash
)
