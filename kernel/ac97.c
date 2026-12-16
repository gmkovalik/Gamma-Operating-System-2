#include "sound.h"

#define MIX_RESET 0x00
#define MIX_MASTER 0x02
#define MIX_PHONES 0x04
#define MIX_WAVE 0x18
#define MIX_POWER 0x26
#define MIX_EXTENDED 0x28
#define MIX_EXTENDED_ON 0x2A
#define MIX_RATE 0x2C
#define OUT_LIST 0x10
#define OUT_NOW 0x14
#define OUT_LAST 0x15
#define OUT_STATUS 0x16
#define OUT_LEFT 0x18
#define OUT_CONTROL 0x1B
#define GLOBAL 0x2C
#define GLOBAL_STATUS 0x30
#define CODEC_READY 0x100
#define LEGACY_PORTS 0x41

typedef struct { u32 at; u16 samples, flags; } piece_t;

static u16 mixer, bus;
static piece_t *pieces;
static sound_card_t card = {.name = "AC'97 sound"};

static void run(bool on) {
    if (!on) { outb(bus + OUT_CONTROL, 0); return; }
    outb(bus + OUT_CONTROL, 2);
    for (int i = 0; i < 1000 && inb(bus + OUT_CONTROL) & 2; i++) io_wait();
    outl(bus + OUT_LIST, (u32)phys(pieces));
    outb(bus + OUT_LAST, SOUND_PIECES - 1);
    outb(bus + OUT_CONTROL, 1);
}

static u32 position(void) {
    int now, left, again = inb(bus + OUT_NOW);
    do {
        now = again;
        left = inw(bus + OUT_LEFT);
        again = inb(bus + OUT_NOW);
    } while (now != again);
    outb(bus + OUT_LAST, (now + SOUND_PIECES - 1) % SOUND_PIECES);
    outw(bus + OUT_STATUS, 0x1C);
    return now * SOUND_PIECE + SOUND_PIECE - MIN(left * 2, SOUND_PIECE);
}

const sound_card_t *ac97_start(pci_dev_t *p) {
    if (p->vendor == 0x8086) pci_cfg_write(p, LEGACY_PORTS & ~3, pci_cfg(p, LEGACY_PORTS & ~3) | 1u << 8);
    mixer = pci_bar_io(p, 0);
    bus = pci_bar_io(p, 1);
    if (!mixer || !bus) return NULL;
    pci_enable(p);
    outl(bus + GLOBAL, 2);
    u64 end = now_ms() + 1000;
    while (!(inl(bus + GLOBAL_STATUS) & CODEC_READY)) if (now_ms() > end) { klog("sound: the AC'97 chip did not answer"); return NULL; }
    outw(mixer + MIX_RESET, 0);
    sleep_ms(20);
    outw(mixer + MIX_POWER, 0);
    outw(mixer + MIX_MASTER, 0);
    outw(mixer + MIX_PHONES, 0);
    outw(mixer + MIX_WAVE, 0x0808);
    if (inw(mixer + MIX_EXTENDED) & 1) {
        outw(mixer + MIX_EXTENDED_ON, inw(mixer + MIX_EXTENDED_ON) | 1);
        outw(mixer + MIX_RATE, SOUND_RATE);
    }
    card.ring = kmalloc_aligned(SOUND_RING, SOUND_PIECE);
    pieces = kmalloc_aligned(SOUND_PIECES * sizeof *pieces, 16);
    if (phys(card.ring) >> 32) return NULL;
    for (int i = 0; i < SOUND_PIECES; i++) pieces[i] = (piece_t){(u32)phys(card.ring + i * SOUND_PIECE), SOUND_PIECE / 2, 0};
    card.run = run;
    card.position = position;
    return &card;
}
