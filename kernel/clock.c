#include "gamma.h"

u64 time_measure(void) {
    u8 p = inb(0x61);
    outb(0x61, (p & ~0x02) & ~0x01);
    outb(0x43, 0xB0);
    outb(0x42, 11932 & 0xFF);
    outb(0x42, 11932 >> 8);
    outb(0x61, (inb(0x61) & ~0x02) | 0x01);
    u64 t0 = rdtsc();
    u32 guard = 0;
    while (!(inb(0x61) & 0x20)) if (++guard > 50000000) break;
    u64 t1 = rdtsc();
    outb(0x61, p);
    return (t1 - t0) / 10;
}

static u8 cmos(u8 r) { outb(0x70, r); return inb(0x71); }

void rtc_read(datetime_t *dt) {
    for (int i = 0; i < 100000 && (cmos(0x0A) & 0x80); i++) {}
    u8 s = cmos(0), m = cmos(2), h = cmos(4), d = cmos(7), mo = cmos(8), y = cmos(9), b = cmos(0x0B);
    if (!(b & 0x04)) {
#define BCD(x) (((x) & 0x0F) + ((x) >> 4) * 10)
        s = BCD(s); m = BCD(m); d = BCD(d); mo = BCD(mo); y = BCD(y);
        h = BCD(h & 0x7F) | (h & 0x80);
    }
    if (!(b & 0x02) && (h & 0x80)) h = ((h & 0x7F) + 12) % 24;
    dt->sec = s; dt->min = m; dt->hour = h & 0x7F; dt->day = d; dt->month = mo; dt->year = 2000 + y;
}

static void cmos_set(u8 r, u8 v) { outb(0x70, r); outb(0x71, v); }

void rtc_write(const datetime_t *dt) {
    u8 mode = cmos(0x0B);
    u8 v[6] = {dt->sec, dt->min, dt->hour, dt->day, dt->month, (u8)(dt->year % 100)};
    static const u8 reg[6] = {0, 2, 4, 7, 8, 9};
    bool pm = false;
    if (!(mode & 0x02)) { pm = v[2] >= 12; v[2] = v[2] % 12 ? v[2] % 12 : 12; }
    cmos_set(0x0B, mode | 0x80);
    for (int i = 0; i < 6; i++) {
        u8 x = mode & 0x04 ? v[i] : (v[i] / 10) << 4 | v[i] % 10;
        cmos_set(reg[i], i == 2 && pm ? x | 0x80 : x);
    }
    cmos_set(0x0B, mode & ~0x80);
}
