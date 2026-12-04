#include "controller_runtime.h"

#include "board_io.h"

#include <zephyr/kernel.h>
#include <zephyr/sys/atomic.h>
#include <zephyr/sys/printk.h>


enum { EVENT_QUEUE_LENGTH = 8, US_PER_MS = 1000 };

typedef enum {
    EVENT_BUTTON,
    EVENT_SAMPLE,
    EVENT_SENSOR_FAULT,
    EVENT_BLE_REQUEST,
} event_kind_t;

typedef struct {
    event_kind_t kind;
#if defined(CONFIG_THREAD_ANALYZER)
    uint32_t queued_cycles;
#endif
    union {
        controller_command_t command;
        controller_request_t request;
        struct {
            int32_t millidegrees;
            uint64_t measured_at_us;
        } sample;
    };
} controller_event_t;

K_MSGQ_DEFINE(controller_events, sizeof(controller_event_t), EVENT_QUEUE_LENGTH, 8);

static controller_t state;
static controller_result_t request_result;
static controller_snapshot_t snapshot;
static atomic_t request_session;
static struct k_spinlock snapshot_lock;

/* Uruchamia wspólny kontroler i jego migawkę przed reklamowaniem BLE. */
void controller_runtime_init(void)
{
    controller_init(&state);
    snapshot.state = state;
}

/* Kopiuje spójny stan dla czytelnika. Blokada obejmuje tylko kopię danych. */
controller_snapshot_t controller_runtime_snapshot(void)
{
    k_spinlock_key_t key = k_spin_lock(&snapshot_lock);
    controller_snapshot_t copy = snapshot;
    k_spin_unlock(&snapshot_lock, key);
    return copy;
}

/* Przekazuje bieżący stan bez czekania na klienta BLE. */
static bool update_snapshot(void)
{
    bool changed = state.mode != snapshot.state.mode || state.output_on != snapshot.state.output_on ||
                   state.sample_valid != snapshot.state.sample_valid ||
                   state.temperature_c != snapshot.state.temperature_c ||
                   request_result.session != snapshot.result.session ||
                   request_result.id != snapshot.result.id ||
                   request_result.kind != snapshot.result.kind ||
                   request_result.code != snapshot.result.code;
    k_spinlock_key_t key = k_spin_lock(&snapshot_lock);
    snapshot = (controller_snapshot_t){.state = state, .result = request_result};
    k_spin_unlock(&snapshot_lock, key);
    return changed;
}

/* Workqueue przycisku nie czeka na miejsce w kolejce kontrolera. */
int controller_runtime_post_button(controller_command_t command)
{
    const controller_event_t event = {
        .kind = EVENT_BUTTON, .command = command,
#if defined(CONFIG_THREAD_ANALYZER)
        .queued_cycles = k_cycle_get_32(),
#endif
    };
    return k_msgq_put(&controller_events, &event, K_NO_WAIT);
}

/* Tylko wątek sondy może czekać na miejsce, aby przekazać także błąd odczytu. */
int controller_runtime_post_sample(bool valid, int32_t millidegrees, uint64_t measured_at_us)
{
    const controller_event_t event = {
        .kind = valid ? EVENT_SAMPLE : EVENT_SENSOR_FAULT,
        .sample = {.millidegrees = millidegrees, .measured_at_us = measured_at_us},
    };
    return k_msgq_put(&controller_events, &event, K_FOREVER);
}

/* Zmienia kontekst wyników, żeby poprzednie połączenie nie ujawniało odpowiedzi. */
void controller_runtime_new_session(void)
{
    atomic_inc(&request_session);
}

/* Zwraca identyfikator bieżącej sesji używany przy kolejkowaniu i kodowaniu wyniku. */
uint32_t controller_runtime_session(void)
{
    return (uint32_t)atomic_get(&request_session);
}

/* Callback GATT kopiuje żądanie i zwraca natychmiast, również przy pełnej kolejce. */
int controller_runtime_post_request(const controller_request_t *request)
{
    const controller_event_t event = {
        .kind = EVENT_BLE_REQUEST, .request = *request,
#if defined(CONFIG_THREAD_ANALYZER)
        .queued_cycles = k_cycle_get_32(),
#endif
    };
    return k_msgq_put(&controller_events, &event, K_NO_WAIT);
}

/* Decyzja i wynik powstają wyłącznie w wątku kontrolera. */
static void apply_request(const controller_request_t *request, uint64_t now_us)
{
    if (request->session != controller_runtime_session()) {
        return;
    }

    controller_result_code_t code = CONTROLLER_RESULT_REJECTED;
    if (request->kind == CONTROLLER_REQUEST_THRESHOLDS) {
        controller_config_t config = {
            .lower_c = request->thresholds.lower / 100.0,
            .upper_c = request->thresholds.upper / 100.0,
        };
        if (controller_configure(&state, config, now_us)) {
            code = CONTROLLER_RESULT_APPLIED;
        }
    } else if (request->kind == CONTROLLER_REQUEST_COMMAND) {
        if (controller_command(&state, request->command, now_us)) {
            code = CONTROLLER_RESULT_APPLIED;
        } else if (request->command == CONTROLLER_MANUAL_ON && !state.sample_valid) {
            code = CONTROLLER_RESULT_NO_SAMPLE;
        }
    }

    request_result = (controller_result_t){
        .session = request->session, .id = request->id, .kind = request->kind, .code = code,
    };
    printk("OpenRoom BLE: request %02x kind=%u result=%u\n",
           (unsigned)request->id, (unsigned)request->kind, (unsigned)code);
}

/* Wybudza kontroler przy wygaśnięciu próbki nawet bez zdarzeń od producentów. */
static k_timeout_t next_wait(const controller_t *state, uint64_t now_us)
{
    if (!state->sample_valid) {
        return K_FOREVER;
    }

    uint64_t age_us = now_us - state->sample_at_us;
    if (age_us >= CONTROLLER_SAMPLE_MAX_AGE_US) {
        return K_NO_WAIT;
    }
    return K_USEC(CONTROLLER_SAMPLE_MAX_AGE_US - age_us);
}

#if defined(CONFIG_THREAD_ANALYZER)
/* Raportuje czas po udanym zapisie GPIO, przed pozostałymi logami zdarzenia. */
static void report_button_transition(uint32_t queued_cycles)
{
    uint32_t elapsed = k_cycle_get_32() - queued_cycles;
    printk("OpenRoom metrics: button event-to-write=%u us\n",
           (unsigned)k_cyc_to_us_floor32(elapsed));
}
#endif

/* Główny wątek jest właścicielem stanu kontrolera i fizycznego wyjścia LED. */
int controller_runtime_run(void (*on_change)(void))
{
    bool led_on = false;
    bool valid = false;

    for (;;) {
        controller_event_t event;
        uint64_t now_us = (uint64_t)k_uptime_get() * US_PER_MS;
        int result = k_msgq_get(&controller_events, &event, next_wait(&state, now_us));
        now_us = (uint64_t)k_uptime_get() * US_PER_MS;
        controller_tick(&state, now_us);
        const bool button_event = result == 0 && event.kind == EVENT_BUTTON;
#if defined(CONFIG_THREAD_ANALYZER)
        const bool ble_event = result == 0 && event.kind == EVENT_BLE_REQUEST &&
                               event.request.session == controller_runtime_session();
#endif
        bool button_accepted = false;

        if (result == 0) {
            switch (event.kind) {
            case EVENT_BUTTON:
                button_accepted = controller_command(&state, event.command, now_us);
                break;
            case EVENT_SAMPLE:
                controller_sample(&state, event.sample.millidegrees / 1000.0,
                                  event.sample.measured_at_us, now_us);
                break;
            case EVENT_SENSOR_FAULT:
                controller_fault(&state);
                break;
            case EVENT_BLE_REQUEST:
                apply_request(&event.request, now_us);
                break;
            }
        }

        if (valid != state.sample_valid) {
            valid = state.sample_valid;
            printk("OpenRoom controller: sample %s\n", valid ? "valid" : "invalid");
        }
        if (led_on != state.output_on) {
            result = board_led_set(state.output_on);
            if (result != 0) {
                return result;
            }
#if defined(CONFIG_THREAD_ANALYZER)
            if (button_event && button_accepted && event.command == CONTROLLER_MANUAL_TOGGLE) {
                report_button_transition(event.queued_cycles);
            } else if (ble_event && event.request.kind == CONTROLLER_REQUEST_COMMAND) {
                /* To pomiar lokalny po dostarczeniu zapisu GATT do aplikacji. */
                uint32_t elapsed = k_cycle_get_32() - event.queued_cycles;
                printk("OpenRoom metrics: BLE id=%02x event-to-write=%u us\n",
                       (unsigned)event.request.id, (unsigned)k_cyc_to_us_floor32(elapsed));
            }
#endif
            led_on = state.output_on;
            printk("OpenRoom controller: LED %s\n", led_on ? "ON" : "OFF");
        }
        if (button_event) {
            printk("OpenRoom controller: button %s %s\n",
                   event.command == CONTROLLER_USE_AUTO ? "AUTO" : "TOGGLE",
                   button_accepted ? "accepted" : "rejected");
        }
        if (update_snapshot()) {
            on_change();
        }
    }
}
