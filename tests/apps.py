"""Opens each larger G+ app in the 32-bit edition, types into it, and saves one picture with all of them.
Run: python tests/apps.py out.png [app ...]"""
import os
import shutil
import subprocess
import sys
import time

from PIL import Image

sys.path.insert(0, os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
import build

PORT = 45497
WIDE, TALL = 770, 600
KEYS = {" ": "spc", "=": "equal", "(": "shift-9", ")": "shift-0", "*": "shift-8", "+": "shift-equal", "-": "minus", "/": "slash",
        "^": "shift-6", ":": "shift-semicolon", ".": "dot", ",": "comma", "\n": "ret", "<": "left", ">": "right", "V": "down", "A": "up", "#": "backspace", "~": "tab"}
TYPED = {
    "writer": "A  letter from Gamma\nDear reader,\nthis text was typed into the writer. It wraps long lines at the edge of the page, and the cursor can go anywhere in it.\nYours, Gamma",
    "slides": "V" + "#" * 28 + "ask one question\nshow one picture\nstop early",
    "contacts": "",
    "tasks": "buy milk\ncall the bank\nwater the plants\n",
    "budget": "850 rent\n12.50 lunch\n+1900 pay\n~43.20 train\n",
    "convert": "~~~72",
    "timer": " ",
    "flash": " ",
    "typing": "the",
    "solitaire": "   ",
    "freecell": "",
    "sheets": "item\nrent\nfood\nbooks\nsum\n~AAAAAcost\n850\n312.5\n64\n=sum(b2:b4)\n=avg(b2:b4)\n=b5/0\n=b9\n=b8\n",
    "graphs": "~" + "#" * 12 + "x^3/20 - x\n~1/x\n",
    "calendar": ">call the library\nVpay the rent\n",
    "mines": "",
    "blocks": "<<< >>> A<  A> < >> ",
    "chess": "",
}


def key(letter):
    return "sendkey " + KEYS.get(letter, letter if letter.islower() or letter.isdigit() else "shift-" + letter.lower())


def photograph(name, seconds):
    with open(os.path.join(build.B, "test_commands.txt"), "w", newline="\n") as out:
        out.write("sleep 1\nrun %s\n" % name)
    for source in ("main.c", "gsh.c", "log.c", "cpu.c"):
        os.utime(os.path.join(build.ROOT, "kernel", source))
    build.build(["-DSERIAL_LOG", "-DTEST_COMMANDS", "-DTEST_TOP=690"], publish=False)
    image, picture = os.path.join(build.B, "apps.img"), os.path.join(build.B, "apps.ppm")
    shutil.copy(os.path.join(build.B, "gamma2.img"), image)
    emulator = subprocess.Popen(build.qemu_cmd(32, image, True, PORT))
    try:
        time.sleep(16)
        build.monitor(PORT, [key(letter) for letter in TYPED[name]], 0.12)
        build.monitor(PORT, ["screendump " + picture.replace("\\", "/")], 1)
        time.sleep(seconds)
        build.monitor(PORT, ["screendump " + picture.replace("\\", "/")], 1)
        return Image.open(picture).convert("RGB")
    finally:
        emulator.kill()


def main():
    names = sys.argv[2:] or list(TYPED)
    sheet = Image.new("RGB", (3 * WIDE, (len(names) + 2) // 3 * TALL))
    for i, name in enumerate(names):
        sheet.paste(photograph(name, 2).crop((130, 70, 130 + WIDE, 70 + TALL)), (i % 3 * WIDE, i // 3 * TALL))
        print(name, "photographed")
    sheet.save(sys.argv[1])


if __name__ == "__main__":
    main()
