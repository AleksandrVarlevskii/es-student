#include <math.h>
#include <stdio.h>
#include <stdint.h>
#include "pico/stdlib.h"
#include "hardware/adc.h"
#include "hardware/pwm.h"
#include "hardware/uart.h"

// ------------------- НАСТРОЙКА ОТКЛИКА СЕРВЫ -------------------
// Параметры подобраны по flower_data_20261206_113502.csv:
// |R_relative_pct|: медиана ~18%, 90-й перцентиль ~46%; среднее отклонение:
// медиана ~18%, 95-й перцентиль ~49%. Предыдущий диапазон до 50% насыщался.
//
// При подключённом цветке синус всегда имеет базовый размах BASE_AMPLITUDE_DEG,
// чтобы серва продолжала колебаться и в покое. Изменение сопротивления добавляет
// размах до MAX_SINE_AMPLITUDE_DEG. До AMP_NOISE_FLOOR_PCT добавки нет.
// Снизьте AMP_MAX_RESPONSE_PCT для более сильного отклика на касание;
// увеличьте AMP_NOISE_FLOOR_PCT, чтобы игнорировать мелкие изменения.
#define MAX_SINE_AMPLITUDE_DEG       78.0f
#define BASE_AMPLITUDE_DEG           15.0f
#define AMP_NOISE_FLOOR_PCT          5.0f
#define AMP_MAX_RESPONSE_PCT         100.0f

// Частота меняется от FREQ_MIN_HZ до FREQ_MAX_HZ по среднему модулю отклонения.
// Достигает максимума при FREQ_MAX_RESPONSE_PCT. Увеличение этого порога
// снижает чувствительность, уменьшение повышает её.
#define FREQ_MIN_HZ                  0.50f
#define FREQ_MAX_HZ                  3.00f
// Ниже этого среднего отклонения частота остается минимальной.
#define FREQ_NOISE_FLOOR_PCT         5.0f
#define FREQ_MAX_RESPONSE_PCT        75.0f
// Меньше значение — быстрее частота реагирует на изменение сигнала,
// но сильнее слышны/видны кратковременные скачки.
#define AVG_DEV_TIME_MS              350.0f

// Сопротивление для относительного отклонения сравнивается с локальным
// средним. При подключении оно сразу набирается за CONTACT_BASELINE_MS,
// поэтому ожидания десятков секунд нет. Затем среднее адаптируется медленно.
#define RESISTANCE_MEAN_TIME_MS      8000.0f
#define CONTACT_BASELINE_MS          180u

// Контроль питания/лампы. Порог сравнивается именно с напряжением на GP27,
// уже уменьшенным делителем 1:2. Проверка при старте, затем каждые 3 минуты.
// При напряжении GP27 ниже 1,25 В лампа мигает без блокировки цикла.
#define LAMP_PIN                     6u
#define LAMP_ACTIVE_LEVEL            1u  // HIGH на GP6 включает лампу
// Лампа включена постоянно с запуска; проверка напряжения не меняет GP6.
#define LAMP_FORCE_ON_FOR_DEBUG      1u
#define SUPPLY_ADC_PIN               27u  // GP27 / ADC1
#define LOW_VOLTAGE_ENTER_V          1.25f  // непосредственно измеренное напряжение на GP27
#define LOW_VOLTAGE_EXIT_V           1.30f  // порог возврата с небольшим гистерезисом
#define SUPPLY_CHECK_INTERVAL_MS     180000u
#define LAMP_BLINK_INTERVAL_MS       500u
#define SUPPLY_AVERAGE_SAMPLES       16u

// По предыдущим измерениям разомкнутая цепь давала ADC около 2520, а цветок
// обычно ниже 2000. Порог разрыва/подключения с гистерезисом можно подстроить.
// Разрыв: ADC >= OPEN_ADC_THRESHOLD; подключение: ADC <= CONNECT_ADC_THRESHOLD.
#define OPEN_ADC_THRESHOLD           2200u
#define CONNECT_ADC_THRESHOLD        2050u
#define CONTACT_CONFIRM_MS           120u

// ------------------------- ПОДКЛЮЧЕНИЯ -------------------------
#define ADC_PIN                      26u  // GP26 / ADC0
#define SERVO_PIN                    15u  // сигнал FS90
#define LED_PIN                      25u
#define UART_TX_PIN                  16u  // UART0 TX, передача только в ПК
#define UART_RX_PIN                  17u
#define UART_BAUD                    115200u

// Сохранена формула преобразования из исходного проекта.
#define AMP_GAIN                     3.17f
#define ADC_VREF                     3.3f
#define FIXED_RESISTOR_OHM           10400000.0f

#define SERVO_CENTER_DEG             90.0f
#define ANGLE_MIN_DEG                10.0f
#define ANGLE_MAX_DEG                170.0f
#define SERVO_PERIOD_US              20000u
#define SERVO_MIN_US                 1000.0f
#define SERVO_MAX_US                 2000.0f
#define SAMPLE_PERIOD_MS             2u
#define REPORT_EVERY_MS              10u
#define EMA_ALPHA                    0.65f
#define MEDIAN_SAMPLES               3u
#define PI_F                         3.14159265358979323846f

static uint16_t median_buffer[MEDIAN_SAMPLES];
static unsigned median_index;
static unsigned median_count;
static uint servo_slice;

static uint16_t adc_median(uint16_t sample) {
    median_buffer[median_index] = sample;
    median_index = (median_index + 1u) % MEDIAN_SAMPLES;
    if (median_count < MEDIAN_SAMPLES) median_count++;
    uint16_t sorted[MEDIAN_SAMPLES];
    for (unsigned i = 0; i < median_count; ++i) sorted[i] = median_buffer[i];
    for (unsigned i = 1; i < median_count; ++i) {
        uint16_t value = sorted[i];
        int j = (int)i - 1;
        while (j >= 0 && sorted[j] > value) { sorted[j + 1] = sorted[j]; --j; }
        sorted[j + 1] = value;
    }
    return sorted[median_count / 2u];
}

static float read_gp27_voltage(void) {
    adc_select_input(1); // GP27 / ADC1
    (void)adc_read();    // выбросить первое чтение после переключения канала
    uint32_t sum = 0;
    for (unsigned i = 0; i < SUPPLY_AVERAGE_SAMPLES; ++i) {
        sum += adc_read();
    }
    adc_select_input(0); // вернуть датчик цветка на GP26 / ADC0
    const float adc_voltage = ((float)sum / (float)SUPPLY_AVERAGE_SAMPLES) *
        (ADC_VREF / 4095.0f);
    return adc_voltage;
}

static float adc_to_resistance(uint16_t raw) {
    const float voltage = (float)raw * (ADC_VREF / 4095.0f);
    const float denominator = AMP_GAIN * ADC_VREF - voltage;
    if (denominator <= 0.001f) return 200000000.0f;
    float resistance = voltage * FIXED_RESISTOR_OHM / denominator;
    if (resistance < 1.0f) resistance = 1.0f;
    if (resistance > 200000000.0f) resistance = 200000000.0f;
    return resistance;
}

static void servo_init(void) {
    gpio_set_function(SERVO_PIN, GPIO_FUNC_PWM);
    servo_slice = pwm_gpio_to_slice_num(SERVO_PIN);
    pwm_config cfg = pwm_get_default_config();
    pwm_config_set_clkdiv(&cfg, 125.0f);
    pwm_config_set_wrap(&cfg, SERVO_PERIOD_US - 1u);
    pwm_init(servo_slice, &cfg, true);
}

static uint16_t servo_set_angle(float angle) {
    if (angle < ANGLE_MIN_DEG) angle = ANGLE_MIN_DEG;
    if (angle > ANGLE_MAX_DEG) angle = ANGLE_MAX_DEG;
    const float ratio = (angle - ANGLE_MIN_DEG) / (ANGLE_MAX_DEG - ANGLE_MIN_DEG);
    const uint16_t pulse = (uint16_t)(SERVO_MIN_US +
        ratio * (SERVO_MAX_US - SERVO_MIN_US) + 0.5f);
    pwm_set_gpio_level(SERVO_PIN, pulse);
    return pulse;
}

int main(void) {
    uart_init(uart0, UART_BAUD);
    gpio_set_function(UART_TX_PIN, GPIO_FUNC_UART);
    gpio_set_function(UART_RX_PIN, GPIO_FUNC_UART);
    gpio_init(LED_PIN); gpio_set_dir(LED_PIN, GPIO_OUT);
    gpio_init(LAMP_PIN); gpio_set_dir(LAMP_PIN, GPIO_OUT);
    gpio_put(LAMP_PIN, LAMP_ACTIVE_LEVEL);
    adc_init(); adc_gpio_init(ADC_PIN); adc_gpio_init(SUPPLY_ADC_PIN); adc_select_input(0);
    servo_init();

    uart_puts(uart0,
        "time_ms,adc_raw,R_ohm,R_filtered_ohm,R_mean_ohm,R_relative_pct,"
        "R_avg_deviation_pct,sine_amplitude_deg,frequency_hz,angle_cmd_deg,"
        "servo_pulse_us,sensor_connected\n");

    bool connected = false;
    bool candidate_active = false;
    bool candidate_connecting = false;
    uint32_t candidate_since_ms = 0;
    uint32_t connect_capture_until_ms = 0;
    uint32_t connect_capture_count = 0;
    float connect_capture_sum = 0.0f;
    float filtered_r = 0.0f, mean_r = 0.0f, avg_abs_deviation = 0.0f;
    bool filter_initialized = false;
    float phase = 0.0f;
    absolute_time_t last_phase_time = get_absolute_time();
    absolute_time_t last_report = last_phase_time;
    uint32_t samples = 0;
    bool low_voltage = false;
#if !LAMP_FORCE_ON_FOR_DEBUG
    bool lamp_output = true;
    uint32_t last_lamp_toggle_ms = 0;
#endif
    uint32_t last_voltage_check_ms = 0;

    while (true) {
        const uint32_t now_ms = to_ms_since_boot(get_absolute_time());

        // Первая проверка выполняется сразу при запуске, затем — раз в несколько минут.
        if (samples == 0 || now_ms - last_voltage_check_ms >= SUPPLY_CHECK_INTERVAL_MS) {
            const float gp27_voltage = read_gp27_voltage();
            if (!low_voltage && gp27_voltage < LOW_VOLTAGE_ENTER_V) {
                low_voltage = true;
            } else if (low_voltage && gp27_voltage >= LOW_VOLTAGE_EXIT_V) {
                low_voltage = false;
            }
            last_voltage_check_ms = now_ms;
        }

        // Отладочный режим принудительно держит GP6 в активном состоянии.
        // При LAMP_FORCE_ON_FOR_DEBUG=0 включается штатное неблокирующее мигание.
#if LAMP_FORCE_ON_FOR_DEBUG
        gpio_put(LAMP_PIN, LAMP_ACTIVE_LEVEL);
#else
        // Мигаем переключением GPIO по времени, не задерживая измерения и серву.
        if (low_voltage) {
            if (now_ms - last_lamp_toggle_ms >= LAMP_BLINK_INTERVAL_MS) {
                lamp_output = !lamp_output;
                gpio_put(LAMP_PIN, lamp_output ? LAMP_ACTIVE_LEVEL : !LAMP_ACTIVE_LEVEL);
                last_lamp_toggle_ms = now_ms;
            }
        } else if (!lamp_output) {
            lamp_output = true;
            gpio_put(LAMP_PIN, LAMP_ACTIVE_LEVEL);
        }
#endif

        const uint16_t adc_raw = adc_median(adc_read());
        const float resistance = adc_to_resistance(adc_raw);

        // Состояние подключения с подтверждением и гистерезисом.
        bool wants_connect = !connected && adc_raw <= CONNECT_ADC_THRESHOLD;
        bool wants_disconnect = connected && adc_raw >= OPEN_ADC_THRESHOLD;
        if (wants_connect || wants_disconnect) {
            const bool target_connecting = wants_connect;
            if (!candidate_active || candidate_connecting != target_connecting) {
                candidate_active = true;
                candidate_connecting = target_connecting;
                candidate_since_ms = now_ms;
            } else if (now_ms - candidate_since_ms >= CONTACT_CONFIRM_MS) {
                connected = target_connecting;
                candidate_active = false;
                filter_initialized = false;
                avg_abs_deviation = 0.0f;
                phase = 0.0f;
                if (connected) {
                    connect_capture_until_ms = now_ms + CONTACT_BASELINE_MS;
                    connect_capture_count = 0;
                    connect_capture_sum = 0.0f;
                }
            }
        } else {
            candidate_active = false;
        }

        float relative_pct = 0.0f;
        float amplitude_deg = 0.0f;
        float frequency_hz = 0.0f;
        // При разрыве цепи уводим FS90 в максимальное заданное положение.
        float angle = connected ? SERVO_CENTER_DEG : ANGLE_MAX_DEG;

        if (connected) {
            if (!filter_initialized) {
                filtered_r = resistance;
                mean_r = resistance;
                filter_initialized = true;
            } else {
                filtered_r += EMA_ALPHA * (resistance - filtered_r);
            }

            if (connect_capture_count || (int32_t)(connect_capture_until_ms - now_ms) > 0) {
                connect_capture_sum += filtered_r;
                connect_capture_count++;
                if ((int32_t)(now_ms - connect_capture_until_ms) >= 0 && connect_capture_count) {
                    mean_r = connect_capture_sum / (float)connect_capture_count;
                    connect_capture_count = 0;
                    connect_capture_until_ms = now_ms;
                    avg_abs_deviation = 0.0f;
                }
            } else {
                const float mean_alpha = (float)SAMPLE_PERIOD_MS /
                    (RESISTANCE_MEAN_TIME_MS + (float)SAMPLE_PERIOD_MS);
                mean_r += mean_alpha * (filtered_r - mean_r);
            }

            if (mean_r > 1.0f) relative_pct = 100.0f * (filtered_r / mean_r - 1.0f);
            const float avg_alpha = (float)SAMPLE_PERIOD_MS /
                (AVG_DEV_TIME_MS + (float)SAMPLE_PERIOD_MS);
            avg_abs_deviation += avg_alpha * (fabsf(relative_pct) - avg_abs_deviation);

            // Срезаем амплитуду в пределах измеренного шума и растягиваем
            // полезный диапазон 2..5% на весь доступный размах сервы.
            const float abs_relative_pct = fabsf(relative_pct);
            float amp_ratio = (abs_relative_pct - AMP_NOISE_FLOOR_PCT) /
                (AMP_MAX_RESPONSE_PCT - AMP_NOISE_FLOOR_PCT);
            if (amp_ratio < 0.0f) amp_ratio = 0.0f;
            if (amp_ratio > 1.0f) amp_ratio = 1.0f;
            amplitude_deg = BASE_AMPLITUDE_DEG + amp_ratio *
                (MAX_SINE_AMPLITUDE_DEG - BASE_AMPLITUDE_DEG);
            float freq_ratio = (avg_abs_deviation - FREQ_NOISE_FLOOR_PCT) /
                (FREQ_MAX_RESPONSE_PCT - FREQ_NOISE_FLOOR_PCT);
            if (freq_ratio < 0.0f) freq_ratio = 0.0f;
            if (freq_ratio > 1.0f) freq_ratio = 1.0f;
            frequency_hz = FREQ_MIN_HZ + freq_ratio * (FREQ_MAX_HZ - FREQ_MIN_HZ);

            const absolute_time_t phase_now = get_absolute_time();
            int64_t elapsed_us = absolute_time_diff_us(last_phase_time, phase_now);
            last_phase_time = phase_now;
            if (elapsed_us < 0) elapsed_us = 0;
            phase += 2.0f * PI_F * frequency_hz * ((float)elapsed_us / 1000000.0f);
            if (phase >= 2.0f * PI_F) phase = fmodf(phase, 2.0f * PI_F);
            angle = SERVO_CENTER_DEG + amplitude_deg * sinf(phase);
        } else {
            filter_initialized = false;
            last_phase_time = get_absolute_time();
        }

        const uint16_t pulse_us = servo_set_angle(angle);
        if (absolute_time_diff_us(last_report, get_absolute_time()) >=
            (int64_t)REPORT_EVERY_MS * 1000) {
            char line[192];
            snprintf(line, sizeof(line), "%lu,%u,%.0f,%.0f,%.0f,%.4f,%.4f,%.2f,%.3f,%.1f,%u,%u\n",
                (unsigned long)now_ms, (unsigned)adc_raw, resistance, filtered_r,
                mean_r, relative_pct, avg_abs_deviation, amplitude_deg,
                frequency_hz, angle, (unsigned)pulse_us, connected ? 1u : 0u);
            uart_puts(uart0, line);
            last_report = get_absolute_time();
        }
        samples++;
        gpio_put(LED_PIN, connected ? ((samples / 25u) & 1u) : 0u);
        sleep_ms(SAMPLE_PERIOD_MS);
    }
}
