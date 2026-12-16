#include "usb.h"

#define RING 256
#define SLOTS 64
#define SCRATCH_MAX 512

#define OP_CMD 0x00
#define OP_STATUS 0x04
#define OP_CRCR 0x18
#define OP_DCBAA 0x30
#define OP_CONFIG 0x38
#define OP_PORT 0x400
#define STATUS_HALTED 1u
#define STATUS_BUSY (1u << 11)
#define STATUS_DEAD (1u << 2 | 1u << 12)

#define PORT_HERE 1u
#define PORT_ENABLED 2u
#define PORT_RESET (1u << 4)
#define PORT_POWER (1u << 9)
#define PORT_CONNECT_CHANGE (1u << 17)
#define PORT_CHANGES (0x7Fu << 17)
#define PORT_KEEP 0x0E00C200u

enum { TRB_NORMAL = 1, TRB_SETUP, TRB_DATA, TRB_STATUS, TRB_LINK = 6, TRB_ENABLE = 9, TRB_DISABLE, TRB_ADDRESS, TRB_CONFIGURE, TRB_EVALUATE, TRB_RESET_EP, TRB_STOP_EP, TRB_SET_DEQUEUE };
enum { EVENT_TRANSFER = 32, EVENT_COMMAND };
enum { CODE_OK = 1, CODE_STALL = 6, CODE_SHORT = 13 };
#define TRB_TYPE(t) ((u32)(t) << 10)
#define TRB_IOC (1u << 5)
#define TRB_IDT (1u << 6)
#define TRB_ISP (1u << 2)
#define TRB_TOGGLE 2u
#define TRB_IN (1u << 16)

typedef volatile struct { u64 at; u32 status, control; } trb_t;
typedef struct { trb_t *t; int at; u32 cycle; } ring_t;
typedef struct { ring_t ring; u64 last; int want, missing, result; bool busy, open; } ep_t;
typedef struct { int slot; u8 *in, *out; ep_t ep[32]; } xdev_t;

typedef struct {
    u64 op, run, bell, dma_base;
    int context;
    u64 *slots;
    ring_t command;
    trb_t *events;
    int event_at;
    u32 event_cycle;
    u64 command_at;
    int command_code, command_slot;
    xdev_t *devs[SLOTS + 1];
    bool dead;
} xhci_t;

static u64 bus(const xhci_t *x, const volatile void *p) { return x->dma_base + phys((const void *)p); }

static bool ring_make(const xhci_t *x, ring_t *r) {
    r->t = (trb_t *)dma_page();
    if (!r->t) return false;
    r->at = 0;
    r->cycle = 1;
    r->t[RING - 1].at = bus(x, r->t);
    return true;
}

static u64 ring_put(const xhci_t *x, ring_t *r, u64 at, u32 status, u32 control) {
    trb_t *t = &r->t[r->at];
    t->at = at;
    t->status = status;
    barrier();
    t->control = control | r->cycle;
    if (++r->at == RING - 1) {
        r->t[r->at].control = TRB_TYPE(TRB_LINK) | TRB_TOGGLE | r->cycle | (control & 1u << 4);
        r->at = 0;
        r->cycle ^= 1;
    }
    return bus(x, t);
}

static void transfer_event(xhci_t *x, u64 at, u32 status, u32 control) {
    int slot = control >> 24, id = control >> 16 & 31, code = status >> 24;
    if (slot > SLOTS || !x->devs[slot]) return;
    ep_t *e = &x->devs[slot]->ep[id];
    if (!e->busy) return;
    if (code == CODE_SHORT) e->missing = status & 0xFFFFFF;
    if ((code == CODE_SHORT || code == CODE_OK) && at != e->last) return;
    e->busy = false;
    e->result = code == CODE_OK || code == CODE_SHORT ? e->want - MIN(e->missing, e->want) : code == CODE_STALL ? USB_STALLED : USB_FAILED;
}

static void take_events(xhci_t *x) {
    bool any = false;
    for (;;) {
        trb_t *t = &x->events[x->event_at];
        u32 control = t->control;
        if ((control & 1) != x->event_cycle) break;
        barrier();
        int type = control >> 10 & 63;
        if (type == EVENT_TRANSFER) transfer_event(x, t->at, t->status, control);
        else if (type == EVENT_COMMAND && t->at == x->command_at) { x->command_slot = control >> 24; x->command_code = t->status >> 24; }
        if (++x->event_at == RING) { x->event_at = 0; x->event_cycle ^= 1; }
        any = true;
    }
    if (any) mmio_w64(x->run + 0x38, bus(x, &x->events[x->event_at]) | 8);
}

static bool command(xhci_t *x, u64 at, u32 control) {
    if (x->dead) return false;
    x->command_code = 0;
    x->command_at = ring_put(x, &x->command, at, 0, control);
    mmio_w32(x->bell, 0);
    u64 end = now_ms() + 1000;
    while (!x->command_code) {
        take_events(x);
        if (now_ms() > end) { x->dead = true; klog("usb: the USB 3 controller stopped answering"); return false; }
    }
    return x->command_code == CODE_OK;
}

static u32 *part(xhci_t *x, u8 *context, int i) { return (u32 *)(context + i * x->context); }

static int interval_of(usb_dev_t *d, int interval) {
    if (d->speed >= USB_HIGH) return CLAMP(interval - 1, 0, 15);
    int n = 3;
    while (n < 10 && 2 << n <= interval * 8) n++;
    return n;
}

static void fill_ep(xhci_t *x, xdev_t *v, int id, int kind, bool in, int packet, int interval) {
    u32 *c = part(x, v->in, id + 1);
    ring_t *r = &v->ep[id].ring;
    memset(c, 0, 32);
    int type = kind == USB_CONTROL ? 4 : kind + (in ? 4 : 0);
    c[0] = (u32)interval << 16;
    c[1] = 3u << 1 | (u32)type << 3 | (u32)packet << 16;
    *(u64 *)(c + 2) = bus(x, &r->t[r->at]) | r->cycle;
    c[4] = kind == USB_CONTROL ? 8 : kind == USB_INTERRUPT ? (u32)packet << 16 | packet : PAGE_BYTES;
}

static void detach(usb_dev_t *d) {
    xhci_t *x = d->host->hc;
    xdev_t *v = d->hc;
    if (!v) return;
    if (v->slot) {
        command(x, 0, TRB_TYPE(TRB_DISABLE) | (u32)v->slot << 24);
        x->slots[v->slot] = 0;
        x->devs[v->slot] = NULL;
    }
    for (int i = 0; i < 32; i++) if (v->ep[i].ring.t) dma_page_put((void *)v->ep[i].ring.t);
    if (v->in) dma_page_put(v->in);
    if (v->out) dma_page_put(v->out);
    kfree(v);
    d->hc = NULL;
}

static bool attach(usb_dev_t *d) {
    static const u8 speeds[] = {0, 2, 1, 3, 4};
    xhci_t *x = d->host->hc;
    xdev_t *v = d->hc = kcalloc(sizeof *v);
    v->in = dma_page();
    v->out = dma_page();
    if (!v->in || !v->out || !ring_make(x, &v->ep[1].ring) || !command(x, 0, TRB_TYPE(TRB_ENABLE))) return false;
    if (x->command_slot < 1 || x->command_slot > SLOTS) return false;
    v->slot = x->command_slot;
    x->devs[v->slot] = v;
    x->slots[v->slot] = bus(x, v->out);
    v->ep[1].open = true;
    ((u32 *)v->in)[1] = 3;
    u32 *s = part(x, v->in, 1);
    s[0] = d->route | (u32)speeds[d->speed] << 20 | 1u << 27;
    s[1] = (u32)d->root_port << 16;
    if (d->splitter && d->speed < USB_HIGH) s[2] = ((xdev_t *)d->splitter->hc)->slot | (u32)d->splitter_port << 8;
    fill_ep(x, v, 1, USB_CONTROL, false, d->packet0, 0);
    if (!command(x, bus(x, v->in), TRB_TYPE(TRB_ADDRESS) | (u32)v->slot << 24)) return false;
    d->address = part(x, v->out, 0)[3] & 255;
    sleep_ms(5);
    return d->address != 0;
}

static void start_input(xhci_t *x, xdev_t *v, u32 drop, u32 add) {
    memset(v->in, 0, x->context);
    ((u32 *)v->in)[0] = drop;
    ((u32 *)v->in)[1] = add;
    memcpy(part(x, v->in, 1), part(x, v->out, 0), 32);
    part(x, v->in, 1)[3] = 0;
}

static bool packet_size(usb_dev_t *d) {
    xhci_t *x = d->host->hc;
    xdev_t *v = d->hc;
    start_input(x, v, 0, 2);
    fill_ep(x, v, 1, USB_CONTROL, false, d->packet0, 0);
    return command(x, bus(x, v->in), TRB_TYPE(TRB_EVALUATE) | (u32)v->slot << 24);
}

static bool make_hub(usb_dev_t *d, int ports, int think) {
    xhci_t *x = d->host->hc;
    xdev_t *v = d->hc;
    start_input(x, v, 0, 1);
    u32 *s = part(x, v->in, 1);
    s[0] |= 1u << 26;
    s[1] = (s[1] & 0xFFFFFF) | (u32)ports << 24;
    if (d->speed == USB_HIGH) s[2] = (s[2] & ~(3u << 16)) | (u32)think << 16;
    return command(x, bus(x, v->in), TRB_TYPE(TRB_CONFIGURE) | (u32)v->slot << 24);
}

static int id_of(const usb_pipe_t *p) { return (p->address & 15) * 2 + (p->address & USB_IN ? 1 : 0); }
static ep_t *ep_of(usb_pipe_t *p) { return &((xdev_t *)p->dev->hc)->ep[id_of(p)]; }

static bool open(usb_pipe_t *p) {
    xhci_t *x = p->dev->host->hc;
    xdev_t *v = p->dev->hc;
    int id = id_of(p), last = id;
    if (id < 2) return false;
    ep_t *e = &v->ep[id];
    if (!e->ring.t && !ring_make(x, &e->ring)) return false;
    for (int i = id; i < 32; i++) if (v->ep[i].open) last = i;
    start_input(x, v, e->open ? 1u << id : 0, 1 | 1u << id);
    u32 *s = part(x, v->in, 1);
    s[0] = (s[0] & ~(31u << 27)) | (u32)last << 27;
    fill_ep(x, v, id, p->kind, p->address & USB_IN, p->packet, p->kind == USB_INTERRUPT ? interval_of(p->dev, p->interval) : 0);
    e->busy = false;
    e->open = command(x, bus(x, v->in), TRB_TYPE(TRB_CONFIGURE) | (u32)v->slot << 24);
    return e->open;
}

static void unstick(xhci_t *x, xdev_t *v, int id) {
    ep_t *e = &v->ep[id];
    u32 target = (u32)v->slot << 24 | (u32)id << 16;
    int state = part(x, v->out, id)[0] & 7;
    if (state == 2) command(x, 0, TRB_TYPE(TRB_RESET_EP) | target);
    else if (state == 1) command(x, 0, TRB_TYPE(TRB_STOP_EP) | target);
    e->busy = false;
    command(x, bus(x, &e->ring.t[e->ring.at]) | e->ring.cycle, TRB_TYPE(TRB_SET_DEQUEUE) | target);
}

static void cancel(usb_pipe_t *p) { unstick(p->dev->host->hc, p->dev->hc, id_of(p)); }
static void close(usb_pipe_t *p) { if (ep_of(p)->busy) cancel(p); }

static bool submit(usb_pipe_t *p, void *data, int len) {
    xhci_t *x = p->dev->host->hc;
    ep_t *e = ep_of(p);
    if (e->busy || x->dead || !e->open) return false;
    e->busy = true;
    e->want = len;
    e->missing = 0;
    e->last = ring_put(x, &e->ring, bus(x, data), len, TRB_TYPE(TRB_NORMAL) | TRB_IOC | TRB_ISP);
    mmio_w32(x->bell + ((xdev_t *)p->dev->hc)->slot * 4, id_of(p));
    return true;
}

static int poll(usb_pipe_t *p) {
    ep_t *e = ep_of(p);
    take_events(p->dev->host->hc);
    return e->busy ? USB_WAITING : e->result;
}

static int control(usb_dev_t *d, const usb_setup_t *s, void *data) {
    xhci_t *x = d->host->hc;
    xdev_t *v = d->hc;
    ep_t *e = &v->ep[1];
    bool in = s->type & USB_IN;
    u64 bytes;
    if (x->dead) return USB_FAILED;
    memcpy(&bytes, s, 8);
    e->busy = true;
    e->want = s->length;
    e->missing = 0;
    ring_put(x, &e->ring, bytes, 8, TRB_TYPE(TRB_SETUP) | TRB_IDT | (s->length ? in ? 3u << 16 : 2u << 16 : 0));
    if (s->length) ring_put(x, &e->ring, bus(x, data), s->length, TRB_TYPE(TRB_DATA) | TRB_ISP | (in ? TRB_IN : 0));
    e->last = ring_put(x, &e->ring, 0, 0, TRB_TYPE(TRB_STATUS) | TRB_IOC | (s->length && in ? 0 : TRB_IN));
    mmio_w32(x->bell + v->slot * 4, 1);
    u64 end = now_ms() + 1000;
    while (e->busy && now_ms() < end) take_events(x);
    if (e->busy) { unstick(x, v, 1); return USB_FAILED; }
    if (e->result < 0) unstick(x, v, 1);
    return e->result;
}

static int port_state(usb_host_t *h, int port) {
    static const u8 speeds[] = {0, USB_FULL, USB_LOW, USB_HIGH, USB_SUPER, USB_SUPER, USB_SUPER, USB_SUPER};
    xhci_t *x = h->hc;
    u64 at = x->op + OP_PORT + port * 16;
    u32 v = mmio_r32(at);
    if (x->dead || v == 0xFFFFFFFF) return -1;
    if (v & PORT_CHANGES) mmio_w32(at, (v & PORT_KEEP) | (v & PORT_CHANGES));
    if (!(v & PORT_HERE) || (h->at[port] && (v & PORT_CONNECT_CHANGE || !(v & PORT_ENABLED)))) return -1;
    if (h->at[port] || h->tries[port] >= USB_TRIES) return 0;
    h->tries[port]++;
    sleep_ms(100);
    v = mmio_r32(at);
    if (!(v & PORT_ENABLED)) {
        mmio_w32(at, (v & PORT_KEEP) | PORT_RESET);
        u64 end = now_ms() + 300;
        do { sleep_ms(5); v = mmio_r32(at); } while ((v & PORT_RESET || !(v & PORT_ENABLED)) && now_ms() < end);
        sleep_ms(20);
    }
    mmio_w32(at, (v & PORT_KEEP) | (v & PORT_CHANGES));
    return v & PORT_ENABLED ? speeds[MIN(v >> 10 & 15, 7)] : 0;
}

static const usb_host_ops_t ops = {port_state, attach, packet_size, detach, make_hub, control, open, close, submit, poll, cancel};

static bool wait_bits(u64 at, u32 mask, u32 want, u32 ms) {
    u64 end = now_ms() + ms;
    while ((mmio_r32(at) & mask) != want) { if (now_ms() > end) return false; cpu_relax(); }
    return true;
}

static void take_from_firmware(u64 base, u32 params) {
    for (u32 at = (params >> 16) * 4; at;) {
        u32 v = mmio_r32(base + at);
        if ((v & 255) == 1) {
            mmio_w32(base + at, v | 1u << 24);
            if (!wait_bits(base + at, 1u << 16, 0, 1000)) mmio_w32(base + at, (v & ~(1u << 16)) | 1u << 24);
            mmio_w32(base + at + 4, (mmio_r32(base + at + 4) & 0x1F1FEE) | 0xE0000000u);
        }
        u32 next = v >> 8 & 255;
        at = next ? at + next * 4 : 0;
    }
}

static bool make_memory(xhci_t *x, u32 params2) {
    int count = (params2 >> 27 & 31) | (params2 >> 21 & 31) << 5;
    x->slots = (u64 *)dma_page();
    x->events = (trb_t *)dma_page();
    u64 *table = (u64 *)dma_page();
    if (!x->slots || !x->events || !table || !ring_make(x, &x->command) || count > SCRATCH_MAX) return false;
    if (count) {
        u64 *list = (u64 *)dma_page();
        if (!list) return false;
        for (int i = 0; i < count; i++) {
            u8 *page = dma_page();
            if (!page) return false;
            list[i] = bus(x, page);
        }
        x->slots[0] = bus(x, list);
    }
    x->event_cycle = 1;
    table[0] = bus(x, x->events);
    table[1] = RING;
    mmio_w32(x->run + 0x28, 1);
    mmio_w64(x->run + 0x38, bus(x, x->events) | 8);
    mmio_w64(x->run + 0x30, bus(x, table));
    return true;
}

void xhci_init(pci_dev_t *p) {
    u64 base = pci_bar_mem(p, 0);
    if (!base || (GAMMA_BITS == 32 && base >> 32)) { klog("usb: the USB 3 controller is above 4 GB and needs the 64-bit edition"); return; }
    pci_enable(p);
    if (xhci_start(base, 0)) p->works = "Ready to use";
}

bool xhci_start(u64 base, u64 dma_base) {
    u32 params1 = mmio_r32(base + 4), params3 = mmio_r32(base + 0x10);
    if (!(params3 & 1) && (dma_base + boot.heap_base + boot.heap_size) >> 32) { klog("usb: this USB 3 controller cannot reach all of the memory and was not used"); return false; }
    u32 room = mmio_r32(base) & 255;
    if (room < 32 || room & 3) { klog("usb: the USB 3 controller at %llx gives no sensible answer", base); return false; }
    xhci_t *x = kcalloc(sizeof *x);
    x->dma_base = dma_base;
    x->op = base + room;
    x->bell = base + (mmio_r32(base + 0x14) & ~3u);
    x->run = base + (mmio_r32(base + 0x18) & ~31u);
    x->context = params3 & 4 ? 64 : 32;
    take_from_firmware(base, params3);
    mmio_w32(x->op + OP_CMD, mmio_r32(x->op + OP_CMD) & ~1u);
    wait_bits(x->op + OP_STATUS, STATUS_HALTED, STATUS_HALTED, 100);
    mmio_w32(x->op + OP_CMD, 2);
    sleep_ms(2);
    if (!wait_bits(x->op + OP_CMD, 2, 0, 1000) || !wait_bits(x->op + OP_STATUS, STATUS_BUSY, 0, 1000)) { klog("usb: the USB 3 controller did not reset"); return false; }
    mmio_w32(x->op + OP_CONFIG, MIN(params1 & 255, (u32)SLOTS));
    if (!make_memory(x, mmio_r32(base + 8))) { klog("usb: not enough memory for the USB 3 controller"); return false; }
    mmio_w64(x->op + OP_DCBAA, bus(x, x->slots));
    mmio_w64(x->op + OP_CRCR, bus(x, x->command.t) | 1);
    mmio_w32(x->op + OP_CMD, 1);
    if (!wait_bits(x->op + OP_STATUS, STATUS_HALTED, 0, 100) || mmio_r32(x->op + OP_STATUS) & STATUS_DEAD) { klog("usb: the USB 3 controller did not start"); return false; }
    int ports = params1 >> 24;
    for (int i = 0; i < ports; i++) {
        u64 at = x->op + OP_PORT + i * 16;
        mmio_w32(at, (mmio_r32(at) & PORT_KEEP) | PORT_POWER);
    }
    sleep_ms(50);
    if (!usb_add_host(&ops, x, "usb3", ports)) return false;
    klog("usb3: xHCI controller, %d ports", ports);
    return true;
}
