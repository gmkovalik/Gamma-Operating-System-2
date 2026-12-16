#include "host.h"
#include "../arch/arm64/board.h"

#define MISSING 0xFFFFFFFFu
board_t board;
static u32 regs[0x10000 / 4];
static u64 answers_at;
static bool link_dead;

void tell(const char *fmt, ...) { (void)fmt; }
int tree_find(const char *kind, int after) { return strcmp(kind, "brcm,bcm2712-pcie") || after >= 0 ? -1 : 1; }
int tree_child(int parent, int after) { return parent == 1 && after < 0 ? 2 : -1; }
bool tree_place(int node, int index, u64 *at, u64 *size) { (void)index; (void)size; *at = node == 1 ? (u64)(uptr)regs : 0x1F00200000ull; return true; }
bool tree_window(int node, int index, u32 *kind, u64 *from, u64 *to, u64 *size) { (void)node; (void)index; *kind = 0; *from = 0; *to = 0x1F00000000ull; *size = 0xFFFFFFFC; return true; }
bool probe_read(u64 at, u32 *v) {
    if (at >= (uptr)regs && at < (uptr)regs + sizeof regs) { if (link_dead && at >= (uptr)regs + 0x8000) return false; *v = regs[(at - (uptr)regs) / 4]; return true; }
    if (at != answers_at) return false;
    *v = 0x20001927;
    return true;
}

#define klog tell
#include "../arch/arm64/bridge.c"

static void fresh(u32 bar) {
    memset(regs, 0, sizeof regs);
    memset(&board, 0, sizeof board);
    board.rp1_listed = 0x1F00000000ull;
    chip = (uptr)regs;
    link_dead = false;
    regs[0x4068 / 4] = 0xB0;
    regs[0x18 / 4] = 0x010100;
    regs[0x8000 / 4] = 0x00011DE4;
    regs[0x8014 / 4] = bar;
}

static void window(int n, u64 from, u64 last, u64 to) {
    regs[(0x400C + n * 8) / 4] = (u32)to;
    regs[(0x4010 + n * 8) / 4] = to >> 32;
    regs[(0x4070 + n * 4) / 4] = (u32)(last >> 20 & 0xFFF) << 20 | (u32)(from >> 20 & 0xFFF) << 4;
    regs[(0x4080 + n * 8) / 4] = from >> 32;
    regs[(0x4084 + n * 8) / 4] = last >> 32;
}

static bool usb_at(u64 want) { u64 at = 0; bool ok = device_place(5, 0, &at); return want ? ok && at == want : !ok; }

int main(void) {
    u64 end = 0x28000000;
    fresh(0); window(0, 0x1F00000000, 0x1FFFFFFFFF, 0); answers_at = 0x1F00000000;
    CHECK("Linux's window", !open_bridge(end) && usb_at(0x1F00200000));
    fresh(0); window(0, 0x1C00000000, 0x1CFFFFFFFF, 0); answers_at = 0x1C00000000;
    CHECK("another window", !open_bridge(end) && usb_at(0x1C00200000));
    fresh(0x40000000); window(1, 0x1F00000000, 0x1FFFFFFFFF, 0); answers_at = 0x1F40000000;
    CHECK("another address of the chip", !open_bridge(end) && usb_at(0x1F40200000) && regs[0x20 / 4] == 0x40404000);
    fresh(0); answers_at = 0x1F00000000;
    CHECK("no window: Gamma makes one", !open_bridge(end) && usb_at(0x1F00200000));
    u64 from, last, to;
    CHECK("the made window is right", out_window(3, &from, &last, &to) && from == 0x1F00000000ull && last == 0x1FFFEFFFFFull && !to);
    CHECK("memory is shown to devices", board.dma_base == 0x1000000000ull && regs[0x4034 / 4] == 21 && regs[0x4038 / 4] == 0x10 && regs[0x40B4 / 4] == 1);
    CHECK("the chip is switched on", (regs[4 / 4] & 6) == 6 && (regs[0x8004 / 4] & 6) == 6);
    fresh(0); window(0, 0x1F00000000, 0x1FFFFFFFFF, 0); regs[0x40D4 / 4] = 18; regs[0x410C / 4] = 1;
    CHECK("memory that is already shown", !open_bridge(end) && board.dma_base == 0 && !regs[0x4038 / 4]);
    fresh(0); window(0, 0x1F00000000, 0x1FFFFFFFFF, 0); regs[0x402C / 4] = 7; regs[0x40AC / 4] = 1;
    CHECK("too little memory shown", !open_bridge(end) && board.dma_base == 0x1000000000ull);
    fresh(0); regs[0x4068 / 4] = 0;
    CHECK("switched off", open_bridge(end) && usb_at(0));
    fresh(0); link_dead = true;
    CHECK("no answer", open_bridge(end) && usb_at(0));
    fresh(0); regs[0x8000 / 4] = MISSING;
    CHECK("another chip", open_bridge(end) && usb_at(0));
    fresh(0); window(0, 0x1F00000000, 0x1FFFFFFFFF, 0); answers_at = 1;
    CHECK("registers that cannot be read", open_bridge(end) && usb_at(0));
    return test_failures;
}
