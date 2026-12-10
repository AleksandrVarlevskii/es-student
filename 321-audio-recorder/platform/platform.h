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
float platform_adc_volts(float code);

// Индикатор: светодиод мигает по будильнику, независимо от суперцикла.
// false — период меньше 10 мс или больше 60 000 мс.
bool platform_blink_start(uint32_t period_ms);

// Гасит светодиод и возвращает число переключений с запуска.
uint32_t platform_blink_stop(void);

// Захват отсчётов АЦП по таймеру.
#define PLATFORM_CAPTURE_MAX 2000

typedef struct {
    const uint16_t *samples;
    uint32_t count;
    uint32_t period_us;
    uint32_t min_interval_us;
    uint32_t max_interval_us;
    float handler_percent;
} platform_capture_t;

bool platform_adc_busy(void);
bool platform_capture_start(uint32_t count, uint32_t period_us);
bool platform_capture_done(void);
void platform_capture_get(platform_capture_t *capture);

// Захват блока отсчётов GP26 через DMA с частотой 44,1 кГц.
#define PLATFORM_SAMPLE_RATE_HZ 44100
#define PLATFORM_BLOCK_MAX 8192

bool platform_block_start(uint32_t count);
bool platform_block_done(void);
const uint16_t *platform_block_samples(void);
uint32_t platform_block_time_us(void);

// Поток: два буфера по PLATFORM_STREAM_BYTES байт по очереди.
#define PLATFORM_STREAM_BYTES 1024
bool platform_stream_start(uint8_t bits);
void platform_stream_stop(void);
const uint8_t *platform_stream_next(uint32_t *samples);
void platform_stream_release(void);
uint32_t platform_stream_overruns(void);
void platform_write(const void *data, uint32_t bytes);

// Генератор тона на GP20; 0 выключает сигнал.
bool platform_tone_set(uint32_t freq_hz);

// Управление сторожевым таймером и причина последнего сброса.
bool platform_watchdog_enable(uint32_t timeout_ms);
void platform_watchdog_feed(void);
bool platform_watchdog_caused_reset(uint32_t *restarts);
