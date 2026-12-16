#include "jsint.h"

enum { T_EOF, T_NUM, T_STR, T_TEMPLATE, T_REGEX, T_IDENT, T_PUNCT, T_PRIVATE };
enum {
    PT_LE = 256, PT_GE, PT_EQ, PT_NE, PT_SEQ, PT_SNE, PT_EXP, PT_INC, PT_DEC, PT_SHL, PT_SHR, PT_USHR, PT_AND, PT_OR,
    PT_NULLISH, PT_OPTDOT, PT_ARROW, PT_ELLIPSIS, PT_ADDEQ, PT_SUBEQ, PT_MULEQ, PT_DIVEQ, PT_MODEQ, PT_EXPEQ, PT_SHLEQ,
    PT_SHREQ, PT_USHREQ, PT_ANDEQ, PT_OREQ, PT_XOREQ, PT_LANDEQ, PT_LOREQ, PT_NULLEQ
};
enum {
    KW_BREAK = 1, KW_CASE, KW_CATCH, KW_CLASS, KW_CONST, KW_CONTINUE, KW_DEBUGGER, KW_DEFAULT, KW_DELETE, KW_DO, KW_ELSE, KW_EXPORT,
    KW_EXTENDS, KW_FINALLY, KW_FOR, KW_FUNCTION, KW_IF, KW_IMPORT, KW_IN, KW_INSTANCEOF, KW_NEW, KW_RETURN, KW_SUPER, KW_SWITCH,
    KW_THIS, KW_THROW, KW_TRY, KW_TYPEOF, KW_VAR, KW_VOID, KW_WHILE, KW_WITH, KW_NULL, KW_TRUE, KW_FALSE,
    KW_LET, KW_STATIC, KW_YIELD, KW_AWAIT, KW_ASYNC, KW_OF, KW_GET, KW_SET
};
static const char *kwtab[] = {0, "break", "case", "catch", "class", "const", "continue", "debugger", "default", "delete",
    "do", "else", "export", "extends", "finally", "for", "function", "if", "import", "in", "instanceof", "new", "return",
    "super", "switch", "this", "throw", "try", "typeof", "var", "void", "while", "with", "null", "true", "false",
    "let", "static", "yield", "await", "async", "of", "get", "set"};
#define NKW (int)(sizeof kwtab / sizeof kwtab[0])

typedef struct {
    const char *p;
    int line;
    int t, pt, kw;
    const char *ts;
    double num;
    jsstr *s, *raw;
    bool nl, tail;
} lex_t;

typedef struct { void **v; int n, cap; } vec;
typedef struct fctx { struct fctx *up; vec vars; u8 *flags; bool arrow, is_async, is_gen; } fctx;
typedef struct bctx { struct bctx *up; vec lex, lexc, funcs; } bctx;

typedef struct {
    js *J;
    const char *src, *end, *file;
    lex_t L;
    fctx *fc;
    bctx *bc;
    jsjmp_t jmp;
    char *err; int errn;
    bool noin, strict;
    int depth;
} P;

void *js_arena(js *J, usize n) {
    n = (n + 7) & ~(usize)7;
    arena_t *a = J->arenas;
    if (!a || a->used + n > a->cap) {
        usize cap = n > 60000 ? n : 60000;
        a = js_sysgrow(J, NULL, sizeof(arena_t) + cap);
        a->used = 0; a->cap = cap; a->next = J->arenas;
        J->arenas = a;
    }
    void *r = a->data + a->used;
    a->used += n;
    memset(r, 0, n);
    return r;
}
static void vpush(P *p, vec *v, void *x) {
    if (v->n == v->cap) {
        int nc = v->cap ? v->cap * 2 : 8;
        void **nv = js_arena(p->J, nc * sizeof(void *));
        if (v->n) memcpy(nv, v->v, v->n * sizeof(void *));
        v->v = nv; v->cap = nc;
    }
    v->v[v->n++] = x;
}

static void perr(P *p, const char *fmt, ...) __attribute__((noreturn));
static void perr(P *p, const char *fmt, ...) {
    char m[200];
    jva_list ap;
    jva_start(ap, fmt);
    jvsnprintf(m, sizeof m, fmt, ap);
    jva_end(ap);
    jsnprintf(p->err, p->errn, "SyntaxError: %s (%s line %d)", m, p->file ? p->file : "script", p->L.line);
    js_longjmp(&p->jmp, 1);
}

static bool idstart(u8 c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_' || c == '$' || c >= 0x80; }
static bool idchar(u8 c) { return idstart(c) || (c >= '0' && c <= '9'); }
static bool isdig(u8 c) { return c >= '0' && c <= '9'; }
static int hexv(u8 c) { return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1; }

static const char *skip_space(P *p, const char *s, bool *nl) {
    const char *e = p->end;
    bool line_start = s == p->src;
    while (s < e) {
        u8 c = *s;
        if (c == '\n') { p->L.line++; *nl = true; line_start = true; s++; continue; }
        if (c == ' ' || c == '\t' || c == '\r' || c == '\v' || c == '\f') { s++; continue; }
        if (c == 0xC2 && s + 1 < e && (u8)s[1] == 0xA0) { s += 2; continue; }
        if (c == 0xEF && s + 2 < e && (u8)s[1] == 0xBB && (u8)s[2] == 0xBF) { s += 3; continue; }
        if (c == 0xE2 && s + 2 < e && (u8)s[1] == 0x80 && ((u8)s[2] == 0xA8 || (u8)s[2] == 0xA9)) { s += 3; *nl = true; continue; }
        if (c == '/' && s + 1 < e && s[1] == '/') { while (s < e && *s != '\n') s++; continue; }
        if (c == '<' && s + 3 < e && s[1] == '!' && s[2] == '-' && s[3] == '-') { while (s < e && *s != '\n') s++; continue; }
        if (c == '-' && (line_start || *nl) && s + 2 < e && s[1] == '-' && s[2] == '>') { while (s < e && *s != '\n') s++; continue; }
        if (c == '/' && s + 1 < e && s[1] == '*') {
            s += 2;
            while (s + 1 < e && !(s[0] == '*' && s[1] == '/')) { if (*s == '\n') { p->L.line++; *nl = true; } s++; }
            if (s + 1 >= e) perr(p, "unterminated comment");
            s += 2;
            continue;
        }
        break;
    }
    return s;
}

static const char *read_escape(P *p, const char *s, sbuf *b, bool *bad) {
    const char *e = p->end;
    if (s >= e) perr(p, "bad escape");
    char c = *s++;
    u32 cp;
    switch (c) {
    case 'n': sb_putc(b, '\n'); return s;
    case 't': sb_putc(b, '\t'); return s;
    case 'r': sb_putc(b, '\r'); return s;
    case 'b': sb_putc(b, '\b'); return s;
    case 'f': sb_putc(b, '\f'); return s;
    case 'v': sb_putc(b, '\v'); return s;
    case '\r': if (s < e && *s == '\n') s++; p->L.line++; return s;
    case '\n': p->L.line++; return s;
    case 'x':
        if (s + 2 > e || hexv(s[0]) < 0 || hexv(s[1]) < 0) { *bad = true; return s; }
        cp = hexv(s[0]) * 16 + hexv(s[1]);
        s += 2;
        break;
    case 'u':
        if (s < e && *s == '{') {
            s++; cp = 0;
            while (s < e && *s != '}') { int h = hexv(*s++); if (h < 0) { *bad = true; return s; } cp = cp * 16 + h; }
            s++;
        } else {
            if (s + 4 > e) { *bad = true; return s; }
            cp = 0;
            for (int i = 0; i < 4; i++) { int h = hexv(s[i]); if (h < 0) { *bad = true; return s; } cp = cp * 16 + h; }
            s += 4;
            if (cp >= 0xD800 && cp < 0xDC00 && s + 6 <= e && s[0] == '\\' && s[1] == 'u') {
                u32 lo = 0; bool ok = true;
                for (int i = 0; i < 4; i++) { int h = hexv(s[2 + i]); if (h < 0) ok = false; lo = lo * 16 + (h < 0 ? 0 : h); }
                if (ok && lo >= 0xDC00 && lo < 0xE000) { cp = 0x10000 + ((cp - 0xD800) << 10) + (lo - 0xDC00); s += 6; }
            }
        }
        break;
    default:
        if (c >= '0' && c <= '7') {
            cp = c - '0';
            if (s < e && *s >= '0' && *s <= '7') { cp = cp * 8 + (*s++ - '0'); if (cp < 32 && s < e && *s >= '0' && *s <= '7') cp = cp * 8 + (*s++ - '0'); }
            break;
        }
        sb_putc(b, c);
        return s;
    }
    char u[4];
    sb_put(b, u, js_utf8(cp, u));
    return s;
}

static int kwlookup(const char *s, int n) {
    if (n < 2 || n > 10) return 0;
    for (int i = 1; i < NKW; i++) if ((int)strlen(kwtab[i]) == n && !memcmp(kwtab[i], s, n)) return i;
    return 0;
}

static void lex_template(P *p, const char *s) {
    const char *e = p->end;
    sbuf b = {0, 0, 0, p->J}, raw = {0, 0, 0, p->J};
    bool bad = false;
    const char *r0 = s;
    for (;;) {
        if (s >= e) perr(p, "unterminated template");
        if (*s == '`') { p->L.tail = true; break; }
        if (*s == '$' && s + 1 < e && s[1] == '{') { p->L.tail = false; break; }
        if (*s == '\\') { s = read_escape(p, s + 1, &b, &bad); continue; }
        if (*s == '\r') { sb_putc(&b, '\n'); s++; if (s < e && *s == '\n') s++; p->L.line++; continue; }
        if (*s == '\n') p->L.line++;
        sb_putc(&b, *s++);
    }
    sb_put(&raw, r0, (int)(s - r0));
    p->L.s = js_intern_pin(p->J, b.s ? b.s : "", b.n);
    p->L.raw = js_intern_pin(p->J, raw.s ? raw.s : "", raw.n);
    sb_free(&b); sb_free(&raw);
    p->L.p = s + (p->L.tail ? 1 : 2);
    p->L.t = T_TEMPLATE;
}

static void next(P *p) {
    lex_t *L = &p->L;
    L->nl = false;
    const char *s = skip_space(p, L->p, &L->nl), *e = p->end;
    L->ts = s;
    L->kw = 0;
    if (s >= e) { L->t = T_EOF; L->p = s; return; }
    u8 c = *s;
    if (idstart(c) || (c == '\\' && s + 1 < e && s[1] == 'u')) {
        const char *q = s;
        if (c == '\\') {
            sbuf b = {0, 0, 0, p->J};
            bool bad = false;
            while (q < e && (idchar(*q) || *q == '\\')) { if (*q == '\\') q = read_escape(p, q + 1, &b, &bad); else sb_putc(&b, *q++); }
            L->s = js_intern_pin(p->J, b.s, b.n);
            sb_free(&b);
        } else {
            while (q < e && idchar(*q)) {
                if ((u8)*q == 0xE2 && q + 2 < e && (u8)q[1] == 0x80 && ((u8)q[2] == 0xA8 || (u8)q[2] == 0xA9)) break;
                if ((u8)*q == 0xC2 && q + 1 < e && (u8)q[1] == 0xA0) break;
                q++;
            }
            L->s = js_intern_pin(p->J, s, (int)(q - s));
            L->kw = kwlookup(s, (int)(q - s));
        }
        L->t = T_IDENT;
        L->p = q;
        return;
    }
    if (c == '#' && s + 1 < e && idstart(s[1])) {
        const char *q = s + 1;
        while (q < e && idchar(*q)) q++;
        L->s = js_intern_pin(p->J, s, (int)(q - s));
        L->t = T_PRIVATE;
        L->p = q;
        return;
    }
    if (isdig(c) || (c == '.' && s + 1 < e && isdig(s[1]))) {
        const char *q = s;
        double v = 0;
        if (c == '0' && q + 1 < e && (q[1] == 'x' || q[1] == 'X' || q[1] == 'o' || q[1] == 'O' || q[1] == 'b' || q[1] == 'B')) {
            int base = (q[1] | 32) == 'x' ? 16 : (q[1] | 32) == 'o' ? 8 : 2;
            q += 2;
            while (q < e) {
                if (*q == '_') { q++; continue; }
                int h = hexv(*q);
                if (h < 0 || h >= base) break;
                v = v * base + h;
                q++;
            }
        } else if (c == '0' && q + 1 < e && isdig(q[1])) {
            const char *r = q + 1;
            bool oct = true;
            while (r < e && isdig(*r)) { if (*r > '7') oct = false; r++; }
            if (oct) { for (q++; q < r; q++) v = v * 8 + (*q - '0'); }
            else { int used; v = js_strtod(q, (int)(e - q), &used); q += used; }
        } else {
            char buf[400];
            int n = 0;
            const char *r = q;
            while (r < e && n < 390 && (isdig(*r) || *r == '_' || *r == '.' || *r == 'e' || *r == 'E' ||
                   ((*r == '+' || *r == '-') && (r[-1] == 'e' || r[-1] == 'E')))) {
                if (*r == '.' && memchr(buf, '.', n)) break;
                if ((*r == 'e' || *r == 'E') && (memchr(buf, 'e', n) || memchr(buf, 'E', n))) break;
                if (*r != '_') buf[n++] = *r;
                r++;
            }
            int used;
            v = js_strtod(buf, n, &used);
            if (!used) perr(p, "bad number");

            int k = 0;
            q = s;
            while (k < used) { if (*q != '_') k++; q++; }
        }
        if (q < e && *q == 'n') q++;
        if (q < e && idstart(*q)) perr(p, "identifier right after a number");
        L->num = v;
        L->t = T_NUM;
        L->p = q;
        return;
    }
    if (c == '"' || c == '\'') {
        sbuf b = {0, 0, 0, p->J};
        bool bad = false;
        const char *q = s + 1;
        for (;;) {
            if (q >= e || *q == '\n') perr(p, "unterminated string");
            if (*q == c) break;
            if (*q == '\\') { q = read_escape(p, q + 1, &b, &bad); continue; }
            sb_putc(&b, *q++);
        }
        L->s = js_intern_pin(p->J, b.s ? b.s : "", b.n);
        sb_free(&b);
        L->t = T_STR;
        L->p = q + 1;
        return;
    }
    if (c == '`') { lex_template(p, s + 1); return; }

    static const struct { const char *s; int t; } ops[] = {
        {">>>=", PT_USHREQ}, {"...", PT_ELLIPSIS}, {"===", PT_SEQ}, {"!==", PT_SNE}, {"**=", PT_EXPEQ}, {"<<=", PT_SHLEQ},
        {">>=", PT_SHREQ}, {">>>", PT_USHR}, {"&&=", PT_LANDEQ}, {"||=", PT_LOREQ}, {"?" "?=", PT_NULLEQ},
        {"<=", PT_LE}, {">=", PT_GE}, {"==", PT_EQ}, {"!=", PT_NE}, {"**", PT_EXP}, {"++", PT_INC}, {"--", PT_DEC},
        {"<<", PT_SHL}, {">>", PT_SHR}, {"&&", PT_AND}, {"||", PT_OR}, {"?" "?", PT_NULLISH}, {"=>", PT_ARROW},
        {"+=", PT_ADDEQ}, {"-=", PT_SUBEQ}, {"*=", PT_MULEQ}, {"/=", PT_DIVEQ}, {"%=", PT_MODEQ}, {"&=", PT_ANDEQ},
        {"|=", PT_OREQ}, {"^=", PT_XOREQ}, {0, 0}};
    for (int i = 0; ops[i].s; i++) {
        int n = (int)strlen(ops[i].s);
        if (s + n <= e && !memcmp(s, ops[i].s, n)) { L->t = T_PUNCT; L->pt = ops[i].t; L->p = s + n; return; }
    }
    if (c == '?' && s + 1 < e && s[1] == '.' && !(s + 2 < e && isdig(s[2]))) { L->t = T_PUNCT; L->pt = PT_OPTDOT; L->p = s + 2; return; }
    if (strchr("{}()[];,<>+-*/%&|^!~?:=.@", c)) { L->t = T_PUNCT; L->pt = c; L->p = s + 1; return; }
    perr(p, "unexpected character '%c'", c);
}

static void lex_regex(P *p) {
    const char *s = p->L.ts + 1, *e = p->end;
    bool cls = false;
    const char *b = s;
    for (;;) {
        if (s >= e || *s == '\n') perr(p, "unterminated regular expression");
        if (*s == '\\') { s += 2; continue; }
        if (*s == '[') cls = true;
        else if (*s == ']') cls = false;
        else if (*s == '/' && !cls) break;
        s++;
    }
    p->L.s = js_intern_pin(p->J, b, (int)(s - b));
    s++;
    const char *f = s;
    while (s < e && idchar(*s)) s++;
    p->L.raw = js_intern_pin(p->J, f, (int)(s - f));
    p->L.t = T_REGEX;
    p->L.p = s;
}

static bool isp(P *p, int c) { return p->L.t == T_PUNCT && p->L.pt == c; }
static bool iskw(P *p, int k) { return p->L.t == T_IDENT && p->L.kw == k; }
static bool eat(P *p, int c) { if (isp(p, c)) { next(p); return true; } return false; }
static const char *tokname(P *p) {
    static char b[40];
    if (p->L.t == T_EOF) return "end of script";
    int n = (int)(p->L.p - p->L.ts);
    if (n > 30) n = 30;
    memcpy(b, p->L.ts, n); b[n] = 0;
    return b;
}
static void expect(P *p, int c) {
    if (!eat(p, c)) {
        if (c < 256) perr(p, "expected '%c' but found '%s'", c, tokname(p));
        perr(p, "unexpected '%s'", tokname(p));
    }
}
static void semi(P *p) {
    if (eat(p, ';')) return;
    if (isp(p, '}') || p->L.t == T_EOF || p->L.nl) return;
    perr(p, "unexpected '%s'", tokname(p));
}
static node *mk(P *p, int type) {
    node *n = js_arena(p->J, sizeof(node));
    n->type = type;
    n->line = p->L.line;
    return n;
}
static void setlist(P *p, node *n, vec *v) {
    n->n = v->n;
    n->list = (node **)v->v;
}
static bool is_ident(P *p) { return p->L.t == T_IDENT && (p->L.kw == 0 || p->L.kw >= KW_LET); }
static jsstr *ident(P *p) {
    if (!is_ident(p)) perr(p, "expected a name but found '%s'", tokname(p));
    jsstr *s = p->L.s;
    next(p);
    return s;
}
static void note_arguments(P *p) {
    for (fctx *f = p->fc; f; f = f->up) if (!f->arrow) { if (f->flags) *f->flags |= FN_ARGS; return; }
}

static node *parse_assign(P *p);
static node *parse_expr(P *p);
static node *parse_stmt(P *p);
static node *parse_block(P *p, bctx *bc);
static node *parse_function(P *p, int flags, bool decl, const char *start);
static node *parse_class(P *p, bool decl);
static node *parse_target(P *p);
static node *parse_lhs(P *p);
static node *parse_unary(P *p);

static void pat_names(P *p, node *n, vec *out) {
    if (!n) return;
    switch (n->type) {
    case N_IDENT: vpush(p, out, n->str); break;
    case N_DEFAULT: pat_names(p, n->a, out); break;
    case N_REST: pat_names(p, n->a, out); break;
    case N_ARRPAT: for (int i = 0; i < n->n; i++) pat_names(p, n->list[i], out); break;
    case N_OBJPAT: for (int i = 0; i < n->n; i++) pat_names(p, n->list[i]->type == N_PROP ? n->list[i]->b : n->list[i], out); break;
    }
}
static void declare(P *p, node *pat, int kind) {
    vec names = {0};
    pat_names(p, pat, &names);
    for (int i = 0; i < names.n; i++) {
        if (kind == V_VAR) { if (p->fc) vpush(p, &p->fc->vars, names.v[i]); }
        else if (p->bc) { vpush(p, &p->bc->lex, names.v[i]); vpush(p, &p->bc->lexc, (void *)(uptr)(kind == V_CONST)); }
    }
}

static node *to_pattern(P *p, node *e) {
    switch (e->type) {
    case N_IDENT: case N_MEMBER: case N_INDEX: return e;
    case N_ASSIGN:
        if (e->op != OP_ASSIGN) break;
        { node *d = mk(p, N_DEFAULT); d->a = to_pattern(p, e->a); d->b = e->b; return d; }
    case N_ARRAY: {
        node *a = mk(p, N_ARRPAT);
        a->n = e->n;
        a->list = e->list;
        for (int i = 0; i < e->n; i++) {
            node *x = e->list[i];
            if (x->type == N_HOLE) continue;
            if (x->type == N_SPREAD) { node *r = mk(p, N_REST); r->a = to_pattern(p, x->a); a->list[i] = r; }
            else a->list[i] = to_pattern(p, x);
        }
        return a;
    }
    case N_OBJECT: {
        node *o = mk(p, N_OBJPAT);
        o->n = e->n;
        o->list = e->list;
        for (int i = 0; i < e->n; i++) {
            node *x = e->list[i];
            if (x->op == PK_SPREAD) { node *r = mk(p, N_REST); r->a = to_pattern(p, x->a); o->list[i] = r; continue; }
            if (x->op != PK_INIT) perr(p, "invalid destructuring target");
            x->b = to_pattern(p, x->b);
        }
        return o;
    }
    case N_DEFAULT: case N_ARRPAT: case N_OBJPAT: return e;
    }
    perr(p, "invalid assignment target");
}

static node *parse_binding_elem(P *p) {
    node *t = parse_target(p);
    if (eat(p, '=')) { node *d = mk(p, N_DEFAULT); d->a = t; d->b = parse_assign(p); return d; }
    return t;
}
static node *prop_key(P *p, node *prop) {
    node *k = mk(p, N_STR);
    if (p->L.t == T_STR || p->L.t == T_IDENT || p->L.t == T_PRIVATE) { k->str = p->L.s; next(p); }
    else if (p->L.t == T_NUM) { char b[40]; int n = js_numfmt(p->L.num, b); k->str = js_intern_pin(p->J, b, n); next(p); }
    else if (eat(p, '[')) { k = parse_assign(p); expect(p, ']'); prop->flag = 1; }
    else perr(p, "unexpected '%s' in object", tokname(p));
    return k;
}
static node *parse_target(P *p) {
    if (eat(p, '[')) {
        node *a = mk(p, N_ARRPAT);
        vec v = {0};
        while (!isp(p, ']')) {
            if (isp(p, ',')) { next(p); vpush(p, &v, mk(p, N_HOLE)); continue; }
            if (eat(p, PT_ELLIPSIS)) { node *r = mk(p, N_REST); r->a = parse_target(p); vpush(p, &v, r); }
            else vpush(p, &v, parse_binding_elem(p));
            if (!isp(p, ']')) expect(p, ',');
        }
        next(p);
        setlist(p, a, &v);
        return a;
    }
    if (eat(p, '{')) {
        node *o = mk(p, N_OBJPAT);
        vec v = {0};
        while (!isp(p, '}')) {
            if (eat(p, PT_ELLIPSIS)) { node *r = mk(p, N_REST); r->a = parse_target(p); vpush(p, &v, r); }
            else {
                node *pr = mk(p, N_PROP);
                bool shorthand = is_ident(p);
                jsstr *nm = p->L.s;
                pr->a = prop_key(p, pr);
                if (eat(p, ':')) pr->b = parse_binding_elem(p);
                else {
                    if (!shorthand) perr(p, "expected ':'");
                    node *id = mk(p, N_IDENT); id->str = nm;
                    pr->b = id;
                    if (eat(p, '=')) { node *d = mk(p, N_DEFAULT); d->a = id; d->b = parse_assign(p); pr->b = d; }
                }
                vpush(p, &v, pr);
            }
            if (!isp(p, '}')) expect(p, ',');
        }
        next(p);
        setlist(p, o, &v);
        return o;
    }
    node *id = mk(p, N_IDENT);
    id->str = ident(p);
    return id;
}

static node *parse_template(P *p, node **rawlist_out) {
    node *t = mk(p, N_TEMPLATE);
    vec v = {0};
    for (;;) {
        node *s = mk(p, N_STR);
        s->str = p->L.s;
        node *r = mk(p, N_STR);
        r->str = p->L.raw;
        s->a = r;
        vpush(p, &v, s);
        if (p->L.tail) { next(p); break; }
        next(p);
        vpush(p, &v, parse_expr(p));
        if (!isp(p, '}')) perr(p, "expected '}' in template");
        lex_template(p, p->L.ts + 1);
    }
    setlist(p, t, &v);
    (void)rawlist_out;
    return t;
}

static node *parse_args(P *p, node *call) {
    vec v = {0};
    while (!isp(p, ')')) {
        if (eat(p, PT_ELLIPSIS)) { node *s = mk(p, N_SPREAD); s->a = parse_assign(p); vpush(p, &v, s); }
        else vpush(p, &v, parse_assign(p));
        if (!isp(p, ')')) expect(p, ',');
    }
    next(p);
    setlist(p, call, &v);
    return call;
}

static node *parse_object(P *p) {
    node *o = mk(p, N_OBJECT);
    vec v = {0};
    while (!isp(p, '}')) {
        node *pr = mk(p, N_PROP);
        if (eat(p, PT_ELLIPSIS)) { pr->op = PK_SPREAD; pr->a = parse_assign(p); vpush(p, &v, pr); if (!isp(p, '}')) expect(p, ','); continue; }
        int flags = 0;
        const char *start = p->L.ts;
        if ((iskw(p, KW_GET) || iskw(p, KW_SET) || iskw(p, KW_ASYNC))) {
            lex_t save = p->L;
            int k = p->L.kw;
            next(p);
            if (isp(p, ',') || isp(p, ':') || isp(p, '(') || isp(p, '}') || isp(p, '=') || (k == KW_ASYNC && p->L.nl)) p->L = save;
            else if (k == KW_GET) pr->op = PK_GET;
            else if (k == KW_SET) pr->op = PK_SET;
            else flags |= FN_ASYNC;
        }
        if (eat(p, '*')) flags |= FN_GEN;
        bool shorthand = is_ident(p) && !pr->op && !flags;
        jsstr *nm = p->L.s;
        pr->a = prop_key(p, pr);
        if (pr->op == PK_GET || pr->op == PK_SET) { pr->b = parse_function(p, FN_METHOD, false, start); }
        else if (isp(p, '(')) { pr->op = PK_METHOD; pr->b = parse_function(p, FN_METHOD | flags, false, start); }
        else if (eat(p, ':')) { pr->op = PK_INIT; pr->b = parse_assign(p); }
        else if (shorthand) {
            node *id = mk(p, N_IDENT); id->str = nm;
            if (nm == p->J->s_arguments) note_arguments(p);
            pr->op = PK_INIT;
            pr->b = id;
            if (isp(p, '=')) { next(p); node *as = mk(p, N_ASSIGN); as->op = OP_ASSIGN; as->a = id; as->b = parse_assign(p); pr->b = as; }
        } else perr(p, "unexpected '%s' in object", tokname(p));
        vpush(p, &v, pr);
        if (!isp(p, '}')) expect(p, ',');
    }
    next(p);
    setlist(p, o, &v);
    return o;
}

static bool regex_may_follow(const lex_t *L) {
    if (L->t == T_PUNCT) return L->pt != ')' && L->pt != ']' && L->pt != '}';
    return L->t == T_IDENT && (L->kw == KW_RETURN || L->kw == KW_TYPEOF || L->kw == KW_IN || L->kw == KW_OF || L->kw == KW_CASE || L->kw == KW_VOID || L->kw == KW_DELETE || L->kw == KW_THROW || L->kw == KW_ELSE || L->kw == KW_DO);
}

static bool may_be_parameters(P *p) {
    next(p);
    if (isp(p, ')') || isp(p, '{') || isp(p, '[') || isp(p, PT_ELLIPSIS)) return true;
    if (p->L.t != T_IDENT) return false;
    next(p);
    return isp(p, ',') || isp(p, ')') || isp(p, '=');
}

static bool arrow_after_parens(P *p) {
    lex_t save = p->L, before;
    bool worth = may_be_parameters(p);
    p->L = save;
    if (!worth) return false;
    int depth = 0;
    char stack[256];
    int sp = 0;
    bool r = false;
    for (;;) {
        if (p->L.t == T_EOF) break;
        if (p->L.t == T_PUNCT) {
            int c = p->L.pt;
            if (c == '(' || c == '[' || c == '{') { if (sp < 256) stack[sp++] = (char)c; depth++; }
            else if (c == ')' || c == ']' || c == '}') {
                if (c == '}' && sp && stack[sp - 1] == 'T') { sp--; depth--; lex_template(p, p->L.ts + 1); if (!p->L.tail) { if (sp < 256) stack[sp++] = 'T'; depth++; } next(p); continue; }
                if (sp) sp--;
                depth--;
                if (depth == 0) { next(p); r = isp(p, PT_ARROW) && !p->L.nl; break; }
            }
        } else if (p->L.t == T_TEMPLATE && !p->L.tail) { if (sp < 256) stack[sp++] = 'T'; depth++; }
        before = p->L;
        next(p);
        if ((isp(p, '/') || isp(p, PT_DIVEQ)) && regex_may_follow(&before)) lex_regex(p);
    }
    p->L = save;
    return r;
}

static node *parse_arrow(P *p, int flags, const char *start) {
    node *f = mk(p, N_FUNC);
    f->flag = FN_ARROW | flags;
    f->sc = js_arena(p->J, sizeof(scope_t));
    fctx fc = {p->fc, {0}, &f->flag, true, (flags & FN_ASYNC) != 0, false};
    bctx bc = {0};
    bc.up = p->bc;
    p->fc = &fc;
    p->bc = &bc;
    vec params = {0};
    if (is_ident(p)) { node *id = mk(p, N_IDENT); id->str = ident(p); vpush(p, &params, id); }
    else {
        expect(p, '(');
        while (!isp(p, ')')) {
            if (eat(p, PT_ELLIPSIS)) { node *r = mk(p, N_REST); r->a = parse_target(p); vpush(p, &params, r); }
            else vpush(p, &params, parse_binding_elem(p));
            if (!isp(p, ')')) expect(p, ',');
        }
        next(p);
    }
    setlist(p, f, &params);
    expect(p, PT_ARROW);
    f->flag2 = p->strict;
    if (isp(p, '{')) {
        f->b = parse_block(p, &bc);
    } else {
        bool noin = p->noin;
        p->noin = false;
        f->b = parse_assign(p);
        p->noin = noin;
        f->flag |= FN_EXPRBODY;
    }
    f->sc->vars = (jsstr **)fc.vars.v;
    f->sc->nvars = fc.vars.n;
    f->sc->src = start;
    f->sc->srclen = (int)(p->L.ts - start);
    while (f->sc->srclen > 0 && (start[f->sc->srclen - 1] == ' ' || start[f->sc->srclen - 1] == '\n' || start[f->sc->srclen - 1] == ';' || start[f->sc->srclen - 1] == '\r')) f->sc->srclen--;
    f->sc->file = p->file;
    p->fc = fc.up;
    p->bc = bc.up;
    return f;
}

static node *parse_primary(P *p) {
    lex_t *L = &p->L;
    node *n;
    if (++p->depth > 400) perr(p, "the code is nested too deeply");
    switch (L->t) {
    case T_NUM: n = mk(p, N_NUM); n->num = L->num; next(p); p->depth--; return n;
    case T_STR: n = mk(p, N_STR); n->str = L->s; next(p); p->depth--; return n;
    case T_TEMPLATE: n = parse_template(p, NULL); p->depth--; return n;
    case T_PRIVATE: n = mk(p, N_STR); n->str = L->s; next(p); p->depth--; return n;
    case T_PUNCT:
        if (L->pt == '/' || L->pt == PT_DIVEQ) {
            lex_regex(p);
            n = mk(p, N_REGEX);
            n->str = L->s;
            node *fl = mk(p, N_STR);
            fl->str = L->raw;
            n->b = fl;
            next(p);
            p->depth--;
            return n;
        }
        if (L->pt == '(') {
            next(p);
            bool noin = p->noin;
            p->noin = false;
            n = parse_expr(p);
            p->noin = noin;
            expect(p, ')');
            p->depth--;
            return n;
        }
        if (L->pt == '[') {
            next(p);
            n = mk(p, N_ARRAY);
            vec v = {0};
            while (!isp(p, ']')) {
                if (isp(p, ',')) { next(p); vpush(p, &v, mk(p, N_HOLE)); continue; }
                if (eat(p, PT_ELLIPSIS)) { node *s = mk(p, N_SPREAD); s->a = parse_assign(p); vpush(p, &v, s); }
                else vpush(p, &v, parse_assign(p));
                if (!isp(p, ']')) expect(p, ',');
            }
            next(p);
            setlist(p, n, &v);
            p->depth--;
            return n;
        }
        if (L->pt == '{') { next(p); n = parse_object(p); p->depth--; return n; }
        break;
    case T_IDENT:
        switch (L->kw) {
        case KW_THIS: next(p); p->depth--; return mk(p, N_THIS);
        case KW_NULL: next(p); p->depth--; return mk(p, N_NULL);
        case KW_TRUE: next(p); p->depth--; return mk(p, N_TRUE);
        case KW_FALSE: next(p); p->depth--; return mk(p, N_FALSE);
        case KW_FUNCTION: { const char *st = L->ts; next(p); int fl = eat(p, '*') ? FN_GEN : 0; n = parse_function(p, fl, false, st); p->depth--; return n; }
        case KW_CLASS: n = parse_class(p, false); p->depth--; return n;
        case KW_SUPER: next(p); p->depth--; return mk(p, N_SUPER);
        case KW_ASYNC: {
            lex_t save = *L;
            next(p);
            if (iskw(p, KW_FUNCTION) && !L->nl) {
                next(p);
                int fl = FN_ASYNC | (eat(p, '*') ? FN_GEN : 0);
                n = parse_function(p, fl, false, save.ts);
                p->depth--;
                return n;
            }
            *L = save;
            break;
        }
        case KW_IMPORT: perr(p, "modules (import) are not supported");
        case KW_NEW: n = parse_lhs(p); p->depth--; return n;
        }
        if (L->kw && L->kw < KW_LET) perr(p, "unexpected '%s'", tokname(p));
        n = mk(p, N_IDENT);
        n->str = L->s;
        if (n->str == p->J->s_arguments) note_arguments(p);
        next(p);
        p->depth--;
        return n;
    }
    perr(p, "unexpected '%s'", tokname(p));
}

static node *parse_tail(P *p, node *e, bool no_call) {
    bool opt = false;
    for (;;) {
        if (isp(p, '.')) {
            next(p);
            node *m = mk(p, N_MEMBER);
            m->a = e;
            if (p->L.t != T_IDENT && p->L.t != T_PRIVATE) perr(p, "expected a property name after '.'");
            m->str = p->L.s;
            next(p);
            e = m;
        } else if (isp(p, PT_OPTDOT)) {
            if (no_call) perr(p, "optional chain after new");
            next(p);
            opt = true;
            node *m;
            if (eat(p, '(')) { m = mk(p, N_CALL); m->a = e; parse_args(p, m); }
            else if (eat(p, '[')) { m = mk(p, N_INDEX); m->a = e; m->b = parse_expr(p); expect(p, ']'); }
            else {
                m = mk(p, N_MEMBER);
                m->a = e;
                if (p->L.t != T_IDENT && p->L.t != T_PRIVATE) perr(p, "expected a property name after '?.'");
                m->str = p->L.s;
                next(p);
            }
            m->flag = 1;
            e = m;
        } else if (isp(p, '[')) {
            next(p);
            node *m = mk(p, N_INDEX);
            m->a = e;
            bool noin = p->noin;
            p->noin = false;
            m->b = parse_expr(p);
            p->noin = noin;
            expect(p, ']');
            e = m;
        } else if (isp(p, '(') && !no_call) {
            next(p);
            node *c = mk(p, N_CALL);
            c->a = e;
            parse_args(p, c);
            e = c;
        } else if (p->L.t == T_TEMPLATE && !no_call) {
            node *t = mk(p, N_TAGGED);
            t->a = e;
            t->b = parse_template(p, NULL);
            e = t;
        } else break;
    }
    if (opt) { node *o = mk(p, N_OPTCHAIN); o->a = e; e = o; }
    return e;
}

static node *parse_lhs(P *p) {
    if (iskw(p, KW_NEW)) {
        next(p);
        if (eat(p, '.')) {
            if (p->L.t != T_IDENT) perr(p, "expected new.target");
            next(p);
            return parse_tail(p, mk(p, N_NEWTARGET), false);
        }
        node *n = mk(p, N_NEW);
        node *callee = iskw(p, KW_NEW) ? parse_lhs(p) : parse_primary(p);
        n->a = parse_tail(p, callee, true);
        if (eat(p, '(')) parse_args(p, n);
        return parse_tail(p, n, false);
    }
    return parse_tail(p, parse_primary(p), false);
}

static node *parse_unary(P *p) {
    lex_t *L = &p->L;
    int op = 0;
    if (L->t == T_PUNCT) {
        switch (L->pt) {
        case '!': op = OP_NOT; break;
        case '~': op = OP_BNOT; break;
        case '-': op = OP_NEG; break;
        case '+': op = OP_PLUS; break;
        case PT_INC: case PT_DEC: {
            int o = L->pt == PT_INC ? OP_INC : OP_DEC;
            next(p);
            node *u = mk(p, N_UPDATE);
            u->op = o;
            u->flag = 1;
            u->a = parse_unary(p);
            if (u->a->type != N_IDENT && u->a->type != N_MEMBER && u->a->type != N_INDEX) perr(p, "invalid ++/-- target");
            return u;
        }
        }
    } else if (L->t == T_IDENT) {
        if (L->kw == KW_TYPEOF) op = OP_TYPEOF;
        else if (L->kw == KW_VOID) op = OP_VOID;
        else if (L->kw == KW_DELETE) op = OP_DELETE;
        else if (L->kw == KW_AWAIT && p->fc && p->fc->is_async) {
            next(p);
            node *a = mk(p, N_AWAIT);
            a->a = parse_unary(p);
            return a;
        }
    }
    if (op) {
        next(p);
        node *u = mk(p, N_UNARY);
        u->op = op;
        u->a = parse_unary(p);
        if (isp(p, PT_EXP)) perr(p, "use parentheses with ** after a unary operator");
        return u;
    }
    node *e = parse_lhs(p);
    if ((isp(p, PT_INC) || isp(p, PT_DEC)) && !L->nl) {
        if (e->type != N_IDENT && e->type != N_MEMBER && e->type != N_INDEX) perr(p, "invalid ++/-- target");
        node *u = mk(p, N_UPDATE);
        u->op = L->pt == PT_INC ? OP_INC : OP_DEC;
        u->a = e;
        next(p);
        return u;
    }
    return e;
}

static int binop(P *p, int *prec) {
    lex_t *L = &p->L;
    if (L->t == T_IDENT) {
        if (L->kw == KW_INSTANCEOF) { *prec = 8; return OP_INSTANCEOF; }
        if (L->kw == KW_IN && !p->noin) { *prec = 8; return OP_IN; }
        return 0;
    }
    if (L->t != T_PUNCT) return 0;
    switch (L->pt) {
    case PT_NULLISH: *prec = 1; return OP_NULLISH;
    case PT_OR: *prec = 2; return OP_OR;
    case PT_AND: *prec = 3; return OP_AND;
    case '|': *prec = 4; return OP_BOR;
    case '^': *prec = 5; return OP_BXOR;
    case '&': *prec = 6; return OP_BAND;
    case PT_EQ: *prec = 7; return OP_EQ;
    case PT_NE: *prec = 7; return OP_NE;
    case PT_SEQ: *prec = 7; return OP_SEQ;
    case PT_SNE: *prec = 7; return OP_SNE;
    case '<': *prec = 8; return OP_LT;
    case '>': *prec = 8; return OP_GT;
    case PT_LE: *prec = 8; return OP_LE;
    case PT_GE: *prec = 8; return OP_GE;
    case PT_SHL: *prec = 9; return OP_SHL;
    case PT_SHR: *prec = 9; return OP_SHR;
    case PT_USHR: *prec = 9; return OP_USHR;
    case '+': *prec = 10; return OP_ADD;
    case '-': *prec = 10; return OP_SUB;
    case '*': *prec = 11; return OP_MUL;
    case '/': *prec = 11; return OP_DIV;
    case '%': *prec = 11; return OP_MOD;
    case PT_EXP: *prec = 12; return OP_EXP;
    }
    return 0;
}

static node *parse_binary(P *p, int minprec) {
    node *left = parse_unary(p);
    for (;;) {
        int prec, op = binop(p, &prec);
        if (!op || prec < minprec) return left;
        next(p);
        node *right = op == OP_EXP ? parse_binary(p, prec) : parse_binary(p, prec + 1);
        node *b = mk(p, op == OP_AND || op == OP_OR || op == OP_NULLISH ? N_LOGICAL : N_BINARY);
        b->op = op;
        b->a = left;
        b->b = right;
        left = b;
    }
}

static node *parse_cond(P *p) {
    node *c = parse_binary(p, 1);
    if (!isp(p, '?')) return c;
    next(p);
    node *n = mk(p, N_COND);
    n->a = c;
    bool noin = p->noin;
    p->noin = false;
    n->b = parse_assign(p);
    p->noin = noin;
    expect(p, ':');
    n->c = parse_assign(p);
    return n;
}

static int assignop(P *p) {
    if (p->L.t != T_PUNCT) return 0;
    switch (p->L.pt) {
    case '=': return OP_ASSIGN;
    case PT_ADDEQ: return OP_ADD;
    case PT_SUBEQ: return OP_SUB;
    case PT_MULEQ: return OP_MUL;
    case PT_DIVEQ: return OP_DIV;
    case PT_MODEQ: return OP_MOD;
    case PT_EXPEQ: return OP_EXP;
    case PT_SHLEQ: return OP_SHL;
    case PT_SHREQ: return OP_SHR;
    case PT_USHREQ: return OP_USHR;
    case PT_ANDEQ: return OP_BAND;
    case PT_OREQ: return OP_BOR;
    case PT_XOREQ: return OP_BXOR;
    case PT_LANDEQ: return OP_AND;
    case PT_LOREQ: return OP_OR;
    case PT_NULLEQ: return OP_NULLISH;
    }
    return 0;
}

static node *parse_assign(P *p) {
    lex_t *L = &p->L;
    const char *start = L->ts;

    if (L->t == T_IDENT && L->kw == KW_ASYNC) {
        lex_t save = *L;
        next(p);
        if (!L->nl && (is_ident(p) || isp(p, '('))) {
            bool arrow = false;
            if (is_ident(p)) { lex_t s2 = *L; next(p); arrow = isp(p, PT_ARROW); *L = s2; }
            else arrow = arrow_after_parens(p);
            if (arrow) return parse_arrow(p, FN_ASYNC, start);
        }
        *L = save;
    }
    if (is_ident(p) && !(L->kw == KW_YIELD && p->fc && p->fc->is_gen)) {
        lex_t save = *L;
        next(p);
        bool arrow = isp(p, PT_ARROW) && !L->nl;
        *L = save;
        if (arrow) return parse_arrow(p, 0, start);
    }
    if (isp(p, '(') && arrow_after_parens(p)) return parse_arrow(p, 0, start);

    if (iskw(p, KW_YIELD) && p->fc && p->fc->is_gen) {
        next(p);
        node *y = mk(p, N_YIELD);
        if (eat(p, '*')) { y->flag = 1; y->a = parse_assign(p); }
        else if (!L->nl && !isp(p, ')') && !isp(p, ']') && !isp(p, '}') && !isp(p, ',') && !isp(p, ';') && !isp(p, ':') && L->t != T_EOF && !iskw(p, KW_IN))
            y->a = parse_assign(p);
        return y;
    }
    node *left = parse_cond(p);
    int op = assignop(p);
    if (!op) return left;
    if (op == OP_ASSIGN && (left->type == N_ARRAY || left->type == N_OBJECT)) left = to_pattern(p, left);
    else if (left->type != N_IDENT && left->type != N_MEMBER && left->type != N_INDEX) perr(p, "invalid assignment target");
    next(p);
    node *a = mk(p, N_ASSIGN);
    a->op = op;
    a->a = left;
    a->b = parse_assign(p);
    return a;
}

static node *parse_expr(P *p) {
    node *e = parse_assign(p);
    if (!isp(p, ',')) return e;
    node *s = mk(p, N_SEQ);
    vec v = {0};
    vpush(p, &v, e);
    while (eat(p, ',')) vpush(p, &v, parse_assign(p));
    setlist(p, s, &v);
    return s;
}

static node *parse_function(P *p, int flags, bool decl, const char *start) {
    node *f = mk(p, N_FUNC);
    f->flag = flags;
    f->sc = js_arena(p->J, sizeof(scope_t));
    if (is_ident(p)) { node *id = mk(p, N_IDENT); id->str = ident(p); f->a = id; }
    else if (decl) perr(p, "a function needs a name");
    fctx fc = {p->fc, {0}, &f->flag, false, (flags & FN_ASYNC) != 0, (flags & FN_GEN) != 0};
    bctx bc = {0};
    bc.up = p->bc;
    p->fc = &fc;
    p->bc = &bc;
    expect(p, '(');
    vec params = {0};
    while (!isp(p, ')')) {
        if (eat(p, PT_ELLIPSIS)) { node *r = mk(p, N_REST); r->a = parse_target(p); vpush(p, &params, r); }
        else vpush(p, &params, parse_binding_elem(p));
        if (!isp(p, ')')) expect(p, ',');
    }
    next(p);
    setlist(p, f, &params);
    if (!isp(p, '{')) perr(p, "expected '{' to start the function body");
    bool noin = p->noin, strict = p->strict;
    p->noin = false;
    f->b = parse_block(p, &bc);
    p->noin = noin;
    f->flag2 = p->strict;
    p->strict = strict;
    f->sc->vars = (jsstr **)fc.vars.v;
    f->sc->nvars = fc.vars.n;
    f->sc->src = start;
    f->sc->srclen = (int)(p->L.ts - start);
    while (f->sc->srclen > 0 && start[f->sc->srclen - 1] != '}') f->sc->srclen--;
    f->sc->file = p->file;
    p->fc = fc.up;
    p->bc = bc.up;
    return f;
}

static node *parse_class(P *p, bool decl) {
    const char *start = p->L.ts;
    bool strict = p->strict;
    p->strict = true;
    next(p);
    node *c = mk(p, N_CLASS);
    c->sc = js_arena(p->J, sizeof(scope_t));
    if (is_ident(p) && !iskw(p, KW_EXTENDS)) { node *id = mk(p, N_IDENT); id->str = ident(p); c->a = id; }
    else if (decl) perr(p, "a class needs a name");
    if (iskw(p, KW_EXTENDS)) { next(p); c->b = parse_lhs(p); }
    expect(p, '{');
    vec members = {0}, fields = {0};
    while (!isp(p, '}')) {
        if (eat(p, ';')) continue;
        node *m = mk(p, N_PROP);
        const char *mstart = p->L.ts;
        if (iskw(p, KW_STATIC)) {
            lex_t save = p->L;
            next(p);
            if (isp(p, '(') || isp(p, '=') || isp(p, ';') || isp(p, '}')) p->L = save;
            else m->flag2 = 1;
        }
        if (m->flag2 && isp(p, '{')) {
            fctx fc = {p->fc, {0}, NULL, false, false, false};
            node *f = mk(p, N_FUNC);
            f->flag = FN_METHOD;
            fc.flags = &f->flag;
            f->sc = js_arena(p->J, sizeof(scope_t));
            bctx bc = {0};
            bc.up = p->bc;
            p->fc = &fc; p->bc = &bc;
            f->b = parse_block(p, &bc);
            f->sc->vars = (jsstr **)fc.vars.v; f->sc->nvars = fc.vars.n;
            p->fc = fc.up; p->bc = bc.up;
            m->op = PK_METHOD; m->flag |= 2; m->b = f;
            vpush(p, &members, m);
            continue;
        }
        int flags = 0;
        if (iskw(p, KW_GET) || iskw(p, KW_SET) || iskw(p, KW_ASYNC)) {
            lex_t save = p->L;
            int k = p->L.kw;
            next(p);
            if (isp(p, '(') || isp(p, '=') || isp(p, ';') || isp(p, '}') || (p->L.nl && k == KW_ASYNC)) p->L = save;
            else if (k == KW_GET) m->op = PK_GET;
            else if (k == KW_SET) m->op = PK_SET;
            else flags |= FN_ASYNC;
        }
        if (eat(p, '*')) flags |= FN_GEN;
        m->a = prop_key(p, m);
        if (isp(p, '(')) {
            bool ctor = !m->flag2 && !(m->flag & 1) && m->a->str && !strcmp(m->a->str->s, "constructor");
            if (!m->op) m->op = PK_METHOD;
            node *f = parse_function(p, FN_METHOD | flags | (ctor ? FN_CTOR | (c->b ? FN_DERIVED : 0) : 0), false, ctor ? start : mstart);
            m->b = f;
            if (ctor) { c->c = f; continue; }
            vpush(p, &members, m);
        } else {
            m->op = PK_FIELD;
            if (eat(p, '=')) {
                fctx fc = {p->fc, {0}, NULL, true, false, false};
                p->fc = &fc;
                m->b = parse_assign(p);
                p->fc = fc.up;
            }
            semi(p);
            if (m->flag2) vpush(p, &members, m);
            else vpush(p, &fields, m);
        }
    }
    next(p);
    setlist(p, c, &members);
    node *fl = mk(p, N_BLOCK);
    setlist(p, fl, &fields);
    c->sc->fields = fl;
    c->sc->src = start;
    c->sc->srclen = (int)(p->L.ts - start);
    while (c->sc->srclen > 0 && start[c->sc->srclen - 1] != '}') c->sc->srclen--;
    c->sc->file = p->file;
    p->strict = strict;
    return c;
}

static void close_scope(P *p, bctx *bc, node *n) {
    if (!n->sc) n->sc = js_arena(p->J, sizeof(scope_t));
    n->sc->lex = (jsstr **)bc->lex.v;
    n->sc->nlex = bc->lex.n;
    n->sc->lexc = js_arena(p->J, bc->lexc.n + 1);
    for (int i = 0; i < bc->lexc.n; i++) n->sc->lexc[i] = (u8)(uptr)bc->lexc.v[i];
    n->sc->funcs = (node **)bc->funcs.v;
    n->sc->nfuncs = bc->funcs.n;
}

static node *parse_block(P *p, bctx *given) {
    expect(p, '{');
    node *b = mk(p, N_BLOCK);
    bctx local = {0};
    bctx *bc = given ? given : &local;
    if (given && p->L.t == T_STR && p->L.s->len == 10 && !memcmp(p->L.s->s, "use strict", 10)) p->strict = true;
    if (!given) { bc->up = p->bc; p->bc = bc; }
    vec v = {0};
    while (!isp(p, '}')) {
        if (p->L.t == T_EOF) perr(p, "missing '}'");
        vpush(p, &v, parse_stmt(p));
    }
    next(p);
    setlist(p, b, &v);
    if (!given) p->bc = bc->up;
    if (bc->lex.n || bc->funcs.n || given) close_scope(p, bc, b);
    return b;
}

static node *parse_var(P *p, int kind) {
    node *v = mk(p, N_VAR);
    v->op = kind;
    vec list = {0};
    do {
        node *d = mk(p, N_DECLR);
        d->a = parse_target(p);
        if (eat(p, '=')) d->b = parse_assign(p);
        declare(p, d->a, kind);
        vpush(p, &list, d);
    } while (eat(p, ','));
    setlist(p, v, &list);
    return v;
}

static bool let_decl(P *p) {
    if (!iskw(p, KW_LET)) return false;
    lex_t save = p->L;
    next(p);
    bool r = is_ident(p) || isp(p, '[') || isp(p, '{');
    p->L = save;
    return r;
}

static node *parse_for(P *p) {
    next(p);
    bool is_await = false;
    if (iskw(p, KW_AWAIT)) { next(p); is_await = true; }
    expect(p, '(');
    bctx bc = {0};
    bc.up = p->bc;
    p->bc = &bc;
    node *init = NULL;
    bool noin = p->noin;
    p->noin = true;
    if (isp(p, ';')) {}
    else if (iskw(p, KW_VAR)) { next(p); init = parse_var(p, V_VAR); }
    else if (let_decl(p)) { next(p); init = parse_var(p, V_LET); }
    else if (iskw(p, KW_CONST)) { next(p); init = parse_var(p, V_CONST); }
    else init = parse_expr(p);
    p->noin = noin;
    node *n;
    if (init && (iskw(p, KW_OF) || iskw(p, KW_IN))) {
        bool of = iskw(p, KW_OF);
        n = mk(p, of ? N_FOROF : N_FORIN);
        n->flag = is_await;
        next(p);
        if (init->type != N_VAR) {
            if (init->type == N_ARRAY || init->type == N_OBJECT) init = to_pattern(p, init);
            else if (init->type != N_IDENT && init->type != N_MEMBER && init->type != N_INDEX) perr(p, "invalid for-%s target", of ? "of" : "in");
        }
        n->a = init;
        n->b = of ? parse_assign(p) : parse_expr(p);
        expect(p, ')');
    } else {
        n = mk(p, N_FOR);
        n->a = init;
        expect(p, ';');
        if (!isp(p, ';')) n->b = parse_expr(p);
        expect(p, ';');
        if (!isp(p, ')')) n->c = parse_expr(p);
        expect(p, ')');
    }
    n->d = parse_stmt(p);
    p->bc = bc.up;
    close_scope(p, &bc, n);
    return n;
}

static node *parse_stmt(P *p) {
    lex_t *L = &p->L;
    node *n;
    if (L->t == T_PUNCT) {
        if (L->pt == '{') return parse_block(p, NULL);
        if (L->pt == ';') { next(p); return mk(p, N_EMPTY); }
    }
    if (L->t == T_IDENT) {
        switch (L->kw) {
        case KW_VAR: next(p); n = parse_var(p, V_VAR); semi(p); return n;
        case KW_CONST: next(p); n = parse_var(p, V_CONST); semi(p); return n;
        case KW_LET: if (let_decl(p)) { next(p); n = parse_var(p, V_LET); semi(p); return n; } break;
        case KW_FUNCTION: {
            const char *st = L->ts;
            next(p);
            int fl = eat(p, '*') ? FN_GEN : 0;
            n = parse_function(p, fl, true, st);
            n->op = 1;
            if (p->bc) vpush(p, &p->bc->funcs, n);
            return mk(p, N_EMPTY);
        }
        case KW_ASYNC: {
            lex_t save = *L;
            next(p);
            if (iskw(p, KW_FUNCTION) && !L->nl) {
                next(p);
                int fl = FN_ASYNC | (eat(p, '*') ? FN_GEN : 0);
                n = parse_function(p, fl, true, save.ts);
                n->op = 1;
                if (p->bc) vpush(p, &p->bc->funcs, n);
                return mk(p, N_EMPTY);
            }
            *L = save;
            break;
        }
        case KW_CLASS:
            n = parse_class(p, true);
            n->op = 1;
            if (p->bc) { vpush(p, &p->bc->lex, n->a->str); vpush(p, &p->bc->lexc, (void *)0); }
            return n;
        case KW_IF:
            next(p); expect(p, '(');
            n = mk(p, N_IF);
            n->a = parse_expr(p);
            expect(p, ')');
            n->b = parse_stmt(p);
            if (iskw(p, KW_ELSE)) { next(p); n->c = parse_stmt(p); }
            return n;
        case KW_FOR: return parse_for(p);
        case KW_WHILE:
            next(p); expect(p, '(');
            n = mk(p, N_WHILE);
            n->a = parse_expr(p);
            expect(p, ')');
            n->d = parse_stmt(p);
            return n;
        case KW_DO:
            next(p);
            n = mk(p, N_DOWHILE);
            n->d = parse_stmt(p);
            if (!iskw(p, KW_WHILE)) perr(p, "expected 'while'");
            next(p); expect(p, '(');
            n->a = parse_expr(p);
            expect(p, ')');
            eat(p, ';');
            return n;
        case KW_RETURN:
            next(p);
            n = mk(p, N_RETURN);
            if (!isp(p, ';') && !isp(p, '}') && !L->nl && L->t != T_EOF) n->a = parse_expr(p);
            semi(p);
            return n;
        case KW_BREAK: case KW_CONTINUE:
            n = mk(p, L->kw == KW_BREAK ? N_BREAK : N_CONTINUE);
            next(p);
            if (is_ident(p) && !L->nl) n->str = ident(p);
            semi(p);
            return n;
        case KW_THROW:
            next(p);
            n = mk(p, N_THROW);
            if (L->nl) perr(p, "nothing after throw");
            n->a = parse_expr(p);
            semi(p);
            return n;
        case KW_TRY:
            next(p);
            n = mk(p, N_TRY);
            n->a = parse_block(p, NULL);
            if (iskw(p, KW_CATCH)) {
                next(p);
                if (eat(p, '(')) { n->b = parse_target(p); expect(p, ')'); }
                n->c = parse_block(p, NULL);
            }
            if (iskw(p, KW_FINALLY)) { next(p); n->d = parse_block(p, NULL); }
            if (!n->c && !n->d) perr(p, "try needs catch or finally");
            return n;
        case KW_SWITCH: {
            next(p); expect(p, '(');
            n = mk(p, N_SWITCH);
            n->a = parse_expr(p);
            expect(p, ')');
            expect(p, '{');
            bctx bc = {0};
            bc.up = p->bc;
            p->bc = &bc;
            vec cases = {0};
            while (!isp(p, '}')) {
                node *c = mk(p, N_CASE);
                if (iskw(p, KW_CASE)) { next(p); c->a = parse_expr(p); }
                else if (iskw(p, KW_DEFAULT)) { next(p); c->flag = 1; }
                else perr(p, "expected case or default");
                expect(p, ':');
                vec body = {0};
                while (!isp(p, '}') && !iskw(p, KW_CASE) && !iskw(p, KW_DEFAULT)) {
                    if (L->t == T_EOF) perr(p, "missing '}'");
                    vpush(p, &body, parse_stmt(p));
                }
                setlist(p, c, &body);
                vpush(p, &cases, c);
            }
            next(p);
            p->bc = bc.up;
            setlist(p, n, &cases);
            close_scope(p, &bc, n);
            return n;
        }
        case KW_DEBUGGER: next(p); semi(p); return mk(p, N_EMPTY);
        case KW_WITH: perr(p, "'with' is not supported");
        case KW_IMPORT: case KW_EXPORT: perr(p, "modules (import/export) are not supported");
        }
        if (is_ident(p)) {
            lex_t save = *L;
            jsstr *name = L->s;
            next(p);
            if (isp(p, ':')) {
                next(p);
                n = mk(p, N_LABEL);
                n->str = name;
                n->a = parse_stmt(p);
                return n;
            }
            *L = save;
        }
    }
    n = mk(p, N_EXPR);
    n->a = parse_expr(p);
    semi(p);
    return n;
}

node *js_parse(js *J, const char *src, int len, const char *file, bool as_function_body, char *err, int errn) {
    (void)as_function_body;
    P *p = js_arena(J, sizeof(P));
    p->J = J;
    p->src = src;
    p->end = src + len;
    p->file = file;
    p->err = err;
    p->errn = errn;
    p->L.p = src;
    p->L.line = 1;
    if (js_setjmp(&p->jmp)) return NULL;
    node *prog = mk(p, N_PROGRAM);
    fctx fc = {0};
    u8 dummy = 0;
    fc.flags = &dummy;
    bctx bc = {0};
    p->fc = &fc;
    p->bc = &bc;
    next(p);
    vec v = {0};
    while (p->L.t != T_EOF) vpush(p, &v, parse_stmt(p));
    setlist(p, prog, &v);
    close_scope(p, &bc, prog);
    prog->sc->vars = (jsstr **)fc.vars.v;
    prog->sc->nvars = fc.vars.n;
    prog->sc->file = file;
    return prog;
}
