#include <math.h>
#include <stdio.h>
#include <stdint.h>
#include "pico/stdlib.h"
#include "hardware/adc.h"
#include "hardware/pwm.h"
#include "hardware/uart.h"

// GP26/ADC0: sensor, GP15: FS90 signal, GP16: UART0 TX, GP17: UART0 RX.
#define ADC_PIN                  26u
#define SERVO_PIN                15u
#define LED_PIN                  25u
#define UART_TX_PIN              16u
#define UART_RX_PIN              17u
#define UART_BAUD                115200u

// Existing amplifier/divider conversion from the project.
#define AMP_GAIN                 3.17f
#define ADC_VREF                 3.3f
#define FIXED_RESISTOR_OHM       10400000.0f

// ---------- SENSITIVITY / RESPONSE ----------
// +/-0.01% relative resistance change drives the command across the full
// servo range. Lower = even more sensitive; higher = less movement.
#define RELATIVE_FULL_SCALE_PCT  0.01f

// Ignore only changes smaller than this. Zero means no software dead zone.
#define RELATIVE_DEADZONE_PCT    0.0f

// Mean is only the relative reference. A large stable jump automatically
// replaces it so a new plant/contact point works without a reboot.
#define MEAN_TIME_MS             10000.0f
#define BASELINE_STEP_THRESHOLD_PCT 25.0f
#define BASELINE_STEP_STABLE_MS  200u
#define BASELINE_STEP_TOLERANCE_PCT 8.0f

// Keep the full software position range; pulse limits are the FS90 safety cap.
#define ANGLE_MIN_DEG            10.0f
#define ANGLE_MAX_DEG            170.0f
#define SERVO_PERIOD_US          20000u
#define SERVO_MIN_US             1000.0f
#define SERVO_MAX_US             2000.0f

// Minimal sensor smoothing for a very lively response. Higher EMA_ALPHA is
// faster but noisier. Median 3 rejects isolated spikes with little delay.
#define MEDIAN_SAMPLES           3u
#define EMA_ALPHA                0.85f
#define SAMPLE_PERIOD_MS         2u
#define REPORT_EVERY_MS          10u

static uint16_t median_buffer[MEDIAN_SAMPLES];
static unsigned median_index = 0;
static unsigned median_count = 0;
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
        while (j >= 0 && sorted[j] > value) {
            sorted[j + 1] = sorted[j];
            --j;
        }
        sorted[j + 1] = value;
    }
    return sorted[median_count / 2u];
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
    pwm_config_set_clkdiv(&cfg, 125.0f); // 1 MHz counter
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

static float relative_to_angle(float relative_pct) {
    if (relative_pct > RELATIVE_FULL_SCALE_PCT) relative_pct = RELATIVE_FULL_SCALE_PCT;
    if (relative_pct < -RELATIVE_FULL_SCALE_PCT) relative_pct = -RELATIVE_FULL_SCALE_PCT;
    if (relative_pct > -RELATIVE_DEADZONE_PCT &&
        relative_pct < RELATIVE_DEADZONE_PCT) relative_pct = 0.0f;
    const float ratio = relative_pct / RELATIVE_FULL_SCALE_PCT;
    return 90.0f + ratio * ((ANGLE_MAX_DEG - ANGLE_MIN_DEG) * 0.5f);
}

int main(void) {
    uart_init(uart0, UART_BAUD);
    gpio_set_function(UART_TX_PIN, GPIO_FUNC_UART);
    gpio_set_function(UART_RX_PIN, GPIO_FUNC_UART);
    gpio_init(LED_PIN);
    gpio_set_dir(LED_PIN, GPIO_OUT);
    adc_init();
    adc_gpio_init(ADC_PIN);
    adc_select_input(0);
    servo_init();

    uart_puts(uart0,
        "time_ms,adc_raw,R_ohm,R_filtered_ohm,R_mean_ohm,"
        "R_relative_pct,angle_target_deg,angle_cmd_deg,servo_pulse_us,baseline_rebased\n");

    bool filter_initialized = false;
    bool mean_initialized = false;
    float filtered_resistance = 0.0f;
    float mean_resistance = 0.0f;
    float step_candidate_resistance = 0.0f;
    uint32_t step_candidate_start_ms = 0;
    bool step_candidate_active = false;
    absolute_time_t last_report = get_absolute_time();
    uint32_t samples = 0;

    while (true) {
        const uint16_t adc_raw = adc_median(adc_read());
        const float resistance = adc_to_resistance(adc_raw);

        if (!filter_initialized) {
            filtered_resistance = resistance;
            filter_initialized = true;
        } else {
            filtered_resistance += EMA_ALPHA * (resistance - filtered_resistance);
        }

        if (!mean_initialized) {
            mean_resistance = filtered_resistance;
            mean_initialized = true;
        } else {
            const float mean_alpha = SAMPLE_PERIOD_MS / (MEAN_TIME_MS + SAMPLE_PERIOD_MS);
            mean_resistance += mean_alpha * (filtered_resistance - mean_resistance);
        }

        float relative_pct = 100.0f * (filtered_resistance / mean_resistance - 1.0f);
        uint32_t baseline_rebased = 0;

        // Rebase after a large, stable sensor step, such as connecting/moving
        // the electrodes. This prevents a long wait after changing contact.
        if (fabsf(relative_pct) >= BASELINE_STEP_THRESHOLD_PCT) {
            const uint32_t now_ms = to_ms_since_boot(get_absolute_time());
            const float candidate_delta_pct = step_candidate_active
                ? 100.0f * fabsf(filtered_resistance / step_candidate_resistance - 1.0f)
                : 1000.0f;
            if (!step_candidate_active || candidate_delta_pct > BASELINE_STEP_TOLERANCE_PCT) {
                step_candidate_active = true;
                step_candidate_resistance = filtered_resistance;
                step_candidate_start_ms = now_ms;
            } else {
                step_candidate_resistance += 0.10f *
                    (filtered_resistance - step_candidate_resistance);
                if (now_ms - step_candidate_start_ms >= BASELINE_STEP_STABLE_MS) {
                    mean_resistance = step_candidate_resistance;
                    step_candidate_active = false;
                    baseline_rebased = 1;
                    relative_pct = 100.0f * (filtered_resistance / mean_resistance - 1.0f);
                }
            }
        } else {
            step_candidate_active = false;
        }

        const float angle = relative_to_angle(relative_pct);
        const uint16_t pulse_us = servo_set_angle(angle);

        if (absolute_time_diff_us(last_report, get_absolute_time()) >=
            (int64_t)REPORT_EVERY_MS * 1000) {
            const uint32_t time_ms = to_ms_since_boot(get_absolute_time());
            char line[144];
            snprintf(line, sizeof(line), "%lu,%u,%.0f,%.0f,%.0f,%.3f,%.1f,%.1f,%u,%u\n",
                     (unsigned long)time_ms, (unsigned)adc_raw, resistance,
                     filtered_resistance, mean_resistance, relative_pct, angle, angle,
                     (unsigned)pulse_us, (unsigned)baseline_rebased);
            uart_puts(uart0, line);
            last_report = get_absolute_time();
        }

        samples++;
        gpio_put(LED_PIN, (samples / 250u) & 1u);
        sleep_ms(SAMPLE_PERIOD_MS);
    }
}
