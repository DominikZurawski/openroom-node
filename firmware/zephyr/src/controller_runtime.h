#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "controller.h"

typedef enum {
    CONTROLLER_REQUEST_NONE = 0,
    CONTROLLER_REQUEST_THRESHOLDS = 1,
    CONTROLLER_REQUEST_COMMAND = 2,
} controller_request_kind_t;

typedef enum {
    CONTROLLER_RESULT_NONE = 0,
    CONTROLLER_RESULT_APPLIED = 1,
    CONTROLLER_RESULT_NO_SAMPLE = 2,
    CONTROLLER_RESULT_REJECTED = 3,
} controller_result_code_t;

typedef struct {
    uint32_t session;
    uint8_t id;
    controller_request_kind_t kind;
    union {
        controller_command_t command;
        struct {
            int16_t lower;
            int16_t upper;
        } thresholds;
    };
} controller_request_t;

typedef struct {
    uint32_t session;
    uint8_t id;
    controller_request_kind_t kind;
    controller_result_code_t code;
} controller_result_t;

typedef struct {
    controller_t state;
    controller_result_t result;
} controller_snapshot_t;

int controller_runtime_post_button(controller_command_t command);
int controller_runtime_post_sample(bool valid, int32_t millidegrees, uint64_t measured_at_us);
int controller_runtime_post_request(const controller_request_t *request);
void controller_runtime_init(void);
controller_snapshot_t controller_runtime_snapshot(void);
void controller_runtime_new_session(void);
uint32_t controller_runtime_session(void);
int controller_runtime_run(void (*on_change)(void));
