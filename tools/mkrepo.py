"""Builds the folder gamma-apps, which Gamma downloads apps from once it is on GitHub.
Gamma's Apps window reads index.txt there and downloads the apps from the folder apps.
Run: python tools/mkrepo.py"""
import glob
import hashlib
import os
import re
import shutil
import subprocess
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
OUT = os.path.join(ROOT, "gamma-apps")
KEY = os.path.join(os.path.expanduser("~"), ".gamma", "apps-key.pem")
OPENSSL = shutil.which("openssl") or r"C:\Program Files\Git\usr\bin\openssl.exe"
README = """# Gamma apps

Apps for [Gamma 2](../README.md). They are written in G+, the language that comes with it.

To get them, open **Apps** on the Gamma desktop and press **Get more**. Nothing here needs to be downloaded by hand.

## What is here

%s
## Separate programs

The folder `programs` has two ready programs that run outside the kernel: `security` attacks Gamma to check its protection, and `post` sends messages between programs. They are not in the Apps window. In the Terminal, for the 64-bit edition (use `security32.app` or `securityarm.app` for the others):

```
wget https://raw.githubusercontent.com/gmkovalik/Gamma-Operating-System-2/main/gamma-apps/programs/security64.app -O security.app
wget https://raw.githubusercontent.com/gmkovalik/Gamma-Operating-System-2/main/gamma-apps/programs/security.sh -O security.sh
sh security.sh
```

## Changing an app

1. Edit its file in `gplus` (or `gplus/extra`) of this repository.
2. Raise the version on its `# App:` line, for example from 1.0 to 1.1. Gamma offers an update only when the number is higher.
3. Run `python tools/mkrepo.py` and push the folder `gamma-apps`.

`index.txt` has one line for every app: file, version, group, title, size, SHA-256, the parts it needs, and what it does. Gamma refuses a download that does not match its size and SHA-256. `index.sig` is the signature of that list; Gamma refuses a list that was not signed with the maker's key.

## Drivers

`drivers.txt` is written by hand. Gamma's Network and Devices windows look in it for files that a device needs. Each line has: the device numbers, title, file name in Documents, where to download it, size, SHA-512, the file inside the package, and a sentence about its licence. The files themselves stay with their makers; none are stored here. `drivers.sig` is the signature, made by `tools/mkrepo.py`.
"""


def read_app(path):
    data = open(path, "rb").read().replace(b"\r\n", b"\n")
    text = data.decode("utf-8")
    head = text.split("\n")[:4]
    first = re.match(r"# (.+?) - (.+)", head[0])
    tag = next((re.match(r"# App: (\S+) ([\d.]+)$", line) for line in head if line.startswith("# App: ")), None)
    if not tag:
        return None
    if not first or "|" in head[0]:
        sys.exit("%s: the first line must look like: # Title - what it does" % path)
    needs = re.findall(r'^use "([^"]+)"', text, re.M)
    about = first[2] if len(first[2]) < 112 else first[2][:first[2].rindex(" ", 0, 108)] + "..."
    if len(first[1]) > 31 or len(",".join(needs)) > 79 or len(os.path.basename(path)) > 39:
        sys.exit("%s: the title, the file name or the list of parts is too long" % path)
    about = about[0].upper() + about[1:]
    row = [os.path.basename(path), tag[2], tag[1], first[1], str(len(data)), hashlib.sha256(data).hexdigest(), ",".join(needs), about]
    return row, data


def openssl(*arguments, data=None):
    made = subprocess.run([OPENSSL, *arguments], input=data, capture_output=True)
    if made.returncode:
        sys.exit("openssl: " + made.stderr.decode(errors="replace"))
    return made.stdout


def sign(name):
    """Writes NAME.sig for NAME.txt. The key never leaves this computer. Gamma has only its public half, in kernel/appkey.h."""
    if not os.path.exists(KEY):
        os.makedirs(os.path.dirname(KEY), exist_ok=True)
        openssl("ecparam", "-name", "prime256v1", "-genkey", "-noout", "-out", KEY)
    public = openssl("ec", "-in", KEY, "-pubout", "-outform", "DER")[-65:]
    with open(os.path.join(ROOT, "kernel", "appkey.h"), "w", newline="\n") as out:
        out.write("".join(", ".join("0x%02x" % b for b in public[i:i + 13]) + ",\n" for i in range(0, 65, 13)))
    with open(os.path.join(OUT, name + ".txt"), "rb") as listed:
        der = openssl("dgst", "-sha256", "-sign", KEY, data=listed.read())
    at, halves = 2, []
    for _ in range(2):
        size = der[at + 1]
        halves.append(int.from_bytes(der[at + 2:at + 2 + size], "big").to_bytes(32, "big"))
        at += 2 + size
    with open(os.path.join(OUT, name + ".sig"), "w", newline="\n") as out:
        out.write(b"".join(halves).hex() + "\n")


def main():
    os.makedirs(os.path.join(OUT, "apps"), exist_ok=True)
    rows, names = [], set()
    for path in sorted(glob.glob(os.path.join(ROOT, "gplus", "*.gp")) + glob.glob(os.path.join(ROOT, "gplus", "extra", "*.gp"))):
        app = read_app(path)
        if not app:
            continue
        rows.append(app[0])
        names.add(app[0][0])
        with open(os.path.join(OUT, "apps", app[0][0]), "wb") as out:
            out.write(app[1])
    for old in glob.glob(os.path.join(OUT, "apps", "*.gp")):
        if os.path.basename(old) not in names:
            os.remove(old)
    missing = {need for row in rows for need in row[6].split(",") if need} - names
    if missing:
        sys.exit("these parts are used but not here: " + ", ".join(sorted(missing)))
    index = ("gamma-apps 1\n" + "".join("|".join(row) + "\n" for row in rows)).encode("utf-8")
    with open(os.path.join(OUT, "index.txt"), "wb") as out:
        out.write(index)
    sign("index")
    sign("drivers")
    table = "| App | Group | Version | What it does |\n| --- | --- | --- | --- |\n"
    table += "".join("| %s | %s | %s | %s |\n" % (row[3], row[2], row[1], row[7]) for row in sorted(rows, key=lambda r: (r[2], r[3])) if row[2] != "Parts")
    with open(os.path.join(OUT, "README.md"), "w", encoding="utf-8", newline="\n") as out:
        out.write(README % table)
    shared = os.path.join(OUT, "programs")
    os.makedirs(shared, exist_ok=True)
    for name in ("security", "post"):
        for kind in ("32", "64", "arm"):
            shutil.copy(os.path.join(ROOT, "build", name + kind + ".app"), shared)
    shutil.copy(os.path.join(ROOT, "programs", "security.sh"), shared)
    with open(os.path.join(OUT, ".gitattributes"), "w", newline="\n") as out:
        out.write("* -text\n")
    print("gamma-apps: %d files" % len(rows))


if __name__ == "__main__":
    main()
