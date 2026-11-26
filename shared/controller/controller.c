#include "controller.h"

#include <math.h>

static bool temperature_in_range(double temperature_c)
{
    return isfinite(temperature_c) && temperature_c >= -55.0 && temperature_c <= 125.0;
}

static void apply_auto(controller_t *controller)
{
    if (controller->mode != CONTROLLER_AUTO || !controller->sample_valid) {
        return;
    }

    if (controller->temperature_c >= controller->config.upper_c) {
        controller->output_on = true;
    } else if (controller->temperature_c <= controller->config.lower_c) {
        controller->output_on = false;
    }
}

void controller_init(controller_t *controller)
{
    *controller = (controller_t){
        .config = {.lower_c = 24.0, .upper_c = 26.0},
        .mode = CONTROLLER_AUTO,
    };
}

bool controller_configure(controller_t *controller, controller_config_t config, uint64_t now_us)
{
    controller_tick(controller, now_us);
    if (!temperature_in_range(config.lower_c) || !temperature_in_range(config.upper_c) ||
        config.lower_c >= config.upper_c) {
        return false;
    }

    controller->config = config;
    apply_auto(controller);
    return true;
}

void controller_tick(controller_t *controller, uint64_t now_us)
{
    if (controller->sample_valid && now_us - controller->sample_at_us >= CONTROLLER_SAMPLE_MAX_AGE_US) {
        controller_fault(controller);
    }
}

void controller_fault(controller_t *controller)
{
    controller->sample_valid = false;
    controller->output_on = false;
}

bool controller_sample(controller_t *controller, double temperature_c,
                       uint64_t measured_at_us, uint64_t now_us)
{
    controller_tick(controller, now_us);

    if (!temperature_in_range(temperature_c) || measured_at_us > now_us ||
        now_us - measured_at_us >= CONTROLLER_SAMPLE_MAX_AGE_US) {
        controller_fault(controller);
        return false;
    }
    if (controller->sample_valid && measured_at_us < controller->sample_at_us) {
        return false;
    }

    controller->sample_valid = true;
    controller->temperature_c = temperature_c;
    controller->sample_at_us = measured_at_us;
    apply_auto(controller);
    return true;
}

bool controller_command(controller_t *controller, controller_command_t command, uint64_t now_us)
{
    controller_tick(controller, now_us);

    bool requested_on;
    switch (command) {
    case CONTROLLER_USE_AUTO:
        if (controller->mode != CONTROLLER_AUTO) {
            controller->mode = CONTROLLER_AUTO;
            controller->output_on = false;
            apply_auto(controller);
        }
        return true;
    case CONTROLLER_MANUAL_OFF:
        requested_on = false;
        break;
    case CONTROLLER_MANUAL_ON:
        requested_on = true;
        break;
    case CONTROLLER_MANUAL_TOGGLE:
        requested_on = !controller->output_on;
        break;
    default:
        return false;
    }

    if (requested_on && !controller->sample_valid) {
        return false;
    }

    controller->mode = CONTROLLER_MANUAL;
    controller->output_on = requested_on;
    return true;
}
