import os, random, subprocess, sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
EXE = os.path.abspath(sys.argv[1])
RUNS = int(sys.argv[2]) if len(sys.argv) > 2 else 200
WEB = os.path.join(ROOT, "tests", "web")
WORK = os.path.join(ROOT, "build", "damaged")
PIECES = [b"<table>", b"</div>", b"<select>", b"<", b">", b"'", b'"', b"<script>", b"</script>", b"{", b"}", b"(", b"&#", b"<svg>", b"\xff\xfe",
          b"position:fixed;", b"display:grid;", b"width:999999999px;", b"float:left;", b"while(1)", b".remove()", b"innerHTML=''", b"<td colspan=9999>"]


def damaged(data, rng):
    data = bytearray(data)
    for _ in range(rng.randint(1, 12)):
        at = rng.randrange(len(data))
        kind = rng.random()
        if kind < .4:
            data[at:at] = rng.choice(PIECES)
        elif kind < .7:
            del data[at:at + rng.randint(1, 60)]
        else:
            start = rng.randrange(len(data))
            data[at:at] = data[start:start + rng.randint(1, 400)]
    return bytes(data)


def main():
    os.makedirs(WORK, exist_ok=True)
    pages = [open(os.path.join(WEB, n), "rb").read() for n in os.listdir(WEB) if n.endswith(".html")]
    bad = 0
    for seed in range(RUNS):
        rng = random.Random(seed)
        with open(os.path.join(WORK, "page.html"), "wb") as f:
            f.write(damaged(rng.choice(pages), rng))
        try:
            done = subprocess.run([EXE, WORK, "page.html", os.path.join(WORK, "out.raw"), "tab", "type:ab", "tab", "enter", "wait:50"], capture_output=True, timeout=90)
            code, text = done.returncode, (done.stdout + done.stderr)[-700:]
        except subprocess.TimeoutExpired:
            code, text = "too slow", b""
        if code:
            bad += 1
            print("seed", seed, "->", code, text.decode("utf-8", "replace"))
    print("%d damaged pages, %d problems" % (RUNS, bad))
    sys.exit(bad > 0)


main()
