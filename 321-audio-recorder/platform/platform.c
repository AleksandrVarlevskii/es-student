#include "platform.h"
#include "pico/stdlib.h"
#include "pico/time.h"
#include "hardware/adc.h"
#include "hardware/dma.h"
#include "hardware/irq.h"
#include "hardware/pwm.h"
#include "hardware/clocks.h"
#include "hardware/watchdog.h"

// Вход АЦП: вывод GP26, канал 0
#define ADC_PIN 26
#define ADC_CHANNEL 0
#define ADC_TEMP_CHANNEL 4

// Опорное напряжение и число уровней 12-разрядного АЦП
#define ADC_VREF_V 3.3f
#define ADC_LEVELS 4096
#define ADC_CLOCK_HZ 48000000.0f

// Вывод GP22 подаёт питание на RC-цепь через резистор
#define CHARGE_PIN 22
#define TONE_PIN 20
#define TONE_COUNT_HZ 1000000u
#define WATCHDOG_MAX_MS 8388u

typedef enum {
    ADC_FREE,
    ADC_CAPTURE,
    ADC_BLOCK,
    ADC_STREAM,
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
static int block_channel;
static uint16_t block_samples[PLATFORM_BLOCK_MAX];
static uint32_t block_start_us;
static volatile uint32_t block_end_us;
static volatile bool block_ready;
static int stream_channels[2];
static uint8_t stream_buffers[2][PLATFORM_STREAM_BYTES] __attribute__((aligned(4)));
static volatile bool stream_ready[2];
static volatile uint32_t stream_overruns;
static uint32_t stream_samples;
static uint32_t stream_next;
static uint tone_slice;
static bool watchdog_reset;
static uint32_t watchdog_restarts;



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

static void adc_free_running(bool bits8)
{
    adc_select_input(ADC_CHANNEL);
    adc_fifo_setup(true, true, 1, false, bits8);
    adc_set_clkdiv(ADC_CLOCK_HZ / PLATFORM_SAMPLE_RATE_HZ - 1.0f);
}

static void adc_one_shot(void)
{
    adc_run(false);
    adc_fifo_drain();
    adc_fifo_setup(false, false, 0, false, false);
    adc_set_clkdiv(0);
}

static void on_block_done(void)
{
    dma_channel_acknowledge_irq1(block_channel);
    block_end_us = time_us_32();
    adc_one_shot();
    block_ready = true;
    adc_user = ADC_FREE;
}

static void on_stream_buffer(void)
{
    for (int i = 0; i < 2; i++) {
        if (dma_channel_get_irq0_status((uint)stream_channels[i])) {
            dma_channel_acknowledge_irq0((uint)stream_channels[i]);
            dma_channel_set_write_addr((uint)stream_channels[i], stream_buffers[i], false);

            if (stream_ready[(i + 1) % 2]) {
                stream_overruns++;
            }
            stream_ready[i] = true;
        }
    }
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
    watchdog_reset = watchdog_enable_caused_reboot();
    if (watchdog_reset) {
        watchdog_hw->scratch[0]++;
    } else {
        watchdog_hw->scratch[0] = 0;
    }
    watchdog_restarts = watchdog_hw->scratch[0];

    stdio_init_all();
    platform_led_init();
    platform_button_init();
    platform_charge_init();
    adc_init();
    adc_gpio_init(ADC_PIN);
    adc_set_temp_sensor_enabled(true);
    gpio_set_function(TONE_PIN, GPIO_FUNC_PWM);
    tone_slice = pwm_gpio_to_slice_num(TONE_PIN);
    pwm_config tone_config = pwm_get_default_config();
    pwm_config_set_clkdiv(&tone_config,
                          (float)clock_get_hz(clk_sys) / (float)TONE_COUNT_HZ);
    pwm_config_set_wrap(&tone_config, 49999u);
    pwm_init(tone_slice, &tone_config, true);
    pwm_set_gpio_level(TONE_PIN, 0);
    block_channel = dma_claim_unused_channel(true);
    dma_channel_set_irq1_enabled(block_channel, true);
    irq_set_exclusive_handler(DMA_IRQ_1, on_block_done);
    irq_set_enabled(DMA_IRQ_1, true);
    stream_channels[0] = (int)dma_claim_unused_channel(true);
    stream_channels[1] = (int)dma_claim_unused_channel(true);
    irq_set_exclusive_handler(DMA_IRQ_0, on_stream_buffer);
    irq_set_enabled(DMA_IRQ_0, true);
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

float platform_adc_volts(float code)
{
    return code * ADC_VREF_V / ADC_LEVELS;
}

bool platform_tone_set(uint32_t freq_hz)
{
    if (freq_hz == 0) {
        pwm_set_gpio_level(TONE_PIN, 0);
        return true;
    }
    if (freq_hz < 20 || freq_hz > 20000) {
        return false;
    }

    const uint32_t period_us = TONE_COUNT_HZ / freq_hz;
    pwm_set_wrap(tone_slice, (uint16_t)(period_us - 1));
    pwm_set_gpio_level(TONE_PIN, (uint16_t)(period_us / 2));
    return true;
}

bool platform_watchdog_enable(uint32_t timeout_ms)
{
    if (timeout_ms == 0 || timeout_ms > WATCHDOG_MAX_MS) {
        return false;
    }
    watchdog_enable(timeout_ms, true);
    return true;
}

void platform_watchdog_feed(void)
{
    watchdog_update();
}

bool platform_watchdog_caused_reset(uint32_t *restarts)
{
    if (restarts != NULL) {
        *restarts = watchdog_restarts;
    }
    return watchdog_reset;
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

bool platform_block_start(uint32_t count)
{
    if (adc_user != ADC_FREE || count == 0 || count > PLATFORM_BLOCK_MAX) {
        return false;
    }

    adc_free_running(false);
    dma_channel_config config = dma_channel_get_default_config(block_channel);
    channel_config_set_transfer_data_size(&config, DMA_SIZE_16);
    channel_config_set_read_increment(&config, false);
    channel_config_set_write_increment(&config, true);
    channel_config_set_dreq(&config, DREQ_ADC);

    block_ready = false;
    adc_user = ADC_BLOCK;
    dma_channel_configure(block_channel, &config, block_samples, &adc_hw->fifo, count, true);
    block_start_us = time_us_32();
    adc_run(true);
    return true;
}

bool platform_block_done(void)
{
    return block_ready;
}

const uint16_t *platform_block_samples(void)
{
    return block_samples;
}

uint32_t platform_block_time_us(void)
{
    return block_end_us - block_start_us;
}

bool platform_stream_start(uint8_t bits)
{
    if (adc_user != ADC_FREE || (bits != 8 && bits != 16)) {
        return false;
    }

    const bool bits8 = bits == 8;
    stream_samples = PLATFORM_STREAM_BYTES / (bits / 8u);
    adc_free_running(bits8);

    for (int i = 0; i < 2; i++) {
        const uint next_channel = (uint)stream_channels[(i + 1) % 2];
        dma_channel_config config = dma_channel_get_default_config((uint)stream_channels[i]);
        channel_config_set_transfer_data_size(&config,
                                              bits8 ? DMA_SIZE_8 : DMA_SIZE_16);
        channel_config_set_read_increment(&config, false);
        channel_config_set_write_increment(&config, true);
        channel_config_set_dreq(&config, DREQ_ADC);
        channel_config_set_chain_to(&config, next_channel);
        dma_channel_configure((uint)stream_channels[i], &config,
                              stream_buffers[i], &adc_hw->fifo, stream_samples, false);
        dma_channel_set_irq0_enabled((uint)stream_channels[i], true);
        stream_ready[i] = false;
    }

    stream_overruns = 0;
    stream_next = 0;
    adc_user = ADC_STREAM;
    dma_channel_start((uint)stream_channels[0]);
    adc_run(true);
    return true;
}

void platform_stream_stop(void)
{
    if (adc_user != ADC_STREAM) {
        return;
    }

    adc_run(false);
    for (int i = 0; i < 2; i++) {
        dma_channel_config config = dma_get_channel_config((uint)stream_channels[i]);
        channel_config_set_chain_to(&config, (uint)stream_channels[i]);
        dma_channel_set_config((uint)stream_channels[i], &config, false);
    }
    for (int i = 0; i < 2; i++) {
        dma_channel_set_irq0_enabled((uint)stream_channels[i], false);
        dma_channel_abort((uint)stream_channels[i]);
        dma_channel_acknowledge_irq0((uint)stream_channels[i]);
        stream_ready[i] = false;
    }
    adc_one_shot();
    adc_user = ADC_FREE;
}

const uint8_t *platform_stream_next(uint32_t *samples)
{
    const uint32_t index = stream_next;
    if (!stream_ready[index]) {
        return NULL;
    }
    if (samples != NULL) {
        *samples = stream_samples;
    }
    return stream_buffers[index];
}

void platform_stream_release(void)
{
    stream_ready[stream_next] = false;
    stream_next = (stream_next + 1) % 2;
}

uint32_t platform_stream_overruns(void)
{
    return stream_overruns;
}

void platform_write(const void *data, uint32_t bytes)
{
    stdio_put_string((const char *)data, (int)bytes, false, false);
}

