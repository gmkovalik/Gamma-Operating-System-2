import glob, os, re, subprocess, sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
os.chdir(ROOT)
ZIG = [sys.executable, "-m", "ziglang", "cc"]
HOST = "-g -O1 -w -fno-builtin -fno-sanitize=alignment -Wl,--stack,8388608".split()
WEB = [f"kernel/{n}.c" for n in "lib gfx ui assets dom html css style sheet layout paint control picture jpeg inflate url".split()]
SCRIPTS = [f for f in sorted(glob.glob("kernel/js*.c")) if not f.endswith("jsshell.c")]


def build(name, sources):
    exe, stubs = f"build/t_{name}.exe", f"build/stubs_{name}.c"
    first = subprocess.run(ZIG + HOST + ["-ferror-limit=0", "-o", exe, *sources], capture_output=True, text=True)
    if first.returncode == 0: return exe
    real = [l for l in first.stderr.splitlines() if "error" in l and "undefined" not in l]
    made = subprocess.run([sys.executable, "tests/stubs.py"], input=first.stderr, capture_output=True, text=True).stdout
    open(stubs, "w").write(made)
    second = subprocess.run(ZIG + HOST + ["-o", exe, *sources, stubs], capture_output=True, text=True)
    if second.returncode: raise RuntimeError("\n".join(real[:10]) or second.stderr[-1500:])
    return exe


def run(*command, seconds=600):
    command = [os.path.abspath(command[0]), *map(str, command[1:])]
    r = subprocess.run(command, capture_output=True, text=True, encoding="utf-8", errors="replace", timeout=seconds)
    text = r.stdout + r.stderr
    bad = [l for l in text.splitlines() if re.search(r"\bFAIL\b|PANIC|runtime error", l)]
    return r.returncode == 0 and not bad, text, bad


def simple(name, *sources, arguments=()):
    return run(build(name, [f"tests/{name}.c", *sources]), *arguments)


def disk():
    sys.path.insert(0, "tools")
    import mkfat
    images = {"build/fat16.img": (24, 16), "build/fat32.img": (40, 32)}
    for path, size in images.items():
        mkfat.make(path, *size)
        if os.path.exists(path + ".after"): os.remove(path + ".after")
    good, text, bad = simple("disk", "tests/host.c", "kernel/lib.c", "kernel/fs.c", "kernel/gplus.c", "kernel/vault.c", "kernel/crypto.c", arguments=images)
    for path, (_, bits) in images.items():
        checked = run(sys.executable, "tools/mkfat.py", "check", path + ".after", bits)
        good &= checked[0]
        text += checked[1]
    return good, text, bad


def browser_program():
    return build("browser", ["tests/browser.c", "tests/host.c", *WEB, "kernel/page.c", "kernel/pageinput.c", "kernel/webform.c", "kernel/cookies.c", *SCRIPTS])


def browser():
    good, text, bad = run(browser_program(), "tests/web", "script.html", "build/page.raw", "wait:3000")
    return good and ", 0 bad" in text, text, bad


def timers():
    good, text, bad = run(browser_program(), "tests/web", "timers.html", "build/page.raw", "wait:50000")
    return good and text.count("ok   ") == 3, text, bad


def stubborn():
    good, text, bad = run(browser_program(), "tests/web", "stubborn.html", "build/page.raw", "wait:20000")
    return good and text.count("ok   ") == 1 and "FAIL" not in text, text, bad


def javascript():
    exe = "build/jstest.exe"
    made = subprocess.run(ZIG + ["-DJS_HOST", "-O1", "-w", "-fno-math-errno", "-fno-sanitize=all", "-o", exe, "tools/jstest.c", *[f for f in SCRIPTS if not f.endswith("jsweb.c")]], capture_output=True, text=True)
    if made.returncode: raise RuntimeError(made.stderr[-1500:])
    return run(sys.executable, "tools/jsoracle.py", "tools/jstests/language.js", "tools/jstests/library.js")


def crypto():
    exe = "build/t_crypto.exe"
    made = subprocess.run(ZIG + ["-DCRYPTO_HOST", "-O1", "-w", "-o", exe, "tools/cryptotest.c", "kernel/crypto.c"], capture_output=True, text=True)
    if made.returncode: raise RuntimeError(made.stderr[-1500:])
    return run(exe)


def cards():
    made = subprocess.run(ZIG + ["-target", "x86_64-windows-gnu", "-shared", "-O1", "-g0", "-w", "-fno-builtin", "-fno-sanitize=undefined", "-include", "tests/cards.h", "-o", "build/cards.dll",
                                 "tests/cards.c", *[f"kernel/{n}.c" for n in "wifi wpa ipw2200 b44 crypto lib".split()]], capture_output=True, text=True)
    if made.returncode: raise RuntimeError(made.stderr[-1500:])
    return run(sys.executable, "tests/cards.py")


def drivers():
    import hashlib, io, tarfile
    wanted = bytes(i * i & 255 for i in range(200000))
    with tarfile.open("build/package.tgz", "w:gz") as out:
        for name, data in (("pack/LICENSE", b"terms"), ("pack/wanted.fw", wanted), ("pack/other.fw", b"no")):
            entry = tarfile.TarInfo(name)
            entry.size = len(data)
            out.addfile(entry, io.BytesIO(data))
    total = 0
    for byte in wanted: total = (total * 31 + byte) & 0xFFFFFFFF
    digest = hashlib.sha512(open("build/package.tgz", "rb").read()).hexdigest()
    return simple("drivers", "tests/host.c", "kernel/lib.c", "kernel/crypto.c", "kernel/inflate.c", arguments=("build/package.tgz", digest, len(wanted), total))


def tree():
    subprocess.run([sys.executable, "tools/mktree.py"], check=True)
    return simple("tree", "tests/host.c", "kernel/lib.c", "arch/arm64/tree.c")


def acpi():
    tables = ["build/acpi/DSDT.bin", *sorted(glob.glob("build/acpi/*.ssdt"))]
    if not os.path.exists(tables[0]):
        subprocess.run([sys.executable, "tools/tables.py"])
    return run(build("aml", ["tests/aml.c", "kernel/aml.c", "kernel/lib.c", "kernel/mem.c"]), *tables)


TESTS = {
    "memory": lambda: simple("memory", "kernel/lib.c"),
    "crypto": crypto,
    "disk": disk,
    "web": lambda: simple("web", "tests/host.c", "kernel/lib.c", "kernel/url.c", "kernel/inflate.c", "kernel/cookies.c"),
    "gplus": lambda: simple("gplus", "tests/host.c", "kernel/lib.c", "kernel/gplus.c"),
    "shell": lambda: simple("shell", "tests/host.c", "kernel/lib.c", "kernel/fs.c", "kernel/gplus.c"),
    "javascript": javascript,
    "pictures": lambda: run(sys.executable, "tests/pictures.py", build("pictures", ["tests/pictures.c", "tests/host.c", "kernel/lib.c", "kernel/picture.c", "kernel/jpeg.c", "kernel/inflate.c"])),
    "browser": browser,
    "timers": timers,
    "stubborn": stubborn,
    "damage": lambda: run(sys.executable, "tests/browser_damage.py", browser_program(), 60),
    "cards": cards,
    "acpi": acpi,
    "pi tree": tree,
    "pi bridge": lambda: simple("bridge", "tests/host.c", "kernel/lib.c"),
    "drivers": drivers,
    "app logic": lambda: run(sys.executable, "tests/app_logic.py"),
    "app input": lambda: run(sys.executable, "tests/fuzz_apps.py", 3),
}

if __name__ == "__main__":
    failed = []
    for name in sys.argv[1:] or TESTS:
        try: good, text, bad = TESTS[name]()
        except (RuntimeError, OSError, subprocess.TimeoutExpired) as e: good, text, bad = False, str(e), []
        open(f"build/result_{name}.txt", "w", encoding="utf-8").write(text)
        print(f"{name:<12} {'ok' if good else 'FAILED, see build/result_' + name + '.txt'}", flush=True)
        for l in bad[:8]: print("   ", l)
        if not good: failed.append(name)
    sys.exit(len(failed))
