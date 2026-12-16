#pragma once
#include "calls.h"

typedef unsigned char u8;
typedef unsigned int u32;
typedef __SIZE_TYPE__ usize;

#if defined(__aarch64__)
#define MEMORY_BASE 0x400000000000ull
static inline long gamma_call(long what, usize a, usize b, usize c) {
    register long r __asm__("x0") = what;
    register usize x1 __asm__("x1") = a, x2 __asm__("x2") = b, x3 __asm__("x3") = c;
    __asm__ volatile("svc #0" : "+r"(r) : "r"(x1), "r"(x2), "r"(x3) : "memory");
    return r;
}
#elif defined(__x86_64__)
#define MEMORY_BASE 0x400000000000ull
static inline long gamma_call(long what, usize a, usize b, usize c) {
    long r;
    __asm__ volatile("int $49" : "=a"(r) : "a"(what), "D"(a), "S"(b), "d"(c) : "memory");
    return r;
}
#else
#define MEMORY_BASE 0x40000000u
static inline long gamma_call(long what, usize a, usize b, usize c) {
    long r;
    __asm__ volatile("int $49" : "=a"(r) : "a"(what), "b"(a), "c"(b), "d"(c) : "memory");
    return r;
}
#endif

static inline usize length(const char *s) { usize n = 0; while (s[n]) n++; return n; }
static inline void leave(int code) { gamma_call(CALL_EXIT, (usize)code, 0, 0); __builtin_unreachable(); }
static inline void say(const char *s) { gamma_call(CALL_WRITE, (usize)s, length(s), 0); }
static inline long now(void) { return gamma_call(CALL_TIME, 0, 0, 0); }
static inline void pause_ms(u32 ms) { gamma_call(CALL_SLEEP, ms, 0, 0); }
static inline int open_window(int w, int h, const char *title) { return (int)gamma_call(CALL_WINDOW, (usize)w, (usize)h, (usize)title); }
static inline void draw(const u32 *pixels) { gamma_call(CALL_DRAW, (usize)pixels, 0, 0); }
static inline int get_event(gamma_event *e, u32 wait_ms) { return (int)gamma_call(CALL_EVENT, (usize)e, wait_ms, 0); }

static inline int ask_for(const char *document) { return (int)gamma_call(CALL_PERMIT, (usize)document, 0, 0); }

/* Letters go to a running program by its file name. Gamma itself writes the sender's name. */
static inline int send_to(const char *program, const void *data, u32 n) { return (int)gamma_call(CALL_SEND, (usize)program, (usize)data, n); }
static inline int receive(char from[NAME_ROOM], void *data, u32 room) { return (int)gamma_call(CALL_RECEIVE, (usize)from, (usize)data, room); }
static inline void tone(int hertz, int ms) { gamma_call(CALL_TONE, (usize)hertz, (usize)ms, 0); }

static inline void *get_memory(usize n) {
    long at = gamma_call(CALL_MEMORY, n, 0, 0);
    return at > 0 ? (void *)(MEMORY_BASE + (usize)at) : 0;
}

static inline void say_number(long v) {
    char text[24];
    int i = sizeof text - 1;
    unsigned long n = v < 0 ? 0ul - (unsigned long)v : (unsigned long)v;
    text[i] = 0;
    do text[--i] = (char)('0' + n % 10); while (n /= 10);
    if (v < 0) text[--i] = '-';
    say(text + i);
}

static inline long read_number(const char *s) {
    long v = 0;
    while (*s >= '0' && *s <= '9' && v < 100000000) v = v * 10 + *s++ - '0';
    return v;
}

void program(const char *args);
void _start(void) {
    char args[256];
    gamma_call(CALL_ARGS, (usize)args, sizeof args, 0);
    program(args);
    leave(0);
}
