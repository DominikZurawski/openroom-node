#include "controller_runtime.h"

#include <errno.h>
#include <stdint.h>

#include <zephyr/device.h>
#include <zephyr/drivers/sensor.h>
#include <zephyr/kernel.h>
#include <zephyr/sys/printk.h>

static const struct device *const sensor = DEVICE_DT_GET(DT_NODELABEL(openroom_temperature));

enum {
    SAMPLE_INTERVAL_MS = 2000,
    MAX_TEMPERATURE_MILLI = 125000,
    MIN_TEMPERATURE_MILLI = -55000,
};

/* Odczytuje gotową próbkę w tysięcznych stopnia bez włączania formatowania float. */
static int temperature_read(int32_t *millidegrees)
{
    int result = sensor_sample_fetch(sensor);
    if (result != 0) {
        return result;
    }

    struct sensor_value value;
    result = sensor_channel_get(sensor, SENSOR_CHAN_AMBIENT_TEMP, &value);
    if (result != 0) {
        return result;
    }

    int64_t converted = sensor_value_to_milli(&value);
    if (converted < MIN_TEMPERATURE_MILLI || converted > MAX_TEMPERATURE_MILLI) {
        return -ERANGE;
    }
    *millidegrees = (int32_t)converted;
    return 0;
}

/* Własny wątek sondy czeka na konwersję. Wyniki przekazuje właścicielowi LED przez kolejkę. */
static void temperature_thread(void *arg1, void *arg2, void *arg3)
{
    ARG_UNUSED(arg1);
    ARG_UNUSED(arg2);
    ARG_UNUSED(arg3);

    if (!device_is_ready(sensor)) {
        printk("OpenRoom DS18B20: 1-Wire device not ready\n");
        return;
    }

    bool recovering = false;
    for (;;) {
        int32_t temperature = 0;
        int64_t started = k_uptime_get();
        int result = temperature_read(&temperature);
        int64_t finished = k_uptime_get();
        unsigned elapsed = (unsigned)(finished - started);
        if (result == 0 && recovering) {
            /* Sonda mogła wrócić między Convert T a odczytem rejestru.
             * Po błędzie wymagamy kolejnego pełnego pobrania próbki. */
            recovering = false;
            printk("OpenRoom DS18B20: probe returned, waiting for a fresh sample\n");
        } else if (result == 0) {
            (void)controller_runtime_post_sample(true, temperature, (uint64_t)finished * 1000);
            unsigned magnitude = (unsigned)(temperature < 0 ? -temperature : temperature);
            printk("OpenRoom DS18B20: %s%u.%03u C (fetch %u ms)\n",
                   temperature < 0 ? "-" : "", magnitude / 1000, magnitude % 1000,
                   elapsed);
        } else {
            recovering = true;
            (void)controller_runtime_post_sample(false, 0, 0);
            printk("OpenRoom DS18B20: sample unavailable (%d)\n", result);
        }
        k_msleep(SAMPLE_INTERVAL_MS);
    }
}

K_THREAD_DEFINE(openroom_temperature_thread, 1536, temperature_thread, NULL, NULL, NULL,
                K_PRIO_PREEMPT(5), 0, 0);
