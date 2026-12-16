#include "gamma.h"
#include <stdarg.h>

#if !defined(__aarch64__)
void *memset(void *d, int c, usize n) {
    u8 *p = d;
    __asm__ volatile("rep stosb" : "+D"(p), "+c"(n) : "a"(c) : "memory");
    return d;
}
void *memcpy(void *d, const void *s, usize n) {
    void *r = d;
    __asm__ volatile("rep movsb" : "+D"(d), "+S"(s), "+c"(n) : : "memory");
    return r;
}
void *memmove(void *d, const void *s, usize n) {
    u8 *dp = d;
    const u8 *sp = s;
    if (dp == sp || !n) return d;
    if (dp < sp || dp >= sp + n) return memcpy(d, s, n);
    const u8 *s2 = sp + n - 1;
    u8 *d2 = dp + n - 1;
    __asm__ volatile("std; rep movsb; cld" : "+D"(d2), "+S"(s2), "+c"(n) : : "memory");
    return d;
}
#endif

int memcmp(const void *a, const void *b, usize n) {
    const u8 *x = a, *y = b;
    for (usize i = 0; i < n; i++) if (x[i] != y[i]) return x[i] - y[i];
    return 0;
}
usize strlen(const char *s) { usize n = 0; while (s[n]) n++; return n; }
int strcmp(const char *a, const char *b) { while (*a && *a == *b) { a++; b++; } return (u8)*a - (u8)*b; }
int strncmp(const char *a, const char *b, usize n) {
    for (usize i = 0; i < n; i++) { if (a[i] != b[i] || !a[i]) return (u8)a[i] - (u8)b[i]; }
    return 0;
}
int tolower(int c) { return (c >= 'A' && c <= 'Z') ? c + 32 : c; }
int toupper(int c) { return (c >= 'a' && c <= 'z') ? c - 32 : c; }
int isspace(int c) { return c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\f' || c == '\v'; }
int isdigit(int c) { return c >= '0' && c <= '9'; }
int isalpha(int c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'); }
int isalnum(int c) { return isalpha(c) || isdigit(c); }
int strcasecmp(const char *a, const char *b) {
    while (*a && tolower(*a) == tolower(*b)) { a++; b++; }
    return tolower((u8)*a) - tolower((u8)*b);
}
int strncasecmp(const char *a, const char *b, usize n) {
    for (usize i = 0; i < n; i++) {
        int x = tolower((u8)a[i]), y = tolower((u8)b[i]);
        if (x != y || !x) return x - y;
    }
    return 0;
}
void strlcpy(char *d, const char *s, usize n) {
    if (!n) return;
    usize i = 0;
    for (; i + 1 < n && s[i]; i++) d[i] = s[i];
    d[i] = 0;
}
void strlcat(char *d, const char *s, usize n) {
    usize l = strlen(d);
    if (l < n) strlcpy(d + l, s, n - l);
}
char *strchr(const char *s, int c) {
    for (; *s; s++) if (*s == (char)c) return (char *)s;
    return c ? NULL : (char *)s;
}
char *strndup(const char *s, usize n) {
    usize l = 0;
    while (l < n && s[l]) l++;
    char *r = kmalloc(l + 1);
    memcpy(r, s, l);
    r[l] = 0;
    return r;
}
char *strdup(const char *s) { return strndup(s, strlen(s)); }
bool starts_with(const char *s, const char *p) { return strncmp(s, p, strlen(p)) == 0; }
bool ends_with_ci(const char *s, const char *p) {
    usize a = strlen(s), b = strlen(p);
    return a >= b && strcasecmp(s + a - b, p) == 0;
}
i64 atoi64(const char *s) {
    i64 v = 0;
    int neg = 0;
    while (isspace(*s)) s++;
    if (*s == '-') { neg = 1; s++; } else if (*s == '+') s++;
    while (isdigit(*s)) v = v * 10 + (*s++ - '0');
    return neg ? -v : v;
}

#if GAMMA_BITS == 32
static u64 udivmod(u64 n, u64 d, u64 *rem) {
    if (d == 0) { if (rem) *rem = 0; return 0; }
    if ((n >> 32) == 0 && (d >> 32) == 0) {
        u32 q = (u32)n / (u32)d;
        if (rem) *rem = (u32)n % (u32)d;
        return q;
    }
    u64 q = 0, r = 0;
    for (int i = 63; i >= 0; i--) {
        r = (r << 1) | ((n >> i) & 1);
        if (r >= d) { r -= d; q |= 1ull << i; }
    }
    if (rem) *rem = r;
    return q;
}
u64 __udivdi3(u64 n, u64 d) { return udivmod(n, d, 0); }
u64 __umoddi3(u64 n, u64 d) { u64 r; udivmod(n, d, &r); return r; }
i64 __divdi3(i64 n, i64 d) {
    int neg = (n < 0) ^ (d < 0);
    u64 q = udivmod(n < 0 ? -(u64)n : (u64)n, d < 0 ? -(u64)d : (u64)d, 0);
    return neg ? -(i64)q : (i64)q;
}
i64 __moddi3(i64 n, i64 d) {
    u64 r;
    udivmod(n < 0 ? -(u64)n : (u64)n, d < 0 ? -(u64)d : (u64)d, &r);
    return n < 0 ? -(i64)r : (i64)r;
}
#endif

void *memchr(const void *p, int c, usize n) {
    const u8 *b = p;
    for (; n; n--, b++) if (*b == (u8)c) return (void *)b;
    return NULL;
}

int vsnprintf(char *buf, usize n, const char *fmt, va_list ap) {
    usize o = 0;
#define PUT(ch) do { if (o + 1 < n) buf[o] = (ch); o++; } while (0)
    for (; *fmt; fmt++) {
        if (*fmt != '%') { PUT(*fmt); continue; }
        fmt++;
        int left = 0, zero = 0, width = 0, lng = 0;
        for (;; fmt++) {
            if (*fmt == '-') left = 1;
            else if (*fmt == '0') zero = 1;
            else break;
        }
        while (isdigit(*fmt)) width = width * 10 + (*fmt++ - '0');
        int precision = -1;
        if (*fmt == '.') {
            precision = 0;
            if (*++fmt == '*') { precision = va_arg(ap, int); fmt++; }
            else while (isdigit(*fmt)) precision = precision * 10 + (*fmt++ - '0');
        }
        while (*fmt == 'l') { lng++; fmt++; }
        char tmp[32];
        const char *s = tmp;
        int len = 0;
        switch (*fmt) {
        case 'd': case 'i': {
            i64 v = lng >= 2 ? va_arg(ap, i64) : va_arg(ap, int);
            u64 u = v < 0 ? -(u64)v : (u64)v;
            int p = 31;
            tmp[p] = 0;
            do { tmp[--p] = '0' + u % 10; u /= 10; } while (u);
            if (v < 0) tmp[--p] = '-';
            s = tmp + p; len = 31 - p;
            break;
        }
        case 'u': case 'x': case 'X': {
            u64 u = lng >= 2 ? va_arg(ap, u64) : va_arg(ap, unsigned);
            int base = *fmt == 'u' ? 10 : 16;
            const char *dg = *fmt == 'x' ? "0123456789abcdef" : "0123456789ABCDEF";
            int p = 31;
            tmp[p] = 0;
            do { tmp[--p] = dg[u % base]; u /= base; } while (u);
            s = tmp + p; len = 31 - p;
            break;
        }
        case 's': s = va_arg(ap, const char *); if (!s) s = "(null)"; zero = 0;
            if (precision < 0) len = strlen(s);
            else while (len < precision && s[len]) len++;
            break;
        case 'c': tmp[0] = (char)va_arg(ap, int); tmp[1] = 0; len = 1; break;
        case '%': tmp[0] = '%'; tmp[1] = 0; len = 1; break;
        default: tmp[0] = *fmt; tmp[1] = 0; len = 1; break;
        }
        int pad = width > len ? width - len : 0;
        if (!left) while (pad-- > 0) PUT(zero ? '0' : ' ');
        for (int i = 0; i < len; i++) PUT(s[i]);
        if (left) while (pad-- > 0) PUT(' ');
    }
    if (n) buf[o < n ? o : n - 1] = 0;
    return (int)o;
#undef PUT
}
int snprintf(char *buf, usize n, const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    int r = vsnprintf(buf, n, fmt, ap);
    va_end(ap);
    return r;
}

u32 utf8_next(const char **sp) {
    const u8 *s = (const u8 *)*sp;
    u32 c = *s;
    if (c < 0x80) { *sp += 1; return c; }
    if ((c & 0xE0) == 0xC0 && (s[1] & 0xC0) == 0x80) { *sp += 2; return ((c & 0x1F) << 6) | (s[1] & 0x3F); }
    if ((c & 0xF0) == 0xE0 && (s[1] & 0xC0) == 0x80 && (s[2] & 0xC0) == 0x80) {
        *sp += 3; return ((c & 0x0F) << 12) | ((s[1] & 0x3F) << 6) | (s[2] & 0x3F);
    }
    if ((c & 0xF8) == 0xF0 && (s[1] & 0xC0) == 0x80 && (s[2] & 0xC0) == 0x80 && (s[3] & 0xC0) == 0x80) { *sp += 4; return '?'; }
    *sp += 1;
    return '?';
}
int utf8_prev_len(const char *start, const char *p) {
    int n = 0;
    do { p--; n++; } while (p > start && ((u8)*p & 0xC0) == 0x80);
    return n;
}
int utf8_put(char *o, u32 cp) {
    if (cp < 0x80) { o[0] = cp; return 1; }
    if (cp < 0x800) { o[0] = 0xC0 | (cp >> 6); o[1] = 0x80 | (cp & 0x3F); return 2; }
    o[0] = 0xE0 | (cp >> 12); o[1] = 0x80 | ((cp >> 6) & 0x3F); o[2] = 0x80 | (cp & 0x3F);
    return 3;
}

void fmt_size(char *buf, usize n, u64 b) {
    if (b < 1024) snprintf(buf, n, "%u bytes", (u32)b);
    else if (b < (1ull << 20)) snprintf(buf, n, "%u KB", (u32)((b + 512) >> 10));
    else if (b < (1ull << 30)) snprintf(buf, n, "%u MB", (u32)((b + (1 << 19)) >> 20));
    else snprintf(buf, n, "%u.%u GB", (u32)(b >> 30), (u32)(((b & ((1 << 30) - 1)) * 10) >> 30));
}

char *strrchr(const char *s, int c) {
    const char *last = NULL;
    for (;; s++) { if (*s == (char)c) last = s; if (!*s) return (char *)last; }
}

char *strstr(const char *h, const char *n) {
    usize k = strlen(n);
    for (; *h; h++) if (!strncmp(h, n, k)) return (char *)h;
    return k ? NULL : (char *)h;
}

usize strcspn(const char *s, const char *set) {
    usize n = 0;
    while (s[n] && !strchr(set, s[n])) n++;
    return n;
}
