#pragma once
#include <stdint.h>
#include "esp_err.h"

/* Публічний API компонента. Драйвер Bosch (bosch/) ховається всередині
 * і не видимий іншим компонентам. */

#define BME280_SENSOR_ADDR 0x76

typedef struct {
    int16_t  temp_x100;   /* 2315   = 23.15 C   */
    uint16_t hum_x100;    /* 4560   = 45.60 %   */
    uint32_t press_pa;    /* 101320 = 1013.20 hPa (у Па) */
} bme280_data_t;

esp_err_t bme280_sensor_init(void);
esp_err_t bme280_sensor_read(bme280_data_t *out);
