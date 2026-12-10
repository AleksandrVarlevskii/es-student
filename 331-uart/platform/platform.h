#pragma once

#include <stdbool.h>



// запускает стандартный ввод-вывод и настраивает выводы
void platform_init(void);

void platform_led_set(bool on); // включает и выключает led
bool platform_led_get(void); // возрощает включен led или нет (true or false)

// нажата ли кнопка сейчас, без подавления дребезга
bool platform_button_read(void);

typedef enum {
    PLATFORM_LINE_PUSH_PULL,
    PLATFORM_LINE_OPEN_DRAIN,
} platform_line_mode_t;

void platform_line_set(platform_line_mode_t mode, bool high);
float platform_voltage_read(void);
