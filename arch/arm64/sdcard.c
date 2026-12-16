#include "board.h"

#define BLOCK_SIZE 0x04
#define BLOCK_COUNT 0x06
#define ARGUMENT 0x08
#define MODE 0x0C
#define COMMAND 0x0E
#define ANSWER 0x10
#define DATA 0x20
#define STATE 0x24
#define HOST 0x28
#define POWER 0x29
#define CLOCK 0x2C
#define WAIT 0x2E
#define RESET 0x2F
#define EVENTS 0x30
#define EVENTS_ON 0x34
#define ABILITY 0x40
#define VERSION 0xFE

#define RESET_ALL 1
#define RESET_LINES 6
#define POWER_3V3 0x0F
#define HOST_4BIT 2
#define CLOCK_ON 1
#define CLOCK_READY 2
#define CLOCK_CARD 4
#define LONGEST_WAIT 14
#define COMMAND_BUSY 1u
#define DATA_BUSY 2u
#define CARD_READY (1u << 20)
#define DONE 1u
#define ALL_MOVED 2u
#define ROOM 0x10u
#define FILLED 0x20u
#define FAILED 0x8000u
#define MODE_COUNT 2
#define MODE_STOP 4
#define MODE_READ 0x10
#define MODE_MANY 0x20
#define WITH_DATA 0x20
enum { NO_ANSWER = 0, LONG = 0x09, OPEN = 0x02, SHORT = 0x1A, BUSY = 0x1B };
enum { GO_IDLE = 0, ASK_ID = 2, ASK_ADDRESS = 3, SET_BUS = 6, SELECT = 7, CHECK_VOLTAGE = 8, ASK_SIZE = 9, SET_BLOCK = 16, READ_MANY = 18, WRITE_MANY = 25, START = 41, NEXT_SPECIAL = 55 };
#define VOLTAGE_CHECK 0x1AA
#define ALL_VOLTAGES 0x00FF8000u
#define BIG_CARDS (1u << 30)
#define CARD_STARTED (1u << 31)
#define SLOW 400000
#define FAST 25000000
#define USUAL_CLOCK 200
#define SECTOR 512
#define MOST 256

#define PI_SPECIAL_DETECT 0x000
#define PI_SPECIAL_PINS 0x044
#define PI_SPECIAL_SPEED 0x1AC
#define PI_DETECT_FORCED (1u << 31)
#define PI_DETECT_LEVEL (1u << 30)
#define PI_PINS_SD 2
#define PI_SPEED_CHOSEN (1u << 31)
#define PI_POWER_PINS 0x107D517C00ull
#define PIN_OUT 0x04
#define PIN_IS_INPUT 0x08
#define PIN_LOW_VOLTAGE (1u << 3)
#define PIN_CARD_POWER (1u << 4)

typedef struct { u64 at; bool big; u32 address; } card_t;

static bool settle(u64 at, u32 mask, u32 want, u32 ms) {
    u64 end = now_ms() + ms;
    while ((mmio_r32(at) & mask) != want) if (now_ms() > end) return false;
    return true;
}

static void reset(card_t *c, u8 what) {
    mmio_w8(c->at + RESET, what);
    u64 end = now_ms() + 100;
    while (mmio_r8(c->at + RESET) & what && now_ms() < end) {}
}

static bool event(card_t *c, u32 want, u32 ms) {
    u64 end = now_ms() + ms;
    for (;;) {
        u32 now = mmio_r32(c->at + EVENTS);
        if (now & FAILED) break;
        if (now & want) { mmio_w32(c->at + EVENTS, want); return true; }
        if (now_ms() > end) break;
    }
    mmio_w32(c->at + EVENTS, 0xFFFFFFFF);
    reset(c, RESET_LINES);
    return false;
}

static bool order(card_t *c, int number, u32 argument, int kind) {
    if (!settle(c->at + STATE, COMMAND_BUSY | DATA_BUSY, 0, 500)) return false;
    mmio_w32(c->at + EVENTS, 0xFFFFFFFF);
    mmio_w32(c->at + ARGUMENT, argument);
    mmio_w16(c->at + COMMAND, (u16)(number << 8 | kind));
    if (!event(c, DONE, 500)) return false;
    return (kind & 3) != 3 || event(c, ALL_MOVED, 1000);
}

static u32 answer(card_t *c, int i) { return mmio_r32(c->at + ANSWER + i * 4); }
static bool special(card_t *c, int number, u32 argument, int kind) { return order(c, NEXT_SPECIAL, c->address, SHORT) && order(c, number, argument, kind); }

static bool set_clock(card_t *c, u32 speed) {
    u32 base = mmio_r32(c->at + ABILITY) >> 8 & 0xFF;
    bool newer = (mmio_r16(c->at + VERSION) & 0xFF) >= 2;
    if (!newer) base &= 0x3F;
    base = (base ? base : USUAL_CLOCK) * 1000000;
    u32 part = 1;
    while (part < (newer ? 512u : 128u) && base / (2 * part) > speed) part <<= 1;
    if (base <= speed) part = 0;
    mmio_w16(c->at + CLOCK, 0);
    mmio_w16(c->at + CLOCK, (u16)((part & 0xFF) << 8 | (part >> 8 & 3) << 6 | CLOCK_ON));
    u64 end = now_ms() + 100;
    while (!(mmio_r16(c->at + CLOCK) & CLOCK_READY)) if (now_ms() > end) return false;
    mmio_w16(c->at + CLOCK, mmio_r16(c->at + CLOCK) | CLOCK_CARD);
    sleep_ms(2);
    return true;
}

static bool move(disk_t *d, u64 lba, u32 n, u32 *to, const u32 *from) {
    card_t *c = d->drv;
    while (n) {
        u32 k = MIN(n, (u32)MOST);
        if (!settle(c->at + STATE, DATA_BUSY | COMMAND_BUSY, 0, 1000)) break;
        mmio_w16(c->at + BLOCK_SIZE, SECTOR);
        mmio_w16(c->at + BLOCK_COUNT, (u16)k);
        mmio_w16(c->at + MODE, MODE_COUNT | MODE_STOP | MODE_MANY | (to ? MODE_READ : 0));
        mmio_w32(c->at + EVENTS, 0xFFFFFFFF);
        mmio_w32(c->at + ARGUMENT, (u32)(c->big ? lba : lba * SECTOR));
        mmio_w16(c->at + COMMAND, (u16)((to ? READ_MANY : WRITE_MANY) << 8 | SHORT | WITH_DATA));
        if (!event(c, DONE, 500)) break;
        u32 done = 0;
        for (; done < k && event(c, to ? FILLED : ROOM, 2000); done++)
            for (int i = 0; i < SECTOR / 4; i++) {
                if (to) *to++ = mmio_r32(c->at + DATA);
                else mmio_w32(c->at + DATA, *from++);
            }
        if (done < k || !event(c, ALL_MOVED, 5000) || !settle(c->at + STATE, CARD_READY, CARD_READY, 5000)) break;
        lba += k;
        n -= k;
    }
    if (n) klog("%s: %s error at sector %u", d->name, to ? "read" : "write", (u32)lba);
    return !n;
}

static bool card_read(disk_t *d, u64 lba, u32 n, void *buf) { return move(d, lba, n, buf, NULL); }
static bool card_write(disk_t *d, u64 lba, u32 n, const void *buf) { return move(d, lba, n, NULL, buf); }

static u64 size_of(card_t *c) {
    u32 a = answer(c, 1), b = answer(c, 2);
    if (answer(c, 3) >> 22 & 3) return ((u64)(a >> 8 & 0x3FFFFF) + 1) << 10;
    u32 size = (b & 3) << 10 | a >> 22, times = (a >> 7 & 7) + 2, block = b >> 8 & 15;
    return block < 9 ? 0 : (u64)(size + 1) << (times + block - 9);
}

static u64 wake(card_t *c) {
    reset(c, RESET_ALL);
    mmio_w8(c->at + POWER, POWER_3V3);
    mmio_w8(c->at + HOST, 0);
    mmio_w8(c->at + WAIT, LONGEST_WAIT);
    mmio_w32(c->at + EVENTS_ON, 0xFFFFFFFF);
    sleep_ms(10);
    if (!set_clock(c, SLOW)) return 0;
    order(c, GO_IDLE, 0, NO_ANSWER);
    bool newer = order(c, CHECK_VOLTAGE, VOLTAGE_CHECK, SHORT) && (answer(c, 0) & 0xFFF) == VOLTAGE_CHECK;
    u64 end = now_ms() + 1200;
    do {
        if (!special(c, START, ALL_VOLTAGES | (newer ? BIG_CARDS : 0), OPEN) || now_ms() > end) return 0;
    } while (!(answer(c, 0) & CARD_STARTED));
    c->big = answer(c, 0) & BIG_CARDS;
    if (!order(c, ASK_ID, 0, LONG) || !order(c, ASK_ADDRESS, 0, SHORT)) return 0;
    c->address = answer(c, 0) & 0xFFFF0000u;
    if (!order(c, ASK_SIZE, c->address, LONG)) return 0;
    u64 sectors = size_of(c);
    if (!order(c, SELECT, c->address, BUSY) || !order(c, SET_BLOCK, SECTOR, SHORT)) return 0;
    if (special(c, SET_BUS, 2, SHORT)) mmio_w8(c->at + HOST, HOST_4BIT);
    return set_clock(c, FAST) ? sectors : 0;
}

static void pi_prepare(int node) {
    u64 extra, pins = 0;
    if (tree_place(node, 1, &extra, NULL)) {
        mmio_w32(extra + PI_SPECIAL_DETECT, (mmio_r32(extra + PI_SPECIAL_DETECT) & ~PI_DETECT_LEVEL) | PI_DETECT_FORCED);
        mmio_w32(extra + PI_SPECIAL_PINS, (mmio_r32(extra + PI_SPECIAL_PINS) & ~3u) | PI_PINS_SD);
        mmio_w32(extra + PI_SPECIAL_SPEED, (mmio_r32(extra + PI_SPECIAL_SPEED) & ~1u) | PI_SPEED_CHOSEN);
    }
    for (int other = -1; (other = tree_find("brcm,brcmstb-gpio", other)) >= 0 && pins != PI_POWER_PINS;) tree_place(other, 0, &pins, NULL);
    if (pins != PI_POWER_PINS) return;
    mmio_w32(pins + PIN_IS_INPUT, mmio_r32(pins + PIN_IS_INPUT) & ~(PIN_LOW_VOLTAGE | PIN_CARD_POWER));
    mmio_w32(pins + PIN_OUT, mmio_r32(pins + PIN_OUT) & ~(PIN_LOW_VOLTAGE | PIN_CARD_POWER));
    sleep_ms(20);
    mmio_w32(pins + PIN_OUT, mmio_r32(pins + PIN_OUT) | PIN_CARD_POWER);
    sleep_ms(20);
}

void card_start(int node) {
    card_t *c = kcalloc(sizeof *c);
    if (!tree_place(node, 0, &c->at, NULL)) { kfree(c); return; }
    if (board.pi5) pi_prepare(node);
    u64 sectors = wake(c);
    disk_t *d = sectors ? disk_add() : NULL;
    if (!d) { kfree(c); klog("sd: no card that Gamma can use"); return; }
    char size[24];
    d->sectors = sectors;
    d->drv = c;
    d->read = card_read;
    d->write = card_write;
    snprintf(d->name, sizeof d->name, "sd%d", ndisks - 1);
    strlcpy(d->model, "SD card", sizeof d->model);
    fmt_size(size, sizeof size, sectors * SECTOR);
    klog("%s: SD card, %s", d->name, size);
}
