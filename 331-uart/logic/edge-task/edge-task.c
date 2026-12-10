#include "edge-task/edge-task.h"

#include "systime/systime.h"

#include <stddef.h>

#define EMPTY_V 0.05f
#define RISE_V 2.0f
#define FULL_V 3.2f
#define FALL_V 1.3f
#define TIMEOUT_US 2000000u

typedef enum {
    EDGE_IDLE,
    EDGE_DISCHARGE,
    EDGE_RISE,
    EDGE_CHARGE,
    EDGE_FALL,
} edge_state_t;

static edge_state_t state;
static platform_line_mode_t line_mode;
static edge_task_callback_t on_done;
static uint64_t phase_started_us;
static uint32_t rise_us;

static void enter(edge_state_t next_state, bool high)
{
    platform_line_set(line_mode, high);
    phase_started_us = systime_us();
    state = next_state;
}

static void finish(bool ok, uint32_t fall_us)
{
    edge_task_callback_t callback = on_done;
    const platform_line_mode_t mode = line_mode;
    state = EDGE_IDLE;
    on_done = NULL;
    if (callback != NULL) {
        callback(mode, ok, ok ? rise_us : 0, ok ? fall_us : 0);
    }
}

bool edge_task_start(platform_line_mode_t mode, edge_task_callback_t callback)
{
    if (state != EDGE_IDLE || callback == NULL) {
        return false;
    }

    line_mode = mode;
    on_done = callback;
    rise_us = 0;
    enter(EDGE_DISCHARGE, false);
    return true;
}

void edge_task_handle(void)
{
    if (state == EDGE_IDLE) {
        return;
    }

    const uint64_t now_us = systime_us();
    const uint64_t elapsed_us = now_us - phase_started_us;
    if (elapsed_us > TIMEOUT_US) {
        finish(false, 0);
        return;
    }

    const float voltage = platform_voltage_read();
    switch (state) {
    case EDGE_DISCHARGE:
        if (voltage < EMPTY_V) {
            enter(EDGE_RISE, true);
        }
        break;
    case EDGE_RISE:
        if (voltage > RISE_V) {
            rise_us = (uint32_t)elapsed_us;
            enter(EDGE_CHARGE, true);
        }
        break;
    case EDGE_CHARGE:
        if (voltage > FULL_V) {
            enter(EDGE_FALL, false);
        }
        break;
    case EDGE_FALL:
        if (voltage < FALL_V) {
            finish(true, (uint32_t)elapsed_us);
        }
        break;
    case EDGE_IDLE:
        break;
    }
}
