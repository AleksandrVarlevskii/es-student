

#include "api-commands.h"
#include "device/device.h"
#include "profiling/profiling.h"
#include "led-task/led-task.h"
#include "button-task/button-task.h"
#include "pi-task/pi-task.h"
#include "firmware.h"
#include "systime/systime.h"
#include "platform/platform.h"
#include "telemetry-task/telemetry-task.h"
#include "block-task/block-task.h"
#include "stream-task/stream-task.h"

#include <ctype.h>
#include <errno.h>
#include <math.h>
#include <stdlib.h>


// Прототипы — до таблицы
static void cmd_info(const command_t *command);
static void cmd_uptime(const command_t *command);
static void cmd_led_period(const command_t *command);
static void cmd_led_enable(const command_t *command);
static void cmd_led_disable(const command_t *command);
static void cmd_led_blink(const command_t *command);
static void cmd_button(const command_t *command);
static void cmd_pi_start(const command_t *command);
static void cmd_pi(const command_t *command);
static void cmd_profiling(const command_t *command);
static void cmd_profiling_reset(const command_t *command);
static void cmd_get_voltage(const command_t *command);
static void cmd_get_temp(const command_t *command);
static void cmd_tm_start(const command_t *command);
static void cmd_tm_stop(const command_t *command);
static void cmd_charge_on(const command_t *command);
static void cmd_charge_off(const command_t *command);
static void cmd_timer_blink_start(const command_t *command);
static void cmd_timer_blink_stop(const command_t *command);
static void cmd_cap_start(const command_t *command);
static void cmd_cap_dump(const command_t *command);
static void cmd_dma_cap(const command_t *command);
static void print_dma_cap(const uint16_t *samples, uint32_t count, uint32_t time_us);
static void cmd_stream_start(const command_t *command);
static void cmd_stream_stop(const command_t *command);
static void cmd_generate_tone(const command_t *command);
static void cmd_wdt_enable(const command_t *command);
static void cmd_hang(const command_t *command);
static void cmd_reset_reason(const command_t *command);
static void cmd_mic_bias(const command_t *command);
static void cmd_mic_level(const command_t *command);
static void print_mic_bias(const uint16_t *samples, uint32_t count, uint32_t time_us);
static void print_mic_level(const uint16_t *samples, uint32_t count, uint32_t time_us);
static bool start_block(uint32_t count, block_task_callback_t callback);

#define TELEMETRY_DEFAULT_PERIOD_MS 100u
#define STREAM_BLINK_PERIOD_MS 250u
#define MIC_DEFAULT_WINDOW_MS 100u


const api_command_t api_commands[] = {
    { "info",            "device passport",                                   cmd_info            },
    { "uptime",          "time since reset",                                  cmd_uptime          },
    { "get_voltage",     "voltage on GP26, ADC input 0",                      cmd_get_voltage     },
    { "get_temp",        "chip temperature, degrees Celsius",                 cmd_get_temp        },
    { "tm_start",        "start telemetry: tm_start [period_ms]",             cmd_tm_start        },
    { "tm_stop",         "stop telemetry",                                    cmd_tm_stop         },
    { "charge_on",       "start charging the RC circuit",                     cmd_charge_on       },
    { "charge_off",      "stop charging the RC circuit",                      cmd_charge_off      },
    { "timer_blink_start", "blink led by timer: timer_blink_start <period_ms>", cmd_timer_blink_start },
    { "timer_blink_stop",  "stop timer blink, number of toggles",               cmd_timer_blink_stop  },
    { "cap_start",        "capture ADC samples: cap_start <N> <period_us>",    cmd_cap_start         },
    { "cap_dump",         "print captured ADC samples and timing",              cmd_cap_dump          },
    { "dma_cap",          "capture ADC block using DMA: dma_cap <N>",           cmd_dma_cap           },
    { "stream_start",     "start ADC stream: stream_start [8|16]",             cmd_stream_start      },
    { "stream_stop",      "stop ADC stream and report totals",                  cmd_stream_stop       },
    { "generate_tone",    "generate a tone: generate_tone <Hz>",                cmd_generate_tone     },
    { "wdt_enable",       "enable watchdog: wdt_enable <timeout_ms>",           cmd_wdt_enable         },
    { "hang",             "stop the superloop to test watchdog reset",          cmd_hang               },
    { "reset_reason",     "show last reset cause and watchdog restart count",   cmd_reset_reason      },
    { "mic_bias",         "measure microphone DC bias",                          cmd_mic_bias          },
    { "mic_level",        "measure microphone level: mic_level [<ms>]",          cmd_mic_level         },
    
    // LED
    { "led_enable",      "turn LED on",                                       cmd_led_enable      },
    { "led_disable",     "turn LED off",                                      cmd_led_disable     },
    { "led_blink",       "start blinking",                                    cmd_led_blink       },
    { "led_period",      "set blink period: led_period [ms]",                 cmd_led_period      },
    // BUTTON
    { "button",          "get button click count and reset: button",          cmd_button          },
    // PI
    { "pi_start",        "starts the calculation of pi and responds immediately, without waiting for the result.",   cmd_pi_start        },
    { "pi",       "displays the result of the last calculation or the calculation status if there is no result.",           cmd_pi       },
    //PROFILING
    { "profiling",       "print all stopwatches since reset",              cmd_profiling       },
    { "profiling_reset", "reset all stopwatches",                          cmd_profiling_reset },
};

const uint32_t api_command_count = sizeof(api_commands) / sizeof(api_commands[0]);



static bool parse_u32(const char *text, uint32_t *value)
{
    if (text == NULL || *text == '\0') {
        return false;
    }
    if (!isdigit((unsigned char)text[0])) {
        return false;
    }

    char *end = NULL;
    errno = 0;
    unsigned long number = strtoul(text, &end, 10);

    if (*end != '\0' || errno == ERANGE || number > UINT32_MAX) {
        return false;
    }

    *value = (uint32_t)number;
    return true;
}



// --- обработчики ---

static void cmd_info(const command_t *command)
{
    (void)command;
    device_info_t info;
    device_get_info(&info);
    printf("name: %s\r\n", FIRMWARE_NAME);
    printf("version: %s\r\n", FIRMWARE_VERSION);
    printf("project: %s\r\n", FIRMWARE_PROJECT);
    printf("repo: %s\r\n", FIRMWARE_REPO);
    printf("board: %s\r\n", info.board);
    printf("serial: %s\r\n", info.serial);
    printf("chip: manufacturer 0x%03x, part 0x%04x, revision %u\r\n", (unsigned)info.chip_manufacturer, (unsigned)info.chip_part, (unsigned)info.chip_revision);
    printf("pico-sdk: %s\r\n", info.sdk_version);
}

static void cmd_uptime(const command_t *command)
{
    (void)command;
    uint64_t ms = systime_us() / 1000;
    printf("uptime: %llu ms\r\n", (unsigned long long)ms);
}

// Напряжение на GP26 у platform, ответ voltage: <напряжение> V
static void cmd_get_voltage(const command_t *command)
{
    (void)command;
    if (platform_adc_busy()) {
        printf("error: adc busy\r\n");
        return;
    }
    printf("voltage: %.3f V\r\n", (double)platform_voltage_read());
}

// Температура у platform, ответ temp: <температура> C
static void cmd_get_temp(const command_t *command)
{
    (void)command;
    if (platform_adc_busy()) {
        printf("error: adc busy\r\n");
        return;
    }
    printf("temp: %.1f C\r\n", (double)platform_temp_read());
}

void api_print_telemetry(const telemetry_record_t *record)
{
    if (record == NULL) {
        return;
    }

    printf("tm: %llu %.3f %.1f\r\n",
           (unsigned long long)record->time_us,
           (double)record->voltage_v,
           (double)record->temp_c);
}

void api_send_frame(const stream_header_t *header, const uint8_t *data, uint32_t bytes)
{
    if (header == NULL || data == NULL) {
        return;
    }
    platform_write(header, sizeof(*header));
    platform_write(data, bytes);
}

static void cmd_tm_start(const command_t *command)
{
    uint32_t period_ms = TELEMETRY_DEFAULT_PERIOD_MS;

    if (command->argc > 1 ||
        (command->argc == 1 && !parse_u32(command->argv[0], &period_ms))) {
        printf("error: usage tm_start [<period_ms>]\r\n");
        return;
    }

    if (platform_adc_busy()) {
        printf("error: adc busy\r\n");
        return;
    }

    if (!telemetry_task_start(period_ms)) {
        printf("error: period_ms must be at least 10\r\n");
        return;
    }

    printf("telemetry: started, period %u ms\r\n",
           (unsigned)telemetry_task_get_period_ms());
}

static void cmd_tm_stop(const command_t *command)
{
    (void)command;
    telemetry_task_stop();
    printf("telemetry: stopped\r\n");
}

static void cmd_charge_on(const command_t *command)
{
    (void)command;
    platform_charge_set(true);
    printf("charge: on\r\n");
}

static void cmd_charge_off(const command_t *command)
{
    (void)command;
    platform_charge_set(false);
    printf("charge: off\r\n");
}

static void cmd_timer_blink_start(const command_t *command)
{
    uint32_t period_ms;
    if (command->argc != 1 || !parse_u32(command->argv[0], &period_ms)) {
        printf("error: usage timer_blink_start <period_ms>\r\n");
        return;
    }

    if (!platform_blink_start(period_ms)) {
        printf("error: period_ms must be 10..60000\r\n");
        return;
    }

    led_task_set_state(LED_STATE_OFF);
    printf("timer_blink: started, period %u ms\r\n", (unsigned)period_ms);
}

static void cmd_timer_blink_stop(const command_t *command)
{
    (void)command;
    const uint32_t toggles = platform_blink_stop();
    printf("timer_blink: stopped, %u toggles\r\n", (unsigned)toggles);
}

static void cmd_cap_start(const command_t *command)
{
    uint32_t count;
    uint32_t period_us;
    if (command->argc != 2 || !parse_u32(command->argv[0], &count) ||
        !parse_u32(command->argv[1], &period_us)) {
        printf("error: usage cap_start <N> <period_us>\r\n");
        return;
    }

    if (count == 0 || count > PLATFORM_CAPTURE_MAX || period_us < 10) {
        printf("error: N must be 1..2000, period_us at least 10\r\n");
        return;
    }

    if (telemetry_task_get_state() == TELEMETRY_STATE_RUN ||
        !platform_capture_start(count, period_us)) {
        printf("error: adc busy\r\n");
        return;
    }

    printf("capture: started, %u samples, period %u us\r\n",
           (unsigned)count, (unsigned)period_us);
}

static void cmd_cap_dump(const command_t *command)
{
    (void)command;
    platform_capture_t capture;
    platform_capture_get(&capture);
    if (capture.count == 0) {
        printf("error: no capture\r\n");
        return;
    }
    if (!platform_capture_done()) {
        printf("error: capture in progress\r\n");
        return;
    }

    printf("capture: %u samples, period %u us, interval %u..%u us, handler %.1f %%\r\n",
           (unsigned)capture.count, (unsigned)capture.period_us,
           (unsigned)capture.min_interval_us, (unsigned)capture.max_interval_us,
           (double)capture.handler_percent);
    for (uint32_t i = 0; i < capture.count; i += 16) {
        printf("cap:");
        const uint32_t end = (i + 16 < capture.count) ? i + 16 : capture.count;
        for (uint32_t j = i; j < end; j++) {
            printf(" %u", (unsigned)capture.samples[j]);
        }
        printf("\r\n");
    }
}

static void print_dma_cap(const uint16_t *samples, uint32_t count, uint32_t time_us)
{
    if (samples == NULL || count == 0) {
        return;
    }

    uint16_t min = samples[0];
    uint16_t max = samples[0];
    uint64_t sum = 0;
    for (uint32_t i = 0; i < count; i++) {
        if (samples[i] < min) min = samples[i];
        if (samples[i] > max) max = samples[i];
        sum += samples[i];
    }

    const uint64_t expected_us = (uint64_t)count * 1000000u / PLATFORM_SAMPLE_RATE_HZ;
    const double mean = (double)sum / (double)count;
    printf("dma_cap: %u samples in %u us, expected %llu us, min %u max %u mean %.1f\r\n",
           (unsigned)count, (unsigned)time_us, (unsigned long long)expected_us,
           (unsigned)min, (unsigned)max, mean);
}

static void block_stats(const uint16_t *samples, uint32_t count,
                        float *mean, float *rms, float *peak)
{
    uint32_t sum = 0;
    for (uint32_t i = 0; i < count; i++) {
        sum += samples[i];
    }
    const int32_t center = (int32_t)(sum / count);

    uint64_t squares = 0;
    uint32_t largest = 0;
    for (uint32_t i = 0; i < count; i++) {
        const int32_t deviation = (int32_t)samples[i] - center;
        const uint32_t size = deviation < 0 ? (uint32_t)-deviation : (uint32_t)deviation;
        squares += (uint64_t)(deviation * deviation);
        if (size > largest) {
            largest = size;
        }
    }

    *mean = (float)sum / (float)count;
    *rms = sqrtf((float)squares / (float)count);
    *peak = (float)largest;
}

static void print_mic_bias(const uint16_t *samples, uint32_t count, uint32_t time_us)
{
    (void)time_us;
    if (samples == NULL || count == 0) {
        return;
    }
    float mean, rms, peak;
    block_stats(samples, count, &mean, &rms, &peak);
    (void)rms;
    (void)peak;
    printf("mic: bias %.3f V\r\n", (double)platform_adc_volts(mean));
}

static void print_mic_level(const uint16_t *samples, uint32_t count, uint32_t time_us)
{
    (void)time_us;
    if (samples == NULL || count == 0) {
        return;
    }
    float mean, rms, peak;
    block_stats(samples, count, &mean, &rms, &peak);
    (void)mean;
    const float rms_mv = platform_adc_volts(rms) * 1000.0f;
    const float peak_mv = platform_adc_volts(peak) * 1000.0f;
    const uint32_t window_ms = (uint32_t)(((uint64_t)count * 1000u +
                                           PLATFORM_SAMPLE_RATE_HZ / 2u) /
                                          PLATFORM_SAMPLE_RATE_HZ);
    printf("mic: level %.1f mV rms, peak %.1f mV, %u ms\r\n",
           (double)rms_mv, (double)peak_mv, (unsigned)window_ms);
}

static bool start_block(uint32_t count, block_task_callback_t callback)
{
    if (telemetry_task_get_state() == TELEMETRY_STATE_RUN ||
        !block_task_start(count, callback)) {
        printf("error: adc busy\r\n");
        return false;
    }
    return true;
}

static void cmd_dma_cap(const command_t *command)
{
    uint32_t count;
    if (command->argc != 1 || !parse_u32(command->argv[0], &count)) {
        printf("error: usage dma_cap <N>\r\n");
        return;
    }
    if (count == 0 || count > PLATFORM_BLOCK_MAX) {
        printf("error: N must be 1..8192\r\n");
        return;
    }
    (void)start_block(count, print_dma_cap);
}

static void cmd_mic_bias(const command_t *command)
{
    (void)command;
    (void)start_block(4410, print_mic_bias);
}

static void cmd_mic_level(const command_t *command)
{
    uint32_t window_ms = MIC_DEFAULT_WINDOW_MS;
    if (command->argc > 1 ||
        (command->argc == 1 && !parse_u32(command->argv[0], &window_ms))) {
        printf("error: usage mic_level [<ms>]\r\n");
        return;
    }

    const uint64_t count = (uint64_t)window_ms * PLATFORM_SAMPLE_RATE_HZ / 1000u;
    if (count == 0 || count > PLATFORM_BLOCK_MAX) {
        printf("error: ms must be 1..185\r\n");
        return;
    }

    (void)start_block((uint32_t)count, print_mic_level);
}

static void cmd_stream_start(const command_t *command)
{
    uint32_t bits = 16;
    if (command->argc > 1 ||
        (command->argc == 1 && !parse_u32(command->argv[0], &bits)) ||
        (bits != 8 && bits != 16)) {
        printf("error: usage stream_start [8|16]\r\n");
        return;
    }

    if (telemetry_task_get_state() == TELEMETRY_STATE_RUN ||
        !stream_task_start((uint8_t)bits)) {
        printf("error: adc busy\r\n");
        return;
    }

    led_task_set_state(LED_STATE_OFF);
    platform_blink_start(STREAM_BLINK_PERIOD_MS);
    printf("stream: started, %u Hz, %u bit\r\n",
           (unsigned)PLATFORM_SAMPLE_RATE_HZ, (unsigned)bits);
}

static void cmd_stream_stop(const command_t *command)
{
    (void)command;
    stream_task_stop();
    platform_blink_stop();
    printf("stream: stopped, %u frames, %u samples, %u overruns\r\n",
           (unsigned)stream_task_get_frames(),
           (unsigned)stream_task_get_samples(),
           (unsigned)stream_task_get_overruns());
}

static void cmd_generate_tone(const command_t *command)
{
    uint32_t freq_hz;
    if (command->argc != 1 || !parse_u32(command->argv[0], &freq_hz)) {
        printf("error: usage generate_tone <Hz>\r\n");
        return;
    }
    if (!platform_tone_set(freq_hz)) {
        printf("error: Hz must be 0 or 20..20000\r\n");
        return;
    }
    if (freq_hz == 0) {
        printf("tone: off\r\n");
    } else {
        printf("tone: %u Hz\r\n", (unsigned)freq_hz);
    }
}

static void cmd_wdt_enable(const command_t *command)
{
    uint32_t timeout_ms;
    if (command->argc != 1 || !parse_u32(command->argv[0], &timeout_ms)) {
        printf("error: usage wdt_enable <timeout_ms>\r\n");
        return;
    }
    if (!platform_watchdog_enable(timeout_ms)) {
        printf("error: timeout_ms must be 1..8388\r\n");
        return;
    }
    printf("wdt: enabled, timeout %u ms\r\n", (unsigned)timeout_ms);
}

static void cmd_hang(const command_t *command)
{
    (void)command;
    printf("hang: superloop stopped\r\n");
    while (1) {
    }
}

static void cmd_reset_reason(const command_t *command)
{
    (void)command;
    uint32_t restarts;
    const bool watchdog = platform_watchdog_caused_reset(&restarts);
    printf("reset: %s, restarts %u\r\n", watchdog ? "watchdog" : "other",
           (unsigned)restarts);
}


// LED

static void print_led_state(void){
    const char *name_state;
    switch (led_task_get_state())
    {
    case LED_STATE_OFF:
        name_state = "off";
        break;
    case LED_STATE_ON:
        name_state = "on";
        break;
    default:
        name_state = "blink";
        break;
    }
    printf("led: %s, period %lu ms \r\n", name_state, led_task_get_period_ms());
}

static void cmd_led_period(const command_t *command)
{
    uint32_t period_ms;

    if (command->argc != 1 || !parse_u32(command->argv[0], &period_ms))
    {
        printf("error: usage led_period <period_ms>\r\n");
        return;
    }

    // годится ли такой период, решает задача светодиода
    if (!led_task_set_period_ms(period_ms))
    {
        printf("error: period_ms must be greater than 0\r\n");
        return;
    }

    // ответ: состояние и период светодиода
    print_led_state();
}

static void cmd_led_enable(const command_t *command)
{
    led_task_set_state(LED_STATE_ON);
    // ответ: состояние и период светодиода
    print_led_state();
}

static void cmd_led_disable(const command_t *command)
{
    led_task_set_state(LED_STATE_OFF);
    // ответ: состояние и период светодиода
    print_led_state();
}

static void cmd_led_blink(const command_t *command)
{
    led_task_set_state(LED_STATE_BLINK);
    // ответ: состояние и период светодиода
    print_led_state();
}



// BUTTON
static void cmd_button(const command_t *command)
{
    (void)command; // пояняем компилятору, что мы не используем аргументы команды
    printf("button: %s, presses %u\r\n", get_button_statename(), (unsigned)button_task_get_press_count());
    
}



// PI


static void cmd_pi_start(const command_t *command){

        // Значение по умолчанию
    uint32_t terms = 1000000;

    // 1. Слишком много аргументов?
    if (command->argc > 1) {
        printf("error: usage pi_start [<terms>]\r\n");
        return;
    }

    // 2. Аргумент есть? Тогда пробуем его распарсить
    if (command->argc == 1) {
        if (!parse_u32(command->argv[0], &terms)) {
            printf("error: usage pi_start [<terms>]\r\n");
            return;
        }
        if (terms == 0) {
            printf("error: terms must be greater than 0\r\n");
            return;
        }
    }
    
    // Если argc == 0, мы просто пропускаем этот блок и используем terms = 1000000

    // 3. Проверяем состояние задачи
    if (pi_task_get_state() == PI_TASK_STATE_RUNNING) {
        printf("error: pi is busy\r\n");
        return;
    }

    // 4. Запускаем расчет
    if (!pi_task_start(terms)) {
        printf("error: pi calculation failed to start\r\n");
        return;
    }

    printf("pi: started, %u terms\r\n", (unsigned)terms);
}







static void cmd_pi(const command_t *command){
    (void)command;
    pi_task_state_t state = pi_task_get_state();
    if (state == PI_TASK_STATE_IDLE){
        printf("pi: not started\r\n");
    }else if (state == PI_TASK_STATE_RUNNING){
        printf("pi: running\r\n");
    }else if (state == PI_TASK_STATE_READY){
        double result;
        uint64_t time_us;
        pi_task_get_result(&result, &time_us);
        printf("pi: %.9f in %llu ms\r\n", result, (unsigned long long)(time_us/1000)); // convert to milliseconds
    }

}

// PROFILING
#if PROFILING_ENABLED
static void cmd_profiling(const command_t *command)
{
    (void)command;
    profiling_result_t r;
    for (uint32_t id = 0; id < PROFILING_MAX_STOPWATCHES; id++) {
        if (!profiling_get(id, &r)) continue;

        // mean в profiling_result_t — целые микросекунды;
        // сотые доли считаем для печати из суммы и числа замеров
        uint32_t mean_centi = (r.number_measurements > 0)
            ? (uint32_t)(((uint64_t)r.sum_us * 100) / r.number_measurements)
            : 0;

        printf("%-10s count %-10u mean %u.%02u us max %llu us\r\n",
               r.name,
               (unsigned)r.number_measurements,
               (unsigned)(mean_centi / 100),
               (unsigned)(mean_centi % 100),
               (unsigned long long)r.max);
    }
}
#else
static void cmd_profiling(const command_t *command){
    (void)command;
    printf("profiling is disabled in this build\r\n");
}
#endif

static void cmd_profiling_reset(const command_t *command)
{
    (void)command;
    profiling_reset();
    printf("profiling reset\r\n");
}
