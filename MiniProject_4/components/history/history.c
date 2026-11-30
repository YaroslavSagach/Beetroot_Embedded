#include "history.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"

/* Кільцевий буфер. Доступ з двох задач (головний цикл і UART), тому з мьютексом. */
static record_t          s_buf[HISTORY_CAPACITY];
static size_t            s_head;     /* куди писати наступний запис */
static size_t            s_count;
static SemaphoreHandle_t s_lock;

esp_err_t history_init(void)
{
    s_lock = xSemaphoreCreateMutex();
    return s_lock ? ESP_OK : ESP_ERR_NO_MEM;
}

void history_add(const record_t *r)
{
    xSemaphoreTake(s_lock, portMAX_DELAY);
    s_buf[s_head] = *r;
    s_head = (s_head + 1) % HISTORY_CAPACITY;
    if (s_count < HISTORY_CAPACITY) s_count++;
    xSemaphoreGive(s_lock);
}

size_t history_count(void)
{
    return s_count;
}

bool history_get(size_t idx, record_t *out)
{
    xSemaphoreTake(s_lock, portMAX_DELAY);
    bool ok = idx < s_count;
    if (ok) {
        size_t pos = (s_head + HISTORY_CAPACITY - s_count + idx) % HISTORY_CAPACITY;
        *out = s_buf[pos];
    }
    xSemaphoreGive(s_lock);
    return ok;
}

void history_clear(void)
{
    xSemaphoreTake(s_lock, portMAX_DELAY);
    s_head = 0;
    s_count = 0;
    xSemaphoreGive(s_lock);
}
