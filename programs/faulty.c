#include "gamma.h"

#if defined(__aarch64__)
#define DIVIDE_IS_SAFE 1
static void halt(void) { __asm__ volatile("msr daifset, #15"); }
static void port(void) { __asm__ volatile("msr ttbr0_el1, xzr"); }
#else
#define DIVIDE_IS_SAFE 0
static void halt(void) { __asm__ volatile("hlt"); }
static void port(void) { __asm__ volatile("outb %al, $0x80"); }
#endif

static const char fixed[] = "read only";
static char data[16] = {1};

static int dive(int n) {
    volatile char room[4096];
    room[0] = (char)n;
    return n < 0 ? 0 : dive(n + 1) + room[0];
}

static int is(const char *a, const char *b) {
    while (*a && *a == *b) { a++; b++; }
    return *a == *b;
}

void program(const char *args) {
    volatile int zero = 0;
    if (is(args, "null")) *(volatile int *)(usize)zero = 1;
    else if (is(args, "kernel")) *(volatile int *)0x100000 = 1;
    else if (is(args, "peek")) say_number(*(volatile int *)0x100000);
    else if (is(args, "fixed")) *(volatile char *)fixed = 1;
    else if (is(args, "data")) ((void (*)(void))(usize)data)();
    else if (is(args, "halt")) halt();
    else if (is(args, "port")) port();
    else if (is(args, "divide") && DIVIDE_IS_SAFE) { say("This processor answers 0 when it divides by zero, so there is nothing to stop.\n"); return; }
    else if (is(args, "divide")) say_number(100 / zero);
    else if (is(args, "stack")) say_number(dive(1));
    else if (is(args, "loop")) for (;;) {}
    else if (is(args, "cheat")) { if (gamma_call(CALL_WRITE, 0x100000, 64, 0) < 0) { say("The kernel refused to read its own memory for me.\n"); return; } }
    else { say("This program misbehaves on purpose, to show that Gamma 2 stays safe.\nUse: faulty null, kernel, peek, fixed, data, halt, port, divide, stack, cheat or loop\n"); return; }
    say("Nothing stopped me. That is a bug in Gamma 2.\n");
}
