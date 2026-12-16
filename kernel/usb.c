#include "usb.h"

#define HOSTS 8
#define DEVICES 32
#define HUB_PORTS 15
#define HUB_DEPTH 5
#define POLL_MS 100
#define TO_HUB 0x20
#define TO_PORT 0x23

static usb_host_t hosts[HOSTS];
static int nhosts;
static usb_dev_t *devices[DEVICES];
static u8 *scratch;

const char *usb_speed_name(int speed) {
    static const char *const names[] = {"?", "1.5 Mbit/s", "12 Mbit/s", "480 Mbit/s", "5 Gbit/s or more"};
    return names[speed >= USB_LOW && speed <= USB_SUPER ? speed : 0];
}

int usb_list(int i, const usb_dev_t **out) {
    for (; i < DEVICES; i++) if (devices[i]) { *out = devices[i]; return i + 1; }
    return 0;
}

usb_host_t *usb_add_host(const usb_host_ops_t *ops, void *hc, const char *name, int ports) {
    if (nhosts == HOSTS) return NULL;
    usb_host_t *h = &hosts[nhosts++];
    h->ops = ops;
    h->hc = hc;
    h->ports = MIN(ports, USB_PORTS);
    strlcpy(h->name, name, sizeof h->name);
    return h;
}

int usb_ask(usb_dev_t *d, u8 type, u8 request, u16 value, u16 index, void *data, u16 len) {
    usb_setup_t s = {type, request, value, index, len};
    if (len > PAGE_BYTES) return USB_FAILED;
    if (len && !(type & USB_IN)) memcpy(scratch, data, len);
    int n = d->host->ops->control(d, &s, scratch);
    if (n > 0 && type & USB_IN) memcpy(data, scratch, MIN(n, len));
    return n;
}

bool usb_submit(usb_pipe_t *p, void *data, int len) { return p->dev->host->ops->submit(p, data, len); }
int usb_result(usb_pipe_t *p) { return p->dev->host->ops->poll(p); }

int usb_move(usb_pipe_t *p, void *data, int len, u32 timeout_ms) {
    if (!usb_submit(p, data, len)) return USB_FAILED;
    u64 end = now_ms() + timeout_ms;
    for (;;) {
        int n = usb_result(p);
        if (n != USB_WAITING) return n;
        if (now_ms() > end) { p->dev->host->ops->cancel(p); return USB_FAILED; }
        cpu_relax();
    }
}

bool usb_clear_stall(usb_pipe_t *p) {
    p->dev->host->ops->cancel(p);
    return usb_ask(p->dev, 2, REQ_CLEAR_FEATURE, 0, p->address, NULL, 0) >= 0;
}

static const u8 *next_desc(const u8 *at, int *left) {
    if (*left < 2 || at[0] < 2 || at[0] > *left) { *left = 0; return NULL; }
    *left -= at[0];
    return at + at[0];
}

bool usb_next_interface(const usb_dev_t *d, usb_interface_t *it) {
    const u8 *at = it->at ? it->at : d->desc;
    int left = it->at ? it->left : d->desc_len;
    for (at = next_desc(at, &left); at && left >= 9; at = next_desc(at, &left))
        if (at[1] == DESC_INTERFACE && at[0] >= 9) {
            *it = (usb_interface_t){at, left, at[2], at[3], at[5], at[6], at[7]};
            return true;
        }
    return false;
}

const u8 *usb_class_desc(const usb_interface_t *it, int type, int sub) {
    int left = it->left;
    for (const u8 *at = next_desc(it->at, &left); at && left >= 3 && at[0] <= left && at[1] != DESC_INTERFACE; at = next_desc(at, &left))
        if (at[1] == type && (sub < 0 || at[2] == sub)) return at;
    return NULL;
}

usb_pipe_t *usb_pipe(usb_dev_t *d, const usb_interface_t *from, int kind, int direction) {
    int left = from->left;
    for (const u8 *at = next_desc(from->at, &left); at && left >= 7 && at[0] <= left && at[1] != DESC_INTERFACE; at = next_desc(at, &left)) {
        if (at[1] != DESC_ENDPOINT || at[0] < 7 || (at[3] & 3) != kind || (at[2] & USB_IN) != direction) continue;
        usb_pipe_t *p = kcalloc(sizeof *p);
        *p = (usb_pipe_t){d, at[2], kind, at[6], (u16)((at[4] | at[5] << 8) & 0x7FF), NULL};
        if (p->packet && d->host->ops->open(p)) return p;
        kfree(p);
        return NULL;
    }
    return NULL;
}

void usb_pipe_free(usb_pipe_t *p) {
    if (!p) return;
    p->dev->host->ops->close(p);
    kfree(p);
}

void usb_string(usb_dev_t *d, int index, char *out, int n) {
    u8 s[255];
    int k = 0;
    *out = 0;
    if (!index) return;
    int got = usb_ask(d, USB_IN, REQ_DESCRIPTOR, DESC_STRING << 8 | index, 0x409, s, sizeof s);
    if (got < 2) return;
    got = MIN(got, s[0]);
    for (int i = 2; i + 1 < got && k < n - 1; i += 2) out[k++] = s[i + 1] || s[i] < 32 || s[i] > 126 ? '?' : (char)s[i];
    while (k && out[k - 1] == ' ') k--;
    out[k] = 0;
}

bool usb_function(usb_dev_t *d, void *state, void (*poll)(void *), void (*gone)(void *)) {
    if (d->nfunctions == USB_FUNCTIONS) return false;
    d->functions[d->nfunctions++] = (usb_function_t){state, poll, gone};
    return true;
}

typedef struct { usb_dev_t *dev; int ports; usb_dev_t *at[HUB_PORTS + 1]; u8 tries[HUB_PORTS + 1]; u64 next; } hub_t;
enum { PORT_HERE = 1, PORT_ON = 2, PORT_LOW = 0x200, PORT_HIGH = 0x400 };
enum { CHANGED_CONNECT = 1, CHANGED_RESET = 16 };
enum { FEATURE_RESET = 4, FEATURE_POWER = 8, CLEAR_CONNECT = 16, CLEAR_RESET = 20, SET_DEPTH = 12 };

static bool hub_status(hub_t *h, int port, u16 st[2]) { return usb_ask(h->dev, USB_IN | TO_PORT, 0, 0, port, st, 4) == 4; }
static void hub_set(hub_t *h, int port, int feature) { usb_ask(h->dev, TO_PORT, REQ_SET_FEATURE, feature, port, NULL, 0); }
static void hub_clear(hub_t *h, int port, int feature) { usb_ask(h->dev, TO_PORT, REQ_CLEAR_FEATURE, feature, port, NULL, 0); }

static void hub_connect(hub_t *h, int port) {
    u16 st[2];
    sleep_ms(100);
    hub_set(h, port, FEATURE_RESET);
    u64 end = now_ms() + 500;
    do {
        sleep_ms(10);
        if (!hub_status(h, port, st)) return;
    } while (!(st[1] & CHANGED_RESET) && now_ms() < end);
    hub_clear(h, port, CLEAR_RESET);
    if (!(st[0] & PORT_ON)) return;
    sleep_ms(10);
    int speed = h->dev->speed == USB_SUPER ? USB_SUPER : st[0] & PORT_LOW ? USB_LOW : st[0] & PORT_HIGH ? USB_HIGH : USB_FULL;
    h->at[port] = usb_attach(h->dev->host, h->dev, port, speed);
}

static void hub_poll(void *state) {
    hub_t *h = state;
    if (now_ms() < h->next) return;
    h->next = now_ms() + 2 * POLL_MS;
    for (int port = 1; port <= h->ports; port++) {
        u16 st[2];
        if (!hub_status(h, port, st)) return;
        if (st[1] & CHANGED_CONNECT) {
            hub_clear(h, port, CLEAR_CONNECT);
            if (h->at[port]) { usb_detach(h->at[port]); h->at[port] = NULL; }
            h->tries[port] = 0;
        }
        if (!(st[0] & PORT_HERE) || h->at[port] || h->tries[port] >= USB_TRIES) continue;
        h->tries[port]++;
        hub_connect(h, port);
    }
}

static void hub_gone(void *state) {
    hub_t *h = state;
    for (int i = 1; i <= h->ports; i++) if (h->at[i]) usb_detach(h->at[i]);
    kfree(h);
}

static bool hub_start(usb_dev_t *d) {
    u8 desc[16] = {0};
    bool super = d->speed == USB_SUPER;
    if (d->depth >= HUB_DEPTH) return false;
    if (usb_ask(d, USB_IN | TO_HUB, REQ_DESCRIPTOR, (super ? 0x2A : 0x29) << 8, 0, desc, super ? 12 : 9) < 7) return false;
    hub_t *h = kcalloc(sizeof *h);
    h->dev = d;
    h->ports = MIN(desc[2], HUB_PORTS);
    if (super) usb_ask(d, TO_HUB, SET_DEPTH, d->depth, 0, NULL, 0);
    if ((d->host->ops->make_hub && !d->host->ops->make_hub(d, h->ports, desc[3] >> 5 & 3)) || !usb_function(d, h, hub_poll, hub_gone)) {
        kfree(h);
        return false;
    }
    for (int i = 1; i <= h->ports; i++) hub_set(h, i, FEATURE_POWER);
    h->next = now_ms() + desc[5] * 2 + POLL_MS;
    return true;
}

static int take_address(usb_host_t *h) {
    for (int i = 1; i < 128; i++) if (!(h->used[i / 32] & (1u << i % 32))) { h->used[i / 32] |= 1u << i % 32; return i; }
    return 0;
}

static bool first_contact(usb_dev_t *d, u8 *desc) {
    d->packet0 = d->speed == USB_SUPER ? 512 : d->speed == USB_HIGH ? 64 : 8;
    if (!d->host->ops->attach(d)) return false;
    if (usb_ask(d, USB_IN, REQ_DESCRIPTOR, DESC_DEVICE << 8, 0, desc, 8) < 8) return false;
    int size = d->speed == USB_SUPER ? 1 << (desc[7] & 15) : desc[7];
    if (size != d->packet0) {
        if (size != 8 && size != 16 && size != 32 && size != 64) return false;
        d->packet0 = size;
        if (d->host->ops->packet_size && !d->host->ops->packet_size(d)) return false;
    }
    if (!d->address) {
        int address = take_address(d->host);
        if (!address || usb_ask(d, 0, REQ_SET_ADDRESS, address, 0, NULL, 0) < 0) return false;
        d->address = address;
        sleep_ms(5);
    }
    return usb_ask(d, USB_IN, REQ_DESCRIPTOR, DESC_DEVICE << 8, 0, desc, 18) == 18;
}

static bool read_config(usb_dev_t *d, int i) {
    u8 head[9];
    if (usb_ask(d, USB_IN, REQ_DESCRIPTOR, DESC_CONFIG << 8 | i, 0, head, 9) < 9) return false;
    int len = head[2] | head[3] << 8;
    if (len < 9 || len > PAGE_BYTES) return false;
    u8 *all = kmalloc_try(len);
    if (!all) return false;
    int got = usb_ask(d, USB_IN, REQ_DESCRIPTOR, DESC_CONFIG << 8 | i, 0, all, len);
    if (got < 9) { kfree(all); return false; }
    kfree(d->desc);
    d->desc = all;
    d->desc_len = got;
    d->config = all[5];
    return true;
}

static bool has_plain_ethernet(usb_dev_t *d) {
    usb_interface_t it = {0};
    while (usb_next_interface(d, &it)) if (it.cls == 2 && it.sub == 6) return true;
    return false;
}

static bool choose_config(usb_dev_t *d, int count) {
    for (int i = 1; i < count; i++) if (read_config(d, i) && has_plain_ethernet(d)) return true;
    return read_config(d, 0);
}

static void start_functions(usb_dev_t *d, int cls) {
    if (cls == 9) { if (!hub_start(d)) klog("usb: the hub %s did not start", d->name); return; }
    usb_interface_t it = {0};
    int known = 0, last = -1;
    while (usb_next_interface(d, &it)) {
        if (it.number == last) continue;
        bool ok = it.cls == 3 ? hid_start(d, &it) : it.cls == 8 ? usbdisk_start(d, &it) : usbnet_start(d, &it);
        if (ok) { known++; last = it.number; }
    }
    if (!known) klog("usb: no driver for %s (%04x:%04x)", d->name, d->vendor, d->product);
}

static void forget(usb_dev_t *d) {
    for (int i = 0; i < DEVICES; i++) if (devices[i] == d) devices[i] = NULL;
    d->host->ops->detach(d);
    if (d->address) d->host->used[d->address / 32] &= ~(1u << d->address % 32);
    kfree(d->desc);
    kfree(d);
}

usb_dev_t *usb_attach(usb_host_t *h, usb_dev_t *hub, int port, int speed) {
    int slot = 0;
    while (slot < DEVICES && devices[slot]) slot++;
    if (slot == DEVICES) { klog("usb: too many devices"); return NULL; }
    usb_dev_t *d = kcalloc(sizeof *d);
    devices[slot] = d;
    d->host = h;
    d->hub = hub;
    d->speed = speed;
    d->root_port = hub ? hub->root_port : port;
    if (hub) {
        d->depth = hub->depth + 1;
        d->route = hub->route | (u32)port << (4 * hub->depth);
        d->splitter = hub->splitter;
        d->splitter_port = hub->splitter_port;
        if (speed < USB_HIGH && hub->speed == USB_HIGH) { d->splitter = hub; d->splitter_port = port; }
    }
    u8 desc[18];
    if (!first_contact(d, desc)) {
        klog("%s: a device on port %d did not answer", h->name, port);
        forget(d);
        return NULL;
    }
    d->vendor = desc[8] | desc[9] << 8;
    d->product = desc[10] | desc[11] << 8;
    usb_string(d, desc[15], d->name, sizeof d->name);
    if (!d->name[0]) strlcpy(d->name, desc[4] == 9 ? "USB hub" : "USB device", sizeof d->name);
    if (!choose_config(d, desc[17]) || usb_ask(d, 0, REQ_SET_CONFIG, d->config, 0, NULL, 0) < 0) {
        klog("%s: %s could not be set up", h->name, d->name);
        forget(d);
        return NULL;
    }
    klog("%s: %s (%04x:%04x), %s", h->name, d->name, d->vendor, d->product, usb_speed_name(speed));
    start_functions(d, desc[4]);
    return d;
}

void usb_detach(usb_dev_t *d) {
    klog("%s: %s was unplugged", d->host->name, d->name);
    for (int i = 0; i < d->nfunctions; i++) d->functions[i].gone(d->functions[i].state);
    forget(d);
}

static void poll_ports(void) {
    for (int i = 0; i < nhosts; i++) {
        usb_host_t *h = &hosts[i];
        for (int port = 0; port < h->ports; port++) {
            int speed = h->ops->port(h, port);
            if (speed < 0) {
                if (h->at[port]) usb_detach(h->at[port]);
                h->at[port] = NULL;
                h->tries[port] = 0;
            }
            else if (speed) h->at[port] = usb_attach(h, NULL, port + 1, speed);
        }
    }
}

void usb_poll(void) {
    static bool inside;
    static u64 next;
    if (inside || !nhosts) return;
    inside = true;
    for (int i = 0; i < DEVICES; i++)
        for (int k = 0; devices[i] && k < devices[i]->nfunctions; k++) {
            usb_function_t *f = &devices[i]->functions[k];
            if (f->poll) f->poll(f->state);
        }
    if (now_ms() >= next) {
        poll_ports();
        next = now_ms() + POLL_MS;
    }
    inside = false;
}

void usb_init(void) {
    static const struct { int prog; void (*start)(pci_dev_t *); } kinds[] = {{0x30, xhci_init}, {0x20, ehci_init}, {0x00, uhci_init}};
    scratch = dma_page();
    if (!scratch) { klog("usb: there is not enough memory"); return; }
    for (int k = 0; k < (int)(sizeof kinds / sizeof kinds[0]); k++) {
        pci_dev_t *p;
        for (int i = 0; (p = pci_find_class(0xC, 3, kinds[k].prog, i)); i++) kinds[k].start(p);
    }
    if (pci_find_class(0xC, 3, 0x10, 0)) klog("usb: there is no driver for this computer's OHCI controller");
    board_usb();
    u64 end = now_ms() + 400;
    while (nhosts && now_ms() < end) usb_poll();
}
