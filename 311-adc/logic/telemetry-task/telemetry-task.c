#include "telemetry-task/telemetry-task.h"

#include "platform/platform.h"
#include "systime/systime.h"

#include <stddef.h>

#define TELEMETRY_MIN_PERIOD_MS 10u

static telemetry_state_t telemetry_state;
static uint32_t telemetry_period_ms;
static uint64_t telemetry_last_us;
static telemetry_task_callback_t telemetry_on_record;

void telemetry_task_init(telemetry_task_callback_t on_record)
{
    telemetry_on_record = on_record;
    telemetry_state = TELEMETRY_STATE_IDLE;
    telemetry_period_ms = 100;
    telemetry_last_us = systime_us();
}

void telemetry_task_handle(void)
{
    if (telemetry_state != TELEMETRY_STATE_RUN ||
        !systime_period_elapsed(&telemetry_last_us,
                               (uint64_t)telemetry_period_ms * 1000u)) {
        return;
    }

    telemetry_record_t record = {
        .time_us = systime_us(),
        .voltage_v = platform_voltage_read(),
        .temp_c = platform_temp_read(),
    };

    if (telemetry_on_record != NULL) {
        telemetry_on_record(&record);
    }
}

bool telemetry_task_start(uint32_t period_ms)
{
    if (period_ms < TELEMETRY_MIN_PERIOD_MS) {
        return false;
    }

    telemetry_period_ms = period_ms;
    telemetry_last_us = systime_us() - (uint64_t)period_ms * 1000u;
    telemetry_state = TELEMETRY_STATE_RUN;
    return true;
}

void telemetry_task_stop(void)
{
    telemetry_state = TELEMETRY_STATE_IDLE;
}

telemetry_state_t telemetry_task_get_state(void)
{
    return telemetry_state;
}

uint32_t telemetry_task_get_period_ms(void)
{
    return telemetry_period_ms;
}
