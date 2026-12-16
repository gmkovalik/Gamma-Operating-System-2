# Gamma 2 default wallpaper: textured deep blue, a large white Gamma/2 and a
# speckled word "GAMMA" tilted back in perspective.
import os, sys, io, contextlib, random
sys.path.insert(0, os.path.dirname(__file__))
with contextlib.redirect_stdout(io.StringIO()):
    import mkassets as A
from PIL import Image, ImageDraw, ImageFont, ImageFilter

def background(w, h, seed=7):
    rnd = random.Random(seed)
    base = Image.new("RGB", (w, h))
    px = base.load()
    cx, cy = w * 0.35, h * 0.35
    maxd = (w * w + h * h) ** 0.5
    for y in range(h):
        for x in range(w):
            t = (((x - cx) ** 2 + (y - cy) ** 2) ** 0.5) / maxd       # 0 near upper-left, ~1 far corner
            r, g, b = 22 - 14 * t, 34 - 26 * t, 214 - 120 * t
            n = rnd.randint(-14, 14)
            px[x, y] = (int(max(0, r + n * 0.4)), int(max(0, g + n * 0.5)), int(max(0, min(255, b + n))))
    return base

def speckle(size, seed=3):
    rnd = random.Random(seed)
    im = Image.new("RGB", size)
    px = im.load()
    pal = [(0x6E, 0x86, 0xA8), (0x8A, 0xA2, 0xC0), (0x52, 0x68, 0x8C), (0xB4, 0xC4, 0xD8), (0x3C, 0x50, 0x78)]
    for y in range(size[1]):
        for x in range(size[0]):
            px[x, y] = pal[rnd.randrange(len(pal))]
    return im

def perspective_word(text, height):
    f = ImageFont.truetype(A.fpath("NotoSans-Bold.ttf"), height)
    bb = f.getbbox(text)
    w, h = bb[2] - bb[0] + 20, bb[3] - bb[1] + 20
    m = Image.new("L", (w, h), 0)
    ImageDraw.Draw(m).text((10 - bb[0], 10 - bb[1]), text, font=f, fill=255)
    # tilt: left edge small and low, right edge tall, as if lying back in space
    out_w, out_h = int(w * 0.95), int(h * 1.6)
    src_quad = (0, 0, w, 0, w, h, 0, h)
    dst = [(0, out_h * 0.42), (out_w, 0), (out_w, out_h), (out_w * 0.02, out_h * 0.80)]
    coeffs = find_coeffs(dst, [(0, 0), (w, 0), (w, h), (0, h)])
    return m.transform((out_w, out_h), Image.PERSPECTIVE, coeffs, Image.BICUBIC)

def find_coeffs(pa, pb):
    # perspective coefficients mapping output points pa onto source points pb
    import numpy as np
    mat = []
    for p1, p2 in zip(pa, pb):
        mat.append([p1[0], p1[1], 1, 0, 0, 0, -p2[0] * p1[0], -p2[0] * p1[1]])
        mat.append([0, 0, 0, p1[0], p1[1], 1, -p2[1] * p1[0], -p2[1] * p1[1]])
    A_ = np.array(mat, dtype=float)
    B = np.array(pb, dtype=float).reshape(8)
    return list(np.linalg.solve(A_, B))

def make_wallpaper(w=1024, h=768):
    img = background(w, h)
    # tilted speckled word with a dark shadow
    word = perspective_word("GAMMA", int(h * 0.20))
    ww = int(w * 0.50)
    word = word.resize((ww, int(word.height * ww / word.width)), Image.LANCZOS)
    wx, wy = int(w * 0.43), int(h * 0.36)
    shadow = Image.new("RGB", word.size, (4, 6, 60))
    img.paste(shadow, (wx + 8, wy + 10), word.filter(ImageFilter.GaussianBlur(4)))
    img.paste(speckle(word.size), (wx, wy), word)
    # big white Gamma/2
    lg = A.logo_image(int(h * 0.22))
    lw = int(w * 0.30)
    lg = lg.resize((lw, int(lg.height * lw / lg.width)), Image.LANCZOS)
    lx, ly = int(w * 0.15), int(h * 0.40)
    img.paste(Image.new("RGB", lg.size, (10, 10, 70)), (lx + 5, ly + 6), lg.filter(ImageFilter.GaussianBlur(3)))
    img.paste(Image.new("RGB", lg.size, (255, 255, 255)), (lx, ly), lg)
    return img

if __name__ == "__main__":
    out = os.path.join(A.ROOT, "build", "wallpaper.png")
    make_wallpaper().save(out)
    print(out)
