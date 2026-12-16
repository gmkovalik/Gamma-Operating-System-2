#include "drivers.h"
#include "usb.h"
#include "acpi.h"
#include "wifi.h"
#include "crypto.h"
#include "store.h"
#include "vfs.h"

#define LIST_LIMIT 65536
#define LIST_SIGN "gamma-drivers 1\n"
#define PACKAGE_LIMIT (4 << 20)
#define UNPACKED_LIMIT (16 << 20)
#define TAR_BLOCK 512
#define FIELDS 9
#define CLASS_HUB 9
#define CLASS_NETWORK 2

static const struct { u16 id; const char *name; } makers[] = {
    {0x8086, "Intel"}, {0x1022, "AMD"}, {0x1002, "AMD/ATI"}, {0x10DE, "NVIDIA"}, {0x10EC, "Realtek"}, {0x14E4, "Broadcom"}, {0x168C, "Atheros"},
    {0x17CB, "Qualcomm"}, {0x144D, "Samsung"}, {0x1C5C, "SK Hynix"}, {0x15B7, "SanDisk"}, {0x1E0F, "Kioxia"}, {0x1179, "Toshiba"}, {0x1344, "Micron"},
    {0xC0A9, "Crucial"}, {0x1987, "Phison"}, {0x2646, "Kingston"}, {0x17AA, "Lenovo"}, {0x1014, "IBM"}, {0x104C, "Texas Instruments"}, {0x1180, "Ricoh"},
    {0x1217, "O2 Micro"}, {0x11AB, "Marvell"}, {0x1B4B, "Marvell"}, {0x1106, "VIA"}, {0x1039, "SiS"}, {0x14C3, "MediaTek"}, {0x1912, "Renesas"},
    {0x1B21, "ASMedia"}, {0x80EE, "VirtualBox"}, {0x15AD, "VMware"}, {0x1234, "QEMU"}, {0x1B36, "QEMU"}, {0x1AF4, "QEMU"}, {0x1DE4, "Raspberry Pi"},
};

static const char *maker(u16 id) {
    for (int i = 0; i < ARRAY_LEN(makers); i++) if (makers[i].id == id) return makers[i].name;
    return NULL;
}

const char *device_state_name(device_state_t s) {
    static const char *const names[] = {"Works", "Works simply", "Needs a file", "No driver"};
    return names[s];
}

static const char *no_driver(const pci_dev_t *p) {
    if (p->cls == 2) return "Gamma has no driver for this yet. Use a USB network adapter or a cable.";
    if (p->cls == 4) return "Gamma has no driver for this sound part, so it stays silent.";
    return "Gamma has no driver for this yet.";
}

static bool needs_no_driver(const pci_dev_t *p) {
    enum { MEMORY = 5, BRIDGE = 6, SYSTEM = 8, SERIAL_BUS = 12, SMBUS = 5, SIGNALS = 0x11 };
    return p->cls == MEMORY || p->cls == BRIDGE || p->cls == SYSTEM || p->cls == SIGNALS || (p->cls == SERIAL_BUS && p->sub == SMBUS);
}

static void describe_pci(const pci_dev_t *p, device_t *d) {
    const char *who = maker(p->vendor), *kind = pci_class_name((pci_dev_t *)p);
    snprintf(d->name, sizeof d->name, "%s%s%s", who ? who : "", who ? " " : "", kind);
    if (!who) d->name[0] = toupper(d->name[0]);
    d->vendor = p->vendor;
    d->product = p->device;
    d->network = p->cls == 2;
    d->state = DEVICE_WORKS;
    if (p->needs_file) {
        const char *now = wifi_status();
        d->state = wifi_usable() ? DEVICE_WORKS : DEVICE_NEEDS_FILE;
        strlcpy(d->about, now, sizeof d->about);
    }
    else if (p->works) strlcpy(d->about, p->works, sizeof d->about);
    else if (p->cls == 3) { d->state = DEVICE_PLAIN; strlcpy(d->about, "Shows the picture without acceleration. The processor does all the drawing.", sizeof d->about); }
    else if (needs_no_driver(p)) strlcpy(d->about, "Part of the computer's wiring. It needs no driver.", sizeof d->about);
    else { d->state = DEVICE_NO_DRIVER; strlcpy(d->about, no_driver(p), sizeof d->about); }
}

static bool has_class(const usb_dev_t *u, int cls) {
    usb_interface_t it = {0};
    while (usb_next_interface(u, &it)) if (it.cls == cls) return true;
    return false;
}

static void describe_usb(const usb_dev_t *u, device_t *d) {
    bool hub = has_class(u, CLASS_HUB), works = hub || u->nfunctions;
    snprintf(d->name, sizeof d->name, "%s (USB)", u->name);
    d->vendor = u->vendor;
    d->product = u->product;
    d->network = has_class(u, CLASS_NETWORK);
    d->state = works ? DEVICE_WORKS : DEVICE_NO_DRIVER;
    snprintf(d->about, sizeof d->about, "%s, %s", hub ? "A hub" : works ? "Ready to use" : "Gamma has no driver for this yet", usb_speed_name(u->speed));
}

static device_t *plain(device_t *d, const char *name, const char *about) {
    strlcpy(d->name, name, sizeof d->name);
    strlcpy(d->about, about, sizeof d->about);
    d->state = DEVICE_WORKS;
    return d;
}

int devices_list(device_t *out, int max) {
    const usb_dev_t *u;
    const battery_t *b = battery_now();
    int n = 0;
    memset(out, 0, max * sizeof *out);
    if (mouse_kind() && n + 2 <= max) {
        plain(&out[n++], "Keyboard", "Built in, or connected with a PS/2 plug");
        plain(&out[n++], mouse_kind(), "Built in, or connected with a PS/2 plug. It moves the pointer.");
    }
    if (b->present && n < max) {
        device_t *d = plain(&out[n++], "Battery", "");
        snprintf(d->about, sizeof d->about, "%d%% full%s", b->percent, b->charging ? ", charging" : b->plugged ? ", plugged in" : "");
    }
    for (int i = 0; i < pci_count && n < max; i++) describe_pci(&pci_devs[i], &out[n++]);
    for (int i = 0; n < max && (i = usb_list(i, &u));) describe_usb(u, &out[n++]);
    for (int i = 1; i < n; i++)
        for (int k = i; k > 0 && out[k].state > out[k - 1].state; k--) { device_t t = out[k]; out[k] = out[k - 1]; out[k - 1] = t; }
    return n;
}

static bool read_row(const char *row, int n, driver_t *r) {
    char number[16];
    struct { char *to; int size; } fields[FIELDS] = {
        {r->ids, sizeof r->ids}, {r->title, sizeof r->title}, {r->file, sizeof r->file}, {r->url, sizeof r->url}, {number, sizeof number},
        {r->hash, sizeof r->hash}, {r->member, sizeof r->member}, {r->terms, sizeof r->terms}, {NULL, 0}};
    int at = 0;
    for (int f = 0; fields[f].to; f++) {
        int from = at;
        while (at < n && row[at] != '|') at++;
        if (at - from >= fields[f].size || (at == n && fields[f + 1].to)) return false;
        memcpy(fields[f].to, row + from, at - from);
        fields[f].to[at - from] = 0;
        at++;
    }
    r->size = (u32)atoi64(number);
    return r->size && r->size <= PACKAGE_LIMIT && strlen(r->hash) == 128 && starts_with(r->url, "https://") && !strchr(r->file, '/') && r->file[0];
}

bool driver_find(const device_t *d, driver_t *out, char *why, int size, const bool *cancel) {
    char id[16];
    int len;
    snprintf(id, sizeof id, "%04x:%04x", d->vendor, d->product);
    if (!net.ip) { strlcpy(why, "Gamma is not on the internet. Connect a network cable first, or put the file on a USB stick", size); return false; }
    char *list = store_signed("drivers", LIST_LIMIT, &len, why, size, cancel);
    if (!list) return false;
    bool found = false;
    int sign = strlen(LIST_SIGN);
    if (len >= sign && !strncmp(list, LIST_SIGN, sign))
        for (int at = sign; at < len && !found;) {
            int n = 0;
            while (at + n < len && list[at + n] != '\n') n++;
            found = read_row(list + at, n, out) && strstr(out->ids, id);
            at += n + 1;
        }
    kfree(list);
    if (!found) strlcpy(why, "There is no driver for this device yet. Newer versions of Gamma may bring one", size);
    return found;
}

static bool same_hash(const void *data, int size, const char *want) {
    sha512_t c;
    u8 sum[64];
    char text[129];
    sha512_init(&c, sizeof sum);
    sha512_update(&c, data, size);
    sha512_final(&c, sum);
    for (int i = 0; i < 64; i++) snprintf(text + i * 2, 3, "%02x", sum[i]);
    return !strcmp(text, want);
}

static const u8 *tar_member(const u8 *tar, int len, const char *name, u32 *size) {
    for (u64 at = 0; at + TAR_BLOCK <= (u64)len && tar[at];) {
        char here[101];
        u64 n = 0;
        memcpy(here, tar + at, 100);
        here[100] = 0;
        for (int i = 124; i < 136; i++) if (tar[at + i] >= '0' && tar[at + i] <= '7') n = n * 8 + tar[at + i] - '0';
        at += TAR_BLOCK;
        if (n > len - at) return NULL;
        const char *plain = starts_with(here, "./") ? here + 2 : here;
        if (!strcmp(plain, name)) { *size = (u32)n; return tar + at; }
        at += (n + TAR_BLOCK - 1) & ~(u64)(TAR_BLOCK - 1);
    }
    return NULL;
}

static bool keep(const char *file, const void *data, u32 size, char *why, int room) {
    char path[64];
    snprintf(path, sizeof path, "docs/%s", file);
    if (fs_write(path, data, size)) { klog("drivers: %s is ready, %u bytes", file, size); return true; }
    strlcpy(why, fs_error(), room);
    return false;
}

bool driver_install(const driver_t *r, char *why, int size, const bool *cancel) {
    char *package = NULL;
    int len, big;
    u32 n;
    int status = http_get(r->url, &package, &len, why, size, NULL, 0, cancel);
    if (status != 200) {
        if (status >= 0) snprintf(why, size, "the server answered %d", status);
        kfree(package);
        return false;
    }
    bool good = len == (int)r->size && same_hash(package, len, r->hash);
    u8 *tar = good && r->member[0] ? inflate_gzip((u8 *)package, len, UNPACKED_LIMIT, &big) : NULL;
    const u8 *file = tar ? tar_member(tar, big, r->member, &n) : good && !r->member[0] ? (u8 *)package : NULL;
    if (file && !r->member[0]) n = len;
    if (!good) strlcpy(why, "the download is damaged or was changed on the way; nothing was installed", size);
    else if (!file) strlcpy(why, "the package does not have the file in it", size);
    bool done = file && keep(r->file, file, n, why, size);
    kfree(tar);
    kfree(package);
    return done;
}

bool driver_from_disk(const device_t *d, char *why, int size) {
    const char *file = NULL;
    for (int i = 0; i < pci_count; i++) if (pci_devs[i].vendor == d->vendor && pci_devs[i].device == d->product) file = pci_devs[i].needs_file;
    if (!file) { strlcpy(why, "this device needs no file", size); return false; }
    for (int i = 0; i < nparts; i++) {
        u32 n;
        void *volume = storage_volume(i);
        char *data = volume ? fat_driver.load(volume, file, &n) : NULL;
        if (!data) continue;
        bool done = keep(file, data, n, why, size);
        kfree(data);
        return done;
    }
    snprintf(why, size, "%s is not on any disk or USB stick (it must not be in a folder)", file);
    return false;
}
