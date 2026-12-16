#include "../kernel/wifi.h"
#include "../kernel/wpa.h"
#define API __declspec(dllexport)
int vsnprintf(char *, usize, const char *, __builtin_va_list);
typedef u32 (*read_t)(u32 a, int size);
typedef void (*write_t)(u32 a, u32 v, int size);
typedef void (*say_t)(const char *s);
static read_t reader; static write_t writer; static say_t sayer;
static u64 clock_us;
static u8 *arena; static usize used, room;
u32 card_r32(u64 a) { clock_us += 2; return reader(a, 4); }
void card_w32(u64 a, u32 v) { clock_us += 1; writer(a, v, 4); }
u16 card_r16(u64 a) { return reader(a, 2); }
void card_w16(u64 a, u16 v) { writer(a, v, 2); }
u8 card_r8(u64 a) { return reader(a, 1); }
void card_w8(u64 a, u8 v) { writer(a, v, 1); }
u64 now_ms(void) { clock_us += 5; return clock_us / 1000; }
void sleep_ms(u32 ms) { clock_us += ms * 1000; }
void klog(const char *f, ...) { char b[400]; __builtin_va_list a; __builtin_va_start(a, f); vsnprintf(b, sizeof b, f, a); sayer(b); }
void *kmalloc_aligned(usize n, usize al) { used = (used + al - 1) & ~(al - 1); void *p = arena + used; used += n; return used > room ? NULL : memset(p, 0, n); }
void *kmalloc_try(usize n) { return kmalloc_aligned(n, 4); }
void *kmalloc(usize n) { return kmalloc_aligned(n, 16); }
void *krealloc(void *p, usize n) { void *q = kmalloc(n); memcpy(q, p, n); return q; }
void kfree(void *p) {}
static file_t files[4];
file_t *fs_find(const char *p) { for (int i = 0; i < 4; i++) if (files[i].used && !strcmp(files[i].name, p)) return &files[i]; return NULL; }
file_t *fs_write(const char *p, const char *d, u32 n) { file_t *f = fs_find(p); for (int i = 0; !f && i < 4; i++) if (!files[i].used) f = &files[i]; strlcpy(f->name, p, 64); f->used = true; f->data = kmalloc(n + 1); memcpy(f->data, d, n); f->size = n; return f; }
const char *fs_error(void) { return "?"; }
nic_t nics[NIC_MAX]; int nnics;
nic_t *nic_add(void) { return &nics[nnics++]; }
static u32 config[64];
u32 pci_cfg(pci_dev_t *d, int o) { return config[o / 4]; }
void pci_cfg_write(pci_dev_t *d, int o, u32 v) { config[o / 4] = v; }
u64 pci_bar_mem(pci_dev_t *d, int i) { return 0x1000000; }
void pci_enable(pci_dev_t *d) {}
void b44_init(pci_dev_t *p);
API u32 t_config(int o) { return config[o / 4]; }
API void t_setup(read_t r, write_t w, say_t s, void *memory, usize n) { reader = r; writer = w; sayer = s; arena = memory; room = n; }
API void t_start(int device) { static pci_dev_t p; p.device = device; if (device > 0x4300) b44_init(&p); else ipw_start(&p); }
API void t_file(const char *name, const char *d, u32 n) { fs_write(name, d, n); }
API const char *t_read(const char *name) { file_t *f = fs_find(name); return f ? f->data : ""; }
API void t_poll(int ms) { clock_us += ms * 1000; wifi_poll(); }
API int t_send(int i, const void *f, int n) { return nics[i].send(&nics[i], f, n); }
API int t_recv(int i, void *f, int n) { return nics[i].recv(&nics[i], f, n); }
API int t_link(int i) { return nics[i].link(&nics[i]); }
API void t_mac(int i, u8 *m) { memcpy(m, nics[i].mac, 6); }
API const char *t_join(const char *s, const char *p) { return wifi_join(s, p); }
API void t_leave(void) { wifi_leave(); }
API const char *t_status(void) { return wifi_status(); }
API const char *t_search(void) { return wifi_search(); }
API int t_net(int i, char *name, int *signal, int *lock) { const wifi_net_t *l; int n = wifi_networks(&l); if (i < n) { strlcpy(name, l[i].ssid, 33); *signal = l[i].signal; *lock = l[i].lock; } return n; }
API void t_password(const char *p, const char *s, u8 *out) { wpa_password(p, s, strlen(s), out); }
API void t_sha1(const void *d, int n, u8 *out) { sha1(d, n, out); }
API int t_unwrap(const u8 *k, const u8 *in, int n, u8 *out) { return aes_unwrap(k, in, n, out); }
API int t_seal(const u8 *key, u64 count, const u8 *h, const u8 *in, int n, u8 *out) { static wpa_t w; aesgcm_init(&w.pair.aes, key, 16); w.sent = count - 1; return ccmp_seal(&w, h, in, n, out); }
