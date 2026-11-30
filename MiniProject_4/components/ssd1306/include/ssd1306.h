#pragma once
#include "esp_err.h"

#define SSD1306_ADDR  0x3C
#define SSD1306_COLS  21   /* символів у рядку (шрифт 6x8 пікселів) */
#define SSD1306_ROWS  8    /* рядків тексту (по одній сторінці дисплея) */

esp_err_t ssd1306_init(void);
void      ssd1306_clear(void);                                  /* очищає буфер кадру */
void      ssd1306_draw_text(int col, int row, const char *s);   /* пише текст у буфер */
esp_err_t ssd1306_flush(void);                                  /* буфер -> дисплей */
