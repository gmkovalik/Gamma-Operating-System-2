#include "acpi.h"
#include "aml.h"
#include "proc.h"

#define HEAD 36
#define SIZE_LIMIT (4u << 20)
#define EC_DATA 0x62
#define EC_PORT 0x66
#define EC_READ 0x80
#define EC_WRITE 0x81
#define EC_QUERY 0x84
#define EC_FULL 1
#define EC_BUSY 2
#define EC_EVENT 0x20
#define EC_WAIT_MS 50
#define BATTERIES 3
#define BATTERY_EVERY_MS 20000
#define POLL_EVERY_MS 200
#define SLEEP_ON (1u << 13)
#define BUTTON (1u << 8)
#define FLAG_NO_BUTTON (1u << 4)
#define FLAG_REDUCED (1u << 20)
#define UNKNOWN 0xFFFFFFFFu

static u8 *rsdp, *fadt;
static bool loaded, has_ec, ec_dead;
static aml_node_t *ec_node, *batteries[BATTERIES], *adapter;
static int nbatteries;
static battery_t battery;
static u64 battery_next;

const battery_t *battery_now(void) { return &battery; }

static bool sum_ok(const u8 *p, u32 n) { u8 s = 0; for (u32 i = 0; i < n; i++) s += p[i]; return !s; }

static u8 *search(uptr from, uptr to) {
    for (uptr p = from; p < to; p += 16) if (!memcmp((void *)p, "RSD PTR ", 8) && sum_ok((u8 *)p, 20)) return (u8 *)p;
    return NULL;
}

void acpi_find(void) {
    if (boot.acpi_rsdp) { rsdp = (u8 *)(uptr)boot.acpi_rsdp; return; }
    if (sizeof(uptr) == 8) return;
    uptr ebda = (uptr)(*(volatile u16 *)0x40E) << 4;
    if (ebda) rsdp = search(ebda, ebda + 1024);
    if (!rsdp) rsdp = search(0xE0000, 0x100000);
}

static u8 *table_at(u64 at) {
    if (!at || (uptr)at != at) return NULL;
    paging_device(at);
    u8 *t = (u8 *)(uptr)at;
    u32 len = *(u32 *)(t + 4);
    return len >= HEAD && len < SIZE_LIMIT ? t : NULL;
}

static u8 *next_table(const char *name, int *i) {
    bool wide = rsdp[15] >= 2 && *(u64 *)(rsdp + 24);
    u8 *list = table_at(wide ? *(u64 *)(rsdp + 24) : *(u32 *)(rsdp + 16));
    int size = wide ? 8 : 4;
    if (!list) return NULL;
    int count = (*(u32 *)(list + 4) - HEAD) / size;
    while (*i < count) {
        u8 *e = list + HEAD + (*i)++ * size, *t = table_at(wide ? *(u64 *)e : *(u32 *)e);
        if (t && !memcmp(t, name, 4)) return t;
    }
    return NULL;
}

static u32 field(int at, int size) {
    if (!fadt || *(u32 *)(fadt + 4) < (u32)(at + size)) return 0;
    return size == 1 ? fadt[at] : size == 2 ? *(u16 *)(fadt + at) : *(u32 *)(fadt + at);
}

static bool ec_wait(int mask, int want) {
    u64 end = now_ms() + EC_WAIT_MS;
    while ((inb(EC_PORT) & mask) != want) if (now_ms() > end) { ec_dead = true; klog("acpi: the embedded controller stopped answering"); return false; }
    return true;
}

static bool ec_move(u8 at, bool write, u8 *v) {
    if (ec_dead || !ec_wait(EC_BUSY, 0)) return false;
    outb(EC_PORT, write ? EC_WRITE : EC_READ);
    if (!ec_wait(EC_BUSY, 0)) return false;
    outb(EC_DATA, at);
    if (write) {
        if (!ec_wait(EC_BUSY, 0)) return false;
        outb(EC_DATA, *v);
        return ec_wait(EC_BUSY, 0);
    }
    if (!ec_wait(EC_FULL, EC_FULL)) return false;
    *v = inb(EC_DATA);
    return true;
}

static bool is_ours(u64 at, int n) { return at + n > boot.heap_base && at < boot.heap_base + boot.heap_size; }

static bool memory(u64 at, int n, bool write, u64 *v) {
    if ((uptr)at != at || at < PAGE || (write && is_ours(at, n))) return false;
    paging_device(at);
    if (write) {
        if (n == 1) mmio_w8(at, *v);
        else if (n == 2) mmio_w16(at, *v);
        else if (n == 4) mmio_w32(at, *v);
        else mmio_w64(at, *v);
    }
    else *v = n == 1 ? mmio_r8(at) : n == 2 ? mmio_r16(at) : n == 4 ? mmio_r32(at) : mmio_r64(at);
    return true;
}

static bool ports(u16 at, int n, bool write, u64 *v) {
    if (n > 4) return false;
    if (!write) *v = n == 1 ? inb(at) : n == 2 ? inw(at) : inl(at);
    else if (n == 1) outb(at, *v);
    else if (n == 2) outw(at, *v);
    else outl(at, *v);
    return true;
}

static bool pci(u64 at, int n, bool write, u64 *v) {
    int bus = at >> 24 & 255, dev = at >> 19 & 31, fn = at >> 16 & 7, off = at & 0xFFF, shift = (off & 3) * 8;
    if (off > 255 || n > 4) return false;
    u32 old = pci_read(bus, dev, fn, off), mask = (n == 4 ? ~0u : (1u << n * 8) - 1) << shift;
    if (write) pci_write(bus, dev, fn, off, (old & ~mask) | ((u32)*v << shift & mask));
    else *v = (old & mask) >> shift;
    return true;
}

bool aml_hardware(int space, u64 at, int n, bool write, u64 *v) {
    u8 *b = (u8 *)v;
    if (!write) *v = 0;
    switch (space) {
    case IN_MEMORY: return memory(at, n, write, v);
    case IN_PORTS: return ports((u16)at, n, write, v);
    case IN_PCI: return pci(at, n, write, v);
    case IN_EC:
        for (int i = 0; i < n; i++) if (!has_ec || !ec_move((u8)(at + i), write, b + i)) return false;
        return true;
    case IN_CMOS:
        for (int i = 0; i < n; i++) { outb(0x70, (u8)(at + i)); if (write) outb(0x71, b[i]); else b[i] = inb(0x71); }
        return true;
    }
    return false;
}

static bool is_kind(aml_node_t *n, const char *text, u32 number) {
    aml_obj_t *o = aml_call(n, "_HID", 0, NULL);
    bool yes = o && ((o->type == A_TEXT && !strcmp((char *)o->data, text)) || (o->type == A_INT && o->n == number));
    return yes;
}

static bool is_there(aml_node_t *n) {
    u64 state;
    aml_number(n, "_STA", 15, &state);
    return state & 1;
}

static void find_devices(aml_node_t *n) {
    for (; n; n = n->next) {
        if (n->value && n->value->type == A_DEVICE) {
            if (is_kind(n, "PNP0C0A", 0x0A0CD041) && nbatteries < BATTERIES) batteries[nbatteries++] = n;
            else if (!adapter && is_kind(n, "ACPI0003", 0)) adapter = n;
            else if (!ec_node && is_kind(n, "PNP0C09", 0x090CD041) && is_there(n)) ec_node = n;
            aml_release();
        }
        find_devices(n->child);
    }
}

static void run(aml_node_t *n, const char *what, int nargs, const u64 *args) {
    aml_node_t *m = n ? aml_find(n, what) : NULL;
    if (!m) return;
    aml_call(n, what, nargs, args);
    if (aml_error()) klog("acpi: %s.%s: %s", n->name, what, aml_error());
    aml_release();
}

static void wake_controller(void) {
    static const u64 connect[] = {IN_EC, 1};
    if (!ec_node || inb(EC_PORT) == 0xFF) return;
    has_ec = true;
    run(ec_node, "_REG", 2, connect);
    run(ec_node, "_INI", 0, NULL);
    if (ec_dead) return;
    klog("acpi: embedded controller found");
}

static u32 item(const aml_obj_t *o, u32 i) { return o && o->type == A_PACKAGE && i < o->len && o->items[i] && o->items[i]->type == A_INT ? (u32)o->items[i]->n : UNKNOWN; }

static bool read_battery(aml_node_t *n, u64 *left, u64 *full, u64 *rate, bool *charging) {
    u64 state;
    aml_number(n, "_STA", 31, &state);
    if (!(state & 16)) return false;
    aml_obj_t *about = aml_call(n, "_BIX", 0, NULL);
    int shift = about && about->type == A_PACKAGE;
    if (!shift) about = aml_call(n, "_BIF", 0, NULL);
    u32 last = item(about, 2 + shift), design = item(about, 1 + shift);
    aml_obj_t *now = aml_call(n, "_BST", 0, NULL);
    u32 flags = item(now, 0), speed = item(now, 1), have = item(now, 2);
    aml_release();
    if (last == UNKNOWN || !last) last = design;
    if (have == UNKNOWN || last == UNKNOWN || !last || flags == UNKNOWN) return false;
    *left += MIN(have, last);
    *full += last;
    if (speed != UNKNOWN) *rate += speed;
    if (flags & 2) *charging = true;
    return true;
}

static void update_battery(void) {
    static bool warned;
    u64 left = 0, full = 0, rate = 0, plugged = 0;
    battery_t b = {.known = nbatteries > 0};
    for (int i = 0; i < nbatteries; i++) if (read_battery(batteries[i], &left, &full, &rate, &b.charging)) b.present = true;
    if (adapter) aml_number(adapter, "_PSR", 0, &plugged);
    aml_release();
    b.plugged = plugged || b.charging;
    if (b.present) {
        b.percent = (int)((left * 100 + full / 2) / full);
        u64 what = b.charging ? full - left : left;
        b.minutes = rate && (b.charging || !b.plugged) ? (int)MIN(what * 60 / rate, 5999) : 0;
    }
    battery = b;
    bool low = b.present && !b.plugged && b.percent <= 10;
    if (low && !warned) wm_toast("The battery is nearly empty. Plug the computer in or shut it down.");
    warned = low;
    battery_next = now_ms() + BATTERY_EVERY_MS;
}

static void enable(void) {
    u16 control = field(64, 4);
    u32 smi = field(48, 4), on = field(52, 1);
    if (!control || field(112, 4) & FLAG_REDUCED || inw(control) & 1 || !smi || !on) return;
    outb(smi, on);
    u64 end = now_ms() + 3000;
    while (!(inw(control) & 1)) if (now_ms() > end) { klog("acpi: the firmware did not hand over power control"); return; }
}

void acpi_init(void) {
    int i = 0;
    if (!rsdp || !(fadt = next_table("FACP", &i))) { klog("acpi: no tables"); return; }
    u64 at = field(40, 4);
    if (*(u32 *)(fadt + 4) >= 148 && *(u64 *)(fadt + 140)) at = *(u64 *)(fadt + 140);
    u8 *dsdt = table_at(at);
    if (!dsdt) { klog("acpi: the main table is missing"); return; }
    enable();
    bool wide = dsdt[8] >= 2;
    aml_load(dsdt + HEAD, *(u32 *)(dsdt + 4) - HEAD, wide);
    aml_release();
    int extra = 0;
    i = 0;
    for (u8 *t; (t = next_table("SSDT", &i)); extra++) { aml_load(t + HEAD, *(u32 *)(t + 4) - HEAD, wide); aml_release(); }
    loaded = true;
    run(aml_find(NULL, "\\_SB"), "_INI", 0, NULL);
    find_devices(aml_root()->child);
    wake_controller();
    klog("acpi: main table and %d more, %d %s", extra, nbatteries, nbatteries == 1 ? "battery" : "batteries");
    if (field(56, 4)) {
        u16 event = field(56, 4);
        outw(event, BUTTON);
        outw(event + field(88, 1) / 2, inw(event + field(88, 1) / 2) | BUTTON);
    }
    if (nbatteries) update_battery();
}

static void take_ec_event(void) {
    u8 code = 0;
    char name[5];
    if (!has_ec || ec_dead || !(inb(EC_PORT) & EC_EVENT)) return;
    if (!ec_wait(EC_BUSY, 0)) return;
    outb(EC_PORT, EC_QUERY);
    if (!ec_wait(EC_FULL, EC_FULL)) return;
    code = inb(EC_DATA);
    if (!code) return;
    snprintf(name, sizeof name, "_Q%02X", code);
    run(ec_node, name, 0, NULL);
    if (battery_next > now_ms() + 1000) battery_next = now_ms() + 1000;
}

void acpi_poll(void) {
    static u64 next;
    static bool inside;
    if (!loaded || inside || now_ms() < next) return;
    inside = true;
    u16 event = field(56, 4);
    take_ec_event();
    if (nbatteries && now_ms() >= battery_next) update_battery();
    if (event && !(field(112, 4) & (FLAG_NO_BUTTON | FLAG_REDUCED)) && inw(event) & BUTTON) { outw(event, BUTTON); wm_ask_power(); }
    next = now_ms() + POLL_EVERY_MS;
    inside = false;
}

void acpi_off(void) {
    static const u64 state[] = {5};
    u16 a = field(64, 4), b = field(68, 4);
    if (!loaded || !a || field(112, 4) & FLAG_REDUCED) return;
    aml_obj_t *o = aml_call(NULL, "\\_S5", 0, NULL);
    u32 first = item(o, 0), second = item(o, 1);
    if (first == UNKNOWN) return;
    if (second == UNKNOWN) second = first;
    run(aml_root(), "_PTS", 1, state);
    u16 keep = inw(a) & 0x203;
    outw(a, keep | (first & 7) << 10);
    outw(a, keep | (first & 7) << 10 | SLEEP_ON);
    if (b) outw(b, keep | (second & 7) << 10 | SLEEP_ON);
    sleep_ms(1000);
}
