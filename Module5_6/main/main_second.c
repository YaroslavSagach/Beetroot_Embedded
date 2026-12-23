#include <stdbool.h>
#include <stdio.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "driver/gpio.h"
#include "driver/ledc.h"
#include "esp_adc/adc_oneshot.h"
#include "esp_err.h"

#define LED_GPIO     6               // вивід світлодіода (ШІМ)
#define BUTTON_GPIO  GPIO_NUM_0      // кнопка BOOT
#define LDR_CHANNEL  ADC_CHANNEL_4   // GPIO5 на ESP32-S3, фоторезистор
#define DUTY_MAX     1023            // максимальне заповнення ШІМ (10 біт)
#define DT_MS        20              // період регулювання, мс (50 разів на секунду)
#define DT_S         (DT_MS / 1000.0f)   // той самий період у секундах

// Метод Зіглера-Нікольса: коефіцієнти не задаються наперед
#define KP_START     0.1f    // початкове значення Kp
#define KP_STEP      1.25f   // у скільки разів росте Kp за одне натискання
#define LONG_MS      1000    // довге натискання BOOT, мс
#define WINDOW       100     // вікно аналізу: 100 * 20 мс = 2 с
#define MIN_AMP      100     // менший розмах вважаємо шумом

static adc_oneshot_unit_handle_t adc;   // дескриптор модуля АЦП

static int read_light(void)
{
    int sum = 0;    // сума вимірів для усереднення
    int raw = 0;    // один сирий вимір АЦП
    for (int i = 0; i < 16; i++) {   // i - номер виміру
        ESP_ERROR_CHECK(adc_oneshot_read(adc, LDR_CHANNEL, &raw));
        sum += raw;
    }
    return sum / 16;
}

static void set_led(int duty)   // duty - заповнення ШІМ (0...1023)
{
    ESP_ERROR_CHECK(ledc_set_duty(LEDC_LOW_SPEED_MODE, LEDC_CHANNEL_0, duty));
    ESP_ERROR_CHECK(ledc_update_duty(LEDC_LOW_SPEED_MODE, LEDC_CHANNEL_0));
}

static void hw_init(void)
{
    ledc_timer_config_t timer = {       // налаштування таймера ШІМ
        .speed_mode = LEDC_LOW_SPEED_MODE,
        .timer_num = LEDC_TIMER_0,
        .duty_resolution = LEDC_TIMER_10_BIT,
        .freq_hz = 5000,
        .clk_cfg = LEDC_AUTO_CLK,
    };
    ESP_ERROR_CHECK(ledc_timer_config(&timer));

    ledc_channel_config_t channel = {   // налаштування каналу ШІМ
        .speed_mode = LEDC_LOW_SPEED_MODE,
        .channel = LEDC_CHANNEL_0,
        .timer_sel = LEDC_TIMER_0,
        .gpio_num = LED_GPIO,
        .duty = 0,
    };
    ESP_ERROR_CHECK(ledc_channel_config(&channel));

    adc_oneshot_unit_init_cfg_t unit = { .unit_id = ADC_UNIT_1 };  // вибір модуля АЦП
    ESP_ERROR_CHECK(adc_oneshot_new_unit(&unit, &adc));
    adc_oneshot_chan_cfg_t chan = {     // налаштування каналу АЦП
        .atten = ADC_ATTEN_DB_12,
        .bitwidth = ADC_BITWIDTH_DEFAULT,
    };
    ESP_ERROR_CHECK(adc_oneshot_config_channel(adc, LDR_CHANNEL, &chan));

    gpio_config_t button = {            // налаштування входу кнопки
        .pin_bit_mask = 1ULL << BUTTON_GPIO,
        .mode = GPIO_MODE_INPUT,
        .pull_up_en = GPIO_PULLUP_ENABLE,
    };
    ESP_ERROR_CHECK(gpio_config(&button));
}

// Шукаємо коливання в останніх 2 секундах: розмах і середній період Tu
// buf - масив вимірів освітленості
// start - індекс найстарішого виміру
// amp - сюди записується розмах коливань
// tu - сюди записується період коливань, с (0 - коливань немає)
static void analyze(const int *buf, int start, int *amp, float *tu)
{
    int min = 4095;   // найменше значення у вікні
    int max = 0;      // найбільше значення у вікні
    int sum = 0;      // сума значень для середнього
    for (int i = 0; i < WINDOW; i++) {
        if (buf[i] < min) min = buf[i];
        if (buf[i] > max) max = buf[i];
        sum += buf[i];
    }
    int mean = sum / WINDOW;   // середнє значення
    *amp = max - min;
    *tu = 0.0f;

    // Рахуємо перетини середнього знизу вгору (з гістерезисом проти шуму)
    int first = -1;       // позиція першого перетину
    int last = -1;        // позиція останнього перетину
    int count = 0;        // кількість перетинів
    bool below = false;   // чи був сигнал нижче нижнього порога
    for (int i = 0; i < WINDOW; i++) {
        int v = buf[(start + i) % WINDOW];   // черговий вимір: від найстарішого до нового
        if (v < mean - *amp / 4) {
            below = true;
        } else if (below && v > mean + *amp / 4) {
            below = false;
            if (first < 0) first = i;
            last = i;
            count++;
        }
    }
    if (*amp >= MIN_AMP && count >= 3) {
        *tu = (last - first) * DT_S / (count - 1);
    }
}

void app_main(void)
{
    hw_init();

    // Калібрування
    set_led(0);
    vTaskDelay(pdMS_TO_TICKS(1000));
    int lo = read_light();   // освітленість з вимкненим світлодіодом
    set_led(DUTY_MAX);
    vTaskDelay(pdMS_TO_TICKS(1000));
    int hi = read_light();   // освітленість при максимальній яскравості
    printf("calibration: min=%d max=%d\n", lo, hi);

    const int targets[] = {             // уставки: 30%, 50%, 70% діапазону
        lo + (hi - lo) * 3 / 10,
        lo + (hi - lo) * 5 / 10,
        lo + (hi - lo) * 7 / 10,
    };
    int index = 1;              // номер поточної уставки (дослід на 50%)
    bool tuning = true;         // true - дослід (тільки P), false - робота (PI)
    float kp = KP_START;        // пропорційний коефіцієнт
    float ki = 0.5f;            // інтегральний коефіцієнт
    float integral = 0.0f;      // накопичена помилка (інтеграл)

    int buf[WINDOW];            // кільцевий буфер останніх вимірів
    int pos = 0;                // куди записати наступний вимір
    int filled = 0;             // скільки вимірів уже накопичено
    int amp = 0;                // розмах коливань
    float tu = 0.0f;            // період коливань, с
    int held_ms = 0;            // скільки часу утримується кнопка, мс
    TickType_t wake = xTaskGetTickCount();   // час пробудження для рівного періоду

    printf("Коротке BOOT: збільшити Kp. Довге (1 с): розрахувати PI\n");

    while (true) {
        int light = read_light();   // поточна освітленість

        buf[pos] = light;
        pos = (pos + 1) % WINDOW;
        if (filled < WINDOW) filled++;
        if (filled == WINDOW) analyze(buf, pos, &amp, &tu);

        // Кнопку обробляємо після відпускання, щоб розрізнити довжину
        if (gpio_get_level(BUTTON_GPIO) == 0) {
            held_ms += DT_MS;
        } else if (held_ms > 0) {
            if (held_ms >= LONG_MS) {
                if (tuning && tu > 0.0f) {
                    float ku = kp;   // критичний коефіцієнт підсилення
                    kp = 0.45f * ku;
                    ki = 0.54f * ku / tu;
                    integral = 0.0f;
                    tuning = false;
                    printf("Ku=%.3f Tu=%.3f s -> Kp=%.3f Ki=%.3f\n", ku, tu, kp, ki);
                } else if (tuning) {
                    printf("Коливань ще немає, збільшуйте Kp\n");
                }
            } else if (tuning) {
                kp *= KP_STEP;
                filled = 0;     // чекаємо нові дані для нового Kp
                amp = 0;
                tu = 0.0f;
                printf("Kp=%.3f\n", kp);
            } else {
                index = (index + 1) % 3;
            }
            held_ms = 0;
        }

        float error = targets[index] - light;              // помилка: уставка мінус вимір
        float next_integral = integral + error * DT_S;     // кандидат на новий інтеграл
        float out = kp * error + ki * next_integral;       // вихід регулятора (ШІМ)
        // Захист від накопичення інтеграла, коли вихід уже на межі
        if (!((out > DUTY_MAX && error > 0) || (out < 0 && error < 0))) {
            integral = next_integral;
        }
        if (out > DUTY_MAX) out = DUTY_MAX;
        if (out < 0) out = 0;
        set_led((int)out);

        // Виводимо кожен крок, щоб бачити швидкі коливання
        printf(">sp:%d\n>light:%d\n>duty:%d\n>kp:%.3f\n>amp:%d\n>tu:%.3f\n",
               targets[index], light, (int)out, kp, amp, tu);
        vTaskDelayUntil(&wake, pdMS_TO_TICKS(DT_MS));
    }
}