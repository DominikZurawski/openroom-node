#include <zephyr/ztest.h>

#define CONTROLLER_CHECK(condition) zassert_true((condition), #condition)
#include "controller_cases.h"

ZTEST(controller, test_hysteresis)
{
    controller_case_hysteresis();
}

ZTEST(controller, test_expiration_and_manual)
{
    controller_case_expiration_and_manual();
}

ZTEST(controller, test_command_order)
{
    controller_case_command_order();
}

ZTEST(controller, test_fault_and_recovery)
{
    controller_case_fault_and_recovery();
}

ZTEST(controller, test_config_and_restart)
{
    controller_case_config_and_restart();
}

ZTEST_SUITE(controller, NULL, NULL, NULL, NULL, NULL);
