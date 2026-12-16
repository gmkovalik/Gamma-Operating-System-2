#include "proc.h"

#define MSR_BASE 0x1B
#define BASE_ON (1u << 11)
#define BASE_X2 (1u << 10)
#define MSR_X2 0x800
#define REG_END 0xB0
#define REG_SPURIOUS 0xF0
#define REG_TIMER 0x320
#define REG_COUNT 0x380
#define REG_NOW 0x390
#define REG_DIVIDE 0x3E0
#define SPURIOUS_VECTOR 0x2F
#define SOFTWARE_ON 0x100
#define MASKED (1u << 16)
#define PERIODIC (1u << 17)
#define DIVIDE_16 3
#define MEASURE_MS 20

static u64 base;
static bool x2, on;

static u32 get(int reg) { return x2 ? (u32)msr_read(MSR_X2 + reg / 16) : mmio_r32(base + reg); }
static void put(int reg, u32 v) { if (x2) msr_write(MSR_X2 + reg / 16, v); else mmio_w32(base + reg, v); }

void apic_done(void) { if (on) put(REG_END, 0); }

bool apic_timer_start(u32 every_ms) {
    u32 a, b, c, d;
    cpuid(1, &a, &b, &c, &d);
    if (!(d & (1u << 9)) || !(d & (1u << 5))) return false;
    u64 msr = msr_read(MSR_BASE);
    if (!(msr & BASE_ON)) return false;
    x2 = msr & BASE_X2;
    base = msr & 0xFFFFFF000ull;
    if (!x2 && (uptr)base != base) return false;

    put(REG_SPURIOUS, (get(REG_SPURIOUS) & ~0xFFu) | SOFTWARE_ON | SPURIOUS_VECTOR);
    put(REG_DIVIDE, DIVIDE_16);
    put(REG_TIMER, MASKED | VEC_TIMER);
    put(REG_COUNT, 0xFFFFFFFF);
    sleep_ms(MEASURE_MS);
    u32 ticks = (0xFFFFFFFF - get(REG_NOW)) / MEASURE_MS;
    if (!ticks) return false;
    on = true;
    put(REG_TIMER, PERIODIC | VEC_TIMER);
    put(REG_COUNT, ticks * every_ms);
    return true;
}
