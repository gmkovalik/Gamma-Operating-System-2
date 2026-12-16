#include "jsint.h"

static const char URI_MARKS[] = "-_.!~*'()";
static const char URI_RESERVED[] = ";,/?:@&=+$#";
static const char ESCAPE_KEEP[] = "@*_+-./";
static const char BASE64[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
static const char HEX[] = "0123456789ABCDEF";

static bool is_alnum(char c) { return (c >= '0' && c <= '9') || ((c | 32) >= 'a' && (c | 32) <= 'z'); }
static bool in_set(const char *set, char c) { return c && strchr(set, c); }
static int hex_value(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    c |= 32;
    return c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1;
}
static int hex_run(const char *p, const char *end, int count) {
    if (end - p < count) return -1;
    int v = 0;
    for (int i = 0; i < count; i++) {
        int d = hex_value(p[i]);
        if (d < 0) return -1;
        v = v * 16 + d;
    }
    return v;
}
static void put_percent(sbuf *b, u8 c) { sb_putc(b, '%'); sb_putc(b, HEX[c >> 4]); sb_putc(b, HEX[c & 15]); }

static jsv encode(js *J, jsv v, bool whole) {
    jsstr *s = js_tostring(J, v);
    sbuf b = {0, 0, 0, J};
    for (int i = 0; i < s->len; i++) {
        char c = s->s[i];
        if (is_alnum(c) || in_set(URI_MARKS, c) || (whole && in_set(URI_RESERVED, c))) sb_putc(&b, c);
        else put_percent(&b, (u8)c);
    }
    return V_STR(sb_done(&b));
}

static int sequence_length(u8 c) { return c < 0x80 ? 1 : c >= 0xC2 && c < 0xE0 ? 2 : c >= 0xE0 && c < 0xF0 ? 3 : c >= 0xF0 && c < 0xF5 ? 4 : 0; }

static jsv decode(js *J, jsv v, bool whole) {
    jsstr *s = js_tostring(J, v);
    sbuf b = {0, 0, 0, J};
    const char *p = s->s, *end = p + s->len;
    while (p < end) {
        if (*p != '%') { sb_putc(&b, *p++); continue; }
        int first = hex_run(p + 1, end, 2);
        int n = first < 0 ? 0 : sequence_length((u8)first);
        char bytes[4];
        bool ok = n > 0;
        for (int i = 0; ok && i < n; i++) {
            const char *q = p + i * 3;
            int c = q < end && *q == '%' ? hex_run(q + 1, end, 2) : -1;
            ok = c >= 0 && (!i || (c & 0xC0) == 0x80);
            bytes[i] = (char)c;
        }
        if (!ok) { sb_free(&b); js_throwf(J, E_URI, "the address is malformed"); }
        if (whole && n == 1 && in_set(URI_RESERVED, bytes[0])) sb_put(&b, p, 3);
        else sb_put(&b, bytes, n);
        p += n * 3;
    }
    return V_STR(sb_done(&b));
}

NATIVE(uri_encode) { return encode(J, ARG(argc, argv, 0), true); }
NATIVE(uri_encodepart) { return encode(J, ARG(argc, argv, 0), false); }
NATIVE(uri_decode) { return decode(J, ARG(argc, argv, 0), true); }
NATIVE(uri_decodepart) { return decode(J, ARG(argc, argv, 0), false); }

NATIVE(uri_escape) {
    jsstr *s = js_tostring(J, ARG(argc, argv, 0));
    sbuf b = {0, 0, 0, J};
    int n = js_ulen(s);
    for (int i = 0; i < n; i++) {
        u32 u = js_uat(s, i);
        if (u < 0x80 && (is_alnum((char)u) || in_set(ESCAPE_KEEP, (char)u))) sb_putc(&b, (char)u);
        else if (u < 0x100) put_percent(&b, (u8)u);
        else {
            sb_puts(&b, "%u");
            for (int shift = 12; shift >= 0; shift -= 4) sb_putc(&b, HEX[u >> shift & 15]);
        }
    }
    return V_STR(sb_done(&b));
}
NATIVE(uri_unescape) {
    jsstr *s = js_tostring(J, ARG(argc, argv, 0));
    sbuf b = {0, 0, 0, J};
    const char *p = s->s, *end = p + s->len;
    while (p < end) {
        bool wide = end - p >= 6 && p[0] == '%' && p[1] == 'u';
        int v = *p != '%' ? -1 : wide ? hex_run(p + 2, end, 4) : hex_run(p + 1, end, 2);
        if (v < 0) { sb_putc(&b, *p++); continue; }
        p += wide ? 6 : 3;
        if (v >= 0xD800 && v < 0xDC00 && end - p >= 6 && p[0] == '%' && p[1] == 'u') {
            int low = hex_run(p + 2, end, 4);
            if (low >= 0xDC00 && low < 0xE000) { v = 0x10000 + ((v - 0xD800) << 10) + (low - 0xDC00); p += 6; }
        }
        char bytes[4];
        sb_put(&b, bytes, js_utf8((u32)v, bytes));
    }
    return V_STR(sb_done(&b));
}

NATIVE(base64_encode) {
    jsstr *s = js_tostring(J, ARG(argc, argv, 0));
    sbuf b = {0, 0, 0, J};
    u32 bits = 0;
    int held = 0, count = 0;
    for (int i = 0; i < s->len;) {
        int used;
        u32 c = js_utf8_dec(s->s + i, s->len - i, &used);
        if (c > 0xFF) { sb_free(&b); js_throwf(J, E_ERROR, "btoa: the text has characters outside Latin-1"); }
        bits = bits << 8 | c;
        i += used;
        count++;
        for (held += 8; held >= 6; held -= 6) sb_putc(&b, BASE64[bits >> (held - 6) & 63]);
    }
    if (held) sb_putc(&b, BASE64[bits << (6 - held) & 63]);
    while (count++ % 3) sb_putc(&b, '=');
    return V_STR(sb_done(&b));
}
NATIVE(base64_decode) {
    jsstr *s = js_tostring(J, ARG(argc, argv, 0));
    sbuf b = {0, 0, 0, J};
    u32 bits = 0;
    int held = 0, digits = 0, pads = 0;
    for (int i = 0; i < s->len; i++) {
        char c = s->s[i];
        if (c == ' ' || (c >= '\t' && c <= '\r')) continue;
        if (c == '=') { pads++; continue; }
        const char *hit = in_set(BASE64, c) ? strchr(BASE64, c) : NULL;
        if (!hit || pads) { sb_free(&b); js_throwf(J, E_ERROR, "atob: the text is not valid base64"); }
        bits = bits << 6 | (u32)(hit - BASE64);
        digits++;
        held += 6;
        if (held < 8) continue;
        held -= 8;
        char bytes[4];
        sb_put(&b, bytes, js_utf8(bits >> held & 0xFF, bytes));
    }
    if (digits % 4 == 1 || pads > 2 || (pads && (digits + pads) % 4)) { sb_free(&b); js_throwf(J, E_ERROR, "atob: the text is not valid base64"); }
    return V_STR(sb_done(&b));
}

void js_init_uri(js *J) {
    static const method_t methods[] = {
        {"encodeURI", uri_encode, 1}, {"encodeURIComponent", uri_encodepart, 1}, {"decodeURI", uri_decode, 1}, {"decodeURIComponent", uri_decodepart, 1},
        {"escape", uri_escape, 1}, {"unescape", uri_unescape, 1}, {"btoa", base64_encode, 1}, {"atob", base64_decode, 1}, {0}};
    js_methods(J, J->global, methods);
}
