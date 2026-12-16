#include "host.h"
#include "../arch/arm64/board.h"

static const u8 pi5[] __attribute__((aligned(8))) = {
#embed "../build/pi5.dtb"
};

static bool at(const char *kind, int nth, int index, u64 want) {
    int node = -1;
    u64 got = 0;
    do node = tree_find(kind, node); while (node >= 0 && nth--);
    if (node < 0 || !tree_on(node) || !tree_place(node, index, &got, NULL)) return false;
    if (got != want) printf("%s: %llx instead of %llx\n", kind, got, want);
    return got == want;
}

int main(void) {
    int len;
    u64 from = 1, size = 0;
    CHECK("the Raspberry Pi 5 tree opens", tree_open(pi5) && tree_size() == sizeof pi5);
    CHECK("nothing opens as a tree by mistake", !tree_open("not a tree") && !tree_open(NULL));
    CHECK("it is a BCM2712", tree_find("brcm,bcm2712", -1) >= 0 && tree_find("brcm,bcm2711", -1) < 0);
    CHECK("memory", tree_place(tree_named("memory", -1), 0, &from, &size) && !from && size == 0x28000000);
    CHECK("mailbox", at("brcm,bcm2835-mbox", 0, 0, 0x107C013880));
    CHECK("serial port", at("arm,pl011", 0, 0, 0x107D001000));
    CHECK("interrupt controller", at("arm,gic-400", 0, 0, 0x107FFF9000) && at("arm,gic-400", 0, 1, 0x107FFFA000));
    CHECK("SD card", at("brcm,bcm2712-sdhci", 0, 0, 0x1000FFF000) && at("brcm,bcm2712-sdhci", 0, 1, 0x1000FFF400));
    CHECK("SD card power pins", at("brcm,brcmstb-gpio", 1, 0, 0x107D517C00));
    CHECK("both USB controllers", at("snps,dwc3", 0, 0, 0x1F00200000) && at("snps,dwc3", 1, 0, 0x1F00300000) && !at("snps,dwc3", 2, 0, 0));
    CHECK("network", at("cdns,macb", 0, 0, 0x1F00100000));
    CHECK("RP1 pins", at("raspberrypi,rp1-gpio", 0, 0, 0x1F000D0000) && at("raspberrypi,rp1-gpio", 0, 1, 0x1F000E0000) && at("raspberrypi,rp1-gpio", 0, 2, 0x1F000F0000));
    CHECK("power by smc", !strcmp((const char *)tree_value(tree_find("arm,psci-0.2", -1), "method", &len), "smc") && len == 4);
    return test_failures;
}
