#include "web.h"

#define KEY "wallpaper"
#define PICTURE_LIMIT (16u << 20)
#define ONE 256

u32 desktop_color;
static u32 *wp;
static u32 seed;
static char chosen[64] = "Gamma 2";

static u32 rnd(void) { seed ^= seed << 13; seed ^= seed >> 17; seed ^= seed << 5; return seed; }

static u32 blend(u32 a, u32 b, int t) {
    t = CLAMP(t, 0, ONE);
    u32 rb = ((a & 0xFF00FF) * (ONE - t) + (b & 0xFF00FF) * t) >> 8, g = ((a & 0xFF00) * (ONE - t) + (b & 0xFF00) * t) >> 8;
    return (rb & 0xFF00FF) | (g & 0xFF00);
}

static u32 lighten(u32 c, int by) {
    int r = (c >> 16 & 255) + by, g = (c >> 8 & 255) + by, b = (c & 255) + by;
    return (u32)CLAMP(r, 0, 255) << 16 | (u32)CLAMP(g, 0, 255) << 8 | (u32)CLAMP(b, 0, 255);
}

static int lattice(int x, int y, u32 salt) {
    u32 h = (u32)x * 374761393u + (u32)y * 668265263u + salt * 2246822519u;
    h = (h ^ h >> 13) * 1274126177u;
    return (h ^ h >> 16) & 255;
}

static int ease(int t) { return t * t * (3 * ONE - 2 * t) / (ONE * ONE); }

static int noise(int x, int y, int cell, u32 salt) {
    int cx = x / cell, cy = y / cell, tx = ease((x % cell) * ONE / cell), ty = ease((y % cell) * ONE / cell);
    int top = lattice(cx, cy, salt) * (ONE - tx) + lattice(cx + 1, cy, salt) * tx;
    int low = lattice(cx, cy + 1, salt) * (ONE - tx) + lattice(cx + 1, cy + 1, salt) * tx;
    return (top / ONE * (ONE - ty) + low / ONE * ty) / ONE;
}

static int clouds(int x, int y, int cell, u32 salt) {
    int sum = 0, weight = 128;
    for (int k = 0; k < 5; k++) {
        sum += noise(x, y, MAX(cell >> k, 1), salt + k) * weight / ONE;
        weight /= 2;
    }
    return sum;
}

static void sky(u32 top, u32 middle, u32 bottom, int horizon) {
    for (int y = 0; y < scr_h; y++) {
        int t = MIN(y * 2 * ONE / horizon, 2 * ONE);
        u32 c = t < ONE ? blend(top, middle, t) : blend(middle, bottom, t - ONE);
        for (int x = 0; x < scr_w; x++) bb[(usize)y * scr_w + x] = lighten(c, (int)(rnd() % 3) - 1);
    }
}

static void ridge(int base, int height, int cell, u32 salt, u32 top, u32 bottom) {
    for (int x = 0; x < scr_w; x++) {
        int from = scr_h * base / 100 - clouds(x, 0, scr_w * cell / 100, salt) * (scr_h * height / 100) / 255;
        for (int y = MAX(from, 0); y < scr_h; y++)
            bb[(usize)y * scr_w + x] = lighten(blend(top, bottom, (y - from) * ONE / MAX(scr_h * 30 / 100, 1)), (int)(rnd() % 5) - 2);
    }
}

static void glow(int cx, int cy, int radius, u32 c, int strength) {
    i64 whole = (i64)radius * radius;
    for (int y = MAX(cy - radius, 0); y < MIN(cy + radius, scr_h); y++)
        for (int x = MAX(cx - radius, 0); x < MIN(cx + radius, scr_w); x++) {
            i64 d = (i64)(x - cx) * (x - cx) + (i64)(y - cy) * (y - cy);
            if (d >= whole) continue;
            int t = (int)((whole - d) * ONE / whole);
            u32 *p = &bb[(usize)y * scr_w + x];
            *p = blend(*p, c, t * t / ONE * strength / ONE);
        }
}

static void night(void) {
    sky(0x03040F, 0x0A1433, 0x24345E, scr_h);
    for (int i = 0; i < scr_w * scr_h / 1400; i++) {
        int x = rnd() % scr_w, y = rnd() % (scr_h * 85 / 100), light = 70 + rnd() % 186;
        u32 *p = &bb[(usize)y * scr_w + x];
        *p = blend(*p, rnd() % 4 ? 0xFFFFFF : 0xFFE2B0, light);
        if (light > 235 && x + 1 < scr_w) p[1] = blend(p[1], 0xFFFFFF, light / 2);
    }
    int cx = scr_w * 76 / 100, cy = scr_h * 24 / 100, r = scr_h * 7 / 100;
    glow(cx, cy, r * 4, 0x8FA6D8, 110);
    gfx_disc_aa(cx, cy, r, 0xEDEAD8);
    static const struct { int x, y, r; } craters[] = {{-35, -20, 22}, {25, 30, 28}, {35, -35, 14}, {-15, 45, 12}, {5, -5, 10}};
    for (int i = 0; i < ARRAY_LEN(craters); i++) gfx_disc_aa(cx + craters[i].x * r / 100, cy + craters[i].y * r / 100, craters[i].r * r / 100, 0xD3CFBA);
    ridge(99, 22, 30, 7, 0x0B1020, 0x05070F);
}

static void sunrise(void) {
    int horizon = scr_h * 64 / 100, sun = scr_w * 30 / 100;
    sky(0x7FA6C6, 0xC9D8DC, 0xF8E3C0, horizon);
    for (int y = scr_h * 12 / 100; y < horizon; y++)
        for (int x = 0; x < scr_w; x++) {
            int t = clouds(x / 3, y * 2, scr_w / 12, 24) - 140;
            if (t > 0) { u32 *p = &bb[(usize)y * scr_w + x]; *p = blend(*p, 0xFFF1DC, t * 2); }
        }
    glow(sun, horizon - scr_h * 6 / 100, scr_h * 50 / 100, 0xFFF3D2, 190);
    gfx_disc_aa(sun, horizon - scr_h * 7 / 100, scr_h * 3 / 100, 0xFFFDF2);
    ridge(72, 13, 40, 21, 0xB9C4BD, 0xE4DFCC);
    ridge(80, 15, 30, 25, 0x8FA396, 0xC6CCB8);
    ridge(90, 17, 24, 22, 0x5F7C68, 0x93A58C);
    ridge(103, 20, 18, 23, 0x2F4B3A, 0x1D3327);
}

static void mountains(void) {
    sky(0x5B8FC7, 0xA9CBE6, 0xE8F1F5, scr_h * 70 / 100);
    ridge(66, 46, 30, 31, 0xA7BFD3, 0xC6D6E2);
    ridge(78, 44, 24, 32, 0x7398B4, 0x93B1C6);
    ridge(90, 38, 20, 33, 0x44708C, 0x5B869F);
    ridge(104, 34, 14, 34, 0x1F4456, 0x12303F);
}

static void meadow(void) {
    int horizon = scr_h * 62 / 100;
    sky(0x2E7FD0, 0x78B7EC, 0xD6ECFA, horizon);
    for (int y = 0; y < horizon; y++)
        for (int x = 0; x < scr_w; x++) {
            int t = clouds(x, y * 2, scr_w / 4, 41) - 128;
            if (t > 0) { u32 *p = &bb[(usize)y * scr_w + x]; *p = blend(*p, 0xFFFFFF, t * 5); }
        }
    ridge(72, 16, 60, 42, 0x7DB84A, 0x5C9A36);
    ridge(86, 22, 70, 43, 0x5FA336, 0x3F7F25);
    ridge(104, 24, 55, 44, 0x469028, 0x24601A);
}

static void sea(void) {
    sky(0x0A3C66, 0x1C6A94, 0x0B4266, scr_h);
    for (int y = 0; y < scr_h; y++) {
        int cell = 24 + y * 120 / scr_h;
        for (int x = 0; x < scr_w; x++) {
            int bend = noise(x, y, scr_w / 5, 51) / 3, t = noise(x + bend, (y + bend / 2) * 4, cell, 52) - noise(x, y * 5 + bend, cell, 53);
            int edge = 30 - (t < 0 ? -t : t);
            u32 *p = &bb[(usize)y * scr_w + x];
            *p = lighten(blend(*p, 0xCDF2F6, MAX(edge, 0) * 4), t / 8);
        }
    }
}

static void marble(void) {
    for (int y = 0; y < scr_h; y++)
        for (int x = 0; x < scr_w; x++) {
            int bend = clouds(x, y, scr_w / 4, 61), v = clouds(x + bend * 2, y + bend, scr_w / 3, 62) - 124;
            int vein = MAX(40 - (v < 0 ? -v : v) * 5, 0);
            bb[(usize)y * scr_w + x] = lighten(blend(0x8D9299, 0xC9CBCE, bend), -vein * 2 + (int)(rnd() % 5) - 2);
        }
}

static void granite(void) {
    static const u32 grain[6] = {0x3A4048, 0x535B66, 0x6B7480, 0x2A2F36, 0x7F8894, 0x48505A};
    for (int y = 0; y < scr_h; y++)
        for (int x = 0; x < scr_w; x++)
            bb[(usize)y * scr_w + x] = blend(grain[lattice(x / 2, y / 2, 71) % 6], 0x4B535E, 110 + noise(x, y, 9, 72) / 3);
}

static void blueprint(void) {
    gfx_fill(0, 0, scr_w, scr_h, 0x17447A);
    for (int x = 0; x < scr_w; x += 16) gfx_vline(x, 0, scr_h, x % 80 ? 0x1F5088 : 0x3A6EA8);
    for (int y = 0; y < scr_h; y += 16) gfx_hline(0, y, scr_w, y % 80 ? 0x1F5088 : 0x3A6EA8);
    int cx = scr_w * 62 / 100 / 80 * 80, cy = scr_h / 2 / 80 * 80;
    for (int k = 1; k <= 3; k++) gfx_ring(cx, cy, k * 80, 1, 0x9CC0E6);
    gfx_hline(cx - 280, cy, 560, 0x9CC0E6);
    gfx_vline(cx, cy - 280, 560, 0x9CC0E6);
    gfx_line(cx - 170, cy + 170, cx + 170, cy - 170, 0x7FAAD6);
}

static void rings(void) {
    static const u32 paints[] = {0xC01818, 0x4A6FE0, 0xE0C030, 0x20B428, 0xB4B4B4};
    gfx_fill(0, 0, scr_w, scr_h, 0x101018);
    for (int i = 0; i < 26; i++) {
        int r = scr_h * (6 + (int)(rnd() % 16)) / 100;
        int x = rnd() % scr_w, y = rnd() % scr_h;
        gfx_disc_aa(x, y, r + 4, 0x08080C);
        gfx_ring(x, y, r, MAX(4, r / 12), paints[i % ARRAY_LEN(paints)]);
    }
}

static u32 *spot(int x, int y) { return &bb[(usize)y * scr_w + x]; }

static int wave(int turn) {
    int half = turn & 511, v = half * (512 - half) / 256;
    return turn & 512 ? -v : v;
}

static void stars(int count, int floor) {
    for (int i = 0; i < count; i++) {
        u32 *p = spot(rnd() % scr_w, rnd() % floor);
        *p = blend(*p, rnd() % 5 ? 0xFFFFFF : 0xBFD4FF, 60 + rnd() % 190);
    }
}

static void pine(int x, int base, int height, u32 c) {
    int tier = MAX(height / 6, 3);
    for (int k = 0; k < height; k++) {
        int y = base - height + k, half = k * 26 / 100 * (60 + k % tier * 40 / tier) / 100;
        if (k > height * 92 / 100) half = MAX(height / 50, 1);
        if (y >= 0 && y < scr_h) gfx_fill(x - half, y, half * 2 + 1, 1, c);
    }
}

static void pines(int base, int height, int gap, u32 salt, u32 c) {
    for (int x = -gap; x < scr_w + gap; x += MAX(gap * (60 + (int)(rnd() % 80)) / 100, 2)) {
        int ground = scr_h * base / 100 - noise(x + gap, 0, scr_w / 4, salt) * scr_h / 2600;
        pine(x, ground, scr_h * height / 100 * (65 + (int)(rnd() % 60)) / 100, c);
    }
}

static void dune(int base, int height, int cell, u32 salt, u32 light, u32 shade) {
    int wide = scr_w * cell / 100;
    for (int x = 0; x < scr_w; x++) {
        int here = noise(x, 0, wide, salt), next = noise(x + wide / 10, 0, wide, salt);
        int from = scr_h * base / 100 - here * (scr_h * height / 100) / 255, slope = CLAMP(ONE / 2 + (next - here) * 8, 0, ONE);
        for (int y = MAX(from, 0); y < scr_h; y++) {
            int ripple = wave((y - from) * 12000 / (y - from + scr_h / 8) + noise(x, y, scr_w / 9, salt + 9) * 2 + x * 2) / 50, deep = (y - from) * ONE / MAX(scr_h * 45 / 100, 1);
            *spot(x, y) = lighten(blend(blend(light, shade, slope), shade, deep), ripple + (int)(rnd() % 5) - 2);
        }
    }
}

static void desert(void) {
    int horizon = scr_h * 58 / 100;
    sky(0x3F78B5, 0xA8C4CF, 0xF6DDB0, horizon);
    glow(scr_w * 72 / 100, scr_h * 30 / 100, scr_h * 40 / 100, 0xFFF6D8, 200);
    gfx_disc_aa(scr_w * 72 / 100, scr_h * 30 / 100, scr_h * 4 / 100, 0xFFFCEC);
    dune(66, 14, 34, 81, 0xE9C38B, 0xC9965C);
    dune(82, 24, 46, 82, 0xE7B16B, 0xB4743A);
    dune(106, 34, 60, 83, 0xD99A50, 0x8A4E22);
}

static void aurora(void) {
    static const struct { int base, tall; u32 low, high; } veils[] = {{44, 34, 0x2FD08A, 0x3B4FB0}, {56, 40, 0x48F0A0, 0x7A3FB8}, {66, 30, 0x7CF5B4, 0x2A8FB0}};
    sky(0x02040C, 0x071226, 0x10283A, scr_h);
    stars(scr_w * scr_h / 1500, scr_h * 80 / 100);
    for (int k = 0; k < ARRAY_LEN(veils); k++)
        for (int x = 0; x < scr_w; x++) {
            int low = scr_h * veils[k].base / 100 + wave(x * 700 / scr_w + k * 330) * scr_h / 3000 + noise(x, 0, scr_w / 7, 91 + k) * scr_h / 2600;
            int bright = noise(x, 0, scr_w / 5, 95 + k) * (150 + noise(x, 0, MAX(scr_w / 110, 2), 98 + k)) / 400, tall = scr_h * veils[k].tall / 100;
            for (int y = MAX(low - tall, 0); y < MIN(low + scr_h / 40, scr_h); y++) {
                int up = (low - y) * ONE / tall, t = up < 0 ? ONE + (low - y) * ONE * 40 / scr_h : (ONE - up) * (ONE - up) / ONE;
                *spot(x, y) = blend(*spot(x, y), blend(veils[k].low, veils[k].high, MAX(up, 0)), t * bright / ONE);
            }
        }
    ridge(98, 20, 26, 101, 0x060B12, 0x020408);
    pines(102, 13, scr_w / 60, 102, 0x010306);
}

static void lake(void) {
    int shore = scr_h * 60 / 100;
    sky(0x2B3A67, 0xC77B7A, 0xF9CF9A, shore);
    glow(scr_w * 40 / 100, shore - scr_h / 30, scr_h * 45 / 100, 0xFFE7B8, 190);
    ridge(62, 34, 28, 111, 0x7A6A8C, 0xB08A94);
    ridge(63, 20, 18, 112, 0x3E4163, 0x5A5070);
    pines(61, 6, scr_w / 90, 113, 0x1C2238);
    for (int y = shore; y < scr_h; y++) {
        int deep = y - shore, shift = wave(deep * 12000 / (deep + scr_h / 12) * 2) * (deep + 8) / 5200;
        int from = MAX(shore - 1 - deep + shift, 0);
        for (int x = 0; x < scr_w; x++) {
            int side = CLAMP(x + noise(x, y * 8, 70, 114) * deep / 2200 - deep / 18, 0, scr_w - 1);
            *spot(x, y) = blend(*spot(side, MIN(from, shore - 1)), 0x1B2646, 50 + deep * 130 / (scr_h - shore));
        }
    }
}

static void forest(void) {
    sky(0xC9D8D2, 0xDCE6DE, 0xEAF0E6, scr_h);
    static const struct { int base, tall, gap; u32 c; } rows[] = {{62, 26, 60, 0xB4C8C0}, {72, 34, 46, 0x8FAAA0}, {84, 44, 34, 0x5F8076}, {98, 56, 24, 0x2F5049}, {118, 72, 15, 0x10292A}};
    for (int k = 0; k < ARRAY_LEN(rows); k++) {
        if (k == ARRAY_LEN(rows) - 1) gfx_fill(0, scr_h * 82 / 100, scr_w, scr_h, rows[k - 1].c);
        pines(rows[k].base, rows[k].tall, scr_w / rows[k].gap, 121 + k, rows[k].c);
        if (k >= ARRAY_LEN(rows) - 2) continue;
        for (int y = scr_h * (rows[k].base - 14) / 100; y < scr_h; y++)
            for (int x = 0; x < scr_w; x++) {
                int rise = (y - scr_h * (rows[k].base - 14) / 100) * ONE / (scr_h * 20 / 100);
                *spot(x, y) = blend(*spot(x, y), 0xE2EAE2, MIN(rise, ONE) * (120 + clouds(x, y * 3, scr_w / 5, 127 + k) / 2) / ONE);
            }
    }
}

static void towers(int base, int low, int high, u32 wall, u32 lamp, int lit) {
    int cell = MAX(scr_h / 130, 4);
    for (int x = -cell; x < scr_w;) {
        int wide = cell * (7 + (int)(rnd() % 12)), tall = scr_h * (low + (int)(rnd() % (high - low))) / 100, top = scr_h * base / 100 - tall;
        gfx_fill(x, top, wide, scr_h - top, wall);
        if (rnd() % 3 == 0) gfx_fill(x + wide / 2, top - tall / 6, MAX(cell / 4, 1), tall / 6, wall);
        for (int wy = top + cell; wy < scr_h - cell; wy += cell * 3 / 2)
            for (int wx = x + cell; wx + cell < x + wide; wx += cell)
                if ((int)(rnd() % 100) < lit) gfx_fill(wx, wy, MAX(cell / 2, 2), MAX(cell * 2 / 3, 2), blend(wall, rnd() % 5 ? lamp : 0xCFE4FF, 110 + rnd() % 146));
        x += wide + (rnd() % 3 ? 0 : cell);
    }
}

static void city(void) {
    sky(0x0B1030, 0x3A2A5E, 0xD9705A, scr_h * 85 / 100);
    stars(scr_w * scr_h / 5000, scr_h * 35 / 100);
    towers(100, 34, 56, 0x40305F, 0xE8A878, 8);
    towers(100, 24, 46, 0x261F45, 0xFFC880, 22);
    towers(100, 10, 32, 0x0E0D24, 0xFFD890, 34);
}

static void planet(void) {
    int cx = scr_w * 64 / 100, cy = scr_h * 44 / 100, r = scr_h * 20 / 100;
    for (int y = 0; y < scr_h; y++)
        for (int x = 0; x < scr_w; x++) {
            int a = MAX(clouds(x, y, scr_w / 3, 141) - 110, 0), c = MAX(clouds(x, y, scr_w / 4, 146) - 120, 0);
            *spot(x, y) = blend(blend(0x05060F, 0x5B2A6E, a * 2), 0x1F5F86, c * 2);
        }
    stars(scr_w * scr_h / 900, scr_h);
    for (int y = MAX(cy - r * 3, 0); y < MIN(cy + r * 3, scr_h); y++)
        for (int x = MAX(cx - r * 3, 0); x < MIN(cx + r * 3, scr_w); x++) {
            i64 dx = x - cx, dy = y - cy, flat = (dy * 10 + dx * 3) * 10 / 26, far = dx * dx + dy * dy, across = dx * dx + flat * flat;
            i64 in = (i64)r * r;
            bool front = dy * 10 + dx * 3 > 0;
            if (far < in) {
                int band = noise((int)(dx + r), (int)(dy * 10 + dx * 3) / 3 + r * 5, MAX(r / 9, 2), 151), light = (int)((in * 2 - (dx + r * 6 / 10) * (dx + r * 6 / 10) - (dy + r / 2) * (dy + r / 2)) * ONE / (in * 2));
                *spot(x, y) = blend(0x120C18, blend(0xC98F5A, 0xF3D9A8, band), CLAMP(light, 14, ONE));
            }
            if (across > in * 196 / 100 && across < in * 576 / 100 && (front || far >= in)) {
                int t = (int)((across - in * 196 / 100) * ONE / (in * 380 / 100));
                if (t > 150 && t < 166) continue;
                *spot(x, y) = blend(*spot(x, y), 0xE9D2AE, 60 + lattice(t / 6, 0, 152) / 2);
            }
        }
}

static void snow(void) {
    sky(0x8FA9C4, 0xBFD0DF, 0xE9EEF2, scr_h * 70 / 100);
    ridge(68, 36, 26, 161, 0xDCE6EF, 0xB9CADA);
    ridge(78, 20, 40, 162, 0xEDF3F8, 0xCBD8E4);
    pines(80, 15, scr_w / 30, 163, 0x4B6475);
    ridge(92, 14, 50, 164, 0xF8FBFD, 0xD9E4EE);
    pines(99, 26, scr_w / 12, 165, 0x24404C);
    ridge(106, 13, 60, 166, 0xFFFFFF, 0xE2EBF3);
    for (int i = 0; i < scr_w * scr_h / 3000; i++) gfx_disc_aa(rnd() % scr_w, rnd() % scr_h, 1 + rnd() % 3, 0xFFFFFF);
}

static void autumn(void) {
    static const u32 leaves[] = {0xC2452A, 0xD9772B, 0xE5A63A, 0xA83A2C, 0xB9862E, 0x8C3B23};
    int horizon = scr_h * 60 / 100;
    sky(0x6F9CC0, 0xBDD0D2, 0xF3E2C0, horizon);
    ridge(64, 24, 30, 171, 0xA79A9C, 0xC9B8A4);
    ridge(72, 18, 24, 172, 0x9A6E52, 0xB98A5C);
    for (int row = 0; row < 26; row++) {
        int size = scr_h * (9 + row) / 1000, mist = ONE - row * ONE / 26;
        for (int x = -size; x < scr_w + size; x += MAX(size, 1)) {
            int y = scr_h * (64 + row * 3 / 2) / 100 - noise(x + size, row * 12, scr_w / 4, 173) * scr_h / 3000 + (int)(rnd() % (u32)(size + 1));
            u32 c = blend(leaves[rnd() % ARRAY_LEN(leaves)], 0xC9A98C, mist / 2);
            gfx_disc_aa(x, y + size / 2, size, blend(c, 0x2A1410, 120));
            for (int dab = 0; dab < 14; dab++) {
                int dx = (int)(rnd() % (u32)(size * 2 + 1)) - size, dy = (int)(rnd() % (u32)(size * 2 + 1)) - size;
                gfx_disc_aa(x + dx, y + dy, MAX(size / 4, 1), lighten(c, (-dx - dy) * 22 / MAX(size, 1) + (int)(rnd() % 24) - 12));
            }
        }
    }
}

static void waves(void) {
    static const u32 paper[] = {0xCBE7E4, 0x9BD1D1, 0x66B3BE, 0x3E93AA, 0x266F8E, 0x174E6E, 0x0E3350};
    int depth = MAX(scr_h / 50, 4);
    gfx_fill(0, 0, scr_w, scr_h, 0xF2F6EE);
    for (int k = 0; k < ARRAY_LEN(paper); k++)
        for (int x = 0; x < scr_w; x++) {
            int from = scr_h * (26 + k * 11) / 100 + wave(x * (800 + k * 90) / scr_w + k * 290) * scr_h / 3600 + wave(x * 420 / scr_w + k * 170) * scr_h / 5200;
            for (int y = MAX(from - depth, 0); y < scr_h; y++)
                *spot(x, y) = y < from ? blend(*spot(x, y), 0x08202E, (depth - from + y) * 70 / depth) : blend(paper[k], 0xFFFFFF, MAX(26 - (y - from) / 4, 0));
        }
}

static void wood(void) {
    int plank = MAX(scr_h / 7, 1);
    for (int y = 0; y < scr_h; y++)
        for (int x = 0; x < scr_w; x++) {
            int k = y / plank, seam = y % plank, along = x + lattice(k, 3, 181) * 9;
            int bend = noise(along, y * 3, scr_w / 3, 182 + k), ring = wave((y * 14 + bend * 22) * 2), grain = noise(along, y * 30, 90, 189);
            u32 c = blend(0x8A5A33, 0xB98350, lattice(k, 1, 181) / 2 + 60);
            c = lighten(blend(c, 0x5C3719, MAX(ring, 0) / 4 + grain / 5), (int)(rnd() % 5) - 2);
            *spot(x, y) = seam < 2 ? 0x2C1A0D : seam < 4 ? lighten(c, 18) : c;
        }
}

static void steel(void) {
    for (int y = 0; y < scr_h; y++) {
        int streak = (int)(rnd() % 22) - 11;
        for (int x = 0; x < scr_w; x++) {
            int shine = (wave((x * 2 - y) * 600 / scr_w) + wave(x * 1300 / scr_w + 200) / 2) / 14;
            *spot(x, y) = lighten(0x8B9299, shine + streak + noise(x, y * 40, 50, 191) / 12 - 10);
        }
    }
}

static void circuit(void) {
    static const int ways[8][2] = {{1, 0}, {1, 1}, {0, 1}, {-1, 1}, {-1, 0}, {-1, -1}, {0, -1}, {1, -1}};
    int step = MAX(scr_h / 60, 8);
    for (int y = 0; y < scr_h; y++) for (int x = 0; x < scr_w; x++) *spot(x, y) = lighten(0x0C3B2E, noise(x, y, scr_w / 4, 201) / 14 - 8);
    for (int i = 0; i < scr_w / step * 2; i++) {
        int x = rnd() % (scr_w / step) * step, y = rnd() % (scr_h / step) * step, way = rnd() % 4 * 2, turns = 3 + rnd() % 4;
        u32 c = rnd() % 4 ? 0x1F7A5A : 0x35A078;
        gfx_disc_aa(x, y, step / 3, 0xC9A24A);
        gfx_disc_aa(x, y, step / 7, 0x0A2A22);
        for (int k = 0; k < turns; k++) {
            int far = step * (2 + rnd() % 7), nx = x + ways[way][0] * far, ny = y + ways[way][1] * far;
            for (int thick = 0; thick < MAX(step / 7, 1); thick++) gfx_line(x + (ways[way][0] ? 0 : thick), y + (ways[way][0] ? thick : 0), nx + (ways[way][0] ? 0 : thick), ny + (ways[way][0] ? thick : 0), c);
            x = nx;
            y = ny;
            way = (way + (rnd() % 2 ? 1 : 7)) % 8;
        }
        gfx_disc_aa(x, y, step / 3, 0xC9A24A);
        gfx_disc_aa(x, y, step / 7, 0x0A2A22);
    }
    for (int i = 0; i < 7; i++) {
        int w = step * (5 + rnd() % 6), h = step * (4 + rnd() % 6), x = (scr_w * i / 7 + step) / step * step, y = rnd() % (scr_h / step) * step;
        for (int p = step / 2; p < w; p += step) gfx_fill(x + p - step / 8, y - step / 2, MAX(step / 4, 2), h + step, 0xB9BEC2);
        gfx_fill(x, y, w, h, 0x15191C);
        gfx_hline(x, y, w, 0x3A4147);
        gfx_disc_aa(x + step / 2 + 2, y + h - step / 2 - 2, step / 5, 0x2C3338);
    }
}

static const struct { const char *name; void (*draw)(void); u32 ink, shade, color; } designs[] = {
    {"Gamma 2", wallpaper_gamma, 0, 0, 0},
    {"Night", night, 0xF2F4FA, 0x000000, 0},
    {"Sunrise", sunrise, 0xFFF6E4, 0x3A1440, 0},
    {"Mountains", mountains, 0xFFFFFF, 0x12303F, 0},
    {"Meadow", meadow, 0xFFFFFF, 0x123C70, 0},
    {"Sea", sea, 0xF4FBFF, 0x04243C, 0},
    {"Marble", marble, 0x2B3038, 0xFFFFFF, 0},
    {"Granite", granite, 0xE8ECF2, 0x0C0E12, 0},
    {"Blueprint", blueprint, 0xE6F1FC, 0x0A2648, 0},
    {"Rings", rings, 0xFFFFFF, 0x000000, 0},
    {"Desert", desert, 0xFFF8E8, 0x5A2E10, 0},
    {"Aurora", aurora, 0xF0FFF8, 0x000000, 0},
    {"Lake", lake, 0xFFF4E4, 0x241C38, 0},
    {"Forest", forest, 0xE6F0E8, 0x061414, 0},
    {"City", city, 0xFFF0E0, 0x0A0820, 0},
    {"Planet", planet, 0xF4F0FF, 0x000000, 0},
    {"Snow", snow, 0x2A4456, 0xFFFFFF, 0},
    {"Autumn", autumn, 0xFFF6E6, 0x4A1C10, 0},
    {"Waves", waves, 0xF2F8F6, 0x08202E, 0},
    {"Wood", wood, 0xFFF0DC, 0x2A170A, 0},
    {"Steel", steel, 0x23282D, 0xE4E8EC, 0},
    {"Circuit", circuit, 0xE4FFF2, 0x03150F, 0},
    {"Slate", NULL, 0, 0, 0x6B746E}, {"Teal", NULL, 0, 0, 0x008080}, {"Charcoal", NULL, 0, 0, 0x2A2A2A}, {"Plum", NULL, 0, 0, 0x5A4A7A}, {"Umber", NULL, 0, 0, 0x806040}};

static bool is_picture(const file_t *f) {
    return f->used && f->folder == FS_DOCS && (ends_with_ci(f->name, ".png") || ends_with_ci(f->name, ".jpg") || ends_with_ci(f->name, ".jpeg") || ends_with_ci(f->name, ".gif") || ends_with_ci(f->name, ".bmp"));
}

const char *wallpaper_name(int i) {
    if (i < 0) return NULL;
    if (i < ARRAY_LEN(designs)) return designs[i].name;
    i -= ARRAY_LEN(designs);
    for (int k = 0; k < FS_MAX; k++) if (is_picture(&fs_files[k]) && i-- == 0) return fs_files[k].name;
    return NULL;
}

const char *wallpaper_current(void) { return chosen; }

static const char *draw_picture(const char *name) {
    char path[80];
    snprintf(path, sizeof path, "docs/%s", name);
    file_t *f = fs_find(path);
    if (!f || !is_picture(f)) return "there is no wallpaper or picture with that name";
    if (f->size > PICTURE_LIMIT) return "that picture file is too large";
    picture_t p = {0};
    if (!picture_decode((const u8 *)f->data, f->size, &p) || !p.pixels) return "that picture could not be read";
    int w = scr_w, h = (int)((i64)p.h * scr_w / p.w);
    if (h < scr_h) { h = scr_h; w = (int)((i64)p.w * scr_h / p.h); }
    gfx_target(wp, scr_w, scr_h);
    gfx_fill(0, 0, scr_w, scr_h, 0);
    picture_draw(&p, (scr_w - w) / 2, (scr_h - h) / 2, w, h);
    gfx_target(NULL, 0, 0);
    kfree(p.pixels);
    return NULL;
}

static const char *show(const char *name) {
    if (!wp) wp = kmalloc_try((usize)scr_w * scr_h * 4);
    if (!wp) return "there is not enough memory";
    for (int i = 0; i < ARRAY_LEN(designs); i++) {
        if (strcasecmp(name, designs[i].name)) continue;
        desktop_color = designs[i].color;
        seed = 0x2545F491;
        strlcpy(chosen, designs[i].name, sizeof chosen);
        if (!designs[i].draw) return NULL;
        gfx_target(wp, scr_w, scr_h);
        designs[i].draw();
        if (designs[i].ink) wallpaper_brand(designs[i].ink, designs[i].shade);
        gfx_target(NULL, 0, 0);
        return NULL;
    }
    const char *why = draw_picture(name);
    if (why) return why;
    desktop_color = 0;
    strlcpy(chosen, name, sizeof chosen);
    return NULL;
}

const char *wallpaper_set(const char *name) {
    const char *why = show(name);
    if (why) return why;
    wm_invalidate(R(0, 0, scr_w, scr_h));
    return setting_set(KEY, chosen) ? NULL : "the choice could not be saved for next time";
}

void wallpaper_init(void) {
    char name[64];
    if (setting_get(KEY, name, sizeof name)) {
        const char *why = show(name);
        if (!why) return;
        klog("wallpaper %s: %s", name, why);
    }
    show(designs[0].name);
}

void wallpaper_draw(rect_t r) {
    if (desktop_color || !wp) { gfx_fill(r.x, r.y, r.w, r.h, desktop_color ? desktop_color : 0x1A2AB0); return; }
    r = rect_intersect(r, gfx_get_clip());
    gfx_blit(wp, scr_w, r.x, r.y, r.x, r.y, r.w, r.h);
}

void wallpaper_preview(rect_t r) {
    rect_t c = rect_intersect(r, gfx_get_clip());
    for (int y = c.y; y < c.y + c.h; y++)
        for (int x = c.x; x < c.x + c.w; x++)
            bb[(usize)y * scr_w + x] = desktop_color || !wp ? desktop_color : wp[(usize)((y - r.y) * scr_h / r.h) * scr_w + (x - r.x) * scr_w / r.w];
}
