#pragma once

typedef unsigned char u8;
typedef unsigned short u16;
typedef unsigned int u32;
typedef unsigned long long u64;
typedef signed char i8;
typedef short i16;
typedef int i32;
typedef long long i64;
typedef __UINTPTR_TYPE__ uptr;
typedef __SIZE_TYPE__ usize;
typedef _Bool bool;
#define true 1
#define false 0
#define NULL ((void *)0)

#define GAMMA_NAME "Gamma 2"
#define GAMMA_VERSION "1.0"
#if __SIZEOF_POINTER__ == 8
#define GAMMA_BITS 64
#else
#define GAMMA_BITS 32
#endif

#define MIN(a, b) ((a) < (b) ? (a) : (b))
#define MAX(a, b) ((a) > (b) ? (a) : (b))
#define CLAMP(v, lo, hi) ((v) < (lo) ? (lo) : (v) > (hi) ? (hi) : (v))
#define ARRAY_LEN(a) ((int)(sizeof(a) / sizeof((a)[0])))

typedef struct {
    u64 fb_addr;
    u32 fb_w, fb_h, fb_pitch, fb_bpp;
    u8 r_pos, r_size, g_pos, g_size, b_pos, b_size;
    u64 heap_base, heap_size, total_mem;
    u64 tsc_per_ms;
    u32 mhz;
    const char *firmware;
    void *efi_rt;
    u64 acpi_rsdp;
} bootinfo_t;
extern bootinfo_t boot;

#if defined(__aarch64__)
void board_pci(void);
void board_disks(void);
void board_usb(void);
void board_net(void);
#else
static inline void board_pci(void) {}
static inline void board_disks(void) {}
static inline void board_usb(void) {}
static inline void board_net(void) {}
#endif

#if defined(__aarch64__)
#include "../arch/arm64/cpu.h"
#else
#define OLD_PORTS true
#define GAMMA_CPU (GAMMA_BITS == 64 ? "x86_64" : "i686")
static inline void outb(u16 p, u8 v) { __asm__ volatile("outb %0,%1" ::"a"(v), "Nd"(p)); }
static inline void outw(u16 p, u16 v) { __asm__ volatile("outw %0,%1" ::"a"(v), "Nd"(p)); }
static inline void outl(u16 p, u32 v) { __asm__ volatile("outl %0,%1" ::"a"(v), "Nd"(p)); }
static inline u8 inb(u16 p) { u8 v; __asm__ volatile("inb %1,%0" : "=a"(v) : "Nd"(p)); return v; }
static inline u16 inw(u16 p) { u16 v; __asm__ volatile("inw %1,%0" : "=a"(v) : "Nd"(p)); return v; }
static inline u32 inl(u16 p) { u32 v; __asm__ volatile("inl %1,%0" : "=a"(v) : "Nd"(p)); return v; }
static inline void io_wait(void) { outb(0x80, 0); }
static inline u64 rdtsc(void) { u32 lo, hi; __asm__ volatile("rdtsc" : "=a"(lo), "=d"(hi)); return ((u64)hi << 32) | lo; }
static inline void cli(void) { __asm__ volatile("cli"); }
static inline void sti(void) { __asm__ volatile("sti"); }
static inline void hlt(void) { __asm__ volatile("hlt"); }
static inline void cpu_relax(void) { __asm__ volatile("pause"); }
static inline void barrier(void) { __asm__ volatile("" ::: "memory"); }
static inline void fill32(u32 *p, u32 v, usize n) { __asm__ volatile("rep stosl" : "+D"(p), "+c"(n) : "a"(v) : "memory"); }
#endif

void *memset(void *d, int c, usize n);
void *memcpy(void *d, const void *s, usize n);
void *memmove(void *d, const void *s, usize n);
int memcmp(const void *a, const void *b, usize n);
usize strlen(const char *s);
int strcmp(const char *a, const char *b);
int strncmp(const char *a, const char *b, usize n);
int strcasecmp(const char *a, const char *b);
int strncasecmp(const char *a, const char *b, usize n);
void strlcpy(char *d, const char *s, usize n);
void strlcat(char *d, const char *s, usize n);
void *memchr(const void *p, int c, usize n);
char *strchr(const char *s, int c);
char *strrchr(const char *s, int c);
char *strstr(const char *h, const char *n);
char *strdup(const char *s);
char *strndup(const char *s, usize n);
usize strcspn(const char *s, const char *set);
int tolower(int c);
int toupper(int c);
int isspace(int c);
int isdigit(int c);
int isalpha(int c);
int isalnum(int c);
bool starts_with(const char *s, const char *p);
bool ends_with_ci(const char *s, const char *p);
i64 atoi64(const char *s);
int snprintf(char *buf, usize n, const char *fmt, ...);
int vsnprintf(char *buf, usize n, const char *fmt, __builtin_va_list ap);
u32 utf8_next(const char **s);
int utf8_prev_len(const char *start, const char *p);
int utf8_put(char *out, u32 cp);
void fmt_size(char *buf, usize n, u64 bytes);

void heap_init(u64 base, u64 size);
void *kmalloc(usize n);
void *kmalloc_try(usize n);
void *krealloc_try(void *p, usize n);
void *kcalloc(usize n);
void *krealloc(void *p, usize n);
void kfree(void *p);
u64 heap_used(void);
bool memory_spare(u64 n);
bool memory_left(u64 n);
u64 heap_total(void);

void cpu_init(void);
void cpu_idle(void);
void cpu_brand(char *out, int n);
extern volatile u64 timer_ticks;
extern bool timer_irq_ok;
void run_on_stack(u8 *top, void (*run)(void));
void power_off(void);
void power_reboot(void);
void stack_guard_new(void);
void panic(const char *msg);
void final_screen(const char *line1, const char *line2);

void time_init(void);
u64 time_measure(void);
u64 now_ms(void);
void sleep_ms(u32 ms);
typedef struct { int year, month, day, hour, min, sec; } datetime_t;
void rtc_read(datetime_t *dt);
void rtc_write(const datetime_t *dt);
u64 date_to_seconds(const datetime_t *d);
void date_from_seconds(u64 s, datetime_t *d);
#define RELEASE_YEAR 2026
bool clock_is_set(void);
void clock_from_net(void);
void clock_tick(void);

typedef void (*js_write_fn)(void *ctx, const char *text, bool error);
bool js_run_script(const char *src, const char *name, bool show_value, js_write_fn write, void *ctx, const bool *cancel);

typedef struct { int x, y, w, h; } rect_t;
typedef struct { u32 cp; i16 xoff, yoff; u8 w, h, adv; u32 off; } glyph_t;
typedef struct { int height, ascent, count; const glyph_t *g; const u8 *a; } font_t;
typedef struct { int w, h; const u8 *a; } mask_t;
typedef struct { int w, h; const u32 *px; } icon_t;

extern const font_t font_ui, font_bold, font_ital, font_mono, font_body, font_bodyb, font_bodyi,
    font_h1, font_h2, font_h3, font_big;
extern const mask_t logo_small, logo_mid, logo_big;
extern const icon_t ic_browser_32, ic_browser_16, ic_notes_32, ic_notes_16, ic_files_32, ic_files_16,
    ic_console_32, ic_console_16, ic_calc_32, ic_calc_16, ic_paint_32, ic_paint_16, ic_settings_32,
    ic_settings_16, ic_about_32, ic_about_16, ic_doc_32, ic_doc_16, ic_html_32, ic_html_16,
    ic_image_32, ic_image_16, ic_system_32, ic_system_16, ic_shredder_32, ic_shredder_16,
    ic_gplus_32, ic_gplus_16, ic_gpfolder_32, ic_gpfolder_16, ic_gpfile_32, ic_gpfile_16, ic_apps_32, ic_apps_16;
typedef struct { int w, h; const u8 *rle; } rlemask_t;
extern const rlemask_t art_logo, art_word;

#define C_BLACK 0x000000
#define C_WHITE 0xFFFFFF
#define C_INK 0x000000
#define C_PAPER 0xFFFFFF
#define C_FACE 0xCCCCCC
#define C_SHADOW 0x808080
#define C_DARK 0x404040
#define C_SEL 0x505050
#define C_TITLE 0x505050
#define C_TITLE_IN 0xA8A8A8
#define C_LOGO 0x1F4FA8

extern u32 *bb;
extern int scr_w, scr_h;
void gfx_init(void);
void gfx_set_clip(rect_t r);
rect_t gfx_get_clip(void);
void gfx_fill(int x, int y, int w, int h, u32 c);
void gfx_fill_blend(int x, int y, int w, int h, u32 c, int alpha);
void gfx_hline(int x, int y, int w, u32 c);
void gfx_vline(int x, int y, int h, u32 c);
void gfx_rect(int x, int y, int w, int h, u32 c);
void gfx_pixel(int x, int y, u32 c);
void gfx_line(int x0, int y0, int x1, int y1, u32 c);
void gfx_disc(int cx, int cy, int r, u32 c);
void gfx_bevel_out(int x, int y, int w, int h);
void gfx_bevel_in(int x, int y, int w, int h);
void gfx_bevel_thin_in(int x, int y, int w, int h);
void gfx_bevel_pressed(int x, int y, int w, int h);
void gfx_icon(const icon_t *ic, int x, int y);
void gfx_mask(const mask_t *m, int x, int y, u32 c);
void gfx_mask_scaled(const u8 *a, int aw, int ah, int x, int y, int w, int h, u32 c, int alpha);
u8 *rle_decode(const rlemask_t *m);
void splash_show(void);
void splash_step(const char *msg);
void wallpaper_init(void);
void wallpaper_gamma(void);
void wallpaper_brand(u32 ink, u32 shade);
void wallpaper_draw(rect_t r);
void wallpaper_preview(rect_t r);
const char *wallpaper_name(int i);
const char *wallpaper_current(void);
const char *wallpaper_set(const char *name);
void gfx_ring(int cx, int cy, int r, int thick, u32 c);
void gfx_disc_aa(int cx, int cy, int r, u32 c);
void gfx_blit(const u32 *src, int sw, int sx, int sy, int x, int y, int w, int h);
int gfx_text(const font_t *f, int x, int y, const char *s, u32 c);
int gfx_text_n(const font_t *f, int x, int y, const char *s, int n, u32 c);
int gfx_text_w(const font_t *f, const char *s);
int gfx_text_wn(const font_t *f, const char *s, int n);
int gfx_text_fit(const font_t *f, const char *s, int maxw);
void gfx_text_center(const font_t *f, int x, int y, int w, const char *s, u32 c);
void gfx_text_ellipsis(const font_t *f, int x, int y, int maxw, const char *s, u32 c);
const glyph_t *font_glyph(const font_t *f, u32 cp);
void gfx_present(rect_t r);
void gfx_set_cursor(int x, int y, int shape);
void gfx_move_cursor(int x, int y);
enum { CUR_ARROW, CUR_HAND, CUR_TEXT, CUR_SIZE, CUR_MOVE, CUR_NONE };

static inline rect_t R(int x, int y, int w, int h) { rect_t r = {x, y, w, h}; return r; }
static inline bool rect_has(rect_t r, int x, int y) { return x >= r.x && y >= r.y && x < r.x + r.w && y < r.y + r.h; }
static inline bool rect_empty(rect_t r) { return r.w <= 0 || r.h <= 0; }
rect_t rect_intersect(rect_t a, rect_t b);
rect_t rect_union(rect_t a, rect_t b);

enum {
    K_NONE = 0, K_ESC = 0x1B, K_BACKSPACE = 0x08, K_TAB = 0x09, K_ENTER = 0x0D,
    K_UP = 0x100, K_DOWN, K_LEFT, K_RIGHT, K_HOME, K_END, K_PGUP, K_PGDN, K_INSERT, K_DELETE,
    K_F1, K_F2, K_F3, K_F4, K_F5, K_F6, K_F7, K_F8, K_F9, K_F10, K_F11, K_F12, K_GAMMA
};
#define MOD_SHIFT 1
#define MOD_CTRL 2
#define MOD_ALT 4
typedef struct { int key; int mods; } key_t;
void input_init(void);
void input_poll(void);
extern int mouse_speed;
extern bool mouse_has_wheel;
void input_code(int code, bool extended, bool released);
void input_mouse(int dx, int dy, int buttons, int wheel);
void input_mouse_at(int x, int y, int buttons, int wheel);

enum { EV_DOWN, EV_UP, EV_MOVE, EV_DRAG, EV_DBL, EV_WHEEL, EV_LEAVE };
#define WF_FOLDED 1
#define WF_MAX 2
#define WF_FIXED 4

typedef struct window {
    int x, y, w, h;
    char title[80];
    int flags;
    int rx, ry, rw, rh;
    int min_w, min_h;
    const icon_t *icon;
    void *st;
    void (*paint)(struct window *w, rect_t c);
    void (*mouse)(struct window *w, int ev, int x, int y, int btn);
    void (*key)(struct window *w, key_t k);
    void (*tick)(struct window *w, u64 now);
    void (*close)(struct window *w);
    void (*stop)(struct window *w);
    int busy;
    bool closing, unsaved;
    int cursor;
    u32 timer_ms;
    u64 timer_next;
    void (*timer)(struct window *w);
} window_t;

#define TITLE_H 20
#define BORDER 4
#define BAR_H 30
window_t *wm_open(const char *title, const icon_t *icon, int w, int h);
void wm_close(window_t *w);
void wm_focus(window_t *w);
window_t *wm_focused(void);
rect_t wm_content(window_t *w);
void wm_invalidate(rect_t r);
void wm_invalidate_win(window_t *w);
void wm_set_title(window_t *w, const char *t);
void wm_init(void);
void wm_run(void);
void wm_mouse(int dx, int dy, int buttons, int wheel);
void wm_key(key_t k);
int wm_window_count(void);
struct window *wm_window(int i);
extern u32 desktop_color;
extern bool clock_seconds;
void wm_toast(const char *msg);
void wm_rest(void);
void wm_turn_off(void);
void wm_restart(void);
void wm_leave(void);
void wm_enter(void);
void wm_ask_power(void);
void wm_begin_file_drag(const char *path, const icon_t *ic);
void shortcut_add(const char *target);
void shortcut_remove(const char *target);
bool shortcut_exists(const char *target);
const icon_t *file_icon(const char *name, bool big);
bool app_title(const char *name, char *out, int size);
bool app_open(const char *name);
void wm_pump(bool may_sleep);
bool wm_alive(window_t *w);
void wm_close_later(window_t *w);
void wm_popup(window_t *owner, int x, int y, const char *const *labels, int n, void (*cb)(int i, void *ctx), void *ctx);
int wm_mouse_x(void);
int wm_mouse_y(void);

typedef struct {
    const char *title, *question, *line1, *line2, *yes;
    window_t *about;
    void (*then)(window_t *about);
    void (*answer)(void *ctx, bool yes);
    void *ctx;
} question_t;
void ask_first(const question_t *ask);
void ask_discard(window_t *w, void (*then)(window_t *w));

void ui_button(rect_t r, const char *label, bool pressed, bool enabled);
void ui_field(rect_t r);
void ui_scrollbar(rect_t r, int total, int visible, int pos);
int ui_scroll_hit(rect_t r, int total, int visible, int pos, int y, int *drag_off);
int ui_scroll_from_thumb(rect_t r, int total, int visible, int y, int drag_off);
void ui_check(rect_t r, const char *label, bool on);
void ui_arrow(int cx, int cy, int dir, u32 c);

typedef struct {
    char buf[256];
    int len, cur, scroll, sel_all;
} lineedit_t;
void le_set(lineedit_t *e, const char *s);
bool le_key(lineedit_t *e, key_t k);
void le_draw(lineedit_t *e, rect_t r, const font_t *f, bool focus, bool caret_on);
void le_click(lineedit_t *e, rect_t r, const font_t *f, int x);

#define FS_DOCS 0
#define FS_SYSTEM 1
#define FS_GPLUS 2
typedef struct {
    char name[64];
    int folder;
    char *data;
    u32 size, cap;
    bool used, readonly;
} file_t;
#define FS_MAX 512
extern file_t fs_files[FS_MAX];
void fs_init(void);
file_t *fs_find(const char *path);
bool fs_private(const char *path);
bool fs_runs(const char *path);
file_t *fs_write(const char *path, const char *data, u32 size);
bool fs_delete(const char *path);
void fs_path(file_t *f, char *out, int n);
typedef struct { const char *path; const u8 *data; u32 size; } program_t;
extern const program_t programs[];
const char *fs_error(void);
bool setting_get(const char *key, char *out, int size);
bool setting_set(const char *key, const char *value);

void app_browser(const char *url);
void app_notes(const char *path);
void app_files(int folder);
void app_shredder_drop(const char *path);
void app_console(void);
void app_calc(void);
void app_paint(void);
void app_settings(void);
void app_about(void);
void app_store(void);
void open_path(const char *path);
void app_gplus(const char *path);
void gp_run_file(const char *path);
void gfx_target(u32 *buf, int w, int h);
extern bool caret_visible;

void klog(const char *fmt, ...);
u32 klog_lines(void);
const char *klog_text(void);
#ifdef SERIAL_LOG
void serial_text(const char *s);
#else
static inline void serial_text(const char *s) { (void)s; }
#endif

#if !defined(__aarch64__)
static inline u32 mmio_r32(u64 a) { return *(volatile u32 *)(uptr)a; }
static inline void mmio_w32(u64 a, u32 v) { *(volatile u32 *)(uptr)a = v; }
static inline u16 mmio_r16(u64 a) { return *(volatile u16 *)(uptr)a; }
static inline u8 mmio_r8(u64 a) { return *(volatile u8 *)(uptr)a; }
static inline void mmio_w8(u64 a, u8 v) { *(volatile u8 *)(uptr)a = v; }
static inline void mmio_w16(u64 a, u16 v) { *(volatile u16 *)(uptr)a = v; }
#endif
static inline u64 mmio_r64(u64 a) { return (u64)mmio_r32(a) | ((u64)mmio_r32(a + 4) << 32); }
static inline void mmio_w64(u64 a, u64 v) { mmio_w32(a, (u32)v); mmio_w32(a + 4, (u32)(v >> 32)); }
static inline u64 phys(const void *p) { return (u64)(uptr)p; }
void *kmalloc_aligned(usize n, usize align);

#define PAGE 4096u
u8 *page_get(void);
void page_put(void *p);
#if defined(__aarch64__)
u8 *dma_page(void);
void dma_page_put(void *p);
void *dma_alloc(usize n, usize align);
#else
static inline u8 *dma_page(void) { return page_get(); }
static inline void dma_page_put(void *p) { page_put(p); }
static inline void *dma_alloc(usize n, usize align) { return kmalloc_aligned(n, align); }
#endif

typedef struct { u8 bus, dev, fn, cls, sub, prog; u16 vendor, device; const char *works, *needs_file; } pci_dev_t;
#define PCI_MAX 64
extern pci_dev_t pci_devs[PCI_MAX];
extern int pci_count;
void pci_init(void);
void paging_device(u64 at);
u32 pci_read(int bus, int dev, int fn, int off);
void pci_write(int bus, int dev, int fn, int off, u32 v);
u32 pci_cfg(pci_dev_t *d, int off);
void pci_cfg_write(pci_dev_t *d, int off, u32 v);
u64 pci_bar_mem(pci_dev_t *d, int i);
u16 pci_bar_io(pci_dev_t *d, int i);
void pci_enable(pci_dev_t *d);
pci_dev_t *pci_find_class(int cls, int sub, int prog, int nth);
const char *pci_class_name(pci_dev_t *d);

typedef struct disk {
    char name[16];
    char model[41];
    u64 sectors;
    bool removable;
    u32 serial;
    void *drv;
    bool (*read)(struct disk *d, u64 lba, u32 n, void *buf);
    bool (*write)(struct disk *d, u64 lba, u32 n, const void *buf);
} disk_t;
typedef struct {
    disk_t *disk;
    u64 start, count;
    char kind[24];
    int index;
} part_t;
#define DISK_MAX 8
#define PART_MAX 32
extern disk_t disks[DISK_MAX];
extern int ndisks;
extern part_t parts[PART_MAX];
extern int nparts;
void disk_init(void);
disk_t *disk_add(void);
void disk_remove(disk_t *d);
void disk_forget_parts(disk_t *d);
void disk_renew(disk_t *d);
void disk_scan_parts(disk_t *d);
bool disk_read(disk_t *d, u64 lba, u32 n, void *buf);
bool disk_write(disk_t *d, u64 lba, u32 n, const void *buf);

void storage_init(void);
void storage_disk_new(disk_t *d);
void storage_disk_gone(disk_t *d);
bool storage_ready(void);
bool storage_save(const char *name, const char *data, u32 size);
bool storage_remove(const char *name);
char *storage_note_read(const char *name, u32 *size);
bool storage_note_write(const char *name, const char *data, u32 size);
bool storage_open(const char *place);
void storage_shut(void);
int storage_rewrite(void);
bool storage_empty(const char *place);
const char *storage_use(int part);
const char *storage_label(int part);
void *storage_volume(int part);
extern char storage_where[64];

typedef struct nic {
    char name[16], model[48];
    u8 mac[6];
    void *drv;
    bool (*send)(struct nic *n, const void *frame, int len);
    int (*recv)(struct nic *n, void *buf, int max);
    bool (*link)(struct nic *n);
} nic_t;
#define NIC_MAX 4
extern nic_t nics[NIC_MAX];
extern int nnics;
void nic_init(void);
nic_t *nic_add(void);
typedef struct { u32 ip, mask, gw, dns; bool link; char ifname[16]; u32 rx_packets, tx_packets, rx_damaged; } netcfg_t;
extern netcfg_t net;
void net_init(void);
void net_poll(void);
const char *mouse_kind(void);
nic_t *net_nic(void);
void net_choose(nic_t *n);
void net_dhcp_start(void);
void ip_str(u32 ip, char *out);
bool ip_parse(const char *s, u32 *ip);
bool net_resolve(const char *host, u32 *ip);
int net_ping(u32 ip, int timeout_ms);
int tcp_open(u32 ip, u16 port, int timeout_ms);
int tcp_write(int id, const void *data, int len);
int tcp_read(int id, void *buf, int max);
void tcp_close(int id);

#define URL_MAX 2048
typedef struct { bool secure; char host[256]; u16 port; const char *path; } url_t;
bool url_split(const char *url, url_t *out);
void url_join(const char *base, const char *link, char *out, int n);

typedef struct { const char *method, *url, *type, *body, *headers, *from; int len; bool no_cookies, opens_page, any_date; const bool *cancel; } http_ask_t;
typedef struct { int status; char *body; int len; char type[96], allow[256], date[40]; char url[URL_MAX]; char err[256]; } http_reply_t;
int http_fetch(const http_ask_t *ask, http_reply_t *reply);
int http_get(const char *url, char **body, int *blen, char *err, int errn, char *final_url, int fun, const bool *cancel);
void cookie_set(const url_t *site, const char *line, bool from_script);
enum { FROM_HERE, FROM_LINK, FROM_ELSEWHERE };
void cookies_forget(void);
int cookie_reach(const http_ask_t *ask, const url_t *to);
void cookie_get(const url_t *site, bool for_script, int reach, char *out, int n);

u8 *inflate_raw(const u8 *in, int inlen, int limit, int *outlen);
u8 *inflate_zlib(const u8 *in, int inlen, int limit, int *outlen);
u8 *inflate_gzip(const u8 *in, int inlen, int limit, int *outlen);
