#include "encoder.h"
#include "driver/gpio.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"

#define STEPS_PER_DETENT  4    /* квадратурних кроків на один "клік" (у більшості енкодерів 4) */
#define DEBOUNCE_MS       20

static QueueHandle_t s_queue;

/* Таблиця переходів: індекс = (старий стан << 2) | новий стан, стан = (A << 1) | B.
 * +1 / -1 - один крок в ту чи іншу сторону, 0 - немає руху або брязкіт контактів.
 * Якщо напрямок обертання навпаки - поміняйте місцями ENC_GPIO_A і ENC_GPIO_B. */
static const int8_t TABLE[16] = {
     0, -1, +1,  0,
    +1,  0,  0, -1,
    -1,  0,  0, +1,
     0, +1, -1,  0,
};

static void push(enc_event_t ev)
{
    xQueueSend(s_queue, &ev, 0);
}

/* Викликається таймером кожну 1 мс: читає піни й видає події. */
static void sample(void *arg)
{
    static uint8_t old_state = 3;
    static int steps = 0;
    static int pressed_ms = 0;

    /* обертання */
    uint8_t state = (gpio_get_level(ENC_GPIO_A) << 1) | gpio_get_level(ENC_GPIO_B);
    steps += TABLE[(old_state << 2) | state];
    old_state = state;

    if (steps >= STEPS_PER_DETENT) {
        push(ENC_CW);
        steps = 0;
    } else if (steps <= -STEPS_PER_DETENT) {
        push(ENC_CCW);
        steps = 0;
    }

    /* кнопка (активний рівень - низький) */
    if (gpio_get_level(ENC_GPIO_SW) == 0) {
        if (pressed_ms < DEBOUNCE_MS) {
            pressed_ms++;
            if (pressed_ms == DEBOUNCE_MS) push(ENC_PRESS);   /* одна подія на натискання */
        }
    } else {
        pressed_ms = 0;
    }
}

esp_err_t encoder_init(void)
{
    s_queue = xQueueCreate(16, sizeof(enc_event_t));
    if (!s_queue) return ESP_ERR_NO_MEM;

    gpio_config_t io = {
        .pin_bit_mask = (1ULL << ENC_GPIO_A) | (1ULL << ENC_GPIO_B) | (1ULL << ENC_GPIO_SW),
        .mode         = GPIO_MODE_INPUT,
        .pull_up_en   = GPIO_PULLUP_ENABLE,
    };
    esp_err_t err = gpio_config(&io);
    if (err != ESP_OK) return err;

    const esp_timer_create_args_t args = { .callback = sample, .name = "encoder" };
    esp_timer_handle_t timer;
    err = esp_timer_create(&args, &timer);
    if (err != ESP_OK) return err;

    return esp_timer_start_periodic(timer, 1000);   /* 1 мс */
}

enc_event_t encoder_get_event(void)
{
    enc_event_t ev;
    return (xQueueReceive(s_queue, &ev, 0) == pdTRUE) ? ev : ENC_NONE;
}
