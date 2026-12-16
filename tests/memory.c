#include "../kernel/gamma.h"
int printf(const char *f, ...);
void *malloc(unsigned long long n);
void exit(int code);
#include "../kernel/mem.c"
void klog(const char *f, ...) { (void)f; }
void panic(const char *m) { printf("PANIC: %s\n", m); exit(99); }

#define SLOTS 20000
static u8 *held[SLOTS];
static u32 length[SLOTS];

int main(void) {
    u32 seed = 1, bad = 0;
    heap_init((u64)(uptr)malloc(64 << 20) + 5, (64 << 20) - 5);
    for (int i = 0; i < 4000000; i++) {
        seed = seed * 1103515245 + 12345;
        int k = (seed >> 8) % SLOTS;
        if (held[k]) {
            for (u32 j = 0; j < length[k]; j += 1 + length[k] / 8) if (held[k][j] != (u8)k) bad++;
            if (length[k] && held[k][length[k] - 1] != (u8)k) bad++;
            if (seed & 0x80) { kfree(held[k]); held[k] = NULL; continue; }
        }
        u32 n = (seed >> 24) < 4 ? (seed >> 4) % 200000 : (seed >> 16) % 300;
        if (!(seed & 0xFF000)) { u32 big = seed >> 6; bool promised = memory_spare(big); void *q = kmalloc_try(big); if (promised && !q) bad++; kfree(q); }
        u8 *p = krealloc_try(held[k], n);
        if (!p) continue;
        if ((uptr)p & 15) bad++;
        held[k] = p;
        length[k] = n;
        memset(p, k, n);
    }
    for (int i = 0; i < SLOTS; i++) kfree(held[i]);
    int pieces = 0;
    for (int i = 0; i < BINS; i++) for (block_t *b = bins[i]; b; b = b->next) pieces++;
    bool good = !bad && !used && pieces == 1;
    printf("%d damaged, %d bytes lost, %d free pieces: %s\n", bad, (int)used, pieces, good ? "ok" : "FAIL");
    return !good;
}
