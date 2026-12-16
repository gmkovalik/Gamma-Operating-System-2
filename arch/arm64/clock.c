#include "board.h"

#define TAG_GET_TIME 0x00030087
#define TAG_SET_TIME 0x00038087
#define CLOCK_NOW 0x00
#define CLOCK_SET 0x08

static i64 offset;
static bool known;

u64 time_measure(void) { return 0; }

static i64 seconds(void) {
    u32 v[2] = {0, 0};
    if (board.clock) return mmio_r32(board.clock + CLOCK_NOW);
    if (!known && board.pi5 && pi_ask(TAG_GET_TIME, v)) offset = (i64)v[1] - (i64)(now_ms() / 1000);
    known = true;
    return offset + now_ms() / 1000;
}

void rtc_read(datetime_t *t) { date_from_seconds(seconds(), t); }

void rtc_write(const datetime_t *t) {
    i64 s = date_to_seconds(t);
    u32 v[2] = {0, (u32)s};
    if (board.clock) mmio_w32(board.clock + CLOCK_SET, (u32)s);
    offset = s - (i64)(now_ms() / 1000);
    known = true;
    if (board.pi5) pi_ask(TAG_SET_TIME, v);
}
