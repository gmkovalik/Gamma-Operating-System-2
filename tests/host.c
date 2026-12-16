#include "host.h"
int test_failures;
static u64 fake_time = 1;
bootinfo_t boot;
__attribute__((weak)) u64 heap_total(void) { return 1u << 30; }
bool memory_left(u64 n) { (void)n; return true; }
bool memory_spare(u64 n) { (void)n; return true; }
void *kmalloc_try(usize n) { return malloc(n ? n : 1); }
void *krealloc_try(void *p, usize n) { return realloc(p, n); }
void *kmalloc(usize n) { void *p = malloc(n ? n : 1); if (!p) panic("memory"); return p; }
void *krealloc(void *p, usize n) { return realloc(p, n); }
void *kcalloc(usize n) { void *p = kmalloc(n); memset(p, 0, n); return p; }
void kfree(void *p) { free(p); }
void panic(const char *m) { printf("PANIC: %s\n", m); exit(99); }
u64 now_ms(void) { return fake_time++; }
void rtc_read(datetime_t *d) { *d = (datetime_t){2026, 12, 14, 12, 0, 0}; }
void klog(const char *f, ...) { (void)f; }
void wm_pump(bool s) { (void)s; }
const program_t programs[] = {{0}};
