#pragma once
// button_task.h задача кнопки, обнаружить нажатие кнопки, отличив его от дребизга и в случае нажатия переключить режим работы светодиода в задаче led-task
#include <stdbool.h>
#include <stdint.h>

#include "platform/platform.h"
// функции, которые задача вызывает для короткого и долгого нажатия
typedef void (*button_task_callback_t)(void);

void button_task_handle(void); // обработчик задачи кнопка



void button_task_init(platform_button_t button,
                      button_task_callback_t on_short_press,
                      button_task_callback_t on_long_press);


bool button_task_is_pressed(platform_button_t platform_button); // нигде не используется, нужно только для по требованию задания
uint32_t button_task_get_press_count(platform_button_t platform_button); // возращает количество нажатий кнопки
const char* get_button_statename(platform_button_t platform_button); // возращает название состояния кнопки на английском языке: pressed, released, pressed (debounce), released (debounce)
