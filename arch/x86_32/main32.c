#include "../../kernel/gamma.h"

bootinfo_t boot;
void kernel_main(void);
extern char __kernel_end[];

#define CR0_MP 0x02
#define CR0_EM 0x04
#define CR0_TS 0x08
#define CR0_NE 0x20
#define FPU_DOUBLE_PRECISION 0x027F

static void enable_fpu(void) {
    u32 cr0;
    u16 control = FPU_DOUBLE_PRECISION;
    __asm__ volatile("mov %%cr0, %0" : "=r"(cr0));
    cr0 = (cr0 & ~(CR0_EM | CR0_TS)) | CR0_MP | CR0_NE;
    __asm__ volatile("mov %%cr4, %%eax\n or $0x600, %%eax\n mov %%eax, %%cr4" ::: "eax");
    __asm__ volatile("mov %0, %%cr0\n fninit\n fldcw %1" :: "r"(cr0), "m"(control));
}

void arch32_main(void) {
    enable_fpu();
    u8 *mi = (u8 *)0x6400;
    u16 vbe_ver = *(u16 *)(0x6000 + 4);
    boot.fb_addr = *(u32 *)(mi + 0x28);
    boot.fb_w = *(u16 *)(mi + 0x12);
    boot.fb_h = *(u16 *)(mi + 0x14);
    boot.fb_bpp = mi[0x19];
    boot.fb_pitch = (vbe_ver >= 0x300 && *(u16 *)(mi + 0x32)) ? *(u16 *)(mi + 0x32) : *(u16 *)(mi + 0x10);
    if (vbe_ver >= 0x300 && mi[0x36]) {
        boot.r_size = mi[0x36]; boot.r_pos = mi[0x37];
        boot.g_size = mi[0x38]; boot.g_pos = mi[0x39];
        boot.b_size = mi[0x3A]; boot.b_pos = mi[0x3B];
    } else {
        boot.r_size = mi[0x1F]; boot.r_pos = mi[0x20];
        boot.g_size = mi[0x21]; boot.g_pos = mi[0x22];
        boot.b_size = mi[0x23]; boot.b_pos = mi[0x24];
    }
    if (!boot.r_size || !boot.g_size || !boot.b_size) {
        if (boot.fb_bpp == 16) { boot.r_size = 5; boot.r_pos = 11; boot.g_size = 6; boot.g_pos = 5; boot.b_size = 5; boot.b_pos = 0; }
        else { boot.r_size = 8; boot.r_pos = 16; boot.g_size = 8; boot.g_pos = 8; boot.b_size = 8; boot.b_pos = 0; }
    }

    u32 count = *(u32 *)0x5000;
    u64 kend = ((uptr)__kernel_end + 0xFFFF) & ~0xFFFFull;
    u64 best_base = 0, best_size = 0, total = 0;
    for (u32 i = 0; i < count; i++) {
        u8 *e = (u8 *)(0x5100 + i * 24);
        u64 base = *(u64 *)e, len = *(u64 *)(e + 8);
        u32 type = *(u32 *)(e + 16);
        if (type != 1) continue;
        total += len;
        u64 end = base + len;
        if (end > 0xFFFFF000ull) end = 0xFFFFF000ull;
        if (base < kend) base = kend;
        if (end <= base) continue;
        if (end - base > best_size) { best_base = base; best_size = end - base; }
    }
    if (!best_size) { best_base = kend; best_size = 24ull << 20; total = 32ull << 20; }
    boot.heap_base = best_base;
    boot.heap_size = best_size;
    boot.total_mem = total;
    boot.firmware = "BIOS";
    kernel_main();
}
