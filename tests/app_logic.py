"""Checks what some G+ apps work out, not how they look: python tests/app_logic.py"""
import os
import random
import re
import shutil
import subprocess
import sys
import tempfile
from math import isclose

from fuzz_apps import TOOL, build_tool, programs

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
# kind, unit, unit to read, amount, expected
CONVERSIONS = [(1, 4, 3, 1, 2.54), (1, 7, 2, 1, 1.609344), (2, 2, 5, 1000, 35.27396), (2, 4, 1, 1, .45359237), (3, 4, 1, 1, 3.785411784), (4, 3, 1, 60, 96.56064),
               (5, 3, 1, 1, 4046.8564), (7, 3, 4, 2, 2e9), (8, 2, 1, 212, 100), (8, 1, 2, -40, -40)]
COUNT_CARDS = """
function count_all()
    found = []
    for each pile in [%s]
        for each c in pile
            if c > 0
                add c to found
            end
        end
    end
    for i from 1 to 4
        for r from 1 to homes[i]
            add (i - 1) * 13 + r to found
        end
    end
    for each p in columns
        for each c in p
            add c to found
        end
    end
    say "CHECK " + (join(sort(found), " ") = join(range(1, 52), " "))
end
"""
WRITER_CHECK = """    else if k = "f12"
        say "TEXT<" + as_text() + ">"
        bad = 0
        for p from 1 to length(words)
            at = 1
            for each w in wrap(p)
                if w[1] != at and length(words[p]) > 0
                    bad = bad + 1
                end
                at = w[2] + 1
            end
            if at != length(words[p]) + 1
                bad = bad + 1
            end
        end
        say "WRAP " + bad
"""
WRITER_FILES = """
bodies = ["# no title", "-> arrow", "->> far", "\\\\ slash", "- dash", "** star", "plain", "", "## two", "\\\\\\\\ twice"]
good = 0
for l from 1 to 6
    for a from 1 to 3
        words = copy(bodies)
        looks = []
        aligns = []
        repeat length(bodies) times
            add l to looks
            add a to aligns
        end
        from_text(as_text())
        if join(words, "|") = join(bodies, "|") and looks[4] = l and aligns[4] = a and looks[1] = l
            good = good + 1
        end
    end
end
say "KEPT " + good
"""


def source(name):
    return open(os.path.join(ROOT, "gplus", name + ".gp"), encoding="utf-8").read()


def run(text, events=""):
    with tempfile.TemporaryDirectory() as folder:
        for path in programs():
            shutil.copy(path, folder)
        path = os.path.join(folder, "t.gp")
        open(path, "w", encoding="utf-8", newline="\n").write(text)
        return subprocess.run([TOOL, path] + (["-e", events] if events else []), capture_output=True, text=True, encoding="utf-8").stdout


def convert():
    asks = "".join("kind = %d\nunit = %d\nsay worked_out(%s, %d)\n" % (kind, unit, amount, to) for kind, unit, to, amount, _ in CONVERSIONS)
    out = run(source("convert").split("window(")[0] + asks).split()
    return len(out) == len(CONVERSIONS) and all(isclose(float(got), want[4], rel_tol=2e-4, abs_tol=1e-4) for got, want in zip(out, CONVERSIONS))


def cards(name, loose, width, height):
    text = source(name).replace('    else if k = "n"\n', '    else if k = "z"\n        count_all()\n    else if k = "n"\n') + COUNT_CARDS % loose
    for seed in range(25):
        chance = random.Random(seed)
        events = ["click %d %d" % (chance.randrange(14, width), chance.randrange(46, height)) if chance.random() < .93 else chance.choice(["click 120 15", "key enter", "key u"]) for _ in range(450)]
        if "CHECK true" not in run(text, ";".join(events + ["key z"])):
            return False
    return True


def edits(chance, steps):
    """Random keys for the writer, and the paragraphs that a correct writer has afterwards."""
    lines, line, at, keys = [""], 0, 0, []
    for _ in range(steps):
        key = chance.choice(["left", "right", "enter", "backspace", "delete"] + list("abc  defg hi jklm") * 2)
        if key == "enter" and chance.random() < .6:
            continue
        keys.append("space" if key == " " else key)
        if key == "left":
            if at: at -= 1
            elif line: line -= 1; at = len(lines[line])
        elif key == "right":
            if at < len(lines[line]): at += 1
            elif line < len(lines) - 1: line += 1; at = 0
        elif key == "enter":
            lines[line:line + 1] = [lines[line][:at], lines[line][at:]]
            line += 1; at = 0
        elif key == "backspace":
            if at: lines[line] = lines[line][:at - 1] + lines[line][at:]; at -= 1
            elif line: at = len(lines[line - 1]); lines[line - 1:line + 1] = [lines[line - 1] + lines[line]]; line -= 1
        elif key == "delete":
            if at < len(lines[line]): lines[line] = lines[line][:at] + lines[line][at + 1:]
            elif line < len(lines) - 1: lines[line:line + 2] = [lines[line] + lines[line + 1]]
        else:
            lines[line] = lines[line][:at] + key + lines[line][at:]; at += 1
    return keys, "\n".join(lines)


def writer():
    spot = "    else\n        return\n    end\n    lay_out()"
    text = source("writer")
    if text.count(spot) != 1:
        return False
    text = text.replace(spot, WRITER_CHECK + spot)
    for seed in range(30):
        keys, want = edits(random.Random(seed), 900)
        out = run(text, ";".join("key " + key for key in keys + ["f12"]))
        got = re.search(r"TEXT<(.*?)>", out, re.S)
        if not got or got[1] != want or "WRAP 0" not in out:
            return False
    return True


def main():
    build_tool()
    checks = {
        "convert": convert,
        "solitaire": lambda: cards("solitaire", "stock, waste", 550, 420),
        "freecell": lambda: cards("freecell", "cells", 610, 460),
        "writer": writer,
        "writer files": lambda: "KEPT 18" in run(source("writer").split('window("Writer"')[0] + WRITER_FILES),
    }
    failed = [name for name, check in checks.items() if not check()]
    print("%d checks, failed: %s" % (len(checks), ", ".join(failed) or "none"))
    sys.exit(bool(failed))


if __name__ == "__main__":
    main()
