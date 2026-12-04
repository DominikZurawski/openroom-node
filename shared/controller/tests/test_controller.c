#include <assert.h>
#include <stdio.h>

#define CONTROLLER_CHECK(condition) assert(condition)
#include "controller_cases.h"

int main(void)
{
    controller_case_hysteresis();
    controller_case_expiration_and_manual();
    controller_case_command_order();
    controller_case_fault_and_recovery();
    controller_case_config_and_restart();
    puts("5 controller test groups passed");
    return 0;
}
