#pragma once
#include "esp_err.h"

#define UART_CMD_BAUD 115200

/* Запускає задачу, яка читає рядки з UART0 і виконує команди:
 * HELP, GET, SET YYYY-MM-DD hh:mm:ss, DUMP, CLEAR */
esp_err_t uart_cmd_init(void);
