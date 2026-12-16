import io, os, random, struct, subprocess, sys
from PIL import Image

work = "build/pics"
os.makedirs(work, exist_ok=True)
random.seed(4)
base = Image.new("RGB", (97, 61))
for y in range(61):
    for x in range(97):
        base.putpixel((x, y), ((x * 5) % 256, (y * 7 + x) % 256, 255 - (x * y) % 256 // 2))
smooth = base.resize((203, 131), Image.BICUBIC)
alpha = smooth.convert("RGBA")
alpha.putalpha(Image.linear_gradient("L").resize(smooth.size))
made = {}
def save(name, im, **k):
    im.save(f"{work}/{name}", **k)
    made[name] = 0
save("rgb.png", smooth); save("rgba.png", alpha); save("gray.png", smooth.convert("L")); save("la.png", alpha.convert("LA"))
save("pal.png", smooth.quantize(200)); save("pal4.png", smooth.quantize(13), bits=4); save("one.png", smooth.convert("1"))
save("pal.gif", smooth.quantize(256)); save("small.gif", smooth.quantize(5)); save("laced.gif", smooth.quantize(64), interlace=1)
g = smooth.quantize(30); save("clear.gif", g, transparency=3)
save("rgb.bmp", smooth); save("pal.bmp", smooth.quantize(256)); save("one.bmp", smooth.convert("1"))
for sub in (0, 1, 2):
    save(f"s{sub}.jpg", smooth, quality=90, subsampling=sub); save(f"p{sub}.jpg", smooth, quality=90, subsampling=sub, progressive=True)
save("gray.jpg", smooth.convert("L"), quality=85)
save("restart.jpg", smooth, quality=85, restart_marker_blocks=3)
args = []
for n in made: args += [f"{work}/{n}", f"{work}/{n}.raw"]
r = subprocess.run([os.path.abspath(sys.argv[1]), *args], capture_output=True, text=True)
print(r.stdout.strip(), r.stderr.strip()[-500:], "exit", r.returncode)
bad = r.returncode != 0
for n in made:
    raw = open(f"{work}/{n}.raw", "rb").read()
    w, h = struct.unpack("ii", raw[:8])
    want = Image.open(f"{work}/{n}").convert("RGBA")
    if (w, h) != want.size: print(f"{n:14} FAIL size {w}x{h}"); bad = True; continue
    got = Image.frombytes("RGBA", (w, h), raw[8:], "raw", "BGRA")
    worst = total = 0
    for a, b in zip(got.getdata(), want.getdata()):
        if not a[3] and not b[3]: continue
        d = max(abs(p - q) for p, q in zip(a, b)); worst = max(worst, d); total += d
    limit = 0 if not n.endswith("jpg") else 4 if n in ("s0.jpg", "p0.jpg", "gray.jpg") else 14
    mean = total / (w * h)
    ok = mean <= limit and (worst == 0 or n.endswith("jpg"))
    bad |= not ok
    print(f"{n:14} {'ok' if ok else 'FAIL'}  mean {mean:.2f} worst {worst}")
sys.exit(bad)
