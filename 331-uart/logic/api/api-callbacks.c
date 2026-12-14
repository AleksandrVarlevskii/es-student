

#include "api-commands.h"
#include "device/device.h"
#include "profiling/profiling.h"
#include "led-task/led-task.h"
#include "button-task/button-task.h"
#include "pi-task/pi-task.h"
#include "firmware.h"
#include "systime/systime.h"
#include "edge-task/edge-task.h"
#include "uart-task/uart-task.h"
#include "block-task/block-task.h"

#include <ctype.h>
#include <errno.h>
#include <stdlib.h>
#include <string.h>
#include <stdio.h>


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
static void cmd_edge(const command_t *command);
static void print_edge(platform_line_mode_t mode, bool ok, uint32_t rise_us, uint32_t fall_us);
static void cmd_loop(const command_t *command);
static void cmd_echo(const command_t *command);
static void print_echo(const uint8_t *data, size_t size, uint32_t errors);
static void cmd_link(const command_t *command);
static void cmd_baud_shift(const command_t *command);
static void cmd_text(const command_t *command);
static void cmd_parity(const command_t *command);
static void print_link_forth(const uint8_t *data, size_t size, uint32_t errors);
static void print_link_back(const uint8_t *data, size_t size, uint32_t errors);
static void print_text(const uint8_t *data, size_t size, uint32_t errors);
static void cmd_block(const command_t *command);
static void print_block(const uint8_t *data, size_t size, uint32_t errors);
static void cmd_scope(const command_t *command);
static void print_scope(const uint16_t *samples, uint32_t count, uint32_t time_us);
static void print_scope_rx(const uint8_t *data, size_t size, uint32_t errors);
static bool get_text_argument(const command_t *command, const char *usage, const char **text);

#define MAX_ECHO_TEXT 32u
#define BLOCK_SIZE 64u
#define UART_BASE_BAUD 115200u
#define SCOPE_SAMPLES PLATFORM_BLOCK_MAX
#define SCOPE_BAUD_MIN 9600u
#define SCOPE_TEXT_MAX 4u
static const char text_line[] = "0123456789ABCDEFGHIJKLMNOPQRSTUV";
static uint8_t block_data[BLOCK_SIZE];
static bool block_irq_mode;
static bool scope_active;
static uint32_t scope_baud;
static uint8_t scope_rx[UART_TASK_MAX];
static size_t scope_rx_size;
static uint32_t scope_rx_errors;
static bool scope_rx_done;
static bool scope_failed;
static const uint16_t *scope_samples;
static uint32_t scope_count;


const api_command_t api_commands[] = {
    { "info",            "device passport",                                   cmd_info            },
    { "uptime",          "time since reset",                                  cmd_uptime          },
    { "edge",            "rise and fall of the RC line: edge pp|od",          cmd_edge            },
    { "loop",            "UART0 loopback: loop internal|pins",                cmd_loop            },
    { "echo",            "text through UART0 and back: echo <text>",           cmd_echo            },
    { "link",            "text from UART0 to UART1 and back: link <text>",     cmd_link            },
    { "baud_shift",      "shift UART1 baud rate: baud_shift <percent>",        cmd_baud_shift      },
    { "text",            "32 characters from UART1 to UART0",                  cmd_text             },
    { "parity",          "parity of UART0 and UART1: parity <rx> <tx>",        cmd_parity           },
    { "block",           "64 bytes from UART1 to UART0: block irq|poll",       cmd_block            },
    { "scope",           "UART0 line on ADC: scope <baud> <text>",            cmd_scope             },
    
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

static void print_edge(platform_line_mode_t mode, bool ok, uint32_t rise_us, uint32_t fall_us)
{
    const char *mode_name = mode == PLATFORM_LINE_PUSH_PULL ? "pp" : "od";
    if (!ok) {
        printf("edge %s: timeout\r\n", mode_name);
        return;
    }
    printf("edge %s: rise %.1f ms, fall %.1f ms\r\n", mode_name,
           (double)rise_us / 1000.0, (double)fall_us / 1000.0);
}

static void cmd_edge(const command_t *command)
{
    platform_line_mode_t mode;
    if (command->argc != 1) {
        printf("error: usage edge pp|od\r\n");
        return;
    }
    if (strcmp(command->argv[0], "pp") == 0) {
        mode = PLATFORM_LINE_PUSH_PULL;
    } else if (strcmp(command->argv[0], "od") == 0) {
        mode = PLATFORM_LINE_OPEN_DRAIN;
    } else {
        printf("error: usage edge pp|od\r\n");
        return;
    }
    if (!edge_task_start(mode, print_edge)) {
        printf("error: edge is busy\r\n");
    }
}

static void print_uart_errors(uint32_t errors)
{
    printf("err:");
    if (errors == 0) {
        printf(" none");
        return;
    }
    if (errors & PLATFORM_UART_FE) printf(" FE");
    if (errors & PLATFORM_UART_PE) printf(" PE");
    if (errors & PLATFORM_UART_BE) printf(" BE");
    if (errors & PLATFORM_UART_OE) printf(" OE");
}

static void print_uart_bytes(const uint8_t *data, size_t size)
{
    for (size_t i = 0; i < size; i++) {
        putchar(isprint((unsigned char)data[i]) ? (int)data[i] : '.');
    }
}

static void print_echo(const uint8_t *data, size_t size, uint32_t errors)
{
    printf("rx: ");
    print_uart_bytes(data, size);
    printf(" ");
    print_uart_errors(errors);
    printf("\r\n");
}

static void cmd_loop(const command_t *command)
{
    if (command->argc != 1 ||
        (strcmp(command->argv[0], "internal") != 0 &&
         strcmp(command->argv[0], "pins") != 0)) {
        printf("error: usage loop internal|pins\r\n");
        return;
    }

    const bool internal = strcmp(command->argv[0], "internal") == 0;
    platform_uart_loop_set(internal);
    printf("loop: %s\r\n", internal ? "internal" : "pins");
}

static void cmd_echo(const command_t *command)
{
    const char *text;
    if (!get_text_argument(command, "echo <text>", &text)) {
        return;
    }
    const size_t size = strlen(text);
    if (!uart_task_start(PLATFORM_UART0, PLATFORM_UART0,
                         (const uint8_t *)text, size, print_echo)) {
        printf("error: uart is busy\r\n");
    }
}

static bool get_text_argument(const command_t *command, const char *usage, const char **text)
{
    if (command->argc != 1) {
        printf("error: usage %s\r\n", usage);
        return false;
    }
    if (strlen(command->argv[0]) > MAX_ECHO_TEXT) {
        printf("error: text longer than 32\r\n");
        return false;
    }
    *text = command->argv[0];
    return true;
}

static void print_link_back(const uint8_t *data, size_t size, uint32_t errors)
{
    printf("1->0: ");
    print_uart_bytes(data, size);
    printf(" ");
    print_uart_errors(errors);
    printf("\r\n");
}

static void print_link_forth(const uint8_t *data, size_t size, uint32_t errors)
{
    printf("0->1: ");
    print_uart_bytes(data, size);
    printf(" ");
    print_uart_errors(errors);
    printf("\r\n");

    if (!uart_task_start(PLATFORM_UART1, PLATFORM_UART0, data, size, print_link_back)) {
        printf("error: uart is busy\r\n");
    }
}

static void cmd_link(const command_t *command)
{
    const char *text;
    if (!get_text_argument(command, "link <text>", &text)) {
        return;
    }
    if (!uart_task_start(PLATFORM_UART0, PLATFORM_UART1,
                         (const uint8_t *)text, strlen(text), print_link_forth)) {
        printf("error: uart is busy\r\n");
    }
}

static void cmd_baud_shift(const command_t *command)
{
    if (command->argc != 1) {
        printf("error: usage baud_shift <percent>\r\n");
        return;
    }
    errno = 0;
    char *end = NULL;
    const long percent = strtol(command->argv[0], &end, 10);
    if (end == command->argv[0] || *end != '\0' || errno == ERANGE) {
        printf("error: usage baud_shift <percent>\r\n");
        return;
    }
    if (percent < -50 || percent > 50) {
        printf("error: percent must be -50..50\r\n");
        return;
    }

    const uint32_t requested = UART_BASE_BAUD * (100 + percent) / 100;
    const uint32_t actual = platform_uart_baud_set(PLATFORM_UART1, requested);
    printf("baud_shift: uart1 %u baud\r\n", (unsigned)actual);
}

static void print_text(const uint8_t *data, size_t size, uint32_t errors)
{
    printf("text: %u chars ", (unsigned)size);
    print_uart_bytes(data, size);
    printf(" ");
    print_uart_errors(errors);
    printf("\r\n");
}

static void cmd_text(const command_t *command)
{
    (void)command;
    if (!uart_task_start(PLATFORM_UART1, PLATFORM_UART0,
                         (const uint8_t *)text_line, sizeof(text_line) - 1,
                         print_text)) {
        printf("error: uart is busy\r\n");
    }
}

static bool parse_parity(const char *text, platform_parity_t *parity)
{
    if (strcmp(text, "none") == 0) {
        *parity = PLATFORM_PARITY_NONE;
    } else if (strcmp(text, "even") == 0) {
        *parity = PLATFORM_PARITY_EVEN;
    } else if (strcmp(text, "odd") == 0) {
        *parity = PLATFORM_PARITY_ODD;
    } else {
        return false;
    }
    return true;
}

static const char *parity_name(platform_parity_t parity)
{
    static const char *const names[] = { "none", "even", "odd" };
    return names[parity];
}

static void cmd_parity(const command_t *command)
{
    platform_parity_t rx_parity, tx_parity;
    if (command->argc != 2 || !parse_parity(command->argv[0], &rx_parity) ||
        !parse_parity(command->argv[1], &tx_parity)) {
        printf("error: usage parity none|even|odd none|even|odd\r\n");
        return;
    }

    platform_uart_parity_set(PLATFORM_UART0, rx_parity);
    platform_uart_parity_set(PLATFORM_UART1, tx_parity);
    printf("parity: uart0 %s, uart1 %s\r\n",
           parity_name(rx_parity), parity_name(tx_parity));
}

static void print_block(const uint8_t *data, size_t size, uint32_t errors)
{
    platform_uart_rx_irq_set(false);
    const bool match = size > 0 && size <= BLOCK_SIZE &&
                       memcmp(data, block_data, size) == 0;
    printf("block %s: %u/%u %s, ", block_irq_mode ? "irq" : "poll",
           (unsigned)size, (unsigned)BLOCK_SIZE, match ? "match" : "mismatch");
    print_uart_errors(errors);
    printf("\r\n");
}

static void cmd_block(const command_t *command)
{
    if (command->argc != 1 ||
        (strcmp(command->argv[0], "irq") != 0 &&
         strcmp(command->argv[0], "poll") != 0)) {
        printf("error: usage block irq|poll\r\n");
        return;
    }

    const bool irq_mode = strcmp(command->argv[0], "irq") == 0;
    for (uint32_t i = 0; i < BLOCK_SIZE; i++) {
        block_data[i] = (uint8_t)i;
    }
    block_irq_mode = irq_mode;
    platform_uart_rx_irq_set(irq_mode);
    if (!uart_task_start(PLATFORM_UART1, PLATFORM_UART0, block_data,
                         BLOCK_SIZE, print_block)) {
        platform_uart_rx_irq_set(false);
        printf("error: uart is busy\r\n");
    }
}


static void finish_scope(void)
{
    if (scope_samples == NULL || !scope_rx_done) {
        return;
    }

    platform_uart_baud_set(PLATFORM_UART0, UART_BASE_BAUD);
    platform_uart_baud_set(PLATFORM_UART1, UART_BASE_BAUD);
    if (!scope_failed) {
        printf("scope: %u samples, %u Hz, %u baud, uart1 ",
               (unsigned)scope_count, (unsigned)PLATFORM_SAMPLE_RATE_HZ,
               (unsigned)scope_baud);
        print_uart_bytes(scope_rx, scope_rx_size);
        printf(" ");
        print_uart_errors(scope_rx_errors);
        printf("\r\n");
        for (uint32_t i = 0; i < scope_count; i++) {
            printf("%u%c", (unsigned)scope_samples[i],
                   ((i + 1) % 16 == 0 || i + 1 == scope_count) ? '\n' : ' ');
        }
        printf("scope: end\r\n");
    }

    scope_samples = NULL;
    scope_active = false;
}

static void print_scope_rx(const uint8_t *data, size_t size, uint32_t errors)
{
    if (size > sizeof(scope_rx)) {
        size = sizeof(scope_rx);
    }
    memcpy(scope_rx, data, size);
    scope_rx_size = size;
    scope_rx_errors = errors;
    scope_rx_done = true;
    finish_scope();
}

static void print_scope(const uint16_t *samples, uint32_t count, uint32_t time_us)
{
    (void)time_us;
    scope_samples = samples;
    scope_count = count;
    finish_scope();
}

static void cmd_scope(const command_t *command)
{
    uint32_t baud;
    if (command->argc != 2 || !parse_u32(command->argv[0], &baud) ||
        baud < SCOPE_BAUD_MIN || baud > UART_BASE_BAUD ||
        command->argv[1][0] == '\0' ||
        strlen(command->argv[1]) > SCOPE_TEXT_MAX) {
        printf("error: usage scope <baud> <text>\r\n");
        return;
    }
    if (scope_active || uart_task_busy()) {
        printf("error: uart is busy\r\n");
        return;
    }

    platform_uart_baud_set(PLATFORM_UART0, baud);
    platform_uart_baud_set(PLATFORM_UART1, baud);
    scope_baud = baud;
    scope_rx_size = 0;
    scope_rx_errors = 0;
    scope_rx_done = false;
    scope_failed = false;
    scope_samples = NULL;
    scope_active = true;

    if (!block_task_start(SCOPE_SAMPLES, print_scope)) {
        scope_active = false;
        platform_uart_baud_set(PLATFORM_UART0, UART_BASE_BAUD);
        platform_uart_baud_set(PLATFORM_UART1, UART_BASE_BAUD);
        printf("error: adc busy\r\n");
        return;
    }

    if (!uart_task_start(PLATFORM_UART0, PLATFORM_UART1,
                         (const uint8_t *)command->argv[1],
                         strlen(command->argv[1]), print_scope_rx)) {
        scope_failed = true;
        scope_rx_done = true;
        printf("error: uart is busy\r\n");
    }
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
