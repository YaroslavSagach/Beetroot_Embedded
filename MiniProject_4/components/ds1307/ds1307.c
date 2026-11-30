#include "ds1307.h"
#include <time.h>
#include "i2c_bus.h"

#define REG_SECONDS  0x00   /* регістри 0..6: сек, хв, год, день тижня, число, місяць, рік (BCD) */

static int bcd_to_bin(uint8_t v) { return (v >> 4) * 10 + (v & 0x0F); }
static uint8_t bin_to_bcd(int v) { return (uint8_t)(((v / 10) << 4) | (v % 10)); }

esp_err_t ds1307_init(void)
{
    return i2c_bus_add_device(DS1307_ADDR);
}

int ds1307_days_in_month(int year, int month)
{
    static const int days[] = { 31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31 };
    bool leap = (year % 4 == 0 && year % 100 != 0) || year % 400 == 0;
    return (month == 2 && leap) ? 29 : days[month - 1];
}

bool ds1307_time_valid(const ds1307_time_t *t)
{
    if (t->year < 2000 || t->year > 2099) return false;
    if (t->month < 1 || t->month > 12)    return false;
    if (t->day < 1 || t->day > ds1307_days_in_month(t->year, t->month)) return false;
    if (t->hour < 0 || t->hour > 23)      return false;
    if (t->min < 0  || t->min > 59)       return false;
    if (t->sec < 0  || t->sec > 59)       return false;
    return true;
}

esp_err_t ds1307_get_time(ds1307_time_t *t)
{
    uint8_t reg = REG_SECONDS;
    uint8_t r[7];
    esp_err_t err = i2c_bus_write_read(DS1307_ADDR, &reg, 1, r, sizeof r);
    if (err != ESP_OK) return err;

    bool halted = r[0] & 0x80;              /* біт CH: годинник зупинено */
    t->sec   = bcd_to_bin(r[0] & 0x7F);
    t->min   = bcd_to_bin(r[1] & 0x7F);
    t->hour  = bcd_to_bin(r[2] & 0x3F);     /* 24-годинний режим */
    t->day   = bcd_to_bin(r[4] & 0x3F);
    t->month = bcd_to_bin(r[5] & 0x1F);
    t->year  = 2000 + bcd_to_bin(r[6]);

    return (halted || !ds1307_time_valid(t)) ? ESP_ERR_INVALID_STATE : ESP_OK;
}

esp_err_t ds1307_set_time(const ds1307_time_t *t)
{
    if (!ds1307_time_valid(t)) return ESP_ERR_INVALID_ARG;

    uint8_t buf[8] = {
        REG_SECONDS,
        bin_to_bcd(t->sec),             /* біт CH = 0 -> годинник іде */
        bin_to_bcd(t->min),
        bin_to_bcd(t->hour),            /* біт 6 = 0 -> 24-годинний режим */
        1,                              /* день тижня не використовуємо */
        bin_to_bcd(t->day),
        bin_to_bcd(t->month),
        bin_to_bcd(t->year - 2000),
    };
    return i2c_bus_write(DS1307_ADDR, buf, sizeof buf);
}

uint32_t ds1307_to_unix(const ds1307_time_t *t)
{
    /* Кількість днів від 1970-01-01 до дати (алгоритм days_from_civil).
     * Рік рахуємо з березня, щоб високосний день був в кінці року. */
    int y   = t->year - (t->month <= 2);
    int era = y / 400;
    int yoe = y - era * 400;
    int mp  = (t->month + 9) % 12;                      /* березень = 0 */
    int doy = (153 * mp + 2) / 5 + t->day - 1;
    int doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    int64_t days = (int64_t)era * 146097 + doe - 719468;

    return (uint32_t)(days * 86400 + t->hour * 3600 + t->min * 60 + t->sec);
}

void ds1307_from_unix(uint32_t ts, ds1307_time_t *t)
{
    time_t sec = ts;
    struct tm tm;
    gmtime_r(&sec, &tm);

    t->year  = tm.tm_year + 1900;
    t->month = tm.tm_mon + 1;
    t->day   = tm.tm_mday;
    t->hour  = tm.tm_hour;
    t->min   = tm.tm_min;
    t->sec   = tm.tm_sec;
}
