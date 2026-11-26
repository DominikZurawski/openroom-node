idf_component_register(
    SRCS "main.c" "gpio_lab.c" "debug_lab.c"
    PRIV_REQUIRES esp_system log esp_driver_gpio esp_timer
)
