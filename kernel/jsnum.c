#include "jsint.h"

typedef union { double d; u64 u; } dbits;
static double mkd(u64 u) { dbits b; b.u = u; return b.d; }
static u64 bitsof(double d) { dbits b; b.d = d; return b.u; }
const double JS_NAN = __builtin_nan("");
const double JS_INF = __builtin_inf();
bool jm_isnan(double x) { return x != x; }
bool jm_isinf(double x) { return x == JS_INF || x == -JS_INF; }
static bool signbit_(double x) { return (bitsof(x) >> 63) != 0; }

#define BL 260
typedef struct { u32 d[BL]; int n; } big;
static void big_set(big *b, u64 v) { b->n = 0; while (v) { b->d[b->n++] = (u32)v; v >>= 32; } }
static void big_mul(big *b, u32 m, u32 add) {
    u64 c = add;
    for (int i = 0; i < b->n; i++) { c += (u64)b->d[i] * m; b->d[i] = (u32)c; c >>= 32; }
    if (c && b->n < BL) b->d[b->n++] = (u32)c;
}
static void big_shl(big *b, int s) {
    int w = s / 32, r = s % 32;
    if (!b->n) return;
    if (w) {
        for (int i = b->n - 1; i >= 0; i--) if (i + w < BL) b->d[i + w] = b->d[i];
        for (int i = 0; i < w; i++) b->d[i] = 0;
        b->n += w;
        if (b->n > BL) b->n = BL;
    }
    if (r) {
        u32 c = 0;
        for (int i = w; i < b->n; i++) { u32 x = b->d[i]; b->d[i] = x << r | c; c = x >> (32 - r); }
        if (c && b->n < BL) b->d[b->n++] = c;
    }
}
static void big_pow5(big *b, int k) {
    static const u32 p5[] = {1, 5, 25, 125, 625, 3125, 15625, 78125, 390625, 1953125, 9765625, 48828125, 244140625};
    while (k >= 13) { big_mul(b, 1220703125u, 0); k -= 13; }
    if (k) big_mul(b, p5[k], 0);
}
static void big_pow10(big *b, int k) {
    static const u32 p[] = {1, 10, 100, 1000, 10000, 100000, 1000000, 10000000, 100000000};
    while (k >= 9) { big_mul(b, 1000000000u, 0); k -= 9; }
    if (k) big_mul(b, p[k], 0);
}
static u32 big_divmod(big *b, u32 dv) {
    u64 r = 0;
    for (int i = b->n - 1; i >= 0; i--) { r = r << 32 | b->d[i]; b->d[i] = (u32)(r / dv); r %= dv; }
    while (b->n && !b->d[b->n - 1]) b->n--;
    return (u32)r;
}
static int big_cmp(const big *a, const big *b) {
    if (a->n != b->n) return a->n < b->n ? -1 : 1;
    for (int i = a->n - 1; i >= 0; i--) if (a->d[i] != b->d[i]) return a->d[i] < b->d[i] ? -1 : 1;
    return 0;
}

static int exact_digits(double d, char *dig, int *pt) {
    u64 u = bitsof(d) & ~(1ull << 63);
    int ex = (int)(u >> 52);
    u64 m = u & ((1ull << 52) - 1);
    if (ex) m |= 1ull << 52; else ex = 1;
    ex -= 1075;
    big b;
    big_set(&b, m);
    int k = 0;
    if (ex >= 0) big_shl(&b, ex);
    else { k = -ex; big_pow5(&b, k); }
    char tmp[1200];
    int n = 0;
    while (b.n) {
        u32 r = big_divmod(&b, 1000000000u);
        for (int i = 0; i < 9; i++) { tmp[n++] = (char)('0' + r % 10); r /= 10; }
    }
    while (n > 1 && tmp[n - 1] == '0') n--;
    for (int i = 0; i < n; i++) dig[i] = tmp[n - 1 - i];
    *pt = n - k;
    while (n > 1 && dig[n - 1] == '0') n--;
    dig[n] = 0;
    return n;
}

static int round_digits(char *dig, int n, int p, int *pt) {
    if (p >= n) return n;
    if (p <= 0) { dig[0] = 0; return 0; }
    bool up = dig[p] >= '5';
    n = p;
    if (up) {
        int i = p - 1;
        while (i >= 0 && dig[i] == '9') { dig[i] = '0'; i--; }
        if (i < 0) { dig[0] = '1'; for (int k = 1; k < n; k++) dig[k] = '0'; (*pt)++; }
        else dig[i]++;
    }
    while (n > 1 && dig[n - 1] == '0') n--;
    dig[n] = 0;
    return n;
}

static const double p10[] = {1e0, 1e1, 1e2, 1e3, 1e4, 1e5, 1e6, 1e7, 1e8, 1e9, 1e10, 1e11, 1e12, 1e13, 1e14, 1e15,
                             1e16, 1e17, 1e18, 1e19, 1e20, 1e21, 1e22};
static double next_up(double d) { return d == 0 ? 5e-324 : mkd(bitsof(d) + 1); }
static double next_down(double d) { return mkd(bitsof(d) - 1); }

static int cmp_mid(const char *dig, int nd, int E, double c) {
    u64 u = bitsof(c);
    int ex = (int)(u >> 52);
    u64 m = u & ((1ull << 52) - 1);
    if (ex) m |= 1ull << 52; else ex = 1;
    ex -= 1075;
    big L, R;
    L.n = 0;
    for (int i = 0; i < nd; i++) big_mul(&L, 10, (u32)(dig[i] - '0'));
    if (!L.n && nd) { L.d[0] = 0; }
    for (int i = 0; i < nd && !L.n; i++) if (dig[i] != '0') { L.n = 1; L.d[0] = (u32)(dig[i] - '0'); }
    big_set(&R, 2 * m + 1);
    int e2 = ex - 1;
    if (E >= 0) big_pow10(&L, E); else big_pow10(&R, -E);
    if (e2 >= 0) big_shl(&R, e2); else big_shl(&L, -e2);
    return big_cmp(&L, &R);
}

double js_strtod(const char *s, int n, int *used) {
    int i = 0;
    bool neg = false;
    if (i < n && (s[i] == '+' || s[i] == '-')) { neg = s[i] == '-'; i++; }
    char dig[800];
    int nd = 0, dexp = 0;
    bool any = false, sticky = false;
    while (i < n && s[i] == '0') { i++; any = true; }
    while (i < n && s[i] >= '0' && s[i] <= '9') {
        any = true;
        if (nd < 780) dig[nd++] = s[i]; else { dexp++; if (s[i] != '0') sticky = true; }
        i++;
    }
    if (i < n && s[i] == '.') {
        int save = i;
        i++;
        bool fr = false;
        if (!nd) while (i < n && s[i] == '0') { i++; dexp--; fr = true; }
        while (i < n && s[i] >= '0' && s[i] <= '9') {
            fr = true;
            if (nd < 780) { dig[nd++] = s[i]; dexp--; } else if (s[i] != '0') sticky = true;
            i++;
        }
        if (!any && !fr) i = save;
        any = any || fr;
    }
    if (!any) { *used = 0; return JS_NAN; }
    if (i < n && (s[i] == 'e' || s[i] == 'E')) {
        int j = i + 1;
        bool eneg = false;
        if (j < n && (s[j] == '+' || s[j] == '-')) { eneg = s[j] == '-'; j++; }
        if (j < n && s[j] >= '0' && s[j] <= '9') {
            int ev = 0;
            while (j < n && s[j] >= '0' && s[j] <= '9') { if (ev < 100000) ev = ev * 10 + (s[j] - '0'); j++; }
            dexp += eneg ? -ev : ev;
            i = j;
        }
    }
    *used = i;
    if (sticky && nd < 800) { dig[nd++] = '1'; dexp--; }
    while (nd && dig[nd - 1] == '0') { nd--; dexp++; }
    if (!nd) return neg ? -0.0 : 0.0;
    double r;
    if (nd + dexp > 310) r = JS_INF;
    else if (nd + dexp < -326) r = 0;
    else if (nd <= 15 && dexp >= -22 && dexp <= 22) {
        u64 v = 0;
        for (int k = 0; k < nd; k++) v = v * 10 + (u64)(dig[k] - '0');
        r = dexp >= 0 ? (double)v * p10[dexp] : (double)v / p10[-dexp];
    } else {

        u64 v = 0;
        int take = nd < 19 ? nd : 19;
        for (int k = 0; k < take; k++) v = v * 10 + (u64)(dig[k] - '0');
        int e = dexp + (nd - take);
        r = (double)v;
        while (e > 0) { int s2 = e > 22 ? 22 : e; r *= p10[s2]; e -= s2; }
        while (e < 0) { int s2 = -e > 22 ? 22 : -e; if (r < 1e-250) { r *= 1e60; r /= p10[s2]; r /= 1e60; } else r /= p10[s2]; e += s2; }
        if (r == JS_INF) r = 1.7976931348623157e308;
        for (int iter = 0; iter < 200; iter++) {
            int c = cmp_mid(dig, nd, dexp, r);
            if (c > 0) { double up = next_up(r); if (up == JS_INF) { if (c > 0 && r == 1.7976931348623157e308) r = JS_INF; break; } r = up; continue; }
            if (c == 0) { if (bitsof(r) & 1) r = next_up(r); break; }
            if (r == 0) break;
            double dn = r == 5e-324 ? 0.0 : next_down(r);
            int c2 = cmp_mid(dig, nd, dexp, dn);
            if (c2 < 0) { r = dn; continue; }
            if (c2 == 0 && (bitsof(dn) & 1) == 0) r = dn;
            break;
        }
    }
    return neg ? -r : r;
}

static bool jsspace(u8 c) { return c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\v' || c == '\f'; }
static int ws_len(const char *s, int n, int i) {
    if (i >= n) return 0;
    if (jsspace((u8)s[i])) return 1;
    if (i + 1 < n && (u8)s[i] == 0xC2 && (u8)s[i + 1] == 0xA0) return 2;
    if (i + 2 < n && (u8)s[i] == 0xE2 && (u8)s[i + 1] == 0x80 && ((u8)s[i + 2] == 0xA8 || (u8)s[i + 2] == 0xA9 || (u8)s[i + 2] <= 0x8A)) return 3;
    if (i + 2 < n && (u8)s[i] == 0xEF && (u8)s[i + 1] == 0xBB && (u8)s[i + 2] == 0xBF) return 3;
    if (i + 2 < n && (u8)s[i] == 0xE3 && (u8)s[i + 1] == 0x80 && (u8)s[i + 2] == 0x80) return 3;
    return 0;
}
static int skip_ws(const char *s, int n, int i) { int k; while ((k = ws_len(s, n, i))) i += k; return i; }

double js_parse_number(const char *s, int n) {
    int i = skip_ws(s, n, 0);
    while (n > i && (jsspace((u8)s[n - 1]) || (u8)s[n - 1] == 0xA0 || (u8)s[n - 1] == 0xBF || (u8)s[n - 1] == 0xA8 || (u8)s[n - 1] == 0xA9)) {
        if (jsspace((u8)s[n - 1])) n--;
        else if (n - 2 >= i && ws_len(s, n, n - 2) == 2) n -= 2;
        else if (n - 3 >= i && ws_len(s, n, n - 3) == 3) n -= 3;
        else break;
    }
    if (i == n) return 0;
    if (n - i > 2 && s[i] == '0' && ((s[i + 1] | 32) == 'x' || (s[i + 1] | 32) == 'o' || (s[i + 1] | 32) == 'b')) {
        int base = (s[i + 1] | 32) == 'x' ? 16 : (s[i + 1] | 32) == 'o' ? 8 : 2;
        double v = 0;
        for (int k = i + 2; k < n; k++) {
            char c = s[k];
            int d = c >= '0' && c <= '9' ? c - '0' : (c | 32) >= 'a' && (c | 32) <= 'z' ? (c | 32) - 'a' + 10 : 99;
            if (d >= base) return JS_NAN;
            v = v * base + d;
        }
        return v;
    }
    const char *t = s + i;
    int len = n - i, sg = (t[0] == '+' || t[0] == '-') ? 1 : 0;
    if (len - sg == 8 && !memcmp(t + sg, "Infinity", 8)) return t[0] == '-' ? -JS_INF : JS_INF;
    int used;
    double v = js_strtod(t, len, &used);
    if (used != len) return JS_NAN;
    return v;
}

static int shortest(double d, char *out, int *pt_out) {
    char dig[1200];
    int pt, n = exact_digits(d, dig, &pt);
    for (int p = 1; p <= 17; p++) {
        if (p >= n) { memcpy(out, dig, n); out[n] = 0; *pt_out = pt; return n; }
        char work[40];
        int cpt = pt;
        memcpy(work, dig, p + 1);
        work[p + 1] = 0;
        int cn = round_digits(work, p + 1, p, &cpt);
        char txt[64];
        int tl = jsnprintf(txt, sizeof txt, "%.*se%d", cn, work, cpt - cn);
        int used;
        if (p == 17 || js_strtod(txt, tl, &used) == d) {
            memcpy(out, work, cn);
            out[cn] = 0;
            *pt_out = cpt;
            return cn;
        }
    }
    return 0;
}

int js_numfmt(double d, char *out) {
    if (jm_isnan(d)) { memcpy(out, "NaN", 4); return 3; }
    if (d == 0) { out[0] = '0'; out[1] = 0; return 1; }
    if (jm_isinf(d)) { if (d < 0) { memcpy(out, "-Infinity", 10); return 9; } memcpy(out, "Infinity", 9); return 8; }
    char *o = out;
    if (d < 0) { *o++ = '-'; d = -d; }
    char best[40];
    int nn, k = shortest(d, best, &nn);
    if (k <= nn && nn <= 21) {
        memcpy(o, best, k); o += k;
        for (int i = 0; i < nn - k; i++) *o++ = '0';
    } else if (0 < nn && nn <= 21) {
        memcpy(o, best, nn); o += nn;
        *o++ = '.';
        memcpy(o, best + nn, k - nn); o += k - nn;
    } else if (-6 < nn && nn <= 0) {
        *o++ = '0'; *o++ = '.';
        for (int i = 0; i < -nn; i++) *o++ = '0';
        memcpy(o, best, k); o += k;
    } else {
        *o++ = best[0];
        if (k > 1) { *o++ = '.'; memcpy(o, best + 1, k - 1); o += k - 1; }
        o += jsnprintf(o, 16, "e%c%d", nn - 1 >= 0 ? '+' : '-', nn - 1 >= 0 ? nn - 1 : 1 - nn);
    }
    *o = 0;
    return (int)(o - out);
}

int js_numfmt_radix(double d, int radix, char *out) {
    if (radix == 10 || jm_isnan(d) || jm_isinf(d)) return js_numfmt(d, out);
    static const char D[] = "0123456789abcdefghijklmnopqrstuvwxyz";
    char buf[2300];
    int n = 0;
    bool neg = d < 0;
    if (neg) d = -d;
    double ip = jm_floor(d), fp = d - ip;
    char tmp[1100];
    int t = 0;
    if (ip == 0) tmp[t++] = '0';
    while (ip >= 1 && t < 1090) {
        double q = jm_floor(ip / radix);
        int r = (int)(ip - q * radix);
        if (r < 0) r = 0;
        if (r >= radix) r = radix - 1;
        tmp[t++] = D[r];
        ip = q;
    }
    if (neg) buf[n++] = '-';
    while (t) buf[n++] = tmp[--t];
    if (fp > 0) {
        buf[n++] = '.';
        double delta = 0.5 * (next_up(d) - d);
        if (delta <= 0) delta = 5e-324;
        for (int k = 0; k < 1100; k++) {
            fp *= radix;
            delta *= radix;
            int digit = (int)fp;
            fp -= digit;
            buf[n++] = D[digit];
            if (fp < delta) break;
            if (fp > 1 - delta) {
                for (;;) {
                    n--;
                    if (buf[n] == '.') { n++; break; }
                    int v = buf[n] <= '9' ? buf[n] - '0' : buf[n] - 'a' + 10;
                    if (v + 1 < radix) { buf[n++] = D[v + 1]; break; }
                }
                break;
            }
        }
        while (buf[n - 1] == '0') n--;
        if (buf[n - 1] == '.') n--;
    }
    buf[n] = 0;
    memcpy(out, buf, n + 1);
    return n;
}

int js_fixed(double d, int f, char *out) {
    if (jm_isnan(d)) { memcpy(out, "NaN", 4); return 3; }
    if (d >= 1e21 || d <= -1e21) return js_numfmt(d, out);
    char *o = out;
    if (d < 0) { *o++ = '-'; d = -d; }
    char dig[1300];
    int pt = 1, n;
    if (d == 0) { dig[0] = '0'; n = 1; }
    else {
        n = exact_digits(d, dig, &pt);
        if (pt + f < 0) n = 0;
        else if (pt + f == 0) {
            bool up = dig[0] >= '5';
            n = 0;
            if (up) { dig[0] = '1'; n = 1; pt++; }
        } else if (pt + f < n) n = round_digits(dig, n, pt + f, &pt);
    }
    if (pt <= 0) *o++ = '0';
    else for (int i = 0; i < pt; i++) *o++ = i < n ? dig[i] : '0';
    if (f > 0) {
        *o++ = '.';
        for (int i = 0; i < f; i++) { int idx = pt + i; *o++ = idx >= 0 && idx < n ? dig[idx] : '0'; }
    }
    *o = 0;
    return (int)(o - out);
}

int js_exponential(double d, int f, char *out) {
    if (jm_isnan(d) || jm_isinf(d)) return js_numfmt(d, out);
    char *o = out;
    if (d < 0) { *o++ = '-'; d = -d; }
    char dig[1300];
    int pt = 1, n;
    if (d == 0) { dig[0] = '0'; n = 1; if (f < 0) f = 0; }
    else if (f < 0) { n = shortest(d, dig, &pt); f = n - 1; }
    else { n = exact_digits(d, dig, &pt); n = round_digits(dig, n, f + 1, &pt); }
    *o++ = dig[0];
    if (f > 0) { *o++ = '.'; for (int i = 1; i <= f; i++) *o++ = i < n ? dig[i] : '0'; }
    int e = d == 0 ? 0 : pt - 1;
    o += jsnprintf(o, 16, "e%c%d", e >= 0 ? '+' : '-', e >= 0 ? e : -e);
    return (int)(o - out);
}

int js_precision(double d, int p, char *out) {
    if (jm_isnan(d) || jm_isinf(d)) return js_numfmt(d, out);
    char *o = out;
    if (d < 0) { *o++ = '-'; d = -d; }
    char dig[1300];
    int pt = 1, n;
    if (d == 0) { dig[0] = '0'; n = 1; }
    else { n = exact_digits(d, dig, &pt); n = round_digits(dig, n, p, &pt); }
    int e = d == 0 ? 0 : pt - 1;
    if (e < -6 || e >= p) {
        *o++ = dig[0];
        if (p > 1) { *o++ = '.'; for (int i = 1; i < p; i++) *o++ = i < n ? dig[i] : '0'; }
        o += jsnprintf(o, 16, "e%c%d", e >= 0 ? '+' : '-', e >= 0 ? e : -e);
    } else if (e >= 0) {
        for (int i = 0; i <= e; i++) *o++ = i < n ? dig[i] : '0';
        if (p > e + 1) { *o++ = '.'; for (int i = e + 1; i < p; i++) *o++ = i < n ? dig[i] : '0'; }
    } else {
        *o++ = '0'; *o++ = '.';
        for (int i = 0; i < -e - 1; i++) *o++ = '0';
        for (int i = 0; i < p; i++) *o++ = i < n ? dig[i] : '0';
    }
    *o = 0;
    return (int)(o - out);
}

double jm_trunc(double x) {
    if (jm_isnan(x) || jm_isinf(x)) return x;
    u64 u = bitsof(x);
    int ex = (int)((u >> 52) & 0x7FF) - 1023;
    if (ex >= 52) return x;
    if (ex < 0) return signbit_(x) ? -0.0 : 0.0;
    u64 mask = (1ull << (52 - ex)) - 1;
    return mkd(u & ~mask);
}
double jm_floor(double x) { double t = jm_trunc(x); return (x < 0 && t != x) ? t - 1 : t; }
double jm_ceil(double x) { double t = jm_trunc(x); if (x > 0 && t != x) return t + 1; if (t == 0 && x < 0) return -0.0; return t; }
double jm_fmod(double x, double y) {
    if (jm_isnan(x) || jm_isnan(y) || jm_isinf(x) || y == 0) return JS_NAN;
    if (jm_isinf(y) || x == 0) return x;
    bool neg = x < 0;
    double r = neg ? -x : x, a = y < 0 ? -y : y;
    while (r >= a) {
        double t = a;
        while (t <= r * 0.5 && t < 8.98846567431158e307) t *= 2;
        r -= t;
    }
    return neg ? -r : r;
}
double jm_sqrt(double x) { return __builtin_sqrt(x); }

static const double LN2_HI = 6.93147180369123816490e-01, LN2_LO = 1.90821492927058770002e-10;
double jm_log(double x) {
    if (jm_isnan(x) || x < 0) return JS_NAN;
    if (x == 0) return -JS_INF;
    if (jm_isinf(x)) return x;
    int k = 0;
    u64 u = bitsof(x);
    if ((u >> 52) == 0) { x *= 18014398509481984.0; k -= 54; u = bitsof(x); }
    k += (int)(u >> 52) - 1023;
    double m = mkd((u & ((1ull << 52) - 1)) | (1023ull << 52));
    if (m > 1.4142135623730951) { m *= 0.5; k++; }
    double f = m - 1, s = f / (2 + f), z = s * s, w = z * z;
    double t1 = w * (3.999999999940941908e-01 + w * (2.222219843214978396e-01 + w * 1.531383769920937332e-01));
    double t2 = z * (6.666666666666735130e-01 + w * (2.857142874366239149e-01 + w * (1.818357216161805012e-01 + w * 1.479819860511658591e-01)));
    double R = t2 + t1, hfsq = 0.5 * f * f;
    return k * LN2_HI - ((hfsq - (s * (hfsq + R) + k * LN2_LO)) - f);
}
double jm_exp(double x) {
    if (jm_isnan(x)) return x;
    if (x > 709.782712893384) return JS_INF;
    if (x < -745.1332191019412) return 0;
    double kf = jm_floor(x * 1.4426950408889634 + 0.5);
    int k = (int)kf;
    double hi = x - kf * LN2_HI, lo = kf * LN2_LO, r = hi - lo;
    double t = r * r;
    double c = r - t * (1.66666666666666019037e-01 + t * (-2.77777777770155933842e-03 + t * (6.61375632143793436117e-05 +
                t * (-1.65339022054652515390e-06 + t * 4.13813679705723846039e-08))));
    double y = 1 - ((lo - (r * c) / (2 - c)) - hi);
    if (k > 1023) { y *= 8.98846567431158e307; k -= 1023; }
    if (k < -1021) { y *= 2.2250738585072014e-308; k += 1022; }
    return y * mkd((u64)(k + 1023) << 52);
}
double jm_pow(double x, double y) {
    if (jm_isnan(y)) return JS_NAN;
    if (y == 0) return 1;
    if (jm_isnan(x)) return JS_NAN;
    double ay = y < 0 ? -y : y, ax = x < 0 ? -x : x;
    bool yint = jm_trunc(y) == y;
    bool odd = yint && ay < 9007199254740992.0 && jm_fmod(ay, 2) == 1;
    if (jm_isinf(y)) {
        if (ax == 1) return JS_NAN;
        return (ax > 1) == (y > 0) ? JS_INF : 0;
    }
    if (jm_isinf(x)) {
        if (x > 0) return y > 0 ? JS_INF : 0;
        if (y > 0) return odd ? -JS_INF : JS_INF;
        return odd ? -0.0 : 0;
    }
    if (x == 0) {
        bool neg = signbit_(x);
        if (y > 0) return neg && odd ? -0.0 : 0;
        return neg && odd ? -JS_INF : JS_INF;
    }
    if (yint && ay < 4294967296.0) {
        u64 e = (u64)ay;
        double r = 1, b = x;
        while (e) { if (e & 1) r *= b; b *= b; e >>= 1; }
        if (y < 0 && jm_isinf(r)) return jm_pow(1 / x, ay);
        return y < 0 ? 1 / r : r;
    }
    if (x < 0) return JS_NAN;
    if (y == 0.5) return jm_sqrt(x);
    return jm_exp(y * jm_log(x));
}

static double ksin(double x) {
    double z = x * x, v = z * x;
    double r = 8.33333333332248946124e-03 + z * (-1.98412698298579493134e-04 + z * (2.75573137070700676789e-06 + z * (-2.50507602534068634195e-08 + z * 1.58969099521155010221e-10)));
    return x + v * (-1.66666666666666324348e-01 + z * r);
}
static double kcos(double x) {
    double z = x * x;
    double r = z * (4.16666666666666019037e-02 + z * (-1.38888888888741095749e-03 + z * (2.48015872894767294178e-05 + z * (-2.75573143513906633035e-07 + z * (2.08757232129817482790e-09 + z * -1.13596475577881948265e-11)))));
    double hz = 0.5 * z, w = 1 - hz;
    return w + (((1 - w) - hz) + z * r);
}
static int reduce(double x, double *r) {
    double n = jm_floor(x * 6.36619772367581382433e-01 + 0.5);
    double y = x - n * 1.57079632673412561417e+00;
    y -= n * 6.07710050630396597660e-11;
    y -= n * 2.02226624871116645580e-21;
    *r = y;
    double q = jm_fmod(n, 4);
    if (q < 0) q += 4;
    return (int)q;
}
double jm_sin(double x) {
    if (jm_isnan(x) || jm_isinf(x)) return JS_NAN;
    if (x > -0.7853981633974483 && x < 0.7853981633974483) return ksin(x);
    double r;
    switch (reduce(x, &r)) {
    case 0: return ksin(r);
    case 1: return kcos(r);
    case 2: return -ksin(r);
    default: return -kcos(r);
    }
}
double jm_cos(double x) {
    if (jm_isnan(x) || jm_isinf(x)) return JS_NAN;
    if (x > -0.7853981633974483 && x < 0.7853981633974483) return kcos(x);
    double r;
    switch (reduce(x, &r)) {
    case 0: return kcos(r);
    case 1: return -ksin(r);
    case 2: return -kcos(r);
    default: return ksin(r);
    }
}
double jm_tan(double x) { return jm_sin(x) / jm_cos(x); }
double jm_atan(double x) {
    static const double hi[] = {4.63647609000806093515e-01, 7.85398163397448278999e-01, 9.82793723247329054082e-01, 1.57079632679489655800e+00};
    static const double lo[] = {2.26987774529616870924e-17, 3.06161699786838301793e-17, 1.39033110312309984516e-17, 6.12323399573676603587e-17};
    static const double aT[] = {3.33333333333329318027e-01, -1.99999999998764832476e-01, 1.42857142725034663711e-01, -1.11111104054623557880e-01,
                                9.09088713343650656196e-02, -7.69187620504482999495e-02, 6.66107313738753120669e-02, -5.83357013379057348645e-02,
                                4.97687799461593236017e-02, -3.65315727442169155270e-02, 1.62858201153657823623e-02};
    if (jm_isnan(x)) return x;
    bool neg = x < 0;
    double ax = neg ? -x : x;
    if (ax >= 7.378697629483821e19) return neg ? -hi[3] - lo[3] : hi[3] + lo[3];
    int id;
    if (ax < 0.4375) { if (ax < 7.450580596923828e-09) return x; id = -1; }
    else if (ax < 1.1875) {
        if (ax < 0.6875) { id = 0; ax = (2 * ax - 1) / (2 + ax); }
        else { id = 1; ax = (ax - 1) / (ax + 1); }
    } else {
        if (ax < 2.4375) { id = 2; ax = (ax - 1.5) / (1 + 1.5 * ax); }
        else { id = 3; ax = -1 / ax; }
    }
    double z = ax * ax, w = z * z;
    double s1 = z * (aT[0] + w * (aT[2] + w * (aT[4] + w * (aT[6] + w * (aT[8] + w * aT[10])))));
    double s2 = w * (aT[1] + w * (aT[3] + w * (aT[5] + w * (aT[7] + w * aT[9]))));
    if (id < 0) { double r = ax - ax * (s1 + s2); return neg ? -r : r; }
    double r = hi[id] - ((ax * (s1 + s2) - lo[id]) - ax);
    return neg ? -r : r;
}
static const double PI = 3.141592653589793;
double jm_atan2(double y, double x) {
    if (jm_isnan(x) || jm_isnan(y)) return JS_NAN;
    if (y == 0) { if (x > 0 || (x == 0 && !signbit_(x))) return y; return signbit_(y) ? -PI : PI; }
    if (x == 0) return y > 0 ? PI / 2 : -PI / 2;
    if (jm_isinf(x)) {
        if (jm_isinf(y)) return x > 0 ? (y > 0 ? PI / 4 : -PI / 4) : (y > 0 ? 3 * PI / 4 : -3 * PI / 4);
        return x > 0 ? (y > 0 ? 0.0 : -0.0) : (y > 0 ? PI : -PI);
    }
    if (jm_isinf(y)) return y > 0 ? PI / 2 : -PI / 2;
    double z = jm_atan((y < 0 ? -y : y) / (x < 0 ? -x : x));
    if (x > 0) return y > 0 ? z : -z;
    return y > 0 ? PI - z : z - PI;
}
u32 js_touint32(double d) {
    if (jm_isnan(d) || jm_isinf(d)) return 0;
    if (d >= -2147483648.0 && d < 4294967296.0) { if (d >= 0) return (u32)(u64)d; return (u32)(i32)(i64)d; }
    double m = jm_fmod(jm_trunc(d), 4294967296.0);
    if (m < 0) m += 4294967296.0;
    return (u32)(u64)m;
}
i32 js_toint32(double d) { return (i32)js_touint32(d); }
double js_tointeger(double d) { if (jm_isnan(d)) return 0; if (jm_isinf(d)) return d; return jm_trunc(d) + 0.0; }

static double num_arg(js *J, int argc, jsv *argv, int i) { return i < argc ? (argv[i].t == JS_NUM ? argv[i].u.n : js_tonumber(J, argv[i])) : JS_NAN; }
#define M1(name, expr) static jsv m_##name(js *J, jsv t, int argc, jsv *argv) { (void)t; double x = num_arg(J, argc, argv, 0); return V_NUM(expr); }
static double jround(double x) {
    if (jm_isnan(x) || jm_isinf(x)) return x;
    double f = jm_floor(x);
    double r = (x - f >= 0.5) ? f + 1 : f;
    if (r == 0 && (x < 0 || signbit_(x))) return -0.0;
    return r;
}
static double jcbrt(double x) {
    if (x == 0 || jm_isnan(x) || jm_isinf(x)) return x;
    double a = x < 0 ? -x : x;
    double r = jm_exp(jm_log(a) / 3);
    r = r - (r * r * r - a) / (3 * r * r);
    return x < 0 ? -r : r;
}
static double jexpm1(double x) { if (x > -1e-5 && x < 1e-5) return x + x * x / 2 + x * x * x / 6; return jm_exp(x) - 1; }
static double jlog1p(double x) { if (x > -1e-5 && x < 1e-5) return x - x * x / 2 + x * x * x / 3; return jm_log(1 + x); }
static double log_base(double x, double base, double scale) {
    double r = jm_log(x) * scale, whole = jm_floor(r + 0.5);
    return whole > -308 && whole < 308 && jm_pow(base, whole) == x ? whole : r;
}
M1(abs, x < 0 ? -x : (x == 0 ? 0.0 : x))
M1(floor, jm_floor(x)) M1(ceil, jm_ceil(x)) M1(trunc, jm_trunc(x)) M1(round, jround(x))
M1(sqrt, jm_sqrt(x)) M1(cbrt, jcbrt(x)) M1(exp, jm_exp(x)) M1(expm1, jexpm1(x)) M1(log, jm_log(x)) M1(log1p, jlog1p(x))
M1(log2, log_base(x, 2, 1.4426950408889634)) M1(log10, log_base(x, 10, 0.4342944819032518))
M1(sin, jm_sin(x)) M1(cos, jm_cos(x)) M1(tan, jm_tan(x)) M1(atan, jm_atan(x))
M1(asin, (x > 1 || x < -1) ? JS_NAN : jm_atan2(x, jm_sqrt(1 - x * x)))
M1(acos, (x > 1 || x < -1) ? JS_NAN : jm_atan2(jm_sqrt(1 - x * x), x))
M1(sinh, (jm_exp(x) - jm_exp(-x)) / 2) M1(cosh, (jm_exp(x) + jm_exp(-x)) / 2)
M1(tanh, x > 20 ? 1 : x < -20 ? -1 : (jm_exp(2 * x) - 1) / (jm_exp(2 * x) + 1))
M1(asinh, x == 0 ? x : (x < 0 ? -jm_log(-x + jm_sqrt(x * x + 1)) : jm_log(x + jm_sqrt(x * x + 1))))
M1(acosh, x < 1 ? JS_NAN : jm_log(x + jm_sqrt(x * x - 1)))
M1(atanh, (x > 1 || x < -1) ? JS_NAN : 0.5 * jm_log((1 + x) / (1 - x)))
M1(sign, jm_isnan(x) ? JS_NAN : x > 0 ? 1 : x < 0 ? -1 : x)
M1(fround, (double)(float)x)
M1(clz32, (double)(js_touint32(x) ? __builtin_clz(js_touint32(x)) : 32))
static jsv m_atan2(js *J, jsv t, int argc, jsv *argv) { (void)t; return V_NUM(jm_atan2(num_arg(J, argc, argv, 0), num_arg(J, argc, argv, 1))); }
static jsv m_pow(js *J, jsv t, int argc, jsv *argv) { (void)t; return V_NUM(jm_pow(num_arg(J, argc, argv, 0), num_arg(J, argc, argv, 1))); }
static jsv m_imul(js *J, jsv t, int argc, jsv *argv) { (void)t; return V_NUM((double)(i32)((u32)js_toint32(num_arg(J, argc, argv, 0)) * (u32)js_toint32(num_arg(J, argc, argv, 1)))); }
static jsv m_minmax(js *J, int argc, jsv *argv, bool max) {
    double r = max ? -JS_INF : JS_INF;
    bool nan = false;
    for (int i = 0; i < argc; i++) {
        double x = num_arg(J, argc, argv, i);
        if (jm_isnan(x)) nan = true;
        else if (max ? (x > r || (x == 0 && r == 0 && !signbit_(x))) : (x < r || (x == 0 && r == 0 && signbit_(x)))) r = x;
    }
    return V_NUM(nan ? JS_NAN : r);
}
static jsv m_max(js *J, jsv t, int argc, jsv *argv) { (void)t; return m_minmax(J, argc, argv, true); }
static jsv m_min(js *J, jsv t, int argc, jsv *argv) { (void)t; return m_minmax(J, argc, argv, false); }
static jsv m_hypot(js *J, jsv t, int argc, jsv *argv) {
    (void)t;
    double s = 0, bigv = 0;
    for (int i = 0; i < argc; i++) { double x = num_arg(J, argc, argv, i); if (jm_isinf(x)) return V_NUM(JS_INF); if (x < 0) x = -x; if (x > bigv) bigv = x; }
    if (bigv == 0) return V_NUM(0);
    for (int i = 0; i < argc; i++) { double x = num_arg(J, argc, argv, i) / bigv; if (jm_isnan(x)) return V_NUM(JS_NAN); s += x * x; }
    return V_NUM(bigv * jm_sqrt(s));
}
static u64 rng_state = 0x9E3779B97F4A7C15ull;
static jsv m_random(js *J, jsv t, int argc, jsv *argv) {
    (void)J; (void)t; (void)argc; (void)argv;
    u64 x = rng_state;
    x ^= x << 13; x ^= x >> 7; x ^= x << 17;
    rng_state = x;
    return V_NUM((double)(x >> 11) / 9007199254740992.0);
}

void js_init_math(js *J) {
    jsobj *M = js_mkobj(J, O_PLAIN, J->ObjectProto);
    js_defprop(J, J->global, js_istr(J, "Math"), V_OBJ(M), P_HIDDEN);
    static const struct { const char *n; js_native f; int a; } fns[] = {
        {"abs", m_abs, 1}, {"floor", m_floor, 1}, {"ceil", m_ceil, 1}, {"trunc", m_trunc, 1}, {"round", m_round, 1},
        {"sqrt", m_sqrt, 1}, {"cbrt", m_cbrt, 1}, {"exp", m_exp, 1}, {"expm1", m_expm1, 1}, {"log", m_log, 1},
        {"log1p", m_log1p, 1}, {"log2", m_log2, 1}, {"log10", m_log10, 1}, {"sin", m_sin, 1}, {"cos", m_cos, 1},
        {"tan", m_tan, 1}, {"atan", m_atan, 1}, {"asin", m_asin, 1}, {"acos", m_acos, 1}, {"sinh", m_sinh, 1},
        {"cosh", m_cosh, 1}, {"tanh", m_tanh, 1}, {"asinh", m_asinh, 1}, {"acosh", m_acosh, 1}, {"atanh", m_atanh, 1},
        {"sign", m_sign, 1}, {"fround", m_fround, 1}, {"clz32", m_clz32, 1}, {"atan2", m_atan2, 2}, {"pow", m_pow, 2},
        {"imul", m_imul, 2}, {"max", m_max, 2}, {"min", m_min, 2}, {"hypot", m_hypot, 2}, {"random", m_random, 0}, {0, 0, 0}};
    for (int i = 0; fns[i].n; i++) js_method(J, M, fns[i].n, fns[i].f, fns[i].a);
    static const struct { const char *n; double v; } cs[] = {
        {"PI", 3.141592653589793}, {"E", 2.718281828459045}, {"LN2", 0.6931471805599453}, {"LN10", 2.302585092994046},
        {"LOG2E", 1.4426950408889634}, {"LOG10E", 0.4342944819032518}, {"SQRT2", 1.4142135623730951}, {"SQRT1_2", 0.7071067811865476}, {0, 0}};
    for (int i = 0; cs[i].n; i++) js_defprop(J, M, js_istr(J, cs[i].n), V_NUM(cs[i].v), P_HIDDEN | P_RO);
    js_defprop(J, M, J->sym_toStringTag, V_STR(js_istr(J, "Math")), P_HIDDEN);
    double seed = J->host.now ? J->host.now(J->host.u) : 12345;
    rng_state ^= (u64)seed * 0x9E3779B97F4A7C15ull + (u64)(uptr)J;
    if (!rng_state) rng_state = 1;
}

static double this_num(js *J, jsv t) {
    if (t.t == JS_NUM) return t.u.n;
    if (t.t == JS_OBJ && t.u.o->kind == O_BOXED && t.u.o->prim.t == JS_NUM) return t.u.o->prim.u.n;
    js_throwf(J, E_TYPE, "this is not a number");
}
static jsv n_ctor(js *J, jsv t, int argc, jsv *argv) {
    (void)t;
    double v = argc ? js_tonumber(J, argv[0]) : 0;
    if (J->newtarget.t == JS_UNDEF) return V_NUM(v);
    jsobj *proto;
    js_newtarget_proto(J, J->NumberProto, &proto);
    jsobj *o = js_mkobj(J, O_BOXED, proto);
    o->prim = V_NUM(v);
    return V_OBJ(o);
}
static jsv n_tostring(js *J, jsv t, int argc, jsv *argv) {
    double d = this_num(J, t);
    int radix = argc && argv[0].t != JS_UNDEF ? (int)js_tonumber(J, argv[0]) : 10;
    if (radix < 2 || radix > 36) js_throwf(J, E_RANGE, "toString() radix must be between 2 and 36");
    char b[2400];
    int n = js_numfmt_radix(d, radix, b);
    return V_STR(js_mkstr(J, b, n));
}
static jsv n_valueof(js *J, jsv t, int argc, jsv *argv) { (void)argc; (void)argv; return V_NUM(this_num(J, t)); }
static jsv n_tofixed(js *J, jsv t, int argc, jsv *argv) {
    double d = this_num(J, t);
    double f = argc ? js_tointeger(js_tonumber(J, argv[0])) : 0;
    if (f < 0 || f > 100) js_throwf(J, E_RANGE, "toFixed() digits must be between 0 and 100");
    char b[1500];
    int n = js_fixed(d, (int)f, b);
    return V_STR(js_mkstr(J, b, n));
}
static jsv n_toexp(js *J, jsv t, int argc, jsv *argv) {
    double d = this_num(J, t);
    int f = -1;
    if (argc && argv[0].t != JS_UNDEF) {
        double x = js_tointeger(js_tonumber(J, argv[0]));
        if (x < 0 || x > 100) js_throwf(J, E_RANGE, "toExponential() argument must be between 0 and 100");
        f = (int)x;
    }
    char b[1500];
    int n = js_exponential(d, f, b);
    return V_STR(js_mkstr(J, b, n));
}
static jsv n_toprec(js *J, jsv t, int argc, jsv *argv) {
    double d = this_num(J, t);
    if (!argc || argv[0].t == JS_UNDEF) return V_STR(js_tostring(J, V_NUM(d)));
    double p = js_tointeger(js_tonumber(J, argv[0]));
    if (p < 1 || p > 100) js_throwf(J, E_RANGE, "toPrecision() argument must be between 1 and 100");
    char b[1500];
    int n = js_precision(d, (int)p, b);
    return V_STR(js_mkstr(J, b, n));
}
static jsv n_tolocale(js *J, jsv t, int argc, jsv *argv) {
    (void)argc; (void)argv;
    double d = this_num(J, t);
    if (jm_isnan(d) || jm_isinf(d)) return V_STR(js_tostring(J, V_NUM(d)));
    char b[1500], o[2000];
    js_fixed(d, 3, b);
    char *dot = strchr(b, '.');
    if (dot) { char *e = b + strlen(b) - 1; while (e > dot && *e == '0') *e-- = 0; if (e == dot) *e = 0; }
    dot = strchr(b, '.');
    int intlen = dot ? (int)(dot - b) : (int)strlen(b);
    int start = b[0] == '-' ? 1 : 0, k = 0;
    for (int i = 0; i < intlen; i++) {
        o[k++] = b[i];
        int left = intlen - i - 1;
        if (i >= start && left > 0 && left % 3 == 0) o[k++] = ',';
    }
    if (dot) { int l = (int)strlen(dot); memcpy(o + k, dot, l); k += l; }
    o[k] = 0;
    return V_STR(js_mkstr(J, o, k));
}
static jsv n_isfinite(js *J, jsv t, int argc, jsv *argv) { (void)J; (void)t; return V_BOOL(argc && argv[0].t == JS_NUM && !jm_isnan(argv[0].u.n) && !jm_isinf(argv[0].u.n)); }
static jsv n_isnan(js *J, jsv t, int argc, jsv *argv) { (void)J; (void)t; return V_BOOL(argc && argv[0].t == JS_NUM && jm_isnan(argv[0].u.n)); }
static jsv n_isint(js *J, jsv t, int argc, jsv *argv) { (void)J; (void)t; return V_BOOL(argc && argv[0].t == JS_NUM && !jm_isinf(argv[0].u.n) && jm_trunc(argv[0].u.n) == argv[0].u.n); }
static jsv n_issafe(js *J, jsv t, int argc, jsv *argv) {
    (void)J; (void)t;
    if (!argc || argv[0].t != JS_NUM) return V_BOOL(0);
    double d = argv[0].u.n;
    return V_BOOL(!jm_isinf(d) && jm_trunc(d) == d && d <= 9007199254740991.0 && d >= -9007199254740991.0);
}
static jsv g_isnan(js *J, jsv t, int argc, jsv *argv) { (void)t; return V_BOOL(jm_isnan(num_arg(J, argc, argv, 0))); }
static jsv g_isfinite(js *J, jsv t, int argc, jsv *argv) { (void)t; double d = num_arg(J, argc, argv, 0); return V_BOOL(!jm_isnan(d) && !jm_isinf(d)); }
static jsv g_parsefloat(js *J, jsv t, int argc, jsv *argv) {
    (void)t;
    jsstr *s = js_tostring(J, ARG(argc, argv, 0));
    int i = skip_ws(s->s, s->len, 0);
    const char *p = s->s + i;
    int n = s->len - i, sg = (n && (p[0] == '-' || p[0] == '+')) ? 1 : 0;
    if (n - sg >= 8 && !memcmp(p + sg, "Infinity", 8)) return V_NUM(p[0] == '-' ? -JS_INF : JS_INF);
    int used;
    double v = js_strtod(p, n, &used);
    return V_NUM(used ? v : JS_NAN);
}
static jsv g_parseint(js *J, jsv t, int argc, jsv *argv) {
    (void)t;
    jsstr *s = js_tostring(J, ARG(argc, argv, 0));
    int radix = argc > 1 ? js_toint32(js_tonumber(J, argv[1])) : 0;
    int i = skip_ws(s->s, s->len, 0), n = s->len;
    bool neg = false;
    if (i < n && (s->s[i] == '-' || s->s[i] == '+')) { neg = s->s[i] == '-'; i++; }
    if (radix == 0) {
        radix = 10;
        if (i + 1 < n && s->s[i] == '0' && (s->s[i + 1] | 32) == 'x') { radix = 16; i += 2; }
    } else if (radix == 16 && i + 1 < n && s->s[i] == '0' && (s->s[i + 1] | 32) == 'x') i += 2;
    if (radix < 2 || radix > 36) return V_NUM(JS_NAN);
    double v = 0;
    int start = i;
    if (radix == 10) {
        while (i < n && s->s[i] >= '0' && s->s[i] <= '9') i++;
        if (i == start) return V_NUM(JS_NAN);
        int used;
        v = js_strtod(s->s + start, i - start, &used);
    } else {
        for (; i < n; i++) {
            char c = s->s[i];
            int d = c >= '0' && c <= '9' ? c - '0' : (c | 32) >= 'a' && (c | 32) <= 'z' ? (c | 32) - 'a' + 10 : 99;
            if (d >= radix) break;
            v = v * radix + d;
        }
        if (i == start) return V_NUM(JS_NAN);
    }
    return V_NUM(neg ? -v : v);
}

void js_init_number(js *J) {
    jsobj *P = J->NumberProto;
    P->kind = O_BOXED;
    P->prim = V_NUM(0);
    jsv C = js_mkfn(J, "Number", n_ctor, 1);
    js_defprop(J, C.u.o, J->s_prototype, V_OBJ(P), P_HIDDEN | P_RO);
    js_defprop(J, P, J->s_constructor, C, P_HIDDEN);
    js_defprop(J, J->global, js_istr(J, "Number"), C, P_HIDDEN);
    js_method(J, P, "toString", n_tostring, 1);
    js_method(J, P, "toLocaleString", n_tolocale, 0);
    js_method(J, P, "valueOf", n_valueof, 0);
    js_method(J, P, "toFixed", n_tofixed, 1);
    js_method(J, P, "toExponential", n_toexp, 1);
    js_method(J, P, "toPrecision", n_toprec, 1);
    jsobj *c = C.u.o;
    js_method(J, c, "isFinite", n_isfinite, 1);
    js_method(J, c, "isNaN", n_isnan, 1);
    js_method(J, c, "isInteger", n_isint, 1);
    js_method(J, c, "isSafeInteger", n_issafe, 1);
    jsobj *pf = js_method(J, c, "parseFloat", g_parsefloat, 1);
    jsobj *pi = js_method(J, c, "parseInt", g_parseint, 2);
    js_defprop(J, J->global, js_istr(J, "parseFloat"), V_OBJ(pf), P_HIDDEN);
    js_defprop(J, J->global, js_istr(J, "parseInt"), V_OBJ(pi), P_HIDDEN);
    js_method(J, J->global, "isNaN", g_isnan, 1);
    js_method(J, J->global, "isFinite", g_isfinite, 1);
    static const struct { const char *n; double v; } cs[] = {
        {"MAX_SAFE_INTEGER", 9007199254740991.0}, {"MIN_SAFE_INTEGER", -9007199254740991.0}, {"EPSILON", 2.220446049250313e-16},
        {"MAX_VALUE", 1.7976931348623157e308}, {"MIN_VALUE", 5e-324}, {0, 0}};
    for (int i = 0; cs[i].n; i++) js_defprop(J, c, js_istr(J, cs[i].n), V_NUM(cs[i].v), P_HIDDEN | P_RO);
    js_defprop(J, c, js_istr(J, "POSITIVE_INFINITY"), V_NUM(JS_INF), P_HIDDEN | P_RO);
    js_defprop(J, c, js_istr(J, "NEGATIVE_INFINITY"), V_NUM(-JS_INF), P_HIDDEN | P_RO);
    js_defprop(J, c, js_istr(J, "NaN"), V_NUM(JS_NAN), P_HIDDEN | P_RO);
    js_defprop(J, J->global, js_istr(J, "NaN"), V_NUM(JS_NAN), P_HIDDEN | P_RO);
    js_defprop(J, J->global, js_istr(J, "Infinity"), V_NUM(JS_INF), P_HIDDEN | P_RO);
    js_defprop(J, J->global, js_istr(J, "undefined"), JSV_UNDEF, P_HIDDEN | P_RO);
}

static double days_from_civil(double y, int m, int d) {
    y -= m <= 2;
    double era = jm_floor(y / 400);
    double yoe = y - era * 400;
    int mp = (m + 9) % 12;
    double doy = (153 * mp + 2) / 5 + d - 1;
    double doe = yoe * 365 + jm_floor(yoe / 4) - jm_floor(yoe / 100) + doy;
    return era * 146097 + doe - 719468;
}
static void civil_from_days(double z, int *y, int *m, int *d) {
    z += 719468;
    double era = jm_floor(z / 146097);
    double doe = z - era * 146097;
    double yoe = jm_floor((doe - jm_floor(doe / 1460) + jm_floor(doe / 36524) - jm_floor(doe / 146096)) / 365);
    double yy = yoe + era * 400;
    double doy = doe - (365 * yoe + jm_floor(yoe / 4) - jm_floor(yoe / 100));
    int mp = (int)jm_floor((5 * doy + 2) / 153);
    *d = (int)(doy - jm_floor((153 * mp + 2) / 5) + 1);
    *m = mp < 10 ? mp + 3 : mp - 9;
    *y = (int)(yy + (*m <= 2));
}
double js_make_time(double y, double mo, double d, double h, double mi, double s, double ms) {
    if (jm_isnan(y) || jm_isnan(mo) || jm_isnan(d) || jm_isnan(h) || jm_isnan(mi) || jm_isnan(s) || jm_isnan(ms)) return JS_NAN;
    if (jm_isinf(y) || jm_isinf(mo) || jm_isinf(d) || jm_isinf(h) || jm_isinf(mi) || jm_isinf(s) || jm_isinf(ms)) return JS_NAN;
    y = jm_trunc(y);
    mo = jm_trunc(mo);
    double ym = y + jm_floor(mo / 12);
    int mn = (int)(mo - jm_floor(mo / 12) * 12);
    double days = days_from_civil(ym, mn + 1, 1) + jm_trunc(d) - 1;
    double t = days * 86400000.0 + jm_trunc(h) * 3600000.0 + jm_trunc(mi) * 60000.0 + jm_trunc(s) * 1000.0 + jm_trunc(ms);
    if (t > 8.64e15 || t < -8.64e15) return JS_NAN;
    return t;
}
typedef struct { int y, mo, d, h, mi, s, ms, wd; } tparts;
static void split_time(double t, tparts *p) {
    double days = jm_floor(t / 86400000.0);
    double rem = t - days * 86400000.0;
    civil_from_days(days, &p->y, &p->mo, &p->d);
    p->mo--;
    p->h = (int)(rem / 3600000.0);
    p->mi = (int)(jm_fmod(rem, 3600000.0) / 60000.0);
    p->s = (int)(jm_fmod(rem, 60000.0) / 1000.0);
    p->ms = (int)jm_fmod(rem, 1000.0);
    double wd = jm_fmod(days + 4, 7);
    if (wd < 0) wd += 7;
    p->wd = (int)wd;
}
static const char *wdays[] = {"Sun", "Mon", "Tue", "Wed", "Thu", "Fri", "Sat"};
static const char *months[] = {"Jan", "Feb", "Mar", "Apr", "May", "Jun", "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"};

static int num2(const char *p) { return (p[0] - '0') * 10 + (p[1] - '0'); }
static bool dig(char c) { return c >= '0' && c <= '9'; }

static double date_parse(const char *s, int n) {
    int i = 0;
    while (i < n && s[i] == ' ') i++;
    const char *p = s + i;
    int len = n - i;
    while (len && p[len - 1] == ' ') len--;

    {
        int k = 0, sign = 1, y = 0, digits = 0;
        if (len && (p[0] == '+' || p[0] == '-')) { sign = p[0] == '-' ? -1 : 1; k = 1; }
        while (k < len && dig(p[k])) { y = y * 10 + (p[k] - '0'); k++; digits++; }
        if ((digits == 4 || (digits == 6 && sign)) && (k == len || p[k] == '-' || p[k] == 'T')) {
            int mo = 1, d = 1, h = 0, mi = 0, sec = 0, ms = 0, off = 0;
            bool ok = true;
            if (k < len && p[k] == '-') {
                if (k + 3 > len || !dig(p[k + 1]) || !dig(p[k + 2])) ok = false; else { mo = num2(p + k + 1); k += 3; }
                if (ok && k < len && p[k] == '-') { if (k + 3 > len || !dig(p[k + 1]) || !dig(p[k + 2])) ok = false; else { d = num2(p + k + 1); k += 3; } }
            }
            if (ok && k < len && (p[k] == 'T' || p[k] == 't' || p[k] == ' ')) {
                k++;
                if (k + 5 > len || !dig(p[k]) || p[k + 2] != ':') ok = false;
                else {
                    h = num2(p + k); mi = num2(p + k + 3); k += 5;
                    if (k < len && p[k] == ':') { sec = num2(p + k + 1); k += 3;
                        if (k < len && (p[k] == '.' || p[k] == ',')) { k++; int f = 0, nd = 0; while (k < len && dig(p[k])) { if (nd < 3) { f = f * 10 + (p[k] - '0'); nd++; } k++; } while (nd < 3) { f *= 10; nd++; } ms = f; } }
                }
            }
            if (ok && k < len && (p[k] == 'Z' || p[k] == 'z')) k++;
            else if (ok && k < len && (p[k] == '+' || p[k] == '-') && k + 3 <= len) {
                int sg = p[k] == '-' ? -1 : 1, oh = num2(p + k + 1), om = 0;
                k += 3;
                if (k < len && p[k] == ':') k++;
                if (k + 2 <= len && dig(p[k])) { om = num2(p + k); k += 2; }
                off = sg * (oh * 60 + om);
            }
            if (ok && k == len && mo >= 1 && mo <= 12 && d >= 1 && d <= 31 && h <= 24 && mi < 60 && sec < 60)
                return js_make_time(sign * y, mo - 1, d, h, mi, sec, ms) - off * 60000.0;
        }
    }

    int nums[8], nn = 0, mo = -1, off = 0, h = 0, mi = 0, sec = 0;
    bool pm = false, am = false, have_time = false;
    for (int k = 0; k < len;) {
        char c = p[k];
        if (dig(c)) {
            int v = 0;
            while (k < len && dig(p[k])) { v = v * 10 + (p[k] - '0'); k++; }
            if (k < len && p[k] == ':' && !have_time) {
                h = v; k++; mi = 0;
                while (k < len && dig(p[k])) { mi = mi * 10 + (p[k] - '0'); k++; }
                if (k < len && p[k] == ':') { k++; sec = 0; while (k < len && dig(p[k])) { sec = sec * 10 + (p[k] - '0'); k++; } }
                have_time = true;
                continue;
            }
            if (k < len && (p[k] == '/' || p[k] == '-') && nn == 0 && mo < 0) {
                char sep = p[k];
                mo = v - 1; k++;
                int d = 0;
                while (k < len && dig(p[k])) { d = d * 10 + (p[k] - '0'); k++; }
                nums[nn++] = d;
                if (k < len && p[k] == sep) { k++; int y = 0; while (k < len && dig(p[k])) { y = y * 10 + (p[k] - '0'); k++; } nums[nn++] = y; }
                continue;
            }
            if (nn < 8) nums[nn++] = v;
            continue;
        }
        if ((c == '+' || c == '-') && k > 0 && have_time) {
            int sg = c == '-' ? -1 : 1, v = 0, d = 0;
            k++;
            while (k < len && dig(p[k])) { v = v * 10 + (p[k] - '0'); k++; d++; }
            if (k < len && p[k] == ':') { k++; int m2 = 0; while (k < len && dig(p[k])) { m2 = m2 * 10 + (p[k] - '0'); k++; } off = sg * (v * 60 + m2); }
            else off = d <= 2 ? sg * v * 60 : sg * ((v / 100) * 60 + v % 100);
            continue;
        }
        if ((c | 32) >= 'a' && (c | 32) <= 'z') {
            int st = k;
            while (k < len && (((p[k] | 32) >= 'a' && (p[k] | 32) <= 'z') || p[k] == '.')) k++;
            int wl = k - st;
            if (wl >= 3) for (int m = 0; m < 12; m++) if ((p[st] | 32) == (months[m][0] | 32) && (p[st + 1] | 32) == months[m][1] && (p[st + 2] | 32) == months[m][2]) mo = m;
            if (wl == 2 && (p[st] | 32) == 'p' && (p[st + 1] | 32) == 'm') pm = true;
            if (wl == 2 && (p[st] | 32) == 'a' && (p[st + 1] | 32) == 'm') am = true;
            continue;
        }
        k++;
    }
    if (mo < 0 || nn < 2) return JS_NAN;
    int d, y;
    if (nums[0] > 31) { y = nums[0]; d = nums[1]; } else { d = nums[0]; y = nums[1]; }
    if (y < 100) y += y < 50 ? 2000 : 1900;
    if (pm && h < 12) h += 12;
    if (am && h == 12) h = 0;
    return js_make_time(y, mo, d, h, mi, sec, 0) - off * 60000.0;
}

static double host_clock(js *J) { return J->host.now ? jm_floor(J->host.now(J->host.u)) : 0; }
static double this_time(js *J, jsv t) {
    if (t.t == JS_OBJ && t.u.o->kind == O_DATE) return t.u.o->num;
    js_throwf(J, E_TYPE, "this is not a Date object");
}
static jsv date_str(js *J, double t, int kind) {
    if (jm_isnan(t)) { if (kind == 4) js_throwf(J, E_RANGE, "invalid time value"); return V_STR(js_istr(J, "Invalid Date")); }
    tparts p;
    split_time(t, &p);
    char b[120];
    int h12 = p.h % 12 ? p.h % 12 : 12;
    switch (kind) {
    case 0: jsnprintf(b, sizeof b, "%s %s %02d %04d %02d:%02d:%02d GMT+0000 (Coordinated Universal Time)", wdays[p.wd], months[p.mo], p.d, p.y, p.h, p.mi, p.s); break;
    case 1: jsnprintf(b, sizeof b, "%s %s %02d %04d", wdays[p.wd], months[p.mo], p.d, p.y); break;
    case 2: jsnprintf(b, sizeof b, "%02d:%02d:%02d GMT+0000 (Coordinated Universal Time)", p.h, p.mi, p.s); break;
    case 3: jsnprintf(b, sizeof b, "%s, %02d %s %04d %02d:%02d:%02d GMT", wdays[p.wd], p.d, months[p.mo], p.y, p.h, p.mi, p.s); break;
    case 4:
        if (p.y >= 0 && p.y <= 9999) jsnprintf(b, sizeof b, "%04d-%02d-%02dT%02d:%02d:%02d.%03dZ", p.y, p.mo + 1, p.d, p.h, p.mi, p.s, p.ms);
        else jsnprintf(b, sizeof b, "%c%06d-%02d-%02dT%02d:%02d:%02d.%03dZ", p.y < 0 ? '-' : '+', p.y < 0 ? -p.y : p.y, p.mo + 1, p.d, p.h, p.mi, p.s, p.ms);
        break;
    case 5: jsnprintf(b, sizeof b, "%d/%d/%d, %d:%02d:%02d %s", p.mo + 1, p.d, p.y, h12, p.mi, p.s, p.h < 12 ? "AM" : "PM"); break;
    case 6: jsnprintf(b, sizeof b, "%d/%d/%d", p.mo + 1, p.d, p.y); break;
    default: jsnprintf(b, sizeof b, "%d:%02d:%02d %s", h12, p.mi, p.s, p.h < 12 ? "AM" : "PM"); break;
    }
    return V_STR(js_mkstr(J, b, (int)strlen(b)));
}
static jsv d_ctor(js *J, jsv t, int argc, jsv *argv) {
    (void)t;
    if (J->newtarget.t == JS_UNDEF) return date_str(J, host_clock(J), 0);
    double v;
    if (argc == 0) v = host_clock(J);
    else if (argc == 1) {
        jsv a = argv[0];
        if (a.t == JS_OBJ && a.u.o->kind == O_DATE) v = a.u.o->num;
        else {
            a = js_toprimitive(J, a, 0);
            if (a.t == JS_STR) v = date_parse(a.u.s->s, a.u.s->len);
            else { v = js_tonumber(J, a); v = (jm_isnan(v) || v > 8.64e15 || v < -8.64e15) ? JS_NAN : jm_trunc(v); }
        }
    } else {
        double f[7] = {0, 0, 1, 0, 0, 0, 0};
        for (int i = 0; i < 7 && i < argc; i++) f[i] = js_tonumber(J, argv[i]);
        if (!jm_isnan(f[0])) { double yi = jm_trunc(f[0]); if (yi >= 0 && yi <= 99) f[0] = 1900 + yi; }
        v = js_make_time(f[0], f[1], f[2], f[3], f[4], f[5], f[6]);
    }
    jsobj *proto;
    js_newtarget_proto(J, J->DateProto, &proto);
    jsobj *o = js_mkobj(J, O_DATE, proto);
    o->num = v;
    return V_OBJ(o);
}
static jsv d_now(js *J, jsv t, int argc, jsv *argv) { (void)t; (void)argc; (void)argv; return V_NUM(host_clock(J)); }
static jsv d_parse(js *J, jsv t, int argc, jsv *argv) { (void)t; jsstr *s = js_tostring(J, ARG(argc, argv, 0)); return V_NUM(date_parse(s->s, s->len)); }
static jsv d_utc(js *J, jsv t, int argc, jsv *argv) {
    (void)t;
    double f[7] = {JS_NAN, 0, 1, 0, 0, 0, 0};
    for (int i = 0; i < 7 && i < argc; i++) f[i] = js_tonumber(J, argv[i]);
    if (!jm_isnan(f[0])) { double yi = jm_trunc(f[0]); if (yi >= 0 && yi <= 99) f[0] = 1900 + yi; }
    return V_NUM(js_make_time(f[0], f[1], f[2], f[3], f[4], f[5], f[6]));
}
static jsv d_get(js *J, jsv t, int argc, jsv *argv) {
    (void)argc; (void)argv;
    double v = this_time(J, t);
    int which = (int)J->callee_data.u.n;
    if (jm_isnan(v)) return V_NUM(JS_NAN);
    if (which == 0) return V_NUM(v);
    if (which == 9) return V_NUM(0);
    tparts p;
    split_time(v, &p);
    int r[] = {0, p.y, p.mo, p.d, p.wd, p.h, p.mi, p.s, p.ms, 0, p.y - 1900};
    return V_NUM(r[which]);
}
static jsv d_set(js *J, jsv t, int argc, jsv *argv) {
    double v = this_time(J, t);
    int which = (int)J->callee_data.u.n;
    if (which == 0) {
        double x = js_tonumber(J, ARG(argc, argv, 0));
        t.u.o->num = (jm_isnan(x) || x > 8.64e15 || x < -8.64e15) ? JS_NAN : jm_trunc(x);
        return V_NUM(t.u.o->num);
    }
    if (jm_isnan(v)) { if (which != 1) return V_NUM(JS_NAN); v = 0; }
    tparts p;
    split_time(v, &p);
    double f[7] = {p.y, p.mo, p.d, p.h, p.mi, p.s, p.ms};
    int first = which - 1;
    static const int maxn[] = {3, 2, 1, 4, 3, 2, 1};
    for (int i = 0; i < maxn[first] && i < argc; i++) f[first + i] = js_tonumber(J, argv[i]);
    if (!argc) f[first] = JS_NAN;
    t.u.o->num = js_make_time(f[0], f[1], f[2], f[3], f[4], f[5], f[6]);
    return V_NUM(t.u.o->num);
}
static jsv d_str(js *J, jsv t, int argc, jsv *argv) { (void)argc; (void)argv; return date_str(J, this_time(J, t), (int)J->callee_data.u.n); }
static jsv d_tojson(js *J, jsv t, int argc, jsv *argv) {
    (void)argc; (void)argv;
    jsv p = js_toprimitive(J, t, 1);
    if (p.t == JS_NUM && (jm_isnan(p.u.n) || jm_isinf(p.u.n))) return JSV_NULL;
    jsv f = js_getp(J, t, js_istr(J, "toISOString"));
    return js_callv(J, f, t, 0, NULL);
}
static jsv d_toprim(js *J, jsv t, int argc, jsv *argv) {
    jsstr *h = argc && argv[0].t == JS_STR ? argv[0].u.s : NULL;
    bool num = h && !strcmp(h->s, "number");
    jsstr *order[2] = {num ? J->s_valueOf : J->s_toString, num ? J->s_toString : J->s_valueOf};
    for (int i = 0; i < 2; i++) {
        jsv f = js_getp(J, t, order[i]);
        if (IS_CALLABLE(f)) { jsv r = js_callv(J, f, t, 0, NULL); if (r.t != JS_OBJ) return r; }
    }
    js_throwf(J, E_TYPE, "cannot convert a Date to a primitive value");
}

void js_init_date(js *J) {
    jsobj *P = J->DateProto;
    jsv C = js_mkfn(J, "Date", d_ctor, 7);
    js_defprop(J, C.u.o, J->s_prototype, V_OBJ(P), P_HIDDEN | P_RO);
    js_defprop(J, P, J->s_constructor, C, P_HIDDEN);
    js_defprop(J, J->global, js_istr(J, "Date"), C, P_HIDDEN);
    js_method(J, C.u.o, "now", d_now, 0);
    js_method(J, C.u.o, "parse", d_parse, 1);
    js_method(J, C.u.o, "UTC", d_utc, 7);
    static const char *gets[] = {"getTime", "getFullYear", "getMonth", "getDate", "getDay", "getHours", "getMinutes", "getSeconds", "getMilliseconds", "getTimezoneOffset", "getYear"};
    for (int i = 0; i < 11; i++) {
        js_method(J, P, gets[i], d_get, 0)->data = V_NUM(i);
        if (i >= 1 && i <= 8) { char n[40]; jsnprintf(n, sizeof n, "getUTC%s", gets[i] + 3); js_method(J, P, n, d_get, 0)->data = V_NUM(i); }
    }
    js_method(J, P, "valueOf", d_get, 0)->data = V_NUM(0);
    static const char *sets[] = {"setTime", "setFullYear", "setMonth", "setDate", "setHours", "setMinutes", "setSeconds", "setMilliseconds"};
    for (int i = 0; i < 8; i++) {
        js_method(J, P, sets[i], d_set, 1)->data = V_NUM(i);
        if (i >= 1) { char n[40]; jsnprintf(n, sizeof n, "setUTC%s", sets[i] + 3); js_method(J, P, n, d_set, 1)->data = V_NUM(i); }
    }
    static const struct { const char *n; int k; } strs[] = {{"toString", 0}, {"toDateString", 1}, {"toTimeString", 2}, {"toUTCString", 3},
        {"toGMTString", 3}, {"toISOString", 4}, {"toLocaleString", 5}, {"toLocaleDateString", 6}, {"toLocaleTimeString", 7}, {0, 0}};
    for (int i = 0; strs[i].n; i++) js_method(J, P, strs[i].n, d_str, 0)->data = V_NUM(strs[i].k);
    js_method(J, P, "toJSON", d_tojson, 1);
    js_defprop(J, P, J->sym_toPrimitive, js_mkfn(J, "[Symbol.toPrimitive]", d_toprim, 1), P_HIDDEN);
}
