#include "usb.h"

#define REPORT_MAX 64
#define DESC_MAX 2048
#define REPEAT_DELAY 450
#define REPEAT_MS 33
#define USAGES 16
#define TO_INTERFACE 0x21
#define SET_IDLE 10
#define SET_PROTOCOL 11
#define BIG_AXIS 32768

enum { PAGE_DESKTOP = 1, PAGE_BUTTON = 9, PAGE_PEN = 13 };
enum { USE_X = 0x30, USE_Y = 0x31, USE_WHEEL = 0x38 };

typedef struct { int bit, size, low, high; bool relative; } field_t;
typedef struct {
    usb_pipe_t *pipe;
    u8 *data, old[8];
    bool keyboard, waiting;
    int number, buttons_at, nbuttons, held, report;
    field_t x, y, wheel;
    u64 repeat;
} hid_t;


static const u8 codes[] = {
    0, 0, 0, 0, 0x1E, 0x30, 0x2E, 0x20, 0x12, 0x21, 0x22, 0x23, 0x17, 0x24, 0x25, 0x26, 0x32, 0x31, 0x18, 0x19, 0x10, 0x13, 0x1F, 0x14, 0x16, 0x2F, 0x11, 0x2D, 0x15, 0x2C,
    0x02, 0x03, 0x04, 0x05, 0x06, 0x07, 0x08, 0x09, 0x0A, 0x0B, 0x1C, 0x01, 0x0E, 0x0F, 0x39, 0x0C, 0x0D, 0x1A, 0x1B, 0x2B, 0x2B, 0x27, 0x28, 0x29, 0x33, 0x34, 0x35, 0x3A,
    0x3B, 0x3C, 0x3D, 0x3E, 0x3F, 0x40, 0x41, 0x42, 0x43, 0x44, 0x57, 0x58, 0, 0x46, 0, 0xD2, 0xC7, 0xC9, 0xD3, 0xCF, 0xD1, 0xCD, 0xCB, 0xD0, 0xC8, 0x45, 0xB5, 0x37, 0x4A, 0x4E, 0x9C,
    0x4F, 0x50, 0x51, 0x4B, 0x4C, 0x4D, 0x47, 0x48, 0x49, 0x52, 0x53, 0x56};
static const u8 shifts[8] = {0x1D, 0x2A, 0x38, 0xDB, 0x9D, 0x36, 0xB8, 0xDC};

static void send(int code, bool released) { if (code) input_code(code & 0x7F, code & 0x80, released); }
static int code_of(int usage) { return usage < (int)sizeof codes ? codes[usage] : 0; }
static bool has(const u8 *report, int usage) { for (int i = 2; i < 8; i++) if (report[i] == usage) return true; return false; }

static void keyboard_report(hid_t *h, const u8 *now) {
    if (now[2] == 1) return;
    for (int i = 0; i < 8; i++) if ((now[0] ^ h->old[0]) >> i & 1) send(shifts[i], !(now[0] >> i & 1));
    for (int i = 2; i < 8; i++) if (h->old[i] && !has(now, h->old[i])) send(code_of(h->old[i]), true);
    if (h->held && !has(now, h->held)) h->held = 0;
    for (int i = 2; i < 8; i++) {
        if (!now[i] || has(h->old, now[i])) continue;
        send(code_of(now[i]), false);
        h->held = now[i];
        h->repeat = now_ms() + REPEAT_DELAY;
    }
    memcpy(h->old, now, 8);
}

static int bits(const u8 *data, int len, int at, int size, bool is_signed) {
    u32 v = 0;
    if (size <= 0 || size > 32 || at + size > len * 8) return 0;
    for (int i = 0; i < size; i++) v |= (u32)(data[(at + i) / 8] >> ((at + i) % 8) & 1) << i;
    if (is_signed && size < 32 && v >> (size - 1)) v |= ~0u << size;
    return (int)v;
}

static int value(const u8 *data, int len, const field_t *f) { return bits(data, len, f->bit, f->size, f->low < 0); }

static int scale(const field_t *f, int v, int size) {
    i64 range = (i64)f->high - f->low;
    return range > 0 ? (int)((i64)(CLAMP(v, f->low, f->high) - f->low) * (size - 1) / range) : 0;
}

static void mouse_report(hid_t *h, const u8 *data, int len) {
    if (h->report) {
        if (len < 1 || data[0] != h->report) return;
        data++;
        len--;
    }
    int buttons = bits(data, len, h->buttons_at, h->nbuttons, false) & 7, wheel = -value(data, len, &h->wheel);
    int x = value(data, len, &h->x), y = value(data, len, &h->y);
    if (h->x.relative) input_mouse(x, y, buttons, wheel);
    else input_mouse_at(scale(&h->x, x, scr_w), scale(&h->y, y, scr_h), buttons, wheel);
}

static void hid_poll(void *state) {
    hid_t *h = state;
    if (h->waiting) {
        int n = usb_result(h->pipe);
        if (n != USB_WAITING) {
            h->waiting = false;
            if (n == USB_STALLED) usb_clear_stall(h->pipe);
            else if (n > 0 && !h->keyboard) mouse_report(h, h->data, n);
            else if (n >= 8) keyboard_report(h, h->data);
        }
    }
    if (!h->waiting) h->waiting = usb_submit(h->pipe, h->data, MIN(h->pipe->packet, REPORT_MAX));
    if (h->held && now_ms() >= h->repeat) { send(code_of(h->held), false); h->repeat = now_ms() + REPEAT_MS; }
}

static void hid_gone(void *state) {
    static const u8 nothing[8];
    hid_t *h = state;
    if (h->keyboard) keyboard_report(h, nothing);
    usb_pipe_free(h->pipe);
    dma_page_put(h->data);
    kfree(h);
}

typedef struct { int page, low, high, size, count, report, at, usage[USAGES], nusage, first; } parser_t;

static void take_input(hid_t *h, parser_t *p, u32 flags) {
    if (h->report && p->report != h->report) return;
    bool constant = flags & 1;
    if (!constant && p->page == PAGE_BUTTON && !h->nbuttons) { h->buttons_at = p->at; h->nbuttons = MIN(p->size * p->count, 8); }
    for (int i = 0; !constant && p->page == PAGE_DESKTOP && i < p->count && p->nusage; i++) {
        field_t f = {p->at + i * p->size, p->size, p->low, p->high, flags & 4};
        int usage = p->usage[MIN(i, p->nusage - 1)];
        field_t *to = usage == USE_X ? &h->x : usage == USE_Y ? &h->y : usage == USE_WHEEL ? &h->wheel : NULL;
        if (to && !to->size && f.size && f.size <= 32) { *to = f; if (p->report) h->report = p->report; }
    }
    p->at += p->size * p->count;
}

static bool read_layout(hid_t *h, const u8 *d, int len) {
    parser_t p = {0};
    for (int i = 0; i < len;) {
        int tag = d[i] & 0xFC, n = (d[i] & 3) == 3 ? 4 : d[i] & 3;
        if (i + 1 + n > len) break;
        u32 v = 0;
        for (int k = 0; k < n; k++) v |= (u32)d[i + 1 + k] << (8 * k);
        int s = n == 1 ? (i8)v : n == 2 ? (i16)v : (int)v;
        i += 1 + n;
        switch (tag) {
        case 0x04: p.page = v; break;
        case 0x14: p.low = s; break;
        case 0x24: p.high = s < p.low ? (int)v : s; break;
        case 0x74: p.size = MIN(v, 255u); break;
        case 0x94: p.count = MIN(v, 1024u); break;
        case 0x84: p.report = v; p.at = 0; break;
        case 0x08: if (p.nusage < USAGES) p.usage[p.nusage++] = v; break;
        case 0x80: take_input(h, &p, v); p.nusage = 0; break;
        case 0x90: case 0xB0: case 0xA0: p.nusage = 0; break;
        }
        if (p.at > BIG_AXIS) return false;
    }
    return h->x.size && h->y.size;
}

static bool learn_mouse(usb_dev_t *d, hid_t *h, const usb_interface_t *it) {
    const u8 *desc = usb_class_desc(it, DESC_HID, -1);
    if (!desc || desc[0] < 9) return false;
    int len = MIN(desc[7] | desc[8] << 8, DESC_MAX);
    u8 *layout = kmalloc_try(len + 1);
    if (!layout) return false;
    int got = usb_ask(d, USB_IN | 1, REQ_DESCRIPTOR, DESC_REPORT << 8, it->number, layout, len);
    bool ok = got > 0 && read_layout(h, layout, got);
    kfree(layout);
    return ok;
}

bool hid_start(usb_dev_t *d, const usb_interface_t *it) {
    hid_t *h = kcalloc(sizeof *h);
    h->keyboard = it->sub == 1 && it->protocol == 1;
    if (!h->keyboard && !learn_mouse(d, h, it)) { kfree(h); return false; }
    if (it->sub == 1) usb_ask(d, TO_INTERFACE, SET_PROTOCOL, !h->keyboard, it->number, NULL, 0);
    usb_ask(d, TO_INTERFACE, SET_IDLE, 0, it->number, NULL, 0);
    h->data = dma_page();
    h->pipe = h->data ? usb_pipe(d, it, USB_INTERRUPT, USB_IN) : NULL;
    if (h->pipe && usb_function(d, h, hid_poll, hid_gone)) {
        klog("usb: %s is ready", h->keyboard ? "keyboard" : h->x.relative ? "mouse" : "pointing device");
        return true;
    }
    usb_pipe_free(h->pipe);
    if (h->data) dma_page_put(h->data);
    kfree(h);
    return false;
}
