idf_component_register(
    SRCS "main.c" "gpio_lab.c" "debug_lab.c" "lps25hb.c" "ds18b20.c" "light_adc.c"
    PRIV_REQUIRES esp_system log esp_driver_gpio esp_driver_i2c esp_timer esp_adc
)

if(CONFIG_OPENROOM_LOCAL_CONTROLLER)
    set(controller_dir "${CMAKE_CURRENT_LIST_DIR}/../../../shared/controller")
    target_sources(${COMPONENT_LIB} PRIVATE "local_controller.c" "rtos_experiments.c" "${controller_dir}/controller.c")
    target_include_directories(${COMPONENT_LIB} PRIVATE "${controller_dir}")
endif()
