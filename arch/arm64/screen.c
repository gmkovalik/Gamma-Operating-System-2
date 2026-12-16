#include "board.h"

#define CONFIG_DATA 0
#define CONFIG_SELECT 8
#define CONFIG_DMA 16
#define CONFIG_FILES 0x19
#define CONFIG_WRITE 0x18u
#define FILE_NAME 56
#define FORMAT_XRGB 0x34325258u
#define BYTES 4
#define USUAL_W 1280
#define USUAL_H 800
#define PLAIN_W 1024
#define PLAIN_H 768
#define PI_W 1920
#define PI_H 1080
#define WIDEST 1920
#define TALLEST 1200
#define NARROWEST 800
#define SHORTEST 600

#define TAG_SIZE_NOW 0x00040003
#define TAG_REAL_SIZE 0x00048003
#define TAG_SIZE 0x00048004
#define TAG_DEPTH 0x00048005
#define TAG_ORDER 0x00048006
#define TAG_SCREEN 0x00040001
#define TAG_PITCH 0x00040008
#define TAG_ADDRESS 0x00010003
#define ORDER_BGR 0
#define ORDER_RGB 1
#define BUS_MASK 0x3FFFFFFFu
#define BUS_DIRECT 0xC0000000u
#define ANSWERED 0x80000000u
#define CHANNEL 8
#define MAIL_READ 0x00
#define MAIL_STATE 0x18
#define MAIL_WRITE 0x20
#define MAIL_FULL 0x80000000u
#define MAIL_EMPTY 0x40000000u
#define MAIL_TICKS 2
#define LETTER 64

static void clean(const void *p, usize n) {
    for (u64 at = (u64)p & ~15ull; at < (u64)p + n; at += 16) __asm__ volatile("dc civac, %0" :: "r"(at));
    barrier();
}

static bool mail_wait(u32 bit) {
    u64 end = rdtsc() + boot.tsc_per_ms * 1000 * MAIL_TICKS;
    while (mmio_r32(board.mailbox + MAIL_STATE) & bit) if (rdtsc() > end) return false;
    return true;
}

static bool mail(u32 *letter) {
    u32 at = ((u32)(u64)letter & BUS_MASK) | BUS_DIRECT | CHANNEL;
    if (!board.mailbox || (u64)letter >> 30) return false;
    clean(letter, letter[0]);
    u64 end = rdtsc() + boot.tsc_per_ms * 1000 * MAIL_TICKS;
    while (mmio_r32(board.mailbox + MAIL_STATE + MAIL_WRITE) & MAIL_FULL) if (rdtsc() > end) return false;
    mmio_w32(board.mailbox + MAIL_WRITE, at);
    do if (!mail_wait(MAIL_EMPTY)) return false; while (mmio_r32(board.mailbox + MAIL_READ) != at);
    clean(letter, letter[0]);
    return letter[1] == ANSWERED;
}

static u32 letter[LETTER] __attribute__((aligned(64)));

static u32 *add(u32 *p, u32 tag, u32 a, u32 b) {
    p[0] = tag; p[1] = 8; p[2] = 0; p[3] = a; p[4] = b;
    return p + 5;
}

static bool post(u32 *last) {
    *last++ = 0;
    letter[0] = (u32)((u8 *)last - (u8 *)letter);
    letter[1] = 0;
    return mail(letter);
}

bool pi_ask(u32 tag, u32 values[2]) {
    if (!post(add(letter + 2, tag, values[0], values[1])) || !(letter[4] & ANSWERED)) return false;
    values[0] = letter[5];
    values[1] = letter[6];
    return true;
}

bool pi_address(u8 mac[6]) {
    u32 v[2] = {0, 0};
    if (!pi_ask(TAG_ADDRESS, v)) return false;
    memcpy(mac, v, 6);
    return true;
}

static void use(u64 at, u32 w, u32 h, u32 pitch) {
    boot.fb_addr = at;
    boot.fb_w = w;
    boot.fb_h = h;
    boot.fb_pitch = pitch;
    boot.fb_bpp = BYTES * 8;
    boot.r_pos = 16;
    boot.g_pos = 8;
    boot.b_pos = 0;
    boot.r_size = boot.g_size = boot.b_size = 8;
}

static bool pi_screen(void) {
    u32 size[2] = {0, 0};
    if (!pi_ask(TAG_SIZE_NOW, size) || size[0] < NARROWEST || size[1] < SHORTEST || size[0] > WIDEST || size[1] > TALLEST) { size[0] = PI_W; size[1] = PI_H; }
    u32 *p = letter + 2;
    p = add(p, TAG_REAL_SIZE, size[0], size[1]);
    p = add(p, TAG_SIZE, size[0], size[1]);
    p = add(p, TAG_DEPTH, BYTES * 8, 0);
    u32 *order = p;
    p = add(p, TAG_ORDER, ORDER_BGR, 0);
    u32 *place = p;
    p = add(p, TAG_SCREEN, PAGE, 0);
    u32 *line = p;
    p = add(p, TAG_PITCH, 0, 0);
    if (!post(p) || !place[3] || !line[3]) return false;
    use(place[3] & BUS_MASK, letter[5], letter[6], line[3]);
    if (order[3] == ORDER_RGB) { boot.r_pos = 0; boot.b_pos = 16; }
    return true;
}

static u32 swap32(u32 v) { return __builtin_bswap32(v); }
static u64 swap64(u64 v) { return __builtin_bswap64(v); }

static u32 config_word(void) {
    u32 v = 0;
    for (int i = 0; i < 4; i++) v = v << 8 | mmio_r8(board.config + CONFIG_DATA);
    return v;
}

static int config_file(const char *want) {
    mmio_w16(board.config + CONFIG_SELECT, __builtin_bswap16(CONFIG_FILES));
    for (u32 left = config_word(); left; left--) {
        char name[FILE_NAME + 1] = {0};
        config_word();
        u32 key = config_word() >> 16;
        for (int i = 0; i < FILE_NAME; i++) name[i] = mmio_r8(board.config + CONFIG_DATA);
        if (!strcmp(name, want)) return key;
    }
    return -1;
}

static bool plain_screen(u64 room, u32 w, u32 h) {
    static struct __attribute__((packed)) { u64 at; u32 format, flags, w, h, pitch; } screen;
    static struct { u32 control, size; u64 at; } order;
    int key = config_file("etc/ramfb");
    if (key < 0) return false;
    use(room, w, h, w * BYTES);
    screen.at = swap64(room);
    screen.format = swap32(FORMAT_XRGB);
    screen.w = swap32(w);
    screen.h = swap32(h);
    screen.pitch = swap32(w * BYTES);
    order.control = swap32((u32)key << 16 | CONFIG_WRITE);
    order.size = swap32(sizeof screen);
    order.at = swap64((u64)&screen);
    clean(&screen, sizeof screen);
    clean(&order, sizeof order);
    mmio_w32(board.config + CONFIG_DMA, swap32((u32)((u64)&order >> 32)));
    mmio_w32(board.config + CONFIG_DMA + 4, swap32((u32)(u64)&order));
    return true;
}

bool screen_start(u64 room) {
    if (board.mailbox && pi_screen()) return true;
    if (board.config && plain_screen(room, USUAL_W, USUAL_H)) return false;
    use(room, PLAIN_W, PLAIN_H, PLAIN_W * BYTES);
    return false;
}
