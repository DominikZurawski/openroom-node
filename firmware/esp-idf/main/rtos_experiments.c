#include "rtos_experiments.h"

#include <inttypes.h>

#include "driver/gpio.h"
#include "esp_log.h"
#include "esp_task_wdt.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"
#include "freertos/task.h"

static const char *const TAG = "rtos_lab";
static QueueHandle_t edges;
static TaskHandle_t notify_receiver;
static SemaphoreHandle_t resource;
static TaskHandle_t inversion_high_task;
static TaskHandle_t inversion_medium_task;
static int64_t high_wait_us;
static bool medium_done;
static bool medium_done_when_acquired;

// W ISR zapisuje czas zbocza i prosi planistę o przełączenie, gdy obudził zadanie o wyższym priorytecie.
static void capture_edge(void *unused)
{
    (void)unused;
    const int64_t at = esp_timer_get_time();
    BaseType_t wake = pdFALSE;
    xQueueSendFromISR(edges, &at, &wake);
    if (wake) {
        portYIELD_FROM_ISR();
    }
}

// Mierzy opóźnienie ISR → zadanie, a po odczekaniu na ustanie drgań sprawdza stan GPIO.
static void receive_edges(void *unused)
{
    (void)unused;
    int64_t last_edge, accepted = 0;
    for (;;) {
        if (xQueueReceive(edges, &last_edge, portMAX_DELAY) != pdPASS) {
            continue;
        }
        const int64_t dispatched = esp_timer_get_time();
        if (accepted && last_edge - accepted < 30000) {
            continue;
        }
        accepted = last_edge;
        vTaskDelay(pdMS_TO_TICKS(30) + 1);
        if (gpio_get_level(GPIO_NUM_11) == 0) {
            ESP_LOGI(TAG, "ISR-to-task=%" PRId64 " us, input still pressed", dispatched - last_edge);
        }
    }
}

// Konfiguruje przerwanie od zbocza opadającego oraz kolejkę znaczników czasu.
static void isr_lab_start(void)
{
    const gpio_config_t input = {
        .pin_bit_mask = 1ULL << GPIO_NUM_11,
        .mode = GPIO_MODE_INPUT,
        .pull_up_en = GPIO_PULLUP_ENABLE,
        .intr_type = GPIO_INTR_NEGEDGE,
    };
    edges = xQueueCreate(8, sizeof(int64_t));
    ESP_ERROR_CHECK(edges ? ESP_OK : ESP_ERR_NO_MEM);
    ESP_ERROR_CHECK(gpio_config(&input));
    ESP_ERROR_CHECK(gpio_install_isr_service(0));
    ESP_ERROR_CHECK(xTaskCreate(receive_edges, "isr_receiver", 3072, NULL, 5, NULL)
                    == pdPASS ? ESP_OK : ESP_ERR_NO_MEM);
    ESP_ERROR_CHECK(gpio_isr_handler_add(GPIO_NUM_11, capture_edge, NULL));
}

// Odczytuje po kolei licznik powiadomień i maskę bitów, aby porównać oba tryby.
static void notification_task(void *unused)
{
    (void)unused;
    for (;;) {
        const uint32_t count = ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
        ESP_LOGI(TAG, "One wake-up consumed %" PRIu32 " counting notifications", count);
        uint32_t bits = 0;
        xTaskNotifyWait(0, UINT32_MAX, &bits, portMAX_DELAY);
        ESP_LOGI(TAG, "Three bit signals merged into value 0x%" PRIx32, bits);
    }
}

// Wysyła osobne serie powiadomień. Podnosi priorytet nadawcy na czas każdej serii,
// aby odbiorca dostał wszystkie sygnały przed rozpoczęciem ich obsługi.
static void notification_lab_start(void)
{
    ESP_ERROR_CHECK(xTaskCreate(notification_task, "notification", 3072, NULL, 2,
                                &notify_receiver) == pdPASS ? ESP_OK : ESP_ERR_NO_MEM);
    const UBaseType_t original_priority = uxTaskPriorityGet(NULL);
    for (;;) {
        vTaskPrioritySet(NULL, 3);
        for (unsigned i = 0; i < 3; ++i) {
            xTaskNotifyGive(notify_receiver);
        }
        vTaskPrioritySet(NULL, original_priority);
        vTaskPrioritySet(NULL, 3);
        xTaskNotify(notify_receiver, 1, eSetBits);
        xTaskNotify(notify_receiver, 1, eSetBits);
        xTaskNotify(notify_receiver, 2, eSetBits);
        vTaskPrioritySet(NULL, original_priority);
        vTaskDelay(pdMS_TO_TICKS(1000));
    }
}

// Symuluje obliczenia o ograniczonym czasie, bez dobrowolnego oddawania procesora.
static void bounded_work(int64_t duration_us)
{
    const int64_t deadline = esp_timer_get_time() + duration_us;
    while (esp_timer_get_time() < deadline) {
        // Deliberately keep this task ready for the scheduling experiment.
    }
}

// Mierzy czas oczekiwania zadania o wysokim priorytecie na wspólny zasób.
static void inversion_high(void *unused)
{
    (void)unused;
    ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
    const int64_t start = esp_timer_get_time();
    xSemaphoreTake(resource, portMAX_DELAY);
    high_wait_us = esp_timer_get_time() - start;
    medium_done_when_acquired = medium_done;
    xSemaphoreGive(resource);
    vTaskDelete(NULL);
}

// Symuluje pracę, która może opóźnić zadanie o niskim priorytecie trzymające zasób.
static void inversion_medium(void *unused)
{
    (void)unused;
    ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
    bounded_work(40000);
    medium_done = true;
    vTaskDelete(NULL);
}

// W zadaniu o niskim priorytecie zajmuje zasób i uruchamia dwa pozostałe zadania.
// Porównuje wpływ semafora binarnego i mutexu na czas oczekiwania.
static void inversion_trial(bool mutex)
{
    high_wait_us = 0;
    medium_done = false;
    medium_done_when_acquired = false;
    resource = mutex ? xSemaphoreCreateMutex() : xSemaphoreCreateBinary();
    ESP_ERROR_CHECK(resource ? ESP_OK : ESP_ERR_NO_MEM);
    if (!mutex) {
        xSemaphoreGive(resource);
    }
    xSemaphoreTake(resource, portMAX_DELAY);
    ESP_ERROR_CHECK(xTaskCreate(inversion_high, "inversion_high", 2048, NULL, 5,
                                &inversion_high_task) == pdPASS ? ESP_OK : ESP_ERR_NO_MEM);
    ESP_ERROR_CHECK(xTaskCreate(inversion_medium, "inversion_medium", 2048, NULL, 3,
                                &inversion_medium_task) == pdPASS ? ESP_OK : ESP_ERR_NO_MEM);
    xTaskNotifyGive(inversion_high_task);
    xTaskNotifyGive(inversion_medium_task);
    bounded_work(10000);
    xSemaphoreGive(resource);
    ESP_LOGI(TAG, "%s: high waited %" PRId64 " us, medium finished=%d",
             mutex ? "mutex" : "binary semaphore", high_wait_us, medium_done_when_acquired);
    vSemaphoreDelete(resource);
}

// Rejestruje bieżące zadanie w TWDT (watchdog) i pozwala upłynąć limitowi 2 s.
// Próba oczekuje raportu, podczas gdy planista może uruchamiać inne zadania.
static void watchdog_trial(void)
{
    const esp_task_wdt_config_t watchdog = {
        .timeout_ms = 2000,
        .idle_core_mask = 0,
        .trigger_panic = false,
    };
    esp_err_t result = esp_task_wdt_init(&watchdog);
    if (result == ESP_ERR_INVALID_STATE) {
        result = esp_task_wdt_reconfigure(&watchdog);
    }
    ESP_ERROR_CHECK(result);
    ESP_ERROR_CHECK(esp_task_wdt_add(NULL));
    ESP_LOGW(TAG, "Skipping TWDT feed while the scheduler remains active");
    vTaskDelay(pdMS_TO_TICKS(3000));
    ESP_ERROR_CHECK(esp_task_wdt_delete(NULL));
    ESP_LOGI(TAG, "Watchdog trial finished");
}

// Uruchamia samodzielną próbę i zwraca true. Dla 0 i 4 zwraca false,
// aby wystartował kontroler, w którym znajduje się próba przepełnienia kolejki.
bool rtos_experiment_start(int experiment)
{
    switch (experiment) {
    case 1:
        isr_lab_start();
        return true;
    case 2:
        notification_lab_start();
        return true;
    case 3:
        inversion_trial(false);
        inversion_trial(true);
        return true;
    case 5:
        watchdog_trial();
        return true;
    default:
        return false;
    }
}
