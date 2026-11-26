idf_component_register(
    SRCS "main.c" "gpio_lab.c" "debug_lab.c" "lps25hb.c" "ds18b20.c" "light_adc.c"
    PRIV_REQUIRES esp_system log esp_driver_gpio esp_driver_i2c esp_timer esp_adc
)
