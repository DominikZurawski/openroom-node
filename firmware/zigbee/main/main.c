#include "app_io.h"
#include "zigbee_network.h"
#include "esp_err.h"
#include "nvs_flash.h"

/* Przygotowuje płytkę i NVS przed uruchomieniem stosu Zigbee. */
void app_main(void)
{
    app_io_init();
    ESP_ERROR_CHECK(nvs_flash_init());
    zigbee_network_start();
}
