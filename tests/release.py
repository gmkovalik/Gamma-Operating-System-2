import os, shutil, subprocess, sys, time
from PIL import Image

sys.path.insert(0, os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
import build

shots = []
for bits in (32, 64):
    image = os.path.join(build.B, f"release{bits}.img")
    shutil.copy(os.path.join(build.ROOT, "dist", "gamma2.img"), image)
    command = build.qemu_cmd(bits, image, True, 45470 + bits, "if=none,id=stick")
    machine = subprocess.Popen(command + ["-device", "usb-ehci,id=e", "-device", "usb-storage,drive=stick,bus=e.0,bootindex=0"])
    try:
        time.sleep(25)
        picture = os.path.join(build.B, "release.ppm")
        build.monitor(45470 + bits, ["screendump " + picture.replace("\\", "/")], 1.0)
        shots.append(Image.open(picture).resize((1024, 768)))
    finally:
        machine.kill()
both = Image.new("RGB", (2048, 768))
for n, shot in enumerate(shots): both.paste(shot, (n * 1024, 0))
both.save(sys.argv[1])
