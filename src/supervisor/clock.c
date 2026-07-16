// clock.c — civil time anchored to now_ms. No epochs anywhere.
#include "hal/sr08_hal.h"
#include "supervisor/clock.h"

static script_datetime_t base;
static uint32_t anchor_ms;

static const uint8_t month_days[12] = { 31,28,31,30,31,30,31,31,30,31,30,31 };

static bool is_leap(uint16_t y)
{
    return (y % 4 == 0 && y % 100 != 0) || y % 400 == 0;
}

static uint8_t days_in_month(uint16_t y, uint8_t m)
{
    if (m == 2 && is_leap(y)) return 29;
    return month_days[m - 1];
}

void clock_init(void)
{
    base.year  = 2026; base.month = 1; base.day = 1;
    base.hour  = 0;    base.minute = 0; base.second = 0;
    anchor_ms  = sr08_now_ms();
}

bool clock_set(uint16_t y, uint8_t mo, uint8_t d,
               uint8_t h, uint8_t mi, uint8_t s)
{
    if (y < 2000 || y > 2099) return false;
    if (mo < 1 || mo > 12) return false;
    if (d < 1 || d > days_in_month(y, mo)) return false;
    if (h > 23 || mi > 59 || s > 59) return false;
    base.year = y; base.month = mo; base.day = d;
    base.hour = h; base.minute = mi; base.second = s;
    anchor_ms = sr08_now_ms();
    return true;
}

// Fold elapsed ms into the fields and re-anchor (sub-second remainder
// stays in the anchor), so elapsed never grows unbounded.
static void normalize(void)
{
    uint32_t elapsed_s = (uint32_t)(sr08_now_ms() - anchor_ms) / 1000u;
    if (elapsed_s == 0) return;
    anchor_ms += elapsed_s * 1000u;

    uint32_t s = base.second + elapsed_s;
    base.second = (uint8_t)(s % 60u);
    uint32_t m = base.minute + s / 60u;
    base.minute = (uint8_t)(m % 60u);
    uint32_t h = base.hour + m / 60u;
    base.hour = (uint8_t)(h % 24u);
    uint32_t d = h / 24u;
    while (d-- > 0) {
        if (++base.day > days_in_month(base.year, base.month)) {
            base.day = 1;
            if (++base.month > 12) { base.month = 1; base.year++; }
        }
    }
}

void clock_now(script_datetime_t *out)
{
    normalize();
    *out = base;
}
