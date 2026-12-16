#include "gamma.h"

#define MAX_BITS 15
#define LITERALS 288
#define DISTANCES 30

typedef struct {
    const u8 *in;
    int inlen, inpos;
    u32 bits;
    int nbits;
    u8 *out;
    int outlen, outcap, limit;
    bool bad;
} flate_t;
typedef struct { u16 count[MAX_BITS + 1], symbol[LITERALS]; } huff_t;

static u32 take(flate_t *f, int n) {
    while (f->nbits < n) {
        if (f->inpos >= f->inlen) { f->bad = true; return 0; }
        f->bits |= (u32)f->in[f->inpos++] << f->nbits;
        f->nbits += 8;
    }
    u32 v = f->bits & ((1u << n) - 1);
    f->bits >>= n;
    f->nbits -= n;
    return v;
}

static bool put(flate_t *f, u8 c) {
    if (f->outlen == f->outcap) {
        int cap = MIN(MAX(f->outcap * 2, 65536), f->limit);
        u8 *bigger = cap > f->outcap ? krealloc_try(f->out, (usize)cap + 1) : NULL;
        if (!bigger) { f->bad = true; return false; }
        f->out = bigger;
        f->outcap = cap;
    }
    f->out[f->outlen++] = c;
    return true;
}

static bool build_table(huff_t *h, const u8 *length, int n) {
    memset(h->count, 0, sizeof h->count);
    for (int i = 0; i < n; i++) h->count[length[i]]++;
    h->count[0] = 0;
    int left = 1;
    for (int b = 1; b <= MAX_BITS; b++) {
        left = left * 2 - h->count[b];
        if (left < 0) return false;
    }
    u16 at[MAX_BITS + 1];
    at[1] = 0;
    for (int b = 1; b < MAX_BITS; b++) at[b + 1] = at[b] + h->count[b];
    for (int i = 0; i < n; i++) if (length[i]) h->symbol[at[length[i]]++] = i;
    return true;
}

static int symbol(flate_t *f, const huff_t *h) {
    int code = 0, first = 0, index = 0;
    for (int b = 1; b <= MAX_BITS; b++) {
        code |= take(f, 1);
        if (f->bad) return -1;
        int count = h->count[b];
        if (code - count < first) return h->symbol[index + code - first];
        index += count;
        first = (first + count) << 1;
        code <<= 1;
    }
    f->bad = true;
    return -1;
}

static void compressed_block(flate_t *f, const huff_t *lit, const huff_t *dist) {
    static const u16 len_base[29] = {3, 4, 5, 6, 7, 8, 9, 10, 11, 13, 15, 17, 19, 23, 27, 31, 35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258};
    static const u8 len_extra[29] = {0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2, 3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0};
    static const u16 dist_base[30] = {1, 2, 3, 4, 5, 7, 9, 13, 17, 25, 33, 49, 65, 97, 129, 193, 257, 385, 513, 769, 1025, 1537, 2049, 3073, 4097, 6145, 8193, 12289, 16385, 24577};
    static const u8 dist_extra[30] = {0, 0, 0, 0, 1, 1, 2, 2, 3, 3, 4, 4, 5, 5, 6, 6, 7, 7, 8, 8, 9, 9, 10, 10, 11, 11, 12, 12, 13, 13};
    for (;;) {
        int s = symbol(f, lit);
        if (s < 0 || s == 256) return;
        if (s < 256) {
            if (!put(f, s)) return;
            continue;
        }
        s -= 257;
        if (s >= 29) { f->bad = true; return; }
        int len = len_base[s] + take(f, len_extra[s]);
        int d = symbol(f, dist);
        if (d < 0 || d >= DISTANCES) { f->bad = true; return; }
        int back = dist_base[d] + take(f, dist_extra[d]);
        if (f->bad || back > f->outlen) { f->bad = true; return; }
        while (len--) if (!put(f, f->out[f->outlen - back])) return;
    }
}

static void stored_block(flate_t *f) {
    f->bits = 0;
    f->nbits = 0;
    if (f->inlen - f->inpos < 4) { f->bad = true; return; }
    const u8 *h = f->in + f->inpos;
    int len = h[0] | h[1] << 8, check = h[2] | h[3] << 8;
    f->inpos += 4;
    if (len != (~check & 0xFFFF) || len > f->inlen - f->inpos) { f->bad = true; return; }
    while (len--) if (!put(f, f->in[f->inpos++])) return;
}

static bool read_tables(flate_t *f, huff_t *lit, huff_t *dist) {
    static const u8 order[19] = {16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15};
    u8 length[LITERALS + 32] = {0};
    int nlit = take(f, 5) + 257;
    int ndist = take(f, 5) + 1;
    int ncode = take(f, 4) + 4;
    if (f->bad || nlit > 286 || ndist > DISTANCES) return false;
    for (int i = 0; i < ncode; i++) length[order[i]] = take(f, 3);
    if (!build_table(lit, length, 19)) return false;
    memset(length, 0, sizeof length);
    for (int i = 0; i < nlit + ndist;) {
        int s = symbol(f, lit);
        if (s < 0) return false;
        if (s < 16) { length[i++] = s; continue; }
        int prev = 0, n;
        if (s == 16) {
            if (!i) return false;
            prev = length[i - 1];
            n = 3 + take(f, 2);
        }
        else n = s == 17 ? 3 + take(f, 3) : 11 + take(f, 7);
        if (i + n > nlit + ndist) return false;
        while (n--) length[i++] = prev;
    }
    return length[256] && build_table(lit, length, nlit) && build_table(dist, length + nlit, ndist);
}

static void fixed_tables(huff_t *lit, huff_t *dist) {
    u8 length[LITERALS];
    for (int i = 0; i < LITERALS; i++) length[i] = i < 144 ? 8 : i < 256 ? 9 : i < 280 ? 7 : 8;
    build_table(lit, length, LITERALS);
    memset(length, 5, DISTANCES);
    build_table(dist, length, DISTANCES);
}

u8 *inflate_raw(const u8 *in, int inlen, int limit, int *outlen) {
    flate_t f = {.in = in, .inlen = inlen, .limit = limit};
    huff_t *tables = kmalloc_try(sizeof(huff_t) * 2);
    if (!tables) return NULL;
    bool last = false;
    while (!last && !f.bad) {
        last = take(&f, 1);
        int type = take(&f, 2);
        if (f.bad) break;
        if (type == 0) { stored_block(&f); continue; }
        if (type == 1) fixed_tables(&tables[0], &tables[1]);
        else if (type != 2 || !read_tables(&f, &tables[0], &tables[1])) { f.bad = true; break; }
        compressed_block(&f, &tables[0], &tables[1]);
    }
    kfree(tables);
    if (!f.bad && !f.out) f.out = kmalloc_try(1);
    if (f.bad || !f.out) { kfree(f.out); return NULL; }
    f.out[f.outlen] = 0;
    *outlen = f.outlen;
    return f.out;
}

u8 *inflate_zlib(const u8 *in, int inlen, int limit, int *outlen) {
    if (inlen < 6 || (in[0] & 15) != 8 || (in[0] << 8 | in[1]) % 31 || (in[1] & 0x20)) return NULL;
    return inflate_raw(in + 2, inlen - 2, limit, outlen);
}

u8 *inflate_gzip(const u8 *in, int inlen, int limit, int *outlen) {
    enum { HAS_SUM = 2, HAS_EXTRA = 4, HAS_NAME = 8, HAS_COMMENT = 16 };
    if (inlen < 18 || in[0] != 0x1F || in[1] != 0x8B || in[2] != 8) return NULL;
    int flags = in[3], o = 10;
    if (flags & HAS_EXTRA) o += 2 + (in[o] | in[o + 1] << 8);
    for (int part = HAS_NAME; part <= HAS_COMMENT; part *= 2) {
        if (!(flags & part)) continue;
        while (o < inlen && in[o]) o++;
        o++;
    }
    if (flags & HAS_SUM) o += 2;
    return o < inlen ? inflate_raw(in + o, inlen - o, limit, outlen) : NULL;
}
