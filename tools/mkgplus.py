"""Builds kernel/gpfiles.c: the G+ example programs and the Learn G+ page, built into Gamma 2."""
import os, glob
root = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
src = os.path.join(root, "gplus")

def cstr(text):
    out = []
    for line in text.replace("\r\n", "\n").split("\n"):
        e = line.replace("\\", "\\\\").replace('"', '\\"').replace("\t", "    ")
        out.append('"' + e + '\\n"')
    return "\n    ".join(out)

entries = []
for f in sorted(glob.glob(os.path.join(src, "*.gp"))):
    entries.append(("gplus/" + os.path.basename(f), open(f, encoding="utf-8").read()))
entries.append(("system/gplus.html", open(os.path.join(src, "learn.html"), encoding="utf-8").read()))
with open(os.path.join(root, "kernel", "gpfiles.c"), "w", encoding="utf-8") as o:
    o.write("/* made by tools/mkgplus.py from the gplus folder - do not edit */\n#include \"gamma.h\"\n\n")
    o.write("const char *const gp_builtin_files[][2] = {\n")
    for name, text in entries:
        o.write('    {"%s",\n    %s},\n' % (name, cstr(text)))
    o.write("    {0, 0}};\n")
print("gpfiles.c: %d files" % len(entries))
