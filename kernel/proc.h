#pragma once
#include "gamma.h"

#define VEC_TIMER 48
#define VEC_CALL 49
#define VECTORS 50

#if defined(__aarch64__)
#include "../arch/arm64/frame.h"
#elif defined(__x86_64__)
#define USER_LOW 0x400000000000ull
#define USER_HIGH 0x400040000000ull
typedef struct {
    u64 r15, r14, r13, r12, r11, r10, r9, r8, rbp, rdi, rsi, rdx, rcx, rbx, rax;
    u64 vec, err, ip, cs, flags, sp, ss;
} frame_t;
#define PROGRAM_MACHINE 62
#define MOVE_KIND 8
static inline int frame_call(const frame_t *f, uptr a[3]) { a[0] = f->rdi; a[1] = f->rsi; a[2] = f->rdx; return (int)f->rax; }
static inline void frame_answer(frame_t *f, long r) { f->rax = (u64)(i64)r; }
#else
#define USER_LOW 0x40000000u
#define USER_HIGH 0x80000000u
typedef struct {
    u32 edi, esi, ebp, unused, ebx, edx, ecx, eax;
    u32 vec, err, ip, cs, flags, sp, ss;
} frame_t;
#define PROGRAM_MACHINE 3
#define MOVE_KIND 8
static inline int frame_call(const frame_t *f, uptr a[3]) { a[0] = f->ebx; a[1] = f->ecx; a[2] = f->edx; return (int)f->eax; }
static inline void frame_answer(frame_t *f, long r) { f->eax = (u32)r; }
#endif

#if !defined(__aarch64__)
#define FPU_STATE 512
#define FLAG_INTERRUPTS 0x202
#define SEL_USER_CODE 0x23
#define SEL_USER_DATA 0x1B
static inline uptr frame_bad_address(const frame_t *f) { uptr at; (void)f; __asm__ volatile("mov %%cr2, %0" : "=r"(at)); return at; }
static inline void frame_start(frame_t *f, u8 *fpu, uptr entry, uptr top) {
    f->ip = entry;
    f->sp = top - sizeof(uptr);
    f->cs = SEL_USER_CODE;
    f->ss = SEL_USER_DATA;
    f->flags = FLAG_INTERRUPTS;
    *(u16 *)fpu = 0x037F;
    *(u32 *)(fpu + 24) = 0x1F80;
}
static inline void code_ready(void *page) { (void)page; }
#endif

#define USER_STACK (1u << 20)
#define STACK_ROOM (32u << 20)

enum { MAP_WRITE = 1, MAP_RUN = 2, MAP_FAST = 4 };

void paging_init(void);
bool paging_ready(void);
void cpu_fault_root(uptr root);
void cpu_door(uptr *at, uptr *size);
void cpu_shield(bool on);
extern frame_t user_frame;
extern uptr door_root;
void paging_guard(void *page);
uptr paging_kernel(void);
void paging_use(uptr root);
void paging_use_firmware(void);
uptr space_new(void);
void space_free(uptr root);
u8 *space_page(uptr root, uptr at);
bool space_writable(uptr root, uptr at);
u8 *space_add(uptr root, uptr at, int flags);

void cpu_user_run(frame_t *f, uptr root, u8 *fpu, uptr code_end);
bool apic_timer_start(u32 every_ms);
void apic_done(void);
void cpuid(u32 leaf, u32 *a, u32 *b, u32 *c, u32 *d);
u64 msr_read(u32 n);
void msr_write(u32 n, u64 v);

typedef bool (*proc_write_fn)(void *ctx, const char *text, int n);
typedef struct {
    const char *name, *args, *input;
    const u8 *image;
    u32 size;
    proc_write_fn write;
    void *ctx;
} proc_start_t;

typedef struct { int pid; char name[32]; u32 pages; u64 used_ms; bool waiting; } proc_info_t;

int proc_start(const proc_start_t *s, char *why, int n);
bool proc_alive(int pid);
int proc_result(int pid);
void proc_detach(int pid);
void proc_forget(int pid);
bool proc_stop(int pid);
void proc_turn(void);
bool proc_busy(void);
bool proc_info(int i, proc_info_t *out);
void proc_open(const char *path);
