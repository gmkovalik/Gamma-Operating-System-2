#include "web.h"

#define PIXELS_MAX (6000 * 4000)
#define PNG_ENTRIES 256
#define GIF_CODES 4096

static u32 be32(const u8 *p) { return (u32)p[0] << 24 | (u32)p[1] << 16 | (u32)p[2] << 8 | p[3]; }
static u32 le32(const u8 *p) { return (u32)p[3] << 24 | (u32)p[2] << 16 | (u32)p[1] << 8 | p[0]; }
static int le16(const u8 *p) { return p[1] << 8 | p[0]; }

static u32 *new_pixels(picture_t *out, i64 w, i64 h) {
    if (w <= 0 || h <= 0 || w > 20000 || h > 20000 || w * h > PIXELS_MAX) return NULL;
    u32 *px = kmalloc_try((usize)(w * h * 4));
    if (!px) return NULL;
    memset(px, 0, (usize)(w * h * 4));
    out->pixels = px;
    out->w = (int)w;
    out->h = (int)h;
    return px;
}

static int paeth(int a, int b, int c) {
    int p = a + b - c, pa = p > a ? p - a : a - p, pb = p > b ? p - b : b - p, pc = p > c ? p - c : c - p;
    return pa <= pb && pa <= pc ? a : pb <= pc ? b : c;
}

static bool unfilter(u8 *row, const u8 *above, int n, int step) {
    u8 how = row[0];
    if (how > 4) return false;
    for (int i = 1; i <= n; i++) {
        int a = i > step ? row[i - step] : 0, b = above ? above[i] : 0, c = above && i > step ? above[i - step] : 0;
        row[i] += how == 1 ? a : how == 2 ? b : how == 3 ? (a + b) / 2 : how == 4 ? paeth(a, b, c) : 0;
    }
    return true;
}

typedef struct { int depth, type, channels; u32 palette[PNG_ENTRIES]; int clear[3]; } png_t;

static int sample(const u8 *row, int i, int depth) {
    if (depth == 8) return row[i];
    if (depth == 16) return row[i * 2];
    return row[i * depth / 8] >> (8 - depth - i * depth % 8) & ((1 << depth) - 1);
}

static u32 png_pixel(const png_t *g, const u8 *row, int x) {
    int v[4] = {0}, full = g->depth < 8 ? (1 << g->depth) - 1 : 255;
    for (int k = 0; k < g->channels; k++) v[k] = sample(row, x * g->channels + k, g->depth);
    if (g->type == 3) return g->palette[v[0]];
    if (g->type == 0 || g->type == 4) {
        u32 c = v[0] * 255 / full, a = g->type == 4 ? (u32)v[1] : v[0] == g->clear[0] ? 0 : 255;
        return a << 24 | c << 16 | c << 8 | c;
    }
    bool hidden = g->type == 2 && v[0] == g->clear[0] && v[1] == g->clear[1] && v[2] == g->clear[2];
    return (g->type == 6 ? (u32)v[3] : hidden ? 0u : 255u) << 24 | v[0] << 16 | v[1] << 8 | v[2];
}

static bool png_rows(const png_t *g, u8 *raw, int len, picture_t *out, int x0, int y0, int dx, int dy) {
    int w = (out->w - x0 + dx - 1) / dx, h = (out->h - y0 + dy - 1) / dy, bits = g->depth * g->channels, n = (int)(((i64)w * bits + 7) / 8);
    if (w <= 0 || h <= 0) return true;
    if ((i64)(n + 1) * h > len) return false;
    for (int y = 0; y < h; y++) {
        u8 *row = raw + (usize)y * (n + 1);
        if (!unfilter(row, y ? row - n - 1 : NULL, n, MAX(bits / 8, 1))) return false;
        for (int x = 0; x < w; x++) out->pixels[(usize)(y0 + y * dy) * out->w + x0 + x * dx] = png_pixel(g, row + 1, x);
    }
    return true;
}

static int pass_bytes(const picture_t *p, int bits, int x0, int y0, int dx, int dy) {
    int w = (p->w - x0 + dx - 1) / dx, h = (p->h - y0 + dy - 1) / dy;
    return w > 0 && h > 0 ? (int)(((i64)w * bits + 7) / 8 + 1) * h : 0;
}

static bool png_decode(const u8 *d, int len, picture_t *out) {
    static const u8 steps[7][4] = {{0, 0, 8, 8}, {4, 0, 8, 8}, {0, 4, 4, 8}, {2, 0, 4, 4}, {0, 2, 2, 4}, {1, 0, 2, 2}, {0, 1, 1, 2}};
    static const u8 channels[7] = {1, 0, 3, 1, 2, 0, 4};
    if (len < 33 || memcmp(d + 12, "IHDR", 4)) return false;
    png_t *g = kcalloc(sizeof *g);
    g->depth = d[24];
    g->type = d[25];
    bool laced = d[28];
    g->channels = g->type < 7 ? channels[g->type] : 0;
    bool deep = g->depth == 8 || g->depth == 16, small = g->depth == 1 || g->depth == 2 || g->depth == 4;
    if (!g->channels || !(deep || (small && (g->type == 0 || g->type == 3))) || (g->type == 3 && g->depth == 16)) { kfree(g); return false; }
    for (int i = 0; i < 3; i++) g->clear[i] = -1;
    for (int i = 0; i < PNG_ENTRIES; i++) g->palette[i] = 0xFF000000;

    u8 *packed = kmalloc_try(len);
    int n = 0;
    for (int at = 8; packed && at + 12 <= len;) {
        u32 size = be32(d + at);
        const u8 *kind = d + at + 4, *body = kind + 4;
        if (size > (u32)(len - at - 12)) size = len - at - 12;
        if (!memcmp(kind, "PLTE", 4)) for (u32 i = 0; i + 2 < size && i / 3 < PNG_ENTRIES; i += 3) g->palette[i / 3] = 0xFF000000 | body[i] << 16 | body[i + 1] << 8 | body[i + 2];
        else if (!memcmp(kind, "tRNS", 4)) {
            if (g->type == 3) for (u32 i = 0; i < size && i < PNG_ENTRIES; i++) g->palette[i] = (g->palette[i] & 0xFFFFFF) | (u32)body[i] << 24;
            else for (u32 i = 0; i < 3 && i * 2 + 1 < size; i++) g->clear[i] = g->depth == 16 ? body[i * 2] : body[i * 2 + 1];
        }
        else if (!memcmp(kind, "IDAT", 4)) { memcpy(packed + n, body, size); n += size; }
        else if (!memcmp(kind, "IEND", 4)) break;
        at += size + 12;
    }
    bool ok = packed && new_pixels(out, be32(d + 16) & 0x7FFFFFFF, be32(d + 20) & 0x7FFFFFFF);
    int need = 0, got = 0, bits = g->depth * g->channels;
    if (ok) {
        if (laced) for (int i = 0; i < 7; i++) need += pass_bytes(out, bits, steps[i][0], steps[i][1], steps[i][2], steps[i][3]);
        else need = pass_bytes(out, bits, 0, 0, 1, 1);
    }
    u8 *raw = ok ? inflate_zlib(packed, n, need + 64, &got) : NULL;
    ok = raw != NULL;
    if (ok && !laced) ok = png_rows(g, raw, got, out, 0, 0, 1, 1);
    for (int i = 0, at = 0; ok && laced && i < 7; i++) {
        ok = png_rows(g, raw + at, got - at, out, steps[i][0], steps[i][1], steps[i][2], steps[i][3]);
        at += pass_bytes(out, bits, steps[i][0], steps[i][1], steps[i][2], steps[i][3]);
    }
    kfree(raw);
    kfree(packed);
    kfree(g);
    return ok;
}

typedef struct { const u8 *d; int len, at, left; u32 bits; int have; } codes_t;

static int next_code(codes_t *c, int size) {
    while (c->have < size) {
        if (!c->left) {
            if (c->at >= c->len || !c->d[c->at]) return -1;
            c->left = c->d[c->at++];
        }
        if (c->at >= c->len) return -1;
        c->bits |= (u32)c->d[c->at++] << c->have;
        c->have += 8;
        c->left--;
    }
    int v = c->bits & ((1u << size) - 1);
    c->bits >>= size;
    c->have -= size;
    return v;
}

typedef struct { u16 before[GIF_CODES]; u8 last[GIF_CODES], stack[GIF_CODES + 1]; } words_t;

static void gif_image(const u8 *d, int len, int at, const u32 *palette, int clear, rect_t r, bool laced, picture_t *out) {
    int small = d[at];
    if (small < 2 || small > 8) return;
    codes_t c = {.d = d, .len = len, .at = at + 1};
    words_t *w = kmalloc(sizeof *w);
    int reset = 1 << small, size = small + 1, next = reset + 2, old = -1, first = 0;
    for (int i = 0; i < reset; i++) { w->last[i] = i; w->before[i] = 0; }
    int total = r.w * r.h, n = 0, pass = 0, y = 0;
    static const u8 start[4] = {0, 4, 2, 1}, step[4] = {8, 8, 4, 2};
    int x = 0;
    while (n < total) {
        int code = next_code(&c, size), depth = 0;
        if (code < 0 || code == reset + 1) break;
        if (code == reset) { size = small + 1; next = reset + 2; old = -1; continue; }
        int now = code;
        if (old < 0) { if (code >= reset) break; }
        else if (code >= next) { if (code > next) break; w->stack[depth++] = first; now = old; }
        while (now >= reset + 2 && depth < GIF_CODES) { w->stack[depth++] = w->last[now]; now = w->before[now]; }
        first = w->last[now];
        w->stack[depth++] = first;
        if (old >= 0 && next < GIF_CODES) {
            w->before[next] = old;
            w->last[next++] = first;
            if (next == 1 << size && size < 12) size++;
        }
        old = code;
        while (depth && n < total) {
            int k = w->stack[--depth];
            n++;
            if (k != clear && r.x + x < out->w && r.y + y < out->h) out->pixels[(usize)(r.y + y) * out->w + r.x + x] = palette[k];
            if (++x < r.w) continue;
            x = 0;
            y += laced ? step[pass] : 1;
            while (laced && y >= r.h && pass < 3) y = start[++pass];
            if (y >= r.h) { n = total; break; }
        }
    }
    kfree(w);
}

static bool gif_decode(const u8 *d, int len, picture_t *out) {
    if (len < 13 || !new_pixels(out, le16(d + 6), le16(d + 8))) return false;
    u32 palette[256] = {0}, own[256];
    int at = 13, clear = -1;
    if (d[10] & 0x80) {
        int n = 2 << (d[10] & 7);
        if (at + n * 3 > len) return false;
        for (int i = 0; i < n; i++, at += 3) palette[i] = 0xFF000000 | d[at] << 16 | d[at + 1] << 8 | d[at + 2];
    }
    while (at + 1 < len) {
        if (d[at] == 0x21) {
            if (d[at + 1] == 0xF9 && at + 6 < len && (d[at + 3] & 1)) clear = d[at + 6];
            for (at += 2; at < len && d[at]; at += d[at] + 1) {}
            at++;
            continue;
        }
        if (d[at] != 0x2C || at + 11 > len) return false;
        rect_t r = {le16(d + at + 1), le16(d + at + 3), le16(d + at + 5), le16(d + at + 7)};
        int flags = d[at + 9];
        at += 10;
        memcpy(own, palette, sizeof own);
        if (flags & 0x80) {
            int n = 2 << (flags & 7);
            if (at + n * 3 >= len) return false;
            for (int i = 0; i < n; i++, at += 3) own[i] = 0xFF000000 | d[at] << 16 | d[at + 1] << 8 | d[at + 2];
        }
        if (at >= len || r.w <= 0 || r.h <= 0 || (i64)r.w * r.h > PIXELS_MAX) return false;
        gif_image(d, len, at, own, clear, r, flags & 0x40, out);
        return true;
    }
    return false;
}

static u32 scaled(u32 v, u32 mask) {
    if (!mask) return 0;
    int shift = __builtin_ctz(mask);
    return (u32)((u64)((v & mask) >> shift) * 255 / (mask >> shift));
}

static bool bmp_decode(const u8 *d, int len, picture_t *out) {
    if (len < 54) return false;
    u32 data = le32(d + 10), head = le32(d + 14);
    i64 w = (i32)le32(d + 18), h = (i32)le32(d + 22);
    int bits = le16(d + 28);
    u32 packing = le32(d + 30), used = le32(d + 46);
    bool down = h < 0;
    if (down) h = -h;
    bool known = bits == 1 || bits == 4 || bits == 8 || bits == 16 || bits == 24 || bits == 32;
    if (head < 40 || !known || (packing && packing != 3) || !new_pixels(out, w, h)) return false;
    u32 red = bits == 16 ? 0x7C00 : 0xFF0000, green = bits == 16 ? 0x3E0 : 0xFF00, blue = bits == 16 ? 0x1F : 0xFF;
    if (packing == 3) { if (len < 66) return false; red = le32(d + 54); green = le32(d + 58); blue = le32(d + 62); }
    u64 palette = 14 + (u64)head, stride = ((u64)w * bits + 31) / 32 * 4;
    if (data + stride * (u64)h > (u64)len) return false;
    if (bits <= 8 && palette + (used ? MIN(used, 256u) : 1u << bits) * 4 > (u64)len) return false;
    int colors = bits <= 8 ? (int)(used ? MIN(used, 256u) : 1u << bits) : 0;
    for (int y = 0; y < h; y++) {
        const u8 *row = d + data + stride * (u64)(down ? y : h - 1 - y);
        u32 *to = out->pixels + (usize)y * out->w;
        for (int x = 0; x < w; x++) {
            if (bits <= 8) {
                int i = sample(row, x, bits);
                to[x] = 0xFF000000 | (i < colors ? le32(d + palette + i * 4) & 0xFFFFFF : 0);
            }
            else if (bits == 24) to[x] = 0xFF000000 | row[x * 3 + 2] << 16 | row[x * 3 + 1] << 8 | row[x * 3];
            else {
                u32 v = bits == 16 ? (u32)le16(row + x * 2) : le32(row + x * 4);
                to[x] = 0xFF000000 | scaled(v, red) << 16 | scaled(v, green) << 8 | scaled(v, blue);
            }
        }
    }
    return true;
}

bool picture_decode(const u8 *d, int len, picture_t *out) {
    bool ok = false;
    out->pixels = NULL;
    if (len > 8 && !memcmp(d, "\x89PNG\r\n\x1a\n", 8)) ok = png_decode(d, len, out);
    else if (len > 6 && !memcmp(d, "GIF8", 4)) ok = gif_decode(d, len, out);
    else if (len > 2 && d[0] == 'B' && d[1] == 'M') ok = bmp_decode(d, len, out);
    else if (len > 3 && d[0] == 0xFF && d[1] == 0xD8) ok = jpeg_decode(d, len, out);
    if (!ok) { kfree(out->pixels); out->pixels = NULL; out->w = out->h = 0; }
    return ok;
}
