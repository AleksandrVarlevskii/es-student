#include "platform.h"
#include "pico/stdlib.h"
#include "pico/time.h"
#include "hardware/adc.h"

// Вход АЦП: вывод GP26, канал 0
#define ADC_PIN 26
#define ADC_CHANNEL 0
#define ADC_TEMP_CHANNEL 4

// Опорное напряжение и число уровней 12-разрядного АЦП
#define ADC_VREF_V 3.3f
#define ADC_LEVELS 4096

// Вывод GP22 подаёт питание на RC-цепь через резистор
#define CHARGE_PIN 22

typedef enum {
    ADC_FREE,
    ADC_CAPTURE,
} adc_user_t;

static volatile adc_user_t adc_user;
static repeating_timer_t capture_timer;
static uint16_t capture_samples[PLATFORM_CAPTURE_MAX];
static uint32_t capture_times[PLATFORM_CAPTURE_MAX];
static uint32_t capture_count;
static uint32_t capture_period_us;
static volatile uint32_t capture_index;
static volatile uint32_t capture_handler_us;
static bool capture_started;



//LED
#define LED_PIN PICO_DEFAULT_LED_PIN

static void platform_led_init(void){
    gpio_init(LED_PIN);
    gpio_set_dir(LED_PIN, GPIO_OUT);
}

void platform_led_set(bool on){
    gpio_put(LED_PIN, on);
}

bool platform_led_get(void){
    return gpio_get(LED_PIN);
}

// BUTTON
#define BUTTON_PIN 15

static void platform_button_init(void){
    gpio_init(BUTTON_PIN);
    gpio_set_dir(BUTTON_PIN, GPIO_IN);
    gpio_pull_up(BUTTON_PIN); // включаем подтяжку к BUTTON_PIN, теперь там будет true в случае не нажатой кнопки и false в случае нажатой кнопки 
}
bool platform_button_read(void){
    return !gpio_get(BUTTON_PIN);
}

static void platform_charge_init(void)
{
    gpio_init(CHARGE_PIN);
    gpio_put(CHARGE_PIN, false);
    gpio_set_dir(CHARGE_PIN, GPIO_OUT);
}

void platform_charge_set(bool on)
{
    gpio_put(CHARGE_PIN, on);
}

static repeating_timer_t blink_timer;
static bool blink_running;
static volatile bool blink_on;
static volatile uint32_t blink_toggles;

static bool on_blink(repeating_timer_t *timer)
{
    blink_on = !blink_on;
    gpio_put(LED_PIN, blink_on);
    blink_toggles++;
    return true;
}

bool platform_blink_start(uint32_t period_ms)
{
    if (period_ms < 10 || period_ms > 60000) {
        return false;
    }

    platform_blink_stop();
    blink_toggles = 0;
    blink_running = add_repeating_timer_ms(-(int32_t)period_ms, on_blink, NULL, &blink_timer);
    return blink_running;
}

uint32_t platform_blink_stop(void)
{
    if (blink_running) {
        cancel_repeating_timer(&blink_timer);
        blink_running = false;
    }

    blink_on = false;
    gpio_put(LED_PIN, 0);
    return blink_toggles;
}








void platform_init(void){
    stdio_init_all();
    platform_led_init();
    platform_button_init();
    platform_charge_init();
    adc_init();
    adc_gpio_init(ADC_PIN);
    adc_set_temp_sensor_enabled(true);
    return;
}

float platform_voltage_read(void)
{
    adc_select_input(ADC_CHANNEL);
    return adc_read() * ADC_VREF_V / ADC_LEVELS;
}

float platform_temp_read(void)
{
    adc_select_input(ADC_TEMP_CHANNEL);
    const float sensor_voltage = adc_read() * ADC_VREF_V / ADC_LEVELS;
    return 27.0f - (sensor_voltage - 0.706f) / 0.001721f;
}

static bool on_capture(repeating_timer_t *timer)
{
    (void)timer;
    const uint32_t start_us = time_us_32();
    const uint32_t index = capture_index;
    capture_times[index] = start_us;
    capture_samples[index] = adc_read();
    capture_index = index + 1;
    capture_handler_us += time_us_32() - start_us;

    if (capture_index < capture_count) {
        return true;
    }

    adc_user = ADC_FREE;
    return false;
}

bool platform_adc_busy(void)
{
    return adc_user != ADC_FREE;
}

bool platform_capture_start(uint32_t count, uint32_t period_us)
{
    if (adc_user != ADC_FREE || count == 0 || count > PLATFORM_CAPTURE_MAX || period_us < 10) {
        return false;
    }

    adc_select_input(ADC_CHANNEL);
    capture_count = count;
    capture_period_us = period_us;
    capture_index = 0;
    capture_handler_us = 0;
    capture_started = false;
    adc_user = ADC_CAPTURE;

    if (!add_repeating_timer_us(-(int64_t)period_us, on_capture, NULL, &capture_timer)) {
        adc_user = ADC_FREE;
        return false;
    }

    capture_started = true;
    return true;
}

bool platform_capture_done(void)
{
    return capture_started && capture_index >= capture_count;
}

void platform_capture_get(platform_capture_t *capture)
{
    if (capture == NULL) {
        return;
    }

    capture->samples = capture_started ? capture_samples : NULL;
    capture->count = capture_started ? capture_count : 0;
    capture->period_us = capture_started ? capture_period_us : 0;
    capture->min_interval_us = 0;
    capture->max_interval_us = 0;
    capture->handler_percent = 0.0f;

    if (!platform_capture_done() || capture_count < 2) {
        return;
    }

    uint32_t min_interval = UINT32_MAX;
    uint32_t max_interval = 0;
    for (uint32_t i = 1; i < capture_count; i++) {
        const uint32_t interval = capture_times[i] - capture_times[i - 1];
        if (interval < min_interval) min_interval = interval;
        if (interval > max_interval) max_interval = interval;
    }

    capture->min_interval_us = min_interval;
    capture->max_interval_us = max_interval;
    const uint32_t elapsed_us = capture_times[capture_count - 1] - capture_times[0];
    if (elapsed_us > 0) {
        capture->handler_percent = (float)capture_handler_us * 100.0f / (float)elapsed_us;
    }
}

