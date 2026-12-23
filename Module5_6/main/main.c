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
#define LDR_CHANNEL  ADC_CHANNEL_4   // GPIO5, фоторезистор
#define DUTY_MAX     1023            // максимальне заповнення ШІМ (10 біт)
#define DT_MS        20              // період регулювання, мс
#define DT_S         (DT_MS / 1000.0f)   // той самий період у секундах



#define PID_KP  0.1f   // пропорційний: реакція на поточну помилку
#define PID_KI  0.5f   // інтегральний: прибирає статичну помилку (0 - вимкнено)
#define PID_KD  0.0f   // диференціальний: реакція на швидкість зміни (0 - вимкнено)

static adc_oneshot_unit_handle_t adc;   // дескриптор модуля АЦП

// Читання освітленості: середнє з 16 вимірів для зменшення шуму
static int read_light(void)
{
    int sum = 0;   // сума вимірів
    int raw = 0;   // один сирий вимір АЦП
    for (int i = 0; i < 16; i++) {
        ESP_ERROR_CHECK(adc_oneshot_read(adc, LDR_CHANNEL, &raw));
        sum += raw;
    }
    return sum / 16;
}

// Встановлення яскравості: duty від 0 до DUTY_MAX
static void set_led(int duty)
{
    ESP_ERROR_CHECK(ledc_set_duty(LEDC_LOW_SPEED_MODE, LEDC_CHANNEL_0, duty));
    ESP_ERROR_CHECK(ledc_update_duty(LEDC_LOW_SPEED_MODE, LEDC_CHANNEL_0));
}

// Налаштування ШІМ, АЦП та кнопки
static void hw_init(void)
{
    ledc_timer_config_t timer = {       // таймер ШІМ: 10 біт, 5 кГц
        .speed_mode = LEDC_LOW_SPEED_MODE,
        .timer_num = LEDC_TIMER_0,
        .duty_resolution = LEDC_TIMER_10_BIT,
        .freq_hz = 5000,
        .clk_cfg = LEDC_AUTO_CLK,
    };
    ESP_ERROR_CHECK(ledc_timer_config(&timer));

    ledc_channel_config_t channel = {   // канал ШІМ на виводі світлодіода
        .speed_mode = LEDC_LOW_SPEED_MODE,
        .channel = LEDC_CHANNEL_0,
        .timer_sel = LEDC_TIMER_0,
        .gpio_num = LED_GPIO,
        .duty = 0,
    };
    ESP_ERROR_CHECK(ledc_channel_config(&channel));

    adc_oneshot_unit_init_cfg_t unit = { .unit_id = ADC_UNIT_1 };  // модуль АЦП 1
    ESP_ERROR_CHECK(adc_oneshot_new_unit(&unit, &adc));
    adc_oneshot_chan_cfg_t chan = {     // канал АЦП фоторезистора
        .atten = ADC_ATTEN_DB_12,
        .bitwidth = ADC_BITWIDTH_DEFAULT,
    };
    ESP_ERROR_CHECK(adc_oneshot_config_channel(adc, LDR_CHANNEL, &chan));

    gpio_config_t button = {            // вхід кнопки з підтягуванням до живлення
        .pin_bit_mask = 1ULL << BUTTON_GPIO,
        .mode = GPIO_MODE_INPUT,
        .pull_up_en = GPIO_PULLUP_ENABLE,
    };
    ESP_ERROR_CHECK(gpio_config(&button));
}

void app_main(void)
{
    hw_init();

    // Калібрування: діапазон освітленості, досяжний у поточній кімнаті
    set_led(0);
    vTaskDelay(pdMS_TO_TICKS(1000));
    int lo = read_light();   // освітленість з вимкненим світлодіодом
    set_led(DUTY_MAX);
    vTaskDelay(pdMS_TO_TICKS(1000));
    int hi = read_light();   // освітленість при максимальній яскравості
    printf("calibration: min=%d max=%d\n", lo, hi);
    if (hi - lo < 100) {
        printf("WARNING: датчик майже не бачить світлодіод, перевірте схему\n");
    }

    // Задана освітленість (setpoint) у відліках АЦП: 30%, 50% і 70% діапазону.
    // Це ціль для фоторезистора, а не яскравість світлодіода.
    const int targets[] = {
        lo + (hi - lo) * 3 / 10,
        lo + (hi - lo) * 5 / 10,
        lo + (hi - lo) * 7 / 10,
    };
    int index = 0;                  // номер поточної цілі, змінюється кнопкою BOOT
    float integral = 0.0f;          // накопичена помилка
    int previous = read_light();    // попередній вимір (для D)
    bool was_pressed = false;       // стан кнопки на минулому кроці
    int tick = 0;                   // лічильник кроків для виводу графіка
    TickType_t wake = xTaskGetTickCount();   // час пробудження для рівного періоду

    while (true) {
        bool pressed = gpio_get_level(BUTTON_GPIO) == 0;   // натиснута кнопка дає 0
        if (pressed && !was_pressed) {   // реагуємо лише на момент натискання
            index = (index + 1) % 3;
        }
        was_pressed = pressed;

        int light = read_light();   // поточна освітленість
        // targets[index] - задана освітленість, light - виміряна (на графіку sp і light)
        float error = targets[index] - light;
        // D рахуємо за вимірюванням, щоб не було ривка під час зміни цілі
        float derivative = -(light - previous) / DT_S;
        previous = light;

        float next_integral = integral + error * DT_S;   // кандидат на новий інтеграл
        float out = PID_KP * error + PID_KI * next_integral + PID_KD * derivative;   // вихід регулятора

        // Anti-windup: не накопичуємо інтеграл, коли вихід уже на межі
        if (!((out > DUTY_MAX && error > 0) || (out < 0 && error < 0))) {
            integral = next_integral;
        }
        // Обмежуємо вихід діапазоном ШІМ
        if (out > DUTY_MAX) out = DUTY_MAX;
        if (out < 0) out = 0;
        set_led((int)out);

        if (++tick % 5 == 0) {   // кожен 5-й крок (100 мс), формат Teleplot
            printf(">sp:%d\n>light:%d\n>duty:%d\n", targets[index], light, (int)out);
        }
        vTaskDelayUntil(&wake, pdMS_TO_TICKS(DT_MS));
    }
}