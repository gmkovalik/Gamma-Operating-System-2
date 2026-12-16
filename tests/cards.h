#include "../kernel/gamma.h"
u32 card_r32(u64 a); void card_w32(u64 a, u32 v);
u16 card_r16(u64 a); void card_w16(u64 a, u16 v);
u8 card_r8(u64 a); void card_w8(u64 a, u8 v);
#define mmio_r32 card_r32
#define mmio_w32 card_w32
#define mmio_r16 card_r16
#define mmio_w16 card_w16
#define mmio_r8 card_r8
#define mmio_w8 card_w8
#define io_wait()
