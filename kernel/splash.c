#include "gamma.h"

static u8 *logo_a, *word_a;
static u32 rng = 0x2545F491;
static u32 rnd(void) { rng ^= rng << 13; rng ^= rng >> 17; rng ^= rng << 5; return rng; }

static void load_art(void) {
    if (!logo_a) logo_a = rle_decode(&art_logo);
    if (!word_a) word_a = rle_decode(&art_word);
}

static rect_t text_area;
static int splash_lines;

void splash_show(void) {
    load_art();
    gfx_set_clip(R(0, 0, scr_w, scr_h));
    gfx_fill(0, 0, scr_w, scr_h, 0x000000);
    int s256 = scr_h * 256 / 768;
    int bw = 600 * s256 / 256, bh = 520 * s256 / 256;
    int bx = (scr_w - bw) / 2, by = 40 * s256 / 256;
    static const struct { int x, y, r; u32 c; } rings[] = {
        {200, 85, 120, 0xC01818}, {592, 152, 120, 0x4A6FE0}, {59, 232, 107, 0xF0E040},
        {205, 419, 107, 0xB4B4B4}, {406, 325, 120, 0x20B428}};
    gfx_set_clip(R(bx, by, bw, bh));
    for (int i = 0; i < 5; i++) {
        int cx = bx + rings[i].x * s256 / 256, cy = by + rings[i].y * s256 / 256;
        int r = rings[i].r * s256 / 256, t = MAX(3, 5 * s256 / 256);
        gfx_disc_aa(cx, cy, r + t, 0x000000);
        gfx_ring(cx, cy, r, t, rings[i].c);
        int lw = r * 145 / 100, lh = lw * art_logo.h / art_logo.w;
        gfx_mask_scaled(logo_a, art_logo.w, art_logo.h, cx - lw / 2 - 4, cy - lh / 2, lw, lh, rings[i].c, 255);
    }
    gfx_set_clip(R(0, 0, scr_w, scr_h));
    gfx_rect(bx - 1, by - 1, bw + 2, bh + 2, 0xAAAAAA);
    char line[96];
    snprintf(line, sizeof line, "%s Version %s  (%d-bit edition)", GAMMA_NAME, GAMMA_VERSION, GAMMA_BITS);
    int ty = by + bh + 22;
    gfx_text_center(&font_mono, 0, ty, scr_w, line, 0xC8C8C8);
    gfx_text_center(&font_mono, 0, ty + 20, scr_w, "A small operating system for PC compatibles.", 0xC8C8C8);
    text_area = R(0, ty + 52, scr_w, 22);
    gfx_set_cursor(-100, -100, CUR_NONE);
    gfx_present(R(0, 0, scr_w, scr_h));
}

void splash_step(const char *msg) {
    char line[96];
    snprintf(line, sizeof line, "Starting%s %s", (splash_lines++ % 2) ? "..." : "..", msg);
    gfx_set_clip(R(0, 0, scr_w, scr_h));
    gfx_fill(text_area.x, text_area.y, text_area.w, text_area.h, 0x000000);
    gfx_text_center(&font_mono, 0, text_area.y, scr_w, line, 0xC8C8C8);
    gfx_present(text_area);
}

static u32 isqrt32(u32 n) {
    u32 r = 0, b = 1u << 30;
    while (b > n) b >>= 2;
    while (b) { if (n >= r + b) { n -= r + b; r = (r >> 1) + b; } else r >>= 1; b >>= 2; }
    return r;
}

#define SHREDDER_ROOM 104

void wallpaper_brand(u32 ink, u32 shade) {
    load_art();
    int lw = scr_w * 7 / 100, lh = lw * art_logo.h / art_logo.w, ww = scr_w * 11 / 100, wh = ww * art_word.h / art_word.w;
    int x = scr_w - SHREDDER_ROOM - lw - ww, y = scr_h - lh - 24, so = MAX(1, scr_w / 800);
    int wy = y + lh - wh;
    gfx_mask_scaled(logo_a, art_logo.w, art_logo.h, x + so, y + so, lw, lh, shade, 150);
    gfx_mask_scaled(word_a, art_word.w, art_word.h, x + lw + so, wy + so, ww, wh, shade, 150);
    gfx_mask_scaled(logo_a, art_logo.w, art_logo.h, x, y, lw, lh, ink, 255);
    gfx_mask_scaled(word_a, art_word.w, art_word.h, x + lw, wy, ww, wh, ink, 255);
}

void wallpaper_gamma(void) {
    load_art();
    gfx_set_clip(R(0, 0, scr_w, scr_h));
    int cx = scr_w * 35 / 100, cy = scr_h * 35 / 100;
    u32 maxd = isqrt32((u32)(scr_w * scr_w + scr_h * scr_h));
    for (int y = 0; y < scr_h; y++) {
        u32 *row = bb + (usize)y * scr_w;
        int dy = y - cy;
        for (int x = 0; x < scr_w; x++) {
            int dx = x - cx;
            int t = isqrt32((u32)(dx * dx + dy * dy)) * 256 / maxd;
            int n = (int)(rnd() % 29) - 14;
            int r = 22 - 14 * t / 256 + n * 2 / 5;
            int g = 34 - 26 * t / 256 + n / 2;
            int b = 214 - 120 * t / 256 + n;
            r = CLAMP(r, 0, 255); g = CLAMP(g, 0, 255); b = CLAMP(b, 0, 255);
            row[x] = (r << 16) | (g << 8) | b;
        }
    }
    int ww = scr_w / 2, wh = ww * art_word.h / art_word.w;
    int wx = scr_w * 43 / 100, wy = scr_h * 36 / 100;
    int so = MAX(4, scr_w / 120);
    gfx_mask_scaled(word_a, art_word.w, art_word.h, wx + so, wy + so + 2, ww, wh, 0x04063C, 170);
    static const u32 speck[5] = {0x6E86A8, 0x8AA2C0, 0x52688C, 0xB4C4D8, 0x3C5078};
    for (int j = 0; j < wh && wy + j < scr_h; j++) {
        int sy = j * art_word.h / wh;
        u32 *row = bb + (usize)(wy + j) * scr_w;
        for (int i = 0; i < ww && wx + i < scr_w; i++) {
            u32 a = word_a[sy * art_word.w + i * art_word.w / ww];
            if (!a) continue;
            u32 c = speck[rnd() % 5], d = row[wx + i];
            u32 rb = ((c & 0xFF00FF) * a + (d & 0xFF00FF) * (255 - a)) >> 8;
            u32 g = ((c & 0xFF00) * a + (d & 0xFF00) * (255 - a)) >> 8;
            row[wx + i] = (rb & 0xFF00FF) | (g & 0xFF00);
        }
    }
    int lw = scr_w * 30 / 100, lh = lw * art_logo.h / art_logo.w;
    int lx = scr_w * 15 / 100, ly = scr_h * 40 / 100;
    gfx_mask_scaled(logo_a, art_logo.w, art_logo.h, lx + so, ly + so + 1, lw, lh, 0x0A0A46, 190);
    gfx_mask_scaled(logo_a, art_logo.w, art_logo.h, lx, ly, lw, lh, 0xFFFFFF, 255);
}
