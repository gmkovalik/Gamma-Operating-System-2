#include "gamma.h"

pci_dev_t pci_devs[PCI_MAX];
int pci_count;

#if !defined(__aarch64__)
u32 pci_read(int bus, int dev, int fn, int off) {
    outl(0xCF8, 0x80000000u | (bus << 16) | (dev << 11) | (fn << 8) | (off & 0xFC));
    return inl(0xCFC);
}
void pci_write(int bus, int dev, int fn, int off, u32 v) {
    outl(0xCF8, 0x80000000u | (bus << 16) | (dev << 11) | (fn << 8) | (off & 0xFC));
    outl(0xCFC, v);
}
#endif
u32 pci_cfg(pci_dev_t *d, int off) { return pci_read(d->bus, d->dev, d->fn, off); }
void pci_cfg_write(pci_dev_t *d, int off, u32 v) { pci_write(d->bus, d->dev, d->fn, off, v); }

u64 pci_bar_mem(pci_dev_t *d, int i) {
    u32 lo = pci_cfg(d, 0x10 + i * 4);
    if (lo & 1) return 0;
    u64 a = lo & ~0xFu;
    if (((lo >> 1) & 3) == 2) a |= (u64)pci_cfg(d, 0x14 + i * 4) << 32;
    paging_device(a);
    return a;
}
u16 pci_bar_io(pci_dev_t *d, int i) {
    u32 v = pci_cfg(d, 0x10 + i * 4);
    return (v & 1) ? (u16)(v & ~3u) : 0;
}

void pci_enable(pci_dev_t *d) {
    u32 c = pci_cfg(d, 0x04);
    c |= 0x7;
    c &= ~0x400u;
    pci_cfg_write(d, 0x04, c);
}

static void add(int bus, int dev, int fn) {
    u32 id = pci_read(bus, dev, fn, 0);
    if ((id & 0xFFFF) == 0xFFFF || pci_count >= PCI_MAX) return;
    pci_dev_t *d = &pci_devs[pci_count++];
    d->bus = bus; d->dev = dev; d->fn = fn;
    d->vendor = id & 0xFFFF;
    d->device = id >> 16;
    u32 cls = pci_read(bus, dev, fn, 8);
    d->cls = cls >> 24;
    d->sub = (cls >> 16) & 0xFF;
    d->prog = (cls >> 8) & 0xFF;
}

void pci_init(void) {
    pci_count = 0;
    for (int bus = 0; bus < 256; bus++)
        for (int dev = 0; dev < 32; dev++) {
            u32 id = pci_read(bus, dev, 0, 0);
            if ((id & 0xFFFF) == 0xFFFF) continue;
            add(bus, dev, 0);
            if (pci_read(bus, dev, 0, 0x0C) & 0x00800000)
                for (int fn = 1; fn < 8; fn++) add(bus, dev, fn);
        }
    board_pci();
}

pci_dev_t *pci_find_class(int cls, int sub, int prog, int nth) {
    for (int i = 0; i < pci_count; i++) {
        pci_dev_t *d = &pci_devs[i];
        if (d->cls == cls && d->sub == sub && (prog < 0 || d->prog == prog) && nth-- == 0) return d;
    }
    return NULL;
}

const char *pci_class_name(pci_dev_t *d) {
    switch (d->cls) {
    case 1: return d->sub == 1 ? "IDE disk controller" : d->sub == 6 ? "SATA (AHCI) controller" : d->sub == 8 ? "NVMe disk controller" : "storage controller";
    case 2: return d->sub == 0 ? "Ethernet controller" : d->sub == 0x80 ? "network controller (Wi-Fi)" : "network controller";
    case 3: return "display adapter";
    case 4: return d->sub == 3 ? "sound (HD Audio)" : "multimedia device";
    case 6: return d->sub == 0 ? "host bridge" : d->sub == 1 ? "ISA bridge" : d->sub == 4 ? "PCI bridge" : "bridge";
    case 0xC: return d->sub == 3 ? (d->prog == 0x30 ? "USB 3 (xHCI) controller" : d->prog == 0x20 ? "USB 2 (EHCI) controller" : "USB 1 controller") :
                     d->sub == 5 ? "SMBus" : "serial bus controller";
    case 0xD: return "wireless controller";
    }
    return "other device";
}
