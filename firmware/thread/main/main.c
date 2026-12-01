/* Adaptacja przykładu ESP-IDF openthread/ot_cli (Espressif, CC0-1.0). */
#include "esp_console.h"
#include "esp_err.h"
#include "esp_event.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_openthread.h"
#include "esp_openthread_netif_glue.h"
#include "esp_vfs_eventfd.h"
#include "nvs_flash.h"

/* Inicjalizuje natywne radio i konsolę UART. Sieć uruchamia operator.
 * Błąd inicjalizacji NVS zatrzymuje start bez kasowania danych.
 */
void app_main(void)
{
    const esp_vfs_eventfd_config_t eventfd_config = {
        .max_fds = 3,
    };
    static const esp_openthread_config_t thread_config = {
        .netif_config = ESP_NETIF_DEFAULT_OPENTHREAD(),
        .platform_config = {
            .radio_config = { .radio_mode = RADIO_MODE_NATIVE },
            .host_config = { .host_connection_mode = HOST_CONNECTION_MODE_NONE },
            .port_config = {
                .storage_partition_name = "nvs",
                .netif_queue_size = 10,
                .task_queue_size = 10,
            },
        },
    };

    ESP_ERROR_CHECK(nvs_flash_init());
    ESP_ERROR_CHECK(esp_event_loop_create_default());
    ESP_ERROR_CHECK(esp_netif_init());
    ESP_ERROR_CHECK(esp_vfs_eventfd_register(&eventfd_config));
    esp_console_repl_t *repl = NULL;
    esp_console_dev_uart_config_t uart_config = ESP_CONSOLE_DEV_UART_CONFIG_DEFAULT();
    esp_console_repl_config_t repl_config = ESP_CONSOLE_REPL_CONFIG_DEFAULT();
    repl_config.prompt = "openroom-thread>";
    repl_config.max_cmdline_length = 256;

    // Przygotuj konsolę przed startem stosu, który rejestruje polecenie „ot”.
    ESP_ERROR_CHECK(esp_console_new_repl_uart(&uart_config, &repl_config, &repl));
    ESP_ERROR_CHECK(esp_openthread_start(&thread_config));
    ESP_LOGI("openroom_thread", "OpenThread UART ready. Type: ot state");
    ESP_ERROR_CHECK(esp_console_start_repl(repl));
}
