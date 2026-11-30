#pragma once
#include "esp_err.h"

#define ENC_GPIO_A   4   /* CLK */
#define ENC_GPIO_B   5   /* DT  */
#define ENC_GPIO_SW  6   /* кнопка */

typedef enum {
    ENC_NONE = 0,
    ENC_CW,
    ENC_CCW,
    ENC_PRESS,
} enc_event_t;

esp_err_t   encoder_init(void);

/* Повертає наступну подію з черги або ENC_NONE, якщо подій немає. Не блокує. */
enc_event_t encoder_get_event(void);
