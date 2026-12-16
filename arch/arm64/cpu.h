#pragma once

#define OLD_PORTS false
#define GAMMA_CPU "aarch64"

extern u64 io_window;
bool has_random(void);
u32 random_word(void);

static inline void barrier(void) { __asm__ volatile("dsb sy" ::: "memory"); }

static inline u32 mmio_r32(u64 a) { u32 v = *(volatile u32 *)a; barrier(); return v; }
static inline u16 mmio_r16(u64 a) { u16 v = *(volatile u16 *)a; barrier(); return v; }
static inline u8 mmio_r8(u64 a) { u8 v = *(volatile u8 *)a; barrier(); return v; }
static inline void mmio_w32(u64 a, u32 v) { barrier(); *(volatile u32 *)a = v; }
static inline void mmio_w16(u64 a, u16 v) { barrier(); *(volatile u16 *)a = v; }
static inline void mmio_w8(u64 a, u8 v) { barrier(); *(volatile u8 *)a = v; }

static inline void outb(u16 p, u8 v) { if (io_window) mmio_w8(io_window + p, v); }
static inline void outw(u16 p, u16 v) { if (io_window) mmio_w16(io_window + p, v); }
static inline void outl(u16 p, u32 v) { if (io_window) mmio_w32(io_window + p, v); }
static inline u8 inb(u16 p) { return io_window ? mmio_r8(io_window + p) : 0xFF; }
static inline u16 inw(u16 p) { return io_window ? mmio_r16(io_window + p) : 0xFFFF; }
static inline u32 inl(u16 p) { return io_window ? mmio_r32(io_window + p) : 0xFFFFFFFF; }

static inline u64 rdtsc(void) { u64 v; __asm__ volatile("isb\n mrs %0, cntvct_el0" : "=r"(v)); return v; }
static inline void cli(void) { __asm__ volatile("msr daifset, #2" ::: "memory"); }
static inline void sti(void) { __asm__ volatile("msr daifclr, #2" ::: "memory"); }
static inline void hlt(void) { __asm__ volatile("dsb sy\n wfi"); }
static inline void cpu_relax(void) { __asm__ volatile("yield"); }
static inline void fill32(u32 *p, u32 v, usize n) { while (n--) *p++ = v; }
static inline void io_wait(void) {
    u64 speed, from = rdtsc();
    __asm__ volatile("mrs %0, cntfrq_el0" : "=r"(speed));
    while (rdtsc() - from < speed / 1000000) cpu_relax();
}
