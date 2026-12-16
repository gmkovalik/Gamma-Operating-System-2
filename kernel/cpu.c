#include "proc.h"
#include "acpi.h"

extern u8 __read_end[];
volatile u64 timer_ticks;
bool timer_irq_ok;

#if defined(__x86_64__)
typedef struct __attribute__((packed)) { u16 lo, sel; u8 ist, type; u16 mid; u32 hi, zero; } idt_entry;
typedef struct __attribute__((packed)) { u32 unused; u64 stack0, stack1, stack2, unused2, ist[7], unused3; u16 unused4, io; } tss_t;
extern u64 isr_table[VECTORS];
#else
typedef struct __attribute__((packed)) { u16 lo, sel; u8 zero, type; u16 hi; } idt_entry;
typedef struct __attribute__((packed)) {
    u32 link, stack0, ss0, stack1, ss1, stack2, ss2, root, ip, flags, eax, ecx, edx, ebx, esp, ebp, esi, edi, es, cs, ss, ds, fs, gs, ldt;
    u16 trap, io;
} tss_t;
extern u32 isr_table[VECTORS];
#endif

#if defined(__x86_64__)
#define KERNEL_CODE 0x00AF9A000000FFFFull
#define USER_CODE 0x00AFFA000000FFFFull
#else
#define KERNEL_CODE 0x00CF9A000000FFFFull
#define USER_CODE 0x00CFFA000000FFFFull
#endif
#define CR4_NO_CLOCK (1u << 2)
#define CR4_GLOBAL (1u << 7)
#define CR4_HIDE_TABLES (1u << 11)
#define CR4_NO_USER_CODE (1u << 20)
#define CR4_NO_USER_DATA (1u << 21)
#define SEL_CODE 0x08
#define SEL_DATA 0x10
#define SEL_TSS 0x28
#define SEL_FAULT_TSS 0x30
#define FAULT_STACK 16384
#define TIMER_MS 10

static struct {
    u64 gdt[7];
    idt_entry idt[VECTORS] __attribute__((aligned(16)));
    tss_t tss, fault_tss;
    u8 fault_stack[FAULT_STACK] __attribute__((aligned(16)));
} door __attribute__((aligned(4096))) = {.gdt = {0, KERNEL_CODE, 0x00CF92000000FFFFull, 0x00CFF2000000FFFFull, USER_CODE}};
#define gdt door.gdt
#define idt door.idt
#define tss door.tss
#define fault_tss door.fault_tss
#define fault_stack door.fault_stack
static u8 kernel_fpu[512] __attribute__((aligned(16)));
void user_enter(uptr root);
void user_leave(void) __attribute__((noreturn));

struct __attribute__((packed)) desc_ptr { u16 limit; uptr base; };

static const char *fault_names[32] = {
    "Divide error", "Debug", "NMI", "Breakpoint", "Overflow", "Bound range", "Invalid opcode",
    "No math unit", "Double fault", "Coprocessor overrun", "Invalid TSS", "Segment not present",
    "Stack fault", "General protection fault", "Page fault", "Reserved", "Math fault",
    "Alignment check", "Machine check", "SIMD fault", "Virtualization", "Control protection",
    "Reserved", "Reserved", "Reserved", "Reserved", "Reserved", "Reserved", "Reserved",
    "VMM communication", "Security", "Reserved"};

void isr_dispatch(frame_t *f) {
    bool user = f->cs & 3;
    if (f->vec < 32 && !user) {
        char msg[160];
        snprintf(msg, sizeof msg, "%s (fault %u) at address %x, code %x", fault_names[f->vec],
                 (u32)f->vec, (u32)f->ip, (u32)f->err);
        panic(msg);
    }
    if (f->vec == 32 || f->vec == VEC_TIMER) timer_ticks++;
    if (f->vec == VEC_TIMER) apic_done();
    else if (f->vec >= 32 && f->vec < 48) {
        if (f->vec >= 40) outb(0xA0, 0x20);
        outb(0x20, 0x20);
    }
    if (user) user_leave();
}

#if !defined(__x86_64__)
static u64 code_until(u64 entry, uptr end) {
    u32 pages = (end - 1) >> 12;
    return (entry & ~0x000F00000000FFFFull) | (pages & 0xFFFF) | (u64)(pages >> 16) << 48;
}
#endif

void cpu_door(uptr *at, uptr *size) {
    *at = (uptr)&door;
    *size = (sizeof door + 4095) & ~(uptr)4095;
}

void cpu_shield(bool on) {
    u32 most, a, b = 0, c = 0, d;
    uptr v, guards = 0;
    cpuid(0, &most, &a, &b, &c);
    b = c = 0;
    if (most >= 7) cpuid(7, &a, &b, &c, &d);
    if (b & (1u << 7)) guards |= CR4_NO_USER_CODE;
    if (b & (1u << 20)) guards |= CR4_NO_USER_DATA;
    if (c & (1u << 2)) guards |= CR4_HIDE_TABLES;
    __asm__ volatile("mov %%cr4, %0" : "=r"(v));
    v = on ? (v & ~(uptr)CR4_GLOBAL) | CR4_NO_CLOCK | guards : v & ~(uptr)(CR4_NO_USER_CODE | CR4_NO_USER_DATA);
    __asm__ volatile("mov %0, %%cr4" :: "r"(v) : "memory");
}

void cpu_user_run(frame_t *f, uptr root, u8 *fpu, uptr code_end) {
    cli();
#if !defined(__x86_64__)
    gdt[SEL_USER_CODE / 8] = code_until(USER_CODE, code_end);
#endif
    (void)code_end;
    user_frame = *f;
    __asm__ volatile("fxsave %0" : "=m"(*(u8(*)[512])kernel_fpu));
    __asm__ volatile("fxrstor %0" :: "m"(*(u8(*)[512])fpu));
    user_enter(root);
    __asm__ volatile("fxsave %0" : "=m"(*(u8(*)[512])fpu));
    __asm__ volatile("fxrstor %0" :: "m"(*(u8(*)[512])kernel_fpu));
    *f = user_frame;
    sti();
}

#if !defined(__x86_64__)
static void double_fault(void) { panic("The kernel ran out of stack, or its memory is damaged (double fault)."); }
#endif

static void tss_add(int slot, const tss_t *t) {
    uptr at = (uptr)t;
    gdt[slot] = (sizeof *t - 1) | (u64)(at & 0xFFFFFF) << 16 | 0x89ull << 40 | (u64)(at >> 24 & 0xFF) << 56;
#if defined(__x86_64__)
    gdt[slot + 1] = at >> 32;
#endif
}

static void tss_init(void) {
    tss.io = sizeof tss;
    tss.stack0 = (uptr)(&user_frame + 1);
#if defined(__x86_64__)
    tss.ist[0] = (uptr)(fault_stack + FAULT_STACK);
#else
    uptr root;
    __asm__ volatile("mov %%cr3, %0" : "=r"(root));
    tss.ss0 = SEL_DATA;
    fault_tss = (tss_t){.root = root, .ip = (u32)double_fault, .flags = 2, .esp = (u32)(fault_stack + FAULT_STACK), .es = SEL_DATA, .cs = SEL_CODE, .ss = SEL_DATA, .ds = SEL_DATA, .fs = SEL_DATA, .gs = SEL_DATA, .io = sizeof tss};
    tss_add(SEL_FAULT_TSS / 8, &fault_tss);
#endif
    tss_add(SEL_TSS / 8, &tss);
}

void cpu_fault_root(uptr root) {
#if !defined(__x86_64__)
    fault_tss.root = root;
#endif
    (void)root;
}

static void pic_init(void) {
    outb(0x20, 0x11); io_wait(); outb(0xA0, 0x11); io_wait();
    outb(0x21, 0x20); io_wait(); outb(0xA1, 0x28); io_wait();
    outb(0x21, 0x04); io_wait(); outb(0xA1, 0x02); io_wait();
    outb(0x21, 0x01); io_wait(); outb(0xA1, 0x01); io_wait();
    outb(0x21, 0xF8);
    outb(0xA1, 0xEF);
}

void cpu_init(void) {
    cli();
#if !defined(__x86_64__)
    gdt[SEL_CODE / 8] = code_until(KERNEL_CODE, (uptr)__read_end);
#endif
    tss_init();
    struct desc_ptr g = {sizeof(gdt) - 1, (uptr)gdt};
#if defined(__x86_64__)
    __asm__ volatile(
        "lgdt %0\n"
        "pushq $0x08\n"
        "leaq 1f(%%rip), %%rax\n"
        "pushq %%rax\n"
        "lretq\n"
        "1:\n"
        "movw $0x10, %%ax\n"
        "movw %%ax, %%ds\n movw %%ax, %%es\n movw %%ax, %%ss\n movw %%ax, %%fs\n movw %%ax, %%gs\n"
        ::"m"(g) : "rax", "memory");
    for (int i = 0; i < VECTORS; i++) {
        u64 a = isr_table[i];
        idt[i].lo = a & 0xFFFF; idt[i].sel = 0x08; idt[i].ist = 0; idt[i].type = 0x8E;
        idt[i].mid = (a >> 16) & 0xFFFF; idt[i].hi = a >> 32; idt[i].zero = 0;
    }
#else
    __asm__ volatile(
        "lgdt %0\n"
        "ljmp $0x08, $1f\n"
        "1:\n"
        "movw $0x10, %%ax\n"
        "movw %%ax, %%ds\n movw %%ax, %%es\n movw %%ax, %%ss\n movw %%ax, %%fs\n movw %%ax, %%gs\n"
        ::"m"(g) : "eax", "memory");
    for (int i = 0; i < VECTORS; i++) {
        u32 a = isr_table[i];
        idt[i].lo = a & 0xFFFF; idt[i].sel = 0x08; idt[i].zero = 0; idt[i].type = 0x8E; idt[i].hi = a >> 16;
    }
#endif
    idt[VEC_CALL].type = 0xEE;
#if defined(__x86_64__)
    idt[8].ist = 1;
#else
    idt[8] = (idt_entry){.sel = SEL_FAULT_TSS, .type = 0x85};
#endif
    struct desc_ptr d = {sizeof(idt) - 1, (uptr)idt};
    __asm__ volatile("lidt %0" ::"m"(d));
    __asm__ volatile("ltr %w0" :: "r"(SEL_TSS));
    pic_init();
    outb(0x43, 0x36);
    outb(0x40, 23864 & 0xFF);
    outb(0x40, 23864 >> 8);
    sti();
}

void cpu_check_timer(void) {
    u64 start = now_ms();
    u64 t0 = timer_ticks;
    while (now_ms() - start < 120) cpu_relax();
    timer_irq_ok = (timer_ticks - t0) >= 2;
    if (!apic_timer_start(TIMER_MS)) return;
    start = now_ms();
    t0 = timer_ticks;
    outb(0x21, inb(0x21) | 1);
    while (now_ms() - start < 60) cpu_relax();
    if (timer_ticks - t0 >= 3) timer_irq_ok = true;
    else outb(0x21, inb(0x21) & ~1);
}

void cpu_idle(void) {
    if (timer_irq_ok) { sti(); hlt(); }
    else for (int i = 0; i < 2000; i++) cpu_relax();
}

void cpuid(u32 leaf, u32 *a, u32 *b, u32 *c, u32 *d) {
    __asm__ volatile("cpuid" : "=a"(*a), "=b"(*b), "=c"(*c), "=d"(*d) : "a"(leaf), "c"(0));
}

u64 msr_read(u32 n) {
    u32 lo, hi;
    __asm__ volatile("rdmsr" : "=a"(lo), "=d"(hi) : "c"(n));
    return (u64)hi << 32 | lo;
}

void msr_write(u32 n, u64 v) { __asm__ volatile("wrmsr" :: "c"(n), "a"((u32)v), "d"((u32)(v >> 32))); }

void cpu_brand(char *out, int n) {
    u32 r[12], a, b, c, d;
    cpuid(0x80000000, &a, &b, &c, &d);
    if (a < 0x80000004) {
        cpuid(0, &a, &b, &c, &d);
        u32 v[3] = {b, d, c};
        char tmp[13];
        memcpy(tmp, v, 12); tmp[12] = 0;
        strlcpy(out, tmp, n);
        return;
    }
    for (u32 i = 0; i < 3; i++) cpuid(0x80000002 + i, &r[i * 4], &r[i * 4 + 1], &r[i * 4 + 2], &r[i * 4 + 3]);
    char *s = (char *)r;
    s[47] = 0;
    while (*s == ' ') s++;
    strlcpy(out, s, n);
}

static void efi_reset(int type) {
    if (!boot.efi_rt) return;
    typedef u64 (*reset_fn)(int, u64, u64, void *);
    reset_fn fn = *(reset_fn *)((u8 *)boot.efi_rt + 24 + 10 * 8);
    cli();
    paging_use_firmware();
    fn(type, 0, 0, NULL);
    paging_use(paging_kernel());
}

void run_on_stack(u8 *top, void (*run)(void)) {
#if defined(__x86_64__)
    __asm__ volatile("mov %0, %%rsp\n sub $32, %%rsp\n call *%1" :: "r"(top), "r"(run) : "memory");
#else
    __asm__ volatile("mov %0, %%esp\n call *%1" :: "r"(top), "r"(run) : "memory");
#endif
    __builtin_unreachable();
}

void power_off(void) {
    final_screen("Shutting down...", "");
    acpi_off();
    efi_reset(2);
    outw(0x604, 0x2000);
    outw(0xB004, 0x2000);
    outw(0x4004, 0x3400);
    final_screen("Gamma has stopped.", "You can now turn off the power.");
    cli();
    for (;;) hlt();
}

void power_reboot(void) {
    final_screen("Restarting...", "");
    efi_reset(0);
    outb(0xCF9, 0x02); io_wait(); outb(0xCF9, 0x06);
    sleep_ms(50);
    for (int i = 0; i < 1000 && (inb(0x64) & 2); i++) io_wait();
    outb(0x64, 0xFE);
    sleep_ms(50);
    struct desc_ptr z = {0, 0};
    __asm__ volatile("lidt %0; int $3" ::"m"(z));
    for (;;) hlt();
}
