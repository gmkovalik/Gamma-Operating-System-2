#include "usb.h"

#define UNITS 4
#define SECTOR 512
#define WRAP_SIZE 31
#define STATUS_SIZE 13
#define WRAP_SIGN 0x43425355u
#define STATUS_SIGN 0x53425355u
#define TIMEOUT 10000
#define TO_INTERFACE 0x21
#define MASS_RESET 0xFF
#define READY_TRIES 30
#define TRIES 3

enum { SCSI_READY = 0x00, SCSI_SENSE = 0x03, SCSI_INQUIRY = 0x12, SCSI_CAPACITY = 0x25, SCSI_READ = 0x28, SCSI_WRITE = 0x2A, SCSI_FLUSH = 0x35 };

typedef struct {
    usb_dev_t *dev;
    usb_pipe_t *in, *out;
    disk_t *disk;
    u8 *data, *wrap;
    u32 tag;
    int interface;
} unit_t;

static unit_t units[UNITS];

static void recover(unit_t *u) {
    usb_ask(u->dev, TO_INTERFACE, MASS_RESET, 0, u->interface, NULL, 0);
    usb_clear_stall(u->in);
    usb_clear_stall(u->out);
}

static int ask(unit_t *u, const u8 *cmd, int cmd_len, int len, bool in) {
    if (!u->dev) return USB_FAILED;
    u8 *w = u->wrap;
    memset(w, 0, WRAP_SIZE);
    *(u32 *)w = WRAP_SIGN;
    *(u32 *)(w + 4) = ++u->tag;
    *(u32 *)(w + 8) = len;
    w[12] = in ? USB_IN : 0;
    w[14] = cmd_len;
    memcpy(w + 15, cmd, cmd_len);
    if (usb_move(u->out, w, WRAP_SIZE, TIMEOUT) != WRAP_SIZE) { recover(u); return USB_FAILED; }

    int got = 0;
    if (len) {
        usb_pipe_t *p = in ? u->in : u->out;
        got = usb_move(p, u->data, len, TIMEOUT);
        if (got == USB_STALLED) { usb_clear_stall(p); got = 0; }
        if (got < 0) { recover(u); return USB_FAILED; }
    }
    int n = usb_move(u->in, w, STATUS_SIZE, TIMEOUT);
    if (n == USB_STALLED) { usb_clear_stall(u->in); n = usb_move(u->in, w, STATUS_SIZE, TIMEOUT); }
    if (n != STATUS_SIZE || *(u32 *)w != STATUS_SIGN || *(u32 *)(w + 4) != u->tag || w[12] > 1) { recover(u); return USB_FAILED; }
    return w[12] ? USB_FAILED : got;
}

static bool simple(unit_t *u, int what) { u8 c[10] = {what}; return ask(u, c, what == SCSI_FLUSH ? 10 : 6, 0, false) >= 0; }
static void clear_sense(unit_t *u) { u8 c[6] = {SCSI_SENSE, 0, 0, 0, 18, 0}; ask(u, c, 6, 18, true); }

static bool move(unit_t *u, int what, u64 lba, u32 n) {
    u8 c[10] = {what, 0, lba >> 24, lba >> 16, lba >> 8, lba, 0, n >> 8, n, 0};
    if (lba + n > 0xFFFFFFFFull) return false;
    for (int i = 0; i < TRIES && u->dev; i++) {
        if (ask(u, c, 10, n * SECTOR, what == SCSI_READ) == (int)(n * SECTOR)) return true;
        clear_sense(u);
    }
    return false;
}

static bool disk_in(disk_t *d, u64 lba, u32 n, void *buf) {
    unit_t *u = d->drv;
    for (u8 *to = buf; n;) {
        u32 k = MIN(n, (u32)(USB_TRANSFER_MAX / SECTOR));
        if (!move(u, SCSI_READ, lba, k)) { klog("%s: read error at %u", d->name, (u32)lba); return false; }
        memcpy(to, u->data, k * SECTOR);
        to += k * SECTOR; lba += k; n -= k;
    }
    return true;
}

static bool disk_out(disk_t *d, u64 lba, u32 n, const void *buf) {
    unit_t *u = d->drv;
    for (const u8 *from = buf; n;) {
        u32 k = MIN(n, (u32)(USB_TRANSFER_MAX / SECTOR));
        memcpy(u->data, from, k * SECTOR);
        if (!move(u, SCSI_WRITE, lba, k)) { klog("%s: write error at %u", d->name, (u32)lba); return false; }
        from += k * SECTOR; lba += k; n -= k;
    }
    if (!simple(u, SCSI_FLUSH)) clear_sense(u);
    return true;
}

static void gone(void *state) {
    unit_t *u = state;
    usb_pipe_free(u->in);
    usb_pipe_free(u->out);
    u->in = u->out = NULL;
    u->dev = NULL;
    if (u->disk) { storage_disk_gone(u->disk); disk_remove(u->disk); }
    u->disk = NULL;
}

static void name_disk(disk_t *d, const u8 *inquiry) {
    char name[25];
    memcpy(name, inquiry + 8, 24);
    name[24] = 0;
    int k = 0;
    for (int i = 0; name[i]; i++) {
        char c = name[i] < 32 || name[i] > 126 ? ' ' : name[i];
        if (c != ' ' || (k && d->model[k - 1] != ' ')) d->model[k++] = c;
    }
    while (k && d->model[k - 1] == ' ') k--;
    d->model[k] = 0;
}

static bool wake(unit_t *u) {
    for (int i = 0; i < READY_TRIES; i++) {
        if (simple(u, SCSI_READY)) return true;
        clear_sense(u);
        sleep_ms(50);
    }
    return false;
}

static bool add_disk(unit_t *u) {
    u8 inquiry[6] = {SCSI_INQUIRY, 0, 0, 0, 36, 0}, capacity[10] = {SCSI_CAPACITY}, about[36];
    if (ask(u, inquiry, 6, 36, true) < 36) return false;
    memcpy(about, u->data, 36);
    if (about[0] & 31) { klog("usb: %s is not a disk", u->dev->name); return false; }
    if (!wake(u)) { klog("usb: there is no disk in %s", u->dev->name); return false; }
    if (ask(u, capacity, 10, 8, true) < 8) return false;
    const u8 *c = u->data;
    u64 sectors = ((u32)c[0] << 24 | c[1] << 16 | c[2] << 8 | c[3]) + 1ull;
    u32 size = (u32)c[4] << 24 | c[5] << 16 | c[6] << 8 | c[7];
    if (size != SECTOR) { klog("usb: %s uses %u-byte sectors; only %d is supported", u->dev->name, size, SECTOR); return false; }
    disk_t *d = disk_add();
    if (!d) { klog("usb: there are too many disks"); return false; }
    name_disk(d, about);
    snprintf(d->name, sizeof d->name, "usb%d", (int)(d - disks));
    d->sectors = sectors;
    d->removable = true;
    d->drv = u;
    d->read = disk_in;
    d->write = disk_out;
    u->disk = d;
    char text[24];
    fmt_size(text, sizeof text, sectors * SECTOR);
    klog("%s: %s, %s, USB", d->name, d->model, text);
    disk_scan_parts(d);
    storage_disk_new(d);
    return true;
}

bool usbdisk_start(usb_dev_t *d, const usb_interface_t *it) {
    if (it->protocol != 0x50 || (it->sub != 6 && it->sub != 5 && it->sub != 2)) return false;
    unit_t *u = units;
    while (u < units + UNITS && u->dev) u++;
    if (u == units + UNITS) { klog("usb: too many USB disks"); return false; }
    if (!u->data) { u->data = dma_alloc(USB_TRANSFER_MAX, USB_TRANSFER_MAX); u->wrap = dma_page(); }
    u->dev = d;
    u->interface = it->number;
    u->in = usb_pipe(d, it, USB_BULK, USB_IN);
    u->out = usb_pipe(d, it, USB_BULK, 0);
    if (u->wrap && u->in && u->out && usb_function(d, u, NULL, gone)) {
        if (!add_disk(u)) klog("usb: the disk %s was not used", d->name);
        return true;
    }
    gone(u);
    return false;
}
