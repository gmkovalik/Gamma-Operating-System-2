#include "gamma.h"

#define TICKS_LOW (OLD_PORTS ? 50000u : 1000u)
#define DAY 86400
#define FIRST_YEAR 1970

static u64 tsc0, tpm = 1000000;

void time_init(void) {
    if (boot.tsc_per_ms) tpm = boot.tsc_per_ms;
    else {
        u64 best = 0;
        for (int i = 0; i < 3; i++) { u64 v = time_measure(); if (v > best) best = v; }
        tpm = best;
    }
    if (tpm < TICKS_LOW || tpm > 20000000) tpm = 1000000;
    if (!boot.mhz && OLD_PORTS) boot.mhz = tpm / 1000;
    boot.tsc_per_ms = tpm;
    tsc0 = rdtsc();
}

u64 now_ms(void) { return (rdtsc() - tsc0) / tpm; }

void sleep_ms(u32 ms) {
    u64 end = now_ms() + ms;
    while (now_ms() < end) cpu_relax();
}

static bool leap(int y) { return (!(y % 4) && y % 100) || !(y % 400); }
static int month_days(int y, int m) { static const u8 days[] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31}; return days[m] + (m == 1 && leap(y)); }

void date_from_seconds(u64 s, datetime_t *d) {
    int days = (int)(s / DAY), rest = (int)(s % DAY), y = FIRST_YEAR, m = 0;
    while (days >= 365 + leap(y)) days -= 365 + leap(y++);
    while (days >= month_days(y, m)) days -= month_days(y, m++);
    *d = (datetime_t){y, m + 1, days + 1, rest / 3600, rest / 60 % 60, rest % 60};
}

u64 date_to_seconds(const datetime_t *d) {
    i64 days = d->day - 1;
    for (int y = FIRST_YEAR; y < d->year; y++) days += 365 + leap(y);
    for (int m = 0; m < CLAMP(d->month, 1, 12) - 1; m++) days += month_days(d->year, m);
    return (u64)(days * DAY + d->hour * 3600 + d->min * 60 + d->sec);
}
