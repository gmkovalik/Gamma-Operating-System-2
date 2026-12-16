#include "gamma.h"

#define BUS_WINDOW 0x80
#define PCI_CORE 0x18002000
#define CARD_MEMORY 0x40000000
#define ROM 0x1000
#define DEVICE 0x00
#define MAC_CONTROL 0xA8
#define LAZY 0x100
#define TX_CONTROL 0x200
#define TX_RING 0x204
#define TX_LAST 0x208
#define TX_STATUS 0x20C
#define RX_CONTROL 0x210
#define RX_RING 0x214
#define RX_LAST 0x218
#define RX_STATUS 0x21C
#define RX_CONFIG 0x400
#define RX_LONGEST 0x404
#define TX_LONGEST 0x408
#define PHY_CONTROL 0x410
#define PHY_DATA 0x414
#define MAC_STATUS 0x41C
#define FILTER_LOW 0x420
#define FILTER_HIGH 0x424
#define FILTER 0x428
#define ENABLE 0x42C
#define TX_MODE 0x430
#define TX_MARK 0x434
#define COUNTERS 0x438
#define PCI_BURST 0x108
#define BUS_ERRORS 0xF90
#define BUS_LINES 0xF94
#define CORE_LOW 0xF98
#define CORE_HIGH 0xF9C

#define RX_COUNT 64
#define TX_COUNT 32
#define BUFFER 2048
#define FRONT 30
#define RX_ROOM 1600
#define RX_ERRORS 0x0F
#define LAST_IN_TABLE 0x10000000
#define WHOLE_FRAME 0xE0000000
#define PHY_LOOK_MS 500

enum { CORE_RESET = 1, CORE_REJECT = 2, CORE_CLOCK = 0x10000, CORE_FORCE = 0x20000 };
enum { PHY_BASIC, PHY_STATE, PHY_OFFER = 4, PHY_RESULT = 24, PHY_LIGHTS = 26, PHY_TRAFFIC = 27 };

typedef struct { u32 control, at; } slot_t;

static u64 regs;
static slot_t *rx, *tx;
static u8 *rx_data, *tx_data;
static int rx_at, tx_at, phy;
static bool linked;
static u64 look_at;

static u32 rd(u32 r) { return mmio_r32(regs + r); }
static void wr(u32 r, u32 v) { mmio_w32(regs + r, v); }
static void set(u32 r, u32 v) { wr(r, v); rd(r); io_wait(); }

static bool wait_bits(u32 r, u32 bits, bool want, int ms) {
    u64 end = now_ms() + ms;
    while (!(rd(r) & bits) == want) if (now_ms() > end) return false;
    return true;
}

static bool phy_ask(u32 operation, int reg, u16 value) {
    wr(MAC_STATUS, 1);
    wr(PHY_DATA, 0x40020000 | operation << 28 | (u32)phy << 23 | (u32)reg << 18 | value);
    return wait_bits(MAC_STATUS, 1, true, 3);
}
static u16 phy_read(int reg) { return phy_ask(2, reg, 0) ? (u16)rd(PHY_DATA) : 0xFFFF; }
static void phy_write(int reg, u16 v) { if (!phy_ask(1, reg, v)) klog("net: the Broadcom card did not answer"); }

static void reset_core(void) {
    if ((rd(CORE_LOW) & (CORE_RESET | CORE_REJECT | CORE_CLOCK)) == CORE_CLOCK) {
        wr(LAZY, 0);
        wr(ENABLE, 2);
        wait_bits(ENABLE, 2, false, 5);
        wr(TX_CONTROL, 0);
        if (rd(RX_STATUS) & 0xF0000) wait_bits(RX_STATUS, 0x2000, true, 5);
        wr(RX_CONTROL, 0);
    }
    if (!(rd(CORE_LOW) & CORE_RESET)) {
        wr(CORE_LOW, CORE_REJECT | CORE_CLOCK);
        wait_bits(CORE_LOW, CORE_REJECT, true, 50);
        wait_bits(CORE_HIGH, 4, false, 50);
        set(CORE_LOW, CORE_FORCE | CORE_CLOCK | CORE_REJECT | CORE_RESET);
        set(CORE_LOW, CORE_REJECT | CORE_RESET);
    }
    set(CORE_LOW, CORE_RESET | CORE_CLOCK | CORE_FORCE);
    if (rd(CORE_HIGH) & 1) wr(CORE_HIGH, 0);
    u32 errors = rd(BUS_ERRORS);
    if (errors & 0x60000) wr(BUS_ERRORS, errors & ~0x60000u);
    set(CORE_LOW, CORE_CLOCK | CORE_FORCE);
    set(CORE_LOW, CORE_CLOCK);
}

static void set_filter(const u8 *mac, int at) {
    wr(FILTER_LOW, (u32)mac[2] << 24 | mac[3] << 16 | mac[4] << 8 | mac[5]);
    wr(FILTER_HIGH, 0x10000 | mac[0] << 8 | mac[1]);
    wr(FILTER, 8 | (u32)at << 16);
    wait_bits(FILTER, 0x80000000, false, 3);
}

static bool send(nic_t *n, const void *frame, int len) {
    int next = (tx_at + 1) % TX_COUNT;
    u64 end = now_ms() + 50;
    if (len > BUFFER) return false;
    while ((int)((rd(TX_STATUS) & 0xFFF) / sizeof(slot_t)) == next) if (now_ms() > end) return false;
    u8 *to = tx_data + tx_at * BUFFER;
    memcpy(to, frame, len);
    if (len < 60) { memset(to + len, 0, 60 - len); len = 60; }
    tx[tx_at] = (slot_t){WHOLE_FRAME | (next ? 0 : LAST_IN_TABLE) | len, (u32)phys(to) + CARD_MEMORY};
    __asm__ volatile("" ::: "memory");
    tx_at = next;
    wr(TX_LAST, tx_at * sizeof(slot_t));
    return true;
}

static int receive(nic_t *n, void *out, int max) {
    if ((int)((rd(RX_STATUS) & 0xFFF) / sizeof(slot_t)) == rx_at) return 0;
    u8 *b = rx_data + rx_at * BUFFER;
    volatile u16 *head = (u16 *)b;
    int len = head[0];
    for (int i = 0; i < 10 && !len; i++) { io_wait(); len = head[0]; }
    bool good = len > 4 && len <= RX_ROOM && !(head[1] & RX_ERRORS);
    len = MIN(len - 4, max);
    if (good) memcpy(out, b + FRONT, len);
    head[0] = head[1] = 0;
    wr(RX_LAST, rx_at * sizeof(slot_t));
    rx_at = (rx_at + 1) % RX_COUNT;
    return good ? len : -1;
}

static bool link(nic_t *n) {
    if (now_ms() < look_at) return linked;
    look_at = now_ms() + PHY_LOOK_MS;
    u16 state = phy_read(PHY_STATE), result = phy_read(PHY_RESULT);
    if (state == 0xFFFF) return linked;
    if (state & 4 && !linked) wr(TX_MODE, (rd(TX_MODE) & ~1u) | (result & 1));
    return linked = state & 4;
}

void b44_init(pci_dev_t *p) {
    regs = pci_bar_mem(p, 0);
    if (!regs) return;
    pci_enable(p);
    u8 rom[128], none[6] = {0};
    for (int i = 0; i < 128; i += 2) { u16 v = mmio_r16(regs + ROM + i); rom[i] = v; rom[i + 1] = v >> 8; }
    u8 mac[6] = {rom[79], rom[78], rom[81], rom[80], rom[83], rom[82]};
    if (mac[0] & 1 || !memcmp(mac, none, 6)) { klog("net: the Broadcom card has no valid address"); return; }
    phy = rom[90] & 31;
    rx = kmalloc_aligned(4096, 4096);
    tx = kmalloc_aligned(4096, 4096);
    rx_data = kmalloc_aligned(RX_COUNT * BUFFER, 4096);
    tx_data = kmalloc_aligned(TX_COUNT * BUFFER, 4096);
    if (phys(tx_data) + TX_COUNT * BUFFER > CARD_MEMORY) { klog("net: the Broadcom card cannot reach memory above 1 GB"); return; }

    u32 window = pci_cfg(p, BUS_WINDOW);
    pci_cfg_write(p, BUS_WINDOW, PCI_CORE);
    wr(BUS_LINES, rd(BUS_LINES) | 2);
    wr(PCI_BURST, rd(PCI_BURST) | 12);
    pci_cfg_write(p, BUS_WINDOW, window);
    reset_core();
    set(PHY_CONTROL, 0x8D);
    u32 device = rd(DEVICE);
    if (!(device & 0x400)) set(ENABLE, 8);
    else if (device & 0x8000) { set(DEVICE, device & ~0x8000u); sleep_ms(1); }
    phy_write(PHY_BASIC, 0x8000);
    sleep_ms(1);
    for (int i = 0; i < 50 && phy_read(PHY_BASIC) & 0x8000; i++) sleep_ms(1);
    phy_write(PHY_LIGHTS, phy_read(PHY_LIGHTS) & 0x7FFF);
    phy_write(PHY_TRAFFIC, phy_read(PHY_TRAFFIC) | 0x40);
    phy_write(PHY_OFFER, 0x1E1);
    phy_write(PHY_BASIC, 0x1200);

    wr(MAC_CONTROL, 0xE1);
    wr(LAZY, 1 << 24);
    wr(FILTER, 0);
    set_filter(mac, 0);
    for (int i = 1; i < 64; i++) set_filter(none, i);
    wr(RX_CONFIG, rd(RX_CONFIG) & ~0x0Au);
    wr(FILTER, rd(FILTER) | 1);
    wr(RX_LONGEST, 1514 + 8 + 28);
    wr(TX_LONGEST, 1514 + 8 + 28);
    wr(TX_MARK, 56);
    for (int i = 0; i < RX_COUNT; i++) rx[i] = (slot_t){RX_ROOM | (i == RX_COUNT - 1 ? LAST_IN_TABLE : 0), (u32)phys(rx_data + i * BUFFER) + CARD_MEMORY};
    wr(TX_CONTROL, 1);
    wr(TX_RING, (u32)phys(tx) + CARD_MEMORY);
    wr(RX_CONTROL, 1 | FRONT << 1);
    wr(RX_RING, (u32)phys(rx) + CARD_MEMORY);
    wr(RX_LAST, (RX_COUNT - 1) * sizeof(slot_t));
    wr(COUNTERS, 1);
    wr(ENABLE, rd(ENABLE) | 1);

    nic_t *n = nic_add();
    if (!n) return;
    snprintf(n->name, sizeof n->name, "eth%d", nnics - 1);
    snprintf(n->model, sizeof n->model, "Broadcom 440x 10/100 (14e4:%04x)", p->device);
    memcpy(n->mac, mac, 6);
    n->send = send;
    n->recv = receive;
    n->link = link;
}
