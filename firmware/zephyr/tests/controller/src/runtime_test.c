#include <errno.h>

#include <zephyr/kernel.h>
#include <zephyr/sys/atomic.h>
#include <zephyr/ztest.h>

#include "board_io.h"
#include "controller_runtime.h"

K_THREAD_STACK_DEFINE(runtime_stack, 2048);
K_SEM_DEFINE(snapshot_changed, 0, 1);

static struct k_thread runtime_thread;
static atomic_t simulated_led;

/* Zastępuje tylko fizyczny GPIO. Kolejka, wątek i zegar pozostają z Zephyra. */
int board_led_set(bool on)
{
    atomic_set(&simulated_led, on);
    return 0;
}

/* Budzi test po aktualizacji migawki przez właściwy wątek kontrolera. */
static void notify_test(void)
{
    k_sem_give(&snapshot_changed);
}

/* Uruchamia produkcyjną pętlę kontrolera w odrębnym wątku symulatora. */
static void run_controller(void *p1, void *p2, void *p3)
{
    ARG_UNUSED(p1);
    ARG_UNUSED(p2);
    ARG_UNUSED(p3);
    (void)controller_runtime_run(notify_test);
}

/* Czeka ograniczony czas na decyzję, bez polegania na opóźnieniu hosta. */
static controller_snapshot_t wait_for_snapshot(void)
{
    zassert_ok(k_sem_take(&snapshot_changed, K_SECONDS(1)));
    return controller_runtime_snapshot();
}

ZTEST(runtime, test_queue_and_safe_output)
{
    controller_runtime_init();
    controller_runtime_new_session();
    controller_request_t request = {
        .session = controller_runtime_session(),
        .id = 0x31,
        .kind = CONTROLLER_REQUEST_COMMAND,
        .command = CONTROLLER_MANUAL_ON,
    };

    for (unsigned i = 0; i < 7; ++i) {
        zassert_ok(controller_runtime_post_button(CONTROLLER_USE_AUTO));
    }
    zassert_ok(controller_runtime_post_button(CONTROLLER_MANUAL_OFF));
    zassert_equal(controller_runtime_post_request(&request), -ENOMSG);

    k_thread_create(&runtime_thread, runtime_stack, K_THREAD_STACK_SIZEOF(runtime_stack),
                    run_controller, NULL, NULL, NULL, K_PRIO_PREEMPT(0), 0, K_NO_WAIT);
    controller_snapshot_t snapshot = wait_for_snapshot();
    zassert_equal(snapshot.state.mode, CONTROLLER_MANUAL);
    zassert_false(snapshot.state.output_on);

    zassert_ok(controller_runtime_post_request(&request));
    snapshot = wait_for_snapshot();
    zassert_equal(snapshot.result.id, 0x31);
    zassert_equal(snapshot.result.code, CONTROLLER_RESULT_NO_SAMPLE);
    zassert_equal(atomic_get(&simulated_led), 0);

    zassert_ok(controller_runtime_post_sample(true, 22500, (uint64_t)k_uptime_get() * 1000));
    snapshot = wait_for_snapshot();
    zassert_true(snapshot.state.sample_valid);

    request.id = 0x32;
    zassert_ok(controller_runtime_post_request(&request));
    snapshot = wait_for_snapshot();
    zassert_equal(snapshot.result.code, CONTROLLER_RESULT_APPLIED);
    zassert_equal(atomic_get(&simulated_led), 1);

    zassert_ok(controller_runtime_post_sample(false, 0, 0));
    snapshot = wait_for_snapshot();
    zassert_false(snapshot.state.sample_valid);
    zassert_equal(atomic_get(&simulated_led), 0);
    k_thread_abort(&runtime_thread);
}

ZTEST_SUITE(runtime, NULL, NULL, NULL, NULL, NULL);
