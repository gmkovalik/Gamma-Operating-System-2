#include "web.h"

#define FAST_BITS 9

typedef struct { u8 fast_len[1 << FAST_BITS], fast[1 << FAST_BITS]; int least[18], most[18], first[18]; u8 values[256]; bool ready; } tree_t;
typedef struct { int id, across, down, table, dc, ac, before, blocks_w, blocks_h, w, h; i16 *data; u8 *plane; } plane_t;
typedef struct {
    const u8 *d;
    int len, at;
    u32 bits;
    int have;
    bool ended;
    u16 scale[4][64];
    tree_t dc[4], ac[4];
    plane_t part[3];
    int parts, w, h, most_across, most_down, units_w, units_h, restart;
    bool progressive, adobe_rgb;
    int from, to, high, low, run;
} jpeg_t;

static const u8 zigzag[64] = {0, 1, 8, 16, 9, 2, 3, 10, 17, 24, 32, 25, 18, 11, 4, 5, 12, 19, 26, 33, 40, 48, 41, 34, 27, 20, 13, 6, 7, 14, 21, 28,
                              35, 42, 49, 56, 57, 50, 43, 36, 29, 22, 15, 23, 30, 37, 44, 51, 58, 59, 52, 45, 38, 31, 39, 46, 53, 60, 61, 54, 47, 55, 62, 63};

static void fill_bits(jpeg_t *j) {
    while (j->have <= 24) {
        int c = 0;
        if (!j->ended && j->at < j->len) {
            c = j->d[j->at];
            if (c == 0xFF) {
                int next = j->at + 1 < j->len ? j->d[j->at + 1] : 0xD9;
                if (next) { j->ended = true; c = 0; }
                else j->at += 2;
            }
            else j->at++;
        }
        j->bits |= (u32)c << (24 - j->have);
        j->have += 8;
    }
}

static int take(jpeg_t *j, int n) {
    if (!n) return 0;
    if (j->have < n) fill_bits(j);
    int v = (int)(j->bits >> (32 - n));
    j->bits <<= n;
    j->have -= n;
    return v;
}

static int take_signed(jpeg_t *j, int n) {
    int v = take(j, n);
    return n && v < 1 << (n - 1) ? v - (1 << n) + 1 : v;
}

static bool tree_build(tree_t *t, const u8 *counts, const u8 *values, int n) {
    int code = 0, k = 0;
    memset(t, 0, sizeof *t);
    memcpy(t->values, values, n);
    for (int len = 1; len <= 16; len++) {
        t->first[len] = k;
        t->least[len] = code;
        for (int i = 0; i < counts[len - 1]; i++, code++, k++) {
            if (code >= 1 << len) return false;
            if (len > FAST_BITS) continue;
            int base = code << (FAST_BITS - len);
            for (int f = 0; f < 1 << (FAST_BITS - len); f++) { t->fast_len[base + f] = len; t->fast[base + f] = values[k]; }
        }
        t->most[len] = code;
        code <<= 1;
    }
    return t->ready = true;
}

static int symbol(jpeg_t *j, const tree_t *t) {
    if (j->have < 16) fill_bits(j);
    int look = (int)(j->bits >> (32 - FAST_BITS)), len = t->fast_len[look];
    if (len) { j->bits <<= len; j->have -= len; return t->fast[look]; }
    for (len = FAST_BITS + 1; len <= 16; len++) {
        int code = (int)(j->bits >> (32 - len));
        if (code >= t->most[len] || code < t->least[len]) continue;
        j->bits <<= len;
        j->have -= len;
        return t->values[(t->first[len] + code - t->least[len]) & 255];
    }
    j->ended = true;
    j->bits <<= 16;
    j->have -= 16;
    return 0;
}

static void block_plain(jpeg_t *j, plane_t *p, i16 *b) {
    int size = symbol(j, &j->dc[p->dc]) & 15;
    p->before += take_signed(j, size);
    b[0] = p->before;
    for (int k = 1; k < 64;) {
        int rs = symbol(j, &j->ac[p->ac]), run = rs >> 4, bits = rs & 15;
        if (!bits) { if (run < 15) break; k += 16; continue; }
        k += run;
        if (k > 63) break;
        b[zigzag[k++]] = take_signed(j, bits);
    }
}

static void block_first(jpeg_t *j, plane_t *p, i16 *b) {
    if (!j->from) {
        if (j->high) { if (take(j, 1)) b[0] |= (i16)(1 << j->low); return; }
        p->before += take_signed(j, symbol(j, &j->dc[p->dc]) & 15);
        b[0] = p->before * (1 << j->low);
        return;
    }
    if (j->run) { j->run--; return; }
    for (int k = j->from; k <= j->to;) {
        int rs = symbol(j, &j->ac[p->ac]), run = rs >> 4, bits = rs & 15;
        if (!bits) {
            if (run < 15) { j->run = (1 << run) - 1 + take(j, run); break; }
            k += 16;
            continue;
        }
        k += run;
        if (k > 63) break;
        b[zigzag[k++]] = take_signed(j, bits) * (1 << j->low);
    }
}

static void improve(jpeg_t *j, i16 *v) {
    int bit = 1 << j->low;
    if (take(j, 1) && !(*v & bit)) *v += *v > 0 ? bit : -bit;
}

static void block_again(jpeg_t *j, plane_t *p, i16 *b) {
    int k = j->from, bit = 1 << j->low;
    if (!j->run)
        while (k <= j->to) {
            int rs = symbol(j, &j->ac[p->ac]), run = rs >> 4, bits = rs & 15, value = 0;
            if (bits) value = take(j, 1) ? bit : -bit;
            else if (run < 15) { j->run = (1 << run) + take(j, run); break; }
            for (; k <= j->to; k++) {
                i16 *v = &b[zigzag[k]];
                if (*v) { improve(j, v); continue; }
                if (!run--) { if (value) *v = value; k++; break; }
            }
            if (j->ended && j->have <= 0) return;
        }
    if (!j->run) return;
    for (; k <= j->to; k++) if (b[zigzag[k]]) improve(j, &b[zigzag[k]]);
    j->run--;
}

static void one_block(jpeg_t *j, plane_t *p, int x, int y) {
    if (x >= p->blocks_w || y >= p->blocks_h) return;
    i16 *b = p->data + ((usize)y * p->blocks_w + x) * 64;
    if (!j->progressive) block_plain(j, p, b);
    else if (j->from && j->high) block_again(j, p, b);
    else block_first(j, p, b);
}

static void restart(jpeg_t *j) {
    j->bits = 0;
    j->have = 0;
    j->run = 0;
    for (int i = 0; i < 3; i++) j->part[i].before = 0;
    j->ended = false;
}

static bool next_restart(jpeg_t *j) {
    while (j->at + 1 < j->len) {
        if (j->d[j->at] == 0xFF && j->d[j->at + 1] >= 0xD0 && j->d[j->at + 1] <= 0xD7) { j->at += 2; restart(j); return true; }
        if (j->d[j->at] == 0xFF && j->d[j->at + 1] && j->d[j->at + 1] != 0xFF) return false;
        j->at++;
    }
    return false;
}

static void scan(jpeg_t *j, plane_t **in, int n) {
    int w = j->units_w, h = j->units_h, count = 0;
    if (n == 1) { w = (in[0]->w + 7) / 8; h = (in[0]->h + 7) / 8; }
    restart(j);
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++) {
            if (j->restart && count && count % j->restart == 0 && !next_restart(j)) return;
            count++;
            if (n == 1) { one_block(j, in[0], x, y); continue; }
            for (int i = 0; i < n; i++)
                for (int v = 0; v < in[i]->down; v++)
                    for (int u = 0; u < in[i]->across; u++) one_block(j, in[i], x * in[i]->across + u, y * in[i]->down + v);
        }
}

static void wave(int *v, int step, int round, int down) {
    int p2 = v[2 * step], p3 = v[6 * step], p1 = (p2 + p3) * 2217;
    int t2 = p1 - p3 * 7567, t3 = p1 + p2 * 3135, t0 = (v[0] + v[4 * step]) * 4096, t1 = (v[0] - v[4 * step]) * 4096;
    int x0 = t0 + t3 + round, x3 = t0 - t3 + round, x1 = t1 + t2 + round, x2 = t1 - t2 + round;
    t0 = v[7 * step]; t1 = v[5 * step]; t2 = v[3 * step]; t3 = v[step];
    p3 = t0 + t2;
    int p4 = t1 + t3;
    p1 = t0 + t3;
    p2 = t1 + t2;
    int p5 = (p3 + p4) * 4816;
    t0 *= 1223;
    t1 *= 8410;
    t2 *= 12586;
    t3 *= 6149;
    p1 = p5 - p1 * 3685;
    p2 = p5 - p2 * 10497;
    p3 *= -8034;
    p4 *= -1597;
    t3 += p1 + p4; t2 += p2 + p3; t1 += p2 + p4; t0 += p1 + p3;
    v[0] = (x0 + t3) >> down; v[7 * step] = (x0 - t3) >> down;
    v[step] = (x1 + t2) >> down; v[6 * step] = (x1 - t2) >> down;
    v[2 * step] = (x2 + t1) >> down; v[5 * step] = (x2 - t1) >> down;
    v[3 * step] = (x3 + t0) >> down; v[4 * step] = (x3 - t0) >> down;
}

static void to_plane(const jpeg_t *j, plane_t *p) {
    const u16 *scale = j->scale[p->table];
    usize stride = (usize)p->blocks_w * 8;
    for (int by = 0; by < p->blocks_h; by++)
        for (int bx = 0; bx < p->blocks_w; bx++) {
            const i16 *b = p->data + ((usize)by * p->blocks_w + bx) * 64;
            int v[64];
            for (int i = 0; i < 64; i++) v[i] = CLAMP(b[i] * scale[i], -32768, 32767);
            for (int i = 0; i < 8; i++) wave(v + i, 8, 512, 10);
            for (int i = 0; i < 8; i++) wave(v + i * 8, 1, 65536 + (128 << 17), 17);
            u8 *out = p->plane + (usize)by * 8 * stride + bx * 8;
            for (int i = 0; i < 64; i++) out[i / 8 * stride + i % 8] = CLAMP(v[i], 0, 255);
        }
}

static bool read_tables(jpeg_t *j, const u8 *s, int n, bool trees) {
    while (n > 0) {
        int id = s[0] & 15, kind = s[0] >> 4;
        if (id > 3) return false;
        if (!trees) {
            int size = kind ? 128 : 64;
            if (n < size + 1) return false;
            for (int i = 0; i < 64; i++) j->scale[id][zigzag[i]] = kind ? s[1 + i * 2] << 8 | s[2 + i * 2] : s[1 + i];
            s += size + 1;
            n -= size + 1;
            continue;
        }
        int total = 0;
        if (n < 17 || kind > 1) return false;
        for (int i = 0; i < 16; i++) total += s[1 + i];
        if (total > 256 || n < 17 + total || !tree_build(kind ? &j->ac[id] : &j->dc[id], s + 1, s + 17, total)) return false;
        s += 17 + total;
        n -= 17 + total;
    }
    return true;
}

static bool read_frame(jpeg_t *j, const u8 *s, int n) {
    if (n < 9 || s[0] != 8 || j->parts) return false;
    j->h = s[1] << 8 | s[2];
    j->w = s[3] << 8 | s[4];
    int parts = s[5];
    if ((parts != 1 && parts != 3) || n < 6 + parts * 3 || !j->w || !j->h || (i64)j->w * j->h > 6000 * 4000) return false;
    j->most_across = j->most_down = 1;
    for (int i = 0; i < parts; i++) {
        plane_t *p = &j->part[i];
        p->id = s[6 + i * 3];
        p->across = s[7 + i * 3] >> 4;
        p->down = s[7 + i * 3] & 15;
        p->table = s[8 + i * 3] & 3;
        if (p->across < 1 || p->across > 4 || p->down < 1 || p->down > 4) return false;
        j->most_across = MAX(j->most_across, p->across);
        j->most_down = MAX(j->most_down, p->down);
    }
    j->units_w = (j->w + j->most_across * 8 - 1) / (j->most_across * 8);
    j->units_h = (j->h + j->most_down * 8 - 1) / (j->most_down * 8);
    for (int i = 0; i < parts; i++) {
        plane_t *p = &j->part[i];
        p->w = (j->w * p->across + j->most_across - 1) / j->most_across;
        p->h = (j->h * p->down + j->most_down - 1) / j->most_down;
        p->blocks_w = j->units_w * p->across;
        p->blocks_h = j->units_h * p->down;
        usize blocks = (usize)p->blocks_w * p->blocks_h;
        p->data = kmalloc_try(blocks * 128);
        p->plane = kmalloc_try(blocks * 64);
        if (!p->data || !p->plane) return false;
        memset(p->data, 0, blocks * 128);
    }
    j->parts = parts;
    return true;
}

static bool read_scan(jpeg_t *j, const u8 *s, int n) {
    plane_t *in[3];
    int count = n ? s[0] : 0;
    if (count < 1 || count > j->parts || n < 4 + count * 2) return false;
    for (int i = 0; i < count; i++) {
        in[i] = NULL;
        for (int k = 0; k < j->parts; k++) if (j->part[k].id == s[1 + i * 2]) in[i] = &j->part[k];
        if (!in[i]) return false;
        in[i]->dc = s[2 + i * 2] >> 4 & 3;
        in[i]->ac = s[2 + i * 2] & 3;
    }
    s += 1 + count * 2;
    j->from = s[0];
    j->to = s[1];
    j->high = s[2] >> 4;
    j->low = s[2] & 15;
    if (j->progressive && (j->from > 63 || j->to > 63 || j->from > j->to || j->low > 13 || (j->from && count > 1))) return false;
    scan(j, in, count);
    return true;
}

static bool to_pixels(jpeg_t *j, picture_t *out) {
    out->pixels = kmalloc_try((usize)j->w * j->h * 4);
    if (!out->pixels) return false;
    out->w = j->w;
    out->h = j->h;
    for (int i = 0; i < j->parts; i++) to_plane(j, &j->part[i]);
    for (int y = 0; y < j->h; y++) {
        u32 *to = out->pixels + (usize)y * j->w;
        const u8 *row[3] = {0};
        for (int i = 0; i < j->parts; i++) row[i] = j->part[i].plane + (usize)(y * j->part[i].down / j->most_down) * j->part[i].blocks_w * 8;
        for (int x = 0; x < j->w; x++) {
            int l = row[0][x * j->part[0].across / j->most_across];
            if (j->parts == 1) { to[x] = 0xFF000000 | l * 0x10101; continue; }
            int a = row[1][x * j->part[1].across / j->most_across], b = row[2][x * j->part[2].across / j->most_across];
            if (j->adobe_rgb) { to[x] = 0xFF000000 | l << 16 | a << 8 | b; continue; }
            a -= 128;
            b -= 128;
            int r = l + ((b * 91881 + 32768) >> 16), g = l - ((a * 22554 + b * 46802 + 32768) >> 16), blue = l + ((a * 116130 + 32768) >> 16);
            to[x] = 0xFF000000 | CLAMP(r, 0, 255) << 16 | CLAMP(g, 0, 255) << 8 | CLAMP(blue, 0, 255);
        }
    }
    return true;
}

bool jpeg_decode(const u8 *d, int len, picture_t *out) {
    jpeg_t *j = kcalloc(sizeof *j);
    j->d = d;
    j->len = len;
    j->at = 2;
    bool ok = true, any = false;
    while (ok && j->at + 4 <= len) {
        if (d[j->at] != 0xFF) { j->at++; continue; }
        int kind = d[j->at + 1];
        if (kind == 0xFF) { j->at++; continue; }
        if (kind == 0 || (kind >= 0xD0 && kind <= 0xD8) || kind == 1) { j->at += 2; continue; }
        if (kind == 0xD9) break;
        int n = (d[j->at + 2] << 8 | d[j->at + 3]) - 2;
        const u8 *s = d + j->at + 4;
        if (n < 0 || j->at + 4 + n > len) break;
        j->at += 4 + n;
        if (kind == 0xDB || kind == 0xC4) ok = read_tables(j, s, n, kind == 0xC4);
        else if (kind == 0xC0 || kind == 0xC1 || kind == 0xC2) { j->progressive = kind == 0xC2; ok = read_frame(j, s, n); }
        else if (kind > 0xC2 && kind < 0xD0 && kind != 0xC8 && kind != 0xCC) ok = false;
        else if (kind == 0xDD && n >= 2) j->restart = s[0] << 8 | s[1];
        else if (kind == 0xEE && n >= 12 && !memcmp(s, "Adobe", 5)) j->adobe_rgb = s[11] == 0;
        else if (kind == 0xDA) { ok = j->parts && read_scan(j, s, n); any |= ok; }
    }
    ok = any && to_pixels(j, out);
    for (int i = 0; i < 3; i++) { kfree(j->part[i].data); kfree(j->part[i].plane); }
    kfree(j);
    return ok;
}
