#pragma once

#include <stdbool.h>
#include <stdint.h>

#define CONTROLLER_SAMPLE_MAX_AGE_US UINT64_C(5000000)

typedef enum {
    CONTROLLER_AUTO,
    CONTROLLER_MANUAL,
} controller_mode_t;

typedef enum {
    CONTROLLER_USE_AUTO,
    CONTROLLER_MANUAL_OFF,
    CONTROLLER_MANUAL_ON,
    CONTROLLER_MANUAL_TOGGLE,
} controller_command_t;

typedef struct {
    double lower_c;
    double upper_c;
} controller_config_t;

typedef struct {
    controller_config_t config;
    controller_mode_t mode;
    bool output_on;
    bool sample_valid;
    double temperature_c;
    uint64_t sample_at_us;
} controller_t;

#ifdef __cplusplus
extern "C" {
#endif

// All timestamps share a monotonic clock. The caller serializes events.
void controller_init(controller_t *controller);
bool controller_configure(controller_t *controller, controller_config_t config, uint64_t now_us);
void controller_tick(controller_t *controller, uint64_t now_us);
void controller_fault(controller_t *controller);
bool controller_sample(controller_t *controller, double temperature_c,
                       uint64_t measured_at_us, uint64_t now_us);
bool controller_command(controller_t *controller, controller_command_t command, uint64_t now_us);

#ifdef __cplusplus
}
#endif
