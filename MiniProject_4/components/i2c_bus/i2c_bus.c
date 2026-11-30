#include "i2c_bus.h"
#include <stdbool.h>
#include "driver/i2c_master.h"

#define MAX_DEVICES 4
#define TIMEOUT_MS  100

static i2c_master_bus_handle_t s_bus;

static struct {
    uint8_t                 addr;
    i2c_master_dev_handle_t handle;
} s_devs[MAX_DEVICES];
static int s_dev_count;

esp_err_t i2c_bus_init(void)
{
    i2c_master_bus_config_t cfg = {
        .i2c_port          = I2C_NUM_0,
        .sda_io_num        = I2C_BUS_SDA_GPIO,
        .scl_io_num        = I2C_BUS_SCL_GPIO,
        .clk_source        = I2C_CLK_SRC_DEFAULT,
        .glitch_ignore_cnt = 7,
        .flags.enable_internal_pullup = true,
    };
    return i2c_new_master_bus(&cfg, &s_bus);
}

esp_err_t i2c_bus_add_device(uint8_t addr)
{
    if (s_dev_count == MAX_DEVICES) return ESP_ERR_NO_MEM;

    i2c_device_config_t cfg = {
        .dev_addr_length = I2C_ADDR_BIT_LEN_7,
        .device_address  = addr,
        .scl_speed_hz    = I2C_BUS_FREQ_HZ,
    };
    i2c_master_dev_handle_t handle;
    esp_err_t err = i2c_master_bus_add_device(s_bus, &cfg, &handle);
    if (err != ESP_OK) return err;

    s_devs[s_dev_count].addr   = addr;
    s_devs[s_dev_count].handle = handle;
    s_dev_count++;
    return ESP_OK;
}

static i2c_master_dev_handle_t find_device(uint8_t addr)
{
    for (int i = 0; i < s_dev_count; i++) {
        if (s_devs[i].addr == addr) return s_devs[i].handle;
    }
    return NULL;
}

esp_err_t i2c_bus_write(uint8_t addr, const uint8_t *data, size_t len)
{
    i2c_master_dev_handle_t dev = find_device(addr);
    if (!dev) return ESP_ERR_NOT_FOUND;
    return i2c_master_transmit(dev, data, len, TIMEOUT_MS);
}

esp_err_t i2c_bus_write_read(uint8_t addr, const uint8_t *wr, size_t wr_len,
                             uint8_t *rd, size_t rd_len)
{
    i2c_master_dev_handle_t dev = find_device(addr);
    if (!dev) return ESP_ERR_NOT_FOUND;
    return i2c_master_transmit_receive(dev, wr, wr_len, rd, rd_len, TIMEOUT_MS);
}
