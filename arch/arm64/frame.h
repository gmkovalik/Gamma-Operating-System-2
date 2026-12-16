#pragma once

#define USER_LOW 0x400000000000ull
#define USER_HIGH 0x400040000000ull
#define PROGRAM_MACHINE 183
#define MOVE_KIND 1027
#define FPU_STATE 528

typedef struct { u64 x[31], sp, ip, flags, err, address, vec, unused; } frame_t;

static inline int frame_call(const frame_t *f, uptr a[3]) { a[0] = f->x[1]; a[1] = f->x[2]; a[2] = f->x[3]; return (int)f->x[0]; }
static inline void frame_answer(frame_t *f, long r) { f->x[0] = (u64)r; }
static inline uptr frame_bad_address(const frame_t *f) { return f->address; }
static inline void frame_start(frame_t *f, u8 *fpu, uptr entry, uptr top) { (void)fpu; f->ip = entry; f->sp = top; f->flags = 0; }
void code_ready(void *page);
