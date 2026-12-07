#pragma once

#include <stdbool.h>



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
