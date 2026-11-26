#include "controller.h"

#include <assert.h>
#include <math.h>
#include <stdio.h>

static void test_hysteresis(void)
{
    controller_t controller;
    controller_init(&controller);
    assert(controller_sample(&controller, 25.0, 0, 0));
    assert(!controller.output_on);
    assert(controller_sample(&controller, 26.0, 1, 1));
    assert(controller.output_on);
    assert(controller_sample(&controller, 25.0, 2, 2));
    assert(controller.output_on);
    assert(controller_sample(&controller, 24.0, 3, 3));
    assert(!controller.output_on);
}

static void test_expiration_and_manual(void)
{
    controller_t controller;
    controller_init(&controller);
    assert(!controller_command(&controller, CONTROLLER_MANUAL_ON, 0));
    assert(controller.mode == CONTROLLER_AUTO);
    assert(controller_sample(&controller, 25.0, 0, 0));
    assert(controller_command(&controller, CONTROLLER_MANUAL_ON, 4999000));
    assert(controller.output_on && controller.mode == CONTROLLER_MANUAL);
    assert(!controller_command(&controller, CONTROLLER_MANUAL_ON, 5000000));
    assert(!controller.output_on && !controller.sample_valid);
    assert(controller_sample(&controller, 26.0, 5000001, 5000001));
    assert(!controller.output_on);
    assert(controller_command(&controller, CONTROLLER_USE_AUTO, 5000001));
    assert(controller.output_on && controller.mode == CONTROLLER_AUTO);
}

static void test_command_order(void)
{
    controller_t controller;
    controller_init(&controller);
    assert(controller_sample(&controller, 25.0, 10, 10));
    assert(controller_command(&controller, CONTROLLER_MANUAL_TOGGLE, 11));
    assert(controller.output_on);
    assert(controller_command(&controller, CONTROLLER_MANUAL_OFF, 12));
    assert(!controller.output_on);
    assert(controller_command(&controller, CONTROLLER_MANUAL_ON, 13));
    assert(controller_sample(&controller, 23.0, 14, 14));
    assert(controller.output_on);
    assert(controller_command(&controller, CONTROLLER_USE_AUTO, 15));
    assert(!controller.output_on && controller.mode == CONTROLLER_AUTO);
}

static void test_fault_and_recovery(void)
{
    controller_t controller;
    controller_init(&controller);
    assert(controller_sample(&controller, 26.0, 10, 10));
    assert(controller.output_on);
    controller_fault(&controller);
    assert(!controller.output_on && !controller.sample_valid);
    assert(controller_sample(&controller, 25.0, 11, 11));
    assert(!controller.output_on);
    assert(!controller_sample(&controller, 26.0, 10, 12));
    assert(controller.sample_valid);
    assert(!controller_sample(&controller, NAN, 12, 12));
    assert(!controller.output_on && !controller.sample_valid);
    assert(!controller_sample(&controller, 30.0, 13, 5000013));
    assert(!controller_sample(&controller, 30.0, 5000015, 5000014));
    assert(!controller_sample(&controller, 126.0, 5000015, 5000015));
    assert(controller_sample(&controller, 30.0, 5000016, 5000016));
    assert(controller.output_on);
}

static void test_config_and_restart(void)
{
    controller_t controller;
    controller_init(&controller);
    assert(!controller_configure(&controller, (controller_config_t){26, 26}, 0));
    assert(!controller_configure(&controller, (controller_config_t){27, 26}, 0));
    assert(!controller_configure(&controller, (controller_config_t){24, INFINITY}, 0));
    assert(!controller_configure(&controller, (controller_config_t){-56, 26}, 0));
    assert(controller.config.lower_c == 24 && controller.config.upper_c == 26);
    assert(controller_sample(&controller, 25.0, 1, 1));
    assert(controller_configure(&controller, (controller_config_t){23, 25}, 1));
    assert(controller.output_on);
    assert(controller_command(&controller, CONTROLLER_MANUAL_ON, 2));
    controller_init(&controller);
    assert(controller.mode == CONTROLLER_AUTO && !controller.output_on && !controller.sample_valid);
    assert(controller.config.lower_c == 24 && controller.config.upper_c == 26);
}

int main(void)
{
    test_hysteresis();
    test_expiration_and_manual();
    test_command_order();
    test_fault_and_recovery();
    test_config_and_restart();
    puts("5 controller test groups passed");
    return 0;
}
