# Renders a picture of the planned Gamma desktop (same fonts, icons, colors as the OS).
import os, sys, io, contextlib
sys.path.insert(0, os.path.dirname(__file__))
with contextlib.redirect_stdout(io.StringIO()):
    import mkassets as A
from PIL import Image, ImageDraw, ImageFont

W, H = 1024, 768
INK, PAPER, FACE, LIGHT, SHADOW, DARK = 0x000000, 0xFFFFFF, 0xCCCCCC, 0xFFFFFF, 0x808080, 0x404040
SEL, TITLE, TITLE_IN, GOLD, DESK, CREAM = 0x505050, 0x505050, 0xA8A8A8, 0x1F4FA8, 0x6B746E, 0xFFFFFF
LINK = 0x1F4FA0

def c(h, a=255): return ((h >> 16) & 255, (h >> 8) & 255, h & 255, a)
def F(name, px): return ImageFont.truetype(A.fpath(name), px)
ui, bold, mono = F("NotoSans-Regular.ttf", 13), F("NotoSans-Bold.ttf", 13), F("DejaVuSansMono.ttf", 13)
body, bodyb = F("NotoSans-Regular.ttf", 15), F("NotoSans-Bold.ttf", 15)
h1, h2 = F("NotoSans-Bold.ttf", 28), F("NotoSans-Bold.ttf", 21)

import wallpaper
img = wallpaper.make_wallpaper(W, H).convert("RGBA")
d = ImageDraw.Draw(img)
def logo(px, x, y):
    m = A.logo_image(px)
    img.paste(Image.new("RGBA", m.size, c(A.LOGO_BLUE)), (x, y), m)
    return m.width
def icon(name, x, y, s=32):
    img.alpha_composite(A.final_icon(name, s), (x, y))

def text(x, y, s, f=ui, col=INK): d.text((x, y), s, font=f, fill=c(col)); return x + int(f.getlength(s))
def tw(s, f=ui): return int(f.getlength(s))
def rect(x, y, w, h, col): d.rectangle((x, y, x + w - 1, y + h - 1), outline=c(col))
def fill(x, y, w, h, col, a=255):
    if a == 255: d.rectangle((x, y, x + w - 1, y + h - 1), fill=c(col))
    else:
        ov = Image.new("RGBA", (w, h), c(col, a)); img.alpha_composite(ov, (x, y))

def raised(x, y, w, h, bg=FACE):
    fill(x, y, w, h, bg)
    d.line((x, y, x + w - 1, y), fill=c(0xFFFFFF)); d.line((x, y, x, y + h - 1), fill=c(0xFFFFFF))
    d.line((x, y + h - 1, x + w - 1, y + h - 1), fill=c(0x404040)); d.line((x + w - 1, y, x + w - 1, y + h - 1), fill=c(0x404040))
    d.line((x + 1, y + h - 2, x + w - 2, y + h - 2), fill=c(0x808080)); d.line((x + w - 2, y + 1, x + w - 2, y + h - 2), fill=c(0x808080))

def field(x, y, w, h):
    fill(x, y, w, h, 0xFFFFFF)
    d.line((x, y, x + w - 1, y), fill=c(0x808080)); d.line((x, y, x, y + h - 1), fill=c(0x808080))
    d.line((x + 1, y + 1, x + w - 2, y + 1), fill=c(0x404040)); d.line((x + 1, y + 1, x + 1, y + h - 2), fill=c(0x404040))
    d.line((x, y + h - 1, x + w - 1, y + h - 1), fill=c(0xFFFFFF)); d.line((x + w - 1, y, x + w - 1, y + h - 1), fill=c(0xFFFFFF))

def button(x, y, w, h, label, f=ui):
    raised(x, y, w, h); text(x + (w - tw(label, f)) // 2, y + (h - 18) // 2, label, f)

def window(x, y, w, h, title, ic, active=True):
    raised(x, y, w, h)
    d.rectangle((x + 3, y + 3, x + w - 4, y + h - 4), outline=c(0x808080))
    tb = TITLE if active else TITLE_IN
    fill(x + 4, y + 4, w - 8, 20, tb)
    raised(x + 4, y + 4, 20, 20); icon(ic, x + 6, y + 6, 16)          # system menu
    tc = 0xFFFFFF if active else 0x303030
    text(x + (w - tw(title, bold)) // 2, y + 6, title, bold, tc)
    bx = x + w - 4 - 3 * 20
    for g in ("hide", "max", "close"):
        raised(bx, y + 4, 20, 20)
        cx, cy = bx + 9, y + 13
        if g == "hide": fill(cx - 1, cy + 1, 4, 4, 0x000000)
        if g == "max": rect(cx - 5, cy - 5, 12, 11, 0x000000); d.line((cx - 5, cy - 4, cx + 6, cy - 4), fill=c(0))
        if g == "close": d.line((cx - 3, cy - 3, cx + 4, cy + 4), fill=c(0), width=2); d.line((cx - 3, cy + 4, cx + 4, cy - 3), fill=c(0), width=2)
        bx += 20
    fill(x + 4, y + 24, w - 8, h - 28, PAPER)
    return (x + 4, y + 24, w - 8, h - 28)

# desktop objects
objs = [("browser", "Browser"), ("files", "Documents"), ("system", "System"), ("notes", "Notes"),
        ("console", "Console"), ("calc", "Calculator"), ("paint", "Paint"), ("settings", "Settings"), ("about", "Guide"), ("shredder", "Shredder")]
y = 46
for i, (ic, label) in enumerate(objs):
    x = 18
    icon(ic, x + 18, y)
    lw = tw(label)
    if label == "Notes":
        fill(x + 34 - lw // 2 - 3, y + 36, lw + 6, 17, 0x505050)
    if label != "Notes": text(x + 35 - lw // 2, y + 38, label, ui, 0x000030)
    text(x + 34 - lw // 2, y + 37, label, ui, 0xFFFFFF)
    y += 66

# ---- top bar (WarpCenter-style) ----
BH = 30
raised(0, 0, W, BH)
def tri(x, y): d.polygon([(x, y), (x + 7, y), (x + 3.5, y + 4)], fill=c(0))
def groove(x): d.line((x, 4, x, BH - 5), fill=c(0x808080)); d.line((x + 1, 4, x + 1, BH - 5), fill=c(0xFFFFFF))
def sunken(x, y, w, h):
    fill(x, y, w, h, FACE)
    d.line((x, y, x + w - 1, y), fill=c(0x808080)); d.line((x, y, x, y + h - 1), fill=c(0x808080))
    d.line((x, y + h - 1, x + w - 1, y + h - 1), fill=c(0xFFFFFF)); d.line((x + w - 1, y, x + w - 1, y + h - 1), fill=c(0xFFFFFF))
gf = F("NotoSerif-Bold.ttf", 19)
raised(3, 3, 52, 24); logo(15, 6, 7); tri(42, 13)          # desktop menu
raised(57, 3, 44, 24)                                                                       # window list
for k in range(3):
    xx, yy = 63 + k * 4, 7 + k * 3
    fill(xx, yy, 14, 11, 0xFFFFFF); rect(xx, yy, 14, 11, 0); fill(xx + 1, yy + 1, 12, 3, TITLE)
tri(87, 13)
groove(106)
tx = 112
for ic in ("browser", "files", "notes", "console", "calc"):
    raised(tx, 3, 26, 24); icon(ic, tx + 5, 7, 16); tx += 27
raised(tx, 3, 30, 24); text(tx + 6, 7, "1", bold); tri(tx + 18, 13)                         # tray switch
# right side
rx = W - 3
raised(rx - 26, 3, 26, 24)                                                                 # shut down
pcx, pcy = rx - 13, 15
d.arc((pcx - 6, pcy - 6, pcx + 6, pcy + 6), 300, 240, fill=c(0x202020), width=2); d.line((pcx, pcy - 8, pcx, pcy - 1), fill=c(0x202020), width=2)
rx -= 30
clock = "Mon 14 Dec   2:05 PM"
cw_ = tw(clock) + 16; sunken(rx - cw_, 4, cw_, 22); text(rx - cw_ + 8, 7, clock); rx -= cw_ + 6
sunken(rx - 46, 4, 46, 22)                                                                 # CPU meter
for k, hgt in enumerate([4, 6, 3, 9, 5, 12, 7, 4, 3, 6, 14, 8, 5, 4, 3, 2, 5, 7, 4, 3]):
    fill(rx - 44 + k * 2, 24 - hgt, 2, hgt, 0x1E9A3A)
text(rx - 82, 7, "CPU", ui, DARK)
groove(rx - 90)


img.convert("RGB").save(os.path.join(A.ROOT, "build", "desktop.png"))

# Documents folder (inactive, behind)
cx, cy, cw, ch = window(470, 60, 430, 250, "Documents", "files", active=False)

cy -= 0
for i, (ic, label) in enumerate([("doc", "readme.txt"), ("html", "home.html"), ("doc", "letter.txt"), ("image", "sketch.gpi")]):
    x, y2 = cx + 20 + i * 96, cy + 40
    icon(ic, x + 16, y2); text(x + 32 - tw(label) // 2, y2 + 38, label)

# Browser (active, front)
cx, cy, cw, ch = window(150, 130, 640, 470, "Browser — Welcome to Gamma 2", "browser", active=True)
fill(cx, cy, cw, 32, FACE)
bx = cx + 6
for lbl in ("Back", "Forward", "Reload", "Home"):
    w = tw(lbl) + 18; button(bx, cy + 5, w, 22, lbl); bx += w + 4
field(bx + 4, cy + 5, cx + cw - bx - 52, 22); text(bx + 10, cy + 8, "gamma:home")
button(cx + cw - 44, cy + 5, 38, 22, "Go")
d.line((cx, cy + 32, cx + cw, cy + 32), fill=c(SHADOW))
py = cy + 33; ph = ch - 33 - 20
fill(cx, py, cw - 16, ph, 0xFFFFFF)
# scrollbar
fill(cx + cw - 16, py, 16, ph, 0xE9E4D8); d.line((cx + cw - 16, py, cx + cw - 16, py + ph), fill=c(SHADOW))
raised(cx + cw - 15, py, 15, 15); raised(cx + cw - 15, py + ph - 15, 15, 15); raised(cx + cw - 15, py + 16, 15, 120)
# page
x0, y = cx + 22, py + 16
lw0 = logo(46, x0 - 4, y - 2)
text(x0 + lw0 + 6, y + 2, "Welcome to Gamma 2", h1, INK)
text(x0 + lw0 + 8, y + 40, "Version 1.0 \u2014 32-bit edition", body, DARK)
y += 80
d.line((x0, y, cx + cw - 40, y), fill=c(0xCFC8B6)); y += 14
text(x0, y, "Getting started", h2); y += 34
for line in ["Everything on the desktop is an object. Double-click to open it,",
             "right-click it for a menu. Press Ctrl+Esc for the Window List."]:
    text(x0, y, line, body); y += 22
y += 8
for parts in [[("Read the ", body, INK), ("Gamma Guide", body, LINK)],
              [("See ", body, INK), ("what this computer has", body, LINK)],
              [("Write a page in Notes, save it as ", body, INK), (".html", bodyb, INK), (", open it here", body, INK)]]:
    d.ellipse((x0 + 6, y + 8, x0 + 11, y + 13), fill=c(INK)); x = x0 + 22
    for s, f, col in parts:
        nx = text(x, y, s, f, col)
        if col == LINK: d.line((x, y + 18, nx, y + 18), fill=c(LINK))
        x = nx
    y += 24
# status bar
fill(cx, cy + ch - 20, cw, 20, FACE)
text(cx + 8, cy + ch - 18, "gamma:guide", ui, DARK)
# hand cursor over link
hx, hy = x0 + 92, py + 16 + 80 + 14 + 34 + 52 + 6

# context menu on the Notes object
mx, my = 96, 300
items = [("Open", None), ("Open in Console", None), (None, None), ("Copy", None), ("Properties", None)]
mw = 170; mh = sum(8 if t is None else 22 for t, _ in items) + 6
raised(mx, my, mw, mh)
y = my + 3
for i, (t, _) in enumerate(items):
    if t is None: d.line((mx + 6, y + 3, mx + mw - 7, y + 3), fill=c(SHADOW)); y += 8; continue
    if i == 0: fill(mx + 3, y, mw - 6, 22, SEL)
    text(mx + 14, y + 3, t, bold if i == 0 else ui, 0xFFFFFF if i == 0 else INK); y += 22

# window list (Ctrl+Esc) in the corner as a second example
lx, ly = 760, 470
cx2, cy2, cw2, ch2 = window(lx, ly, 240, 150, "Window List", "about", active=False)
for i, (ic, t) in enumerate([("browser", "Browser — Welcome to Gamma 2"), ("files", "Documents"), ("console", "Console")]):
    yy = cy2 + 6 + i * 24
    if i == 0: fill(cx2 + 4, yy, cw2 - 8, 22, SEL)
    icon(ic, cx2 + 10, yy + 3, 16); text(cx2 + 32, yy + 3, t, ui, 0xFFFFFF if i == 0 else INK)



# mouse pointer
arrow = ["X", "XX", "X.X", "X..X", "X...X", "X....X", "X.....X", "X......X", "X.......X", "X........X",
         "X.....XXXXX", "X..X..X", "X.X X..X", "XX  X..X", "X    X..X", "     X..X", "      X..X", "      X..X", "       XX"]
px0, py0 = 172, 312
for j, row in enumerate(arrow):
    for i, ch in enumerate(row):
        if ch in "X.": img.putpixel((px0 + i, py0 + j), c(INK if ch == "X" else 0xFFFFFF))

out = os.path.join(A.ROOT, "build", "mockup.png")
img.convert("RGB").save(out)
print(out)
