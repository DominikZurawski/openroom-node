#include "button.h"

#include "board_io.h"
#include "controller_runtime.h"

#include <zephyr/kernel.h>
#include <zephyr/sys/printk.h>

enum { BUTTON_DEBOUNCE_MS = 40, LONG_PRESS_MS = 1000 };

static bool pressed;
static int64_t pressed_at_ms;

/* Po ustaniu drgań styków krótki przycisk przełącza LED, a długi przywraca AUTO. */
static void button_debounced(struct k_work *work)
{
    ARG_UNUSED(work);

    int input = board_button_read();
    if (input < 0 || pressed == (input != 0)) {
        return;
    }
    pressed = input != 0;
    int64_t now_ms = k_uptime_get();
    if (pressed) {
        pressed_at_ms = now_ms;
        return;
    }

    controller_command_t command = now_ms - pressed_at_ms >= LONG_PRESS_MS
        ? CONTROLLER_USE_AUTO : CONTROLLER_MANUAL_TOGGLE;
    if (controller_runtime_post_button(command) != 0) {
        printk("OpenRoom button: controller queue full\n");
    }
}

K_WORK_DELAYABLE_DEFINE(button_work, button_debounced);

/* ISR jedynie przesuwa termin odczytu. Nie wywołuje kontrolera ani printk. */
static void button_edge(void)
{
    (void)k_work_reschedule(&button_work, K_MSEC(BUTTON_DEBOUNCE_MS));
}

/* Zapamiętuje początkowy stan wejścia i uruchamia obsługę obu zboczy. */
int button_start(void)
{
    int input = board_button_read();
    if (input < 0) {
        return input;
    }
    pressed = input != 0;
    pressed_at_ms = k_uptime_get();
    return board_button_enable_edges(button_edge);
}
