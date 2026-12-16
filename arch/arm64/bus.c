#include "board.h"

#define WINDOWS 6
#define FIRST_PORT 0x1000
#define PORT_ROOM 0x10000
#define HEAD_KIND 0x0C
#define FIRST_WINDOW 0x10

static bool here(int bus, int dev, int fn) { return board.pci && ((u64)bus << 20 | dev << 15 | fn << 12) < board.pci_size; }
static u64 place(int bus, int dev, int fn, int off) { return board.pci + ((u64)bus << 20 | dev << 15 | fn << 12 | (off & 0xFFC)); }

u32 pci_read(int bus, int dev, int fn, int off) { return here(bus, dev, fn) ? mmio_r32(place(bus, dev, fn, off)) : 0xFFFFFFFF; }
void pci_write(int bus, int dev, int fn, int off, u32 v) { if (here(bus, dev, fn)) mmio_w32(place(bus, dev, fn, off), v); }

void board_pci(void) {
    u64 memory = board.memory_base, ports = FIRST_PORT;
    for (int i = 0; i < pci_count; i++) {
        pci_dev_t *d = &pci_devs[i];
        if (pci_cfg(d, HEAD_KIND) >> 16 & 0x7F) continue;
        for (int w = 0; w < WINDOWS; w++) {
            int at = FIRST_WINDOW + w * 4;
            pci_cfg_write(d, at, 0xFFFFFFFF);
            u32 bits = pci_cfg(d, at);
            if (!bits) continue;
            bool port = bits & 1, wide = !port && (bits >> 1 & 3) == 2;
            u64 *next = port ? &ports : &memory, size = ~(bits & (port ? ~3u : ~15u)) + 1u;
            if (port) size &= 0xFFFF;
            u64 base = (*next + size - 1) & ~(size - 1);
            bool fits = size && base + size <= (port ? PORT_ROOM : board.memory_base + board.memory_size);
            pci_cfg_write(d, at, fits ? (u32)base : 0);
            if (wide) { pci_cfg_write(d, at + 4, 0); w++; }
            if (fits) *next = base + size;
            else klog("pci: no room for a part of %04x:%04x", d->vendor, d->device);
        }
    }
}
