#pragma once
#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>
#include "esp_err.h"

#define HISTORY_CAPACITY 1000   /* 1000 * 10 байт = 10 КБ */

typedef struct __attribute__((packed)) {
    uint32_t timestamp;   /* Unix-час, 0 = час невідомий */
    int16_t  temp_x100;   /* 2315  = 23.15 C  */
    uint16_t hum_x100;    /* 4560  = 45.60 %  */
    uint16_t press_x10;   /* 10132 = 1013.2 hPa */
} record_t;

_Static_assert(sizeof(record_t) == 10, "record_t має займати 10 байт");

esp_err_t history_init(void);
void      history_add(const record_t *r);   /* коли буфер повний - перезаписує найстаріший */
size_t    history_count(void);
bool      history_get(size_t idx_from_oldest, record_t *out);   /* 0 = найстаріший */
void      history_clear(void);
