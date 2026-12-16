#!/usr/bin/env python3
"""Gamma 2 build script.

  python build.py                build both editions and the disk image
  python build.py pi             build the Raspberry Pi 5 and 500 image
  python build.py run32|run64|runarm    build, then start it in QEMU
  python build.py shot32 N out.png [secs]   boot demo scene N headless and save a screenshot
"""
import hashlib, os, re, sys, struct, subprocess, glob, shutil, socket, time

ROOT = os.path.dirname(os.path.abspath(__file__))
B = os.path.join(ROOT, "build")
ZIG = [sys.executable, "-m", "ziglang"]
QEMU = r"C:\Program Files\qemu"
os.makedirs(B, exist_ok=True)

STACK_GUARDS = ["-Xclang", "-stack-protector", "-Xclang", "2"]
COMMON = ["-ffreestanding", "-nostdlib", *STACK_GUARDS, "-mgeneral-regs-only", "-O2",
          "-Wall", "-Wextra", "-Wno-unused-parameter", "-Wno-sign-compare", "-Wno-missing-field-initializers", "-Wno-c23-extensions", "-fno-pic"]
FLOAT_FLAGS = [c for c in COMMON if c != "-mgeneral-regs-only"] + ["-fno-math-errno"]

def flags_for(source):
    return FLOAT_FLAGS if os.path.basename(source).startswith("js") else COMMON

def run(cmd):
    r = subprocess.run(cmd, cwd=ROOT)
    if r.returncode:
        sys.exit("build failed: " + " ".join(cmd[:6]) + " ...")

def newer(target, sources):
    if not os.path.exists(target): return True
    t = os.path.getmtime(target)
    return any(os.path.getmtime(s) > t for s in sources)

def fingerprint(sources):
    h = hashlib.sha256()
    for s in sorted(sources):
        h.update(os.path.basename(s).encode())
        h.update(open(s, "rb").read().replace(b"\r\n", b"\n"))
    return h.hexdigest()

def make_again(product, tool, sources):
    product, tool = os.path.join(ROOT, "kernel", product), os.path.join(ROOT, "tools", tool)
    mark, now = product + ".from", fingerprint(sources + [tool])
    if os.path.exists(product) and os.path.exists(mark) and open(mark).read().strip() == now: return
    run([sys.executable, tool])
    open(mark, "w", newline="\n").write(now + "\n")

def assets():
    make_again("assets.c", "mkassets.py", [])
    make_again("gpfiles.c", "mkgplus.py", [f for f in glob.glob(os.path.join(ROOT, "gplus", "*")) if os.path.isfile(f)])

def headers():
    return glob.glob(os.path.join(ROOT, "kernel", "*.h")) + glob.glob(os.path.join(ROOT, "kernel", "*.js"))

def kernel_sources():
    return sorted(glob.glob(os.path.join(ROOT, "kernel", "*.c")))

PROGRAMS = {"32": ["-target", "x86-freestanding-none", "-mcpu=i686"], "64": ["-target", "x86_64-freestanding-none"], "arm": ["-target", "aarch64-freestanding-none"]}

def programs():
    parts = glob.glob(os.path.join(ROOT, "programs", "*.h"))
    for s in glob.glob(os.path.join(ROOT, "programs", "*.c")):
        for bits, target in PROGRAMS.items():
            out = os.path.join(B, os.path.basename(s)[:-2] + bits + ".app")
            if newer(out, [s] + parts):
                run(ZIG + ["cc"] + target + ["-ffreestanding", "-nostdlib", "-fPIE", "-pie", "-fno-stack-protector", "-O2", "-s", "-Wall", "-Wextra",
                           "-Wl,-e,_start", "-o", out, s])

def extra_parts(source):
    return glob.glob(os.path.join(B, "*.app")) if source.endswith("programs.c") else []

def build32(defs):
    objs = []
    for s in kernel_sources() + [os.path.join(ROOT, "arch", "x86_32", "main32.c"), os.path.join(ROOT, "arch", "x86_32", "entry32.S")]:
        o = os.path.join(B, "o32_" + os.path.basename(s) + ".o")
        hdr = headers()
        if newer(o, [s] + hdr + extra_parts(s)) or s.endswith("main.c"):
            run(ZIG + ["cc", "-target", "x86-freestanding-none", "-mcpu=i686", "-c", s, "-o", o] + flags_for(s) + defs)
        objs.append(o)
    elf = os.path.join(B, "kernel32.elf")
    run(ZIG + ["cc", "-target", "x86-freestanding-none", "-mcpu=i686", "-nostdlib", "-static",
               "-T", os.path.join(ROOT, "arch", "x86_32", "link32.ld"), "-o", elf] + objs)
    run(ZIG + ["objcopy", "-O", "binary", elf, os.path.join(B, "kernel32.bin")])
    # boot sector + stage 2
    bo = os.path.join(B, "boot32.o")
    run(ZIG + ["cc", "-target", "x86-freestanding-none", "-c", os.path.join(ROOT, "boot", "boot32.S"), "-o", bo])
    belf = os.path.join(B, "boot32.elf")
    run(ZIG + ["cc", "-target", "x86-freestanding-none", "-nostdlib", "-static", "-T", os.path.join(ROOT, "boot", "boot.ld"), "-o", belf, bo])
    run(ZIG + ["objcopy", "-O", "binary", belf, os.path.join(B, "boot32.bin")])

def build64(defs):
    target = ["-target", "x86_64-uefi-msvc", "-mno-red-zone", "-mno-stack-arg-probe"]
    hdr = headers()
    floats, plain = [], []
    for s in kernel_sources():
        if flags_for(s) is COMMON:
            plain.append(s)
            continue
        o = os.path.join(B, "o64_" + os.path.basename(s) + ".obj")
        if newer(o, [s] + hdr):
            run(ZIG + ["cc", "-c", s, "-o", o] + target + [c for c in FLOAT_FLAGS if c != "-fno-pic"] + defs)
        floats.append(o)
    srcs = plain + floats + [os.path.join(ROOT, "arch", "x86_64", "efi.c"), os.path.join(ROOT, "arch", "x86_64", "isr64.S")]
    out = os.path.join(B, "BOOTX64.EFI")
    run(ZIG + ["cc", "-o", out] + target +
        [c for c in COMMON if c != "-fno-pic"] + defs + srcs)

PC_ONLY = {"cpu.c", "paging.c", "apic.c", "acpi.c", "aml.c", "ps2.c", "clock.c"}
ARM = ["-target", "aarch64-freestanding-none", "-mcpu=cortex_a53", "-fPIE", "-fvisibility=hidden"]

def build_arm(defs):
    run([sys.executable, os.path.join("tools", "mktree.py")])
    here = os.path.join(ROOT, "arch", "arm64")
    parts = headers() + glob.glob(os.path.join(here, "*.h"))
    objs = []
    for s in [s for s in kernel_sources() if os.path.basename(s) not in PC_ONLY] + sorted(glob.glob(os.path.join(here, "*.[cS]"))):
        o = os.path.join(B, "oarm_" + ("arch_" if s.startswith(here) else "") + os.path.basename(s) + ".o")
        if newer(o, [s] + parts + extra_parts(s)) or os.path.basename(s) in ("main.c", "machine.c", "cpu.c", "gsh.c", "log.c"):
            run(ZIG + ["cc", "-c", s, "-o", o] + ARM + [c for c in flags_for(s) if c != "-fno-pic"] + defs)
        objs.append(o)
    elf, out = os.path.join(B, "kernelarm.elf"), os.path.join(B, "kernelarm.img")
    run(ZIG + ["cc", "-nostdlib", "-pie", "-Wl,-e,kernel_start", "-Wl,-z,max-page-size=4096", "-T", os.path.join(here, "link.ld"), "-o", elf] + ARM[:3] + objs)
    run(ZIG + ["objcopy", "-O", "binary", elf, out])
    return out

# ---------------- disk image: MBR boot code + FAT16 EFI partition ----------------
PART_LBA = 8192
PART_SECTORS = 65536   # 32 MB

def short_name(name):
    base, _, kind = name.upper().partition(".")
    return (base.ljust(8) + kind.ljust(3)).encode()

def name_entries(name, number):
    """The directory entries that hold a long name, and the short name that goes with it."""
    base, _, kind = name.upper().partition(".")
    if len(base) <= 8 and len(kind) <= 3 and name == name.upper(): return b"", short_name(name)
    short = (re.sub("[^A-Z0-9]", "", base)[:6] + "~%d" % number).ljust(8).encode() + kind[:3].ljust(3).encode()
    check = 0
    for c in short: check = ((check & 1) << 7) + (check >> 1) + c & 0xFF
    text = name.encode("utf-16-le") + b"\0\0"
    text += b"\xFF" * (-len(text) % 26) if len(text) % 26 else b""
    if not len(name) % 13: text = text[:-26]
    parts = [text[i:i + 26] for i in range(0, len(text), 26)]
    out = b""
    for i in range(len(parts), 0, -1):
        p = parts[i - 1]
        out += bytes([i | (0x40 if i == len(parts) else 0)]) + p[:10] + b"\x0F\0" + bytes([check]) + p[10:22] + b"\0\0" + p[22:]
    return out, short

def fat16(tree, sectors=PART_SECTORS):
    """tree: names to bytes, or to another tree for a folder. Returns the partition bytes."""
    spc, rsv, nfat, rootents = 4, 4, 2, 512
    clusters = (sectors - rsv - 32) // spc
    fatsz = ((clusters + 2) * 2 + 511) // 512
    root_lba = rsv + nfat * fatsz
    data_lba = root_lba + rootents * 32 // 512
    img = bytearray(sectors * 512)
    bs = bytearray(512)
    bs[0:3] = b"\xEB\x3C\x90"
    bs[3:11] = b"GAMMA2  "
    struct.pack_into("<HBHBHHBHHHII", bs, 11, 512, spc, rsv, nfat, rootents, 0, 0xF8, fatsz, 63, 255, PART_LBA, sectors)
    struct.pack_into("<BBBI11s8s", bs, 36, 0x80, 0, 0x29, 0x47414D32, b"GAMMA2     ", b"FAT16   ")
    bs[510:512] = b"\x55\xAA"
    img[0:512] = bs
    fat = [0xFFF8, 0xFFFF]
    csize = spc * 512

    def alloc(n):
        start = len(fat)
        for i in range(n):
            fat.append(start + i + 1 if i < n - 1 else 0xFFFF)
        return start

    def entry(short, attr, cluster, size):
        e = bytearray(32)
        e[0:11] = short
        e[11] = attr
        struct.pack_into("<HHHHHH", e, 14, 0, 0x5A21, 0x5A21, 0, 0, 0x5A21)
        struct.pack_into("<HI", e, 26, cluster, size)
        return bytes(e)

    def store(data):
        c = alloc(max(1, (len(data) + csize - 1) // csize))
        off = (data_lba + (c - 2) * spc) * 512
        img[off:off + len(data)] = data
        return c

    def folder(items, above):
        here = alloc(1) if above is not None else 0
        out = b"" if above is None else entry(b".          ", 0x10, here, 0) + entry(b"..         ", 0x10, above, 0)
        for number, (name, item) in enumerate(items.items(), 1):
            long, short = name_entries(name, number)
            c, size = (folder(item, here), 0) if isinstance(item, dict) else (store(item), len(item))
            out += long + entry(short, 0x10 if isinstance(item, dict) else 0x20, c, size)
        if above is None: return out
        if len(out) > csize: sys.exit("too many files in one folder of the disk image")
        off = (data_lba + (here - 2) * spc) * 512
        img[off:off + len(out)] = out
        return here

    root = entry(b"GAMMA2     ", 0x08, 0, 0) + folder(tree, None)
    if len(fat) > clusters: sys.exit("the files do not fit on the disk image")
    img[root_lba * 512:root_lba * 512 + len(root)] = root
    fb = bytearray(fatsz * 512)
    for i, v in enumerate(fat):
        struct.pack_into("<H", fb, i * 2, v)
    for k in range(nfat):
        o = (rsv + k * fatsz) * 512
        img[o:o + len(fb)] = fb
    return img

PI_CONFIG = b"""# Gamma 2 for the Raspberry Pi 5 and 500
arm_64bit=1
kernel=kernel_2712.img
os_check=0
pciex4_reset=0
enable_uart=1
"""
PI_TREES = ("bcm2712-rpi-5-b.dtb", "bcm2712d0-rpi-5-b.dtb", "bcm2712-rpi-500.dtb")

def make_pi_image(kernel, path):
    data, tree = open(kernel, "rb").read(), open(os.path.join(B, "pi5.dtb"), "rb").read()
    img = bytearray(PART_LBA * 512)
    img[446:462] = struct.pack("<B3sB3sII", 0x80, b"\xFE\xFF\xFF", 0x0E, b"\xFE\xFF\xFF", PART_LBA, PART_SECTORS)
    img[510:512] = b"\x55\xAA"
    img += fat16({"CONFIG.TXT": PI_CONFIG, "kernel_2712.img": data, **{name: tree for name in PI_TREES}})
    open(path, "wb").write(img)
    return len(data)

def make_image(path):
    boot = bytearray(open(os.path.join(B, "boot32.bin"), "rb").read())
    kern = open(os.path.join(B, "kernel32.bin"), "rb").read()
    ksec = (len(kern) + 511) // 512
    if 5 + ksec > PART_LBA:
        sys.exit("32-bit kernel too large for the boot area")
    assert len(boot) == 2560, len(boot)
    struct.pack_into("<I", boot, 516, ksec)
    # partition 1: EFI system partition (FAT16), active so old BIOSes accept the disk
    pe = struct.pack("<B3sB3sII", 0x80, b"\xFE\xFF\xFF", 0xEF, b"\xFE\xFF\xFF", PART_LBA, PART_SECTORS)
    boot[446:462] = pe
    img = bytearray(PART_LBA * 512)
    img[0:2560] = boot
    img[5 * 512:5 * 512 + len(kern)] = kern
    efi = open(os.path.join(B, "BOOTX64.EFI"), "rb").read()
    img += fat16({"EFI": {"BOOT": {"BOOTX64.EFI": efi}}})
    open(path, "wb").write(img)
    return len(kern), len(efi)

def build(defs=None, publish=True):
    defs = defs or []
    assets()
    programs()
    build32(defs)
    build64(defs)
    k, e = make_image(os.path.join(B, "gamma2.img"))
    if not publish: return
    dist = os.path.join(ROOT, "dist")
    os.makedirs(os.path.join(dist, "EFI", "BOOT"), exist_ok=True)
    shutil.copy(os.path.join(B, "gamma2.img"), os.path.join(dist, "gamma2.img"))
    shutil.copy(os.path.join(B, "BOOTX64.EFI"), os.path.join(dist, "EFI", "BOOT", "BOOTX64.EFI"))
    print("built: 32-bit kernel %d KB, 64-bit kernel %d KB -> dist/gamma2.img" % (k // 1024, e // 1024))

def build_pi():
    assets()
    programs()
    kernel = build_arm(["-DSERIAL_LOG"])
    os.makedirs(os.path.join(ROOT, "dist"), exist_ok=True)
    size = make_pi_image(kernel, os.path.join(ROOT, "dist", "gamma2-pi5.img"))
    print("built: ARM kernel %d KB -> dist/gamma2-pi5.img" % (size // 1024))

def qemu_cmd(bits, img, headless=False, port=0, disk="if=ide"):
    if bits == "arm":
        cmd = [os.path.join(QEMU, "qemu-system-aarch64.exe"), "-M", "virt", "-cpu", "cortex-a72", "-m", "1024", "-kernel", img,
               "-device", "ramfb", "-device", "qemu-xhci,id=x", "-device", "usb-kbd,bus=x.0", "-device", "usb-mouse,bus=x.0",
               "-nic", "user,model=e1000", "-device", "intel-hda", "-device", "hda-duplex", "-rtc", "base=localtime"]
        if headless:
            cmd += ["-display", "none", "-monitor", "tcp:127.0.0.1:%d,server,nowait" % port]
        return cmd
    if bits == 32:
        cmd = [os.path.join(QEMU, "qemu-system-i386.exe"), "-m", "256", "-vga", "std"]
    else:
        cmd = [os.path.join(QEMU, "qemu-system-x86_64.exe"), "-m", "512", "-vga", "std",
               "-drive", "if=pflash,format=raw,readonly=on,file=" + os.path.join(QEMU, "share", "edk2-x86_64-code.fd")]
    cmd += ["-drive", "file=%s,format=raw,%s" % (img, disk), "-rtc", "base=localtime"]
    if headless:
        cmd += ["-display", "none", "-monitor", "tcp:127.0.0.1:%d,server,nowait" % port]
    return cmd

def monitor(port, cmds, wait=0.3):
    s = socket.create_connection(("127.0.0.1", port), timeout=5)
    time.sleep(0.2)
    s.recv(65536)
    for c in cmds:
        s.sendall((c + "\n").encode())
        time.sleep(wait)
        try: s.recv(65536)
        except Exception: pass
    s.close()

def shot(bits, scene, out, secs, actions=None):
    build(["-DDEMO_SCENE=%d" % scene], publish=False)
    img = os.path.join(B, "shot.img")
    shutil.copy(os.path.join(B, "gamma2.img"), img)
    port = 45450 + bits
    p = subprocess.Popen(qemu_cmd(bits, img, True, port))
    try:
        time.sleep(secs)
        if actions:
            monitor(port, actions)
            time.sleep(1.0)
        ppm = os.path.join(B, "shot.ppm")
        if os.path.exists(ppm): os.remove(ppm)
        monitor(port, ["screendump " + ppm.replace("\\", "/")], wait=1.0)
        from PIL import Image
        Image.open(ppm).save(out)
        print("screenshot:", out)
    finally:
        p.kill()

def test(bits, script, out, secs, extra):
    """Run terminal commands inside Gamma 2 in QEMU; their output comes back over the serial port."""
    shutil.copy(script, os.path.join(B, "test_commands.txt"))
    for name in ("main.c", "gsh.c", "log.c", "cpu.c"):
        os.utime(os.path.join(ROOT, "kernel", name))
    build(["-DSERIAL_LOG", "-DTEST_COMMANDS"], publish=False)
    img, log = os.path.join(B, "test%d.img" % bits), os.path.join(B, "test%d.log" % bits)
    shutil.copy(os.path.join(B, "gamma2.img"), img)
    if os.path.exists(log): os.remove(log)
    port = 45460 + bits
    disk = "if=none,id=stick" if any("drive=stick" in e for e in extra) else "if=ide"
    p = subprocess.Popen(qemu_cmd(bits, img, True, port, disk) + ["-serial", "file:" + log] + extra)
    try:
        for _ in range(int(secs * 2)):
            time.sleep(0.5)
            if p.poll() is not None: break
            if os.path.exists(log) and b"TESTS ENDED" in open(log, "rb").read(): break
        time.sleep(1)
        if p.poll() is not None:
            print("the computer turned itself off (exit code %d)" % p.returncode)
            return
        steps = os.path.splitext(script)[0] + ".mon"
        if os.path.exists(steps):
            for line in open(steps).read().splitlines():
                if line.startswith("wait "): time.sleep(float(line[5:]))
                else: monitor(port, [line], 0.1)
        ppm = os.path.join(B, "test.ppm")
        monitor(port, ["screendump " + ppm.replace("\\", "/")], wait=1.0)
        from PIL import Image
        Image.open(ppm).save(out)
    finally:
        p.kill()
        for name in ("main.c", "gsh.c", "log.c", "cpu.c"):
            os.utime(os.path.join(ROOT, "kernel", name))
        if os.path.exists(log): print(open(log, "rb").read().decode("utf-8", "replace"))

if __name__ == "__main__":
    a = sys.argv[1:]
    if not a:
        build()
    elif a[0] == "pi":
        build_pi()
    elif a[0] == "runarm":
        build_pi()
        subprocess.Popen(qemu_cmd("arm", os.path.join(B, "kernelarm.img")))
    elif a[0] in ("run32", "run64"):
        build()
        subprocess.Popen(qemu_cmd(32 if a[0] == "run32" else 64, os.path.join(B, "gamma2.img")))
    elif a[0] in ("test32", "test64"):
        test(int(a[0][4:]), a[1], a[2], float(a[3]), a[4:])
    elif a[0] in ("shot32", "shot64"):
        shot(32 if a[0] == "shot32" else 64, int(a[1]), a[2], float(a[3]) if len(a) > 3 else 6,
             a[4].split(";") if len(a) > 4 else None)
