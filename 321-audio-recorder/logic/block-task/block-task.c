#include "block-task/block-task.h"

#include "platform/platform.h"

#include <stddef.h>

static uint32_t block_count;
static block_task_callback_t block_callback;

bool block_task_start(uint32_t count, block_task_callback_t on_block)
{
    if (on_block == NULL || block_callback != NULL || !platform_block_start(count)) {
        return false;
    }

    block_count = count;
    block_callback = on_block;
    return true;
}

void block_task_handle(void)
{
    if (block_callback == NULL || !platform_block_done()) {
        return;
    }

    block_task_callback_t callback = block_callback;
    const uint32_t count = block_count;
    const uint16_t *samples = platform_block_samples();
    const uint32_t time_us = platform_block_time_us();
    block_callback = NULL;
    callback(samples, count, time_us);
}
