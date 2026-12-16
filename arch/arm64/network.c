#include "board.h"
#include "../../kernel/crypto.h"

#define CONTROL 0x000
#define CONFIG 0x004
#define STATE 0x008
#define WIRING 0x00C
#define DMA_CONFIG 0x010
#define SEND_STATE 0x014
#define RECEIVE_LIST 0x018
#define SEND_LIST 0x01C
#define RECEIVE_STATE 0x020
#define INTERRUPTS_OFF 0x02C
#define PHY 0x034
#define ADDRESS_LOW 0x088
#define ADDRESS_HIGH 0x08C
#define DESIGN_1 0x280
#define DESIGN_6 0x294
#define SEND_OTHER 0x440
#define RECEIVE_OTHER 0x480
#define SEND_LIST_HIGH 0x4C8
#define RECEIVE_LIST_HIGH 0x4D4

#define RECEIVE_ON 4u
#define SEND_ON 8u
#define PHY_ON 0x10u
#define CLEAR_COUNTS 0x20u
#define SEND_NOW 0x200u
#define SPEED_100 1u
#define BOTH_WAYS 2u
#define LONG_FRAMES 0x100u
#define SPEED_1000 0x400u
#define DROP_CHECK (1u << 17)
#define PHY_CLOCK (5u << 18)
#define PHY_IDLE 4u
#define WIRING_RGMII 1u
#define WIDE_ADDRESSES (1u << 30)
#define DMA_USUAL (3u << 8 | 1u << 10 | 16u)

#define RINGS_RX 64
#define RINGS_TX 16
#define ROOM 2048
#define OWNED 1u
#define LAST_RX 2u
#define LAST_TX (1u << 30)
#define SENT (1u << 31)
#define FRAME_END (1u << 15)
#define WHOLE (3u << 14)
#define SHORTEST 60

enum { PHY_CONTROL, PHY_STATE, PHY_ID, PHY_OFFER = 4, PHY_PARTNER, PHY_GIGA = 9, PHY_GIGA_STATE };
#define PHY_AGREE 0x1200
#define PHY_LINKED 4
#define PHY_READY 0x20
#define OFFER_100 0x1E1
#define OFFER_GIGA 0x300
#define GIGA_BOTH 0x800
#define GIGA_HALF 0x400
#define PHYS 32

#define PI_RESET_PIN 4
#define PI_BANK 0x4000
#define PI_PIN_SIMPLE 5
#define PI_SET 0x2000
#define PI_CLEAR 0x3000
#define PI_OUT 0
#define PI_OUT_ON 4
#define PI_PAD_OFF 0x80u

typedef struct { volatile u32 at, state, high, unused; } ring_t;
typedef struct {
    u64 r, dma_base, checked;
    ring_t *rx, *tx, *idle;
    u8 *rx_data, *tx_data;
    int rx_next, tx_next, phy;
    bool linked;
} gem_t;

static u64 bus(const gem_t *g, const volatile void *p) { return g->dma_base + phys((const void *)p); }

static bool phy_wait(gem_t *g) {
    u64 end = now_ms() + 10;
    while (!(mmio_r32(g->r + STATE) & PHY_IDLE)) if (now_ms() > end) return false;
    return true;
}

static int phy_read(gem_t *g, int phy, int at) {
    mmio_w32(g->r + PHY, 0x60020000u | (u32)phy << 23 | (u32)at << 18);
    return phy_wait(g) ? (int)(mmio_r32(g->r + PHY) & 0xFFFF) : 0xFFFF;
}

static void phy_write(gem_t *g, int at, u32 v) {
    mmio_w32(g->r + PHY, 0x50020000u | (u32)g->phy << 23 | (u32)at << 18 | v);
    phy_wait(g);
}

static bool phy_find(gem_t *g) {
    for (int i = 0; i < PHYS; i++) {
        int id = phy_read(g, i, PHY_ID);
        if (id && id != 0xFFFF) { g->phy = i; return true; }
    }
    return false;
}

static void pi_phy_reset(void) {
    u64 pins, simple, pads;
    int node = tree_find("raspberrypi,rp1-gpio", -1);
    if (node < 0 || !tree_place(node, 0, &pins, NULL) || !tree_place(node, 1, &simple, NULL) || !tree_place(node, 2, &pads, NULL)) return;
    u64 pad = pads + PI_BANK + 4 + PI_RESET_PIN * 4;
    simple += PI_BANK;
    mmio_w32(simple + PI_CLEAR + PI_OUT, 1u << PI_RESET_PIN);
    mmio_w32(simple + PI_SET + PI_OUT_ON, 1u << PI_RESET_PIN);
    mmio_w32(pad, mmio_r32(pad) & ~PI_PAD_OFF);
    mmio_w32(pins + PI_BANK + PI_RESET_PIN * 8 + 4, PI_PIN_SIMPLE);
    sleep_ms(10);
    mmio_w32(simple + PI_SET + PI_OUT, 1u << PI_RESET_PIN);
    sleep_ms(50);
}

static void set_speed(gem_t *g) {
    int giga = phy_read(g, g->phy, PHY_GIGA_STATE), both = phy_read(g, g->phy, PHY_PARTNER) & OFFER_100;
    u32 v = mmio_r32(g->r + CONFIG) & ~(SPEED_100 | BOTH_WAYS | SPEED_1000);
    if (giga & (GIGA_BOTH | GIGA_HALF)) v |= SPEED_1000 | (giga & GIGA_BOTH ? BOTH_WAYS : 0);
    else if (both & 0x180) v |= SPEED_100 | (both & 0x100 ? BOTH_WAYS : 0);
    else if (both & 0x40) v |= BOTH_WAYS;
    mmio_w32(g->r + CONFIG, v);
    klog("net: cable connected, %d Mbit/s", v & SPEED_1000 ? 1000 : v & SPEED_100 ? 100 : 10);
}

static bool gem_link(nic_t *n) {
    gem_t *g = n->drv;
    if (g->checked && now_ms() - g->checked < 500) return g->linked;
    g->checked = now_ms();
    int state = phy_read(g, g->phy, PHY_STATE);
    bool linked = state != 0xFFFF && state & PHY_LINKED && state & PHY_READY;
    if (linked && !g->linked) set_speed(g);
    return g->linked = linked;
}

static bool gem_send(nic_t *n, const void *frame, int len) {
    gem_t *g = n->drv;
    ring_t *t = &g->tx[g->tx_next];
    u8 *to = g->tx_data + g->tx_next * ROOM;
    u64 end = now_ms() + 50;
    if (len > ROOM) return false;
    while (!(t->state & SENT)) if (now_ms() > end) return false;
    memcpy(to, frame, len);
    if (len < SHORTEST) memset(to + len, 0, SHORTEST - len);
    t->at = (u32)bus(g, to);
    t->high = (u32)(bus(g, to) >> 32);
    barrier();
    t->state = MAX(len, SHORTEST) | FRAME_END | (g->tx_next == RINGS_TX - 1 ? LAST_TX : 0);
    g->tx_next = (g->tx_next + 1) % RINGS_TX;
    mmio_w32(g->r + CONTROL, mmio_r32(g->r + CONTROL) | SEND_NOW);
    return true;
}

static int gem_receive(nic_t *n, void *buf, int max) {
    gem_t *g = n->drv;
    ring_t *t = &g->rx[g->rx_next];
    if (!(t->at & OWNED)) return 0;
    barrier();
    u32 state = t->state;
    int len = (state & WHOLE) == WHOLE ? MIN((int)(state & 0xFFF), max) : 0;
    if (len) memcpy(buf, g->rx_data + g->rx_next * ROOM, len);
    t->state = 0;
    barrier();
    t->at &= ~OWNED;
    g->rx_next = (g->rx_next + 1) % RINGS_RX;
    return len ? len : -1;
}

static void list_at(gem_t *g, int low, int high, const ring_t *list) {
    mmio_w32(g->r + low, (u32)bus(g, list));
    mmio_w32(g->r + high, (u32)(bus(g, list) >> 32));
}

static void make_lists(gem_t *g) {
    g->rx = dma_alloc(sizeof(ring_t) * RINGS_RX, PAGE);
    g->tx = dma_alloc(sizeof(ring_t) * RINGS_TX, PAGE);
    g->idle = dma_alloc(sizeof(ring_t) * 2, PAGE);
    g->rx_data = dma_alloc(RINGS_RX * ROOM, PAGE);
    g->tx_data = dma_alloc(RINGS_TX * ROOM, PAGE);
    for (int i = 0; i < RINGS_RX; i++) {
        u64 at = bus(g, g->rx_data + i * ROOM);
        g->rx[i].high = (u32)(at >> 32);
        g->rx[i].at = (u32)at | (i == RINGS_RX - 1 ? LAST_RX : 0);
    }
    for (int i = 0; i < RINGS_TX; i++) g->tx[i].state = SENT | (i == RINGS_TX - 1 ? LAST_TX : 0);
    g->idle[0].at = OWNED | LAST_RX;
    g->idle[1].state = SENT | LAST_TX;
    list_at(g, RECEIVE_LIST, RECEIVE_LIST_HIGH, g->rx);
    list_at(g, SEND_LIST, SEND_LIST_HIGH, g->tx);
    u32 others = mmio_r32(g->r + DESIGN_6) & 0xFE;
    for (int i = 1; i < 8; i++) {
        if (!(others & 1u << i)) continue;
        mmio_w32(g->r + RECEIVE_OTHER + (i - 1) * 4, (u32)bus(g, &g->idle[0]));
        mmio_w32(g->r + SEND_OTHER + (i - 1) * 4, (u32)bus(g, &g->idle[1]));
    }
}

static void read_address(int node, u8 mac[6]) {
    static const u8 none[6];
    int len;
    const u8 *given = tree_value(node, "local-mac-address", &len);
    if (given && len == 6 && memcmp(given, none, 6)) memcpy(mac, given, 6);
    else if (!pi_address(mac)) { rng_bytes(mac, 6); mac[0] = (mac[0] & ~1) | 2; }
}

void network_start(int node, u64 dma_base) {
    u64 at;
    nic_t *n = tree_place(node, 0, &at, NULL) ? nic_add() : NULL;
    if (!n) return;
    gem_t *g = kcalloc(sizeof *g);
    g->r = at;
    g->dma_base = dma_base;
    read_address(node, n->mac);
    mmio_w32(at + CONTROL, CLEAR_COUNTS);
    mmio_w32(at + INTERRUPTS_OFF, 0xFFFFFFFF);
    mmio_w32(at + SEND_STATE, 0xFFFFFFFF);
    mmio_w32(at + RECEIVE_STATE, 0xFFFFFFFF);
    u32 width = mmio_r32(at + DESIGN_1) >> 25 & 7;
    mmio_w32(at + CONFIG, PHY_CLOCK | DROP_CHECK | LONG_FRAMES | SPEED_100 | BOTH_WAYS | (width >= 4 ? 2u : width == 2 ? 1u : 0u) << 21);
    mmio_w32(at + ADDRESS_LOW, n->mac[0] | n->mac[1] << 8 | n->mac[2] << 16 | (u32)n->mac[3] << 24);
    mmio_w32(at + ADDRESS_HIGH, n->mac[4] | n->mac[5] << 8);
    mmio_w32(at + DMA_CONFIG, DMA_USUAL | WIDE_ADDRESSES | (u32)(ROOM / 64) << 16);
    if (board.pi5) mmio_w32(at + WIRING, WIRING_RGMII);
    make_lists(g);
    mmio_w32(at + CONTROL, PHY_ON);
    if (board.pi5 && !phy_find(g)) pi_phy_reset();
    if (phy_find(g)) {
        phy_write(g, PHY_OFFER, OFFER_100);
        phy_write(g, PHY_GIGA, OFFER_GIGA);
        phy_write(g, PHY_CONTROL, PHY_AGREE);
    } else klog("net: the network socket's chip does not answer");
    mmio_w32(at + CONTROL, PHY_ON | RECEIVE_ON | SEND_ON);
    snprintf(n->name, sizeof n->name, "eth%d", nnics - 1);
    strlcpy(n->model, "Cadence Gigabit Ethernet", sizeof n->model);
    n->drv = g;
    n->send = gem_send;
    n->recv = gem_receive;
    n->link = gem_link;
    klog("%s: %s, address %02x:%02x:%02x:%02x:%02x:%02x", n->name, n->model, n->mac[0], n->mac[1], n->mac[2], n->mac[3], n->mac[4], n->mac[5]);
}
