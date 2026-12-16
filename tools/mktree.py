"""Writes device trees: short descriptions of a computer's parts for the ARM edition.

  python tools/mktree.py     writes build/pi5.dtb (Raspberry Pi 5 and 500)
"""
import os, struct

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))

def cells(*values): return struct.pack(">%dI" % len(values), *values)
def text(*values): return b"".join(v.encode() + b"\0" for v in values)

def write(tree):
    body, names = bytearray(), bytearray()
    def add(name, node):
        body.extend(struct.pack(">I", 1) + name.encode() + b"\0")
        body.extend(b"\0" * (-len(body) % 4))
        for key, value in node.items():
            if isinstance(value, dict): continue
            at = names.find(b"\0" + key.encode() + b"\0")
            if at < 0 and not names.startswith(key.encode() + b"\0"):
                at = len(names) - 1
                names.extend(key.encode() + b"\0")
            at += 1
            body.extend(struct.pack(">III", 3, len(value), at) + value + b"\0" * (-len(value) % 4))
        for key, value in node.items():
            if isinstance(value, dict): add(key, value)
        body.extend(struct.pack(">I", 2))
    add("", tree)
    body.extend(struct.pack(">I", 9))
    start = 40 + 16
    head = struct.pack(">10I", 0xD00DFEED, start + len(body) + len(names), start, start + len(body), 40, 17, 16, 0, len(names), len(body))
    return head + b"\0" * 16 + bytes(body) + bytes(names)

TWO = {"#address-cells": cells(2), "#size-cells": cells(2)}
RAM = 0x02000000
RAM_WIDE = 0x43000000

def pi5():
    usb = {"compatible": text("snps,dwc3"), "dr_mode": text("host"), "status": text("okay")}
    return {
        "compatible": text("raspberrypi,5-model-b", "raspberrypi,500", "brcm,bcm2712"),
        "model": text("Raspberry Pi 5"), **TWO,
        "aliases": {"ethernet0": text("/axi/pcie@1000120000/rp1/ethernet@100000"), "serial10": text("/soc@107c000000/serial@7d001000")},
        "chosen": {"stdout-path": text("serial10:115200n8")},
        "memory@0": {"device_type": text("memory"), "reg": cells(0, 0, 0, 0x28000000)},
        "psci": {"compatible": text("arm,psci-1.0", "arm,psci-0.2"), "method": text("smc")},
        "soc@107c000000": {
            "compatible": text("simple-bus"), "#address-cells": cells(1), "#size-cells": cells(1),
            "ranges": cells(0, 0x10, 0, 0x80000000),
            "mailbox@7c013880": {"compatible": text("brcm,bcm2835-mbox"), "reg": cells(0x7C013880, 0x40)},
            "serial@7d001000": {"compatible": text("arm,pl011", "arm,primecell"), "reg": cells(0x7D001000, 0x200), "status": text("okay")},
            "gpio@7d508500": {"compatible": text("brcm,bcm7445-gpio", "brcm,brcmstb-gpio"), "reg": cells(0x7D508500, 0x40)},
            "gpio@7d517c00": {"compatible": text("brcm,bcm7445-gpio", "brcm,brcmstb-gpio"), "reg": cells(0x7D517C00, 0x40)},
            "interrupt-controller@7fff9000": {"compatible": text("arm,gic-400"), "reg": cells(0x7FFF9000, 0x1000, 0x7FFFA000, 0x2000)},
        },
        "axi": {
            "compatible": text("simple-bus"), **TWO,
            "ranges": cells(0, 0, 0, 0, 0x10, 0, 0x10, 0, 0x10, 0, 1, 0, 0x14, 0, 0x14, 0, 4, 0, 0x18, 0, 0x18, 0, 4, 0, 0x1C, 0, 0x1C, 0, 4, 0),
            "mmc@1000fff000": {"compatible": text("brcm,bcm2712-sdhci"), "reg": cells(0x10, 0x00FFF000, 0, 0x260, 0x10, 0x00FFF400, 0, 0x200), "status": text("okay")},
            "pcie@1000120000": {
                "compatible": text("brcm,bcm2712-pcie"), "device_type": text("pci"), "reg": cells(0x10, 0x00120000, 0, 0x9310),
                "#address-cells": cells(3), "#size-cells": cells(2), "status": text("okay"),
                "ranges": cells(RAM, 0, 0, 0x1F, 0, 0, 0xFFFFFFFC, RAM_WIDE, 4, 0, 0x1C, 0, 3, 0),
                "rp1": {
                    "compatible": text("simple-bus"), **TWO,
                    "ranges": cells(0xC0, 0x40000000, RAM, 0, 0, 0, 0x00410000),
                    "ethernet@100000": {"compatible": text("raspberrypi,rp1-gem", "cdns,macb"), "reg": cells(0xC0, 0x40100000, 0, 0x4000),
                                        "local-mac-address": b"\0" * 6, "phy-mode": text("rgmii-id"), "status": text("okay")},
                    "gpio@d0000": {"compatible": text("raspberrypi,rp1-gpio"), "reg": cells(0xC0, 0x400D0000, 0, 0xC000, 0xC0, 0x400E0000, 0, 0xC000, 0xC0, 0x400F0000, 0, 0xC000)},
                    "usb@200000": {"reg": cells(0xC0, 0x40200000, 0, 0x100000), **usb},
                    "usb@300000": {"reg": cells(0xC0, 0x40300000, 0, 0x100000), **usb},
                },
            },
        },
    }

if __name__ == "__main__":
    out, new = os.path.join(ROOT, "build", "pi5.dtb"), write(pi5())
    if not os.path.exists(out) or open(out, "rb").read() != new: open(out, "wb").write(new)
