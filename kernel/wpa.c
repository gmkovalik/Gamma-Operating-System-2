#include "wpa.h"

#define SHA1_LEN 20
#define PASSWORD_ROUNDS 4096
#define MIC_LEN 8

enum { E_KIND = 4, E_INFO = 5, E_REPLAY = 9, E_NONCE = 17, E_COUNT = 65, E_MIC = 81, E_LEN = 97, E_DATA = 99 };
enum { I_AES = 2, I_PAIR = 8, I_ACK = 0x80, I_MIC = 0x100, I_SECURE = 0x200, I_ERROR = 0x400, I_REQUEST = 0x800, I_SEALED = 0x1000 };

const u8 wpa_our_rules[WPA_OUR_RULES_LEN] = {0x30, 20, 1, 0, 0, 0x0F, 0xAC, 4, 1, 0, 0, 0x0F, 0xAC, 4, 1, 0, 0, 0x0F, 0xAC, 2, 0, 0};

typedef struct { u32 h[5]; u8 block[64]; u64 len; } sha1_t;

static u32 turn(u32 v, int n) { return v << n | v >> (32 - n); }
static u32 be32(const u8 *p) { return (u32)p[0] << 24 | p[1] << 16 | p[2] << 8 | p[3]; }
static void put32(u8 *p, u32 v) { p[0] = v >> 24; p[1] = v >> 16; p[2] = v >> 8; p[3] = v; }
static u64 be64(const u8 *p) { return (u64)be32(p) << 32 | be32(p + 4); }

static void sha1_block(sha1_t *s) {
    u32 w[80], a = s->h[0], b = s->h[1], c = s->h[2], d = s->h[3], e = s->h[4];
    for (int i = 0; i < 16; i++) w[i] = be32(s->block + i * 4);
    for (int i = 16; i < 80; i++) w[i] = turn(w[i - 3] ^ w[i - 8] ^ w[i - 14] ^ w[i - 16], 1);
    for (int i = 0; i < 80; i++) {
        u32 f = i < 20 ? ((b & c) | (~b & d)) + 0x5A827999 : i < 40 ? (b ^ c ^ d) + 0x6ED9EBA1 : i < 60 ? ((b & c) | (b & d) | (c & d)) + 0x8F1BBCDC : (b ^ c ^ d) + 0xCA62C1D6;
        u32 t = turn(a, 5) + f + e + w[i];
        e = d; d = c; c = turn(b, 30); b = a; a = t;
    }
    s->h[0] += a; s->h[1] += b; s->h[2] += c; s->h[3] += d; s->h[4] += e;
}

static void sha1_start(sha1_t *s) { *s = (sha1_t){.h = {0x67452301, 0xEFCDAB89, 0x98BADCFE, 0x10325476, 0xC3D2E1F0}}; }

static void sha1_add(sha1_t *s, const void *data, usize n) {
    const u8 *p = data;
    while (n) {
        usize at = s->len & 63, k = MIN(n, 64 - at);
        memcpy(s->block + at, p, k);
        s->len += k; p += k; n -= k;
        if (!(s->len & 63)) sha1_block(s);
    }
}

static void sha1_end(sha1_t *s, u8 *out) {
    u64 bits = s->len * 8;
    u8 pad[72] = {0x80}, size[8];
    put32(size, (u32)(bits >> 32));
    put32(size + 4, (u32)bits);
    sha1_add(s, pad, 1 + ((119 - (s->len & 63)) & 63));
    sha1_add(s, size, 8);
    for (int i = 0; i < 5; i++) put32(out + i * 4, s->h[i]);
}

void sha1(const void *data, usize n, u8 *out) { sha1_t s; sha1_start(&s); sha1_add(&s, data, n); sha1_end(&s, out); }

typedef struct { sha1_t in, out; } hmac_t;

static void hmac_key(hmac_t *h, const u8 *key, usize n) {
    u8 k[64] = {0}, pad[64];
    if (n > 64) sha1(key, n, k);
    else memcpy(k, key, n);
    for (int i = 0; i < 64; i++) pad[i] = k[i] ^ 0x36;
    sha1_start(&h->in);
    sha1_add(&h->in, pad, 64);
    for (int i = 0; i < 64; i++) pad[i] = k[i] ^ 0x5C;
    sha1_start(&h->out);
    sha1_add(&h->out, pad, 64);
}

static void hmac_run(const hmac_t *h, const void *data, usize n, u8 *out) {
    sha1_t s = h->in;
    sha1_add(&s, data, n);
    sha1_end(&s, out);
    s = h->out;
    sha1_add(&s, out, SHA1_LEN);
    sha1_end(&s, out);
}

void hmac_sha1(const u8 *key, usize key_len, const void *data, usize n, u8 *out) { hmac_t h; hmac_key(&h, key, key_len); hmac_run(&h, data, n, out); }

void wpa_password(const char *password, const char *ssid, int ssid_len, u8 *pmk) {
    hmac_t h;
    hmac_key(&h, (const u8 *)password, strlen(password));
    for (int part = 0; part < 2; part++) {
        u8 salt[36], one[SHA1_LEN], sum[SHA1_LEN];
        int n = MIN(ssid_len, 32);
        memcpy(salt, ssid, n);
        put32(salt + n, part + 1);
        hmac_run(&h, salt, n + 4, one);
        memcpy(sum, one, SHA1_LEN);
        for (int i = 1; i < PASSWORD_ROUNDS; i++) {
            hmac_run(&h, one, SHA1_LEN, one);
            for (int k = 0; k < SHA1_LEN; k++) sum[k] ^= one[k];
        }
        memcpy(pmk + part * SHA1_LEN, sum, part ? 32 - SHA1_LEN : SHA1_LEN);
    }
}

static void make_ptk(wpa_t *w) {
    static const char label[] = "Pairwise key expansion";
    u8 text[sizeof label + 76 + 1], out[SHA1_LEN];
    int n = sizeof label;
    memcpy(text, label, n);
    bool ap_first = memcmp(w->ap, w->me, 6) < 0, nonce_first = memcmp(w->ap_nonce, w->my_nonce, 32) < 0;
    memcpy(text + n, ap_first ? w->ap : w->me, 6);
    memcpy(text + n + 6, ap_first ? w->me : w->ap, 6);
    memcpy(text + n + 12, nonce_first ? w->ap_nonce : w->my_nonce, 32);
    memcpy(text + n + 44, nonce_first ? w->my_nonce : w->ap_nonce, 32);
    for (int i = 0; i * SHA1_LEN < 48; i++) {
        text[n + 76] = i;
        hmac_sha1(w->pmk, 32, text, n + 77, out);
        memcpy(w->ptk + i * SHA1_LEN, out, MIN(SHA1_LEN, 48 - i * SHA1_LEN));
    }
}

static void aes_decrypt_block(const aesgcm_t *g, const u8 *in, u8 *out) {
    static u8 box[256], undo[256];
    static bool made;
    if (!made) {
        u8 p = 1, q = 1;
        do {
            p ^= (u8)(p << 1) ^ (p & 0x80 ? 0x1B : 0);
            q ^= q << 1; q ^= q << 2; q ^= q << 4;
            if (q & 0x80) q ^= 9;
            u8 x = q ^ (u8)(q << 1 | q >> 7) ^ (u8)(q << 2 | q >> 6) ^ (u8)(q << 3 | q >> 5) ^ (u8)(q << 4 | q >> 4);
            box[p] = x ^ 0x63;
        } while (p != 1);
        box[0] = 0x63;
        for (int i = 0; i < 256; i++) undo[box[i]] = i;
        made = true;
    }
    const u8 *rk = (const u8 *)g->rk;
    u8 s[16], t[16];
    for (int i = 0; i < 16; i++) s[i] = in[i] ^ rk[g->rounds * 16 + i];
    for (int round = g->rounds - 1; round >= 0; round--) {
        for (int c = 0; c < 4; c++) for (int r = 0; r < 4; r++) t[((c + r) & 3) * 4 + r] = undo[s[c * 4 + r]];
        for (int i = 0; i < 16; i++) t[i] ^= rk[round * 16 + i];
        if (!round) { memcpy(out, t, 16); return; }
        for (int c = 0; c < 4; c++)
            for (int r = 0; r < 4; r++) {
                static const u8 by[4] = {14, 11, 13, 9};
                u8 v = 0;
                for (int k = 0; k < 4; k++) {
                    u8 a = t[c * 4 + k], m = by[(k - r) & 3];
                    for (; m; m >>= 1, a = (u8)(a << 1) ^ (a & 0x80 ? 0x1B : 0)) if (m & 1) v ^= a;
                }
                s[c * 4 + r] = v;
            }
    }
}

bool aes_unwrap(const u8 *key, const u8 *in, int n, u8 *out) {
    int blocks = n / 8 - 1;
    u8 b[16], plain[16];
    aesgcm_t g;
    if (n % 8 || blocks < 2) return false;
    aesgcm_init(&g, key, 16);
    memcpy(b, in, 8);
    memmove(out, in + 8, blocks * 8);
    for (int round = 5; round >= 0; round--)
        for (int i = blocks; i > 0; i--) {
            u32 step = blocks * round + i;
            put32(b + 4, be32(b + 4) ^ step);
            memcpy(b + 8, out + (i - 1) * 8, 8);
            aes_decrypt_block(&g, b, plain);
            memcpy(b, plain, 8);
            memcpy(out + (i - 1) * 8, plain + 8, 8);
        }
    for (int i = 0; i < 8; i++) if (b[i] != 0xA6) return false;
    return true;
}

void wpa_start(wpa_t *w, const u8 *me, const u8 *ap, const u8 *pmk, const u8 *rules, int rules_len) {
    memset(w, 0, sizeof *w);
    memcpy(w->me, me, 6);
    memcpy(w->ap, ap, 6);
    memcpy(w->pmk, pmk, 32);
    w->rules_len = MIN(rules_len, (int)sizeof w->rules);
    memcpy(w->rules, rules, w->rules_len);
}

static void set_key(wpa_key_t *k, const u8 *raw, u64 seen) {
    memcpy(k->raw, raw, 16);
    aesgcm_init(&k->aes, raw, 16);
    k->seen = seen;
    k->on = true;
}

static int answer(const u8 *kck, int info, const u8 *in, const u8 *nonce, const u8 *data, int len, u8 *out) {
    u8 mic[SHA1_LEN];
    int total = E_DATA + len;
    memset(out, 0, total);
    out[0] = 1;
    out[1] = 3;
    out[2] = (total - 4) >> 8; out[3] = total - 4;
    out[E_KIND] = 2;
    out[E_INFO] = info >> 8; out[E_INFO + 1] = info;
    memcpy(out + E_REPLAY, in + E_REPLAY, 8);
    if (nonce) memcpy(out + E_NONCE, nonce, 32);
    out[E_LEN + 1] = len;
    if (len) memcpy(out + E_DATA, data, len);
    hmac_sha1(kck, 16, out, total, mic);
    memcpy(out + E_MIC, mic, 16);
    return total;
}

static bool mic_good(const u8 *kck, const u8 *in, int total) {
    u8 copy[E_DATA + 512], mic[SHA1_LEN], wrong = 0;
    if (total > (int)sizeof copy) return false;
    memcpy(copy, in, total);
    memset(copy + E_MIC, 0, 16);
    hmac_sha1(kck, 16, copy, total, mic);
    for (int i = 0; i < 16; i++) wrong |= mic[i] ^ in[E_MIC + i];
    return !wrong;
}

static bool read_keys(wpa_t *w, const u8 *kek, const u8 *in, int len, bool first) {
    u8 plain[512];
    bool group = false, rules = !first;
    if (len > (int)sizeof plain + 8 || !aes_unwrap(kek, in + E_DATA, len, plain)) return false;
    len -= 8;
    for (int at = 0; at + 2 <= len && plain[at];) {
        const u8 *e = plain + at;
        int n = e[1];
        if (at + 2 + n > len) break;
        if (e[0] == 0x30 && first) rules = n + 2 == w->rules_len && !memcmp(e, w->rules, n + 2);
        if (e[0] == 0xDD && n == 6 + 16 && !memcmp(e + 2, "\x00\x0F\xAC\x01", 4)) {
            const u8 *c = in + E_COUNT;
            set_key(&w->next_group[e[6] & 3], e + 8, (u64)c[5] << 40 | (u64)c[4] << 32 | (u32)c[3] << 24 | c[2] << 16 | c[1] << 8 | c[0]);
            group = true;
        }
        at += 2 + n;
    }
    return group && rules;
}

int wpa_message(wpa_t *w, const u8 *in, int n, u8 *reply) {
    if (n < E_DATA || in[1] != 3 || in[E_KIND] != 2) return 0;
    int total = (in[2] << 8 | in[3]) + 4, info = in[E_INFO] << 8 | in[E_INFO + 1], len = in[E_LEN] << 8 | in[E_LEN + 1];
    if (total > n || total < E_DATA + len || (info & 7) != I_AES || !(info & I_ACK) || info & (I_ERROR | I_REQUEST)) return 0;
    u64 count = be64(in + E_REPLAY);
    if (w->replayed && count <= w->replay) return 0;
    if (info & I_PAIR && !(info & I_MIC)) {
        if (w->agreed) memcpy(w->old_ptk, w->ptk, 48);
        memcpy(w->ap_nonce, in + E_NONCE, 32);
        rng_bytes(w->my_nonce, 32);
        make_ptk(w);
        w->asked = true;
        w->agreed = false;
        return answer(w->ptk, I_AES | I_PAIR | I_MIC, in, w->my_nonce, wpa_our_rules, WPA_OUR_RULES_LEN, reply);
    }
    if (!w->asked || !(info & I_MIC) || !(info & I_SEALED)) return 0;
    if (!(info & I_PAIR) && !w->ready) return 0;
    const u8 *keys = info & I_PAIR || w->agreed ? w->ptk : w->old_ptk;
    if (!mic_good(keys, in, total)) return 0;
    if (info & I_PAIR && memcmp(in + E_NONCE, w->ap_nonce, 32)) return 0;
    if (!read_keys(w, keys + 16, in, len, info & I_PAIR)) return 0;
    w->replay = count;
    w->replayed = true;
    if (info & I_PAIR) {
        set_key(&w->next_pair, w->ptk + 32, 0);
        w->agreed = true;
    }
    return answer(keys, I_AES | (info & I_PAIR) | I_MIC | I_SECURE, in, NULL, NULL, 0, reply);
}

static bool take(wpa_key_t *key, wpa_key_t *next) {
    bool fresh = next->on && (!key->on || memcmp(key->raw, next->raw, 16));
    if (fresh) *key = *next;
    memset(next, 0, sizeof *next);
    return fresh;
}

void wpa_commit(wpa_t *w) {
    if (take(&w->pair, &w->next_pair)) w->sent = 0;
    for (int i = 0; i < 4; i++) take(&w->group[i], &w->next_group[i]);
    if (w->pair.on) w->ready = true;
}

static void ccm(const aesgcm_t *g, const u8 *header, int header_len, u64 count, const u8 *plain, int n, u8 *mic) {
    bool qos = header_len == 26;
    u8 b[16] = {0x59, qos ? header[24] & 15 : 0}, first[32] = {0, (u8)(qos ? 24 : 22)};
    memcpy(b + 2, header + 10, 6);
    for (int i = 0; i < 6; i++) b[8 + i] = (u8)(count >> (40 - i * 8));
    b[14] = n >> 8; b[15] = n;
    aes_encrypt_block(g, b, b);
    first[2] = header[0] & 0x8F;
    first[3] = (header[1] & 0xC7) | 0x40;
    memcpy(first + 4, header + 4, 18);
    first[22] = header[22] & 15;
    if (qos) first[24] = header[24] & 15;
    for (int k = 0; k < 32; k += 16) {
        for (int i = 0; i < 16; i++) b[i] ^= first[k + i];
        aes_encrypt_block(g, b, b);
    }
    for (int at = 0; at < n; at += 16) {
        for (int i = 0; i < 16 && at + i < n; i++) b[i] ^= plain[at + i];
        aes_encrypt_block(g, b, b);
    }
    memcpy(mic, b, MIC_LEN);
}

static void counter(const aesgcm_t *g, const u8 *header, int header_len, u64 count, u8 *data, int n, u8 *mic) {
    u8 a[16] = {1, header_len == 26 ? header[24] & 15 : 0}, s[16];
    memcpy(a + 2, header + 10, 6);
    for (int i = 0; i < 6; i++) a[8 + i] = (u8)(count >> (40 - i * 8));
    aes_encrypt_block(g, a, s);
    for (int i = 0; i < MIC_LEN; i++) mic[i] ^= s[i];
    for (int at = 0, block = 1; at < n; at += 16, block++) {
        a[14] = block >> 8; a[15] = block;
        aes_encrypt_block(g, a, s);
        for (int i = 0; i < 16 && at + i < n; i++) data[at + i] ^= s[i];
    }
}

int ccmp_seal(wpa_t *w, const u8 *header, const u8 *in, int n, u8 *out) {
    u64 count = ++w->sent;
    memmove(out + 8, in, n);
    for (int i = 0; i < 8; i++) out[i] = i < 2 ? (u8)(count >> (i * 8)) : i == 2 ? 0 : i == 3 ? 0x20 : (u8)(count >> ((i - 2) * 8));
    ccm(&w->pair.aes, header, 24, count, out + 8, n, out + 8 + n);
    counter(&w->pair.aes, header, 24, count, out + 8, n, out + 8 + n);
    return n + CCMP_EXTRA;
}

int ccmp_open(wpa_t *w, const u8 *header, int header_len, const u8 *in, int n, u8 *out) {
    u8 mic[MIC_LEN], want[MIC_LEN], wrong = 0;
    if (n < CCMP_EXTRA || !(in[3] & 0x20)) return -1;
    wpa_key_t *key = header[4] & 1 ? &w->group[in[3] >> 6] : &w->pair;
    u64 count = (u64)in[7] << 40 | (u64)in[6] << 32 | (u32)in[5] << 24 | in[4] << 16 | in[1] << 8 | in[0];
    if (!key->on || count <= key->seen) return -1;
    n -= CCMP_EXTRA;
    memcpy(mic, in + 8 + n, MIC_LEN);
    memmove(out, in + 8, n);
    counter(&key->aes, header, header_len, count, out, n, mic);
    ccm(&key->aes, header, header_len, count, out, n, want);
    for (int i = 0; i < MIC_LEN; i++) wrong |= mic[i] ^ want[i];
    if (wrong) return -1;
    key->seen = count;
    return n;
}
