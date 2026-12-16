# Gamma OS asset generator: rasterizes fonts (Noto Sans / DejaVu Sans Mono,
# both under free licenses) and draws the icons and the gamma logo.
# Output: kernel/assets.c
import os, sys, math
from PIL import Image, ImageDraw, ImageFont

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
WINF = r"C:\Windows\Fonts"
import matplotlib
MPL = os.path.join(os.path.dirname(matplotlib.__file__), "mpl-data", "fonts", "ttf")

def fpath(name):
    for d in (WINF, MPL, os.path.join(ROOT, "fonts")):
        p = os.path.join(d, name)
        if os.path.exists(p):
            return p
    sys.exit("font not found: " + name)

GREEK = [0x386, 0x388, 0x389, 0x38A, 0x38C, *range(0x38E, 0x3A2), *range(0x3A3, 0x3CF)]
CYRILLIC = [0x401, 0x402, 0x403, 0x404, *range(0x405, 0x450), *range(0x451, 0x45D), 0x45E, 0x45F, 0x490, 0x491]
SIGNS = [0x2010, 0x2011, 0x2012, 0x2013, 0x2014, 0x2015, 0x2018, 0x2019, 0x201A, 0x201C, 0x201D, 0x201E, 0x2020, 0x2021, 0x2022, 0x2026, 0x2030, 0x2032, 0x2033,
         0x2039, 0x203A, 0x20AC, 0x2116, 0x2122, 0x2190, 0x2191, 0x2192, 0x2193, 0x2212, 0x2260, 0x2264, 0x2265, 0x25B2, 0x25BC]
WESTERN = [*range(0xA0, 0x100), 0x393, 0x3B3, *SIGNS]
LARGE = 34
GAME_SIGNS = [*range(0x2654, 0x2667)]
GAME_FONTS = ("font_ui", "font_mono", "font_big")
EXTRA = [*range(0xA0, 0x180), 0x218, 0x219, 0x21A, 0x21B, *GREEK, *CYRILLIC, *SIGNS]

FONTS = [  # c name, file, px
    ("font_ui",     "NotoSans-Regular.ttf", 13),
    ("font_bold",   "NotoSans-Bold.ttf", 13),
    ("font_ital",   "NotoSans-Italic.ttf", 13),
    ("font_mono",   "DejaVuSansMono.ttf", 13),
    ("font_body",   "NotoSans-Regular.ttf", 15),
    ("font_bodyb",  "NotoSans-Bold.ttf", 15),
    ("font_bodyi",  "NotoSans-Italic.ttf", 15),
    ("font_h1",     "NotoSans-Bold.ttf", 28),
    ("font_h2",     "NotoSans-Bold.ttf", 21),
    ("font_h3",     "NotoSans-Bold.ttf", 17),
    ("font_big",    "NotoSans-Regular.ttf", 34),
]

out = []
def emit(s): out.append(s)

def carray(name, data, ctype="u8", per=24):
    emit("static const %s %s[%d] = {" % (ctype, name, len(data)))
    for i in range(0, len(data), per):
        emit("  " + ",".join(str(x) for x in data[i:i+per]) + ",")
    emit("};")

def gen_font(cname, file, px):
    f = ImageFont.truetype(fpath(file), px)
    asc, desc = f.getmetrics()
    cps = list(range(32, 127)) + sorted(set(EXTRA if px < LARGE else WESTERN))
    missing = bytes(f.getmask(chr(0x10FFFE)))
    cps = cps[:95] + [cp for cp in cps[95:] if cp == 0xA0 or bytes(f.getmask(chr(cp))) != missing]
    if cname in GAME_FONTS:
        cps += GAME_SIGNS
    text_font, sign_font = f, ImageFont.truetype(fpath("DejaVuSans.ttf"), px)
    glyphs, alpha = [], []
    for cp in sorted(cps):
        ch = chr(cp)
        f = sign_font if cp in GAME_SIGNS else text_font
        adv = int(round(f.getlength(ch)))
        bb = f.getbbox(ch)
        if bb is None or bb[2] <= bb[0] or bb[3] <= bb[1] or cp in (32, 0xA0, 0xAD):
            glyphs.append((cp, 0, 0, 0, 0, 0 if cp == 0xAD else adv, len(alpha)))
            continue
        x0, y0, x1, y1 = bb
        w, h = x1 - x0, y1 - y0
        im = Image.new("L", (w, h), 0)
        ImageDraw.Draw(im).text((-x0, -y0), ch, font=f, fill=255)
        off = len(alpha)
        alpha.extend(im.tobytes())
        glyphs.append((cp, x0, y0, w, h, adv, off))
    carray(cname + "_a", alpha)
    emit("static const glyph_t %s_g[%d] = {" % (cname, len(glyphs)))
    for g in glyphs:
        emit("  {%d,%d,%d,%d,%d,%d,%d}," % g)
    emit("};")
    emit("const font_t %s = {%d,%d,%d,%s_g,%s_a};" % (cname, asc + desc, asc, len(glyphs), cname, cname))

for c in FONTS:
    gen_font(*c)

# ---------- logo: gamma glyph as alpha masks ----------
def gen_mask(cname, file, px, ch):
    f = ImageFont.truetype(fpath(file), px)
    x0, y0, x1, y1 = f.getbbox(ch)
    w, h = x1 - x0, y1 - y0
    im = Image.new("L", (w, h), 0)
    ImageDraw.Draw(im).text((-x0, -y0), ch, font=f, fill=255)
    carray(cname + "_a", list(im.tobytes()))
    emit("const mask_t %s = {%d,%d,%s_a};" % (cname, w, h, cname))

LOGO_BLUE = 0x1F4FA8
def logo_image(px):
    """The Gamma 2 mark: a slanted serif Gamma/2."""
    f = ImageFont.truetype(fpath("NotoSerif-BoldItalic.ttf"), px)
    txt = "\u0393/2"
    bb = f.getbbox(txt)
    w, h = bb[2] - bb[0], bb[3] - bb[1]
    streak = 0
    im = Image.new("L", (w + streak + 4, h + 4), 0)
    d = ImageDraw.Draw(im)
    d.text((streak - bb[0], 2 - bb[1]), txt, font=f, fill=255)
    return im

def gen_logo(cname, px):
    im = logo_image(px)
    carray(cname + "_a", list(im.tobytes()))
    emit("const mask_t %s = {%d,%d,%s_a};" % (cname, im.width, im.height, cname))

gen_logo("logo_small", 20)
gen_logo("logo_mid", 40)
gen_logo("logo_big", 96)

# ---------- large artwork (wallpaper / start-up screen), run-length coded ----------
def rle(data):
    out, i, n = [], 0, len(data)
    while i < n:
        v = data[i]
        if v in (0, 255):
            j = i
            while j < n and data[j] == v and j - i < 64: j += 1
            out.append((0x00 if v == 0 else 0x80) + (j - i - 1) if v == 255 else (j - i - 1))
            if v == 255: out[-1] = 0x80 + (j - i - 1)
            i = j
        else:
            j = i
            while j < n and data[j] not in (0, 255) and j - i < 64: j += 1
            out.append(0xC0 + (j - i - 1)); out.extend(data[i:j]); i = j
    return out

def gen_rle(cname, im):
    data = list(im.tobytes())
    carray(cname + "_rle", rle(data))
    emit("const rlemask_t %s = {%d,%d,%s_rle};" % (cname, im.width, im.height, cname))

def perspective_word(text, height):
    import numpy as np
    f = ImageFont.truetype(fpath("NotoSans-Bold.ttf"), height)
    bb = f.getbbox(text)
    w, h = bb[2] - bb[0] + 20, bb[3] - bb[1] + 20
    m = Image.new("L", (w, h), 0)
    ImageDraw.Draw(m).text((10 - bb[0], 10 - bb[1]), text, font=f, fill=255)
    ow, oh = int(w * 0.95), int(h * 1.6)
    dst = [(0, oh * 0.42), (ow, 0), (ow, oh), (ow * 0.02, oh * 0.80)]
    src = [(0, 0), (w, 0), (w, h), (0, h)]
    mat = []
    for p1, p2 in zip(dst, src):
        mat.append([p1[0], p1[1], 1, 0, 0, 0, -p2[0] * p1[0], -p2[0] * p1[1]])
        mat.append([0, 0, 0, p1[0], p1[1], 1, -p2[1] * p1[0], -p2[1] * p1[1]])
    co = list(np.linalg.solve(np.array(mat, float), np.array(src, float).reshape(8)))
    return m.transform((ow, oh), Image.PERSPECTIVE, co, Image.BICUBIC)

gen_rle("art_logo", logo_image(260))
_word = perspective_word("GAMMA", 230)
gen_rle("art_word", _word.resize((960, int(_word.height * 960 / _word.width)), Image.LANCZOS))

# ---------- icons: drawn at 4x and downsampled for smooth edges ----------
S = 128  # supersampled canvas for a 32x32 icon
K = (0, 0, 0, 255)
def rgba(h, a=255):
    return ((h >> 16) & 255, (h >> 8) & 255, h & 255, a)

def new():
    im = Image.new("RGBA", (S, S), (0, 0, 0, 0))
    return im, ImageDraw.Draw(im)

# ---------- icons: 1990s style, three-quarter view, 16-colour VGA palette, hard edges ----------
VGA = [0x000000, 0x000080, 0x008000, 0x008080, 0x800000, 0x800080, 0x808000, 0xC0C0C0,
       0x808080, 0x0000FF, 0x00FF00, 0x00FFFF, 0xFF0000, 0xFF00FF, 0xFFFF00, 0xFFFFFF]
BLACK, NAVY, GREEN, TEAL, MAROON, PURPLE, OLIVE, SILVER, GRAY, BLUE, LIME, CYAN, RED, MAGENTA, YELLOW, WHITE = VGA
L = 4  # outline width at 4x scale = one pixel at 32x32

def P(pts, fill, d, outline=True):
    d.polygon(pts, fill=rgba(fill))
    if outline:
        d.line(pts + [pts[0]], fill=K, width=L)

def box3d(d, x, y, w, h, dep, front, top, side):
    """A box seen from the front-right and a little above."""
    P([(x, y), (x + w, y), (x + w + dep, y - dep), (x + dep, y - dep)], top, d)
    P([(x + w, y), (x + w + dep, y - dep), (x + w + dep, y + h - dep), (x + w, y + h)], side, d)
    P([(x, y), (x + w, y), (x + w, y + h), (x, y + h)], front, d)

def monitor(d, x, y, w, h, screen):
    """A CRT monitor; returns the screen rectangle for the caller to draw into."""
    box3d(d, x, y, w, h, 14, SILVER, WHITE, GRAY)
    P([(x + w * 0.3, y + h), (x + w * 0.7, y + h), (x + w * 0.8, y + h + 12), (x + w * 0.2, y + h + 12)], GRAY, d)
    sx0, sy0, sx1, sy1 = x + 10, y + 10, x + w - 10, y + h - 14
    d.rectangle((sx0, sy0, sx1, sy1), fill=rgba(screen), outline=K, width=L)
    d.line([(sx0, sy1 + 1), (sx1, sy1 + 1)], fill=rgba(WHITE), width=L)
    return sx0 + 4, sy0 + 4, sx1 - 4, sy1 - 4

def folder(d, back=OLIVE, front=YELLOW):
    """An open folder, front flap tilted towards the viewer."""
    P([(14, 30), (48, 30), (56, 20), (84, 20), (92, 30), (108, 30), (108, 100), (14, 100)], back, d)
    P([(6, 52), (98, 52), (120, 112), (26, 112)], front, d)
    d.line([(12, 58), (96, 58)], fill=rgba(WHITE), width=L)

def paper(d, x0, y0, x1, y1, fill=WHITE):
    P([(x0, y0), (x1 - 18, y0), (x1, y0 + 18), (x1, y1), (x0, y1)], fill, d)
    P([(x1 - 18, y0), (x1 - 18, y0 + 18), (x1, y0 + 18)], SILVER, d)

def new4():
    im = Image.new("RGBA", (S, S), (0, 0, 0, 0))
    return im, ImageDraw.Draw(im)

def icon_browser():
    im, d = new4()
    sx0, sy0, sx1, sy1 = monitor(d, 8, 22, 96, 72, WHITE)
    d.rectangle((sx0, sy0, sx1, sy0 + 8), fill=rgba(NAVY))
    for i, yy in enumerate(range(sy0 + 16, sy1, 10)):
        d.line([(sx0 + 2, yy), (sx1 - (18 if i % 2 else 4), yy)], fill=rgba(BLUE if i == 1 else GRAY), width=L)
    return im

def icon_console():
    im, d = new4()
    sx0, sy0, sx1, sy1 = monitor(d, 8, 22, 96, 72, BLACK)
    d.line([(sx0 + 4, sy0 + 6), (sx0 + 14, sy0 + 14), (sx0 + 4, sy0 + 22)], fill=rgba(WHITE), width=L)
    d.line([(sx0 + 20, sy0 + 24), (sx0 + 34, sy0 + 24)], fill=rgba(WHITE), width=L)
    return im

def icon_files():
    im, d = new4()
    P([(14, 30), (48, 30), (56, 20), (84, 20), (92, 30), (108, 30), (108, 100), (14, 100)], OLIVE, d)
    paper(d, 30, 24, 92, 70)
    P([(6, 52), (98, 52), (120, 112), (26, 112)], YELLOW, d)
    d.line([(12, 58), (96, 58)], fill=rgba(WHITE), width=L)
    return im

def icon_system():
    im, d = new4()
    folder(d)
    box3d(d, 52, 70, 46, 34, 8, SILVER, WHITE, GRAY)
    d.rectangle((58, 75, 92, 98), fill=rgba(TEAL), outline=K, width=L)
    return im

def icon_settings():
    im, d = new4()
    folder(d)
    # slider panel emblem
    box3d(d, 50, 66, 52, 42, 8, SILVER, WHITE, GRAY)
    for i, pos in enumerate((78, 92, 72)):
        x = 60 + i * 15
        d.line([(x, 72), (x, 102)], fill=K, width=L)
        d.rectangle((x - 5, pos, x + 5, pos + 7), fill=rgba(RED if i == 1 else WHITE), outline=K, width=3)
    return im

def icon_notes():
    im, d = new4()
    P([(20, 14), (96, 6), (108, 110), (32, 120)], WHITE, d)
    for i in range(6):
        y = 34 + i * 13
        d.line([(30, y + 6 - i), (98, y - 3 - i)], fill=rgba(BLUE), width=3)
    d.line([(36, 12), (40, 118)], fill=rgba(RED), width=3)
    P([(70, 96), (116, 40), (126, 50), (80, 106)], YELLOW, d)
    P([(70, 96), (80, 106), (64, 112)], SILVER, d)
    return im

def icon_calc():
    im, d = new4()
    box3d(d, 18, 22, 76, 98, 12, SILVER, WHITE, GRAY)
    d.rectangle((26, 30, 86, 48), fill=rgba(GREEN), outline=K, width=L)
    d.line([(60, 40), (80, 40)], fill=rgba(LIME), width=L)
    for r in range(4):
        for cc in range(3):
            x, y = 28 + cc * 20, 56 + r * 15
            d.rectangle((x, y, x + 14, y + 10), fill=rgba(RED if (cc == 2 and r == 3) else WHITE), outline=K, width=3)
    return im

def icon_paint():
    im, d = new4()
    d.line([(30, 122), (50, 30)], fill=K, width=8)
    d.line([(96, 122), (76, 30)], fill=K, width=8)
    d.line([(30, 122), (50, 30)], fill=rgba(OLIVE), width=4)
    d.line([(96, 122), (76, 30)], fill=rgba(OLIVE), width=4)
    P([(14, 14), (112, 8), (112, 84), (14, 88)], WHITE, d)
    P([(24, 60), (50, 58), (50, 80), (24, 82)], RED, d)
    P([(58, 76), (76, 34), (96, 74)], BLUE, d)
    P([(28, 24), (52, 22), (52, 40), (28, 42)], YELLOW, d)
    P([(10, 90), (118, 86), (118, 96), (10, 100)], OLIVE, d)
    return im

def icon_shredder():
    im, d = new4()
    for i in range(7):
        x = 26 + i * 11
        P([(x, 86), (x + 7, 86), (x + 9, 122), (x + 2, 122)], WHITE, d)
    box3d(d, 14, 46, 92, 42, 14, SILVER, WHITE, GRAY)
    d.line([(36, 39), (96, 39)], fill=K, width=6)
    paper(d, 40, 6, 92, 38)
    return im

def icon_about():
    # the Gamma 2 mark inside a blue ring on a black disc; the black also edges the ring
    im, d = new4()
    d.ellipse((4, 4, 124, 124), fill=rgba(0x000000))
    d.ellipse((11, 11, 117, 117), outline=rgba(LOGO_BLUE), width=7)
    lg = logo_image(80)
    tw_ = 82
    lg = lg.resize((tw_, int(tw_ * lg.height / lg.width)), Image.LANCZOS)
    im.paste(Image.new("RGBA", lg.size, rgba(LOGO_BLUE)), (64 - tw_ // 2 - 2, 64 - lg.height // 2), lg)
    return im

def icon_doc():
    im, d = new4()
    paper(d, 24, 6, 104, 122)
    for y in range(36, 112, 13):
        d.line([(36, y), (90, y)], fill=rgba(GRAY), width=L)
    return im

def icon_html():
    im, d = new4()
    paper(d, 24, 6, 104, 122)
    d.rectangle((36, 34, 74, 44), fill=rgba(NAVY))
    for i, y in enumerate(range(56, 112, 13)):
        d.line([(36, y), (90, y)], fill=rgba(BLUE if i == 1 else GRAY), width=L)
    return im

def icon_image():
    im, d = new4()
    paper(d, 24, 6, 104, 122)
    d.rectangle((34, 36, 94, 104), fill=rgba(CYAN), outline=K, width=L)
    P([(36, 102), (56, 66), (72, 88), (82, 74), (92, 102)], GREEN, d, outline=False)
    d.rectangle((74, 44, 86, 56), fill=rgba(YELLOW))
    return im

def code_lines(d, x0, y0, x1, y1):
    """Indented, colored lines like a program in an editor."""
    rows = [(0, 0.55, BLUE), (1, 0.75, BLACK), (1, 0.5, RED), (2, 0.7, GREEN), (1, 0.4, BLACK), (0, 0.3, BLUE)]
    for i, (ind, ln, col) in enumerate(rows):
        y = y0 + i * 13
        if y > y1: break
        xs = x0 + ind * 10
        d.line([(xs, y), (xs + (x1 - x0) * ln, y)], fill=rgba(col), width=L)

def plus_badge(d, x, y, sz):
    d.rectangle((x, y, x + sz, y + sz), fill=rgba(NAVY), outline=K, width=L)
    t = sz // 5
    c = sz // 2
    d.rectangle((x + 6, y + c - t // 2 - 1, x + sz - 6, y + c + t // 2 + 1), fill=rgba(WHITE))
    d.rectangle((x + c - t // 2 - 1, y + 6, x + c + t // 2 + 1, y + sz - 6), fill=rgba(WHITE))

def icon_gplus():
    im, d = new4()
    paper(d, 12, 6, 96, 116)
    code_lines(d, 24, 34, 84, 104)
    plus_badge(d, 70, 70, 52)
    return im

def icon_gpfolder():
    im, d = new4()
    folder(d)
    plus_badge(d, 58, 66, 42)
    return im

def icon_gpfile():
    im, d = new4()
    paper(d, 24, 6, 104, 122)
    code_lines(d, 36, 36, 92, 112)
    return im

def icon_apps():
    im, d = new4()
    d.rectangle((12, 12, 116, 116), fill=rgba(WHITE), outline=K, width=L)
    tiles = ((200, 60, 50), (70, 110, 190), (230, 180, 50), (90, 160, 80))
    for i, tile in enumerate(tiles):
        x, y = 24 + i % 2 * 44, 24 + i // 2 * 44
        if i % 2 == i // 2:
            d.ellipse((x, y, x + 36, y + 36), fill=tile + (255,), outline=K, width=L)
        else:
            d.rectangle((x, y, x + 36, y + 36), fill=tile + (255,), outline=K, width=L)
    return im

ICONS = [("browser", icon_browser), ("notes", icon_notes), ("files", icon_files),
         ("console", icon_console), ("calc", icon_calc), ("paint", icon_paint),
         ("settings", icon_settings), ("about", icon_about), ("doc", icon_doc),
         ("html", icon_html), ("image", icon_image), ("system", icon_system), ("shredder", icon_shredder),
         ("gplus", icon_gplus), ("gpfolder", icon_gpfolder), ("gpfile", icon_gpfile), ("apps", icon_apps)]
KEEP_COLOURS = {"about"}  # the logo keeps its exact blue

def nearest(r, g, b):
    best, bd = 0, 1 << 30
    for v in VGA:
        dr, dg, db = r - (v >> 16 & 255), g - (v >> 8 & 255), b - (v & 255)
        dd = dr * dr * 3 + dg * dg * 4 + db * db * 2
        if dd < bd:
            best, bd = v, dd
    return best

def final_icon(name, size):
    fn = dict(ICONS)[name]
    im = fn().resize((size, size), Image.LANCZOS if name in KEEP_COLOURS else Image.BOX)
    if name in KEEP_COLOURS:
        return im
    px = im.load()
    for y in range(size):
        for x in range(size):
            r, g, b, a = px[x, y]
            if a < 110:
                px[x, y] = (0, 0, 0, 0)
            else:
                v = nearest(r * 255 // max(a, 1), g * 255 // max(a, 1), b * 255 // max(a, 1))
                px[x, y] = (v >> 16 & 255, v >> 8 & 255, v & 255, 255)
    return im

os.makedirs(os.path.join(ROOT, "build"), exist_ok=True)
preview = Image.new("RGBA", (len(ICONS) * 40, 60), (0x6B, 0x74, 0x6E, 255))
for i, (name, fn) in enumerate(ICONS):
    for size in (32, 16):
        small = final_icon(name, size)
        px = [(a << 24) | (r << 16) | (g << 8) | b for (r, g, b, a) in small.get_flattened_data()]
        emit("static const u32 ic_%s_%d_px[%d] = {%s};" % (name, size, len(px), ",".join("0x%08X" % p for p in px)))
        emit("const icon_t ic_%s_%d = {%d,%d,ic_%s_%d_px};" % (name, size, size, size, name, size))
        preview.alpha_composite(small, (i * 40 + 4, 4) if size == 32 else (i * 40 + 12, 40))
preview.save(os.path.join(ROOT, "build", "icons_preview.png"))

os.makedirs(os.path.join(ROOT, "build"), exist_ok=True)
with open(os.path.join(ROOT, "kernel", "assets.c"), "w") as fo:
    fo.write("/* Generated by tools/mkassets.py. Fonts: Noto Sans/Serif (SIL OFL 1.1), DejaVu Sans Mono (Bitstream Vera license). */\n")
    fo.write('#include "gamma.h"\n')
    fo.write("\n".join(out) + "\n")
print("assets.c written:", sum(len(x) for x in out) // 1024, "KB of source")
