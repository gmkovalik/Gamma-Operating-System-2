#include "crypto.h"

static u32 rd32(const u8 *p) { return (u32)p[0] << 24 | (u32)p[1] << 16 | (u32)p[2] << 8 | p[3]; }
static void wr32(u8 *p, u32 v) { p[0] = v >> 24; p[1] = v >> 16; p[2] = v >> 8; p[3] = v; }
static u64 rd64(const u8 *p) { return (u64)rd32(p) << 32 | rd32(p + 4); }
static void wr64(u8 *p, u64 v) { wr32(p, (u32)(v >> 32)); wr32(p + 4, (u32)v); }
static u32 ror32(u32 x, int n) { return (x >> n) | (x << (32 - n)); }
static u64 ror64(u64 x, int n) { return (x >> n) | (x << (64 - n)); }

static const u64 K512[80] = {
    0x428a2f98d728ae22ULL, 0x7137449123ef65cdULL, 0xb5c0fbcfec4d3b2fULL, 0xe9b5dba58189dbbcULL, 0x3956c25bf348b538ULL,
    0x59f111f1b605d019ULL, 0x923f82a4af194f9bULL, 0xab1c5ed5da6d8118ULL, 0xd807aa98a3030242ULL, 0x12835b0145706fbeULL,
    0x243185be4ee4b28cULL, 0x550c7dc3d5ffb4e2ULL, 0x72be5d74f27b896fULL, 0x80deb1fe3b1696b1ULL, 0x9bdc06a725c71235ULL,
    0xc19bf174cf692694ULL, 0xe49b69c19ef14ad2ULL, 0xefbe4786384f25e3ULL, 0x0fc19dc68b8cd5b5ULL, 0x240ca1cc77ac9c65ULL,
    0x2de92c6f592b0275ULL, 0x4a7484aa6ea6e483ULL, 0x5cb0a9dcbd41fbd4ULL, 0x76f988da831153b5ULL, 0x983e5152ee66dfabULL,
    0xa831c66d2db43210ULL, 0xb00327c898fb213fULL, 0xbf597fc7beef0ee4ULL, 0xc6e00bf33da88fc2ULL, 0xd5a79147930aa725ULL,
    0x06ca6351e003826fULL, 0x142929670a0e6e70ULL, 0x27b70a8546d22ffcULL, 0x2e1b21385c26c926ULL, 0x4d2c6dfc5ac42aedULL,
    0x53380d139d95b3dfULL, 0x650a73548baf63deULL, 0x766a0abb3c77b2a8ULL, 0x81c2c92e47edaee6ULL, 0x92722c851482353bULL,
    0xa2bfe8a14cf10364ULL, 0xa81a664bbc423001ULL, 0xc24b8b70d0f89791ULL, 0xc76c51a30654be30ULL, 0xd192e819d6ef5218ULL,
    0xd69906245565a910ULL, 0xf40e35855771202aULL, 0x106aa07032bbd1b8ULL, 0x19a4c116b8d2d0c8ULL, 0x1e376c085141ab53ULL,
    0x2748774cdf8eeb99ULL, 0x34b0bcb5e19b48a8ULL, 0x391c0cb3c5c95a63ULL, 0x4ed8aa4ae3418acbULL, 0x5b9cca4f7763e373ULL,
    0x682e6ff3d6b2b8a3ULL, 0x748f82ee5defb2fcULL, 0x78a5636f43172f60ULL, 0x84c87814a1f0ab72ULL, 0x8cc702081a6439ecULL,
    0x90befffa23631e28ULL, 0xa4506cebde82bde9ULL, 0xbef9a3f7b2c67915ULL, 0xc67178f2e372532bULL, 0xca273eceea26619cULL,
    0xd186b8c721c0c207ULL, 0xeada7dd6cde0eb1eULL, 0xf57d4f7fee6ed178ULL, 0x06f067aa72176fbaULL, 0x0a637dc5a2c898a6ULL,
    0x113f9804bef90daeULL, 0x1b710b35131c471bULL, 0x28db77f523047d84ULL, 0x32caab7b40c72493ULL, 0x3c9ebe0a15c9bebcULL,
    0x431d67c49c100d4cULL, 0x4cc5d4becb3e42b6ULL, 0x597f299cfc657e2aULL, 0x5fcb6fab3ad6faecULL, 0x6c44198c4a475817ULL};
static const u64 IV512[8] = {0x6a09e667f3bcc908ULL, 0xbb67ae8584caa73bULL, 0x3c6ef372fe94f82bULL, 0xa54ff53a5f1d36f1ULL,
                             0x510e527fade682d1ULL, 0x9b05688c2b3e6c1fULL, 0x1f83d9abfb41bd6bULL, 0x5be0cd19137e2179ULL};
static const u64 IV384[8] = {0xcbbb9d5dc1059ed8ULL, 0x629a292a367cd507ULL, 0x9159015a3070dd17ULL, 0x152fecd8f70e5939ULL,
                             0x67332667ffc00b31ULL, 0x8eb44a8768581511ULL, 0xdb0c2e0d64f98fa7ULL, 0x47b5481dbefa4fa4ULL};

static void sha256_block(sha256_t *c, const u8 *p) {
    u32 w[64], s[8];
    for (int i = 0; i < 16; i++) w[i] = rd32(p + i * 4);
    for (int i = 16; i < 64; i++) {
        u32 s0 = ror32(w[i - 15], 7) ^ ror32(w[i - 15], 18) ^ (w[i - 15] >> 3);
        u32 s1 = ror32(w[i - 2], 17) ^ ror32(w[i - 2], 19) ^ (w[i - 2] >> 10);
        w[i] = w[i - 16] + s0 + w[i - 7] + s1;
    }
    for (int i = 0; i < 8; i++) s[i] = c->h[i];
    for (int i = 0; i < 64; i++) {
        u32 S1 = ror32(s[4], 6) ^ ror32(s[4], 11) ^ ror32(s[4], 25);
        u32 ch = (s[4] & s[5]) ^ (~s[4] & s[6]);
        u32 t1 = s[7] + S1 + ch + (u32)(K512[i] >> 32) + w[i];
        u32 S0 = ror32(s[0], 2) ^ ror32(s[0], 13) ^ ror32(s[0], 22);
        u32 mj = (s[0] & s[1]) ^ (s[0] & s[2]) ^ (s[1] & s[2]);
        u32 t2 = S0 + mj;
        s[7] = s[6]; s[6] = s[5]; s[5] = s[4]; s[4] = s[3] + t1;
        s[3] = s[2]; s[2] = s[1]; s[1] = s[0]; s[0] = t1 + t2;
    }
    for (int i = 0; i < 8; i++) c->h[i] += s[i];
}
void sha256_init(sha256_t *c) { for (int i = 0; i < 8; i++) c->h[i] = (u32)(IV512[i] >> 32); c->len = 0; c->n = 0; }
void sha256_update(sha256_t *c, const void *d, usize n) {
    const u8 *p = d;
    c->len += n;
    while (n) {
        int k = (int)MIN(n, (usize)(64 - c->n));
        memcpy(c->buf + c->n, p, k);
        c->n += k; p += k; n -= k;
        if (c->n == 64) { sha256_block(c, c->buf); c->n = 0; }
    }
}
void sha256_final(sha256_t *c, u8 *out) {
    u64 bits = c->len * 8;
    u8 pad = 0x80, z = 0;
    sha256_update(c, &pad, 1);
    while (c->n != 56) sha256_update(c, &z, 1);
    u8 l[8];
    wr64(l, bits);
    sha256_update(c, l, 8);
    for (int i = 0; i < 8; i++) wr32(out + i * 4, c->h[i]);
}
void sha256(const void *d, usize n, u8 *out) { sha256_t c; sha256_init(&c); sha256_update(&c, d, n); sha256_final(&c, out); }

static void sha512_block(sha512_t *c, const u8 *p) {
    u64 w[80], s[8];
    for (int i = 0; i < 16; i++) w[i] = rd64(p + i * 8);
    for (int i = 16; i < 80; i++) {
        u64 s0 = ror64(w[i - 15], 1) ^ ror64(w[i - 15], 8) ^ (w[i - 15] >> 7);
        u64 s1 = ror64(w[i - 2], 19) ^ ror64(w[i - 2], 61) ^ (w[i - 2] >> 6);
        w[i] = w[i - 16] + s0 + w[i - 7] + s1;
    }
    for (int i = 0; i < 8; i++) s[i] = c->h[i];
    for (int i = 0; i < 80; i++) {
        u64 S1 = ror64(s[4], 14) ^ ror64(s[4], 18) ^ ror64(s[4], 41);
        u64 ch = (s[4] & s[5]) ^ (~s[4] & s[6]);
        u64 t1 = s[7] + S1 + ch + K512[i] + w[i];
        u64 S0 = ror64(s[0], 28) ^ ror64(s[0], 34) ^ ror64(s[0], 39);
        u64 mj = (s[0] & s[1]) ^ (s[0] & s[2]) ^ (s[1] & s[2]);
        u64 t2 = S0 + mj;
        s[7] = s[6]; s[6] = s[5]; s[5] = s[4]; s[4] = s[3] + t1;
        s[3] = s[2]; s[2] = s[1]; s[1] = s[0]; s[0] = t1 + t2;
    }
    for (int i = 0; i < 8; i++) c->h[i] += s[i];
}
void sha512_init(sha512_t *c, int outlen) {
    for (int i = 0; i < 8; i++) c->h[i] = outlen == 48 ? IV384[i] : IV512[i];
    c->len = 0; c->n = 0; c->out = outlen;
}
void sha512_update(sha512_t *c, const void *d, usize n) {
    const u8 *p = d;
    c->len += n;
    while (n) {
        int k = (int)MIN(n, (usize)(128 - c->n));
        memcpy(c->buf + c->n, p, k);
        c->n += k; p += k; n -= k;
        if (c->n == 128) { sha512_block(c, c->buf); c->n = 0; }
    }
}
void sha512_final(sha512_t *c, u8 *out) {
    u64 bits = c->len * 8;
    u8 pad = 0x80, z = 0;
    sha512_update(c, &pad, 1);
    while (c->n != 112) sha512_update(c, &z, 1);
    u8 l[16] = {0};
    wr64(l + 8, bits);
    sha512_update(c, l, 16);
    u8 full[64];
    for (int i = 0; i < 8; i++) wr64(full + i * 8, c->h[i]);
    memcpy(out, full, c->out);
}
void hash_any(int alg, const void *d, usize n, u8 *out) {
    if (alg == 256) { sha256(d, n, out); return; }
    sha512_t c;
    sha512_init(&c, alg == 384 ? 48 : 64);
    sha512_update(&c, d, n);
    sha512_final(&c, out);
}

void hmac_sha256(const u8 *key, usize kl, const void *d, usize n, u8 *out) {
    u8 k[64] = {0}, ip[64], op[64], inner[32];
    if (kl > 64) sha256(key, kl, k); else memcpy(k, key, kl);
    for (int i = 0; i < 64; i++) { ip[i] = k[i] ^ 0x36; op[i] = k[i] ^ 0x5c; }
    sha256_t c;
    sha256_init(&c); sha256_update(&c, ip, 64); sha256_update(&c, d, n); sha256_final(&c, inner);
    sha256_init(&c); sha256_update(&c, op, 64); sha256_update(&c, inner, 32); sha256_final(&c, out);
}
void hkdf_extract(const u8 *salt, usize sl, const u8 *ikm, usize il, u8 *prk) {
    u8 zero[32] = {0};
    if (!sl) { salt = zero; sl = 32; }
    hmac_sha256(salt, sl, ikm, il, prk);
}
void hkdf_expand_label(const u8 *secret, const char *label, const u8 *ctx, usize cl, u8 *out, usize ol) {
    u8 info[300];
    usize ll = strlen(label), n = 0;
    info[n++] = (u8)(ol >> 8); info[n++] = (u8)ol;
    info[n++] = (u8)(6 + ll);
    memcpy(info + n, "tls13 ", 6); n += 6;
    memcpy(info + n, label, ll); n += ll;
    info[n++] = (u8)cl;
    if (cl) memcpy(info + n, ctx, cl);
    n += cl;
    u8 t[32 + 300 + 1], block[32];
    usize done = 0, tl = 0;
    for (u8 i = 1; done < ol; i++) {
        memcpy(t + tl, info, n);
        t[tl + n] = i;
        hmac_sha256(secret, 32, t, tl + n + 1, block);
        usize k = MIN((usize)32, ol - done);
        memcpy(out + done, block, k);
        done += k;
        memcpy(t, block, 32);
        tl = 32;
    }
}

static u8 sbox[256];
static bool sbox_ready;
static u8 rotl8(u8 x, int s) { return (u8)((x << s) | (x >> (8 - s))); }
static void make_sbox(void) {
    u8 p = 1, q = 1;
    do {
        p = p ^ (u8)(p << 1) ^ (p & 0x80 ? 0x1B : 0);
        q ^= q << 1; q ^= q << 2; q ^= q << 4;
        if (q & 0x80) q ^= 0x09;
        sbox[p] = (q ^ rotl8(q, 1) ^ rotl8(q, 2) ^ rotl8(q, 3) ^ rotl8(q, 4)) ^ 0x63;
    } while (p != 1);
    sbox[0] = 0x63;
    sbox_ready = true;
}
static u8 xt(u8 x) { return (u8)((x << 1) ^ (x & 0x80 ? 0x1B : 0)); }

void aes_encrypt_block(const aesgcm_t *g, const u8 *in, u8 *out) {
    const u8 *rk = (const u8 *)g->rk;
    u8 s[16], t[16];
    for (int i = 0; i < 16; i++) s[i] = in[i] ^ rk[i];
    for (int r = 1; r <= g->rounds; r++) {
        for (int i = 0; i < 16; i++) s[i] = sbox[s[i]];
        for (int c = 0; c < 4; c++) for (int row = 0; row < 4; row++) t[c * 4 + row] = s[((c + row) % 4) * 4 + row];
        if (r != g->rounds) {
            for (int c = 0; c < 4; c++) {
                u8 *a = t + c * 4, a0 = a[0], a1 = a[1], a2 = a[2], a3 = a[3], all = a0 ^ a1 ^ a2 ^ a3;
                a[0] ^= all ^ xt(a0 ^ a1); a[1] ^= all ^ xt(a1 ^ a2); a[2] ^= all ^ xt(a2 ^ a3); a[3] ^= all ^ xt(a3 ^ a0);
            }
        }
        for (int i = 0; i < 16; i++) s[i] = t[i] ^ rk[r * 16 + i];
    }
    memcpy(out, s, 16);
}

void aesgcm_init(aesgcm_t *g, const u8 *key, int keylen) {
    if (!sbox_ready) make_sbox();
    int nk = keylen / 4;
    g->rounds = nk + 6;
    u8 *w = (u8 *)g->rk;
    memcpy(w, key, keylen);
    u8 rcon = 1;
    for (int i = nk; i < 4 * (g->rounds + 1); i++) {
        u8 t[4];
        memcpy(t, w + (i - 1) * 4, 4);
        if (i % nk == 0) {
            u8 x = t[0];
            t[0] = sbox[t[1]] ^ rcon; t[1] = sbox[t[2]]; t[2] = sbox[t[3]]; t[3] = sbox[x];
            rcon = xt(rcon);
        } else if (nk > 6 && i % nk == 4) {
            for (int k = 0; k < 4; k++) t[k] = sbox[t[k]];
        }
        for (int k = 0; k < 4; k++) w[i * 4 + k] = w[(i - nk) * 4 + k] ^ t[k];
    }
    u8 z[16] = {0};
    aes_encrypt_block(g, z, g->h);
}

static void gmul(u8 *x, const u8 *h) {
    u64 zh = 0, zl = 0, vh = rd64(h), vl = rd64(h + 8);
    for (int i = 0; i < 128; i++) {
        if (x[i / 8] & (0x80 >> (i % 8))) { zh ^= vh; zl ^= vl; }
        bool lsb = vl & 1;
        vl = (vl >> 1) | (vh << 63);
        vh >>= 1;
        if (lsb) vh ^= 0xE100000000000000ULL;
    }
    wr64(x, zh); wr64(x + 8, zl);
}
static void ghash(const u8 *h, const u8 *aad, usize al, const u8 *c, usize cl, u8 *out) {
    u8 y[16] = {0};
    for (usize i = 0; i < al; i += 16) { for (usize k = 0; k < 16 && i + k < al; k++) y[k] ^= aad[i + k]; gmul(y, h); }
    for (usize i = 0; i < cl; i += 16) { for (usize k = 0; k < 16 && i + k < cl; k++) y[k] ^= c[i + k]; gmul(y, h); }
    u8 lens[16];
    wr64(lens, (u64)al * 8); wr64(lens + 8, (u64)cl * 8);
    for (int k = 0; k < 16; k++) y[k] ^= lens[k];
    gmul(y, h);
    memcpy(out, y, 16);
}
static void gctr(const aesgcm_t *g, const u8 *j0, const u8 *in, usize n, u8 *out) {
    u8 ctr[16], ks[16];
    memcpy(ctr, j0, 16);
    for (usize i = 0; i < n; i += 16) {
        u32 c = rd32(ctr + 12) + 1;
        wr32(ctr + 12, c);
        aes_encrypt_block(g, ctr, ks);
        for (usize k = 0; k < 16 && i + k < n; k++) out[i + k] = in[i + k] ^ ks[k];
    }
}
void aesgcm_seal(const aesgcm_t *g, const u8 *iv, const u8 *aad, usize al, const u8 *pt, usize n, u8 *ct, u8 *tag) {
    u8 j0[16], s[16], ek[16];
    memcpy(j0, iv, 12); wr32(j0 + 12, 1);
    gctr(g, j0, pt, n, ct);
    ghash(g->h, aad, al, ct, n, s);
    aes_encrypt_block(g, j0, ek);
    for (int i = 0; i < 16; i++) tag[i] = s[i] ^ ek[i];
}
bool aesgcm_open(const aesgcm_t *g, const u8 *iv, const u8 *aad, usize al, const u8 *ct, usize n, const u8 *tag, u8 *pt) {
    u8 j0[16], s[16], ek[16], diff = 0;
    memcpy(j0, iv, 12); wr32(j0 + 12, 1);
    ghash(g->h, aad, al, ct, n, s);
    aes_encrypt_block(g, j0, ek);
    for (int i = 0; i < 16; i++) diff |= (u8)(s[i] ^ ek[i] ^ tag[i]);
    if (diff) return false;
    gctr(g, j0, ct, n, pt);
    return true;
}

typedef i64 gf[16];
static const gf C121665 = {0xDB41, 1};
static void car(gf o) {
    for (int i = 0; i < 16; i++) {
        o[i] += (i64)1 << 16;
        i64 c = o[i] >> 16;
        o[(i + 1) * (i < 15)] += c - 1 + 37 * (c - 1) * (i == 15);
        o[i] -= c * ((i64)1 << 16);
    }
}
static void sel(gf p, gf q, int b) {
    i64 c = ~(i64)(b - 1);
    for (int i = 0; i < 16; i++) { i64 t = c & (p[i] ^ q[i]); p[i] ^= t; q[i] ^= t; }
}
static void pack(u8 *o, const gf n) {
    gf m, t;
    for (int i = 0; i < 16; i++) t[i] = n[i];
    car(t); car(t); car(t);
    for (int j = 0; j < 2; j++) {
        m[0] = t[0] - 0xffed;
        for (int i = 1; i < 15; i++) { m[i] = t[i] - 0xffff - ((m[i - 1] >> 16) & 1); m[i - 1] &= 0xffff; }
        m[15] = t[15] - 0x7fff - ((m[14] >> 16) & 1);
        int b = (int)((m[15] >> 16) & 1);
        m[14] &= 0xffff;
        sel(t, m, 1 - b);
    }
    for (int i = 0; i < 16; i++) { o[2 * i] = (u8)(t[i] & 0xff); o[2 * i + 1] = (u8)(t[i] >> 8); }
}
static void unpack(gf o, const u8 *n) {
    for (int i = 0; i < 16; i++) o[i] = n[2 * i] + ((i64)n[2 * i + 1] << 8);
    o[15] &= 0x7fff;
}
static void fA(gf o, const gf a, const gf b) { for (int i = 0; i < 16; i++) o[i] = a[i] + b[i]; }
static void fZ(gf o, const gf a, const gf b) { for (int i = 0; i < 16; i++) o[i] = a[i] - b[i]; }
static void fM(gf o, const gf a, const gf b) {
    i64 t[31];
    for (int i = 0; i < 31; i++) t[i] = 0;
    for (int i = 0; i < 16; i++) for (int j = 0; j < 16; j++) t[i + j] += a[i] * b[j];
    for (int i = 0; i < 15; i++) t[i] += 38 * t[i + 16];
    for (int i = 0; i < 16; i++) o[i] = t[i];
    car(o); car(o);
}
static void fS(gf o, const gf a) { fM(o, a, a); }
static void finv25519(gf o, const gf in) {
    gf c;
    for (int a = 0; a < 16; a++) c[a] = in[a];
    for (int a = 253; a >= 0; a--) { fS(c, c); if (a != 2 && a != 4) fM(c, c, in); }
    for (int a = 0; a < 16; a++) o[a] = c[a];
}
void x25519(u8 *q, const u8 *n, const u8 *p) {
    u8 z[32];
    i64 x[80];
    gf a, b, c, d, e, f;
    for (int i = 0; i < 31; i++) z[i] = n[i];
    z[31] = (n[31] & 127) | 64;
    z[0] &= 248;
    unpack(x, p);
    for (int i = 0; i < 16; i++) { b[i] = x[i]; d[i] = a[i] = c[i] = 0; }
    a[0] = d[0] = 1;
    for (int i = 254; i >= 0; --i) {
        int r = (z[i >> 3] >> (i & 7)) & 1;
        sel(a, b, r); sel(c, d, r);
        fA(e, a, c); fZ(a, a, c); fA(c, b, d); fZ(b, b, d);
        fS(d, e); fS(f, a); fM(a, c, a); fM(c, b, e);
        fA(e, a, c); fZ(a, a, c); fS(b, a); fZ(c, d, f);
        fM(a, c, C121665); fA(a, a, d); fM(c, c, a); fM(a, d, f);
        fM(d, b, x); fS(b, e);
        sel(a, b, r); sel(c, d, r);
    }
    for (int i = 0; i < 16; i++) { x[i + 16] = a[i]; x[i + 32] = c[i]; x[i + 48] = b[i]; x[i + 64] = d[i]; }
    finv25519(x + 32, x + 32);
    fM(x + 16, x + 16, x + 32);
    pack(q, x + 16);
}
void x25519_base(u8 *out, const u8 *scalar) { static const u8 nine[32] = {9}; x25519(out, scalar, nine); }

#define BN 136
typedef struct { u32 m[BN], rr[BN], one[BN]; int n; u32 minv; } mont_t;

static void bn_from(u32 *r, int n, const u8 *b, usize bl) {
    memset(r, 0, n * 4);
    for (usize i = 0; i < bl && i < (usize)n * 4; i++) r[i / 4] |= (u32)b[bl - 1 - i] << (8 * (i % 4));
}
static void bn_to(u8 *b, usize bl, const u32 *r, int n) {
    for (usize i = 0; i < bl; i++) b[bl - 1 - i] = i < (usize)n * 4 ? (u8)(r[i / 4] >> (8 * (i % 4))) : 0;
}
static int bn_cmp(const u32 *a, const u32 *b, int n) {
    for (int i = n - 1; i >= 0; i--) if (a[i] != b[i]) return a[i] < b[i] ? -1 : 1;
    return 0;
}
static u32 bn_sub(u32 *r, const u32 *a, const u32 *b, int n) {
    u64 borrow = 0;
    for (int i = 0; i < n; i++) { u64 d = (u64)a[i] - b[i] - borrow; r[i] = (u32)d; borrow = (d >> 63) & 1; }
    return (u32)borrow;
}
static u32 bn_add(u32 *r, const u32 *a, const u32 *b, int n) {
    u64 c = 0;
    for (int i = 0; i < n; i++) { c += (u64)a[i] + b[i]; r[i] = (u32)c; c >>= 32; }
    return (u32)c;
}
static bool bn_zero(const u32 *a, int n) { for (int i = 0; i < n; i++) if (a[i]) return false; return true; }

static void mont_mul(const mont_t *M, u32 *out, const u32 *a, const u32 *b) {
    int n = M->n;
    u32 t[BN + 2];
    memset(t, 0, sizeof(u32) * (n + 2));
    for (int i = 0; i < n; i++) {
        u64 c = 0;
        for (int j = 0; j < n; j++) { c = (u64)t[j] + (u64)a[j] * b[i] + c; t[j] = (u32)c; c >>= 32; }
        u64 c2 = (u64)t[n] + c;
        t[n] = (u32)c2;
        t[n + 1] = (u32)(c2 >> 32);
        u32 mm = t[0] * M->minv;
        c = ((u64)t[0] + (u64)mm * M->m[0]) >> 32;
        for (int j = 1; j < n; j++) { c = (u64)t[j] + (u64)mm * M->m[j] + c; t[j - 1] = (u32)c; c >>= 32; }
        c2 = (u64)t[n] + c;
        t[n - 1] = (u32)c2;
        t[n] = t[n + 1] + (u32)(c2 >> 32);
    }
    if (t[n] || bn_cmp(t, M->m, n) >= 0) bn_sub(t, t, M->m, n);
    memcpy(out, t, n * 4);
}
static void mont_init(mont_t *M, const u8 *mod, usize ml) {
    int n = (int)((ml + 3) / 4);
    M->n = n;
    bn_from(M->m, n, mod, ml);
    u32 inv = 1, m0 = M->m[0];
    for (int i = 0; i < 5; i++) inv *= 2 - m0 * inv;
    M->minv = (u32)-inv;
    u32 r[BN];
    memset(r, 0, sizeof(u32) * n);
    r[0] = 1;
    for (int i = 0; i < 64 * n; i++) {
        u32 c = bn_add(r, r, r, n);
        if (c || bn_cmp(r, M->m, n) >= 0) bn_sub(r, r, M->m, n);
    }
    memcpy(M->rr, r, n * 4);
    u32 one[BN] = {0};
    one[0] = 1;
    mont_mul(M, M->one, one, M->rr);
}
static void to_mont(const mont_t *M, u32 *out, const u32 *a) {
    u32 t[BN];
    memcpy(t, a, M->n * 4);
    while (bn_cmp(t, M->m, M->n) >= 0) bn_sub(t, t, M->m, M->n);
    mont_mul(M, out, t, M->rr);
}
static void from_mont(const mont_t *M, u32 *out, const u32 *a) { u32 one[BN] = {0}; one[0] = 1; mont_mul(M, out, a, one); }
static void mont_pow(const mont_t *M, u32 *out, const u32 *a, const u8 *e, usize el) {
    u32 r[BN];
    memcpy(r, M->one, M->n * 4);
    for (usize i = 0; i < el; i++)
        for (int b = 7; b >= 0; b--) {
            mont_mul(M, r, r, r);
            if ((e[i] >> b) & 1) mont_mul(M, r, r, a);
        }
    memcpy(out, r, M->n * 4);
}

static int hlen(int h) { return h / 8; }
static bool rsa_raw(const u8 *n, usize nl, const u8 *e, usize el, const u8 *sig, usize sl, u8 *em, usize *eml) {
    while (nl && !*n) { n++; nl--; }
    while (sl > nl && !*sig) { sig++; sl--; }
    while (el && !*e) { e++; el--; }
    if (nl < 128 || nl > BN * 4 || sl > nl || !(n[nl - 1] & 1)) return false;
    if (!el || el > 4 || !(e[el - 1] & 1)) return false;
    mont_t *M = kmalloc(sizeof(mont_t));
    mont_init(M, n, nl);
    u32 s[BN], x[BN];
    bn_from(s, M->n, sig, sl);
    if (bn_cmp(s, M->m, M->n) >= 0) { kfree(M); return false; }
    to_mont(M, x, s);
    mont_pow(M, x, x, e, el);
    from_mont(M, s, x);
    bn_to(em, nl, s, M->n);
    *eml = nl;
    kfree(M);
    return true;
}
bool rsa_verify_pkcs1(const u8 *n, usize nl, const u8 *e, usize el, int hash, const u8 *digest, const u8 *sig, usize sl) {
    static const u8 p256[] = {0x30, 0x31, 0x30, 0x0d, 0x06, 0x09, 0x60, 0x86, 0x48, 0x01, 0x65, 0x03, 0x04, 0x02, 0x01, 0x05, 0x00, 0x04, 0x20};
    static const u8 p384[] = {0x30, 0x41, 0x30, 0x0d, 0x06, 0x09, 0x60, 0x86, 0x48, 0x01, 0x65, 0x03, 0x04, 0x02, 0x02, 0x05, 0x00, 0x04, 0x30};
    static const u8 p512[] = {0x30, 0x51, 0x30, 0x0d, 0x06, 0x09, 0x60, 0x86, 0x48, 0x01, 0x65, 0x03, 0x04, 0x02, 0x03, 0x05, 0x00, 0x04, 0x40};
    const u8 *pre = hash == 256 ? p256 : hash == 384 ? p384 : p512;
    u8 em[BN * 4];
    usize k;
    if (!rsa_raw(n, nl, e, el, sig, sl, em, &k)) return false;
    usize hl = hlen(hash), tl = 19 + hl;
    if (k < tl + 11 || em[0] != 0 || em[1] != 1) return false;
    usize ps = k - tl - 3;
    for (usize i = 0; i < ps; i++) if (em[2 + i] != 0xFF) return false;
    if (em[2 + ps] != 0) return false;
    return !memcmp(em + 3 + ps, pre, 19) && !memcmp(em + 3 + ps + 19, digest, hl);
}
static void mgf1(int hash, const u8 *seed, usize sl, u8 *mask, usize ml) {
    u8 buf[64 + 4], h[64];
    memcpy(buf, seed, sl);
    usize hl = hlen(hash);
    for (u32 c = 0, done = 0; done < ml; c++) {
        wr32(buf + sl, c);
        hash_any(hash, buf, sl + 4, h);
        usize k = MIN(hl, ml - done);
        memcpy(mask + done, h, k);
        done += k;
    }
}
bool rsa_verify_pss(const u8 *n, usize nl, const u8 *e, usize el, int hash, const u8 *digest, const u8 *sig, usize sl) {
    while (nl && !*n) { n++; nl--; }
    u8 em[BN * 4];
    usize k;
    if (!rsa_raw(n, nl, e, el, sig, sl, em, &k)) return false;
    int bits = (int)nl * 8;
    for (u8 top = n[0]; !(top & 0x80); top <<= 1) bits--;
    int embits = bits - 1;
    usize emlen = (embits + 7) / 8;
    const u8 *EM = em + (k - emlen);
    if (k > emlen && em[0]) return false;
    usize hl = hlen(hash);
    if (emlen < hl * 2 + 2 || EM[emlen - 1] != 0xBC) return false;
    usize dbl = emlen - hl - 1;
    u8 db[BN * 4];
    mgf1(hash, EM + dbl, hl, db, dbl);
    for (usize i = 0; i < dbl; i++) db[i] ^= EM[i];
    db[0] &= (u8)(0xFF >> (8 * emlen - embits));
    usize i = 0;
    while (i < dbl && !db[i]) i++;
    if (i == dbl || db[i] != 1) return false;
    usize salt = dbl - i - 1;
    u8 mp[8 + 64 + 512], h[64];
    memset(mp, 0, 8);
    memcpy(mp + 8, digest, hl);
    memcpy(mp + 8 + hl, db + i + 1, salt);
    hash_any(hash, mp, 8 + hl + salt, h);
    return !memcmp(h, EM + dbl, hl);
}

typedef struct { u32 x[12], y[12], z[12]; } pt_t;
typedef struct { mont_t P, N; u32 a3[12]; int n; pt_t g; } curve_t;

static const u8 P256_p[] = {0xff,0xff,0xff,0xff,0x00,0x00,0x00,0x01,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff};
static const u8 P256_n[] = {0xff,0xff,0xff,0xff,0x00,0x00,0x00,0x00,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xbc,0xe6,0xfa,0xad,0xa7,0x17,0x9e,0x84,0xf3,0xb9,0xca,0xc2,0xfc,0x63,0x25,0x51};
static const u8 P256_gx[] = {0x6b,0x17,0xd1,0xf2,0xe1,0x2c,0x42,0x47,0xf8,0xbc,0xe6,0xe5,0x63,0xa4,0x40,0xf2,0x77,0x03,0x7d,0x81,0x2d,0xeb,0x33,0xa0,0xf4,0xa1,0x39,0x45,0xd8,0x98,0xc2,0x96};
static const u8 P256_gy[] = {0x4f,0xe3,0x42,0xe2,0xfe,0x1a,0x7f,0x9b,0x8e,0xe7,0xeb,0x4a,0x7c,0x0f,0x9e,0x16,0x2b,0xce,0x33,0x57,0x6b,0x31,0x5e,0xce,0xcb,0xb6,0x40,0x68,0x37,0xbf,0x51,0xf5};
static const u8 P384_p[] = {0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xfe,0xff,0xff,0xff,0xff,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0xff,0xff,0xff,0xff};
static const u8 P384_n[] = {0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xc7,0x63,0x4d,0x81,0xf4,0x37,0x2d,0xdf,0x58,0x1a,0x0d,0xb2,0x48,0xb0,0xa7,0x7a,0xec,0xec,0x19,0x6a,0xcc,0xc5,0x29,0x73};
static const u8 P384_gx[] = {0xaa,0x87,0xca,0x22,0xbe,0x8b,0x05,0x37,0x8e,0xb1,0xc7,0x1e,0xf3,0x20,0xad,0x74,0x6e,0x1d,0x3b,0x62,0x8b,0xa7,0x9b,0x98,0x59,0xf7,0x41,0xe0,0x82,0x54,0x2a,0x38,0x55,0x02,0xf2,0x5d,0xbf,0x55,0x29,0x6c,0x3a,0x54,0x5e,0x38,0x72,0x76,0x0a,0xb7};
static const u8 P384_gy[] = {0x36,0x17,0xde,0x4a,0x96,0x26,0x2c,0x6f,0x5d,0x9e,0x98,0xbf,0x92,0x92,0xdc,0x29,0xf8,0xf4,0x1d,0xbd,0x28,0x9a,0x14,0x7c,0xe9,0xda,0x31,0x13,0xb5,0xf0,0xb8,0xc0,0x0a,0x60,0xb1,0xce,0x1d,0x7e,0x81,0x9d,0x7a,0x43,0x1d,0x7c,0x90,0xea,0x0e,0x5f};

static void fadd(const curve_t *C, u32 *r, const u32 *a, const u32 *b) {
    u32 c = bn_add(r, a, b, C->n);
    if (c || bn_cmp(r, C->P.m, C->n) >= 0) bn_sub(r, r, C->P.m, C->n);
}
static void fsub(const curve_t *C, u32 *r, const u32 *a, const u32 *b) {
    if (bn_sub(r, a, b, C->n)) bn_add(r, r, C->P.m, C->n);
}
#define FM(r, a, b) mont_mul(&C->P, r, a, b)

static void pt_double(const curve_t *C, pt_t *r, const pt_t *p) {
    int n = C->n;
    if (bn_zero(p->z, n)) { *r = *p; return; }
    u32 delta[12], gamma[12], beta[12], alpha[12], t1[12], t2[12], x3[12], y3[12], z3[12];
    FM(delta, p->z, p->z);
    FM(gamma, p->y, p->y);
    FM(beta, p->x, gamma);
    fsub(C, t1, p->x, delta);
    fadd(C, t2, p->x, delta);
    FM(alpha, t1, t2);
    fadd(C, t1, alpha, alpha); fadd(C, alpha, t1, alpha);
    FM(x3, alpha, alpha);
    fadd(C, t1, beta, beta); fadd(C, t1, t1, t1); fadd(C, t2, t1, t1);
    fsub(C, x3, x3, t2);
    fadd(C, z3, p->y, p->z);
    FM(z3, z3, z3);
    fsub(C, z3, z3, gamma);
    fsub(C, z3, z3, delta);
    fsub(C, t1, t1, x3);
    FM(y3, alpha, t1);
    FM(t2, gamma, gamma);
    fadd(C, t2, t2, t2); fadd(C, t2, t2, t2); fadd(C, t2, t2, t2);
    fsub(C, y3, y3, t2);
    memcpy(r->x, x3, n * 4); memcpy(r->y, y3, n * 4); memcpy(r->z, z3, n * 4);
}
static void pt_add(const curve_t *C, pt_t *r, const pt_t *p, const pt_t *q) {
    int n = C->n;
    if (bn_zero(p->z, n)) { *r = *q; return; }
    if (bn_zero(q->z, n)) { *r = *p; return; }
    u32 z1z1[12], z2z2[12], u1[12], u2[12], s1[12], s2[12], h[12], rr[12], hh[12], hhh[12], v[12], t[12];
    FM(z1z1, p->z, p->z);
    FM(z2z2, q->z, q->z);
    FM(u1, p->x, z2z2);
    FM(u2, q->x, z1z1);
    FM(s1, p->y, q->z); FM(s1, s1, z2z2);
    FM(s2, q->y, p->z); FM(s2, s2, z1z1);
    if (!bn_cmp(u1, u2, n)) {
        if (!bn_cmp(s1, s2, n)) { pt_double(C, r, p); return; }
        memset(r, 0, sizeof *r);
        return;
    }
    fsub(C, h, u2, u1);
    fsub(C, rr, s2, s1);
    FM(hh, h, h);
    FM(hhh, hh, h);
    FM(v, u1, hh);
    pt_t o;
    FM(o.x, rr, rr);
    fsub(C, o.x, o.x, hhh);
    fsub(C, o.x, o.x, v);
    fsub(C, o.x, o.x, v);
    fsub(C, t, v, o.x);
    FM(o.y, rr, t);
    FM(t, s1, hhh);
    fsub(C, o.y, o.y, t);
    FM(o.z, p->z, q->z);
    FM(o.z, o.z, h);
    *r = o;
}

static void curve_init(curve_t *C, int which) {
    usize l = which == 256 ? 32 : 48;
    mont_init(&C->P, which == 256 ? P256_p : P384_p, l);
    mont_init(&C->N, which == 256 ? P256_n : P384_n, l);
    C->n = C->P.n;
    u32 t[BN];
    bn_from(t, C->n, which == 256 ? P256_gx : P384_gx, l); to_mont(&C->P, C->g.x, t);
    bn_from(t, C->n, which == 256 ? P256_gy : P384_gy, l); to_mont(&C->P, C->g.y, t);
    memcpy(C->g.z, C->P.one, C->n * 4);
}

bool ecdsa_verify(int curve, const u8 *pub, usize pl, const u8 *digest, usize dl, const u8 *r, usize rl, const u8 *s, usize sl) {
    usize l = curve == 256 ? 32 : curve == 384 ? 48 : 0;
    if (!l || pl != 1 + 2 * l || pub[0] != 4) return false;
    while (rl > l && !*r) { r++; rl--; }
    while (sl > l && !*s) { s++; sl--; }
    if (rl > l || sl > l) return false;
    curve_t *C = kmalloc(sizeof(curve_t));
    curve_init(C, curve);
    int n = C->n;
    bool ok = false;
    u32 R[12], S[12], e[12], w[12], u1[12], u2[12], t[12];
    bn_from(R, n, r, rl);
    bn_from(S, n, s, sl);
    if (bn_zero(R, n) || bn_zero(S, n) || bn_cmp(R, C->N.m, n) >= 0 || bn_cmp(S, C->N.m, n) >= 0) goto done;
    bn_from(e, n, digest, MIN(dl, l));
    {
        u8 nm2[48];
        u32 nn[12];
        memcpy(nn, C->N.m, n * 4);
        u32 two[12] = {2};
        bn_sub(nn, nn, two, n);
        bn_to(nm2, l, nn, n);
        to_mont(&C->N, t, S);
        mont_pow(&C->N, w, t, nm2, l);
        to_mont(&C->N, t, e);
        mont_mul(&C->N, u1, t, w); from_mont(&C->N, u1, u1);
        to_mont(&C->N, t, R);
        mont_mul(&C->N, u2, t, w); from_mont(&C->N, u2, u2);
    }
    {
        pt_t Q, GQ, X;
        bn_from(t, n, pub + 1, l); to_mont(&C->P, Q.x, t);
        bn_from(t, n, pub + 1 + l, l); to_mont(&C->P, Q.y, t);
        memcpy(Q.z, C->P.one, n * 4);
        pt_add(C, &GQ, &C->g, &Q);
        memset(&X, 0, sizeof X);
        for (int i = n * 32 - 1; i >= 0; i--) {
            pt_double(C, &X, &X);
            int b1 = (u1[i / 32] >> (i % 32)) & 1, b2 = (u2[i / 32] >> (i % 32)) & 1;
            if (b1 && b2) pt_add(C, &X, &X, &GQ);
            else if (b1) pt_add(C, &X, &X, &C->g);
            else if (b2) pt_add(C, &X, &X, &Q);
        }
        if (bn_zero(X.z, n)) goto done;
        u8 pm2[48];
        u32 pp[12], two[12] = {2}, zi[12], x[12];
        memcpy(pp, C->P.m, n * 4);
        bn_sub(pp, pp, two, n);
        bn_to(pm2, l, pp, n);
        FM(zi, X.z, X.z);
        mont_pow(&C->P, zi, zi, pm2, l);
        FM(x, X.x, zi);
        from_mont(&C->P, x, x);
        while (bn_cmp(x, C->N.m, n) >= 0) bn_sub(x, x, C->N.m, n);
        ok = !bn_cmp(x, R, n);
    }
done:
    kfree(C);
    return ok;
}

#define RNG_MIX_BYTES 64
static u8 rng_state[32];
static u64 rng_count;
#if !defined(__aarch64__)
static bool has_random(void) {
    u32 a = 1, b, c = 0, d;
    __asm__ volatile("cpuid" : "+a"(a), "=b"(b), "+c"(c), "=d"(d));
    return (c >> 30) & 1;
}
static u32 random_word(void) {
    u32 v = 0;
    u8 ok = 0;
    for (int i = 0; i < 10 && !ok; i++) __asm__ volatile("rdrand %0; setc %1" : "=r"(v), "=qm"(ok) :: "cc");
    return v;
}
#endif
void rng_seed(const void *d, usize n) {
    sha256_t c;
    sha256_init(&c);
    sha256_update(&c, rng_state, 32);
    sha256_update(&c, d, n);
    u64 t = rdtsc();
    sha256_update(&c, &t, 8);
    if (has_random()) for (int i = 0; i < 8; i++) { u32 w = random_word(); sha256_update(&c, &w, 4); }
    sha256_final(&c, rng_state);
}
void rng_mix(const void *d, usize n) {
    static u8 waiting[32];
    static usize at;
    u64 t = rdtsc();
    for (usize i = 0; i < n; i++) waiting[at++ % sizeof waiting] ^= ((const u8 *)d)[i];
    for (usize i = 0; i < sizeof t; i++) waiting[at++ % sizeof waiting] += (u8)(t >> i * 8);
    if (at < RNG_MIX_BYTES) return;
    rng_seed(waiting, sizeof waiting);
    at = 0;
}

void rng_bytes(u8 *out, usize n) {
    while (n) {
        u8 in[32 + 8 + 8 + 1], blk[32];
        u64 t = rdtsc();
        memcpy(in, rng_state, 32);
        memcpy(in + 32, &rng_count, 8);
        memcpy(in + 40, &t, 8);
        in[48] = 'o';
        sha256(in, 49, blk);
        in[48] = 's';
        sha256(in, 49, rng_state);
        rng_count++;
        usize k = MIN(n, (usize)32);
        memcpy(out, blk, k);
        out += k; n -= k;
    }
}
