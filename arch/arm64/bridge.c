#include "board.h"

#define STATE 0x4068
#define STATE_UP 0x30u
#define OUT_WINDOWS 4
#define OUT_LOW(n) (0x400C + (n) * 8)
#define OUT_HIGH(n) (0x4010 + (n) * 8)
#define OUT_RANGE(n) (0x4070 + (n) * 4)
#define OUT_FIRST_HIGH(n) (0x4080 + (n) * 8)
#define OUT_LAST_HIGH(n) (0x4084 + (n) * 8)
#define IN_WINDOWS 10
#define IN_LOW(n) ((n) < 3 ? 0x402C + (n) * 8 : 0x40D4 + ((n) - 3) * 8)
#define IN_TARGET(n) ((n) < 3 ? 0x40AC + (n) * 8 : 0x410C + ((n) - 3) * 8)
#define IN_SIZE 31u
#define IN_64_GB 21u
#define IN_ON 1u
#define OTHER_PICK 0x9000
#define OTHER_DATA 0x8000
#define HEAD_ID 0x00
#define HEAD_COMMAND 0x04
#define HEAD_BUSES 0x18
#define HEAD_WINDOW 0x20
#define COMMAND_ON 6u
#define PLACE_REGISTERS 0x14
#define RP1_ID 0x00011DE4u
#define RP1_ROOM 0x400000u
#define RP1_WINDOWS 0x500000u
#define SPARE_OUT 3
#define SPARE_IN 1
#define USUAL_PLACE 0x1F00000000ull
#define USUAL_ROOM 0xFFF00000ull
#define MB 20

static u64 chip;

static u64 wide(u32 low, u32 high) { return (u64)high << 32 | low; }

static bool out_window(int n, u64 *from, u64 *last, u64 *to) {
    u32 range = mmio_r32(chip + OUT_RANGE(n));
    *from = ((u64)(mmio_r32(chip + OUT_FIRST_HIGH(n)) & 255) << 12 | (range >> 4 & 0xFFF)) << MB;
    *last = ((u64)(mmio_r32(chip + OUT_LAST_HIGH(n)) & 255) << 12 | range >> 20) << MB | ((1u << MB) - 1);
    *to = wide(mmio_r32(chip + OUT_LOW(n)), mmio_r32(chip + OUT_HIGH(n)));
    return *from && *last > *from;
}

static u64 find_out(u64 place) {
    u64 from, last, to;
    for (int n = 0; n < OUT_WINDOWS; n++) {
        if (!out_window(n, &from, &last, &to)) continue;
        klog("bridge: window %d: %llx to %llx leads to %llx", n, from, last, to);
        if (place >= to && place - to + RP1_ROOM - 1 <= last - from) return from + (place - to);
    }
    return 0;
}

static u64 make_out(u64 place) {
    if (place + RP1_ROOM > USUAL_ROOM) return 0;
    u64 first = USUAL_PLACE >> MB, last = (USUAL_PLACE + USUAL_ROOM - 1) >> MB;
    mmio_w32(chip + OUT_LOW(SPARE_OUT), 0);
    mmio_w32(chip + OUT_HIGH(SPARE_OUT), 0);
    mmio_w32(chip + OUT_RANGE(SPARE_OUT), (u32)(last & 0xFFF) << 20 | (u32)(first & 0xFFF) << 4);
    mmio_w32(chip + OUT_FIRST_HIGH(SPARE_OUT), (u32)(first >> 12));
    mmio_w32(chip + OUT_LAST_HIGH(SPARE_OUT), (u32)(last >> 12));
    klog("bridge: Gamma made its own window to the RP1 chip");
    return USUAL_PLACE + place;
}

static u64 memory_for_devices(u64 memory_end) {
    for (int n = 0; n < IN_WINDOWS; n++) {
        u32 low = mmio_r32(chip + IN_LOW(n)), target = mmio_r32(chip + IN_TARGET(n)), size = low & IN_SIZE;
        if (!size || size > IN_64_GB || !(target & IN_ON)) continue;
        u64 at = wide(target & ~0xFFFu, mmio_r32(chip + IN_TARGET(n) + 4)), from = wide(low & ~0xFFFu, mmio_r32(chip + IN_LOW(n) + 4));
        klog("bridge: memory %llx is seen by devices at %llx, %u MB", at, from, size < 5 ? 0 : 1u << (size - 5));
        if (!at && 1ull << (size + 15) >= memory_end) return from;
    }
    mmio_w32(chip + IN_LOW(SPARE_IN), IN_64_GB);
    mmio_w32(chip + IN_LOW(SPARE_IN) + 4, PI_DMA_BASE >> 32);
    mmio_w32(chip + IN_TARGET(SPARE_IN), IN_ON);
    mmio_w32(chip + IN_TARGET(SPARE_IN) + 4, 0);
    klog("bridge: Gamma showed its memory to the devices");
    return PI_DMA_BASE;
}

static bool passes(u64 place) {
    for (int at = HEAD_WINDOW; at <= HEAD_WINDOW + 4; at += 4) {
        u32 v = mmio_r32(chip + at);
        u64 from = (u64)(v & 0xFFF0) << 16, last = (u64)(v >> 20) << 20 | ((1u << MB) - 1);
        if (at > HEAD_WINDOW && (v & 15) == 1) { from |= (u64)mmio_r32(chip + at + 4) << 32; last |= (u64)mmio_r32(chip + at + 8) << 32; }
        if (from <= place && place + RP1_ROOM - 1 <= last) return true;
    }
    return false;
}

static const char *open_bridge(u64 memory_end) {
    u32 v;
    if (!probe_read(chip + STATE, &v)) return "the PCI Express part does not answer";
    if ((v & STATE_UP) != STATE_UP) return "the firmware switched it off; config.txt needs the line pciex4_reset=0";
    u32 buses = mmio_r32(chip + HEAD_BUSES);
    u32 bus = buses >> 8 & 255;
    if (!bus) { bus = 1; mmio_w32(chip + HEAD_BUSES, (buses & 0xFF000000) | 0x010100); }
    mmio_w32(chip + OTHER_PICK, bus << 20);
    u64 other = chip + OTHER_DATA;
    if (!probe_read(other + HEAD_ID, &v)) return "it does not answer";
    if (v != RP1_ID) { klog("bridge: there is %x instead of an RP1", v); return "another chip answered"; }
    u32 low = mmio_r32(other + PLACE_REGISTERS);
    u64 place = wide(low & ~15u, (low >> 1 & 3) == 2 ? mmio_r32(other + PLACE_REGISTERS + 4) : 0);
    if (!passes(place)) {
        if (place >> 32) return "its address is out of reach";
        mmio_w32(chip + HEAD_WINDOW, (u32)((place + RP1_WINDOWS - 1) >> 16 & 0xFFF0) << 16 | (u32)(place >> 16 & 0xFFF0));
    }
    mmio_w32(chip + HEAD_COMMAND, (mmio_r32(chip + HEAD_COMMAND) & 0xFFFF) | COMMAND_ON);
    mmio_w32(other + HEAD_COMMAND, (mmio_r32(other + HEAD_COMMAND) & 0xFFFF) | COMMAND_ON);
    u64 at = find_out(place);
    if (!at) at = make_out(place);
    if (!at) return "there is no way to its address";
    if (!probe_read(at, &v) || v == 0xFFFFFFFF) { klog("bridge: %llx reads %x", at, v); return "its registers cannot be read"; }
    board.rp1 = at;
    board.dma_base = memory_for_devices(memory_end);
    klog("bridge: RP1 (%x) is at %llx, devices see the memory at %llx", v, at, board.dma_base);
    return NULL;
}

void bridge_start(void) {
    static bool done;
    int node = tree_find("brcm,bcm2712-pcie", -1);
    if (done || node < 0) return;
    done = true;
    int rp1 = tree_child(node, -1);
    if (rp1 < 0) return;
    u64 from, size;
    u32 kind;
    if (!tree_place(node, 0, &chip, NULL) || !tree_window(node, 0, &kind, &from, &board.rp1_listed, &size)) return;
    const char *why = open_bridge(boot.heap_base + boot.heap_size);
    if (why) klog("bridge: no USB or network, because the RP1 chip cannot be used: %s", why);
}

bool device_place(int node, int index, u64 *at) {
    if (!tree_place(node, index, at, NULL)) return false;
    if (!board.rp1_listed || *at < board.rp1_listed || *at - board.rp1_listed >= RP1_ROOM) return true;
    *at = board.rp1 + (*at - board.rp1_listed);
    return board.rp1;
}
