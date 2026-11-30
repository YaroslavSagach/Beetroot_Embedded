#pragma once
#include <stdint.h>
#include <stddef.h>
#include "esp_err.h"

#define I2C_BUS_SDA_GPIO  8
#define I2C_BUS_SCL_GPIO  9
#define I2C_BUS_FREQ_HZ   400000

esp_err_t i2c_bus_init(void);

/* Кожен драйвер викликає це один раз у своєму init, щоб зареєструвати свою адресу. */
esp_err_t i2c_bus_add_device(uint8_t addr);

esp_err_t i2c_bus_write(uint8_t addr, const uint8_t *data, size_t len);

/* Записує адресу регістра, потім читає len байт (repeated start). */
esp_err_t i2c_bus_write_read(uint8_t addr, const uint8_t *wr, size_t wr_len,
                             uint8_t *rd, size_t rd_len);
