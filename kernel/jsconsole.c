#include "jsint.h"

#define MAX_DEPTH 2
#define MAX_ITEMS 100
#define LINE_WIDTH 72
#define MAX_GROUP 16

enum { LEVEL_LOG, LEVEL_WARN, LEVEL_ERROR };

static jsstr *text_of(js *J, const char *s) { return js_mkstr(J, s, (int)strlen(s)); }
static jsstr *join3(js *J, const char *a, jsstr *b, const char *c) { return js_concat(J, js_concat(J, text_of(J, a), b), text_of(J, c)); }

static jsstr *inspect(js *J, jsv v, int depth, jsobj *open);

static bool is_word(jsstr *s) {
    if (!s->len || (s->s[0] >= '0' && s->s[0] <= '9')) return false;
    for (int i = 0; i < s->len; i++) {
        char c = s->s[i];
        if (!((c | 32) >= 'a' && (c | 32) <= 'z') && !(c >= '0' && c <= '9') && c != '_' && c != '$') return false;
    }
    return true;
}
static jsstr *key_text(js *J, jsstr *k) {
    if (k->sym) return join3(J, "[Symbol(", text_of(J, k->s), ")]");
    return is_word(k) ? k : join3(J, "'", k, "'");
}

static jsstr *wrap(js *J, jsstr *prefix, jsobj *parts, char open, char close, int depth) {
    char both[3] = {open, close, 0};
    if (!parts->len) return js_concat(J, prefix, text_of(J, both));
    int width = prefix->len;
    for (int i = 0; i < parts->len; i++) width += parts->items[i].u.s->len + 2;
    bool split = width > LINE_WIDTH;
    sbuf b = {0, 0, 0, J};
    sb_put(&b, prefix->s, prefix->len);
    sb_putc(&b, open);
    for (int i = 0; i < parts->len; i++) {
        if (i) sb_putc(&b, ',');
        if (split) { sb_putc(&b, '\n'); for (int k = 0; k <= depth; k++) sb_puts(&b, "  "); }
        else sb_putc(&b, ' ');
        sb_put(&b, parts->items[i].u.s->s, parts->items[i].u.s->len);
    }
    if (split) { sb_putc(&b, '\n'); for (int k = 0; k < depth; k++) sb_puts(&b, "  "); }
    else sb_putc(&b, ' ');
    sb_putc(&b, close);
    return sb_done(&b);
}

static void add_properties(js *J, jsobj *o, jsobj *parts, int depth, jsobj *open) {
    jsobj *keys = js_ownkeys(J, o, KEYS_STRINGS | KEYS_SYMBOLS);
    int idx;
    for (int i = 0; i < keys->len && parts->len < MAX_ITEMS; i++) {
        jsstr *k = keys->items[i].u.s;
        if ((o->kind == O_ARRAY || o->kind == O_ARGS) && js_arrindex(k, &idx)) continue;
        prop_t *p = js_ownprop(o, k);
        jsstr *value;
        if (p && p->flags & P_ACCESSOR) value = text_of(J, p->set.t == JS_UNDEF ? "[Getter]" : p->v.t == JS_UNDEF ? "[Setter]" : "[Getter/Setter]");
        else value = inspect(J, js_getp(J, V_OBJ(o), k), depth + 1, open);
        js_array_push(J, parts, V_STR(js_concat(J, js_concat(J, key_text(J, k), text_of(J, ": ")), value)));
    }
}

static jsstr *class_prefix(js *J, jsobj *o) {
    if (!o->proto) return text_of(J, "[Object: null prototype] ");
    prop_t *ctor = js_findprop(o, J->s_constructor);
    if (!ctor || !IS_CALLABLE(ctor->v) || ctor->v.u.o == J->Object) return J->s_empty;
    jsv name = js_fnname(J, ctor->v.u.o);
    if (name.t != JS_STR || !name.u.s->len) return J->s_empty;
    return js_concat(J, name.u.s, text_of(J, " "));
}

static jsstr *sized_prefix(js *J, const char *name, int n) {
    char b[40];
    return js_mkstr(J, b, jsnprintf(b, sizeof b, "%s(%d) ", name, n));
}

static void add_entries(js *J, jsobj *o, jsobj *parts, int depth, jsobj *open) {
    map_t *m = o->ext;
    for (int i = 0; i < m->n && parts->len < MAX_ITEMS; i++) {
        if (m->e[i].dead) continue;
        jsstr *s = inspect(J, m->e[i].k, depth + 1, open);
        if (o->kind == O_MAP) s = js_concat(J, js_concat(J, s, text_of(J, " => ")), inspect(J, m->e[i].v, depth + 1, open));
        js_array_push(J, parts, V_STR(s));
    }
}

static jsstr *inspect_function(js *J, jsobj *f) {
    jsv name = js_fnname(J, f);
    bool cls = f->kind == O_FUNC && f->fn->flag & FN_CTOR;
    if (name.t != JS_STR || !name.u.s->len) return text_of(J, cls ? "[class (anonymous)]" : "[Function (anonymous)]");
    return join3(J, cls ? "[class " : "[Function: ", name.u.s, "]");
}

static jsstr *inspect_object(js *J, jsobj *o, int depth, jsobj *open) {
    jsobj *parts = js_mkarray(J, 0);
    switch (o->kind) {
    case O_ARRAY: case O_ARGS:
        if (depth > MAX_DEPTH) return text_of(J, "[Array]");
        for (int i = 0; i < o->len && i < MAX_ITEMS; i++) js_array_push(J, parts, V_STR(inspect(J, o->items[i], depth + 1, open)));
        if (o->len > MAX_ITEMS) { char more[40]; js_array_push(J, parts, V_STR(js_mkstr(J, more, jsnprintf(more, sizeof more, "... %d more items", o->len - MAX_ITEMS)))); }
        add_properties(J, o, parts, depth, open);
        return wrap(J, J->s_empty, parts, '[', ']', depth);
    case O_MAP: case O_SET:
        add_entries(J, o, parts, depth, open);
        return wrap(J, sized_prefix(J, o->kind == O_MAP ? "Map" : "Set", ((map_t *)o->ext)->live), parts, '{', '}', depth);
    case O_PROMISE: {
        promise_t *p = o->ext;
        jsstr *s = p->state == PR_PENDING ? text_of(J, "<pending>") : inspect(J, p->value, depth + 1, open);
        if (p->state == PR_ERR) s = js_concat(J, text_of(J, "<rejected> "), s);
        js_array_push(J, parts, V_STR(s));
        return wrap(J, text_of(J, "Promise "), parts, '{', '}', depth);
    }
    case O_BOXED: {
        const char *type = o->prim.t == JS_STR ? "[String: " : o->prim.t == JS_NUM ? "[Number: " : o->prim.t == JS_BOOL ? "[Boolean: " : "[Symbol: ";
        return join3(J, type, inspect(J, o->prim, depth + 1, open), "]");
    }
    }
    jsstr *prefix = o->kind == O_HOST ? js_concat(J, text_of(J, o->cls->name), text_of(J, " ")) : class_prefix(J, o);
    if (depth > MAX_DEPTH) return text_of(J, "[Object]");
    add_properties(J, o, parts, depth, open);
    return wrap(J, prefix, parts, '{', '}', depth);
}

static jsstr *inspect(js *J, jsv v, int depth, jsobj *open) {
    js_stackcheck(J);
    if (v.t == JS_STR) return join3(J, "'", v.u.s, "'");
    if (v.t == JS_SYM) return join3(J, "Symbol(", text_of(J, v.u.s->s), ")");
    if (v.t == JS_NUM && v.u.n == 0 && 1 / v.u.n < 0) return text_of(J, "-0");
    if (v.t != JS_OBJ) return js_tostring(J, v);
    jsobj *o = v.u.o;
    if (IS_CALLABLE(v)) return inspect_function(J, o);
    if (o->kind == O_ERROR) { jsv s = js_getp(J, v, J->s_stack); return s.t == JS_STR ? s.u.s : js_tostring(J, v); }
    if (o->kind == O_REGEXP) return js_tostring(J, v);
    if (o->kind == O_DATE) return jm_isnan(o->num) ? text_of(J, "Invalid Date") : js_tostring(J, js_callv(J, js_getp(J, v, js_istr(J, "toISOString")), v, 0, NULL));
    for (int i = 0; i < open->len; i++) if (open->items[i].u.o == o) return text_of(J, "[Circular]");
    js_array_push(J, open, v);
    jsstr *s = inspect_object(J, o, depth, open);
    open->len--;
    return s;
}

static jsstr *plain_text(js *J, jsv v) { return v.t == JS_STR ? v.u.s : inspect(J, v, 0, js_mkarray(J, 0)); }

static jsstr *format_spec(js *J, char spec, jsv v) {
    switch (spec) {
    case 's': return v.t == JS_OBJ || v.t == JS_SYM ? plain_text(J, v) : js_tostring(J, v);
    case 'd': return js_tostring(J, v.t == JS_OBJ || v.t == JS_SYM ? V_NUM(JS_NAN) : V_NUM(js_tonumber(J, v)));
    case 'i': return js_tostring(J, v.t == JS_OBJ || v.t == JS_SYM ? V_NUM(JS_NAN) : V_NUM(jm_trunc(js_tonumber(J, v))));
    case 'f': return js_tostring(J, v.t == JS_SYM ? V_NUM(JS_NAN) : V_NUM(js_tonumber(J, v)));
    case 'j': { jsv s = js_json_stringify(J, v, JSV_UNDEF, JSV_UNDEF); return s.t == JS_STR ? s.u.s : text_of(J, "undefined"); }
    case 'c': return J->s_empty;
    }
    return inspect(J, v, 0, js_mkarray(J, 0));
}

static jsstr *format_args(js *J, int argc, jsv *argv) {
    jsstr *out = J->s_empty;
    int next = 0;
    if (argc > 1 && argv[0].t == JS_STR) {
        jsstr *f = argv[0].u.s;
        int from = 0;
        next = 1;
        for (int i = 0; i + 1 < f->len; i++) {
            if (f->s[i] != '%' || !strchr("sdifjoOc%", f->s[i + 1])) continue;
            bool literal = f->s[i + 1] == '%';
            if (!literal && next >= argc) break;
            out = js_concat(J, out, js_mkstr(J, f->s + from, i - from + literal));
            if (!literal) out = js_concat(J, out, format_spec(J, f->s[i + 1], argv[next++]));
            from = ++i + 1;
        }
        out = js_concat(J, out, js_mkstr(J, f->s + from, f->len - from));
    }
    for (; next < argc; next++) {
        if (next) out = js_concat(J, out, text_of(J, " "));
        out = js_concat(J, out, plain_text(J, argv[next]));
    }
    return out;
}

static double *counter(js *J, const char *table, jsstr *label) {
    jsv console = js_getp(J, V_OBJ(J->global), js_istr(J, "console"));
    if (console.t != JS_OBJ) return NULL;
    jsstr *name = js_istr(J, table);
    prop_t *p = js_ownprop(console.u.o, name);
    if (!p) {
        js_defprop(J, console.u.o, name, V_OBJ(js_mkobj(J, O_PLAIN, NULL)), P_HIDDEN);
        p = js_ownprop(console.u.o, name);
    }
    if (p->v.t != JS_OBJ) return NULL;
    jsobj *values = p->v.u.o;
    jsstr *key = js_keystr(J, V_STR(label));
    if (!js_ownprop(values, key)) js_defprop(J, values, key, V_NUM(0), 0);
    prop_t *slot = js_ownprop(values, key);
    if (slot->v.t != JS_NUM) slot->v = V_NUM(0);
    return &slot->v.u.n;
}
static double *group_level(js *J) { return counter(J, "#group", J->s_empty); }

static void print(js *J, int level, jsstr *s) {
    if (!J->host.print) return;
    double *group = group_level(J);
    int indent = group ? (int)*group : 0;
    if (!indent) { J->host.print(J->host.u, level, s->s); return; }
    sbuf b = {0, 0, 0, J};
    const char *line = s->s;
    for (;;) {
        for (int i = 0; i < indent; i++) sb_puts(&b, "  ");
        const char *end = strchr(line, '\n');
        if (!end) break;
        sb_put(&b, line, (int)(end - line) + 1);
        line = end + 1;
    }
    sb_puts(&b, line);
    J->host.print(J->host.u, level, sb_done(&b)->s);
}

NATIVE(console_print) { print(J, (int)J->callee_data.u.n, format_args(J, argc, argv)); return JSV_UNDEF; }
NATIVE(console_assert) {
    if (js_truthy(ARG(argc, argv, 0))) return JSV_UNDEF;
    jsstr *s = text_of(J, "Assertion failed");
    if (argc > 1) s = js_concat(J, js_concat(J, s, text_of(J, ": ")), format_args(J, argc - 1, argv + 1));
    print(J, LEVEL_ERROR, s);
    return JSV_UNDEF;
}
NATIVE(console_group) {
    if (argc) print(J, LEVEL_LOG, format_args(J, argc, argv));
    double *n = group_level(J);
    if (n && *n < MAX_GROUP) ++*n;
    return JSV_UNDEF;
}
NATIVE(console_groupend) { double *n = group_level(J); if (n && *n > 0) --*n; return JSV_UNDEF; }

static jsstr *label_arg(js *J, int argc, jsv *argv) { return ARG(argc, argv, 0).t == JS_UNDEF ? js_istr(J, "default") : js_tostring(J, argv[0]); }
static double host_time(js *J) { return J->host.now ? J->host.now(J->host.u) : 0; }
NATIVE(console_time) { double *start = counter(J, "#timers", label_arg(J, argc, argv)); if (start) *start = host_time(J); return JSV_UNDEF; }
NATIVE(console_timeend) {
    jsstr *label = label_arg(J, argc, argv);
    double *start = counter(J, "#timers", label);
    if (!start || !*start) { print(J, LEVEL_WARN, join3(J, "Timer '", label, "' does not exist")); return JSV_UNDEF; }
    char ms[40];
    jsnprintf(ms, sizeof ms, ": %d ms", (int)(host_time(J) - *start));
    if (J->callee_data.u.b) *start = 0;
    print(J, LEVEL_LOG, join3(J, "", label, ms));
    return JSV_UNDEF;
}
NATIVE(console_count) {
    jsstr *label = label_arg(J, argc, argv);
    double *n = counter(J, "#counts", label);
    if (!n) return JSV_UNDEF;
    char b[24];
    jsnprintf(b, sizeof b, ": %d", (int)++*n);
    print(J, LEVEL_LOG, join3(J, "", label, b));
    return JSV_UNDEF;
}

void js_init_console(js *J) {
    static const struct { const char *name; int level; } printers[] = {
        {"log", LEVEL_LOG}, {"info", LEVEL_LOG}, {"debug", LEVEL_LOG}, {"dir", LEVEL_LOG}, {"table", LEVEL_LOG},
        {"warn", LEVEL_WARN}, {"error", LEVEL_ERROR}, {"trace", LEVEL_ERROR}};
    static const method_t methods[] = {
        {"assert", console_assert, 1}, {"group", console_group, 0}, {"groupCollapsed", console_group, 0}, {"groupEnd", console_groupend, 0},
        {"time", console_time, 1}, {"count", console_count, 1}, {0}};
    jsobj *c = js_mkobj(J, O_PLAIN, J->ObjectProto);
    for (usize i = 0; i < sizeof printers / sizeof printers[0]; i++) js_method(J, c, printers[i].name, console_print, 0)->data = V_NUM(printers[i].level);
    js_methods(J, c, methods);
    js_method(J, c, "timeEnd", console_timeend, 1)->data = V_BOOL(1);
    js_method(J, c, "timeLog", console_timeend, 1)->data = V_BOOL(0);
    js_defprop(J, J->global, js_istr(J, "console"), V_OBJ(c), P_HIDDEN);
}
