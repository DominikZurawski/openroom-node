#include "esp_log.h"
#include "esp_system.h"

static const char *const TAG = "openroom";

static const char *reset_reason_name(esp_reset_reason_t reason)
{
    switch (reason) {
    case ESP_RST_POWERON:
        return "power-on";
    case ESP_RST_EXT:
        return "external reset";
    case ESP_RST_SW:
        return "software restart";
    case ESP_RST_PANIC:
        return "panic";
    case ESP_RST_INT_WDT:
        return "interrupt watchdog";
    case ESP_RST_TASK_WDT:
        return "task watchdog";
    case ESP_RST_WDT:
        return "other watchdog";
    case ESP_RST_DEEPSLEEP:
        return "deep sleep";
    case ESP_RST_BROWNOUT:
        return "brownout";
    default:
        return "other or unknown";
    }
}

void app_main(void)
{
    const esp_reset_reason_t reason = esp_reset_reason();
    ESP_LOGI(TAG, "OpenRoom Node started (ESP-IDF %s)", esp_get_idf_version());
    ESP_LOGI(TAG, "Reset reason: %s (%d)", reset_reason_name(reason), (int)reason);
}
