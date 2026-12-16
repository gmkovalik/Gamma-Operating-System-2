#include "proc.h"
#include "usb.h"

#define P_HERE 1ull
#define P_WRITE 2ull
#define P_USER 4ull
#define P_LARGE 0x80ull
#define P_FAST_SMALL 0x80ull
#define P_FAST_LARGE 0x1000ull
#define P_NORUN (1ull << 63)
#define MSR_EFER 0xC0000080u
#define MSR_PAT 0x277
#define PAT_COMBINE 1ull
#define P_UNCACHED 0x18ull
#define DEVICE_SPAN (16ull << 20)

#if defined(__x86_64__)
typedef u64 entry_t;
#define LEVELS 4
#define BITS 9
#define LARGE (2ull << 20)
#define HUGE (1ull << 30)
#define ADDRESS 0x000FFFFFFFFFF000ull
#else
typedef u32 entry_t;
#define LEVELS 2
#define BITS 10
#define LARGE (4ull << 20)
#define ADDRESS 0xFFFFF000u
#endif
#define ENTRIES (1 << BITS)

static uptr kernel_root, firmware_root;
static bool no_run, can_combine;

static uptr read_root(void) { uptr v; __asm__ volatile("mov %%cr3, %0" : "=r"(v)); return v; }
void paging_use(uptr root) { __asm__ volatile("mov %0, %%cr3" :: "r"(root) : "memory"); }
uptr paging_kernel(void) { return kernel_root; }
bool paging_ready(void) { return kernel_root != 0; }
void paging_use_firmware(void) {
    if (!firmware_root) return;
    cpu_shield(false);
    door_root = 0;
    paging_use(firmware_root);
}

extern u8 door_start[], door_end[];

static int slot(uptr at, int level) { return (int)(at >> (12 + BITS * level)) & (ENTRIES - 1); }

static u8 *table_get(void) {
    u8 *p = page_get();
    if (!p && !kernel_root) panic("There is not enough memory for the page tables.");
    return p;
}

static entry_t *step(entry_t *table, uptr at, int level, entry_t flags) {
    entry_t *e = &table[slot(at, level)];
    if (!(*e & P_HERE)) {
        u8 *next = table_get();
        if (!next) return NULL;
        *e = (entry_t)(uptr)next | flags;
    }
    else if (*e & P_LARGE) {
        entry_t *next = (entry_t *)table_get();
        if (!next) return NULL;
        u64 size = 1ull << (12 + BITS * (level - 1));
        entry_t base = *e & ADDRESS & ~(entry_t)P_FAST_LARGE, keep = *e & ~(ADDRESS | P_LARGE);
        bool fast = *e & P_FAST_LARGE;
        for (int i = 0; i < ENTRIES; i++) next[i] = (entry_t)(base + i * size) | keep | (level > 1 ? P_LARGE | (fast ? P_FAST_LARGE : 0) : fast ? P_FAST_SMALL : 0);
        *e = (entry_t)(uptr)next | flags;
    }
    return (entry_t *)(uptr)(*e & ADDRESS);
}

static entry_t bits_for(int flags) {
    u64 b = P_HERE;
    if (flags & MAP_WRITE) b |= P_WRITE;
    if (!(flags & MAP_RUN) && no_run) b |= P_NORUN;
    return (entry_t)b;
}

static void map_small(u64 at, int flags) {
    entry_t *t = (entry_t *)kernel_root;
    for (int level = LEVELS - 1; level > 0; level--) t = step(t, (uptr)at, level, P_HERE | P_WRITE);
    t[slot((uptr)at, 0)] = (entry_t)at | bits_for(flags) | (flags & MAP_FAST && can_combine ? P_FAST_SMALL : 0);
}

static void map_at(u64 at, int level, int flags) {
    entry_t *t = (entry_t *)kernel_root;
    for (int l = LEVELS - 1; l > level; l--) t = step(t, (uptr)at, l, P_HERE | P_WRITE);
    t[slot((uptr)at, level)] = (entry_t)at | bits_for(flags) | P_LARGE | (flags & MAP_FAST && can_combine ? P_FAST_LARGE : 0);
}

static void map_range(u64 from, u64 to, int flags) {
    for (from &= ~(u64)(PAGE - 1); from < to;) {
        if (!(from & (LARGE - 1)) && to - from >= LARGE) { map_at(from, 1, flags); from += LARGE; }
        else { map_small(from, flags); from += PAGE; }
    }
}

void paging_guard(void *page) {
    if (!kernel_root) return;
    entry_t *t = (entry_t *)kernel_root;
    for (int level = LEVELS - 1; level > 0; level--) t = step(t, (uptr)page, level, P_HERE | P_WRITE);
    t[slot((uptr)page, 0)] = 0;
    paging_use(kernel_root);
}

void paging_device(u64 at) {
    if (!kernel_root || (uptr)at != at) return;
    u64 end = (at & ~(LARGE - 1)) + DEVICE_SPAN;
    for (at &= ~(LARGE - 1); at < end; at += LARGE) {
        entry_t *t = (entry_t *)kernel_root;
        for (int level = LEVELS - 1; level > 1 && !(t[slot((uptr)at, level)] & P_LARGE); level--) t = step(t, (uptr)at, level, P_HERE | P_WRITE);
        entry_t *e = &t[slot((uptr)at, 1)];
        if (LEVELS > 2 && (uptr)t == (uptr)(((entry_t *)kernel_root)[slot((uptr)at, LEVELS - 1)] & ADDRESS)) continue;
        if (!(*e & P_HERE)) *e = (entry_t)at | bits_for(MAP_WRITE) | P_LARGE | P_UNCACHED;
    }
}

static void combine_init(void) {
    u32 a, b, c, d;
    cpuid(1, &a, &b, &c, &d);
    if (!(d & (1u << 16))) return;
    msr_write(MSR_PAT, (msr_read(MSR_PAT) & ~(0xFFull << 32)) | PAT_COMBINE << 32);
    can_combine = true;
}

static void map_screen(void) {
    u64 size = (u64)boot.fb_pitch * boot.fb_h, from = boot.fb_addr & ~(LARGE - 1);
    map_range(from, (boot.fb_addr + size + LARGE - 1) & ~(LARGE - 1), MAP_WRITE | MAP_FAST);
}

#if defined(__x86_64__)
extern u8 __ImageBase[];
#define SECTION_RUN 0x20000000u
#define SECTION_WRITE 0x80000000u

static void map_image(void) {
    u8 *pe = __ImageBase + *(u32 *)(__ImageBase + 0x3C);
    int count = *(u16 *)(pe + 6);
    u8 *s = pe + 24 + *(u16 *)(pe + 20);
    map_range((uptr)__ImageBase, (uptr)__ImageBase + PAGE, 0);
    for (int i = 0; i < count; i++, s += 40) {
        u64 at = (uptr)__ImageBase + *(u32 *)(s + 12);
        u32 kind = *(u32 *)(s + 36);
        map_range(at, at + MAX(*(u32 *)(s + 8), *(u32 *)(s + 16)), (kind & SECTION_RUN ? MAP_RUN : 0) | (kind & SECTION_WRITE ? MAP_WRITE : 0));
    }
}

static bool supported(void) {
    u32 a, b, c, d;
    uptr cr4;
    __asm__ volatile("mov %%cr4, %0" : "=r"(cr4));
    if (cr4 & (1u << 12)) return false;
    cpuid(0x80000001, &a, &b, &c, &d);
    no_run = d & (1u << 20);
    if (no_run) msr_write(MSR_EFER, msr_read(MSR_EFER) | 1u << 11);
    return true;
}

static void map_everything(void) {
    u32 a, b, c, d;
    cpuid(0x80000001, &a, &b, &c, &d);
    bool huge = d & (1u << 26);
    cpuid(0x80000008, &a, &b, &c, &d);
    int bits = MIN((int)(a & 255), 46);
    u64 ram = (MAX(4ull << 30, boot.heap_base + boot.heap_size) + HUGE - 1) & ~(HUGE - 1);
    u64 top = huge ? 1ull << bits : MIN(1ull << bits, 512 * HUGE);
    for (u64 at = 0; at < top; at += HUGE) {
        if (at >= USER_LOW && at < USER_LOW + 512 * HUGE) continue;
        if (huge && at >= ram) map_at(at, 2, MAP_WRITE);
        else map_range(at, at + HUGE, MAP_WRITE);
    }
}
#else
extern u8 __text_start[], __read_end[];

static void map_image(void) { map_range((uptr)__text_start, (uptr)__read_end, MAP_RUN); }

static bool supported(void) {
    u32 a, b, c, d, cr4;
    cpuid(1, &a, &b, &c, &d);
    if (!(d & 8)) return false;
    __asm__ volatile("mov %%cr4, %0\n or $0x10, %0\n mov %0, %%cr4" : "=r"(cr4));
    return true;
}

static void map_everything(void) { for (u64 at = 0; at < 1ull << 32; at += LARGE) map_at(at, 1, MAP_WRITE); }
#endif

void paging_init(void) {
    if (!supported()) { klog("memory: this processor cannot protect memory the way Gamma needs; programs are off"); return; }
    firmware_root = sizeof(uptr) == 8 ? read_root() : 0;
    combine_init();
    uptr root = (uptr)table_get();
    kernel_root = root;
    map_everything();
    map_screen();
    map_image();
    map_small(0, 0);
    entry_t *t = (entry_t *)root;
    for (int level = LEVELS - 1; level > 0; level--) t = step(t, 0, level, P_HERE | P_WRITE);
    t[0] = 0;
    __asm__ volatile("wbinvd" ::: "memory");
    paging_use(root);
    cpu_fault_root(root);
    door_root = root;
    uptr cr0;
    __asm__ volatile("mov %%cr0, %0" : "=r"(cr0));
    cr0 |= 1u << 31 | 1u << 16;
    __asm__ volatile("mov %0, %%cr0" :: "r"(cr0) : "memory");
    cpu_shield(true);
    klog("memory: protection is on%s%s", no_run ? ", data cannot run" : "", can_combine ? ", fast screen writes" : "");
}

static bool door_map(entry_t *root, uptr from, uptr to, int flags) {
    for (uptr at = from; at < to; at += PAGE) {
        entry_t *t = root;
        for (int level = LEVELS - 1; level > 0 && t; level--) t = step(t, at, level, P_HERE | P_WRITE);
        if (!t) return false;
        t[slot(at, 0)] = (entry_t)at | bits_for(flags);
    }
    return true;
}

uptr space_new(void) {
    entry_t *t = (entry_t *)page_get();
    if (!t) return 0;
    uptr data, size;
    cpu_door(&data, &size);
    if (door_map(t, (uptr)door_start, (uptr)door_end, MAP_RUN) && door_map(t, (uptr)&user_frame & ~(uptr)(PAGE - 1), (uptr)(&user_frame + 1), MAP_WRITE) && door_map(t, data, data + size, MAP_WRITE)) return (uptr)t;
    space_free((uptr)t);
    return 0;
}

static void drop(entry_t *t, int level) {
    for (int i = 0; i < ENTRIES; i++) {
        if (!(t[i] & P_HERE)) continue;
        void *next = (void *)(uptr)(t[i] & ADDRESS);
        if (level) drop(next, level - 1);
        else if (t[i] & P_USER) page_put(next);
    }
    page_put(t);
}

void space_free(uptr root) { if (root) drop((entry_t *)root, LEVELS - 1); }

static entry_t *find(uptr root, uptr at, bool add) {
    entry_t *t = (entry_t *)root;
    if (at < USER_LOW || at >= USER_HIGH) return NULL;
    for (int level = LEVELS - 1; level > 0; level--) {
        if (!add && !(t[slot(at, level)] & P_HERE)) return NULL;
        t = step(t, at, level, P_HERE | P_WRITE | P_USER);
        if (!t) return NULL;
    }
    return &t[slot(at, 0)];
}

u8 *space_page(uptr root, uptr at) {
    entry_t *e = find(root, at, false);
    return e && *e & P_HERE ? (u8 *)(uptr)(*e & ADDRESS) + (at & (PAGE - 1)) : NULL;
}

bool space_writable(uptr root, uptr at) {
    entry_t *e = find(root, at, false);
    return e && *e & P_WRITE;
}

u8 *space_add(uptr root, uptr at, int flags) {
    entry_t *e = find(root, at, true);
    if (!e) return NULL;
    if (*e & P_HERE) {
        if (flags & MAP_WRITE) *e |= P_WRITE;
        if (flags & MAP_RUN) *e &= (entry_t)~P_NORUN;
        return (u8 *)(uptr)(*e & ADDRESS);
    }
    u8 *page = page_get();
    if (page) *e = (entry_t)(uptr)page | bits_for(flags) | P_USER;
    return page;
}
