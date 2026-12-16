#include "gamma.h"

disk_t disks[DISK_MAX];
int ndisks;
part_t parts[PART_MAX];
int nparts;

void disk_renew(disk_t *d) {
    static u32 serial;
    d->serial = ++serial;
}

disk_t *disk_add(void) {
    int i = 0;
    while (i < ndisks && disks[i].read) i++;
    if (i == DISK_MAX) return NULL;
    if (i == ndisks) ndisks++;
    disk_t *d = &disks[i];
    memset(d, 0, sizeof *d);
    disk_renew(d);
    return d;
}

void disk_forget_parts(disk_t *d) {
    for (int i = 0; i < nparts; i++) if (parts[i].disk == d) memset(&parts[i], 0, sizeof parts[i]);
    while (nparts && !parts[nparts - 1].disk) nparts--;
}

void disk_remove(disk_t *d) {
    disk_forget_parts(d);
    memset(d, 0, sizeof *d);
    while (ndisks && !disks[ndisks - 1].read) ndisks--;
}
static bool on_disk(disk_t *d, u64 lba, u64 n) { return lba < d->sectors && n <= d->sectors - lba; }
bool disk_read(disk_t *d, u64 lba, u32 n, void *buf) { return on_disk(d, lba, n) && d->read && d->read(d, lba, n, buf); }
bool disk_write(disk_t *d, u64 lba, u32 n, const void *buf) { return on_disk(d, lba, n) && d->write && d->write(d, lba, n, buf); }

static void ata_string(char *out, const u16 *w, int words) {
    for (int i = 0; i < words; i++) { out[i * 2] = w[i] >> 8; out[i * 2 + 1] = w[i] & 0xFF; }
    out[words * 2] = 0;
    for (int i = words * 2 - 1; i >= 0 && out[i] == ' '; i--) out[i] = 0;
}

typedef struct { u16 io, ctl; u8 slave; bool lba48; } ata_t;

static bool ata_wait(ata_t *a, bool want_drq) {
    u64 end = now_ms() + 4000;
    for (;;) {
        u8 s = inb(a->io + 7);
        if (s == 0xFF) return false;
        if (!(s & 0x80)) {
            if (s & 0x21) return false;
            if (!want_drq || (s & 0x08)) return true;
        }
        if (now_ms() > end) return false;
    }
}
static void ata_delay(ata_t *a) { for (int i = 0; i < 4; i++) inb(a->ctl); }

static void ata_setup(ata_t *a, u64 lba, u32 n, u8 cmd28, u8 cmd48) {
    if (a->lba48) {
        outb(a->io + 6, 0x40 | (a->slave << 4));
        ata_delay(a);
        outb(a->io + 2, (n >> 8) & 0xFF);
        outb(a->io + 3, (lba >> 24) & 0xFF);
        outb(a->io + 4, (lba >> 32) & 0xFF);
        outb(a->io + 5, (lba >> 40) & 0xFF);
        outb(a->io + 2, n & 0xFF);
        outb(a->io + 3, lba & 0xFF);
        outb(a->io + 4, (lba >> 8) & 0xFF);
        outb(a->io + 5, (lba >> 16) & 0xFF);
        outb(a->io + 7, cmd48);
        ata_delay(a);
    } else {
        outb(a->io + 6, 0xE0 | (a->slave << 4) | ((lba >> 24) & 0x0F));
        ata_delay(a);
        outb(a->io + 2, n & 0xFF);
        outb(a->io + 3, lba & 0xFF);
        outb(a->io + 4, (lba >> 8) & 0xFF);
        outb(a->io + 5, (lba >> 16) & 0xFF);
        outb(a->io + 7, cmd28);
        ata_delay(a);
    }
}

static bool ata_read(disk_t *d, u64 lba, u32 n, void *buf) {
    ata_t *a = d->drv;
    u16 *p = buf;
    while (n) {
        u32 k = MIN(n, 128u);
        if (!ata_wait(a, false)) { klog("%s: the drive stayed busy", d->name); return false; }
        ata_setup(a, lba, k, 0x20, 0x24);
        for (u32 s = 0; s < k; s++) {
            if (!ata_wait(a, true)) { klog("%s: read error at sector %u", d->name, (u32)(lba + s)); return false; }
            for (int i = 0; i < 256; i++) *p++ = inw(a->io);
        }
        lba += k; n -= k;
    }
    return true;
}
static bool ata_write(disk_t *d, u64 lba, u32 n, const void *buf) {
    ata_t *a = d->drv;
    const u16 *p = buf;
    while (n) {
        u32 k = MIN(n, 128u);
        if (!ata_wait(a, false)) { klog("%s: the drive stayed busy", d->name); return false; }
        ata_setup(a, lba, k, 0x30, 0x34);
        for (u32 s = 0; s < k; s++) {
            if (!ata_wait(a, true)) { klog("%s: write error at sector %u", d->name, (u32)(lba + s)); return false; }
            for (int i = 0; i < 256; i++) outw(a->io, *p++);
        }
        lba += k; n -= k;
    }
    if (!ata_wait(a, false)) { klog("%s: write error", d->name); return false; }
    outb(a->io + 7, a->lba48 ? 0xEA : 0xE7);
    ata_delay(a);
    return ata_wait(a, false);
}

static void ata_probe(u16 io, u16 ctl, int slave, const char *where) {
    if (inb(io + 7) == 0xFF) return;
    ata_t t = {io, ctl, (u8)slave, false};
    outb(ctl, 0x02);
    outb(io + 6, 0xA0 | (slave << 4));
    ata_delay(&t);
    outb(io + 2, 0); outb(io + 3, 0); outb(io + 4, 0); outb(io + 5, 0);
    outb(io + 7, 0xEC);
    if (!inb(io + 7)) return;
    u64 end = now_ms() + 1500;
    while ((inb(io + 7) & 0x80) && now_ms() < end) {}
    u8 m = inb(io + 4), h = inb(io + 5);
    if ((m == 0x14 && h == 0xEB) || (m == 0x69 && h == 0x96)) { klog("ide %s %s: CD/DVD drive (not used)", where, slave ? "slave" : "master"); return; }
    if (m || h) return;
    if (!ata_wait(&t, true)) return;
    u16 id[256];
    for (int i = 0; i < 256; i++) id[i] = inw(io);
    disk_t *d = disk_add();
    if (!d) return;
    ata_t *a = kcalloc(sizeof(ata_t));
    *a = t;
    a->lba48 = (id[83] >> 10) & 1;
    d->sectors = a->lba48 ? ((u64)id[100] | (u64)id[101] << 16 | (u64)id[102] << 32 | (u64)id[103] << 48) : ((u32)id[60] | (u32)id[61] << 16);
    ata_string(d->model, id + 27, 20);
    snprintf(d->name, sizeof d->name, "ide%d", ndisks - 1);
    d->drv = a;
    d->read = ata_read;
    d->write = ata_write;
    d->removable = (id[0] >> 7) & 1;
    char sz[24];
    fmt_size(sz, sizeof sz, d->sectors * 512);
    klog("%s: %s, %s, IDE %s %s%s", d->name, d->model, sz, where, slave ? "slave" : "master", a->lba48 ? ", LBA48" : "");
}

static void ide_init(void) {
    pci_dev_t *c = pci_find_class(1, 1, -1, 0);
    u16 io0 = 0x1F0, ctl0 = 0x3F6, io1 = 0x170, ctl1 = 0x376;
    if (c) {
        pci_enable(c);
        c->works = "Ready to use";
        if (c->prog & 1) { io0 = pci_bar_io(c, 0); ctl0 = pci_bar_io(c, 1) + 2; }
        if (c->prog & 4) { io1 = pci_bar_io(c, 2); ctl1 = pci_bar_io(c, 3) + 2; }
    } else if (!OLD_PORTS || pci_find_class(1, 6, -1, 0) || pci_find_class(1, 8, -1, 0)) {
        return;
    }
    for (int s = 0; s < 2; s++) ata_probe(io0, ctl0, s, "primary");
    for (int s = 0; s < 2; s++) ata_probe(io1, ctl1, s, "secondary");
}

typedef struct {
    u64 port;
    u32 *clb;
    u8 *fis, *tbl, *bounce;
} ahci_t;
#define AHCI_BOUNCE 64

static bool ahci_settle(u64 reg, u32 bits) {
    u64 end = now_ms() + 500;
    while (mmio_r32(reg) & bits) if (now_ms() > end) return false;
    return true;
}
static void ahci_stop(u64 p) {
    mmio_w32(p + 0x18, mmio_r32(p + 0x18) & ~1u);
    ahci_settle(p + 0x18, 0x8000);
}
static bool ahci_recover(u64 p) {
    ahci_stop(p);
    mmio_w32(p + 0x30, 0xFFFFFFFF);
    mmio_w32(p + 0x10, 0xFFFFFFFF);
    if (mmio_r32(p + 0x20) & 0x88) {
        mmio_w32(p + 0x2C, (mmio_r32(p + 0x2C) & ~0xFu) | 1);
        sleep_ms(2);
        mmio_w32(p + 0x2C, mmio_r32(p + 0x2C) & ~0xFu);
        u64 end = now_ms() + 1000;
        while ((mmio_r32(p + 0x28) & 0xF) != 3) if (now_ms() > end) return false;
        mmio_w32(p + 0x30, 0xFFFFFFFF);
    }
    mmio_w32(p + 0x18, mmio_r32(p + 0x18) | 1);
    return true;
}

static bool ahci_cmd(ahci_t *a, u8 cmd, u64 lba, u32 n, bool write) {
    u64 p = a->port;
    u64 end = now_ms() + 3000;
    while ((mmio_r32(p + 0x20) & 0x88) && now_ms() < end) {}
    if (mmio_r32(p + 0x20) & 0x88) { ahci_recover(p); return false; }
    u32 *h = a->clb;
    bool has_data = n || cmd == 0xEC;
    h[0] = 5 | (write ? 1u << 6 : 0) | (has_data ? 1u << 16 : 0);
    h[1] = 0;
    h[2] = (u32)phys(a->tbl); h[3] = (u32)(phys(a->tbl) >> 32);
    u8 *f = a->tbl;
    memset(f, 0, 0x90);
    f[0] = 0x27; f[1] = 0x80; f[2] = cmd;
    f[4] = lba; f[5] = lba >> 8; f[6] = lba >> 16; f[7] = 0x40;
    f[8] = lba >> 24; f[9] = lba >> 32; f[10] = lba >> 40;
    f[12] = n; f[13] = n >> 8;
    u32 *prd = (u32 *)(a->tbl + 0x80);
    prd[0] = (u32)phys(a->bounce); prd[1] = (u32)(phys(a->bounce) >> 32);
    prd[3] = (n ? n * 512 : 512) - 1;
    mmio_w32(p + 0x10, 0xFFFFFFFF);
    mmio_w32(p + 0x38, 1);
    end = now_ms() + 5000;
    for (;;) {
        if (!(mmio_r32(p + 0x38) & 1)) break;
        if (mmio_r32(p + 0x10) & (1u << 30)) { ahci_recover(p); return false; }
        if (now_ms() > end) { ahci_recover(p); return false; }
    }
    return !(mmio_r32(p + 0x20) & 1);
}
static bool ahci_read(disk_t *d, u64 lba, u32 n, void *buf) {
    ahci_t *a = d->drv;
    u8 *o = buf;
    while (n) {
        u32 k = MIN(n, (u32)AHCI_BOUNCE);
        if (!ahci_cmd(a, 0x25, lba, k, false)) { klog("%s: read error at %u", d->name, (u32)lba); return false; }
        memcpy(o, a->bounce, k * 512);
        o += k * 512; lba += k; n -= k;
    }
    return true;
}
static bool ahci_write(disk_t *d, u64 lba, u32 n, const void *buf) {
    ahci_t *a = d->drv;
    const u8 *s = buf;
    while (n) {
        u32 k = MIN(n, (u32)AHCI_BOUNCE);
        memcpy(a->bounce, s, k * 512);
        if (!ahci_cmd(a, 0x35, lba, k, true)) { klog("%s: write error at %u", d->name, (u32)lba); return false; }
        s += k * 512; lba += k; n -= k;
    }
    if (ahci_cmd(a, 0xEA, 0, 0, false)) return true;
    klog("%s: the drive could not finish writing", d->name);
    return false;
}

static void ahci_init(pci_dev_t *c) {
    u64 abar = pci_bar_mem(c, 5);
    if (!abar || (GAMMA_BITS == 32 && abar >> 32)) return;
    pci_enable(c);
    c->works = "Ready to use";
    mmio_w32(abar + 0x04, mmio_r32(abar + 0x04) | 0x80000000u);
    u32 pi = mmio_r32(abar + 0x0C);
    for (int i = 0; i < 32; i++) {
        if (!(pi & (1u << i))) continue;
        u64 p = abar + 0x100 + i * 0x80;
        if ((mmio_r32(p + 0x28) & 0xF) != 3) continue;
        u32 sig = mmio_r32(p + 0x24);
        if (sig == 0xEB140101) { klog("sata port %d: CD/DVD drive (not used)", i); continue; }
        if (sig != 0x00000101) continue;
        mmio_w32(p + 0x18, mmio_r32(p + 0x18) & ~1u);
        u64 end = now_ms() + 500;
        while ((mmio_r32(p + 0x18) & 0x8000) && now_ms() < end) {}
        mmio_w32(p + 0x18, mmio_r32(p + 0x18) & ~0x10u);
        while ((mmio_r32(p + 0x18) & 0x4000) && now_ms() < end) {}
        ahci_t *a = kcalloc(sizeof(ahci_t));
        a->port = p;
        a->clb = kmalloc_aligned(1024, 1024);
        a->fis = kmalloc_aligned(256, 256);
        a->tbl = kmalloc_aligned(256, 128);
        a->bounce = kmalloc_aligned(AHCI_BOUNCE * 512, 4096);
        mmio_w64(p + 0x00, phys(a->clb));
        mmio_w64(p + 0x08, phys(a->fis));
        mmio_w32(p + 0x30, 0xFFFFFFFF);
        mmio_w32(p + 0x14, 0);
        mmio_w32(p + 0x18, mmio_r32(p + 0x18) | 0x10);
        mmio_w32(p + 0x18, mmio_r32(p + 0x18) | 0x01);
        if (!ahci_cmd(a, 0xEC, 0, 0, false)) { klog("sata port %d: no answer", i); continue; }
        u16 *id = (u16 *)a->bounce;
        disk_t *d = disk_add();
        if (!d) return;
        d->sectors = (u64)id[100] | (u64)id[101] << 16 | (u64)id[102] << 32 | (u64)id[103] << 48;
        if (!d->sectors) d->sectors = (u32)id[60] | (u32)id[61] << 16;
        ata_string(d->model, id + 27, 20);
        snprintf(d->name, sizeof d->name, "sata%d", ndisks - 1);
        d->drv = a;
        d->read = ahci_read;
        d->write = ahci_write;
        char sz[24];
        fmt_size(sz, sizeof sz, d->sectors * 512);
        klog("%s: %s, %s, AHCI port %d", d->name, d->model, sz, i);
    }
}

#define NQ 16
typedef struct {
    u64 r;
    u32 stride;
    u8 *asq, *acq, *iosq, *iocq, *buf;
    int asq_t, acq_h, iosq_t, iocq_h;
    int aphase, iophase;
    u16 cid;
    u32 nsid;
} nvme_t;

static bool nvme_submit(nvme_t *n, bool admin, u32 *cmd) {
    u8 *sq = admin ? n->asq : n->iosq, *cq = admin ? n->acq : n->iocq;
    int *tail = admin ? &n->asq_t : &n->iosq_t, *head = admin ? &n->acq_h : &n->iocq_h;
    int *phase = admin ? &n->aphase : &n->iophase;
    int q = admin ? 0 : 1;
    cmd[0] |= (u32)(++n->cid) << 16;
    memcpy(sq + *tail * 64, cmd, 64);
    *tail = (*tail + 1) % NQ;
    mmio_w32(n->r + 0x1000 + (2 * q) * n->stride, *tail);
    u64 end = now_ms() + 5000;
    volatile u32 *e = (volatile u32 *)(cq + *head * 16);
    while (((e[3] >> 16) & 1) != (u32)*phase) if (now_ms() > end) return false;
    u32 status = (e[3] >> 17) & 0x7FFF;
    *head = (*head + 1) % NQ;
    if (!*head) *phase ^= 1;
    mmio_w32(n->r + 0x1000 + (2 * q + 1) * n->stride, *head);
    return status == 0;
}
static bool nvme_io(disk_t *d, u8 op, u64 lba, u32 k) {
    nvme_t *n = d->drv;
    u32 c[16] = {0};
    c[0] = op;
    c[1] = n->nsid;
    c[6] = (u32)phys(n->buf); c[7] = (u32)(phys(n->buf) >> 32);
    c[10] = (u32)lba; c[11] = (u32)(lba >> 32);
    c[12] = k - 1;
    return nvme_submit(n, false, c);
}
static bool nvme_read(disk_t *d, u64 lba, u32 cnt, void *buf) {
    nvme_t *n = d->drv;
    u8 *o = buf;
    while (cnt) {
        u32 k = MIN(cnt, 8u);
        if (!nvme_io(d, 0x02, lba, k)) { klog("%s: read error at %u", d->name, (u32)lba); return false; }
        memcpy(o, n->buf, k * 512);
        o += k * 512; lba += k; cnt -= k;
    }
    return true;
}
static bool nvme_write(disk_t *d, u64 lba, u32 cnt, const void *buf) {
    nvme_t *n = d->drv;
    const u8 *s = buf;
    while (cnt) {
        u32 k = MIN(cnt, 8u);
        memcpy(n->buf, s, k * 512);
        if (!nvme_io(d, 0x01, lba, k)) { klog("%s: write error at %u", d->name, (u32)lba); return false; }
        s += k * 512; lba += k; cnt -= k;
    }
    u32 c[16] = {0};
    c[0] = 0x00;
    c[1] = n->nsid;
    return nvme_submit(n, false, c);
}

static void nvme_init(pci_dev_t *c) {
    u64 r = pci_bar_mem(c, 0);
    if (!r || (GAMMA_BITS == 32 && r >> 32)) { klog("nvme: controller is above 4 GB, needs the 64-bit edition"); return; }
    pci_enable(c);
    nvme_t *n = kcalloc(sizeof(nvme_t));
    n->r = r;
    u64 cap = mmio_r64(r);
    n->stride = 4u << ((cap >> 32) & 0xF);
    u32 timeout = ((cap >> 24) & 0xFF) * 500 + 500;
    mmio_w32(r + 0x14, mmio_r32(r + 0x14) & ~1u);
    u64 end = now_ms() + timeout;
    while ((mmio_r32(r + 0x1C) & 1) && now_ms() < end) {}
    n->asq = kmalloc_aligned(4096, 4096);
    n->acq = kmalloc_aligned(4096, 4096);
    n->iosq = kmalloc_aligned(4096, 4096);
    n->iocq = kmalloc_aligned(4096, 4096);
    n->buf = kmalloc_aligned(4096, 4096);
    n->aphase = n->iophase = 1;
    mmio_w32(r + 0x24, ((NQ - 1) << 16) | (NQ - 1));
    mmio_w64(r + 0x28, phys(n->asq));
    mmio_w64(r + 0x30, phys(n->acq));
    mmio_w32(r + 0x14, (6u << 16) | (4u << 20) | 1);
    end = now_ms() + timeout;
    while (!(mmio_r32(r + 0x1C) & 1)) {
        if ((mmio_r32(r + 0x1C) & 2) || now_ms() > end) { klog("nvme: controller did not start"); return; }
    }
    u32 cmd[16];
    memset(cmd, 0, 64);
    cmd[0] = 0x06; cmd[10] = 2;
    cmd[6] = (u32)phys(n->buf); cmd[7] = (u32)(phys(n->buf) >> 32);
    n->nsid = 1;
    if (nvme_submit(n, true, cmd) && ((u32 *)n->buf)[0]) n->nsid = ((u32 *)n->buf)[0];
    memset(cmd, 0, 64);
    cmd[0] = 0x06; cmd[10] = 1;
    cmd[6] = (u32)phys(n->buf); cmd[7] = (u32)(phys(n->buf) >> 32);
    if (!nvme_submit(n, true, cmd)) { klog("nvme: identify failed"); return; }
    char model[41];
    memcpy(model, n->buf + 24, 40);
    model[40] = 0;
    for (int i = 39; i >= 0 && model[i] == ' '; i--) model[i] = 0;
    memset(cmd, 0, 64);
    cmd[0] = 0x06; cmd[1] = n->nsid; cmd[10] = 0;
    cmd[6] = (u32)phys(n->buf); cmd[7] = (u32)(phys(n->buf) >> 32);
    if (!nvme_submit(n, true, cmd)) { klog("nvme: namespace identify failed"); return; }
    u64 nsze = *(u64 *)n->buf;
    int fmt = n->buf[26] & 0xF;
    int lbads = (*(u32 *)(n->buf + 128 + fmt * 4) >> 16) & 0xFF;
    if (lbads != 9) { klog("nvme: %s uses %d-byte sectors; only 512 is supported so far", model, 1 << lbads); return; }
    memset(cmd, 0, 64);
    cmd[0] = 0x05; cmd[6] = (u32)phys(n->iocq); cmd[7] = (u32)(phys(n->iocq) >> 32);
    cmd[10] = ((NQ - 1) << 16) | 1; cmd[11] = 1;
    if (!nvme_submit(n, true, cmd)) { klog("nvme: could not make the completion queue"); return; }
    memset(cmd, 0, 64);
    cmd[0] = 0x01; cmd[6] = (u32)phys(n->iosq); cmd[7] = (u32)(phys(n->iosq) >> 32);
    cmd[10] = ((NQ - 1) << 16) | 1; cmd[11] = (1u << 16) | 1;
    if (!nvme_submit(n, true, cmd)) { klog("nvme: could not make the submission queue"); return; }
    disk_t *d = disk_add();
    if (!d) return;
    c->works = "Ready to use";
    strlcpy(d->model, model, sizeof d->model);
    d->sectors = nsze;
    snprintf(d->name, sizeof d->name, "nvme%d", ndisks - 1);
    d->drv = n;
    d->read = nvme_read;
    d->write = nvme_write;
    char sz[24];
    fmt_size(sz, sizeof sz, nsze * 512);
    klog("%s: %s, %s, namespace %u", d->name, model, sz, n->nsid);
}

static void add_part(disk_t *d, u64 start, u64 count, const char *kind) {
    int slot = 0;
    while (slot < nparts && parts[slot].disk) slot++;
    if (slot == PART_MAX || !count || !on_disk(d, start, count)) return;
    if (slot == nparts) nparts++;
    part_t *p = &parts[slot];
    p->disk = d;
    p->start = start;
    p->count = count;
    p->index = slot;
    strlcpy(p->kind, kind, sizeof p->kind);
    char sz[24];
    fmt_size(sz, sizeof sz, count * 512);
    klog("  part%d on %s: %s, %s at sector %u", p->index, d->name, kind, sz, (u32)start);
}

static const char *mbr_kind(u8 t) {
    switch (t) {
    case 0x01: return "FAT12";
    case 0x04: case 0x06: case 0x0E: return "FAT16";
    case 0x0B: case 0x0C: return "FAT32";
    case 0x07: return "NTFS or exFAT";
    case 0x83: return "Linux";
    case 0xEF: return "EFI system";
    }
    return "other";
}

static const u8 GUID_ESP[16] = {0x28, 0x73, 0x2A, 0xC1, 0x1F, 0xF8, 0xD2, 0x11, 0xBA, 0x4B, 0x00, 0xA0, 0xC9, 0x3E, 0xC9, 0x3B};
static const u8 GUID_DATA[16] = {0xA2, 0xA0, 0xD0, 0xEB, 0xE5, 0xB9, 0x33, 0x44, 0x87, 0xC0, 0x68, 0xB6, 0xB7, 0x26, 0x99, 0xC7};
static const u8 GUID_MSR[16] = {0x16, 0xE3, 0xC9, 0xE3, 0x5C, 0x0B, 0xB8, 0x4D, 0x81, 0x7D, 0xF9, 0x2D, 0xF0, 0x02, 0x15, 0xAE};

#define CD_LABEL 64

void disk_scan_parts(disk_t *d) {
    u8 *s = kmalloc(512 * 2);
    if (!disk_read(d, 0, 1, s)) { kfree(s); return; }
    bool sig = s[510] == 0x55 && s[511] == 0xAA;
    bool gpt = false;
    if (sig) for (int i = 0; i < 4; i++) if (s[446 + i * 16 + 4] == 0xEE) gpt = true;
    if (gpt && disk_read(d, 1, 1, s + 512) && !memcmp(s + 512, "EFI PART", 8)) {
        u8 *h = s + 512;
        u64 elba = *(u64 *)(h + 72);
        u32 count = *(u32 *)(h + 80), esize = *(u32 *)(h + 84);
        if (esize != 128 && esize != 256 && esize != 512) esize = 128;
        u8 *e = kmalloc(512);
        u64 cur = ~0ull;
        for (u32 i = 0; i < count && i < 128; i++) {
            u64 off = (u64)i * esize, lba = elba + off / 512;
            if (lba != cur) { if (!disk_read(d, lba, 1, e)) break; cur = lba; }
            u8 *ent = e + off % 512;
            static const u8 zero[16];
            if (!memcmp(ent, zero, 16)) continue;
            u64 first = *(u64 *)(ent + 32), last = *(u64 *)(ent + 40);
            const char *kind = !memcmp(ent, GUID_ESP, 16) ? "EFI system" : !memcmp(ent, GUID_DATA, 16) ? "basic data" :
                               !memcmp(ent, GUID_MSR, 16) ? "Microsoft reserved" : "other";
            if (last >= first) add_part(d, first, last - first + 1, kind);
        }
        kfree(e);
    } else if (sig && (s[0] == 0xEB || s[0] == 0xE9) && *(u16 *)(s + 11) == 512 && s[13] && *(u16 *)(s + 14)) {
        add_part(d, 0, d->sectors, "whole disk");
    } else if (sig) {
        for (int i = 0; i < 4; i++) {
            u8 *pe = s + 446 + i * 16;
            u8 type = pe[4];
            if (!type || type == 0x05 || type == 0x0F) continue;
            add_part(d, *(u32 *)(pe + 8), *(u32 *)(pe + 12), mbr_kind(type));
        }
    }
    if (disk_read(d, CD_LABEL, 1, s) && !memcmp(s + 1, "CD001", 5)) add_part(d, 0, d->sectors, "CD image");
    kfree(s);
}

void disk_init(void) {
    ndisks = 0;
    nparts = 0;
    ide_init();
    for (int i = 0; pci_find_class(1, 6, 1, i); i++) ahci_init(pci_find_class(1, 6, 1, i));
    for (int i = 0; pci_find_class(1, 8, 2, i); i++) nvme_init(pci_find_class(1, 8, 2, i));
    board_disks();
    if (!ndisks) klog("disk: no disk drives found");
    for (int i = 0; i < ndisks; i++) disk_scan_parts(&disks[i]);
}
