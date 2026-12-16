#include "jsint.h"

static jsstr *this_str(js *J, jsv t) {
    if (t.t == JS_STR) return t.u.s;
    if (IS_NULLISH(t)) js_throwf(J, E_TYPE, "String.prototype method called on null or undefined");
    if (t.t == JS_OBJ && t.u.o->kind == O_BOXED && t.u.o->prim.t == JS_STR) return t.u.o->prim.u.s;
    return js_tostring(J, t);
}
static jsstr *arg_str(js *J, int argc, jsv *argv, int i) { return js_tostring(J, ARG(argc, argv, i)); }
static int find_bytes(const char *h, int hn, const char *n, int nn, int from) {
    if (nn == 0) return from <= hn ? from : -1;
    for (int i = from; i + nn <= hn; i++) if (h[i] == n[0] && !memcmp(h + i, n, nn)) return i;
    return -1;
}
NATIVE(s_ctor) {
    jsstr *s;
    if (!argc) s = J->s_empty;
    else if (argv[0].t == JS_SYM && J->newtarget.t == JS_UNDEF) {
        char b[300];
        jsnprintf(b, sizeof b, "Symbol(%s)", argv[0].u.s->s);
        s = js_mkstr(J, b, (int)strlen(b));
    } else s = js_tostring(J, argv[0]);
    if (J->newtarget.t == JS_UNDEF) return V_STR(s);
    jsobj *proto;
    js_newtarget_proto(J, J->StringProto, &proto);
    jsobj *o = js_mkobj(J, O_BOXED, proto);
    o->prim = V_STR(s);
    return V_OBJ(o);
}
static void put_unit(sbuf *b, u32 *pending, u32 u) {

    char t[4];
    if (*pending) {
        if (u >= 0xDC00 && u < 0xE000) { sb_put(b, t, js_utf8(0x10000 + ((*pending - 0xD800) << 10) + (u - 0xDC00), t)); *pending = 0; return; }
        sb_put(b, t, js_utf8(*pending, t));
        *pending = 0;
    }
    if (u >= 0xD800 && u < 0xDC00) { *pending = u; return; }
    if (u != 0xFFFFFFFF) sb_put(b, t, js_utf8(u, t));
}
NATIVE(s_fromcharcode) {
    sbuf b = {0, 0, 0, J};
    u32 pend = 0;
    for (int i = 0; i < argc; i++) put_unit(&b, &pend, js_touint32(js_tonumber(J, argv[i])) & 0xFFFF);
    put_unit(&b, &pend, 0xFFFFFFFF);
    return V_STR(sb_done(&b));
}
NATIVE(s_fromcodepoint) {
    sbuf b = {0, 0, 0, J};
    for (int i = 0; i < argc; i++) {
        double d = js_tonumber(J, argv[i]);
        if (d < 0 || d > 0x10FFFF || d != jm_floor(d)) { sb_free(&b); js_throwf(J, E_RANGE, "invalid code point"); }
        char t[4];
        sb_put(&b, t, js_utf8((u32)d, t));
    }
    return V_STR(sb_done(&b));
}
NATIVE(s_raw) {
    jsv strs = js_getp(J, ARG(argc, argv, 0), js_istr(J, "raw"));
    double n = js_lengthof(J, strs);
    jsstr *r = J->s_empty;
    for (double i = 0; i < n; i++) {
        r = js_concat(J, r, js_tostring(J, js_getindex(J, strs, i)));
        if (i + 1 < n && i + 1 < argc) r = js_concat(J, r, js_tostring(J, argv[(int)i + 1]));
    }
    return V_STR(r);
}
NATIVE(s_tostring) {
    if (t.t == JS_STR) return t;
    if (t.t == JS_OBJ && t.u.o->kind == O_BOXED && t.u.o->prim.t == JS_STR) return t.u.o->prim;
    js_throwf(J, E_TYPE, "String.prototype.toString needs a string");
}
NATIVE(s_charat) {
    jsstr *s = this_str(J, t);
    double i = js_tointeger(js_tonumber(J, ARG(argc, argv, 0)));
    if (i < 0 || i >= js_ulen(s)) return V_STR(J->s_empty);
    return V_STR(js_usub(J, s, (int)i, (int)i + 1));
}
NATIVE(s_charcodeat) {
    jsstr *s = this_str(J, t);
    double i = js_tointeger(js_tonumber(J, ARG(argc, argv, 0)));
    if (i < 0 || i >= js_ulen(s)) return V_NUM(JS_NAN);
    return V_NUM(js_uat(s, (int)i));
}
NATIVE(s_codepointat) {
    jsstr *s = this_str(J, t);
    double i = js_tointeger(js_tonumber(J, ARG(argc, argv, 0)));
    int n = js_ulen(s);
    if (i < 0 || i >= n) return JSV_UNDEF;
    u32 a = js_uat(s, (int)i);
    if (a >= 0xD800 && a < 0xDC00 && i + 1 < n) {
        u32 b = js_uat(s, (int)i + 1);
        if (b >= 0xDC00 && b < 0xE000) return V_NUM(0x10000 + ((a - 0xD800) << 10) + (b - 0xDC00));
    }
    return V_NUM(a);
}
NATIVE(s_at) {
    jsstr *s = this_str(J, t);
    double n = js_ulen(s), i = js_tointeger(js_tonumber(J, ARG(argc, argv, 0)));
    if (i < 0) i += n;
    if (i < 0 || i >= n) return JSV_UNDEF;
    return V_STR(js_usub(J, s, (int)i, (int)i + 1));
}
NATIVE(s_indexof) {
    jsstr *s = this_str(J, t), *x = arg_str(J, argc, argv, 0);
    double n = js_ulen(s), p = js_tointeger(js_tonumber(J, ARG(argc, argv, 1)));
    if (p < 0) p = 0;
    if (p > n) p = n;
    int at = find_bytes(s->s, s->len, x->s, x->len, js_uoff(s, (int)p));
    return V_NUM(at < 0 ? -1 : js_uidx(s, at));
}
NATIVE(s_lastindexof) {
    jsstr *s = this_str(J, t), *x = arg_str(J, argc, argv, 0);
    double n = js_ulen(s), p = n;
    if (argc > 1) { double d = js_tonumber(J, argv[1]); if (!jm_isnan(d)) p = js_tointeger(d); }
    if (p < 0) p = 0;
    if (p > n) p = n;
    int lim = js_uoff(s, (int)p);
    for (int i = lim; i >= 0; i--) if (i + x->len <= s->len && !memcmp(s->s + i, x->s, x->len)) return V_NUM(js_uidx(s, i));
    return V_NUM(-1);
}
NATIVE(s_includes) {
    jsstr *s = this_str(J, t);
    if (ARG(argc, argv, 0).t == JS_OBJ && ARG(argc, argv, 0).u.o->kind == O_REGEXP) js_throwf(J, E_TYPE, "the argument must not be a regular expression");
    jsstr *x = arg_str(J, argc, argv, 0);
    double p = js_tointeger(js_tonumber(J, ARG(argc, argv, 1)));
    if (p < 0) p = 0;
    if (p > js_ulen(s)) p = js_ulen(s);
    return V_BOOL(find_bytes(s->s, s->len, x->s, x->len, js_uoff(s, (int)p)) >= 0);
}
NATIVE(s_startswith) {
    jsstr *s = this_str(J, t), *x = arg_str(J, argc, argv, 0);
    double p = js_tointeger(js_tonumber(J, ARG(argc, argv, 1)));
    if (p < 0) p = 0;
    if (p > js_ulen(s)) p = js_ulen(s);
    int o = js_uoff(s, (int)p);
    return V_BOOL(o + x->len <= s->len && !memcmp(s->s + o, x->s, x->len));
}
NATIVE(s_endswith) {
    jsstr *s = this_str(J, t), *x = arg_str(J, argc, argv, 0);
    double n = js_ulen(s), e = ARG(argc, argv, 1).t == JS_UNDEF ? n : js_tointeger(js_tonumber(J, argv[1]));
    if (e < 0) e = 0;
    if (e > n) e = n;
    int o = js_uoff(s, (int)e);
    return V_BOOL(o - x->len >= 0 && !memcmp(s->s + o - x->len, x->s, x->len));
}
NATIVE(s_slice) {
    jsstr *s = this_str(J, t);
    double n = js_ulen(s);
    double a = js_relindex(J, ARG(argc, argv, 0), n, 0), b = js_relindex(J, ARG(argc, argv, 1), n, n);
    if (b <= a) return V_STR(J->s_empty);
    return V_STR(js_usub(J, s, (int)a, (int)b));
}
NATIVE(s_substring) {
    jsstr *s = this_str(J, t);
    double n = js_ulen(s);
    double a = js_tointeger(js_tonumber(J, ARG(argc, argv, 0)));
    double b = ARG(argc, argv, 1).t == JS_UNDEF ? n : js_tointeger(js_tonumber(J, argv[1]));
    if (a < 0) a = 0; if (a > n) a = n;
    if (b < 0) b = 0; if (b > n) b = n;
    if (a > b) { double x = a; a = b; b = x; }
    return V_STR(js_usub(J, s, (int)a, (int)b));
}
NATIVE(s_substr) {
    jsstr *s = this_str(J, t);
    double n = js_ulen(s);
    double a = js_relindex(J, ARG(argc, argv, 0), n, 0);
    double l = ARG(argc, argv, 1).t == JS_UNDEF ? n - a : js_tointeger(js_tonumber(J, argv[1]));
    if (l > n - a) l = n - a;
    if (l <= 0) return V_STR(J->s_empty);
    return V_STR(js_usub(J, s, (int)a, (int)(a + l)));
}
static u32 up1(u32 c) {
    if (c >= 'a' && c <= 'z') return c - 32;
    if (c < 0x80) return c;
    if ((c >= 0xE0 && c <= 0xFE && c != 0xF7)) return c - 32;
    if (c == 0xFF) return 0x178;
    if (c == 0xB5) return 0x39C;
    if (c >= 0x100 && c <= 0x17F) {
        if ((c >= 0x139 && c <= 0x148) || (c >= 0x179 && c <= 0x17E)) return (c & 1) ? c : c - 1;
        if (c != 0x131 && c != 0x138 && c != 0x149 && c != 0x17F) return (c & 1) ? c - 1 : c;
        return c;
    }
    if (c >= 0x3B1 && c <= 0x3C9 && c != 0x3C2) return c - 32;
    if (c == 0x3C2) return 0x3A3;
    if (c >= 0x430 && c <= 0x44F) return c - 32;
    if (c >= 0x450 && c <= 0x45F) return c - 80;
    return c;
}
static u32 low1(u32 c) {
    if (c >= 'A' && c <= 'Z') return c + 32;
    if (c < 0x80) return c;
    if (c >= 0xC0 && c <= 0xDE && c != 0xD7) return c + 32;
    if (c == 0x178) return 0xFF;
    if (c >= 0x100 && c <= 0x17F) {
        if ((c >= 0x139 && c <= 0x148) || (c >= 0x179 && c <= 0x17E)) return (c & 1) ? c + 1 : c;
        if (c != 0x130 && c != 0x138 && c != 0x149 && c != 0x17F) return (c & 1) ? c : c + 1;
        return c;
    }
    if (c >= 0x391 && c <= 0x3A9 && c != 0x3A2) return c + 32;
    if (c >= 0x410 && c <= 0x42F) return c + 32;
    if (c >= 0x400 && c <= 0x40F) return c + 80;
    return c;
}
static jsstr *map_case(js *J, jsstr *s, bool upper) {
    if (s->ascii) {
        jsstr *r = js_mkstr(J, s->s, s->len);
        for (int i = 0; i < r->len; i++) {
            char c = r->s[i];
            if (upper && c >= 'a' && c <= 'z') r->s[i] = c - 32;
            else if (!upper && c >= 'A' && c <= 'Z') r->s[i] = c + 32;
        }
        return r;
    }
    sbuf b = {0, 0, 0, J};
    for (int i = 0; i < s->len;) {
        int used;
        u32 c = js_utf8_dec(s->s + i, s->len - i, &used);
        i += used;
        if (upper && c == 0xDF) { sb_put(&b, "SS", 2); continue; }
        char t[4];
        sb_put(&b, t, js_utf8(upper ? up1(c) : low1(c), t));
    }
    return sb_done(&b);
}
NATIVE(s_upper) { return V_STR(map_case(J, this_str(J, t), true)); }
NATIVE(s_lower) { return V_STR(map_case(J, this_str(J, t), false)); }
static int space_at(const char *s, int n, int i) {
    if (i >= n) return 0;
    u8 c = (u8)s[i];
    if (c == ' ' || (c >= 9 && c <= 13)) return 1;
    if (c < 0x80) return 0;
    int used;
    u32 cp = js_utf8_dec(s + i, n - i, &used);
    if (cp == 0xA0 || cp == 0x1680 || (cp >= 0x2000 && cp <= 0x200A) || cp == 0x2028 || cp == 0x2029 || cp == 0x202F || cp == 0x205F || cp == 0x3000 || cp == 0xFEFF) return used;
    return 0;
}
static int space_before(const char *s, int end) {
    int i = end - 1;
    while (i > 0 && ((u8)s[i] & 0xC0) == 0x80) i--;
    return i >= 0 && space_at(s, end, i) == end - i ? end - i : 0;
}
static jsv trim(js *J, jsv t, int which) {
    jsstr *s = this_str(J, t);
    int a = 0, b = s->len, k;
    if (which & 1) while ((k = space_at(s->s, s->len, a))) a += k;
    if (which & 2) while (b > a && (k = space_before(s->s, b))) b -= k;
    if (a == 0 && b == s->len) return V_STR(s);
    return V_STR(js_mkstr(J, s->s + a, b - a));
}
NATIVE(s_trim) { return trim(J, t, 3); }
NATIVE(s_trimstart) { return trim(J, t, 1); }
NATIVE(s_trimend) { return trim(J, t, 2); }
static jsv pad(js *J, jsv t, int argc, jsv *argv, bool start) {
    jsstr *s = this_str(J, t);
    double target = js_tointeger(js_tonumber(J, ARG(argc, argv, 0)));
    int n = js_ulen(s);
    if (target <= n) return V_STR(s);
    if (target > (1 << 28)) js_throwf(J, E_RANGE, "invalid string length");
    jsstr *p = ARG(argc, argv, 1).t == JS_UNDEF ? js_istr(J, " ") : js_tostring(J, argv[1]);
    if (!p->len) return V_STR(s);
    int need = (int)target - n, pl = js_ulen(p);
    sbuf b = {0, 0, 0, J};
    if (!start) sb_put(&b, s->s, s->len);
    while (need >= pl) { sb_put(&b, p->s, p->len); need -= pl; }
    if (need) { jsstr *part = js_usub(J, p, 0, need); sb_put(&b, part->s, part->len); }
    if (start) sb_put(&b, s->s, s->len);
    return V_STR(sb_done(&b));
}
NATIVE(s_padstart) { return pad(J, t, argc, argv, true); }
NATIVE(s_padend) { return pad(J, t, argc, argv, false); }
NATIVE(s_repeat) {
    jsstr *s = this_str(J, t);
    double n = js_tointeger(js_tonumber(J, ARG(argc, argv, 0)));
    if (n < 0 || jm_isinf(n)) js_throwf(J, E_RANGE, "invalid count value: %d", (int)n);
    if (!s->len || !n) return V_STR(J->s_empty);
    if (n * s->len > (1 << 28)) js_throwf(J, E_RANGE, "invalid string length");
    sbuf b = {0, 0, 0, J};
    for (int i = 0; i < (int)n; i++) sb_put(&b, s->s, s->len);
    return V_STR(sb_done(&b));
}
NATIVE(s_concat) {
    jsstr *r = this_str(J, t);
    for (int i = 0; i < argc; i++) r = js_concat(J, r, js_tostring(J, argv[i]));
    return V_STR(r);
}
NATIVE(s_split) {
    jsstr *s = this_str(J, t);
    jsv lim = ARG(argc, argv, 1);
    u32 limit = lim.t == JS_UNDEF ? 0xFFFFFFFFu : js_touint32(js_tonumber(J, lim));
    return js_str_split(J, s, ARG(argc, argv, 0), limit);
}
NATIVE(s_replace) { return js_str_replace(J, this_str(J, t), ARG(argc, argv, 0), ARG(argc, argv, 1), false); }
NATIVE(s_replaceall) { return js_str_replace(J, this_str(J, t), ARG(argc, argv, 0), ARG(argc, argv, 1), true); }
NATIVE(s_match) { return js_str_match(J, this_str(J, t), ARG(argc, argv, 0), false); }
NATIVE(s_matchall) { return js_str_match(J, this_str(J, t), ARG(argc, argv, 0), true); }
NATIVE(s_search) { return js_str_search(J, this_str(J, t), ARG(argc, argv, 0)); }
NATIVE(s_localecompare) {
    jsstr *a = this_str(J, t), *b = arg_str(J, argc, argv, 0);
    int i = 0, k = 0, tie = 0;
    while (i < a->len && k < b->len) {
        int ua, ub;
        u32 x = js_utf8_dec(a->s + i, a->len - i, &ua), y = js_utf8_dec(b->s + k, b->len - k, &ub);
        u32 fx = low1(x), fy = low1(y);
        if (fx != fy) return V_NUM(fx < fy ? -1 : 1);
        if (!tie && x != y) tie = x == fx ? -1 : 1;
        i += ua;
        k += ub;
    }
    if (i < a->len) return V_NUM(1);
    if (k < b->len) return V_NUM(-1);
    return V_NUM(tie);
}
NATIVE(s_normalize) { return V_STR(this_str(J, t)); }
NATIVE(s_iterator) { return js_make_iter(J, 8, V_STR(this_str(J, t))); }
NATIVE(s_iswellformed) {
    jsstr *s = this_str(J, t);
    int n = js_ulen(s);
    for (int i = 0; i < n; i++) {
        u32 u = js_uat(s, i);
        if (u >= 0xD800 && u < 0xDC00) { if (i + 1 < n && js_uat(s, i + 1) >= 0xDC00 && js_uat(s, i + 1) < 0xE000) { i++; continue; } return V_BOOL(0); }
        if (u >= 0xDC00 && u < 0xE000) return V_BOOL(0);
    }
    return V_BOOL(1);
}

void js_init_string(js *J) {
    jsobj *S = J->StringProto;
    jsv C = js_mkfn(J, "String", s_ctor, 1);
    js_defprop(J, C.u.o, J->s_prototype, V_OBJ(S), P_HIDDEN | P_RO);
    js_defprop(J, S, J->s_constructor, C, P_HIDDEN);
    js_defprop(J, J->global, js_istr(J, "String"), C, P_HIDDEN);
    js_method(J, C.u.o, "fromCharCode", s_fromcharcode, 1);
    js_method(J, C.u.o, "fromCodePoint", s_fromcodepoint, 1);
    js_method(J, C.u.o, "raw", s_raw, 1);
    static const struct { const char *n; js_native f; int a; } sm[] = {
        {"toString", s_tostring, 0}, {"valueOf", s_tostring, 0}, {"charAt", s_charat, 1}, {"charCodeAt", s_charcodeat, 1},
        {"codePointAt", s_codepointat, 1}, {"at", s_at, 1}, {"indexOf", s_indexof, 1}, {"lastIndexOf", s_lastindexof, 1},
        {"includes", s_includes, 1}, {"startsWith", s_startswith, 1}, {"endsWith", s_endswith, 1}, {"slice", s_slice, 2},
        {"substring", s_substring, 2}, {"substr", s_substr, 2}, {"toUpperCase", s_upper, 0}, {"toLowerCase", s_lower, 0},
        {"toLocaleUpperCase", s_upper, 0}, {"toLocaleLowerCase", s_lower, 0}, {"trim", s_trim, 0}, {"trimStart", s_trimstart, 0},
        {"trimEnd", s_trimend, 0}, {"trimLeft", s_trimstart, 0}, {"trimRight", s_trimend, 0}, {"padStart", s_padstart, 2},
        {"padEnd", s_padend, 2}, {"repeat", s_repeat, 1}, {"concat", s_concat, 1}, {"split", s_split, 2},
        {"replace", s_replace, 2}, {"replaceAll", s_replaceall, 2}, {"match", s_match, 1}, {"matchAll", s_matchall, 1},
        {"search", s_search, 1}, {"localeCompare", s_localecompare, 1}, {"normalize", s_normalize, 0},
        {"isWellFormed", s_iswellformed, 0}, {0, 0, 0}};
    for (int i = 0; sm[i].n; i++) js_method(J, S, sm[i].n, sm[i].f, sm[i].a);
    js_defprop(J, S, J->sym_iterator, js_mkfn(J, "[Symbol.iterator]", s_iterator, 0), P_HIDDEN);
}
