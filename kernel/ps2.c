#include "gamma.h"

static bool have_mouse;
static const char *kind;
static int e0;
static u8 pkt[4];
static int pkt_i, pkt_len = 3;

static bool wait_in(void) { for (int i = 0; i < 100000; i++) if (!(inb(0x64) & 2)) return true; return false; }
static bool wait_out(void) { for (int i = 0; i < 100000; i++) { if (inb(0x64) & 1) return true; io_wait(); } return false; }
static void ctl(u8 c) { wait_in(); outb(0x64, c); }
static void dat(u8 d) { wait_in(); outb(0x60, d); }
static int rd(void) { return wait_out() ? inb(0x60) : -1; }
static void flush(void) { for (int i = 0; i < 64 && (inb(0x64) & 1); i++) { inb(0x60); io_wait(); } }
static int mouse_cmd(u8 c) { ctl(0xD4); dat(c); return rd(); }

const char *mouse_kind(void) { return kind; }

static bool ask_touchpad(int what, u8 *answer) {
    for (int shift = 6; shift >= 0; shift -= 2) if (mouse_cmd(0xE8) != 0xFA || mouse_cmd(what >> shift & 3) != 0xFA) return false;
    if (mouse_cmd(0xE9) != 0xFA) return false;
    for (int i = 0; i < 3; i++) { int v = rd(); if (v < 0) return false; answer[i] = (u8)v; }
    return true;
}

static const char *find_kind(void) {
    enum { IDENTIFY = 0, ABILITIES = 2, SYNAPTICS = 0x47, HAS_STICK = 0x80 };
    u8 a[3];
    if (ask_touchpad(IDENTIFY, a) && a[1] == SYNAPTICS)
        return ask_touchpad(ABILITIES, a) && a[1] == SYNAPTICS && a[2] & HAS_STICK ? "Touchpad and TrackPoint (Synaptics)" : "Touchpad (Synaptics)";
    flush();
    int id = mouse_cmd(0xE1) == 0xFA ? rd() : -1, version = id < 0 ? -1 : rd();
    flush();
    return version >= 0 && id >= 1 && id <= 4 ? "TrackPoint" : "Mouse";
}

void input_init(void) {
    flush();
    ctl(0xAD); ctl(0xA7);
    flush();
    ctl(0x20);
    int cfg = rd();
    if (cfg < 0) cfg = 0x45;
    cfg |= 0x03;
    cfg &= ~0x30;
    cfg |= 0x40;
    ctl(0x60); dat(cfg);
    ctl(0xAE); ctl(0xA8);
    flush();
    dat(0xF4); rd();
    if (mouse_cmd(0xF6) == 0xFA) {
        have_mouse = true;
        kind = find_kind();
        mouse_cmd(0xF6);
        mouse_cmd(0xF3); mouse_cmd(200);
        mouse_cmd(0xF3); mouse_cmd(100);
        mouse_cmd(0xF3); mouse_cmd(80);
        mouse_cmd(0xF2);
        int id = rd();
        if (id == 3 || id == 4) { mouse_has_wheel = true; pkt_len = 4; }
        mouse_cmd(0xF3); mouse_cmd(100);
        mouse_cmd(0xE8); mouse_cmd(2);
        mouse_cmd(0xF4);
    }
    flush();
}

static void kbd_byte(u8 b) {
    if (b == 0xE0) { e0 = 1; return; }
    if (b == 0xE1 || b == 0xFA || b == 0xFE || b == 0x00 || b == 0xFF) { e0 = 0; return; }
    int ext = e0;
    e0 = 0;
    input_code(b & 0x7F, ext, b & 0x80);
}

static void mouse_byte(u8 b) {
    if (pkt_i == 0 && !(b & 0x08)) return;
    pkt[pkt_i++] = b;
    if (pkt_i < pkt_len) return;
    pkt_i = 0;
    if (pkt[0] & 0xC0) return;
    int dx = pkt[1] - ((pkt[0] << 4) & 0x100);
    int dy = pkt[2] - ((pkt[0] << 3) & 0x100);
    int wheel = 0;
    if (pkt_len == 4) { wheel = (i8)(pkt[3] << 4) >> 4; }
    input_mouse(dx, -dy, pkt[0] & 7, wheel);
}

void input_poll(void) {
    for (int n = 0; n < 256; n++) {
        u8 st = inb(0x64);
        if (!(st & 1)) break;
        u8 d = inb(0x60);
        if (st & 0x20) { if (have_mouse) mouse_byte(d); }
        else kbd_byte(d);
    }
}
