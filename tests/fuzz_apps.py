"""Sends random clicks, keys and ticks to every G+ app and reports any that stop with a problem.
Run: python tests/fuzz_apps.py [rounds] [app ...]"""
import glob
import os
import random
import re
import shutil
import subprocess
import sys
import tempfile

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
TOOL = os.path.join(ROOT, "build", "gptest.exe")
EVENTS = 700
KEYS = ["up", "down", "left", "right", "enter", "enter", "tab", "backspace", "delete", "home", "end", "pageup", "pagedown", "escape", "space", "space"] + list("abcxyz0123456789=+-*/^().,:|")
PHRASES = ["=sum(a1:b3)", "=a1/0", "=sin(a2)^2", "12.5 lunch", "+90 pay", "x^3", "1/x", "hello world "]


def build_tool():
    made = subprocess.run([sys.executable, "-m", "ziglang", "cc", "-O2", "-DGP_HOST", "-o", TOOL, os.path.join(ROOT, "tools", "gptest.c"),
                           os.path.join(ROOT, "kernel", "gplus.c")], capture_output=True, text=True)
    if made.returncode:
        sys.exit(made.stderr)


def events(width, height, chance):
    out = []
    while len(out) < EVENTS:
        kind = chance.random()
        if kind < 0.5:
            out.append("click %d %d" % (chance.randrange(width), chance.randrange(height)))
        elif kind < 0.9:
            out.append("key " + chance.choice(KEYS))
        elif kind < 0.95:
            out += ["key " + ("space" if letter == " " else letter) for letter in chance.choice(PHRASES)] + ["key enter"]
        else:
            out.append("tick 2")
    return ";".join(out)


def programs():
    return sorted(glob.glob(os.path.join(ROOT, "gplus", "*.gp")) + glob.glob(os.path.join(ROOT, "gplus", "extra", "*.gp")))


def apps():
    return [f for f in programs() if re.search(r"^# App: (?!Parts)", open(f, encoding="utf-8").read(), re.M)]


def main():
    rounds = int(sys.argv[1]) if len(sys.argv) > 1 else 5
    wanted = sys.argv[2:]
    build_tool()
    failed = 0
    with tempfile.TemporaryDirectory() as folder:
        for f in programs():
            shutil.copy(f, folder)
        for path in apps():
            name = os.path.basename(path)[:-3]
            if wanted and name not in wanted:
                continue
            copy = os.path.join(folder, name + ".gp")
            started = subprocess.run([TOOL, copy], capture_output=True, text=True, encoding="utf-8", errors="replace", timeout=120).stdout
            width, height = map(int, re.search(r'" (\d+)x(\d+)\]', started).groups())
            trouble = set()
            for seed in range(rounds):
                chance = random.Random(seed)
                answers = "|".join(chance.choice(["yes", "no", "test", "flash.txt", "x"]) for _ in range(60))
                run = subprocess.run([TOOL, copy, "-i", answers, "-e", events(width, height, chance)], capture_output=True, text=True, encoding="utf-8", errors="replace", timeout=400)
                if run.returncode:
                    trouble.add("round %d: %s" % (seed, (re.findall(r"ERROR.*", run.stdout) or ["exit code %d" % run.returncode])[-1]))
            failed += bool(trouble)
            print("%-12s %s" % (name, "ok" if not trouble else "FAILED\n    " + "\n    ".join(sorted(trouble)[:4])), flush=True)
    sys.exit(failed > 0)


if __name__ == "__main__":
    main()
