#include "uart_cmd.h"
#include <stdio.h>
#include <string.h>
#include <ctype.h>
#include "driver/uart.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "ds1307.h"
#include "bme280_sensor.h"
#include "history.h"

#define PORT UART_NUM_0

static void cmd_help(void)
{
    printf("HELP                         - this list\n"
           "GET                          - current readings\n"
           "SET YYYY-MM-DD hh:mm:ss      - set the clock\n"
           "DUMP                         - history as CSV\n"
           "CLEAR                        - clear history\n");
}

static void cmd_get(void)
{
    ds1307_time_t t;
    bme280_data_t s;

    if (ds1307_get_time(&t) == ESP_OK) {
        printf("time: %04d-%02d-%02d %02d:%02d:%02d\n", t.year, t.month, t.day, t.hour, t.min, t.sec);
    } else {
        printf("time: error\n");
    }

    if (bme280_sensor_read(&s) == ESP_OK) {
        printf("T=%.2f C  H=%.2f %%  P=%.1f hPa\n", s.temp_x100 / 100.0, s.hum_x100 / 100.0, s.press_pa / 100.0);
    } else {
        printf("sensor: error\n");
    }
}

static void cmd_set(const char *args)
{
    ds1307_time_t t;
    int n = sscanf(args, "%d-%d-%d %d:%d:%d", &t.year, &t.month, &t.day, &t.hour, &t.min, &t.sec);

    if (n == 6 && ds1307_set_time(&t) == ESP_OK) {
        printf("OK\n");
    } else {
        printf("ERR: use SET YYYY-MM-DD hh:mm:ss\n");
    }
}

static void cmd_dump(void)
{
    esp_log_level_set("main", ESP_LOG_NONE);   /* щоб рядки логу не потрапили в CSV */

    printf("idx,timestamp,datetime,temp_C,hum_pct,press_hPa\n");
    size_t count = history_count();
    for (size_t i = 0; i < count; i++) {
        record_t r;
        if (!history_get(i, &r)) break;

        char datetime[24] = "";
        if (r.timestamp != 0) {
            ds1307_time_t t;
            ds1307_from_unix(r.timestamp, &t);
            snprintf(datetime, sizeof datetime, "%04d-%02d-%02d %02d:%02d:%02d",
                     t.year, t.month, t.day, t.hour, t.min, t.sec);
        }
        printf("%u,%lu,%s,%.2f,%.2f,%.1f\n", (unsigned)i, (unsigned long)r.timestamp, datetime,
               r.temp_x100 / 100.0, r.hum_x100 / 100.0, r.press_x10 / 10.0);
    }

    esp_log_level_set("main", ESP_LOG_INFO);
}

static void handle_line(const char *line)
{
    if      (strcmp(line, "HELP") == 0)       cmd_help();
    else if (strcmp(line, "GET") == 0)        cmd_get();
    else if (strncmp(line, "SET ", 4) == 0)   cmd_set(line + 4);
    else if (strcmp(line, "DUMP") == 0)       cmd_dump();
    else if (strcmp(line, "CLEAR") == 0)    { history_clear(); printf("OK\n"); }
    else                                      printf("ERR: unknown command, type HELP\n");
}

static void uart_task(void *arg)
{
    char line[64];
    int len = 0;
    uint8_t c;

    while (1) {
        if (uart_read_bytes(PORT, &c, 1, portMAX_DELAY) != 1) continue;

        if (c == '\r' || c == '\n') {           /* Enter = CR, LF або CR/LF */
            line[len] = '\0';
            len = 0;
            if (line[0] != '\0') handle_line(line);
        } else if (len < (int)sizeof line - 1) {
            line[len++] = (char)toupper(c);     /* команди нечутливі до регістру */
        }
    }
}

esp_err_t uart_cmd_init(void)
{
    esp_err_t err = uart_driver_install(PORT, 256, 0, 0, NULL, 0);
    if (err != ESP_OK) return err;

    err = uart_set_baudrate(PORT, UART_CMD_BAUD);
    if (err != ESP_OK) return err;

    xTaskCreate(uart_task, "uart_cmd", 4096, NULL, 5, NULL);
    return ESP_OK;
}
