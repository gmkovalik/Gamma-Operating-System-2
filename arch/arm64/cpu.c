#include "board.h"
#include "../../kernel/proc.h"
#include "../../kernel/acpi.h"

#define TIMER_MS 10
#define TIMER_LINE 27
#define NO_LINE 1020
#define DIST_ON 0x000
#define DIST_ENABLE 0x100
#define DIST_PRIORITY 0x400
#define CPU_ON 0x00
#define CPU_LOWEST 0x04
#define CPU_TAKE 0x0C
#define CPU_DONE 0x10
#define POWER_OFF 0x84000008u
#define POWER_RESET 0x84000009u

#define CAUSE(err) ((u32)((err) >> 26) & 63)
enum { CAUSE_UNKNOWN = 0, CAUSE_STATE = 14, CAUSE_CALL = 21, CAUSE_SYSTEM = 24, CAUSE_RUN_USER = 32, CAUSE_RUN = 33, CAUSE_USE_USER = 36, CAUSE_USE = 37 };
enum { FAULT_INSTRUCTION = 6, FAULT_GENERAL = 13, FAULT_MEMORY = 14 };

volatile u64 timer_ticks;
bool timer_irq_ok;
u64 io_window;
static u8 kernel_math[FPU_STATE] __attribute__((aligned(16)));

u64 probe_back;
extern frame_t user_frame;
u64 user_enter(uptr root);
void math_save(u8 *to);
void math_load(const u8 *from);

static void timer_next(void) {
    u64 ticks = boot.tsc_per_ms * TIMER_MS;
    __asm__ volatile("msr cntv_tval_el0, %0\n msr cntv_ctl_el0, %1\n isb" :: "r"(ticks), "r"(1ull));
}

void cpu_interrupt(void) {
    u32 line = mmio_r32(board.interrupt_cpu + CPU_TAKE);
    if ((line & 1023) == TIMER_LINE) { timer_ticks++; timer_next(); }
    if ((line & 1023) < NO_LINE) mmio_w32(board.interrupt_cpu + CPU_DONE, line);
}

void cpu_fault(u64 err, u64 at, u64 address) {
    char msg[200];
    u32 cause = CAUSE(err);
    const char *what = cause == CAUSE_USE ? "Bad memory use" : cause == CAUSE_RUN ? "Jump to a bad address" : cause == CAUSE_UNKNOWN ? "Invalid opcode" : "Processor fault";
    snprintf(msg, sizeof msg, "%s at %llx (memory %llx, code %x), kernel at %llx", what, at, address, (u32)err, (u64)(uptr)cpu_fault);
    panic(msg);
}

void cpu_user_run(frame_t *f, uptr root, u8 *fpu, uptr code_end) {
    (void)code_end;
    cli();
    user_frame = *f;
    math_save(kernel_math);
    math_load(fpu);
    bool interrupted = user_enter(root);
    math_save(fpu);
    math_load(kernel_math);
    paging_use(paging_kernel());
    *f = user_frame;
    if (interrupted) { cpu_interrupt(); f->vec = VEC_TIMER; }
    else {
        u32 cause = CAUSE(f->err);
        if (cause == CAUSE_CALL) f->vec = VEC_CALL;
        else if (cause == CAUSE_USE_USER || cause == CAUSE_RUN_USER) f->vec = FAULT_MEMORY;
        else f->vec = cause == CAUSE_UNKNOWN ? FAULT_INSTRUCTION : FAULT_GENERAL;
    }
    sti();
}

void cpu_init(void) {
    u64 d = board.interrupts, c = board.interrupt_cpu;
    if (!d || !c) { klog("processor: no interrupt controller that Gamma knows"); return; }
    mmio_w32(d + DIST_ON, 1);
    mmio_w8(d + DIST_PRIORITY + TIMER_LINE, 0);
    mmio_w32(d + DIST_ENABLE, 1u << TIMER_LINE);
    mmio_w32(c + CPU_LOWEST, 0xFF);
    mmio_w32(c + CPU_ON, 1);
    timer_next();
    sti();
}

void cpu_check_timer(void) {
    u64 start = now_ms(), before = timer_ticks;
    while (now_ms() - start < 100) cpu_relax();
    timer_irq_ok = timer_ticks - before >= 3;
}

void cpu_idle(void) {
    if (timer_irq_ok) { sti(); hlt(); }
    else for (int i = 0; i < 2000; i++) cpu_relax();
}

void cpu_brand(char *out, int n) {
    static const struct { u16 part; const char *name; } known[] = {{0xD03, "Cortex-A53"}, {0xD04, "Cortex-A35"}, {0xD05, "Cortex-A55"}, {0xD07, "Cortex-A57"}, {0xD08, "Cortex-A72"}, {0xD09, "Cortex-A73"}, {0xD0A, "Cortex-A75"}, {0xD0B, "Cortex-A76"}};
    u64 id;
    const char *name = "ARM 64-bit";
    __asm__ volatile("mrs %0, midr_el1" : "=r"(id));
    for (int i = 0; i < ARRAY_LEN(known); i++) if ((id >> 4 & 0xFFF) == known[i].part && id >> 24 == 0x41) name = known[i].name;
    snprintf(out, n, "%s (%s)", name, board.name);
}

static void firmware_power(u64 what) {
    register u64 x0 __asm__("x0") = what;
    if (!board.power) return;
    if (!strcmp(board.power, "hvc")) __asm__ volatile("hvc #0" : "+r"(x0) :: "x1", "x2", "x3", "memory");
    else __asm__ volatile("smc #0" : "+r"(x0) :: "x1", "x2", "x3", "memory");
}

void power_off(void) {
    final_screen("Shutting down...", "");
    firmware_power(POWER_OFF);
    final_screen("Gamma has stopped.", "You can now turn off the power.");
    cli();
    for (;;) hlt();
}

void power_reboot(void) {
    final_screen("Restarting...", "");
    firmware_power(POWER_RESET);
    final_screen("Gamma has stopped.", "Turn the power off and on to start again.");
    cli();
    for (;;) hlt();
}

void run_on_stack(u8 *top, void (*run)(void)) {
    __asm__ volatile("mov sp, %0\n mov x29, xzr\n mov x30, xzr\n br %1" :: "r"(top), "r"(run) : "memory");
    __builtin_unreachable();
}

bool has_random(void) {
    u64 v;
    __asm__ volatile("mrs %0, id_aa64isar0_el1" : "=r"(v));
    return v >> 60;
}

u32 random_word(void) {
    u64 v = 0, ok = 0;
    for (int i = 0; i < 10 && !ok; i++) __asm__ volatile("mrs %0, s3_3_c2_c4_0\n cset %1, ne" : "=r"(v), "=r"(ok) :: "cc");
    return (u32)v;
}

void input_init(void) {}
const char *mouse_kind(void) { return NULL; }
void input_poll(void) {}

void acpi_find(void) {}
void acpi_init(void) {}
void acpi_poll(void) {}
const battery_t *battery_now(void) { static const battery_t none; return &none; }

#ifdef SERIAL_LOG
#define SERIAL_DATA 0x00
#define SERIAL_STATE 0x18
#define SERIAL_FULL (1u << 5)
#define SERIAL_TRIES 1000000

void serial_text(const char *s) {
    if (!board.serial) return;
    for (; *s; s++) {
        for (int i = 0; i < SERIAL_TRIES && mmio_r32(board.serial + SERIAL_STATE) & SERIAL_FULL; i++) {}
        mmio_w32(board.serial + SERIAL_DATA, (u8)*s);
    }
}
#endif
