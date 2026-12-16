"""Starts the ARM edition on two emulated boards that have parts like the Raspberry Pi 5's.

  python tests/boards.py pi4 out.png      the Raspberry Pi screen path (mailbox)
  python tests/boards.py zynq out.png     DWC3 USB 3, Cadence network and SD card
"""
import os, subprocess, sys, time
from PIL import Image

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path[:0] = [ROOT, os.path.join(ROOT, "tools")]
import build
from mktree import TWO, cells, text, write

PORT = 45493
PI4 = {
    "compatible": text("raspberrypi,4-model-b", "brcm,bcm2711"), "model": text("Raspberry Pi 4 (QEMU)"), **TWO,
    "memory@0": {"device_type": text("memory"), "reg": cells(0, 0, 0, 0x3C000000)},
    "soc": {"compatible": text("simple-bus"), "#address-cells": cells(1), "#size-cells": cells(1),
            "ranges": cells(0x7E000000, 0, 0xFE000000, 0x01800000, 0x40000000, 0, 0xFF800000, 0x00800000),
            "mailbox@7e00b880": {"compatible": text("brcm,bcm2835-mbox"), "reg": cells(0x7E00B880, 0x40)},
            "serial@7e201000": {"compatible": text("arm,pl011"), "reg": cells(0x7E201000, 0x200)},
            "interrupt-controller@40041000": {"compatible": text("arm,gic-400"), "reg": cells(0x40041000, 0x1000, 0x40042000, 0x2000)}},
}
ZYNQ = {
    "compatible": text("xlnx,zynqmp"), "model": text("ZCU102 (QEMU)"), **TWO,
    "memory@0": {"device_type": text("memory"), "reg": cells(0, 0, 0, 0x40000000)},
    "psci": {"compatible": text("arm,psci-0.2"), "method": text("smc")},
    "axi": {"compatible": text("simple-bus"), **TWO, "ranges": b"",
            "interrupt-controller@f9010000": {"compatible": text("arm,gic-400"), "reg": cells(0, 0xF9010000, 0, 0x10000, 0, 0xF9020000, 0, 0x20000)},
            "mmc@ff160000": {"compatible": text("arasan,sdhci-8.9a"), "reg": cells(0, 0xFF160000, 0, 0x1000)},
            "mmc@ff170000": {"compatible": text("arasan,sdhci-8.9a"), "reg": cells(0, 0xFF170000, 0, 0x1000)},
            "ethernet@ff0b0000": {"compatible": text("cdns,zynqmp-gem", "cdns,macb"), "reg": cells(0, 0xFF0B0000, 0, 0x1000), "local-mac-address": bytes.fromhex("525400123456")},
            "usb@fe200000": {"compatible": text("snps,dwc3"), "reg": cells(0, 0xFE200000, 0, 0x40000)},
            "usb@fe300000": {"compatible": text("snps,dwc3"), "reg": cells(0, 0xFE300000, 0, 0x40000)},
            "usb@nowhere": {"compatible": text("snps,dwc3"), "reg": cells(0x1F, 0x00200000, 0, 0x40000)}},
}

def start(board, image, log, extra=()):
    tree = os.path.join(build.B, board + ".dtb")
    open(tree, "wb").write(write(PI4 if board == "pi4" else ZYNQ))
    command = [os.path.join(build.QEMU, "qemu-system-aarch64.exe"), "-kernel", image, "-dtb", tree, "-display", "none",
               "-serial", "file:" + log, "-monitor", "tcp:127.0.0.1:%d,server,nowait" % PORT]
    if board == "pi4": command += ["-M", "raspi4b"]
    else: command += ["-M", "xlnx-zcu102", "-m", "1024", "-nic", "user"]
    return subprocess.Popen(command + list(extra))

if __name__ == "__main__":
    board, out, extra = sys.argv[1], sys.argv[2], sys.argv[3:]
    image = build.build_arm(["-DSERIAL_LOG"])
    log, picture = os.path.join(build.B, board + ".log"), os.path.join(build.B, board + ".ppm")
    if os.path.exists(log): os.remove(log)
    machine = start(board, image, log, extra)
    try:
        time.sleep(20)
        if board == "pi4": build.monitor(PORT, ["screendump " + picture.replace("\\", "/")], 1.0); Image.open(picture).save(out)
        else:
            memory = os.path.join(build.B, board + ".mem")
            build.monitor(PORT, ["pmemsave 0 0x4000000 " + memory.replace("\\", "/")], 3.0)
            data = open(memory, "rb").read()
            machine.kill(); machine.wait()
            open(log, "wb").write(data[data.rindex(b"[    0", 0, data.index(b"memory: protection is on, data cannot run\n[")):].split(b"\0")[0])
    finally:
        machine.kill()
    print(open(log, errors="replace").read())
