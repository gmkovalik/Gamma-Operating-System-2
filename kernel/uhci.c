#include "usb.h"

#define IO_CMD 0
#define IO_STATUS 2
#define IO_INTR 4
#define IO_FRAME 6
#define IO_LIST 8
#define IO_PORT 16
#define CMD_RUN 1
#define CMD_RESET 2
#define CMD_READY 0xC0
#define LEGACY 0xC0
#define LEGACY_OFF 0x8F00
#define PORTS 2

#define PORT_HERE 1
#define PORT_CHANGED 2
#define PORT_ON 4
#define PORT_ON_CHANGED 8
#define PORT_LOW 0x100
#define PORT_RESET 0x200

#define STOP 1u
#define IS_QUEUE 2u
#define DEEP 4u
#define ACTIVE (1u << 23)
#define STALLED (1u << 22)
#define BROKEN (3u << 20 | 3u << 17)
#define SLOW (1u << 26)
#define SHORT_STOP (1u << 29)
#define FRAMES 1024
#define STEPS 126
enum { PID_IN = 0x69, PID_OUT = 0xE1, PID_SETUP = 0x2D };

typedef volatile struct { u32 link, state, token, data, unused[4]; } step_t;
typedef volatile struct { u32 link, first, unused[6]; } queue_t;
typedef struct work { queue_t *q; step_t *steps; struct work *before, *after; int used, toggle; bool busy; u8 *data; int len, done; usb_setup_t *setup; } work_t;
typedef struct { u16 io; u32 *frames; work_t list; } uhci_t;

static u32 low(const volatile void *p) { return (u32)(uptr)p; }

static void link_in(uhci_t *u, work_t *w) {
    w->before = &u->list;
    w->after = u->list.after;
    if (w->after) w->after->before = w;
    w->q->link = u->list.q->link;
    barrier();
    u->list.q->link = low(w->q) | IS_QUEUE;
    u->list.after = w;
}

static void link_out(work_t *w) {
    w->before->q->link = w->q->link;
    w->before->after = w->after;
    if (w->after) w->after->before = w->before;
    sleep_ms(2);
}

static work_t *work_new(uhci_t *u) {
    u8 *page = page_get();
    if (!page) return NULL;
    work_t *w = kcalloc(sizeof *w);
    w->q = (queue_t *)page;
    w->steps = (step_t *)(page + sizeof(queue_t));
    w->setup = (usb_setup_t *)(w->steps + STEPS);
    w->q->first = STOP;
    link_in(u, w);
    return w;
}

static void work_free(work_t *w) {
    if (!w) return;
    link_out(w);
    page_put((void *)w->q);
    kfree(w);
}

static void add(work_t *w, usb_dev_t *d, int endpoint, int pid, int toggle, void *data, int len) {
    step_t *s = &w->steps[w->used];
    if (w->used) w->steps[w->used - 1].link = low(s) | DEEP;
    s->link = STOP;
    s->state = 3u << 27 | ACTIVE | (d->speed == USB_LOW ? SLOW : 0) | (pid == PID_IN ? SHORT_STOP : 0);
    s->token = pid | (u32)d->address << 8 | (u32)endpoint << 15 | (u32)toggle << 19 | ((u32)(len - 1) & 0x7FF) << 21;
    s->data = len ? low(data) : 0;
    w->used++;
}

static void go(work_t *w) {
    w->busy = true;
    barrier();
    w->q->first = low(w->steps);
}

static int finished(work_t *w, int *bytes) {
    *bytes = 0;
    for (int i = 0; i < w->used; i++) {
        u32 state = w->steps[i].state, token = w->steps[i].token;
        if (state & ACTIVE) return USB_WAITING;
        if (state & STALLED) return state & BROKEN ? USB_FAILED : USB_STALLED;
        int got = (state + 1) & 0x7FF, asked = ((token >> 21) + 1) & 0x7FF;
        if ((token & 255) != PID_SETUP) *bytes += got;
        w->toggle = !(token >> 19 & 1);
        if (got < asked) break;
    }
    return 0;
}

static void clear(work_t *w) {
    w->q->first = STOP;
    w->used = 0;
    w->busy = false;
}

static int run(work_t *w, int *bytes) {
    u64 end = now_ms() + 1000;
    int r;
    go(w);
    while ((r = finished(w, bytes)) == USB_WAITING && now_ms() < end) cpu_relax();
    if (r == USB_WAITING) { w->q->first = STOP; sleep_ms(2); r = USB_FAILED; }
    clear(w);
    return r;
}

static bool attach(usb_dev_t *d) { d->hc = work_new(d->host->hc); return d->hc; }
static void detach(usb_dev_t *d) { work_free(d->hc); d->hc = NULL; }

static int control(usb_dev_t *d, const usb_setup_t *s, void *data) {
    work_t *w = d->hc;
    bool in = s->type & USB_IN;
    int bytes, total = 0, unused;
    *w->setup = *s;
    add(w, d, 0, PID_SETUP, 0, w->setup, 8);
    int r = run(w, &bytes);
    w->toggle = 1;
    while (!r && total < s->length) {
        int batch = 0;
        while (w->used < STEPS && total + batch < s->length) {
            int k = MIN(d->packet0, s->length - total - batch);
            add(w, d, 0, in ? PID_IN : PID_OUT, (w->toggle + w->used) & 1, (u8 *)data + total + batch, k);
            batch += k;
        }
        r = run(w, &bytes);
        total += bytes;
        if (bytes < batch) break;
    }
    if (r) return r;
    add(w, d, 0, s->length && in ? PID_OUT : PID_IN, 1, NULL, 0);
    r = run(w, &unused);
    return r ? r : total;
}

static bool open(usb_pipe_t *p) { p->hc = work_new(p->dev->host->hc); return p->hc; }
static void close(usb_pipe_t *p) { work_free(p->hc); p->hc = NULL; }

static void cancel(usb_pipe_t *p) {
    work_t *w = p->hc;
    w->q->first = STOP;
    sleep_ms(2);
    clear(w);
    w->toggle = 0;
}

static void queue_part(usb_pipe_t *p, work_t *w) {
    int at = w->done;
    do {
        int k = MIN(p->packet, w->len - at);
        add(w, p->dev, p->address & 15, p->address & USB_IN ? PID_IN : PID_OUT, (w->toggle + w->used) & 1, w->data + at, k);
        at += k;
    } while (w->used < STEPS && at < w->len);
    go(w);
}

static bool submit(usb_pipe_t *p, void *data, int len) {
    work_t *w = p->hc;
    if (w->busy) return false;
    w->data = data;
    w->len = len;
    w->done = 0;
    queue_part(p, w);
    return true;
}

static int poll(usb_pipe_t *p) {
    work_t *w = p->hc;
    int bytes, asked = MIN(w->len - w->done, STEPS * p->packet), first = w->toggle;
    int r = finished(w, &bytes);
    if (r == USB_WAITING) { w->toggle = first; return r; }
    clear(w);
    if (r) return r;
    w->done += bytes;
    if (bytes < asked || w->done >= w->len) return w->done;
    queue_part(p, w);
    return USB_WAITING;
}

static int port_state(usb_host_t *h, int port) {
    uhci_t *u = h->hc;
    u16 at = u->io + IO_PORT + port * 2, v = inw(at);
    if (v & (PORT_CHANGED | PORT_ON_CHANGED)) outw(at, v);
    if (!(v & PORT_HERE) || (h->at[port] && (v & PORT_CHANGED || !(v & PORT_ON)))) return -1;
    if (h->at[port] || h->tries[port] >= USB_TRIES) return 0;
    h->tries[port]++;
    sleep_ms(100);
    outw(at, PORT_RESET);
    sleep_ms(50);
    outw(at, 0);
    sleep_ms(1);
    for (int i = 0; i < 10; i++) {
        outw(at, PORT_ON | PORT_CHANGED | PORT_ON_CHANGED);
        sleep_ms(10);
        v = inw(at);
        if (!(v & PORT_HERE)) return 0;
        if (v & PORT_ON && !(v & (PORT_CHANGED | PORT_ON_CHANGED))) return v & PORT_LOW ? USB_LOW : USB_FULL;
    }
    return 0;
}

static const usb_host_ops_t ops = {port_state, attach, NULL, detach, NULL, control, open, close, submit, poll, cancel};

void uhci_init(pci_dev_t *p) {
    u16 io = pci_bar_io(p, 4);
    if (!io || (boot.heap_base + boot.heap_size) >> 32) { klog("usb: this USB 1 controller cannot be used here"); return; }
    pci_enable(p);
    pci_cfg_write(p, LEGACY, LEGACY_OFF);
    outw(io + IO_CMD, CMD_RESET);
    u64 end = now_ms() + 100;
    while (inw(io + IO_CMD) & CMD_RESET) if (now_ms() > end) { klog("usb: the USB 1 controller did not reset"); return; }
    uhci_t *u = kcalloc(sizeof *u);
    u->io = io;
    u->frames = (u32 *)page_get();
    u->list.q = (queue_t *)page_get();
    if (!u->frames || !u->list.q) { klog("usb: not enough memory for the USB 1 controller"); return; }
    u->list.q->link = u->list.q->first = STOP;
    for (int i = 0; i < FRAMES; i++) u->frames[i] = low(u->list.q) | IS_QUEUE;
    outw(io + IO_INTR, 0);
    outw(io + IO_FRAME, 0);
    outl(io + IO_LIST, low(u->frames));
    outw(io + IO_STATUS, 0x3F);
    outw(io + IO_CMD, CMD_RUN | CMD_READY);
    if (!usb_add_host(&ops, u, "usb1", PORTS)) return;
    p->works = "Ready to use";
    klog("usb1: UHCI controller, %d ports", PORTS);
}
