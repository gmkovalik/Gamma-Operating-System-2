# Renders the Gamma 2 start-up screen: framed, overlapping ringed logos on black.
import os, sys, io, contextlib
sys.path.insert(0, os.path.dirname(__file__))
with contextlib.redirect_stdout(io.StringIO()):
    import mkassets as A
from PIL import Image, ImageDraw, ImageFont

SS = 3                       # supersampling for smooth rings
BOX = (600, 520)             # frame size on a 1024x768 screen
RINGS = [  # center x, center y (inside the frame), radius, color   (drawn in this order)
    (200, 85, 120, 0xC01818),
    (592, 152, 120, 0x4A6FE0),
    (59, 232, 107, 0xF0E040),
    (205, 419, 107, 0xB4B4B4),
    (406, 325, 120, 0x20B428),
]

def rgb(h): return ((h >> 16) & 255, (h >> 8) & 255, h & 255)

def render_box():
    W, H = BOX[0] * SS, BOX[1] * SS
    im = Image.new("RGB", (W, H), (0, 0, 0))
    d = ImageDraw.Draw(im)
    for cx, cy, r, col in RINGS:
        cx, cy, r = cx * SS, cy * SS, r * SS
        edge, ring = 5 * SS, 5 * SS
        d.ellipse((cx - r - edge, cy - r - edge, cx + r + edge, cy + r + edge), fill=(0, 0, 0))   # black disc + black edge
        d.ellipse((cx - r, cy - r, cx + r, cy + r), outline=rgb(col), width=ring)
        lg = A.logo_image(200)
        tw = int(r * 1.45)
        lg = lg.resize((tw, int(tw * lg.height / lg.width)), Image.LANCZOS)
        im.paste(Image.new("RGB", lg.size, rgb(col)), (cx - tw // 2 - 4 * SS, cy - lg.height // 2), lg)
    return im.resize(BOX, Image.LANCZOS)

def render(bits=32, w=1024, h=768):
    scr = Image.new("RGB", (w, h), (0, 0, 0))
    bx, by = (w - BOX[0]) // 2, 40
    scr.paste(render_box(), (bx, by))
    d = ImageDraw.Draw(scr)
    d.rectangle((bx - 1, by - 1, bx + BOX[0], by + BOX[1]), outline=(170, 170, 170))
    mono = ImageFont.truetype(A.fpath("DejaVuSansMono.ttf"), 15)
    lines = ["Gamma 2 Version 1.0  (%d-bit edition)" % bits,
             "A small operating system for PC compatibles.",
             "",
             "Starting..."]
    y = by + BOX[1] + 22
    for ln in lines:
        tw = mono.getlength(ln)
        d.text(((w - tw) // 2, y), ln, font=mono, fill=(200, 200, 200))
        y += 20
    return scr

if __name__ == "__main__":
    out = os.path.join(A.ROOT, "build", "bootscreen.png")
    render().save(out)
    print(out)
