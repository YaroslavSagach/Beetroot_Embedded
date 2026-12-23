// ESP32-S3 (S3-N16R8) + фоторезистор на GPIO5 (ADC1_CH4), ESP-IDF v5.x
// Фільтри: SMA, EMA, WMA. Вивід: raw | sma | ema | wma
//
// Схема: 3.3V -> фоторезистор -> GPIO5 -> резистор 10к -> GND

#include <stdio.h>
#include <math.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_adc/adc_oneshot.h"
#include "esp_err.h"

// ---------------- Налаштування ----------------
#define LDR_GPIO        5
#define SAMPLE_MS       50      // період вимірювання
#define MAX_WINDOW      64      // розмір буфера (максимум для WINDOW_SIZE)
#define HEADER_EVERY    25      // повторювати шапку таблиці кожні N рядків

#define USE_TELEPLOT    1       // 1 - формат для Teleplot, 0 - текстова таблиця

#define WINDOW_SIZE     10      // N для SMA та WMA (1..MAX_WINDOW)
#define ALPHA           0.20f   // EMA: y = a*x + (1-a)*y_prev, 0 < a <= 1
#define BETA            1.0f    // WMA: вага = i^beta, i=1 (найстаріше) .. N (найновіше)
                                //  beta=0 -> всі ваги рівні (як SMA)
                                //  beta=1 -> лінійні ваги (класичний WMA)
                                //  beta>1 -> ще більший акцент на нових значеннях
// ----------------------------------------------

static float buf[MAX_WINDOW];
static int head = 0;    // куди писати наступне значення
static int count = 0;   // скільки значень накопичено

static float ema_value = 0;
static bool ema_init = false;

static void push_sample(float x)
{
    buf[head] = x;
    head = (head + 1) % MAX_WINDOW;
    if (count < MAX_WINDOW) count++;
}

// i = 0 -> найновіше значення, 1 -> попереднє, ...
static float recent(int i)
{
    int idx = (head - 1 - i + 2 * MAX_WINDOW) % MAX_WINDOW;
    return buf[idx];
}

static inline int cur_window(void)
{
    int n = WINDOW_SIZE < MAX_WINDOW ? WINDOW_SIZE : MAX_WINDOW;
    return count < n ? count : n;
}

static float calc_sma(void)
{
    int n = cur_window();
    float sum = 0;
    for (int i = 0; i < n; i++) sum += recent(i);
    return sum / n;
}

static float calc_ema(float x)
{
    if (!ema_init) {
        ema_value = x;
        ema_init = true;
    } else {
        ema_value = ALPHA * x + (1.0f - ALPHA) * ema_value;
    }
    return ema_value;
}

static float calc_wma(void)
{
    int n = cur_window();
    float num = 0, den = 0;
    for (int i = 0; i < n; i++) {
        float w = powf((float)(n - i), BETA);   // найновіше має найбільшу вагу
        num += w * recent(i);
        den += w;
    }
    return num / den;
}

static void print_header(void)
{
    printf("\n   raw |      sma |      ema |      wma\n");
    printf("-------+----------+----------+---------\n");
}

void app_main(void)
{
    adc_oneshot_unit_handle_t adc;
    adc_oneshot_unit_init_cfg_t unit_cfg = {
        .unit_id = ADC_UNIT_1,
    };
    ESP_ERROR_CHECK(adc_oneshot_new_unit(&unit_cfg, &adc));

    // GPIO5 -> ADC1 канал (на S3 це CH4), визначаємо автоматично
    adc_unit_t unit;
    adc_channel_t channel;
    ESP_ERROR_CHECK(adc_oneshot_io_to_channel(LDR_GPIO, &unit, &channel));

    adc_oneshot_chan_cfg_t chan_cfg = {
        .atten = ADC_ATTEN_DB_12,        // діапазон ~0..3.1 В
        .bitwidth = ADC_BITWIDTH_12,     // 0..4095
    };
    ESP_ERROR_CHECK(adc_oneshot_config_channel(adc, channel, &chan_cfg));

#if !USE_TELEPLOT
    printf("# alpha=%.3f beta=%.2f window=%d period=%dms\n",
           ALPHA, BETA, WINDOW_SIZE, SAMPLE_MS);
    print_header();
#endif

    int lines = 0;
    TickType_t last_wake = xTaskGetTickCount();

    while (1) {
        int raw = 0;
        ESP_ERROR_CHECK(adc_oneshot_read(adc, channel, &raw));
        push_sample((float)raw);

        float sma = calc_sma();
        float ema = calc_ema((float)raw);
        float wma = calc_wma();

#if USE_TELEPLOT
        // Формат Teleplot: >назва:час_мс:значення|g  (кожна назва = окремий графік)
        uint32_t t = pdTICKS_TO_MS(xTaskGetTickCount());
        printf(">raw:%lu:%d|g\n", (unsigned long)t, raw);
        printf(">sma:%lu:%.2f|g\n", (unsigned long)t, sma);
        printf(">ema:%lu:%.2f|g\n", (unsigned long)t, ema);
        printf(">wma:%lu:%.2f|g\n", (unsigned long)t, wma);
#else
        printf("%6d | %8.2f | %8.2f | %8.2f\n", raw, sma, ema, wma);

        if (++lines >= HEADER_EVERY) {
            lines = 0;
            print_header();
        }
#endif
        vTaskDelayUntil(&last_wake, pdMS_TO_TICKS(SAMPLE_MS));
    }
}