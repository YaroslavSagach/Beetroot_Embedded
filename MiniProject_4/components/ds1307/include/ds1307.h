#pragma once
#include <stdint.h>
#include <stdbool.h>
#include "esp_err.h"

#define DS1307_ADDR 0x68

typedef struct {
    int year;    /* 2000..2099 */
    int month;   /* 1..12 */
    int day;     /* 1..31 */
    int hour;    /* 0..23 */
    int min;     /* 0..59 */
    int sec;     /* 0..59 */
} ds1307_time_t;

esp_err_t ds1307_init(void);

/* ESP_OK                  - час прочитано
 * ESP_ERR_INVALID_STATE   - годинник зупинено або час некоректний (RTC STOPPED)
 * інше                    - помилка шини I2C (RTC ERROR) */
esp_err_t ds1307_get_time(ds1307_time_t *t);

/* Записує час і запускає годинник. */
esp_err_t ds1307_set_time(const ds1307_time_t *t);

bool ds1307_time_valid(const ds1307_time_t *t);
int  ds1307_days_in_month(int year, int month);

uint32_t ds1307_to_unix(const ds1307_time_t *t);          /* час вважається UTC */
void     ds1307_from_unix(uint32_t ts, ds1307_time_t *t);
