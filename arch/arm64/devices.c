#include "board.h"
#include "../../kernel/usb.h"

#define USB_MODE 0xC110
#define USB_MODE_HOST (1u << 12)
#define USB_MODE_MASK (3u << 12)
#define USB_SWITCHES 0xC11C
#define USB_NEVER_PARK (7u << 15)
#define USB_ID 0xC120

void board_disks(void) {
    static const char *const kinds[] = {"brcm,bcm2712-sdhci", "arasan,sdhci-8.9a"};
    for (int i = 0; i < ARRAY_LEN(kinds); i++)
        for (int node = -1; (node = tree_find(kinds[i], node)) >= 0;) if (tree_on(node) && !tree_value(node, "non-removable", NULL)) card_start(node);
}

void board_usb(void) {
    bridge_start();
    for (int node = -1; (node = tree_find("snps,dwc3", node)) >= 0;) {
        u64 at;
        u32 id;
        if (!tree_on(node) || !device_place(node, 0, &at)) continue;
        if (!probe_read(at + USB_ID, &id) || (id >> 16 != 0x5533 && id >> 16 != 0x3331)) { klog("usb: there is no USB controller at %llx", at); continue; }
        mmio_w32(at + USB_MODE, (mmio_r32(at + USB_MODE) & ~USB_MODE_MASK) | USB_MODE_HOST);
        if (board.pi5) mmio_w32(at + USB_SWITCHES, mmio_r32(at + USB_SWITCHES) | USB_NEVER_PARK);
        xhci_start(at, board.dma_base);
    }
}

void board_net(void) {
    bridge_start();
    for (int node = -1; (node = tree_find("cdns,macb", node)) >= 0;) if (tree_on(node)) network_start(node, board.dma_base);
}
