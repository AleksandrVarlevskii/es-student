#pragma once

#include <stdbool.h>
#include <stdint.h>



// запускает стандартный ввод-вывод и настраивает выводы
void platform_init(void);

void platform_led_set(bool on); // включает и выключает led
bool platform_led_get(void); // возрощает включен led или нет (true or false)

// нажата ли кнопка сейчас, без подавления дребезга
bool platform_button_read(void);

// Включает (3,3 В) или выключает (0 В) вывод управления RC-цепью GP22
void platform_charge_set(bool on);

// Напряжение на входе АЦП, выводе GP26, в вольтах
float platform_voltage_read(void);

// Температура кристалла по встроенному датчику, в градусах Цельсия
float platform_temp_read(void);

// Индикатор: светодиод мигает по будильнику, независимо от суперцикла.
// false — период меньше 10 мс или больше 60 000 мс.
bool platform_blink_start(uint32_t period_ms);

// Гасит светодиод и возвращает число переключений с запуска.
uint32_t platform_blink_stop(void);
