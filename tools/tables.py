"""Copies this Windows computer's ACPI tables into build/acpi, for the power table test.
They belong to the maker of the computer, so do not publish them.
Run: python tools/tables.py"""
import os
import struct
import sys
import winreg

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
OUT = os.path.join(ROOT, "build", "acpi")
PLACE = r"HARDWARE\ACPI"


def names(key):
    return [winreg.EnumKey(key, i) for i in range(winreg.QueryInfoKey(key)[0])]


def table(path):
    with winreg.OpenKey(winreg.HKEY_LOCAL_MACHINE, path) as key:
        for i in range(winreg.QueryInfoKey(key)[1]):
            _, data, kind = winreg.EnumValue(key, i)
            if kind == winreg.REG_BINARY:
                return path, data
        inside = names(key)
    return table(path + "\\" + inside[0]) if inside else (path, None)


def main():
    os.makedirs(OUT, exist_ok=True)
    with winreg.OpenKey(winreg.HKEY_LOCAL_MACHINE, PLACE) as key:
        found = [n for n in names(key) if n == "DSDT" or n.startswith("SSD")]
    if "DSDT" not in found:
        sys.exit("Windows does not show this computer's ACPI tables")
    for name in found:
        path, data = table(PLACE + "\\" + name)
        if not data or len(data) < 36 or struct.unpack_from("<I", data, 4)[0] != len(data):
            print("skipped", name)
            continue
        file = name + ".bin" if name == "DSDT" else "_".join([name, *path.split("\\")[3:]]) + ".ssdt"
        with open(os.path.join(OUT, file), "wb") as out:
            out.write(data)
    print("%d tables in build/acpi" % len(os.listdir(OUT)))


if __name__ == "__main__":
    main()
