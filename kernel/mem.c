#include "gamma.h"

#define ALIGN 16
#define BINS 64
#define SPLITS 4
#define SMALLEST 48
#define IN_USE 1u
#define MARK 0x47414D41u
#define POOL_PAGES 64
#define RESERVE (32u << 20)
#define TRIES 32

typedef struct block {
    usize size;
    usize before;
    u32 mark, state;
    usize unused;
    struct block *next, *prev;
} block_t;

#define HEADER (sizeof(usize) * 3 + 8 <= 32 ? 32 : 48)

static block_t *bins[BINS];
static u64 filled;
static u8 *heap_start, *heap_end;
static u64 total, used;

static int bin_of(usize size) {
    int top = 63 - __builtin_clzll((u64)size);
    int split = (size >> (top - 2)) & (SPLITS - 1);
    return MIN((top - 5) * SPLITS + split, BINS - 1);
}

static block_t *after(block_t *b) { return (block_t *)((u8 *)b + b->size); }

static void put(block_t *b) {
    int i = bin_of(b->size);
    b->state = 0;
    b->prev = NULL;
    b->next = bins[i];
    if (b->next) b->next->prev = b;
    bins[i] = b;
    filled |= 1ull << i;
}

static void take(block_t *b) {
    int i = bin_of(b->size);
    if (b->prev) b->prev->next = b->next;
    else bins[i] = b->next;
    if (b->next) b->next->prev = b->prev;
    if (!bins[i]) filled &= ~(1ull << i);
}

static void resize(block_t *b, usize size) {
    b->size = size;
    if ((u8 *)after(b) < heap_end) after(b)->before = size;
}

void heap_init(u64 base, u64 size) {
    uptr start = ((uptr)base + ALIGN - 1) & ~(uptr)(ALIGN - 1);
    size = (size - (start - (uptr)base)) & ~(u64)(ALIGN - 1);
    heap_start = (u8 *)start;
    heap_end = heap_start + (usize)size;
    block_t *b = (block_t *)start;
    b->before = 0;
    b->mark = MARK;
    b->size = (usize)size;
    put(b);
    total = size;
    used = 0;
}

static block_t *find(usize need) {
    int i = bin_of(need), tries = 0;
    u64 larger = i + 1 < BINS ? filled >> (i + 1) << (i + 1) : 0;
    for (block_t *b = bins[i]; b && (!larger || tries++ < TRIES); b = b->next) if (b->size >= need) return b;
    return larger ? bins[__builtin_ctzll(larger)] : NULL;
}

static usize size_of(usize n) { return MAX((n + HEADER + ALIGN - 1) & ~(usize)(ALIGN - 1), (usize)SMALLEST); }

void *kmalloc_try(usize n) {
    if (n > total) return NULL;
    usize need = size_of(n);
    block_t *b = find(need);
    if (!b) return NULL;
    take(b);
    if (b->size - need >= SMALLEST + HEADER) {
        usize rest = b->size - need;
        resize(b, need);
        block_t *free = after(b);
        free->mark = MARK;
        resize(free, rest);
        put(free);
    }
    b->state = IN_USE;
    used += b->size;
    return (u8 *)b + HEADER;
}

static void out_of_memory(usize n) {
    klog("memory: %u KB were asked for, %u of %u KB are in use", (u32)(n >> 10), (u32)(used >> 10), (u32)(total >> 10));
    panic("Out of memory");
}

void *kmalloc(usize n) {
    void *p = kmalloc_try(n);
    if (!p) out_of_memory(n);
    return p;
}

void *kcalloc(usize n) {
    void *p = kmalloc(n);
    memset(p, 0, n);
    return p;
}

static block_t *block_of(void *p) {
    block_t *b = (block_t *)((u8 *)p - HEADER);
    if ((u8 *)b < heap_start || (u8 *)b >= heap_end || b->mark != MARK || b->state != IN_USE)
        panic("Damaged memory: a program wrote outside its own space, or freed it twice");
    return b;
}

void kfree(void *p) {
    if (!p) return;
    block_t *b = block_of(p);
    used -= b->size;
    block_t *next = after(b);
    if ((u8 *)next < heap_end && next->state != IN_USE) {
        take(next);
        next->mark = 0;
        b->size += next->size;
    }
    if (b->before) {
        block_t *prev = (block_t *)((u8 *)b - b->before);
        if (prev->state != IN_USE) {
            take(prev);
            b->mark = 0;
            prev->size += b->size;
            b = prev;
        }
    }
    resize(b, b->size);
    put(b);
}

void *krealloc_try(void *p, usize n) {
    if (!p) return kmalloc_try(n);
    usize have = block_of(p)->size - HEADER;
    if (have >= n) return p;
    void *q = kmalloc_try(n);
    if (!q) return NULL;
    memcpy(q, p, have);
    kfree(p);
    return q;
}

void *krealloc(void *p, usize n) {
    void *q = krealloc_try(p, n);
    if (!q) out_of_memory(n);
    return q;
}

bool memory_left(u64 n) { return used + n + MIN(total / 8, (u64)RESERVE) <= total; }
bool memory_spare(u64 n) { return memory_left(n) && (!n || find(size_of((usize)n))); }
u64 heap_used(void) { return used; }
u64 heap_total(void) { return total; }

void *kmalloc_aligned(usize n, usize align) {
    u8 *p = kmalloc(n + align);
    uptr a = ((uptr)p + align - 1) & ~(uptr)(align - 1);
    memset((void *)a, 0, n);
    return (void *)a;
}

typedef struct free_page { struct free_page *next; } free_page_t;
typedef struct chunk { struct chunk *next; u8 *raw, *first; free_page_t *pages; int left; } chunk_t;

static chunk_t *chunks, *recent;

static void chunk_drop(chunk_t *c) {
    chunk_t **at = &chunks;
    while (*at != c) at = &(*at)->next;
    *at = c->next;
    recent = chunks;
    kfree(c->raw);
    kfree(c);
}

static chunk_t *chunk_new(void) {
    chunk_t *c = kmalloc_try(sizeof *c);
    u8 *raw = c ? kmalloc_try((POOL_PAGES + 1) * PAGE) : NULL;
    if (!raw) { kfree(c); return NULL; }
    *c = (chunk_t){.next = chunks, .raw = raw, .first = (u8 *)(((uptr)raw + PAGE - 1) & ~(uptr)(PAGE - 1)), .left = POOL_PAGES};
    for (int i = 0; i < POOL_PAGES; i++) {
        free_page_t *f = (free_page_t *)(c->first + i * PAGE);
        f->next = c->pages;
        c->pages = f;
    }
    return chunks = c;
}

u8 *page_get(void) {
    chunk_t *c = recent;
    if (!c || !c->left) for (c = chunks; c && !c->left; c = c->next) {}
    if (!c) c = chunk_new();
    if (!c) return NULL;
    recent = c;
    free_page_t *f = c->pages;
    c->pages = f->next;
    c->left--;
    memset(f, 0, PAGE);
    return (u8 *)f;
}

static bool in_chunk(const chunk_t *c, const void *p) { return (const u8 *)p >= c->first && (const u8 *)p < c->first + POOL_PAGES * PAGE; }

void page_put(void *p) {
    chunk_t *c = recent;
    if (!c || !in_chunk(c, p)) for (c = chunks; c && !in_chunk(c, p); c = c->next) {}
    if (!c) panic("Damaged memory: a page was given back that was never taken");
    free_page_t *f = p;
    f->next = c->pages;
    c->pages = f;
    recent = c;
    if (++c->left == POOL_PAGES) chunk_drop(c);
}
