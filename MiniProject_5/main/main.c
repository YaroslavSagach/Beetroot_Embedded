#include "driver/gpio.h"
#include "esp_adc/adc_oneshot.h"
#include <math.h>
#include "esp_adc/adc_cali.h"
#include "esp_adc/adc_cali_scheme.h"
#include "driver/ledc.h"
#include <stdbool.h>
#include <stddef.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_log.h"
#include <stdio.h>

// ============================================================
//  Налаштування
// ============================================================
// --- Піни ---
#define PIN_THERM       GPIO_NUM_4      // термістор (вхід АЦП)
#define THERM_CHANNEL   ADC_CHANNEL_3   // ADC1_CH3 = GPIO4 (змінюйте разом із PIN_THERM)
#define PIN_HEATER      GPIO_NUM_5      // база транзистора нагрівача
#define PIN_LED         GPIO_NUM_6      // світлодіод "температуру досягнуто"
#define PIN_BUTTON      GPIO_NUM_0      // кнопка BOOT

// --- Термістор і дільник: 3V3 - R_SERIES - GPIO4 - NTC - GND ---
#define VCC_MV          3300.0f         // напруга дільника, мВ (бажано виміряти)
#define R_SERIES        10000.0f        // постійний резистор, Ом
#define ADC_SAMPLES     64              // кількість вимірів для усереднення

// --- Температура ---
#define TEMP_ROOM_DEF   20.0f           // температура в кімнаті за замовчуванням
#define TEMP_OFFSET     10.0f           // задана = кімнатна + TEMP_OFFSET, °C
#define TEMP_BAND       0.5f            // допуск для світлодіода, °C
#define TEMP_MAX        40.0f           // аварійне вимкнення нагрівача, °C

// --- Регулятор ---
#define KP_VALUES       { 0.15f, 0.2f, 0.3f, 0.5f, 1.0f }  // перемикаються кнопкою
#define KI              0.02f
#define KD              0.2f
#define DT              0.5f            // період регулювання, с

// ============================================================
//  Термістор (АЦП)
// ============================================================
// Опір NTC 10k (B=3950), Ом: від 0 °C з кроком 5 °C
#define TABLE_STEP  5.0f
static const float ntc_table[] = {
    33620, 25924, 20175, 15837, 12535, 10000, 8037,     //  0..30 °C
    6505, 5301, 4348, 3588, 2978, 2486, 2086            // 35..65 °C
};

static adc_oneshot_unit_handle_t adc;   // дескриптор АЦП
static adc_cali_handle_t cali;          // дескриптор калібрування

static void thermistor_init(void)
{
    const adc_oneshot_unit_init_cfg_t unit_cfg = { .unit_id = ADC_UNIT_1 };
    ESP_ERROR_CHECK(adc_oneshot_new_unit(&unit_cfg, &adc));

    const adc_oneshot_chan_cfg_t chan_cfg = {
        .atten = ADC_ATTEN_DB_12,
        .bitwidth = ADC_BITWIDTH_DEFAULT,
    };
    ESP_ERROR_CHECK(adc_oneshot_config_channel(adc, THERM_CHANNEL, &chan_cfg));

    const adc_cali_curve_fitting_config_t cali_cfg = {
        .unit_id = ADC_UNIT_1,
        .chan = THERM_CHANNEL,
        .atten = ADC_ATTEN_DB_12,
        .bitwidth = ADC_BITWIDTH_DEFAULT,
    };
    ESP_ERROR_CHECK(adc_cali_create_scheme_curve_fitting(&cali_cfg, &cali));
}

// Усереднена напруга на термісторі, мВ
static bool read_millivolts(float *mv)
{
    int sum = 0;

    for (int i = 0; i < ADC_SAMPLES; i++) {
        int raw;
        if (adc_oneshot_read(adc, THERM_CHANNEL, &raw) != ESP_OK) {
            return false;
        }
        sum += raw;
    }

    int result;
    if (adc_cali_raw_to_voltage(cali, sum / ADC_SAMPLES, &result) != ESP_OK) {
        return false;
    }
    *mv = (float)result;
    return true;
}

// Опір -> °C: лінійна інтерполяція між точками таблиці
static bool resistance_to_temp(float r, float *temp_c)
{
    const int count = sizeof(ntc_table) / sizeof(ntc_table[0]);

    for (int i = 0; i < count - 1; i++) {
        if (r <= ntc_table[i] && r >= ntc_table[i + 1]) {
            float part = (ntc_table[i] - r) / (ntc_table[i] - ntc_table[i + 1]);
            *temp_c = (i + part) * TABLE_STEP;
            return true;
        }
    }
    return false;   // поза межами 0..65 °C
}

static bool read_temp(float *temp_c)
{
    float mv;
    if (!read_millivolts(&mv) || mv < 100.0f || mv > 3000.0f) {
        return false;   // замикання або обрив
    }

    // Опір NTC з дільника напруги
    float r = R_SERIES * mv / (VCC_MV - mv);

    return resistance_to_temp(r, temp_c);
}

// ============================================================
//  Виходи: нагрівач і світлодіод
// ============================================================
#define PWM_MODE        LEDC_LOW_SPEED_MODE     // єдиний режим на ESP32-S3
#define PWM_TIMER       LEDC_TIMER_0
#define PWM_CHANNEL     LEDC_CHANNEL_0
#define PWM_RESOLUTION  LEDC_TIMER_10_BIT
#define PWM_MAX_DUTY    ((1 << 10) - 1)
#define PWM_FREQ_HZ     1000

// Світлодіод "температуру досягнуто"
static void set_led(bool on)
{
    gpio_set_level(PIN_LED, on);
}

static void outputs_init(void)
{
    const ledc_timer_config_t timer_cfg = {
        .speed_mode = PWM_MODE,
        .timer_num = PWM_TIMER,
        .duty_resolution = PWM_RESOLUTION,
        .freq_hz = PWM_FREQ_HZ,
        .clk_cfg = LEDC_AUTO_CLK,
    };
    ESP_ERROR_CHECK(ledc_timer_config(&timer_cfg));

    const ledc_channel_config_t channel_cfg = {
        .gpio_num = PIN_HEATER,
        .speed_mode = PWM_MODE,
        .channel = PWM_CHANNEL,
        .timer_sel = PWM_TIMER,
        .duty = 0,
    };
    ESP_ERROR_CHECK(ledc_channel_config(&channel_cfg));

    ESP_ERROR_CHECK(gpio_reset_pin(PIN_LED));
    ESP_ERROR_CHECK(gpio_set_direction(PIN_LED, GPIO_MODE_OUTPUT));
    set_led(false);
}

// Потужність нагрівача: u від 0 до 1
static void set_output(float u)
{
    if (u < 0.0f) u = 0.0f;
    if (u > 1.0f) u = 1.0f;

    ESP_ERROR_CHECK(ledc_set_duty(PWM_MODE, PWM_CHANNEL, (uint32_t)(u * PWM_MAX_DUTY)));
    ESP_ERROR_CHECK(ledc_update_duty(PWM_MODE, PWM_CHANNEL));
}

// ============================================================
//  Кнопка BOOT
// ============================================================
#define DEBOUNCE_MS  50

#define KP_COUNT  (sizeof(kp_values) / sizeof(kp_values[0]))

static const float kp_values[] = KP_VALUES;
static volatile size_t kp_index = 0;

// Переривання кнопки (натиснута = 0)
static void button_isr(void *arg)
{
    static TickType_t last_edge = 0;
    TickType_t now = xTaskGetTickCountFromISR();

    // Натискання зараховуємо, лише якщо перед ним сигнал був стабільний
    if (gpio_get_level(PIN_BUTTON) == 0 && now - last_edge > pdMS_TO_TICKS(DEBOUNCE_MS)) {
        kp_index = (kp_index + 1) % KP_COUNT;
    }
    last_edge = now;
}

static void button_init(void)
{
    const gpio_config_t cfg = {
        .pin_bit_mask = 1ULL << PIN_BUTTON,
        .mode = GPIO_MODE_INPUT,
        .pull_up_en = GPIO_PULLUP_ENABLE,
        .intr_type = GPIO_INTR_ANYEDGE,
    };
    ESP_ERROR_CHECK(gpio_config(&cfg));
    ESP_ERROR_CHECK(gpio_install_isr_service(0));
    ESP_ERROR_CHECK(gpio_isr_handler_add(PIN_BUTTON, button_isr, NULL));
}

static float button_get_kp(void)
{
    return kp_values[kp_index];
}

// ============================================================
//  PID-регулятор
// ============================================================
typedef struct {
    float integral;         // накопичена I-складова
    float prev_temp;        // попередня температура для D-складової
    bool has_prev;
} pid_ctrl_t;

static float clamp01(float x)
{
    if (x < 0.0f) return 0.0f;
    if (x > 1.0f) return 1.0f;
    return x;
}

static void pid_reset(pid_ctrl_t *pid)
{
    *pid = (pid_ctrl_t){0};
}

static float pid_update(pid_ctrl_t *pid, float kp, float ki, float kd,
                 float setpoint, float temp, float dt)
{
    float error = setpoint - temp;

    // I: обмежуємо, щоб не було насичення інтегратора (anti-windup)
    pid->integral = clamp01(pid->integral + ki * error * dt);

    // D: за виміряною температурою, а не за похибкою
    float derivative = pid->has_prev ? (temp - pid->prev_temp) / dt : 0.0f;
    pid->prev_temp = temp;
    pid->has_prev = true;

    return clamp01(kp * error + pid->integral - kd * derivative);
}

// ============================================================
//  Головна програма
// ============================================================
static const char *TAG = "main";

void app_main(void)
{
    outputs_init();         // спочатку виходи, щоб нагрівач був вимкнений
    thermistor_init();
    button_init();

    const float setpoint = TEMP_ROOM_DEF + TEMP_OFFSET;

    pid_ctrl_t pid;
    pid_reset(&pid);

    TickType_t last_wake = xTaskGetTickCount();
    float time_s = 0.0f;

    while (true) {
        float temp;

        if (!read_temp(&temp) || temp > TEMP_MAX) {
            set_output(0.0f);   // захист: несправний датчик або перегрів
            set_led(false);
            pid_reset(&pid);
            ESP_LOGE(TAG, "Нагрівач вимкнено: помилка датчика або перегрів");
        } else {
            float kp = button_get_kp();
            float u = pid_update(&pid, kp, KI, KD, setpoint, temp, DT);

            set_output(u);
            set_led(fabsf(setpoint - temp) <= TEMP_BAND);

            printf("time passed = %.1f, desired temp = %.2f, current temp = %.2f, Kp = %.2f\n", time_s, setpoint, temp, kp);

            // Teleplot
            printf(">desired temp:%.2f\n>current temp:%.2f\n>kp:%.2f\n", setpoint, temp, kp);
        }

        time_s += DT;
        vTaskDelayUntil(&last_wake, pdMS_TO_TICKS((int)(DT * 1000)));
    }
}
