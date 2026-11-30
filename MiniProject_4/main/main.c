#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_log.h"
#include "esp_timer.h"

#include "i2c_bus.h"
#include "ssd1306.h"
#include "ds1307.h"
#include "bme280_sensor.h"
#include "encoder.h"
#include "history.h"
#include "uart_cmd.h"

static const char *TAG = "main";

#define LOOP_MS          50
#define IDLE_TIMEOUT_MS  30000

/* ---------- меню та режими інтерфейсу ---------- */

typedef enum { UI_BROWSE, UI_HIST, UI_INTERVAL, UI_TIME, UI_CLEAR } ui_mode_t;

enum { MENU_MAIN, MENU_HISTORY, MENU_INTERVAL, MENU_SET_TIME, MENU_CLEAR_LOG, MENU_COUNT };
static const char *MENU_NAMES[MENU_COUNT] = { "MAIN", "HISTORY", "INTERVAL", "SET TIME", "CLEAR LOG" };

static const uint32_t INTERVALS_S[] = { 1, 5, 10, 30, 60, 300, 600, 1800, 3600 };
#define N_INTERVALS ((int)(sizeof INTERVALS_S / sizeof INTERVALS_S[0]))

/* Поля редагування часу: рік, місяць, день, години, хвилини, секунди */
static const int FIELD_MIN[6] = { 2000,  1,  1,  0,  0,  0 };
static const int FIELD_MAX[6] = { 2099, 12, 31, 23, 59, 59 };   /* максимум дня уточнюється за місяцем */
static const int FIELD_COL[6] = {    0,  5,  8, 11, 14, 17 };   /* позиція поля в рядку "YYYY-MM-DD hh:mm:ss" */
static const int FIELD_LEN[6] = {    4,  2,  2,  2,  2,  2 };

/* ---------- стан застосунку ---------- */

/* поточні покази */
static ds1307_time_t now_time;
static esp_err_t     rtc_status;     /* ESP_OK / ESP_ERR_INVALID_STATE (зупинено) / помилка шини */
static bme280_data_t sensor;
static bool          sensor_ok;

/* інтерфейс */
static ui_mode_t     mode = UI_BROWSE;
static int           menu = MENU_MAIN;
static int           hist_pos;                /* 0 = найновіший запис */
static int           interval_idx = 2;        /* поточний інтервал запису: 10 с */
static int           interval_edit;           /* вибраний інтервал, поки не натиснули */
static ds1307_time_t edit_time;
static int           edit_field;
static bool          clear_yes;

static int64_t       last_log_us;
static int64_t       last_input_us;

/* ---------- допоміжне ---------- */

static int clamp(int v, int lo, int hi)
{
    return v < lo ? lo : (v > hi ? hi : v);
}

static void fmt_interval(char *buf, size_t n, uint32_t s)
{
    if (s % 3600 == 0)    snprintf(buf, n, "%luh", (unsigned long)(s / 3600));
    else if (s % 60 == 0) snprintf(buf, n, "%lum", (unsigned long)(s / 60));
    else                  snprintf(buf, n, "%lus", (unsigned long)s);
}

/* Друкує форматований рядок на дисплеї з початку рядка row. */
static void show(int row, const char *fmt, ...)
{
    char text[32];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(text, sizeof text, fmt, ap);
    va_end(ap);
    ssd1306_draw_text(0, row, text);
}

static void show_centered(int row, const char *fmt, ...)
{
    char text[32];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(text, sizeof text, fmt, ap);
    va_end(ap);

    int col = (SSD1306_COLS - (int)strlen(text)) / 2;
    ssd1306_draw_text(col < 0 ? 0 : col, row, text);
}

/* ---------- читання та запис історії ---------- */

static void read_sensors(void)
{
    rtc_status = ds1307_get_time(&now_time);
    sensor_ok  = (bme280_sensor_read(&sensor) == ESP_OK);
}

static void log_record_if_due(void)
{
    int64_t now = esp_timer_get_time();
    if (now - last_log_us < (int64_t)INTERVALS_S[interval_idx] * 1000000) return;
    last_log_us = now;

    if (!sensor_ok) return;

    record_t r = {
        .timestamp = (rtc_status == ESP_OK) ? ds1307_to_unix(&now_time) : 0,
        .temp_x100 = sensor.temp_x100,
        .hum_x100  = sensor.hum_x100,
        .press_x10 = (uint16_t)(sensor.press_pa / 10),
    };
    history_add(&r);
    ESP_LOGI(TAG, "record #%u: ts=%lu T=%d H=%u P=%u", (unsigned)history_count(),
             (unsigned long)r.timestamp, r.temp_x100, r.hum_x100, r.press_x10);
}

/* ---------- обробка енкодера ---------- */

static void edit_time_field(int dir)
{
    int *fields[6] = { &edit_time.year, &edit_time.month, &edit_time.day,
                       &edit_time.hour, &edit_time.min,   &edit_time.sec };
    int lo = FIELD_MIN[edit_field];
    int hi = FIELD_MAX[edit_field];
    if (edit_field == 2) hi = ds1307_days_in_month(edit_time.year, edit_time.month);

    int *value = fields[edit_field];
    *value += dir;
    if (*value > hi) *value = lo;       /* по колу */
    if (*value < lo) *value = hi;

    /* після зміни місяця чи року день міг вийти за межі (31 лютого) */
    int days = ds1307_days_in_month(edit_time.year, edit_time.month);
    if (edit_time.day > days) edit_time.day = days;
}

static void open_menu_item(void)
{
    switch (menu) {
    case MENU_HISTORY:
        hist_pos = 0;
        mode = UI_HIST;
        break;
    case MENU_INTERVAL:
        interval_edit = interval_idx;
        mode = UI_INTERVAL;
        break;
    case MENU_SET_TIME:
        if (rtc_status == ESP_OK) edit_time = now_time;
        else                      edit_time = (ds1307_time_t){ 2026, 1, 1, 0, 0, 0 };
        edit_field = 0;
        mode = UI_TIME;
        break;
    case MENU_CLEAR_LOG:
        clear_yes = false;
        mode = UI_CLEAR;
        break;
    default:
        break;   /* MAIN нічого не відкриває */
    }
}

static void handle_event(enc_event_t ev)
{
    int dir = (ev == ENC_CW) ? 1 : (ev == ENC_CCW) ? -1 : 0;   /* 0 = натискання */

    switch (mode) {
    case UI_BROWSE:
        if (dir) menu = (menu + dir + MENU_COUNT) % MENU_COUNT;
        else     open_menu_item();
        break;

    case UI_HIST: {
        int count = (int)history_count();
        hist_pos = clamp(hist_pos + dir, 0, count > 0 ? count - 1 : 0);
        if (!dir) mode = UI_BROWSE;
        break;
    }

    case UI_INTERVAL:
        interval_edit = clamp(interval_edit + dir, 0, N_INTERVALS - 1);
        if (!dir) {
            interval_idx = interval_edit;
            mode = UI_BROWSE;
        }
        break;

    case UI_TIME:
        if (dir) {
            edit_time_field(dir);
        } else if (++edit_field == 6) {         /* після секунд - записати в DS1307 */
            if (ds1307_set_time(&edit_time) != ESP_OK) ESP_LOGE(TAG, "не вдалося записати час");
            mode = UI_BROWSE;
        }
        break;

    case UI_CLEAR:
        if (dir) {
            clear_yes = !clear_yes;
        } else {
            if (clear_yes) history_clear();
            mode = UI_BROWSE;
        }
        break;
    }
}

static void handle_encoder(void)
{
    enc_event_t ev;
    while ((ev = encoder_get_event()) != ENC_NONE) {
        last_input_us = esp_timer_get_time();
        handle_event(ev);
    }

    /* таймаут бездіяльності - повернення на головний екран */
    if (esp_timer_get_time() - last_input_us > (int64_t)IDLE_TIMEOUT_MS * 1000) {
        mode = UI_BROWSE;
        menu = MENU_MAIN;
    }
}

/* ---------- екрани ---------- */

static void draw_main(void)
{
    if (rtc_status == ESP_OK) {
        show(0, "%04d-%02d-%02d", now_time.year, now_time.month, now_time.day);
        show(1, "%02d:%02d:%02d", now_time.hour, now_time.min, now_time.sec);
    } else if (rtc_status == ESP_ERR_INVALID_STATE) {
        show(0, "RTC STOPPED");
    } else {
        show(0, "RTC ERROR");
    }

    if (sensor_ok) {
        show(3, "T: %.2f C",   sensor.temp_x100 / 100.0);
        show(4, "H: %.2f %%",  sensor.hum_x100 / 100.0);
        show(5, "P: %.1f hPa", sensor.press_pa / 100.0);
    } else {
        show(3, "SENSOR ERROR");
    }

    char iv[8];
    fmt_interval(iv, sizeof iv, INTERVALS_S[interval_idx]);
    show(6, "Log %s  #%u", iv, (unsigned)history_count());
    show_centered(7, "< %s >", MENU_NAMES[menu]);
}

static void draw_history(void)
{
    int count = (int)history_count();
    record_t r;

    /* hist_pos = 0 - найновіший, а в буфері індекс 0 - найстаріший */
    if (!history_get(count - 1 - hist_pos, &r)) {
        show(0, "HISTORY");
        show(2, "No records");
    } else {
        show(0, "HISTORY %d/%d", hist_pos + 1, count);
        if (r.timestamp != 0) {
            ds1307_time_t t;
            ds1307_from_unix(r.timestamp, &t);
            show(1, "%04d-%02d-%02d", t.year, t.month, t.day);
            show(2, "%02d:%02d:%02d", t.hour, t.min, t.sec);
        } else {
            show(1, "time unknown");
        }
        show(4, "T: %.2f C",   r.temp_x100 / 100.0);
        show(5, "H: %.2f %%",  r.hum_x100 / 100.0);
        show(6, "P: %.1f hPa", r.press_x10 / 10.0);
    }
    show(7, "turn=move press=back");
}

static void draw_interval(void)
{
    char iv[8];
    fmt_interval(iv, sizeof iv, INTERVALS_S[interval_edit]);
    show(0, "INTERVAL");
    show(3, "Record every %s", iv);
    show(7, "turn=edit press=save");
}

static void draw_time_edit(void)
{
    show(0, "SET TIME");
    show(2, "%04d-%02d-%02d %02d:%02d:%02d", edit_time.year, edit_time.month, edit_time.day,
         edit_time.hour, edit_time.min, edit_time.sec);

    /* рядок зі стрілками ^^^^ під полем, яке редагується */
    char marker[24] = "";
    int col = FIELD_COL[edit_field];
    int len = FIELD_LEN[edit_field];
    for (int i = 0; i < col + len; i++) marker[i] = (i >= col) ? '^' : ' ';
    marker[col + len] = '\0';
    show(3, "%s", marker);

    show(7, "turn=edit press=next");
}

static void draw_clear(void)
{
    show(0, "CLEAR LOG");
    show(2, "Delete %u records?", (unsigned)history_count());
    show(4, clear_yes ? " NO    [YES]" : "[NO]    YES");
    show(7, "turn=edit press=ok");
}

static void draw_screen(void)
{
    ssd1306_clear();
    switch (mode) {
    case UI_BROWSE:   draw_main();      break;
    case UI_HIST:     draw_history();   break;
    case UI_INTERVAL: draw_interval();  break;
    case UI_TIME:     draw_time_edit(); break;
    case UI_CLEAR:    draw_clear();     break;
    }
    ssd1306_flush();
}

/* ---------- точка входу ---------- */

void app_main(void)
{
    ESP_ERROR_CHECK(i2c_bus_init());
    ESP_ERROR_CHECK(ssd1306_init());
    ESP_ERROR_CHECK(ds1307_init());
    if (bme280_sensor_init() != ESP_OK) ESP_LOGE(TAG, "BME280 не знайдено, на екрані буде SENSOR ERROR");
    ESP_ERROR_CHECK(history_init());
    ESP_ERROR_CHECK(encoder_init());
    ESP_ERROR_CHECK(uart_cmd_init());

    last_input_us = esp_timer_get_time();

    while (1) {
        read_sensors();
        log_record_if_due();
        handle_encoder();
        draw_screen();
        vTaskDelay(pdMS_TO_TICKS(LOOP_MS));
    }
}
