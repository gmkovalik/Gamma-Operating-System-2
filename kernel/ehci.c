#include "usb.h"

#define OP_CMD 0x00
#define OP_STATUS 0x04
#define OP_INTR 0x08
#define OP_SEGMENT 0x10
#define OP_PERIODIC 0x14
#define OP_ASYNC 0x18
#define OP_OWNER 0x40
#define OP_PORT 0x44
#define CMD_RUN 1u
#define CMD_RESET 2u
#define CMD_PERIODIC (1u << 4)
#define CMD_ASYNC (1u << 5)
#define CMD_DOORBELL (1u << 6)
#define STATUS_DOORBELL (1u << 5)

#define PORT_HERE 1u
#define PORT_CHANGED 2u
#define PORT_ON 4u
#define PORT_CHANGES 0x2Au
#define PORT_RESET (1u << 8)
#define PORT_LINES (3u << 10)
#define PORT_LINES_LOW (1u << 10)
#define PORT_POWER (1u << 12)
#define PORT_GIVE (1u << 13)

#define STOP 1u
#define IS_QUEUE 2u
#define ACTIVE 0x80u
#define HALTED 0x40u
#define ERRORS 0x38u
#define TOGGLE (1u << 31)
#define FRAMES 1024
#define STEPS_AT 256
#define SETUP_AT 2048
enum { PID_OUT, PID_IN, PID_SETUP };

typedef volatile struct { u32 next, other, token, page[5], high[5], unused[19]; } step_t;
typedef volatile struct { u32 link, a, b, current, next, other, token, page[5], high[5], unused[15]; } queue_t;
typedef struct work { queue_t *q; step_t *steps; struct work *before, *after; bool busy, periodic; int nsteps, want; usb_setup_t *setup; } work_t;
typedef struct { u64 op; u32 *frames; work_t async, periodic; } ehci_t;

static u32 low(const volatile void *p) { return (u32)(uptr)p; }

static void fill(step_t *s, step_t *next, int pid, void *data, int len, u32 toggle) {
    memset((void *)s, 0, sizeof *s);
    s->next = next ? low(next) : STOP;
    s->other = STOP;
    if (len) {
        u32 at = low(data);
        s->page[0] = at;
        for (int i = 1; i < 5; i++) s->page[i] = (at & ~(u32)(PAGE_BYTES - 1)) + i * PAGE_BYTES;
    }
    s->token = (u32)len << 16 | 3u << 10 | (u32)pid << 8 | toggle | ACTIVE;
}

static void link_in(work_t *list, work_t *w) {
    w->before = list;
    w->after = list->after;
    if (w->after) w->after->before = w;
    w->q->link = list->q->link;
    barrier();
    list->q->link = low(w->q) | IS_QUEUE;
    list->after = w;
}

static void link_out(ehci_t *e, work_t *w) {
    w->before->q->link = w->q->link;
    w->before->after = w->after;
    if (w->after) w->after->before = w->before;
    if (w->periodic) { sleep_ms(2); return; }
    mmio_w32(e->op + OP_STATUS, STATUS_DOORBELL);
    mmio_w32(e->op + OP_CMD, mmio_r32(e->op + OP_CMD) | CMD_DOORBELL);
    u64 end = now_ms() + 20;
    while (!(mmio_r32(e->op + OP_STATUS) & STATUS_DOORBELL) && now_ms() < end) cpu_relax();
}

static void address_queue(queue_t *q, usb_dev_t *d, int endpoint, int packet, bool is_control, bool is_interrupt) {
    static const u8 speeds[] = {0, 1, 0, 2};
    q->a = d->address | (u32)endpoint << 8 | (u32)speeds[d->speed] << 12 | (is_control ? 1u << 14 : 0) | (u32)packet << 16;
    if (is_control && d->speed != USB_HIGH) q->a |= 1u << 27;
    u32 b = 1u << 30;
    if (is_interrupt) b |= d->speed == USB_HIGH ? 1 : 0x1C01;
    if (d->splitter) b |= (u32)d->splitter->address << 16 | (u32)d->splitter_port << 23;
    q->b = b;
}

static work_t *work_new(void) {
    u8 *page = page_get();
    if (!page) return NULL;
    work_t *w = kcalloc(sizeof *w);
    w->q = (queue_t *)page;
    w->steps = (step_t *)(page + STEPS_AT);
    w->setup = (usb_setup_t *)(page + SETUP_AT);
    w->q->next = w->q->other = STOP;
    return w;
}

static void work_free(ehci_t *e, work_t *w) {
    if (!w) return;
    link_out(e, w);
    page_put((void *)w->q);
    kfree(w);
}

static void start(work_t *w, int nsteps, int want) {
    w->nsteps = nsteps;
    w->want = want;
    w->busy = true;
    w->q->token &= TOGGLE;
    w->q->other = STOP;
    barrier();
    w->q->next = low(w->steps);
}

static void stop(ehci_t *e, work_t *w) {
    work_t *list = w->periodic ? &e->periodic : &e->async;
    link_out(e, w);
    w->busy = false;
    w->q->next = STOP;
    w->q->token = 0;
    link_in(list, w);
}

static int finished(work_t *w) {
    int left = 0;
    for (int i = 0; i < w->nsteps; i++) {
        u32 token = w->steps[i].token;
        if (token & HALTED) return token & ERRORS || !(token >> 10 & 3) ? USB_FAILED : USB_STALLED;
        if (token & ACTIVE) return USB_WAITING;
        if ((token >> 8 & 3) != PID_SETUP) left += token >> 16 & 0x7FFF;
    }
    return w->want - MIN(left, w->want);
}

static bool attach(usb_dev_t *d) {
    ehci_t *e = d->host->hc;
    work_t *w = d->hc = work_new();
    if (!w) return false;
    address_queue(w->q, d, 0, d->packet0, true, false);
    link_in(&e->async, w);
    return true;
}

static void detach(usb_dev_t *d) { work_free(d->host->hc, d->hc); d->hc = NULL; }

static int control(usb_dev_t *d, const usb_setup_t *s, void *data) {
    work_t *w = d->hc;
    bool in = s->type & USB_IN;
    int n = 0, r;
    address_queue(w->q, d, 0, d->packet0, true, false);
    *w->setup = *s;
    fill(&w->steps[0], &w->steps[1], PID_SETUP, w->setup, 8, 0);
    if (s->length) { n = 1; fill(&w->steps[1], &w->steps[2], in ? PID_IN : PID_OUT, data, s->length, TOGGLE); }
    fill(&w->steps[n + 1], NULL, s->length && in ? PID_OUT : PID_IN, NULL, 0, TOGGLE);
    start(w, n + 2, s->length);
    u64 end = now_ms() + 1000;
    while ((r = finished(w)) == USB_WAITING && now_ms() < end) cpu_relax();
    if (r < 0) stop(d->host->hc, w);
    w->busy = false;
    return r == USB_WAITING ? USB_FAILED : r;
}

static bool open(usb_pipe_t *p) {
    ehci_t *e = p->dev->host->hc;
    work_t *w = p->hc = work_new();
    if (!w) return false;
    w->periodic = p->kind == USB_INTERRUPT;
    address_queue(w->q, p->dev, p->address & 15, p->packet, false, w->periodic);
    link_in(w->periodic ? &e->periodic : &e->async, w);
    return true;
}

static void close(usb_pipe_t *p) { work_free(p->dev->host->hc, p->hc); p->hc = NULL; }
static void cancel(usb_pipe_t *p) { stop(p->dev->host->hc, p->hc); }

static bool submit(usb_pipe_t *p, void *data, int len) {
    work_t *w = p->hc;
    if (w->busy) return false;
    fill(&w->steps[0], NULL, p->address & USB_IN ? PID_IN : PID_OUT, data, len, 0);
    start(w, 1, len);
    return true;
}

static int poll(usb_pipe_t *p) {
    work_t *w = p->hc;
    int r = finished(w);
    if (r != USB_WAITING) w->busy = false;
    return r;
}

static int port_state(usb_host_t *h, int port) {
    ehci_t *e = h->hc;
    u64 at = e->op + OP_PORT + port * 4;
    u32 v = mmio_r32(at), keep = v & ~PORT_CHANGES;
    if (v & PORT_CHANGES) mmio_w32(at, v);
    if (!(v & PORT_HERE) || v & PORT_GIVE || (h->at[port] && (v & PORT_CHANGED || !(v & PORT_ON)))) return -1;
    if (h->at[port] || h->tries[port] >= USB_TRIES) return 0;
    h->tries[port]++;
    sleep_ms(100);
    if ((v & PORT_LINES) == PORT_LINES_LOW) { mmio_w32(at, keep | PORT_GIVE); return 0; }
    mmio_w32(at, (keep | PORT_RESET) & ~PORT_ON);
    sleep_ms(50);
    mmio_w32(at, keep & ~(PORT_RESET | PORT_ON));
    u64 end = now_ms() + 20;
    while (mmio_r32(at) & PORT_RESET && now_ms() < end) cpu_relax();
    sleep_ms(10);
    v = mmio_r32(at);
    if (v & PORT_ON) return USB_HIGH;
    mmio_w32(at, (v & ~PORT_CHANGES) | PORT_GIVE);
    return 0;
}

static const usb_host_ops_t ops = {port_state, attach, NULL, detach, NULL, control, open, close, submit, poll, cancel};

static void take_from_firmware(pci_dev_t *p, u32 params) {
    int at = params >> 8 & 255;
    if (at < 0x40 || (pci_cfg(p, at) & 255) != 1) return;
    pci_cfg_write(p, at, pci_cfg(p, at) | 1u << 24);
    u64 end = now_ms() + 1000;
    while (pci_cfg(p, at) & 1u << 16 && now_ms() < end) sleep_ms(1);
    if (pci_cfg(p, at) & 1u << 16) pci_cfg_write(p, at, 1u << 24);
    pci_cfg_write(p, at + 4, 0xE0000000u);
}

static bool make_lists(ehci_t *e) {
    e->frames = (u32 *)page_get();
    u8 *heads = page_get();
    if (!e->frames || !heads) return false;
    e->async.q = (queue_t *)heads;
    e->periodic.q = (queue_t *)(heads + 256);
    e->async.q->link = low(e->async.q) | IS_QUEUE;
    e->async.q->a = 1u << 15 | 2u << 12;
    e->async.q->b = 1u << 30;
    e->periodic.q->link = STOP;
    e->periodic.q->a = 2u << 12;
    e->periodic.q->b = 1u << 30 | 1;
    e->async.q->next = e->async.q->other = e->periodic.q->next = e->periodic.q->other = STOP;
    e->async.q->token = e->periodic.q->token = HALTED;
    for (int i = 0; i < FRAMES; i++) e->frames[i] = low(e->periodic.q) | IS_QUEUE;
    return true;
}

void ehci_init(pci_dev_t *p) {
    u64 base = pci_bar_mem(p, 0);
    if (!base || (boot.heap_base + boot.heap_size) >> 32) { klog("usb: this USB 2 controller cannot reach all of the memory and was not used"); return; }
    pci_enable(p);
    u32 params = mmio_r32(base + 4);
    take_from_firmware(p, mmio_r32(base + 8));
    ehci_t *e = kcalloc(sizeof *e);
    e->op = base + mmio_r8(base);
    mmio_w32(e->op + OP_CMD, mmio_r32(e->op + OP_CMD) & ~CMD_RUN);
    sleep_ms(3);
    mmio_w32(e->op + OP_CMD, CMD_RESET);
    u64 end = now_ms() + 500;
    while (mmio_r32(e->op + OP_CMD) & CMD_RESET) if (now_ms() > end) { klog("usb: the USB 2 controller did not reset"); return; }
    if (!make_lists(e)) { klog("usb: not enough memory for the USB 2 controller"); return; }
    mmio_w32(e->op + OP_INTR, 0);
    mmio_w32(e->op + OP_SEGMENT, 0);
    mmio_w32(e->op + OP_PERIODIC, low(e->frames));
    mmio_w32(e->op + OP_ASYNC, low(e->async.q));
    mmio_w32(e->op + OP_CMD, 8u << 16 | CMD_RUN | CMD_ASYNC | CMD_PERIODIC);
    mmio_w32(e->op + OP_OWNER, 1);
    sleep_ms(5);
    int ports = params & 15;
    if (params & 16) for (int i = 0; i < ports; i++) mmio_w32(e->op + OP_PORT + i * 4, mmio_r32(e->op + OP_PORT + i * 4) | PORT_POWER);
    sleep_ms(20);
    if (!usb_add_host(&ops, e, "usb2", ports)) return;
    p->works = "Ready to use";
    klog("usb2: EHCI controller, %d ports", ports);
}
