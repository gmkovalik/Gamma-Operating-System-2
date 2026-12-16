#include "usb.h"

#define UNITS 2
#define FRAME_MAX 1514
#define TIMEOUT 500
#define SUB_ETHERNET 6
#define SUB_NCM 13
#define DESC_UNION 6
#define DESC_ETHERNET 15
#define TO_INTERFACE 0x21
#define PACKET_FILTER 0x43
#define FILTER 0x0E
#define NOTICE_LINK 0

#define SEND_COMMAND 0
#define GET_ANSWER 1
enum { R_PACKET = 1, R_START = 2, R_QUERY = 4, R_SET = 5, R_REPORT = 7, R_ALIVE = 8 };
#define R_DONE 0x80000000u
#define R_ADDRESS 0x01010101u
#define R_FILTER 0x0001010Eu
#define R_FILTER_BITS 0x0D
#define R_HEAD 44
#define R_LINK_UP 0x4001000Bu
#define R_LINK_DOWN 0x4001000Cu

typedef struct {
    usb_dev_t *dev;
    usb_pipe_t *in, *out, *notice;
    nic_t *nic;
    u8 *rx, *tx, *note;
    int interface, have, at;
    bool rndis, waiting, note_waiting, link;
    u32 id;
} unit_t;

static unit_t units[UNITS];

static int command(unit_t *u, u32 *m, u32 len) {
    u8 answer[512];
    m[1] = len;
    m[2] = ++u->id;
    if (usb_ask(u->dev, TO_INTERFACE, SEND_COMMAND, 0, u->interface, m, len) < 0) return USB_FAILED;
    u64 end = now_ms() + TIMEOUT;
    while (now_ms() < end) {
        int n = usb_ask(u->dev, USB_IN | TO_INTERFACE, GET_ANSWER, 0, u->interface, answer, sizeof answer);
        u32 *a = (u32 *)answer;
        if (n >= 16 && a[0] == (m[0] | R_DONE) && a[2] == u->id) {
            if (a[3]) return USB_FAILED;
            memcpy(m, answer, MIN(n, 128));
            return MIN(n, 128);
        }
        sleep_ms(5);
    }
    return USB_FAILED;
}

static bool rndis_start(unit_t *u, u8 *mac) {
    u32 m[32] = {R_START, 0, 0, 1, 0, USB_TRANSFER_MAX};
    if (command(u, m, 24) < 0) return false;
    memset(m, 0, sizeof m);
    m[0] = R_QUERY;
    m[3] = R_ADDRESS;
    int n = command(u, m, 28);
    if (n < 0 || m[4] < 6 || m[5] > 128 - 14 || (int)m[5] + 14 > n) return false;
    memcpy(mac, (u8 *)m + 8 + m[5], 6);
    memset(m, 0, sizeof m);
    m[0] = R_SET;
    m[3] = R_FILTER;
    m[4] = 4;
    m[5] = 20;
    m[7] = R_FILTER_BITS;
    return command(u, m, 32) >= 0;
}

static bool read_address(usb_dev_t *d, const usb_interface_t *it, u8 *mac) {
    const u8 *desc = usb_class_desc(it, DESC_CLASS, DESC_ETHERNET);
    char text[16];
    if (!desc || desc[0] < 13) return false;
    usb_string(d, desc[3], text, sizeof text);
    if (strlen(text) != 12) return false;
    for (int i = 0; i < 12; i++) {
        char c = tolower(text[i]);
        if (!isdigit(c) && (c < 'a' || c > 'f')) return false;
        mac[i / 2] = mac[i / 2] << 4 | (c <= '9' ? c - '0' : c - 'a' + 10);
    }
    return true;
}

static bool send(nic_t *n, const void *frame, int len) {
    unit_t *u = n->drv;
    int head = u->rndis ? R_HEAD : 0;
    if (!u->dev || len > FRAME_MAX) return false;
    if (u->rndis) {
        u32 *h = (u32 *)u->tx;
        memset(h, 0, R_HEAD);
        h[0] = R_PACKET;
        h[1] = R_HEAD + len;
        h[2] = R_HEAD - 8;
        h[3] = len;
    }
    memcpy(u->tx + head, frame, len);
    int total = head + len, sent = usb_move(u->out, u->tx, total, TIMEOUT);
    if (sent == USB_STALLED) usb_clear_stall(u->out);
    if (sent != total) return false;
    if (!u->rndis && total % u->out->packet == 0) usb_move(u->out, u->tx, 0, TIMEOUT);
    return true;
}

static int next_packet(unit_t *u, void *buf, int max) {
    int left = u->have - u->at;
    u8 *p = u->rx + u->at;
    if (!u->rndis) { u->at = u->have; memcpy(buf, p, MIN(left, max)); return MIN(left, max); }
    u32 h[4];
    if (left < R_HEAD) { u->at = u->have; return -1; }
    memcpy(h, p, sizeof h);
    if (h[0] != R_PACKET || h[1] < R_HEAD || h[1] > (u32)left || h[2] > h[1] - 8 || h[3] > h[1] - 8 - h[2]) { u->at = u->have; return -1; }
    u->at += h[1];
    memcpy(buf, p + 8 + h[2], MIN(h[3], (u32)max));
    return MIN(h[3], (u32)max);
}

static int receive(nic_t *n, void *buf, int max) {
    unit_t *u = n->drv;
    if (!u->dev) return 0;
    if (u->at < u->have) return next_packet(u, buf, max);
    if (u->waiting) {
        int got = usb_result(u->in);
        if (got == USB_WAITING) return 0;
        u->waiting = false;
        if (got == USB_STALLED) usb_clear_stall(u->in);
        u->at = 0;
        u->have = MAX(got, 0);
        if (got > 0) return next_packet(u, buf, max);
    }
    u->waiting = usb_submit(u->in, u->rx, u->rndis ? USB_TRANSFER_MAX : 2048);
    return 0;
}

static bool link(nic_t *n) { unit_t *u = n->drv; return u->dev && u->link; }

static void poll(void *state) {
    unit_t *u = state;
    if (!u->notice) return;
    if (u->note_waiting) {
        int n = usb_result(u->notice);
        if (n == USB_WAITING) return;
        u->note_waiting = false;
        if (n == USB_STALLED) usb_clear_stall(u->notice);
        if (n >= 8 && !u->rndis && u->note[1] == NOTICE_LINK) u->link = u->note[2];
        if (n > 0 && u->rndis) {
            u8 answer[512];
            u32 *a = (u32 *)answer;
            int k = usb_ask(u->dev, USB_IN | TO_INTERFACE, GET_ANSWER, 0, u->interface, answer, sizeof answer);
            if (k >= 12 && a[0] == R_REPORT) u->link = a[2] == R_LINK_DOWN ? false : a[2] == R_LINK_UP ? true : u->link;
        }
    }
    u->note_waiting = usb_submit(u->notice, u->note, MIN(u->notice->packet, 64));
}

static void gone(void *state) {
    unit_t *u = state;
    usb_pipe_free(u->in);
    usb_pipe_free(u->out);
    usb_pipe_free(u->notice);
    u->in = u->out = u->notice = NULL;
    u->dev = NULL;
    u->link = u->waiting = u->note_waiting = false;
    u->have = u->at = 0;
}

static bool open_data(unit_t *u, int number) {
    usb_interface_t it = {0};
    while (usb_next_interface(u->dev, &it)) {
        if (it.number != number) continue;
        int left = it.at[4];
        if (left < 2) continue;
        if (it.alt) usb_ask(u->dev, 1, REQ_SET_INTERFACE, it.alt, number, NULL, 0);
        u->in = usb_pipe(u->dev, &it, USB_BULK, USB_IN);
        u->out = usb_pipe(u->dev, &it, USB_BULK, 0);
        return u->in && u->out;
    }
    return false;
}

static bool add_nic(unit_t *u, const u8 *mac) {
    if (!u->nic) u->nic = nic_add();
    if (!u->nic) { klog("usb: too many network cards"); return false; }
    nic_t *n = u->nic;
    if (!n->name[0]) snprintf(n->name, sizeof n->name, "usbnet%d", (int)(u - units));
    strlcpy(n->model, u->dev->name, sizeof n->model);
    memcpy(n->mac, mac, 6);
    n->drv = u;
    n->send = send;
    n->recv = receive;
    n->link = link;
    klog("%s: %s, address %02x:%02x:%02x:%02x:%02x:%02x", n->name, n->model, mac[0], mac[1], mac[2], mac[3], mac[4], mac[5]);
    return true;
}

bool usbnet_start(usb_dev_t *d, const usb_interface_t *it) {
    bool ethernet = it->cls == 2 && it->sub == SUB_ETHERNET;
    bool rndis = (it->cls == 2 && it->sub == 2 && it->protocol == 255) || (it->cls == 0xE0 && it->sub == 1 && it->protocol == 3) || (it->cls == 0xEF && it->sub == 4 && it->protocol == 1);
    if (it->cls == 2 && it->sub == SUB_NCM) klog("usb: %s uses the NCM way of sending packets, which Gamma does not know yet", d->name);
    if (!ethernet && !rndis) return false;
    unit_t *u = units;
    while (u < units + UNITS && u->dev) u++;
    if (u == units + UNITS) { klog("usb: too many USB network adapters"); return false; }
    if (!u->rx) { u->rx = dma_alloc(USB_TRANSFER_MAX, USB_TRANSFER_MAX); u->tx = dma_page(); u->note = dma_page(); }
    if (!u->tx || !u->note) return false;
    u->dev = d;
    u->rndis = rndis;
    u->interface = it->number;
    const u8 *both = usb_class_desc(it, DESC_CLASS, DESC_UNION);
    u8 mac[6] = {0};
    u->notice = usb_pipe(d, it, USB_INTERRUPT, USB_IN);
    bool ok = rndis ? rndis_start(u, mac) : read_address(d, it, mac);
    ok = ok && open_data(u, both && both[0] >= 5 ? both[4] : it->number + 1);
    if (ok && ethernet) usb_ask(d, TO_INTERFACE, PACKET_FILTER, FILTER, it->number, NULL, 0);
    if (ok && add_nic(u, mac) && usb_function(d, u, poll, gone)) { u->link = true; return true; }
    klog("usb: the network adapter %s did not start", d->name);
    gone(u);
    return false;
}
