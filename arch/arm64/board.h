#pragma once
#include "../../kernel/gamma.h"

#define PI_DMA_BASE 0x1000000000ull

typedef struct {
    char name[64];
    bool pi5;
    u64 serial, interrupts, interrupt_cpu, config, mailbox, clock, pci, pci_size;
    u64 io_base, memory_base, memory_size;
    u64 rp1, rp1_listed, dma_base;
    const char *power;
} board_t;
extern board_t board;

typedef struct { u64 from, to; } span_t;

bool tree_open(const void *at);
u32 tree_size(void);
int tree_find(const char *compatible, int after);
int tree_child(int parent, int after);
int tree_named(const char *name, int after);
const u8 *tree_value(int node, const char *name, int *len);
bool tree_place(int node, int index, u64 *at, u64 *size);
bool tree_on(int node);
bool tree_window(int node, int index, u32 *kind, u64 *from, u64 *to, u64 *size);

void bridge_start(void);
bool device_place(int node, int index, u64 *at);
bool probe_read(u64 at, u32 *value);

void memory_map(u64 tables, u64 tables_size, u64 dma, u64 dma_size, const span_t *ram, int nram);
void cpu_map_use(u64 root);

bool screen_start(u64 room);
bool pi_ask(u32 tag, u32 values[2]);
bool pi_address(u8 mac[6]);
void card_start(int node);
void network_start(int node, u64 dma_base);
