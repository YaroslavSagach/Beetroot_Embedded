#include <stdbool.h>
#include "bme280_sensor.h"
#include "bme280.h"          /* Bosch: bosch/bme280.h */
#include "i2c_bus.h"
#include "esp_log.h"
#include "esp_rom_sys.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"

static const char *TAG = "bme280";

static struct bme280_dev s_dev;
static uint8_t           s_addr = BME280_SENSOR_ADDR;
static SemaphoreHandle_t s_lock;     /* датчик читають головний цикл і UART-задача */
static bool              s_ready;

/* ---------- прив'язка бібліотеки Bosch до i2c_bus ---------- */

static BME280_INTF_RET_TYPE port_read(uint8_t reg, uint8_t *data, uint32_t len, void *intf)
{
    uint8_t addr = *(uint8_t *)intf;
    return (i2c_bus_write_read(addr, &reg, 1, data, len) == ESP_OK) ? BME280_INTF_RET_SUCCESS : -1;
}

static BME280_INTF_RET_TYPE port_write(uint8_t reg, const uint8_t *data, uint32_t len, void *intf)
{
    uint8_t addr = *(uint8_t *)intf;
    uint8_t buf[16];
    if (len > sizeof buf - 1) return -1;

    buf[0] = reg;
    for (uint32_t i = 0; i < len; i++) buf[i + 1] = data[i];
    return (i2c_bus_write(addr, buf, len + 1) == ESP_OK) ? BME280_INTF_RET_SUCCESS : -1;
}

static void port_delay_us(uint32_t us, void *intf)
{
    (void)intf;
    esp_rom_delay_us(us);
}

/* ---------- наш API ---------- */

esp_err_t bme280_sensor_init(void)
{
    s_lock = xSemaphoreCreateMutex();

    esp_err_t err = i2c_bus_add_device(BME280_SENSOR_ADDR);
    if (err != ESP_OK) return err;

    s_dev.intf     = BME280_I2C_INTF;
    s_dev.read     = port_read;
    s_dev.write    = port_write;
    s_dev.delay_us = port_delay_us;
    s_dev.intf_ptr = &s_addr;

    if (bme280_init(&s_dev) != BME280_OK) {
        ESP_LOGE(TAG, "датчик не відповідає");
        return ESP_FAIL;
    }

    struct bme280_settings st = {
        .osr_h        = BME280_OVERSAMPLING_1X,
        .osr_p        = BME280_OVERSAMPLING_1X,
        .osr_t        = BME280_OVERSAMPLING_1X,
        .filter       = BME280_FILTER_COEFF_OFF,
        .standby_time = BME280_STANDBY_TIME_1000_MS,
    };
    if (bme280_set_sensor_settings(BME280_SEL_ALL_SETTINGS, &st, &s_dev) != BME280_OK) return ESP_FAIL;
    if (bme280_set_sensor_mode(BME280_POWERMODE_NORMAL, &s_dev) != BME280_OK)          return ESP_FAIL;

    s_ready = true;
    return ESP_OK;
}

esp_err_t bme280_sensor_read(bme280_data_t *out)
{
    if (!s_ready) return ESP_ERR_INVALID_STATE;

    struct bme280_data d;
    xSemaphoreTake(s_lock, portMAX_DELAY);
    int8_t rslt = bme280_get_sensor_data(BME280_ALL, &d, &s_dev);
    xSemaphoreGive(s_lock);
    if (rslt != BME280_OK) return ESP_FAIL;

    out->temp_x100 = (int16_t)d.temperature;                              /* вже в сотих °C */
    out->hum_x100  = (uint16_t)(((uint32_t)d.humidity * 100u) / 1024u);   /* Q22.10 -> сотих % */
    out->press_pa  = d.pressure / 100u;                                   /* сотих Па -> Па */
    return ESP_OK;
}
