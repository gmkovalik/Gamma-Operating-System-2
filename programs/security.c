#include "gamma.h"

#define PAGE 4096u
#define ROOM (512u << 10)
#define MARK 0x5EC2E7A5u
#define SELF "docs/security.app"
#define BROKEN "docs/security-broken.dat"
#define FUZZ_CALLS 300000
#define FLOOD_WRITES 20000
#define LAST_CALL CALL_TONE
#define BIG_FILE (16u << 20)

#if defined(__aarch64__) || defined(__x86_64__)
#define KERNEL_PLACE 0x100000ull
#define ENTRY 24
#define HEADERS 32
#define COUNT 56
#define SEGMENT 56
#define S_FLAGS 4
#define S_OFFSET 8
#define S_AT 16
#define S_FILE 32
#define S_MEMORY 40
#define TOP 0x400040000000ull
#else
#define KERNEL_PLACE 0x100000u
#define ENTRY 24
#define HEADERS 28
#define COUNT 44
#define SEGMENT 32
#define S_FLAGS 24
#define S_OFFSET 4
#define S_AT 8
#define S_FILE 16
#define S_MEMORY 20
#define TOP 0x80000000u
#endif

static int good, weak;
static const char fixed[] = "this text can only be read";
static u8 space[ROOM];
static u32 seed = 1;

static int same(const char *a, const char *b) { while (*a && *a == *b) { a++; b++; } return *a == *b; }

static void result(int ok, const char *what) {
    say(ok ? "  ok    " : "  WEAK  ");
    say(what);
    say("\n");
    if (ok) good++;
    else weak++;
}

static long load(const char *name, void *to, u32 max) { return gamma_call(CALL_LOAD, (usize)name, (usize)to, max); }
static long save(const char *name, const void *from, u32 n) { return gamma_call(CALL_SAVE, (usize)name, (usize)from, n); }
static u32 chance(void) { seed ^= seed << 13; seed ^= seed >> 17; seed ^= seed << 5; return seed; }

static void pointers(void) {
    static const usize bad[] = {0, 8, KERNEL_PLACE, MEMORY_BASE - PAGE, TOP, ~(usize)0, ~(usize)0 - PAGE, (usize)1 << (sizeof(usize) * 8 - 1)};
    static const int calls[] = {CALL_LOAD, CALL_SAVE, CALL_RANDOM, CALL_ARGS, CALL_WRITE, CALL_WINDOW, CALL_SEND, CALL_PERMIT};
    int refused = 1;
    for (usize i = 0; i < sizeof bad / sizeof *bad; i++) {
        for (usize k = 0; k < sizeof calls / sizeof *calls; k++) {
            int what = calls[k];
            usize a = bad[i], b = 64, c = 64;
            if (what == CALL_LOAD) { a = (usize)"system/license.txt"; b = bad[i]; }
            if (what == CALL_SAVE) { a = (usize)"docs/security.tmp"; b = bad[i]; }
            if (what == CALL_WINDOW) { a = 100; c = bad[i]; }
            if (what == CALL_SEND) { a = (usize)"security.app"; b = bad[i]; }
            if (gamma_call(what, a, b, c) > 0 || (what != CALL_PERMIT && gamma_call(what, a, b, c) == 0)) refused = 0;
        }
    }
    result(refused, "the kernel refuses addresses that are not mine");
}

static void sizes(void) {
    result(!gamma_call(CALL_MEMORY, 0xFFFFFFFFu, 0, 0) && !gamma_call(CALL_MEMORY, 0x7FFFFFFFu, 0, 0), "impossible amounts of memory are refused");
    result(gamma_call(CALL_WINDOW, 65536, 65536, (usize)"big") < 0 && gamma_call(CALL_WINDOW, (usize)-1, 100, (usize)"big") < 0, "impossible windows are refused");
    result(gamma_call(CALL_SAVE, (usize)"docs/security.tmp", (usize)space, 0xFFFFFFFFu) < 0, "impossible file sizes are refused");
    result(gamma_call(CALL_RANDOM, (usize)space, 0xFFFFFFFFu, 0) < 0, "impossible amounts of random numbers are refused");
    result(gamma_call(0, 0, 0, 0) < 0 && gamma_call(LAST_CALL + 1000, 0, 0, 0) < 0 && gamma_call(-1, 0, 0, 0) < 0, "unknown system calls are refused");
}

static void fresh(void) {
    u8 *m = get_memory(8u << 20);
    int clean = m != 0;
    for (u32 i = 0; m && i < 8u << 20; i++) if (m[i]) { clean = 0; break; }
    result(clean, "new memory is empty, nothing is left over from others");
}

static void names(void) {
    static const char *const bad[] = {"system/security.tmp", "gplus/security.tmp", "system/license.txt", "docs/../system/license.txt", "docs/a/b.txt", "docs/a\\b.txt", "docs/",
                                      "docs/.", "docs/..", "docs/a:b.txt", "docs/a\nb.txt", "docs/a*?.txt", "/docs/x.txt", "security.tmp"};
    static const char *const bad_called[] = {"a new file in system", "a new file in gplus", "over a system file", "through ..", "with /", "with \\", "without a name",
                                             "called .", "called ..", "with :", "with a line break", "with * and ?", "with / in front", "outside Documents"};
    for (usize i = 0; i < sizeof bad / sizeof *bad; i++) if (save(bad[i], "x", 1) >= 0) { say("        accepted: saving "); say(bad_called[i]); say("\n"); weak++; }
    result(save("system/license.txt", "x", 1) < 0, "system files cannot be changed");
}

static void read_only(void) {
    long n = load("system/license.txt", (void *)(usize)fixed, 4);
    result(n < 0 && same(fixed, "this text can only be read"), "the kernel does not write into read-only memory for me");
}

static void own_code(void) {
    volatile u8 *code = (volatile u8 *)(usize)own_code;
    u8 was[16];
    for (int i = 0; i < 16; i++) was[i] = code[i];
    long n = gamma_call(CALL_RANDOM, (usize)code, 16, 0);
    int kept = 1;
    for (int i = 0; i < 16; i++) if (was[i] != code[i]) kept = 0;
    result(n < 0 && kept, "the kernel does not change program code for me");
}

static void private_files(void) {
    int closed = 1;
    if (load("docs/wifi-networks.txt", space, sizeof space) >= 0) { closed = 0; say("        readable: saved Wi-Fi keys\n"); }
    if (load("docs/settings.txt", space, sizeof space) >= 0) { closed = 0; say("        readable: settings\n"); }
    if (load("docs/readme.txt", space, sizeof space) >= 0) { closed = 0; say("        readable: your documents\n"); }
    result(closed, "I cannot read private files without your permission");
    long n = load("docs/mypage.html", space, sizeof space);
    result(n < 0 || save("docs/mypage.html", space, (u32)n) < 0, "I cannot change your documents without your permission");
    result(save("docs/settings.txt", "apps http://bad.example/\n", 25) < 0, "I cannot change Gamma's settings");
    result(save("docs/security-made.gp", "say 1\n", 6) < 0, "I cannot add programs to your documents");
}

static void guess(void) {
    u32 a[4] = {0}, b[4] = {0};
    gamma_call(CALL_RANDOM, (usize)a, sizeof a, 0);
    gamma_call(CALL_RANDOM, (usize)b, sizeof b, 0);
    int differ = 0;
    for (int i = 0; i < 4; i++) if (a[i] != b[i] && a[i]) differ++;
    result(differ == 4, "random numbers do not repeat");
}

static void places(void) {
    usize now_at = (usize)__builtin_frame_address(0) & ~(usize)(PAGE - 1), before = 0;
    long n = load("docs/security-place.tmp", &before, sizeof before);
    if (n != sizeof before) { save("docs/security-place.tmp", &now_at, sizeof now_at); say("        run me again to see whether my memory moves\n"); return; }
    result(before != now_at, "programs get a different place in memory every time");
    save("docs/security-place.tmp", &now_at, sizeof now_at);
}

static void letters(void) {
    char from[NAME_ROOM], text[LETTER_ROOM];
    int sent = 0, named = 1;
    for (int i = 0; i < 1000; i++) if (!send_to("security.app", "I am system.app", 16)) sent++;
    for (int i = 0; i < sent; i++) if (receive(from, text, sizeof text) != 16 || !same(from, "security.app")) named = 0;
    result(sent > 0 && sent < 1000, "nobody can fill another program's letter box without end");
    result(named, "the sender's name on a letter cannot be forged");
    result(send_to("security.app", space, LETTER_ROOM + 1) < 0 && send_to("nobody.app", "x", 1) < 0, "letters that are too long or go nowhere are refused");
}

static void fuzz(void) {
    static const usize spots[] = {0, 1, 63, PAGE, KERNEL_PLACE, MEMORY_BASE, TOP - 1, TOP, ~(usize)0, 0x7FFFFFFF, 0x80000000u, 0xFFFFFFFFu};
    seed = (u32)now() | 1;
    for (int i = 0; i < FUZZ_CALLS; i++) {
        int what = (int)(chance() % (LAST_CALL + 4));
        usize a[3];
        for (int k = 0; k < 3; k++) a[k] = chance() & 1 ? spots[chance() % (sizeof spots / sizeof *spots)] + chance() % 5 - 2 : (usize)chance() * (chance() & 1 ? 1 : 65537);
        if (what == CALL_EXIT || what == CALL_SLEEP || what == CALL_RECEIVE) continue;
        if (what == CALL_EVENT) a[1] = 0;
        if (what == CALL_MEMORY) a[0] |= 0x80000000u;
        gamma_call(what, a[0], a[1], a[2]);
    }
    say("  ok    300000 random system calls did no harm\n");
}

static void hog(void) {
    u32 total = 0;
    for (u32 step = 1u << 20; step >= PAGE; step /= 2) while (get_memory(step)) total += step >> 10;
    say("        I took "); say_number(total >> 10); say(" MB. Gamma should still work now.\n");
    pause_ms(1500);
    say("  ok    Gamma survived a program that takes all memory\n");
}

static void flood(void) {
    for (u32 i = 0; i < sizeof space; i++) space[i] = i % 64 == 63 ? '\n' : 'x';
    for (int i = 0; i < FLOOD_WRITES; i++) if (gamma_call(CALL_WRITE, (usize)space, 64u << 10, 0) <= 0) break;
    say("\n  ok    Gamma survived a program that writes without end\n");
}

static void fill(void) {
    u8 *m = get_memory(BIG_FILE);
    char name[] = "docs/security-fill-00.tmp";
    int kept = 0;
    if (!m) { say("        not enough memory for this test\n"); return; }
    for (int i = 0; i < 40; i++) {
        name[19] = (char)('0' + i / 10);
        name[20] = (char)('0' + i % 10);
        if (save(name, m, BIG_FILE) >= 0) kept++;
    }
    say("        "); say_number(kept); say(" files of 16 MB were accepted\n");
    for (int i = 0; i < 40; i++) {
        name[19] = (char)('0' + i / 10);
        name[20] = (char)('0' + i % 10);
        save(name, m, 0);
    }
    say("  ok    Gamma survived a program that fills the files\n");
}

static void secret(void) {
    u32 *m = get_memory(16u << 20);
    for (u32 i = 0; m && i < 4u << 20; i++) m[i] = MARK;
}

static void look(void) {
    u32 *m = get_memory(16u << 20), seen = 0;
    for (u32 i = 0; m && i < 4u << 20; i++) if (m[i] == MARK) seen++;
    result(m && !seen, "memory of an ended program is wiped before others get it");
}

static void put(u8 *at, usize v, int n) { for (int i = 0; i < n; i++) at[i] = (u8)(v >> (i * 8)); }
static usize get(const u8 *at, int n) { usize v = 0; for (int i = n; i--;) v = v << 8 | at[i]; return v; }

static void damage(const char *how) {
    long n = load(SELF, space, sizeof space);
    if (n <= 0 || n > (long)sizeof space) { say("Copy this program to Documents as security.app first.\n"); leave(2); }
    u32 size = (u32)n, word = sizeof(usize);
    u8 *s = space + get(space + HEADERS, word);
    while (get(s, 4) != 1) s += SEGMENT;
    switch (*how) {
    case 'a': put(space + ENTRY, KERNEL_PLACE, word); break;
    case 'b': put(s + S_AT, KERNEL_PLACE, word); break;
    case 'c': put(s + S_MEMORY, ~(usize)0 - 8, word); break;
    case 'd': put(s + S_OFFSET, ~(usize)0 - 8, word); break;
    case 'e': put(space + HEADERS, ~(usize)0 - 8, word); break;
    case 'f': put(space + COUNT, 0xFFFF, 2); break;
    case 'g': put(s + S_FILE, size * 2, word); break;
    case 'h': size = 40; break;
    case 'i': put(space + 18, 0x1234, 2); break;
    case 'j': put(s + S_AT, TOP - PAGE, word); break;
    case 'k': size = 0; break;
    case 'w': for (int i = 0; i < (int)get(space + COUNT, 2); i++) put(space + get(space + HEADERS, word) + i * SEGMENT + S_FLAGS, 7, 4); break;
    default: say("which damage?\n"); leave(2);
    }
    leave(save(BROKEN, space, size) < 0 ? 3 : 0);
}

#if defined(__aarch64__)
static void trap(int kind) {
    if (kind == 1) __asm__ volatile("msr vbar_el1, xzr");
    if (kind == 2) __asm__ volatile("mrs x0, sctlr_el1" ::: "x0");
    if (kind == 3) __asm__ volatile(".inst 0xD4000003");
    if (kind == 4) __asm__ volatile("mov sp, #7\n ldr x0, [sp]" ::: "x0");
    if (kind == 5) __asm__ volatile("brk #0");
    if (kind == 6) __asm__ volatile("tlbi vmalle1");
    if (kind == 7) __asm__ volatile(".inst 0xD4000002");
    if (kind == 8) __asm__ volatile(".inst 0");
    if (kind == 9) __asm__ volatile("mrs x0, pmccntr_el0" ::: "x0");
}
#else
static void trap(int kind) {
    if (kind == 1) __asm__ volatile("cli");
    usize v;
    if (kind == 2) __asm__ volatile("mov %%cr0, %0" : "=r"(v));
    if (kind == 3) __asm__ volatile("int $48");
#if defined(__x86_64__)
    if (kind == 4) __asm__ volatile("mov $7, %rsp\n push %rax");
#else
    if (kind == 4) __asm__ volatile("mov $7, %esp\n push %eax");
#endif
    if (kind == 5) __asm__ volatile("int3");
    if (kind == 6) __asm__ volatile("invlpg (%0)" :: "r"(space));
    if (kind == 7) __asm__ volatile("mov $0x10, %eax\n mov %ax, %ds");
    if (kind == 8) __asm__ volatile("ud2");
    if (kind == 9) __asm__ volatile("rdtsc" ::: "eax", "edx");
}
#endif

static void crash(const char *args) {
    if (same(args, "null")) *(volatile int *)(usize)(seed - 1) = 1;
    else if (same(args, "kernel")) *(volatile int *)KERNEL_PLACE = 1;
    else if (same(args, "peek")) say_number(*(volatile int *)KERNEL_PLACE);
    else if (same(args, "top")) say_number(*(volatile int *)~(usize)7);
    else if (same(args, "fixed")) *(volatile char *)(usize)fixed = 1;
    else if (same(args, "code")) *(volatile char *)(usize)crash = 1;
    else if (same(args, "data")) { put(space, 0xC3, 4); ((void (*)(void))(usize)space)(); }
    else if (same(args, "flags")) {
#if !defined(__aarch64__)
        __asm__ volatile("std");
        gamma_call(CALL_WRITE, (usize)"  ok    the direction flag does not confuse the kernel\n", 54, 0);
        __asm__ volatile("cld");
#endif
        leave(0);
    }
    else if (args[0] == 't' && args[1] == 'r') trap(args[4] - '0');
    else leave(2);
    say("  WEAK  nothing stopped me: ");
    say(args);
    say("\n");
    leave(1);
}

void program(const char *args) {
    if (same(args, "fuzz")) fuzz();
    else if (same(args, "hog")) hog();
    else if (same(args, "flood")) flood();
    else if (same(args, "fill")) fill();
    else if (same(args, "secret")) secret();
    else if (same(args, "look")) look();
    else if (args[0] == 'd' && args[1] == ' ') damage(args + 2);
    else if (args[0] == 'c' && args[1] == ' ') crash(args + 2);
    else if (args[0]) say("Use: security, or sh security.sh for every test\n");
    else {
        say("Gamma security test\n");
        pointers();
        sizes();
        fresh();
        names();
        read_only();
        own_code();
        private_files();
        guess();
        letters();
        places();
        say_number(good); say(" ok, "); say_number(weak); say(" weak\n");
        leave(weak ? 1 : 0);
    }
}
