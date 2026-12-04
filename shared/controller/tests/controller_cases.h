#pragma once

#include "controller.h"

#include <math.h>

/* Wspólne scenariusze używają asercji dostarczonej przez host albo Ztest. */
static void controller_case_hysteresis(void)
{
    controller_t controller;
    controller_init(&controller);
    CONTROLLER_CHECK(controller_sample(&controller, 25.0, 0, 0));
    CONTROLLER_CHECK(!controller.output_on);
    CONTROLLER_CHECK(controller_sample(&controller, 26.0, 1, 1));
    CONTROLLER_CHECK(controller.output_on);
    CONTROLLER_CHECK(controller_sample(&controller, 25.0, 2, 2));
    CONTROLLER_CHECK(controller.output_on);
    CONTROLLER_CHECK(controller_sample(&controller, 24.0, 3, 3));
    CONTROLLER_CHECK(!controller.output_on);
}

static void controller_case_expiration_and_manual(void)
{
    controller_t controller;
    controller_init(&controller);
    CONTROLLER_CHECK(!controller_command(&controller, CONTROLLER_MANUAL_ON, 0));
    CONTROLLER_CHECK(controller.mode == CONTROLLER_AUTO);
    CONTROLLER_CHECK(controller_sample(&controller, 25.0, 0, 0));
    CONTROLLER_CHECK(controller_command(&controller, CONTROLLER_MANUAL_ON, 4999000));
    CONTROLLER_CHECK(controller.output_on && controller.mode == CONTROLLER_MANUAL);
    CONTROLLER_CHECK(!controller_command(&controller, CONTROLLER_MANUAL_ON, 5000000));
    CONTROLLER_CHECK(!controller.output_on && !controller.sample_valid);
    CONTROLLER_CHECK(controller_sample(&controller, 26.0, 5000001, 5000001));
    CONTROLLER_CHECK(!controller.output_on);
    CONTROLLER_CHECK(controller_command(&controller, CONTROLLER_USE_AUTO, 5000001));
    CONTROLLER_CHECK(controller.output_on && controller.mode == CONTROLLER_AUTO);
}

static void controller_case_command_order(void)
{
    controller_t controller;
    controller_init(&controller);
    CONTROLLER_CHECK(controller_sample(&controller, 25.0, 10, 10));
    CONTROLLER_CHECK(controller_command(&controller, CONTROLLER_MANUAL_TOGGLE, 11));
    CONTROLLER_CHECK(controller.output_on);
    CONTROLLER_CHECK(controller_command(&controller, CONTROLLER_MANUAL_OFF, 12));
    CONTROLLER_CHECK(!controller.output_on);
    CONTROLLER_CHECK(controller_command(&controller, CONTROLLER_MANUAL_ON, 13));
    CONTROLLER_CHECK(controller_sample(&controller, 23.0, 14, 14));
    CONTROLLER_CHECK(controller.output_on);
    CONTROLLER_CHECK(controller_command(&controller, CONTROLLER_USE_AUTO, 15));
    CONTROLLER_CHECK(!controller.output_on && controller.mode == CONTROLLER_AUTO);
}

static void controller_case_fault_and_recovery(void)
{
    controller_t controller;
    controller_init(&controller);
    CONTROLLER_CHECK(controller_sample(&controller, 26.0, 10, 10));
    CONTROLLER_CHECK(controller.output_on);
    controller_fault(&controller);
    CONTROLLER_CHECK(!controller.output_on && !controller.sample_valid);
    CONTROLLER_CHECK(controller_sample(&controller, 25.0, 11, 11));
    CONTROLLER_CHECK(!controller.output_on);
    CONTROLLER_CHECK(!controller_sample(&controller, 26.0, 10, 12));
    CONTROLLER_CHECK(controller.sample_valid);
    CONTROLLER_CHECK(!controller_sample(&controller, NAN, 12, 12));
    CONTROLLER_CHECK(!controller.output_on && !controller.sample_valid);
    CONTROLLER_CHECK(!controller_sample(&controller, 30.0, 13, 5000013));
    CONTROLLER_CHECK(!controller_sample(&controller, 30.0, 5000015, 5000014));
    CONTROLLER_CHECK(!controller_sample(&controller, 126.0, 5000015, 5000015));
    CONTROLLER_CHECK(controller_sample(&controller, 30.0, 5000016, 5000016));
    CONTROLLER_CHECK(controller.output_on);
}

static void controller_case_config_and_restart(void)
{
    controller_t controller;
    controller_init(&controller);
    CONTROLLER_CHECK(!controller_configure(&controller, (controller_config_t){26, 26}, 0));
    CONTROLLER_CHECK(!controller_configure(&controller, (controller_config_t){27, 26}, 0));
    CONTROLLER_CHECK(!controller_configure(&controller, (controller_config_t){24, INFINITY}, 0));
    CONTROLLER_CHECK(!controller_configure(&controller, (controller_config_t){-56, 26}, 0));
    CONTROLLER_CHECK(controller.config.lower_c == 24 && controller.config.upper_c == 26);
    CONTROLLER_CHECK(controller_sample(&controller, 25.0, 1, 1));
    CONTROLLER_CHECK(controller_configure(&controller, (controller_config_t){23, 25}, 1));
    CONTROLLER_CHECK(controller.output_on);
    CONTROLLER_CHECK(controller_command(&controller, CONTROLLER_MANUAL_ON, 2));
    controller_init(&controller);
    CONTROLLER_CHECK(controller.mode == CONTROLLER_AUTO && !controller.output_on && !controller.sample_valid);
    CONTROLLER_CHECK(controller.config.lower_c == 24 && controller.config.upper_c == 26);
}
