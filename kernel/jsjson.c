#include "jsint.h"

#define MAX_INDENT 10

typedef struct {
    js *J;
    sbuf out;
    jsv replacer;
    jsobj *allowed, *open;
    char gap[MAX_INDENT * 4 + 1];
    int gaplen;
} writer_t;

static void write_quoted(sbuf *o, jsstr *s) {
    static const char hex[] = "0123456789abcdef";
    sb_putc(o, '"');
    int start = 0;
    for (int i = 0; i < s->len; i++) {
        u8 c = (u8)s->s[i];
        if (c >= ' ' && c != '"' && c != '\\') continue;
        sb_put(o, s->s + start, i - start);
        start = i + 1;
        sb_putc(o, '\\');
        switch (c) {
        case '"': case '\\': sb_putc(o, (char)c); break;
        case '\n': sb_putc(o, 'n'); break;
        case '\r': sb_putc(o, 'r'); break;
        case '\t': sb_putc(o, 't'); break;
        case '\b': sb_putc(o, 'b'); break;
        case '\f': sb_putc(o, 'f'); break;
        default: sb_puts(o, "u00"); sb_putc(o, hex[c >> 4]); sb_putc(o, hex[c & 15]);
        }
    }
    sb_put(o, s->s + start, s->len - start);
    sb_putc(o, '"');
}

static void new_line(writer_t *w, int level) {
    if (!w->gaplen) return;
    sb_putc(&w->out, '\n');
    while (level--) sb_put(&w->out, w->gap, w->gaplen);
}

static jsv prepare(writer_t *w, jsv holder, jsstr *key, jsv v) {
    js *J = w->J;
    if (v.t == JS_OBJ) {
        jsv to = js_getp(J, v, J->s_toJSON), name = V_STR(key);
        if (IS_CALLABLE(to)) v = js_callv(J, to, v, 1, &name);
    }
    if (w->replacer.t == JS_OBJ) {
        jsv args[2] = {V_STR(key), v};
        v = js_callv(J, w->replacer, holder, 2, args);
    }
    if (v.t == JS_OBJ && v.u.o->kind == O_BOXED) {
        u8 inner = v.u.o->prim.t;
        if (inner == JS_NUM) return V_NUM(js_tonumber(J, v));
        if (inner == JS_STR) return V_STR(js_tostring(J, v));
        if (inner == JS_BOOL) return v.u.o->prim;
    }
    return v;
}
static bool is_skipped(jsv v) { return v.t == JS_UNDEF || v.t == JS_SYM || IS_CALLABLE(v); }

static void write_value(writer_t *w, jsv v, int level);

static void write_array(writer_t *w, jsv v, int level) {
    js *J = w->J;
    int n = (int)js_lengthof(J, v);
    sb_putc(&w->out, '[');
    for (int i = 0; i < n; i++) {
        if (i) sb_putc(&w->out, ',');
        new_line(w, level + 1);
        jsv item = prepare(w, v, js_keystr(J, V_NUM(i)), js_getindex(J, v, i));
        write_value(w, is_skipped(item) ? JSV_NULL : item, level + 1);
    }
    if (n) new_line(w, level);
    sb_putc(&w->out, ']');
}

static void write_object(writer_t *w, jsv v, int level) {
    js *J = w->J;
    jsobj *keys = w->allowed ? w->allowed : js_ownkeys(J, v.u.o, KEYS_STRINGS);
    bool any = false;
    sb_putc(&w->out, '{');
    for (int i = 0; i < keys->len; i++) {
        jsstr *key = keys->items[i].u.s;
        jsv item = prepare(w, v, key, js_getp(J, v, key));
        if (is_skipped(item)) continue;
        if (any) sb_putc(&w->out, ',');
        any = true;
        new_line(w, level + 1);
        write_quoted(&w->out, key);
        sb_puts(&w->out, w->gaplen ? ": " : ":");
        write_value(w, item, level + 1);
    }
    if (any) new_line(w, level);
    sb_putc(&w->out, '}');
}

static void write_value(writer_t *w, jsv v, int level) {
    js *J = w->J;
    js_stackcheck(J);
    if (v.t == JS_STR) { write_quoted(&w->out, v.u.s); return; }
    if (v.t != JS_OBJ) {
        bool finite = v.t != JS_NUM || (!jm_isnan(v.u.n) && !jm_isinf(v.u.n));
        jsstr *s = js_tostring(J, finite ? v : JSV_NULL);
        sb_put(&w->out, s->s, s->len);
        return;
    }
    for (int i = 0; i < w->open->len; i++) if (w->open->items[i].u.o == v.u.o) js_throwf(J, E_TYPE, "cannot convert a circular structure to JSON");
    js_array_push(J, w->open, v);
    if (v.u.o->kind == O_ARRAY) write_array(w, v, level);
    else write_object(w, v, level);
    w->open->len--;
}

static void set_gap(writer_t *w, jsv indent) {
    js *J = w->J;
    if (indent.t == JS_OBJ && indent.u.o->kind == O_BOXED) indent = indent.u.o->prim;
    if (indent.t == JS_NUM) {
        double n = js_tointeger(indent.u.n);
        w->gaplen = n < 0 ? 0 : n > MAX_INDENT ? MAX_INDENT : (int)n;
        memset(w->gap, ' ', w->gaplen);
    } else if (indent.t == JS_STR) {
        jsstr *s = js_ulen(indent.u.s) > MAX_INDENT ? js_usub(J, indent.u.s, 0, MAX_INDENT) : indent.u.s;
        w->gaplen = s->len;
        memcpy(w->gap, s->s, s->len);
    }
}

jsv js_json_stringify(js *J, jsv v, jsv replacer, jsv indent) {
    writer_t w = {.J = J, .out = {0, 0, 0, J}};
    if (IS_CALLABLE(replacer)) w.replacer = replacer;
    else if (replacer.t == JS_OBJ && replacer.u.o->kind == O_ARRAY) {
        w.allowed = js_mkarray(J, 0);
        for (int i = 0; i < replacer.u.o->len; i++) js_array_push(J, w.allowed, V_STR(js_keystr(J, replacer.u.o->items[i])));
    }
    set_gap(&w, indent);
    w.open = js_mkarray(J, 0);
    jtry guard;
    js_try_push(J, &guard);
    if (js_setjmp(&guard.buf)) { js_try_pop(J, &guard); sb_free(&w.out); js_throwv(J, J->exc); }
    jsobj *holder = js_mkobj(J, O_PLAIN, J->ObjectProto);
    js_defprop(J, holder, J->s_empty, v, 0);
    v = prepare(&w, V_OBJ(holder), J->s_empty, v);
    bool skip = is_skipped(v);
    if (!skip) write_value(&w, v, 0);
    js_try_pop(J, &guard);
    return skip ? JSV_UNDEF : V_STR(sb_done(&w.out));
}

typedef struct { js *J; const char *start, *p, *end; } reader_t;

static void __attribute__((noreturn)) bad_json(reader_t *r) {
    if (r->p >= r->end) js_throwf(r->J, E_SYNTAX, "unexpected end of JSON input");
    js_throwf(r->J, E_SYNTAX, "unexpected character '%c' in JSON at position %d", *r->p, (int)(r->p - r->start));
}
static void skip_blank(reader_t *r) { while (r->p < r->end && (*r->p == ' ' || *r->p == '\n' || *r->p == '\r' || *r->p == '\t')) r->p++; }
static void expect(reader_t *r, char c) {
    skip_blank(r);
    if (r->p >= r->end || *r->p != c) bad_json(r);
    r->p++;
}
static bool accept(reader_t *r, char c) {
    skip_blank(r);
    if (r->p >= r->end || *r->p != c) return false;
    r->p++;
    return true;
}

static u32 read_hex4(reader_t *r) {
    u32 v = 0;
    for (int i = 0; i < 4; i++, r->p++) {
        if (r->p >= r->end) bad_json(r);
        char c = *r->p;
        if (c >= '0' && c <= '9') v = v * 16 + (c - '0');
        else if ((c | 32) >= 'a' && (c | 32) <= 'f') v = v * 16 + ((c | 32) - 'a' + 10);
        else bad_json(r);
    }
    return v;
}
static int read_escape(reader_t *r, char *out) {
    static const char from[] = "\"\\/bfnrt", to[] = "\"\\/\b\f\n\r\t";
    if (r->p >= r->end) bad_json(r);
    const char *hit = *r->p ? strchr(from, *r->p) : NULL;
    if (hit) { out[0] = to[hit - from]; r->p++; return 1; }
    if (*r->p != 'u') bad_json(r);
    r->p++;
    u32 cp = read_hex4(r);
    if (cp >= 0xD800 && cp < 0xDC00 && r->end - r->p >= 6 && r->p[0] == '\\' && r->p[1] == 'u') {
        const char *mark = r->p;
        r->p += 2;
        u32 low = read_hex4(r);
        if (low >= 0xDC00 && low < 0xE000) cp = 0x10000 + ((cp - 0xD800) << 10) + (low - 0xDC00);
        else r->p = mark;
    }
    return js_utf8(cp, out);
}

static jsstr *read_string(reader_t *r, bool key) {
    js *J = r->J;
    const char *start = r->p;
    while (r->p < r->end && *r->p != '"' && *r->p != '\\' && (u8)*r->p >= ' ') r->p++;
    if (r->p < r->end && *r->p == '"') {
        int n = (int)(r->p++ - start);
        return key ? js_intern(J, start, n) : js_mkstr(J, start, n);
    }
    sbuf b = {0, 0, 0, J};
    jtry guard;
    js_try_push(J, &guard);
    if (js_setjmp(&guard.buf)) { js_try_pop(J, &guard); sb_free(&b); js_throwv(J, J->exc); }
    sb_put(&b, start, (int)(r->p - start));
    for (;;) {
        if (r->p >= r->end || (u8)*r->p < ' ') bad_json(r);
        char c = *r->p++;
        if (c == '"') break;
        char bytes[4];
        if (c == '\\') sb_put(&b, bytes, read_escape(r, bytes));
        else sb_putc(&b, c);
    }
    js_try_pop(J, &guard);
    jsstr *s = sb_done(&b);
    return key ? js_intern(J, s->s, s->len) : s;
}

static bool digit_at(const char *p, const char *end) { return p < end && *p >= '0' && *p <= '9'; }
static jsv read_number(reader_t *r) {
    const char *p = r->p;
    if (*p == '-') p++;
    if (!digit_at(p, r->end)) { r->p = p; bad_json(r); }
    if (*p == '0') p++;
    else while (digit_at(p, r->end)) p++;
    if (p < r->end && *p == '.') {
        p++;
        if (!digit_at(p, r->end)) { r->p = p; bad_json(r); }
        while (digit_at(p, r->end)) p++;
    }
    if (p < r->end && (*p == 'e' || *p == 'E')) {
        p++;
        if (p < r->end && (*p == '+' || *p == '-')) p++;
        if (!digit_at(p, r->end)) { r->p = p; bad_json(r); }
        while (digit_at(p, r->end)) p++;
    }
    int used;
    double v = js_strtod(r->p, (int)(p - r->p), &used);
    r->p = p;
    return V_NUM(v);
}

static jsv read_value(reader_t *r) {
    js *J = r->J;
    js_stackcheck(J);
    skip_blank(r);
    if (r->p >= r->end) bad_json(r);
    if (accept(r, '{')) {
        jsobj *o = js_mkobj(J, O_PLAIN, J->ObjectProto);
        if (accept(r, '}')) return V_OBJ(o);
        do {
            expect(r, '"');
            jsstr *key = read_string(r, true);
            expect(r, ':');
            js_defprop(J, o, key, read_value(r), 0);
        } while (accept(r, ','));
        expect(r, '}');
        return V_OBJ(o);
    }
    if (accept(r, '[')) {
        jsobj *a = js_mkarray(J, 0);
        if (accept(r, ']')) return V_OBJ(a);
        do js_array_push(J, a, read_value(r)); while (accept(r, ','));
        expect(r, ']');
        return V_OBJ(a);
    }
    if (accept(r, '"')) return V_STR(read_string(r, false));
    if (*r->p == '-' || digit_at(r->p, r->end)) return read_number(r);
    static const struct { const char *word; int len; jsv value; } words[] = {
        {"true", 4, {JS_BOOL, {.b = 1}}}, {"false", 5, {JS_BOOL, {.b = 0}}}, {"null", 4, {JS_NULL, {0}}}};
    for (int i = 0; i < 3; i++)
        if (r->end - r->p >= words[i].len && !memcmp(r->p, words[i].word, words[i].len)) { r->p += words[i].len; return words[i].value; }
    bad_json(r);
}

static jsv revive(js *J, jsv holder, jsstr *key, jsv reviver) {
    js_stackcheck(J);
    jsv v = js_getp(J, holder, key);
    if (v.t == JS_OBJ) {
        jsobj *keys = js_ownkeys(J, v.u.o, KEYS_STRINGS);
        for (int i = 0; i < keys->len; i++) {
            jsstr *k = keys->items[i].u.s;
            jsv item = revive(J, v, k, reviver);
            if (item.t == JS_UNDEF && v.u.o->kind != O_ARRAY) js_delprop(J, v.u.o, k);
            else js_setp(J, v, k, item);
        }
    }
    jsv args[2] = {V_STR(key), v};
    return js_callv(J, reviver, holder, 2, args);
}

jsv js_json_parse_str(js *J, jsstr *s, jsv reviver) {
    reader_t r = {J, s->s, s->s, s->s + s->len};
    jsv v = read_value(&r);
    skip_blank(&r);
    if (r.p < r.end) bad_json(&r);
    if (!IS_CALLABLE(reviver)) return v;
    jsobj *holder = js_mkobj(J, O_PLAIN, J->ObjectProto);
    js_defprop(J, holder, J->s_empty, v, 0);
    return revive(J, V_OBJ(holder), J->s_empty, reviver);
}

NATIVE(json_stringify) { return js_json_stringify(J, ARG(argc, argv, 0), ARG(argc, argv, 1), ARG(argc, argv, 2)); }
NATIVE(json_parse) { jsstr *volatile s = js_tostring(J, ARG(argc, argv, 0)); return js_json_parse_str(J, s, ARG(argc, argv, 1)); }

void js_init_json(js *J) {
    jsobj *o = js_mkobj(J, O_PLAIN, J->ObjectProto);
    js_method(J, o, "stringify", json_stringify, 3);
    js_method(J, o, "parse", json_parse, 2);
    js_defprop(J, o, J->sym_toStringTag, V_STR(js_istr(J, "JSON")), P_HIDDEN | P_RO);
    js_defprop(J, J->global, js_istr(J, "JSON"), V_OBJ(o), P_HIDDEN);
}
