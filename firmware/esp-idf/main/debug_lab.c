#include "debug_lab.h"

#include <stdbool.h>

static volatile bool debug_trigger_exception;
static volatile unsigned debug_result;

static __attribute__((noinline, noclone)) unsigned debug_sum(unsigned a, unsigned b)
{
    volatile unsigned sum = a + b;
    return sum;
}

static __attribute__((noinline, noclone)) void debug_illegal_instruction(void)
{
    __asm__ volatile (".word 0");
}

void debug_lab_step(unsigned seed)
{
    debug_result = debug_sum(seed, 7);
    if (debug_trigger_exception) {
        debug_trigger_exception = false;
        debug_illegal_instruction();
    }
}
