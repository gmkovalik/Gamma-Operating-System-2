#include "board.h"
#include "../../kernel/proc.h"

#define HERE 1ull
#define TABLE 2ull
#define SMALL 2ull
#define KIND(i) ((u64)(i) << 2)
#define FROM_USER (1ull << 6)
#define READ_ONLY (1ull << 7)
#define SHARED (3ull << 8)
#define USED (1ull << 10)
#define ONE_SPACE (1ull << 11)
#define KERNEL_NO_RUN (1ull << 53)
#define USER_NO_RUN (1ull << 54)
#define ADDRESS 0x0000FFFFFFFFF000ull
#define ENTRIES 512
#define TOP 3
#define LARGE (2ull << 20)
#define HUGE (1ull << 30)
#define REACH (512 * HUGE)
#define FINE_ROOM (16ull << 20)

enum { DEVICE, FAST, MEMORY };

extern u8 kernel_start[], text_end[], read_end[], kernel_end[];

static u64 kernel_root, table_next, table_end, dma_next, dma_end;
static u8 *dma_free;

static void tlb_clear(void) { __asm__ volatile("dsb ish\n tlbi vmalle1\n dsb ish\n isb" ::: "memory"); }

void paging_use(uptr root) {
    __asm__ volatile("dsb ish\n msr ttbr0_el1, %0\n isb" :: "r"(root) : "memory");
    tlb_clear();
}
uptr paging_kernel(void) { return kernel_root; }
bool paging_ready(void) { return kernel_root != 0; }
void paging_device(u64 at) { (void)at; }
void paging_init(void) { klog("memory: protection is on, data cannot run"); }

static u64 *early_table(void) {
    if (table_next + PAGE > table_end) panic("There is not enough room for the page tables.");
    u64 *t = (u64 *)table_next;
    table_next += PAGE;
    memset(t, 0, PAGE);
    return t;
}

static int slot(u64 at, int level) { return (int)(at >> (12 + 9 * level)) & (ENTRIES - 1); }

static u64 *step(u64 *table, u64 at, int level) {
    u64 *e = &table[slot(at, level)];
    if (!(*e & HERE)) *e = (u64)early_table() | TABLE | HERE;
    else if (!(*e & TABLE)) {
        u64 *next = early_table(), size = 1ull << (12 + 9 * (level - 1));
        for (int i = 0; i < ENTRIES; i++) next[i] = (*e + i * size) | (level == 1 ? SMALL : 0);
        *e = (u64)next | TABLE | HERE;
    }
    return (u64 *)(*e & ADDRESS);
}

static void map(u64 from, u64 to, int kind, int flags, bool fine) {
    u64 bits = HERE | USED | KIND(kind) | USER_NO_RUN;
    if (kind != DEVICE) bits |= SHARED;
    if (!(flags & MAP_WRITE)) bits |= READ_ONLY;
    if (!(flags & MAP_RUN)) bits |= KERNEL_NO_RUN;
    while (from < to) {
        int level = fine ? 0 : !(from & (HUGE - 1)) && to - from >= HUGE ? 2 : !(from & (LARGE - 1)) && to - from >= LARGE ? 1 : 0;
        u64 *t = (u64 *)kernel_root;
        for (int l = TOP; l > level; l--) t = step(t, from, l);
        t[slot(from, level)] = from | bits | (level ? 0 : SMALL);
        from += 1ull << (12 + 9 * level);
    }
}

void memory_map(u64 tables, u64 tables_size, u64 dma, u64 dma_size, const span_t *ram, int nram) {
    table_next = tables;
    table_end = tables + tables_size;
    dma_next = dma;
    dma_end = dma + dma_size;
    kernel_root = (u64)early_table();
    map(0, REACH, DEVICE, MAP_WRITE, false);
    for (int i = 0; i < nram; i++) map(ram[i].from, ram[i].to, MEMORY, MAP_WRITE, false);
    map(dma, dma + dma_size, FAST, MAP_WRITE, false);
    u64 screen = boot.fb_addr & ~(u64)(PAGE - 1), size = (u64)boot.fb_pitch * boot.fb_h;
    map(screen, (boot.fb_addr + size + PAGE - 1) & ~(u64)(PAGE - 1), FAST, MAP_WRITE, false);
    map((u64)kernel_start, (u64)text_end, MEMORY, MAP_RUN, true);
    map((u64)text_end, (u64)read_end, MEMORY, 0, true);
    map((u64)read_end, (u64)kernel_end, MEMORY, MAP_WRITE, true);
    map(boot.heap_base, MIN(boot.heap_base + FINE_ROOM, boot.heap_base + boot.heap_size) & ~(u64)(PAGE - 1), MEMORY, MAP_WRITE, true);
    u64 *t = (u64 *)kernel_root;
    for (int level = TOP; level > 0; level--) t = step(t, 0, level);
    t[0] = 0;
    cpu_map_use(kernel_root);
}

void paging_guard(void *page) {
    u64 *t = (u64 *)kernel_root;
    for (int level = TOP; level > 0; level--) {
        u64 e = t[slot((u64)page, level)];
        if (!(e & TABLE)) panic("The page below the kernel's stack could not be protected.");
        t = (u64 *)(e & ADDRESS);
    }
    t[slot((u64)page, 0)] = 0;
    tlb_clear();
}

void *dma_alloc(usize n, usize align) {
    u64 at = (dma_next + align - 1) & ~(u64)(align - 1);
    if (at + n > dma_end) panic("There is no memory left for devices.");
    dma_next = (at + n + PAGE - 1) & ~(u64)(PAGE - 1);
    memset((void *)at, 0, n);
    return (void *)at;
}

u8 *dma_page(void) {
    u8 *p = dma_free;
    if (!p) return dma_next + PAGE > dma_end ? NULL : dma_alloc(PAGE, PAGE);
    dma_free = *(u8 **)p;
    memset(p, 0, PAGE);
    return p;
}

void dma_page_put(void *p) {
    *(u8 **)p = dma_free;
    dma_free = p;
}

void code_ready(void *page) {
    if (!page) return;
    u64 from = (u64)page & ~(u64)(PAGE - 1);
    for (u64 at = from; at < from + PAGE; at += 16) __asm__ volatile("dc cvau, %0" :: "r"(at));
    __asm__ volatile("dsb ish\n ic ialluis\n dsb ish\n isb" ::: "memory");
}

uptr space_new(void) {
    u64 *t = (u64 *)page_get();
    if (!t) return 0;
    memcpy(t, (void *)kernel_root, PAGE);
    t[slot(USER_LOW, TOP)] = 0;
    return (uptr)t;
}

static void drop(u64 *t, int level) {
    for (int i = 0; i < ENTRIES; i++) {
        if (!(t[i] & HERE)) continue;
        void *next = (void *)(t[i] & ADDRESS);
        if (level) drop(next, level - 1);
        else page_put(next);
    }
    page_put(t);
}

void space_free(uptr root) {
    u64 *t = (u64 *)root;
    if (!t) return;
    u64 users = t[slot(USER_LOW, TOP)];
    if (users & HERE) drop((u64 *)(users & ADDRESS), TOP - 1);
    page_put(t);
}

static u64 *find(uptr root, uptr at, bool add) {
    u64 *t = (u64 *)root;
    if (at < USER_LOW || at >= USER_HIGH) return NULL;
    for (int level = TOP; level > 0; level--) {
        u64 *e = &t[slot(at, level)];
        if (!(*e & HERE)) {
            u8 *next = add ? page_get() : NULL;
            if (!next) return NULL;
            *e = (u64)next | TABLE | HERE;
        }
        t = (u64 *)(*e & ADDRESS);
    }
    return &t[slot(at, 0)];
}

u8 *space_page(uptr root, uptr at) {
    u64 *e = find(root, at, false);
    return e && *e & HERE ? (u8 *)(*e & ADDRESS) + (at & (PAGE - 1)) : NULL;
}

bool space_writable(uptr root, uptr at) {
    u64 *e = find(root, at, false);
    return e && *e & HERE && !(*e & READ_ONLY);
}

u8 *space_add(uptr root, uptr at, int flags) {
    u64 *e = find(root, at, true);
    if (!e) return NULL;
    if (!(*e & HERE)) {
        u8 *page = page_get();
        if (!page) return NULL;
        *e = (u64)page | HERE | SMALL | USED | SHARED | KIND(MEMORY) | FROM_USER | ONE_SPACE | READ_ONLY | KERNEL_NO_RUN | USER_NO_RUN;
    }
    if (flags & MAP_WRITE) *e &= ~READ_ONLY;
    if (flags & MAP_RUN) *e &= ~USER_NO_RUN;
    return (u8 *)(*e & ADDRESS);
}
