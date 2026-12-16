#include "gamma.h"
#include "wifi.h"

nic_t nics[NIC_MAX];
int nnics;

nic_t *nic_add(void) { if (nnics == NIC_MAX) return NULL; nic_t *n = &nics[nnics++]; memset(n, 0, sizeof *n); return n; }

#define E_CTRL 0x0000
#define E_STATUS 0x0008
#define E_EERD 0x0014
#define E_IMC 0x00D8
#define E_RCTL 0x0100
#define E_TCTL 0x0400
#define E_TIPG 0x0410
#define E_RDBAL 0x2800
#define E_RDBAH 0x2804
#define E_RDLEN 0x2808
#define E_RDH 0x2810
#define E_RDT 0x2818
#define E_TDBAL 0x3800
#define E_TDBAH 0x3804
#define E_TDLEN 0x3808
#define E_TDH 0x3810
#define E_TDT 0x3818
#define E_MTA 0x5200
#define E_RAL 0x5400
#define E_RAH 0x5404
#define E_NRX 32
#define E_NTX 16

typedef struct { u64 addr; u16 len, csum; u8 status, err; u16 special; } __attribute__((packed)) e_rx_t;
typedef struct { u64 addr; u16 len; u8 cso, cmd, status, css; u16 special; } __attribute__((packed)) e_tx_t;
typedef struct {
    u64 r;
    e_rx_t *rx; e_tx_t *tx;
    u8 *rxbuf, *txbuf;
    int rx_cur, tx_cur;
} e1000_t;

static bool e_send(nic_t *n, const void *f, int len) {
    e1000_t *e = n->drv;
    e_tx_t *d = &e->tx[e->tx_cur];
    if (d->cmd && !(d->status & 1)) {
        u64 end = now_ms() + 50;
        while (!(d->status & 1) && now_ms() < end) {}
        if (!(d->status & 1)) return false;
    }
    memcpy(e->txbuf + e->tx_cur * 2048, f, len);
    if (len < 60) memset(e->txbuf + e->tx_cur * 2048 + len, 0, 60 - len);
    d->addr = phys(e->txbuf + e->tx_cur * 2048);
    d->len = MAX(len, 60);
    d->cmd = 0x0B;
    d->status = 0;
    e->tx_cur = (e->tx_cur + 1) % E_NTX;
    mmio_w32(e->r + E_TDT, e->tx_cur);
    return true;
}
static int e_recv(nic_t *n, void *buf, int max) {
    e1000_t *e = n->drv;
    e_rx_t *d = &e->rx[e->rx_cur];
    if (!(d->status & 1)) return 0;
    int len = 0;
    if ((d->status & 2) && !d->err) { len = MIN((int)d->len, max); memcpy(buf, e->rxbuf + e->rx_cur * 2048, len); }
    d->status = 0;
    mmio_w32(e->r + E_RDT, e->rx_cur);
    e->rx_cur = (e->rx_cur + 1) % E_NRX;
    return len ? len : -1;
}
static bool e_link(nic_t *n) { return (mmio_r32(((e1000_t *)n->drv)->r + E_STATUS) & 2) != 0; }

static u16 e_eeprom(e1000_t *e, int addr, bool newer) {
    mmio_w32(e->r + E_EERD, newer ? ((addr << 2) | 1) : ((addr << 8) | 1));
    u64 end = now_ms() + 20;
    for (;;) {
        u32 v = mmio_r32(e->r + E_EERD);
        if (v & (newer ? 2 : 0x10)) return v >> 16;
        if (now_ms() > end) return 0;
    }
}

static void e1000_init(pci_dev_t *p) {
    u64 r = pci_bar_mem(p, 0);
    if (!r || (GAMMA_BITS == 32 && r >> 32)) return;
    pci_enable(p);
    e1000_t *e = kcalloc(sizeof(e1000_t));
    e->r = r;
    mmio_w32(r + E_IMC, 0xFFFFFFFF);
    mmio_w32(r + E_CTRL, mmio_r32(r + E_CTRL) | (1u << 26));
    sleep_ms(20);
    u64 end = now_ms() + 200;
    while ((mmio_r32(r + E_CTRL) & (1u << 26)) && now_ms() < end) {}
    mmio_w32(r + E_IMC, 0xFFFFFFFF);
    mmio_w32(r + E_CTRL, (mmio_r32(r + E_CTRL) | (1u << 6) | (1u << 5)) & ~(1u << 3) & ~(1u << 31));
    nic_t *n = nic_add();
    if (!n) return;
    u32 lo = mmio_r32(r + E_RAL), hi = mmio_r32(r + E_RAH);
    if (lo || (hi & 0xFFFF)) {
        for (int i = 0; i < 4; i++) n->mac[i] = lo >> (i * 8);
        n->mac[4] = hi; n->mac[5] = hi >> 8;
    } else {
        bool newer = p->device >= 0x10D3;
        for (int i = 0; i < 3; i++) { u16 w = e_eeprom(e, i, newer); n->mac[i * 2] = w; n->mac[i * 2 + 1] = w >> 8; }
        mmio_w32(r + E_RAL, n->mac[0] | n->mac[1] << 8 | n->mac[2] << 16 | (u32)n->mac[3] << 24);
    }
    mmio_w32(r + E_RAH, n->mac[4] | n->mac[5] << 8 | (1u << 31));
    for (int i = 0; i < 128; i++) mmio_w32(r + E_MTA + i * 4, 0);
    e->rx = kmalloc_aligned(sizeof(e_rx_t) * E_NRX, 128);
    e->tx = kmalloc_aligned(sizeof(e_tx_t) * E_NTX, 128);
    e->rxbuf = kmalloc_aligned(2048 * E_NRX, 16);
    e->txbuf = kmalloc_aligned(2048 * E_NTX, 16);
    for (int i = 0; i < E_NRX; i++) e->rx[i].addr = phys(e->rxbuf + i * 2048);
    mmio_w32(r + E_RDBAL, (u32)phys(e->rx)); mmio_w32(r + E_RDBAH, (u32)(phys(e->rx) >> 32));
    mmio_w32(r + E_RDLEN, sizeof(e_rx_t) * E_NRX);
    mmio_w32(r + E_RDH, 0); mmio_w32(r + E_RDT, E_NRX - 1);
    mmio_w32(r + E_RCTL, (1u << 1) | (1u << 15) | (1u << 26));
    mmio_w32(r + E_TDBAL, (u32)phys(e->tx)); mmio_w32(r + E_TDBAH, (u32)(phys(e->tx) >> 32));
    mmio_w32(r + E_TDLEN, sizeof(e_tx_t) * E_NTX);
    mmio_w32(r + E_TDH, 0); mmio_w32(r + E_TDT, 0);
    mmio_w32(r + E_TCTL, (1u << 1) | (1u << 3) | (0x0Fu << 4) | (0x40u << 12));
    mmio_w32(r + E_TIPG, 0x0060200A);
    snprintf(n->name, sizeof n->name, "eth%d", nnics - 1);
    snprintf(n->model, sizeof n->model, "Intel PRO/1000 (8086:%04x)", p->device);
    n->drv = e;
    n->send = e_send;
    n->recv = e_recv;
    n->link = e_link;
}

typedef struct { u16 io; u8 *rx, *tx; int rx_off, tx_cur; } rtl_t;
#define RTL_RXSIZE 8192

static bool rtl_send(nic_t *n, const void *f, int len) {
    rtl_t *r = n->drv;
    u16 tsd = r->io + 0x10 + r->tx_cur * 4;
    u32 st = inl(tsd);
    if (st && !(st & (1u << 13))) {
        u64 end = now_ms() + 50;
        while (!(inl(tsd) & (1u << 13)) && now_ms() < end) {}
    }
    u8 *b = r->tx + r->tx_cur * 2048;
    memcpy(b, f, len);
    if (len < 60) { memset(b + len, 0, 60 - len); len = 60; }
    outl(r->io + 0x20 + r->tx_cur * 4, (u32)phys(b));
    outl(tsd, len);
    r->tx_cur = (r->tx_cur + 1) % 4;
    return true;
}
static int rtl_recv(nic_t *n, void *buf, int max) {
    rtl_t *r = n->drv;
    if (inb(r->io + 0x37) & 1) return 0;
    u8 *h = r->rx + r->rx_off;
    u16 status = h[0] | h[1] << 8, len = h[2] | h[3] << 8;
    int got = -1;
    if ((status & 1) && len >= 4 && len <= 1518 + 4) {
        got = MIN(len - 4, max);
        for (int i = 0; i < got; i++) ((u8 *)buf)[i] = r->rx[r->rx_off + 4 + i];
    }
    r->rx_off = (r->rx_off + len + 4 + 3) & ~3;
    r->rx_off %= RTL_RXSIZE;
    outw(r->io + 0x38, (u16)(r->rx_off - 16));
    return got;
}
static bool rtl_link(nic_t *n) { return !(inb(((rtl_t *)n->drv)->io + 0x58) & 4); }

static void rtl8139_init(pci_dev_t *p) {
    u16 io = pci_bar_io(p, 0);
    if (!io) return;
    pci_enable(p);
    outb(io + 0x52, 0);
    outb(io + 0x37, 0x10);
    u64 end = now_ms() + 200;
    while ((inb(io + 0x37) & 0x10) && now_ms() < end) {}
    rtl_t *r = kcalloc(sizeof(rtl_t));
    r->io = io;
    r->rx = kmalloc_aligned(RTL_RXSIZE + 16 + 1536, 16);
    r->tx = kmalloc_aligned(2048 * 4, 16);
    outl(io + 0x30, (u32)phys(r->rx));
    outw(io + 0x3C, 0);
    outl(io + 0x44, 0x0E | 0x80);
    outb(io + 0x37, 0x0C);
    nic_t *n = nic_add();
    if (!n) return;
    for (int i = 0; i < 6; i++) n->mac[i] = inb(io + i);
    snprintf(n->name, sizeof n->name, "eth%d", nnics - 1);
    strlcpy(n->model, "Realtek RTL8139", sizeof n->model);
    n->drv = r;
    n->send = rtl_send;
    n->recv = rtl_recv;
    n->link = rtl_link;
}

void b44_init(pci_dev_t *p);

void nic_init(void) {
    for (int i = 0; i < pci_count; i++) {
        pci_dev_t *p = &pci_devs[i];
        if (p->cls != 2) continue;
        int before = nnics;
        if (p->vendor == 0x8086 && p->sub == 0) e1000_init(p);
        else if (p->vendor == 0x10EC && p->device == 0x8139) rtl8139_init(p);
        else if (p->vendor == 0x14E4 && (p->device == 0x4401 || p->device == 0x4402 || p->device == 0x170C)) b44_init(p);
        else if (p->vendor == 0x8086 && (p->device == 0x4220 || p->device == 0x4221 || p->device == 0x1043 || p->device == 0x4223 || p->device == 0x4224)) { ipw_start(p); continue; }
        if (nnics > before) {
            nic_t *n = &nics[nnics - 1];
            p->works = "Ready to use";
            klog("%s: %s, address %02x:%02x:%02x:%02x:%02x:%02x", n->name, n->model, n->mac[0], n->mac[1], n->mac[2], n->mac[3], n->mac[4], n->mac[5]);
        } else {
            klog("net: no driver yet for %04x:%04x (%s)", p->vendor, p->device, pci_class_name(p));
        }
    }
    board_net();
    if (!nnics) klog("net: no network card with a driver");
}
