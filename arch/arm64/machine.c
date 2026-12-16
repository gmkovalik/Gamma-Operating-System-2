#include "board.h"
#include "../../kernel/crypto.h"

#define SPANS 16
#define TABLES_ROOM (2ull << 20)
#define DMA_ROOM (8ull << 20)
#define SCREEN_ROOM (16ull << 20)
#define CHUNK (2ull << 20)
#define SMALLEST_HEAP (48ull << 20)

bootinfo_t boot;
board_t board;
void kernel_main(void);
extern u8 kernel_start[], kernel_end[];

static const u8 pi5_tree[] __attribute__((aligned(8))) = {
#embed "../../build/pi5.dtb"
};

static span_t ram[SPANS], room[SPANS];
static int nram, nroom;

static u64 down(u64 v) { return v & ~(CHUNK - 1); }
static u64 up(u64 v) { return down(v + CHUNK - 1); }

static void find_memory(void) {
    for (int node = -1; (node = tree_named("memory", node)) >= 0;) {
        u64 at, size;
        for (int i = 0; nram < SPANS && tree_place(node, i, &at, &size); i++) {
            if (!size) continue;
            boot.total_mem += size;
            ram[nram++] = (span_t){up(at), down(at + size)};
        }
    }
    memcpy(room, ram, sizeof ram);
    nroom = nram;
}

static void keep_out(u64 from, u64 to) {
    from = down(from);
    to = up(to);
    int n = nroom;
    for (int i = 0; i < n; i++) {
        span_t s = room[i];
        if (to <= s.from || from >= s.to) continue;
        room[i].to = MAX(from, s.from);
        if (to < s.to && nroom < SPANS) room[nroom++] = (span_t){to, s.to};
    }
}

static void keep_reserved(void) {
    int parent = tree_named("reserved-memory", -1);
    if (parent < 0) return;
    for (int node = -1; (node = tree_child(parent, node)) >= 0;) {
        u64 at, size;
        for (int i = 0; tree_place(node, i, &at, &size); i++) keep_out(at, at + size);
    }
}

static u64 take(u64 size) {
    int best = 0;
    for (int i = 1; i < nroom; i++) if (room[i].to - room[i].from > room[best].to - room[best].from) best = i;
    if (!nroom || room[best].to < room[best].from + size + SMALLEST_HEAP) return 0;
    u64 at = room[best].from;
    room[best].from += size;
    return at;
}

static u64 first_place(const char *kind, int index) {
    for (int node = -1; (node = tree_find(kind, node)) >= 0;) {
        u64 at;
        if (tree_on(node) && tree_place(node, index, &at, NULL)) return at;
    }
    return 0;
}

static void find_interrupts(void) {
    static const char *const kinds[] = {"arm,gic-400", "arm,cortex-a15-gic"};
    for (int i = 0; i < ARRAY_LEN(kinds) && !board.interrupts; i++) {
        board.interrupts = first_place(kinds[i], 0);
        board.interrupt_cpu = first_place(kinds[i], 1);
    }
}

static void find_pci(void) {
    int node = tree_find("pci-host-ecam-generic", -1);
    u32 kind;
    u64 from, to, size;
    if (node < 0 || !tree_place(node, 0, &board.pci, &board.pci_size)) return;
    for (int i = 0; tree_window(node, i, &kind, &from, &to, &size); i++) {
        if ((kind >> 24 & 3) == 1) io_window = to;
        if ((kind >> 24 & 3) == 2) { board.memory_base = to; board.memory_size = size; }
    }
}

static void find_devices(void) {
    int root = tree_named("", -1);
    const char *name = root < 0 ? NULL : (const char *)tree_value(root, "model", NULL);
    strlcpy(board.name, name ? name : "ARM computer", sizeof board.name);
    if (tree_find("linux,dummy-virt", -1) >= 0) strlcpy(board.name, "QEMU virtual machine", sizeof board.name);
    board.pi5 = tree_find("brcm,bcm2712", -1) >= 0;
    board.serial = first_place("arm,pl011", 0);
    board.config = first_place("qemu,fw-cfg-mmio", 0);
    board.mailbox = first_place("brcm,bcm2835-mbox", 0);
    board.clock = first_place("arm,pl031", 0);
    int power = tree_find("arm,psci-0.2", -1);
    if (power < 0) power = tree_find("arm,psci-1.0", -1);
    board.power = power < 0 ? NULL : (const char *)tree_value(power, "method", NULL);
    find_interrupts();
    find_pci();
}

static void seed_random(void) {
    int len, node = tree_named("chosen", -1);
    static const char *const names[] = {"rng-seed", "kaslr-seed"};
    for (int i = 0; i < ARRAY_LEN(names) && node >= 0; i++) {
        const u8 *seed = tree_value(node, names[i], &len);
        if (seed) rng_seed(seed, len);
    }
}

static void stop(const char *why) {
    serial_text(why);
    for (;;) hlt();
}

void arm_main(const void *given) {
    u64 speed;
    if (!tree_open(given)) tree_open(given = pi5_tree);
    find_devices();
    find_memory();
    __asm__ volatile("mrs %0, cntfrq_el0" : "=r"(speed));
    boot.tsc_per_ms = speed / 1000;
    boot.firmware = board.pi5 ? "Raspberry Pi" : "ARM";

    keep_out(0, 1);
    keep_out((u64)kernel_start, (u64)kernel_end);
    if (given != pi5_tree) keep_out((u64)given, (u64)given + tree_size());
    keep_reserved();
    u64 screen = take(SCREEN_ROOM), tables = take(TABLES_ROOM), dma = take(DMA_ROOM);
    if (!screen || !tables || !dma) stop("Gamma needs more memory than this computer has.\n");
    if (screen_start(screen)) keep_out(boot.fb_addr, boot.fb_addr + (u64)boot.fb_pitch * boot.fb_h);
    boot.heap_base = take(0);
    for (int i = 0; i < nroom; i++) if (room[i].from == boot.heap_base) boot.heap_size = room[i].to - room[i].from;
    memory_map(tables, TABLES_ROOM, dma, DMA_ROOM, ram, nram);
    seed_random();
    kernel_main();
}
