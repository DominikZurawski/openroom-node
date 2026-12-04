# Kompilujemy sterowniki DS18B20 (1-Wire) i LPS25HB (I²C) z firmware/esp-idf/main.
set(sensor_dir "${CMAKE_CURRENT_LIST_DIR}/../../esp-idf/main")
idf_component_register(
    SRCS "main.cpp" "app_tasks.cpp" "board_io.cpp" "matter_model.cpp" "panel.cpp" "${sensor_dir}/ds18b20.c" "${sensor_dir}/lps25hb.c"
    PRIV_INCLUDE_DIRS "${sensor_dir}"
    PRIV_REQUIRES controller esp_matter esp_matter_console esp_driver_gpio esp_driver_i2c esp_timer nvs_flash
)
