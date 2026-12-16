#include "gplus.h"

#define SC 10000LL
#define MAX_NESTING 120
#define MAX_COMPARED 100
#define MAX_EVAL 1500
#define MAX_SHOWN 12
#define MAX_DEPTH 50
#define MAX_ARGS 8
#define MAX_PARAMS 8

static int g_isdigit(int c) { return c >= '0' && c <= '9'; }
static int g_isalpha(int c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_'; }
static int g_lower(int c) { return (c >= 'A' && c <= 'Z') ? c + 32 : c; }
static int g_upper(int c) { return (c >= 'a' && c <= 'z') ? c - 32 : c; }
static int g_strlen(const char *s) { int n = 0; while (s[n]) n++; return n; }
static int g_streq(const char *a, const char *b) { while (*a && *a == *b) a++, b++; return *a == *b; }
static void g_copy(char *d, const char *s, int n) { int i = 0; for (; i < n - 1 && s[i]; i++) d[i] = s[i]; if (n) d[i] = 0; }

static void g_fmt(char *out, int n, const char *f, const char *s1, int d1, const char *s2) {
    int o = 0;
    const char *ss[2] = {s1, s2};
    int si = 0;
    for (; *f && o < n - 1; f++) {
        if (*f == '%' && f[1] == 's') {
            const char *s = ss[si++ & 1];
            if (!s) s = "";
            while (*s && o < n - 1) out[o++] = *s++;
            f++;
        } else if (*f == '%' && f[1] == 'd') {
            char t[16]; int k = 0, v = d1; unsigned a = v < 0 ? -v : v;
            do t[k++] = '0' + a % 10, a /= 10; while (a);
            if (v < 0 && o < n - 1) out[o++] = '-';
            while (k && o < n - 1) out[o++] = t[--k];
            f++;
        } else out[o++] = *f;
    }
    out[o] = 0;
}

enum { V_NOTHING, V_NUM, V_BOOL, V_TEXT, V_LIST, V_RECORD, V_FUNC };
typedef struct gval { int t; i64 n; struct gobj *o; } gval;
typedef struct gobj { int refs, type, len, cap; char *s; gval *items; gval *keys; struct gobj *next_free; } gobj;
static const char *func_name(i64 f);

static const gval NOTHING = {V_NOTHING, 0, 0};
static gval vnum(i64 n) { gval v = {V_NUM, n, 0}; return v; }
static gval vbool(bool b) { gval v = {V_BOOL, b, 0}; return v; }
static gval vint(i64 n) { return vnum(n * SC); }

static gobj *obj_text(const char *s, int len) {
    gobj *o = gp_malloc(sizeof(gobj));
    memset(o, 0, sizeof *o);
    o->refs = 1; o->type = V_TEXT; o->len = len; o->cap = len + 1;
    o->s = gp_malloc(len + 1);
    memcpy(o->s, s, len);
    o->s[len] = 0;
    return o;
}
static gval vtext_n(const char *s, int len) { gval v = {V_TEXT, 0, obj_text(s, len)}; return v; }
static gval vtext(const char *s) { return vtext_n(s, g_strlen(s)); }
static gval vlist(void) {
    gobj *o = gp_malloc(sizeof(gobj));
    memset(o, 0, sizeof *o);
    o->refs = 1; o->type = V_LIST;
    gval v = {V_LIST, 0, o};
    return v;
}
static gval vrecord(void) {
    gval v = vlist();
    v.t = v.o->type = V_RECORD;
    return v;
}
static gval vref(gval v) { if (v.o) v.o->refs++; return v; }
static void release_all(gval *v, int n, gobj **waiting) {
    for (int i = 0; i < n; i++)
        if (v[i].o && --v[i].o->refs <= 0) { v[i].o->next_free = *waiting; *waiting = v[i].o; }
}
static void vfree(gval v) {
    gobj *waiting = NULL;
    release_all(&v, 1, &waiting);
    while (waiting) {
        gobj *o = waiting;
        waiting = o->next_free;
        if (o->type == V_LIST || o->type == V_RECORD) {
            release_all(o->items, o->len, &waiting);
            if (o->keys) release_all(o->keys, o->len, &waiting);
            gp_mfree(o->items);
            gp_mfree(o->keys);
        }
        else gp_mfree(o->s);
        gp_mfree(o);
    }
}
#define ITEMS_LIMIT 1000000
#define TEXT_LIMIT (8 << 20)
#define PARTS_LIMIT 100000
static bool too_much;

static bool no_room(int len, int cap) {
    if (len < cap || (len < ITEMS_LIMIT && memory_spare((u64)cap * 4 * sizeof(gval)))) return false;
    return too_much = true;
}

static void list_push(gobj *l, gval v) {
    if (no_room(l->len, l->cap)) { vfree(v); return; }
    if (l->len == l->cap) { l->cap = l->cap ? l->cap * 2 : 8; l->items = gp_realloc(l->items, sizeof(gval) * l->cap); }
    l->items[l->len++] = v;
}

static int rec_find(gobj *r, const char *k, int len) {
    for (int i = 0; i < r->len; i++)
        if (r->keys[i].o->len == len && !memcmp(r->keys[i].o->s, k, len)) return i;
    return -1;
}
static void rec_set(gobj *r, gval key, gval v) {
    int i = rec_find(r, key.o->s, key.o->len);
    if (i >= 0) { vfree(r->items[i]); r->items[i] = v; vfree(key); return; }
    if (no_room(r->len, r->cap)) { vfree(key); vfree(v); return; }
    if (r->len == r->cap) {
        r->cap = r->cap ? r->cap * 2 : 8;
        r->items = gp_realloc(r->items, sizeof(gval) * r->cap);
        r->keys = gp_realloc(r->keys, sizeof(gval) * r->cap);
    }
    r->keys[r->len] = key;
    r->items[r->len++] = v;
}

typedef struct { char *s; int len, cap; } sbuf;
static void sb_add(sbuf *b, const char *s, int n) {
    if (n > TEXT_LIMIT - b->len || (b->len + n >= b->cap && !memory_spare((u64)(b->len + n) * 4))) { too_much = true; n = 0; }
    if (b->len + n + 1 > b->cap) { b->cap = (b->len + n + 1) * 2; b->s = gp_realloc(b->s, b->cap); }
    memcpy(b->s + b->len, s, n);
    b->len += n;
    b->s[b->len] = 0;
}
static void sb_str(sbuf *b, const char *s) { sb_add(b, s, g_strlen(s)); }

static int fmt_num(i64 v, char *out) {
    char t[32];
    int k = 0, o = 0;
    bool neg = v < 0;
    u64 a = neg ? (u64)(-v) : (u64)v;
    u64 ip = a / SC, fp = a % SC;
    if (neg && (ip || fp)) out[o++] = '-';
    do t[k++] = '0' + ip % 10, ip /= 10; while (ip);
    while (k) out[o++] = t[--k];
    if (fp) {
        out[o++] = '.';
        char d[4];
        for (int i = 3; i >= 0; i--) d[i] = '0' + fp % 10, fp /= 10;
        int last = 3;
        while (d[last] == '0') last--;
        for (int i = 0; i <= last; i++) out[o++] = d[i];
    }
    out[o] = 0;
    return o;
}

static void write_value(gval v, sbuf *b, bool quote, int level) {
    char t[40];
    if (level > MAX_SHOWN) { sb_str(b, "..."); return; }
    switch (v.t) {
    case V_NOTHING: sb_str(b, "nothing"); break;
    case V_BOOL: sb_str(b, v.n ? "true" : "false"); break;
    case V_NUM: sb_add(b, t, fmt_num(v.n, t)); break;
    case V_TEXT:
        if (quote) sb_add(b, "\"", 1);
        sb_add(b, v.o->s, v.o->len);
        if (quote) sb_add(b, "\"", 1);
        break;
    case V_LIST:
        sb_add(b, "[", 1);
        for (int i = 0; i < v.o->len; i++) {
            if (i) sb_add(b, ", ", 2);
            if (b->len > 4000) { sb_str(b, "..."); break; }
            write_value(v.o->items[i], b, true, level + 1);
        }
        sb_add(b, "]", 1);
        break;
    case V_RECORD:
        sb_add(b, "{", 1);
        for (int i = 0; i < v.o->len; i++) {
            if (i) sb_add(b, ", ", 2);
            if (b->len > 4000) { sb_str(b, "..."); break; }
            sb_add(b, v.o->keys[i].o->s, v.o->keys[i].o->len);
            sb_add(b, ": ", 2);
            write_value(v.o->items[i], b, true, level + 1);
        }
        sb_add(b, "}", 1);
        break;
    case V_FUNC:
        sb_str(b, "function ");
        sb_str(b, func_name(v.n));
        break;
    }
}
static void to_text(gval v, sbuf *b, bool quote) { write_value(v, b, quote, 0); }
static gval text_of(gval v) {
    if (v.t == V_TEXT) return vref(v);
    sbuf b = {0};
    to_text(v, &b, false);
    gval r = vtext_n(b.s ? b.s : "", b.len);
    gp_mfree(b.s);
    return r;
}

static bool parse_number(const char *s, i64 *out) {
    while (*s == ' ' || *s == '\t') s++;
    bool neg = false;
    if (*s == '-' || *s == '+') neg = *s++ == '-';
    if (!g_isdigit(*s) && !(*s == '.' && g_isdigit(s[1]))) return false;
    i64 ip = 0, fp = 0, unit = SC / 10;
    while (g_isdigit(*s)) { if (ip < 100000000000000LL) ip = ip * 10 + (*s - '0'); s++; }
    if (*s == '.') { s++; while (g_isdigit(*s)) { fp += (*s - '0') * unit; unit /= 10; s++; } }
    while (*s == ' ' || *s == '\t' || *s == '\r' || *s == '\n') s++;
    if (*s) return false;
    *out = (ip * SC + fp) * (neg ? -1 : 1);
    return true;
}

static const char *type_name(gval v) {
    static const char *n[] = {"nothing", "a number", "true/false", "a text", "a list", "a record", "a function"};
    return n[v.t];
}

enum { T_EOF, T_NL, T_NUM, T_STR, T_NAME, T_KW, T_OP };
enum { W_IF, W_THEN, W_ELSE, W_END, W_REPEAT, W_TIMES, W_FOR, W_FROM, W_TO, W_STEP, W_EACH, W_IN, W_WHILE,
       W_FUNCTION, W_RETURN, W_SAY, W_ASK, W_ADD, W_REMOVE, W_STOP, W_SKIP, W_WHEN, W_AND, W_OR, W_NOT,
       W_TRUE, W_FALSE, W_NOTHING, W_TRY, W_CATCH, W_USE, W_COUNT };
static const char *kw_names[W_COUNT] = {"if", "then", "else", "end", "repeat", "times", "for", "from", "to", "step", "each", "in",
    "while", "function", "return", "say", "ask", "add", "remove", "stop", "skip", "when", "and", "or", "not", "true", "false", "nothing",
    "try", "catch", "use"};
enum { OP_EQ = 256, OP_NE, OP_LE, OP_GE };

typedef struct { int t, k, line; i64 num; char *s; int len; } tok;

enum {
    N_NUM, N_STR, N_TRUE, N_FALSE, N_NOTHING, N_VAR, N_LIST, N_INDEX, N_CALL, N_BIN, N_AND, N_OR, N_NOT, N_NEG, N_ASK,
    N_RECORD, N_FIELD, N_CALLX,
    S_SAY, S_SET, S_IF, S_REPEAT, S_FOR, S_EACH, S_WHILE, S_DEF, S_RETURN, S_STOP, S_SKIP, S_ADD, S_REMOVE, S_EXPR,
    S_TRY, S_BLOCK
};
typedef struct node {
    int k, line, op, n;
    i64 num;
    const char *name;
    gobj *str;
    struct node *a, *b, *c, *d;
    struct node *body, *els;
    struct node *next;
    struct node *all;
    const char *file;
    struct func *fn;
    int builtin;
} node;

typedef struct func {
    const char *name;
    const char *params[MAX_PARAMS];
    int np, line;
    node *body;
    struct func *next;
} func;

static const char *func_name(i64 f) { return ((func *)(uptr)f)->name; }

typedef struct var { const char *name; gval v; } var;
typedef struct { var *v; int n, cap; } scope;

typedef struct intern { struct intern *next; char s[1]; } intern;

struct gp {
    gp_host *h;
    char err[300];
    int err_line;
    tok *toks;
    int ntok, pos;
    node *all;
    node *prog;
    intern *names;
    func *funcs;
    func *on[GE_COUNT];
    int func_depth, nesting, evals;
    scope globals;
    scope *locals;
    int depth;
    gval ret;
    u32 steps;
    bool halted;
    u64 rng;
    u64 start_ms;
    const char *cur_file;
    int err_msg_at;
    char used[8][64];
    int nused, use_depth;
};

static const char *ev_names[GE_COUNT] = {"click", "key", "tick", "drag"};

static int fail(gp *g, int line, const char *msg, const char *a, const char *b) {
    if (g->err[0]) return 0;
    char m[240];
    g_fmt(m, sizeof m, msg, a, 0, b);
    char pre[100];
    if (g->cur_file) g_fmt(pre, sizeof pre, "In %s, line %d: ", g->cur_file, line, 0);
    else g_fmt(pre, sizeof pre, "Line %d: ", 0, line, 0);
    if (line <= 0) pre[0] = 0;
    g_copy(g->err, pre, sizeof g->err);
    int l = g_strlen(g->err);
    g->err_msg_at = l;
    g_copy(g->err + l, m, sizeof g->err - l);
    g->err_line = g->cur_file ? 0 : line;
    return 0;
}

static const char *intern_name(gp *g, const char *s, int n) {
    for (intern *i = g->names; i; i = i->next)
        if (!memcmp(i->s, s, n) && i->s[n] == 0) return i->s;
    intern *i = gp_malloc(sizeof(intern) + n);
    memcpy(i->s, s, n);
    i->s[n] = 0;
    i->next = g->names;
    g->names = i;
    return i->s;
}

static void add_tok(gp *g, tok t) {
    if (g->ntok % 256 == 0) g->toks = gp_realloc(g->toks, sizeof(tok) * (g->ntok + 256));
    g->toks[g->ntok++] = t;
}

static bool lex(gp *g, const char *src) {
    int line = 1, depth = 0;
    const char *p = src;
    while (*p) {
        char c = *p;
        if (c == ' ' || c == '\t' || c == '\r') { p++; continue; }
        if (c == '#') { while (*p && *p != '\n') p++; continue; }
        tok t = {0};
        t.line = line;
        if (c == '\n') {
            line++; p++;
            if (depth == 0 && g->ntok && g->toks[g->ntok - 1].t != T_NL) { t.t = T_NL; add_tok(g, t); }
            continue;
        }
        if (g_isdigit(c) || (c == '.' && g_isdigit(p[1]))) {
            i64 ip = 0, fp = 0, unit = SC / 10;
            while (g_isdigit(*p)) { if (ip < 100000000000000LL) ip = ip * 10 + (*p - '0'); p++; }
            if (*p == '.' && g_isdigit(p[1])) { p++; while (g_isdigit(*p)) { fp += (*p - '0') * unit; unit /= 10; p++; } }
            t.t = T_NUM; t.num = ip * SC + fp;
            add_tok(g, t);
            continue;
        }
        bool curly = (u8)c == 0xE2 && (u8)p[1] == 0x80 && ((u8)p[2] == 0x9C || (u8)p[2] == 0x9D);
        if (c == '"' || curly) {
            p += curly ? 3 : 1;
            sbuf b = {0};
            sb_add(&b, "", 0);
            for (;;) {
                if (!*p || *p == '\n') { gp_mfree(b.s); return fail(g, line, "This text is missing its closing quote \".", 0, 0); }
                if (*p == '"') { p++; break; }
                if ((u8)*p == 0xE2 && (u8)p[1] == 0x80 && ((u8)p[2] == 0x9D || (u8)p[2] == 0x9C)) { p += 3; break; }
                if (*p == '\\' && p[1]) {
                    char e = p[1];
                    char o = e == 'n' ? '\n' : e == 't' ? '\t' : e;
                    sb_add(&b, &o, 1);
                    p += 2;
                    continue;
                }
                sb_add(&b, p, 1);
                p++;
            }
            t.t = T_STR; t.s = b.s; t.len = b.len;
            add_tok(g, t);
            continue;
        }
        if (g_isalpha(c)) {
            const char *s = p;
            while (g_isalpha(*p) || g_isdigit(*p)) p++;
            char low[64];
            int n = (int)(p - s);
            if (n > 60) return fail(g, line, "That name is too long.", 0, 0);
            for (int i = 0; i < n; i++) low[i] = g_lower(s[i]);
            low[n] = 0;
            t.t = T_NAME;
            for (int k = 0; k < W_COUNT; k++) if (g_streq(low, kw_names[k])) { t.t = T_KW; t.k = k; }
            if (t.t == T_NAME) { t.s = (char *)intern_name(g, low, n); t.len = n; }
            add_tok(g, t);
            continue;
        }
        t.t = T_OP;
        if ((c == '=' && p[1] == '=') || (c == '!' && p[1] == '=') || (c == '<' && p[1] == '>') || (c == '<' && p[1] == '=') || (c == '>' && p[1] == '=')) {
            t.k = c == '=' ? OP_EQ : c == '!' ? OP_NE : (c == '<' && p[1] == '>') ? OP_NE : c == '<' ? OP_LE : OP_GE;
            p += 2;
        } else if (strchr("+-*/%()[]{},=<>:.", c) && c) {
            t.k = c;
            if (c == '(' || c == '[' || c == '{') depth++;
            if ((c == ')' || c == ']' || c == '}') && depth) depth--;
            p++;
        } else {
            char s[8] = {c, 0};
            if ((u8)c >= 0x80) return fail(g, line, "There is a character here that G+ does not understand (only plain letters, numbers and symbols go outside \"text\").", 0, 0);
            return fail(g, line, "G+ does not understand the symbol %s here.", s, 0);
        }
        add_tok(g, t);
    }
    tok e = {0};
    e.line = line;
    e.t = T_NL; add_tok(g, e);
    e.t = T_EOF; add_tok(g, e);
    return true;
}

static tok *peek(gp *g) { return &g->toks[g->pos]; }
static tok *next_tok(gp *g) { tok *t = &g->toks[g->pos]; if (t->t != T_EOF) g->pos++; return t; }
static bool is_kw(gp *g, int k) { return peek(g)->t == T_KW && peek(g)->k == k; }
static bool is_op(gp *g, int k) { return peek(g)->t == T_OP && peek(g)->k == k; }
static bool accept_kw(gp *g, int k) { if (is_kw(g, k)) { g->pos++; return true; } return false; }
static bool accept_op(gp *g, int k) { if (is_op(g, k)) { g->pos++; return true; } return false; }

static node *mk(gp *g, int k, int line) {
    node *n = gp_malloc(sizeof(node));
    memset(n, 0, sizeof *n);
    n->k = k;
    n->line = line;
    n->file = g->cur_file;
    n->all = g->all;
    g->all = n;
    return n;
}

static const char *tok_desc(tok *t, char *buf, int n) {
    switch (t->t) {
    case T_EOF: return "the end of the program";
    case T_NL: return "the end of the line";
    case T_NUM: return "a number";
    case T_STR: return "a text";
    case T_NAME: g_fmt(buf, n, "'%s'", t->s, 0, 0); return buf;
    case T_KW: g_fmt(buf, n, "the word '%s'", kw_names[t->k], 0, 0); return buf;
    default: {
        char s[3] = {0};
        if (t->k == OP_EQ) s[0] = '=', s[1] = '=';
        else if (t->k == OP_NE) s[0] = '!', s[1] = '=';
        else if (t->k == OP_LE) s[0] = '<', s[1] = '=';
        else if (t->k == OP_GE) s[0] = '>', s[1] = '=';
        else s[0] = (char)t->k;
        g_fmt(buf, n, "'%s'", s, 0, 0);
        return buf;
    }
    }
}

static bool expect_op(gp *g, int k, const char *what) {
    if (accept_op(g, k)) return true;
    char b[64];
    fail(g, peek(g)->line, "I expected %s here, but found %s.", what, tok_desc(peek(g), b, sizeof b));
    return false;
}

static node *expr(gp *g);
static node *unary_x(gp *g);
static node *unary_inner(gp *g);
static node *not_inner(gp *g);

static node *call_args(gp *g, node *n) {
    node **tail = &n->a;
    if (!accept_op(g, ')')) {
        for (;;) {
            node *a = expr(g);
            if (!a) return NULL;
            *tail = a; tail = &a->next;
            n->n++;
            if (accept_op(g, ')')) break;
            if (!expect_op(g, ',', "a comma or a closing )")) return NULL;
        }
    }
    if (n->n > MAX_ARGS) { fail(g, n->line, "Too many values given to %s (8 at most).", n->name ? n->name : "this function", 0); return NULL; }
    return n;
}

static node *primary(gp *g) {
    tok *t = next_tok(g);
    node *n;
    char b[64];
    switch (t->t) {
    case T_NUM: n = mk(g, N_NUM, t->line); n->num = t->num; return n;
    case T_STR: n = mk(g, N_STR, t->line); n->str = obj_text(t->s, t->len); return n;
    case T_NAME:
        if (accept_op(g, '(')) { n = mk(g, N_CALL, t->line); n->name = t->s; return call_args(g, n); }
        n = mk(g, N_VAR, t->line); n->name = t->s; return n;
    case T_KW:
        if (t->k == W_TRUE) return mk(g, N_TRUE, t->line);
        if (t->k == W_FALSE) return mk(g, N_FALSE, t->line);
        if (t->k == W_NOTHING) return mk(g, N_NOTHING, t->line);
        if (t->k == W_ASK) {
            n = mk(g, N_ASK, t->line);
            if (is_op(g, ')') || peek(g)->t == T_NL) return n;
            n->a = unary_x(g);
            return n->a ? n : NULL;
        }
        break;
    case T_OP:
        if (t->k == '(') { n = expr(g); if (!n || !expect_op(g, ')', "a closing )")) return NULL; return n; }
        if (t->k == '{') {
            n = mk(g, N_RECORD, t->line);
            node **tail = &n->a;
            if (accept_op(g, '}')) return n;
            for (;;) {
                tok *k = next_tok(g);
                node *key = mk(g, N_STR, k->line);
                if (k->t == T_NAME) key->str = obj_text(k->s, k->len);
                else if (k->t == T_STR) key->str = obj_text(k->s, k->len);
                else { fail(g, k->line, "Inside { } write fields like this: {name: \"Ada\", age: 36}", 0, 0); return NULL; }
                if (!expect_op(g, ':', "a : after the field name")) return NULL;
                node *v = expr(g);
                if (!v) return NULL;
                *tail = key; key->next = v; tail = &v->next;
                if (accept_op(g, '}')) break;
                if (!expect_op(g, ',', "a comma or a closing }")) return NULL;
            }
            return n;
        }
        if (t->k == '[') {
            n = mk(g, N_LIST, t->line);
            node **tail = &n->a;
            if (accept_op(g, ']')) return n;
            for (;;) {
                node *a = expr(g);
                if (!a) return NULL;
                *tail = a; tail = &a->next;
                if (accept_op(g, ']')) break;
                if (!expect_op(g, ',', "a comma or a closing ]")) return NULL;
            }
            return n;
        }
        break;
    }
    fail(g, t->line, "I expected a value (like a number, a \"text\" or a name) but found %s.", tok_desc(t, b, sizeof b), 0);
    return NULL;
}

static node *postfix(gp *g) {
    node *n = primary(g);
    while (n && (is_op(g, '[') || is_op(g, '.') || is_op(g, '('))) {
        int line = next_tok(g)->line;
        int op = g->toks[g->pos - 1].k;
        if (op == '[') {
            node *i = mk(g, N_INDEX, line);
            i->a = n;
            i->b = expr(g);
            if (!i->b || !expect_op(g, ']', "a closing ]")) return NULL;
            n = i;
        } else if (op == '.') {
            tok *f = next_tok(g);
            if (f->t != T_NAME) { fail(g, line, "After a dot write a field name, like: person.name", 0, 0); return NULL; }
            node *i = mk(g, N_FIELD, line);
            i->a = n;
            i->name = f->s;
            i->str = obj_text(f->s, f->len);
            n = i;
        } else {
            node *c = mk(g, N_CALLX, line);
            c->b = n;
            if (!call_args(g, c)) return NULL;
            n = c;
        }
    }
    return n;
}

static bool deeper(gp *g) {
    if (++g->nesting <= MAX_NESTING) return true;
    fail(g, peek(g)->line, "There are too many brackets or blocks inside each other here (60 at most).", 0, 0);
    return false;
}

static node *unary_x(gp *g) {
    node *n = deeper(g) ? unary_inner(g) : NULL;
    g->nesting--;
    return n;
}
static node *unary_inner(gp *g) {
    if (is_op(g, '-')) {
        int line = next_tok(g)->line;
        node *n = mk(g, N_NEG, line);
        n->a = unary_x(g);
        return n->a ? n : NULL;
    }
    return postfix(g);
}

static node *binary(gp *g, node *(*sub)(gp *), const int *ops) {
    node *l = sub(g);
    while (l) {
        int found = 0;
        for (const int *o = ops; *o; o++) if (is_op(g, *o)) found = *o;
        if (!found) break;
        int line = next_tok(g)->line;
        node *n = mk(g, N_BIN, line);
        n->op = found;
        n->a = l;
        n->b = sub(g);
        if (!n->b) return NULL;
        l = n;
    }
    return l;
}
static node *term(gp *g) { static const int ops[] = {'*', '/', '%', 0}; return binary(g, unary_x, ops); }
static node *sum(gp *g) { static const int ops[] = {'+', '-', 0}; return binary(g, term, ops); }
static node *compare(gp *g) { static const int ops[] = {'=', OP_EQ, OP_NE, '<', '>', OP_LE, OP_GE, 0}; return binary(g, sum, ops); }
static node *not_x(gp *g) {
    node *n = deeper(g) ? not_inner(g) : NULL;
    g->nesting--;
    return n;
}
static node *not_inner(gp *g) {
    if (is_kw(g, W_NOT)) {
        int line = next_tok(g)->line;
        node *n = mk(g, N_NOT, line);
        n->a = not_x(g);
        return n->a ? n : NULL;
    }
    return compare(g);
}
static node *and_x(gp *g) {
    node *l = not_x(g);
    while (l && is_kw(g, W_AND)) {
        node *n = mk(g, N_AND, next_tok(g)->line);
        n->a = l; n->b = not_x(g);
        if (!n->b) return NULL;
        l = n;
    }
    return l;
}
static node *expr(gp *g) {
    node *l = and_x(g);
    while (l && is_kw(g, W_OR)) {
        node *n = mk(g, N_OR, next_tok(g)->line);
        n->a = l; n->b = and_x(g);
        if (!n->b) return NULL;
        l = n;
    }
    return l;
}

static bool end_of_line(gp *g) {
    if (peek(g)->t == T_NL) { g->pos++; return true; }
    char b[64];
    fail(g, peek(g)->line, "I expected the line to end here, but found %s.", tok_desc(peek(g), b, sizeof b), 0);
    return false;
}

enum { BK_NORMAL, BK_IF, BK_ELSE, BK_TRY };
static node *block(gp *g, int mode, const char *what, int start_line);
static node *statement(gp *g);
static node *program(gp *g);

static bool def_function(gp *g, bool is_when) {
    tok *t = next_tok(g);
    if (t->t != T_NAME) {
        return fail(g, t->line, is_when ? "After 'when' write what to react to: click, drag, key or tick." :
                                          "After 'function' write the function's name, like: function greet(name)", 0, 0);
    }
    if (g->func_depth) return fail(g, t->line, "Put '%s' blocks at the top level of the program, not inside other blocks.", is_when ? "when" : "function", 0);
    func *f = gp_malloc(sizeof(func));
    memset(f, 0, sizeof *f);
    f->name = t->s;
    f->line = t->line;
    int ev = -1;
    if (is_when) {
        for (int i = 0; i < GE_COUNT; i++) if (g_streq(t->s, ev_names[i])) ev = i;
        if (ev < 0) { gp_mfree(f); return fail(g, t->line, "G+ can react to click, drag, key or tick, not '%s'.", t->s, 0); }
    }
    if (accept_op(g, '(')) {
        if (!accept_op(g, ')')) {
            for (;;) {
                tok *p = next_tok(g);
                if (p->t != T_NAME) { gp_mfree(f); return fail(g, p->line, "Inside the ( ) write names for the values, separated by commas.", 0, 0); }
                if (f->np == MAX_PARAMS) { gp_mfree(f); return fail(g, p->line, "A function can take at most 8 values.", 0, 0); }
                f->params[f->np++] = p->s;
                if (accept_op(g, ')')) break;
                if (!expect_op(g, ',', "a comma or a closing )")) { gp_mfree(f); return false; }
            }
        }
    } else if (!is_when) {
        gp_mfree(f);
        return fail(g, t->line, "A function needs ( ) after its name, like: function %s()", t->s, 0);
    }
    if (!end_of_line(g)) { gp_mfree(f); return false; }
    g->func_depth++;
    f->body = block(g, BK_NORMAL, is_when ? "when" : "function", t->line);
    g->func_depth--;
    if (g->err[0]) { gp_mfree(f); return false; }
    if (is_when) {
        if (g->on[ev]) { gp_mfree(f); return fail(g, t->line, "There are two 'when %s' blocks. Keep only one.", t->s, 0); }
        g->on[ev] = f;
    } else {
        for (func *o = g->funcs; o; o = o->next)
            if (o->name == f->name) { gp_mfree(f); return fail(g, t->line, "There are two functions called '%s'.", t->s, 0); }
        f->next = g->funcs;
        g->funcs = f;
    }
    return true;
}

static node *statement_inner(gp *g);
static node *statement(gp *g) {
    node *n = deeper(g) ? statement_inner(g) : NULL;
    g->nesting--;
    return n;
}
static node *statement_inner(gp *g) {
    tok *t = peek(g);
    int line = t->line;
    node *n;
    char b[64];
    if (t->t == T_KW) {
        switch (t->k) {
        case W_SAY: {
            g->pos++;
            n = mk(g, S_SAY, line);
            node **tail = &n->a;
            if (peek(g)->t != T_NL) {
                for (;;) {
                    node *a = expr(g);
                    if (!a) return NULL;
                    *tail = a; tail = &a->next;
                    if (!accept_op(g, ',')) break;
                }
            }
            return end_of_line(g) ? n : NULL;
        }
        case W_IF: {
            g->pos++;
            n = mk(g, S_IF, line);
            n->a = expr(g);
            if (!n->a) return NULL;
            accept_kw(g, W_THEN);
            if (!end_of_line(g)) return NULL;
            n->body = block(g, BK_IF, "if", line);
            if (g->err[0]) return NULL;
            if (accept_kw(g, W_ELSE)) {
                if (is_kw(g, W_IF)) {
                    n->els = statement(g);
                    return n->els ? n : NULL;
                }
                if (!end_of_line(g)) return NULL;
                n->els = block(g, BK_ELSE, "else", line);
                if (g->err[0]) return NULL;
            }
            if (!accept_kw(g, W_END)) { fail(g, line, "This 'if' needs an 'end' line to finish it.", 0, 0); return NULL; }
            return end_of_line(g) ? n : NULL;
        }
        case W_REPEAT:
            g->pos++;
            n = mk(g, S_REPEAT, line);
            n->a = expr(g);
            if (!n->a) return NULL;
            if (!accept_kw(g, W_TIMES)) { fail(g, line, "Write 'times' after the number, like: repeat 5 times", 0, 0); return NULL; }
            if (!end_of_line(g)) return NULL;
            n->body = block(g, BK_NORMAL, "repeat", line);
            return g->err[0] ? NULL : n;
        case W_FOR: {
            g->pos++;
            if (accept_kw(g, W_EACH)) {
                n = mk(g, S_EACH, line);
                tok *v = next_tok(g);
                if (v->t != T_NAME) { fail(g, line, "Write a name after 'for each', like: for each fruit in fruits", 0, 0); return NULL; }
                n->name = v->s;
                if (!accept_kw(g, W_IN)) { fail(g, line, "Write 'in' and then a list, like: for each fruit in fruits", 0, 0); return NULL; }
                n->a = expr(g);
                if (!n->a || !end_of_line(g)) return NULL;
                n->body = block(g, BK_NORMAL, "for each", line);
                return g->err[0] ? NULL : n;
            }
            n = mk(g, S_FOR, line);
            tok *v = next_tok(g);
            if (v->t != T_NAME) { fail(g, line, "Write a name after 'for', like: for n from 1 to 10", 0, 0); return NULL; }
            n->name = v->s;
            if (!accept_kw(g, W_FROM)) { fail(g, line, "Write 'from', like: for %s from 1 to 10", v->s, 0); return NULL; }
            n->a = expr(g);
            if (!n->a) return NULL;
            if (!accept_kw(g, W_TO)) { fail(g, line, "Write 'to', like: for %s from 1 to 10", v->s, 0); return NULL; }
            n->b = expr(g);
            if (!n->b) return NULL;
            if (accept_kw(g, W_STEP)) { n->c = expr(g); if (!n->c) return NULL; }
            if (!end_of_line(g)) return NULL;
            n->body = block(g, BK_NORMAL, "for", line);
            return g->err[0] ? NULL : n;
        }
        case W_WHILE:
            g->pos++;
            n = mk(g, S_WHILE, line);
            n->a = expr(g);
            if (!n->a || !end_of_line(g)) return NULL;
            n->body = block(g, BK_NORMAL, "while", line);
            return g->err[0] ? NULL : n;
        case W_FUNCTION:
        case W_WHEN:
            g->pos++;
            if (!def_function(g, t->k == W_WHEN)) return NULL;
            return mk(g, S_DEF, line);
        case W_RETURN:
            g->pos++;
            if (!g->func_depth) { fail(g, line, "'return' only works inside a function.", 0, 0); return NULL; }
            n = mk(g, S_RETURN, line);
            if (peek(g)->t != T_NL) { n->a = expr(g); if (!n->a) return NULL; }
            return end_of_line(g) ? n : NULL;
        case W_STOP:
        case W_SKIP:
            g->pos++;
            n = mk(g, t->k == W_STOP ? S_STOP : S_SKIP, line);
            return end_of_line(g) ? n : NULL;
        case W_ADD:
            g->pos++;
            n = mk(g, S_ADD, line);
            n->a = expr(g);
            if (!n->a) return NULL;
            if (!accept_kw(g, W_TO)) { fail(g, line, "Write it like this: add \"pear\" to fruits", 0, 0); return NULL; }
            n->b = expr(g);
            return n->b && end_of_line(g) ? n : NULL;
        case W_REMOVE:
            g->pos++;
            n = mk(g, S_REMOVE, line);
            n->a = expr(g);
            if (!n->a) return NULL;
            if (!accept_kw(g, W_FROM)) { fail(g, line, "Write it like this: remove 1 from fruits  (removes item number 1)", 0, 0); return NULL; }
            n->b = expr(g);
            return n->b && end_of_line(g) ? n : NULL;
        case W_TRY: {
            g->pos++;
            n = mk(g, S_TRY, line);
            if (!end_of_line(g)) return NULL;
            n->body = block(g, BK_TRY, "try", line);
            if (g->err[0]) return NULL;
            if (accept_kw(g, W_CATCH)) {
                if (peek(g)->t == T_NAME) n->name = next_tok(g)->s;
                if (!end_of_line(g)) return NULL;
                n->els = block(g, BK_ELSE, "catch", line);
                if (g->err[0]) return NULL;
            }
            if (!accept_kw(g, W_END)) { fail(g, line, "This 'try' needs an 'end' line to finish it.", 0, 0); return NULL; }
            return end_of_line(g) ? n : NULL;
        }
        case W_USE: {
            g->pos++;
            tok *f = next_tok(g);
            if (f->t != T_STR) { fail(g, line, "Write the file to use in quotes, like: use \"shapes.gp\"", 0, 0); return NULL; }
            if (g->func_depth) { fail(g, line, "Put 'use' at the top of the program.", 0, 0); return NULL; }
            if (!end_of_line(g)) return NULL;
            n = mk(g, S_BLOCK, line);
            for (int i = 0; i < g->nused; i++) if (g_streq(g->used[i], f->s)) return n;
            if (g->nused == 8 || g->use_depth >= 4) { fail(g, line, "Too many 'use' files (8 at most).", 0, 0); return NULL; }
            char *src = g->h->load ? g->h->load(g->h->u, f->s) : NULL;
            if (!src) { fail(g, line, "I can't find the file %s to use.", f->s, 0); return NULL; }
            g_copy(g->used[g->nused], f->s, 64);
            const char *fname = g->used[g->nused++];
            tok *st = g->toks; int sn = g->ntok, sp = g->pos;
            const char *sf = g->cur_file;
            g->toks = NULL; g->ntok = 0; g->pos = 0;
            g->cur_file = fname;
            g->use_depth++;
            if (lex(g, src)) n->body = program(g);
            g->use_depth--;
            for (int i = 0; i < g->ntok; i++) if (g->toks[i].t == T_STR) gp_mfree(g->toks[i].s);
            gp_mfree(g->toks);
            gp_mfree(src);
            g->toks = st; g->ntok = sn; g->pos = sp;
            g->cur_file = sf;
            return g->err[0] ? NULL : n;
        }
        case W_CATCH:
            fail(g, line, "This 'catch' is not inside a 'try'.", 0, 0);
            return NULL;
        case W_END:
            fail(g, line, "This 'end' has nothing to finish. Is there one 'end' too many?", 0, 0);
            return NULL;
        case W_ELSE:
            fail(g, line, "This 'else' is not inside an 'if'.", 0, 0);
            return NULL;
        }
    }
    if (t->t == T_NAME && (g_streq(t->s, "print") || g_streq(t->s, "echo")) && g->toks[g->pos + 1].t != T_OP) {
        fail(g, line, "G+ uses 'say' to show things, like: say \"Hello\"", 0, 0);
        return NULL;
    }
    node *e = NULL;
    if (t->t == T_NAME) {
        int save = g->pos;
        node *target = postfix(g);
        if (target && is_op(g, '=') && (target->k == N_VAR || target->k == N_INDEX || target->k == N_FIELD)) e = target;
        else { if (g->err[0]) return NULL; g->pos = save; }
    }
    if (!e) e = expr(g);
    if (!e) return NULL;
    if (accept_op(g, '=')) {
        if (e->k != N_VAR && e->k != N_INDEX && e->k != N_FIELD) { fail(g, line, "The left side of = must be a name, like: score = 0", 0, 0); return NULL; }
        n = mk(g, S_SET, line);
        n->a = e;
        n->b = expr(g);
        return n->b && end_of_line(g) ? n : NULL;
    }
    if (e->k == N_VAR && peek(g)->t != T_NL) {
        fail(g, line, "I don't know what to do with '%s' here. To call a function write %s(...)", e->name, e->name);
        return NULL;
    }
    if (e->k != N_CALL && e->k != N_CALLX) {
        if (e->k == N_VAR) fail(g, line, "'%s' on its own does nothing. To show it, write: say %s", e->name, e->name);
        else if (e->k == N_BIN && e->op == OP_EQ) fail(g, line, "Use a single = to put a value in a name, like: score = 0", 0, 0);
        else fail(g, line, "This line works something out but does nothing with it. Try putting 'say' in front.", 0, 0);
        return NULL;
    }
    n = mk(g, S_EXPR, line);
    n->a = e;
    if (peek(g)->t != T_NL) { fail(g, line, "I expected the line to end after the ), but found %s.", tok_desc(peek(g), b, sizeof b), 0); return NULL; }
    g->pos++;
    return n;
}

static node *block(gp *g, int mode, const char *what, int start_line) {
    node *head = NULL, **tail = &head;
    for (;;) {
        if (peek(g)->t == T_NL) { g->pos++; continue; }
        if (peek(g)->t == T_EOF) { fail(g, start_line, "This '%s' needs an 'end' line to finish it.", what, 0); return NULL; }
        if (is_kw(g, W_END)) {
            if (mode != BK_NORMAL) return head;
            g->pos++;
            if (!end_of_line(g)) return NULL;
            return head;
        }
        if (is_kw(g, W_CATCH)) {
            if (mode == BK_TRY) return head;
            fail(g, peek(g)->line, "This 'catch' is not inside a 'try'.", 0, 0);
            return NULL;
        }
        if (is_kw(g, W_ELSE)) {
            if (mode == BK_IF) return head;
            fail(g, peek(g)->line, mode == BK_ELSE ? "This 'if' already has an 'else'." : "This 'else' is not inside an 'if'.", 0, 0);
            return NULL;
        }
        node *s = statement(g);
        if (!s) return NULL;
        *tail = s; tail = &s->next;
    }
}

static node *program(gp *g) {
    node *head = NULL, **tail = &head;
    for (;;) {
        if (peek(g)->t == T_NL) { g->pos++; continue; }
        if (peek(g)->t == T_EOF) return head;
        node *s = statement(g);
        if (!s) return NULL;
        *tail = s; tail = &s->next;
    }
}

enum { R_OK, R_STOP, R_SKIP, R_RET, R_ERR, R_HALT };

static int err(gp *g, node *n, const char *msg, const char *a, const char *b) {
    const char *saved = g->cur_file;
    g->cur_file = n ? n->file : NULL;
    fail(g, n ? n->line : 0, msg, a, b);
    g->cur_file = saved;
    return R_ERR;
}

static var *find_in(scope *s, const char *name) {
    if (!s) return NULL;
    for (int i = 0; i < s->n; i++) if (s->v[i].name == name) return &s->v[i];
    return NULL;
}
static var *lookup(gp *g, const char *name) {
    var *v = find_in(g->locals, name);
    return v ? v : find_in(&g->globals, name);
}
static void scope_set(scope *s, const char *name, gval v) {
    var *x = find_in(s, name);
    if (x) { vfree(x->v); x->v = v; return; }
    if (s->n == s->cap) { s->cap = s->cap ? s->cap * 2 : 16; s->v = gp_realloc(s->v, sizeof(var) * s->cap); }
    s->v[s->n].name = name;
    s->v[s->n].v = v;
    s->n++;
}
static void set_var(gp *g, const char *name, gval v) {
    if (find_in(g->locals, name)) scope_set(g->locals, name, v);
    else if (find_in(&g->globals, name) || !g->locals) scope_set(&g->globals, name, v);
    else scope_set(g->locals, name, v);
}
static void scope_free(scope *s) {
    for (int i = 0; i < s->n; i++) vfree(s->v[i].v);
    gp_mfree(s->v);
    s->v = NULL; s->n = s->cap = 0;
}

static int tick(gp *g) {
    if (g->halted) return R_HALT;
    if (too_much || !memory_spare(0)) {
        too_much = false;
        return err(g, NULL, "This program uses too much memory.", 0, 0);
    }
    if (++g->steps % 2000 == 0 && g->h->poll && !g->h->poll(g->h->u)) { g->halted = true; return R_HALT; }
    return R_OK;
}

static bool truthy(gval v) {
    switch (v.t) {
    case V_NOTHING: return false;
    case V_BOOL: return v.n != 0;
    case V_NUM: return v.n != 0;
    case V_TEXT: return v.o->len != 0;
    case V_FUNC: return true;
    default: return v.o->len != 0;
    }
}

static bool same(gval a, gval b, int level) {
    if (a.t != b.t) return false;
    if ((a.t == V_LIST || a.t == V_RECORD) && (a.o == b.o || level > MAX_COMPARED)) return a.o == b.o;
    switch (a.t) {
    case V_NOTHING: return true;
    case V_NUM: case V_BOOL: case V_FUNC: return a.n == b.n;
    case V_TEXT: return a.o->len == b.o->len && !memcmp(a.o->s, b.o->s, a.o->len);
    case V_RECORD:
        if (a.o->len != b.o->len) return false;
        for (int i = 0; i < a.o->len; i++) {
            int j = rec_find(b.o, a.o->keys[i].o->s, a.o->keys[i].o->len);
            if (j < 0 || !same(a.o->items[i], b.o->items[j], level + 1)) return false;
        }
        return true;
    default:
        if (a.o->len != b.o->len) return false;
        for (int i = 0; i < a.o->len; i++) if (!same(a.o->items[i], b.o->items[i], level + 1)) return false;
        return true;
    }
}
static bool equal(gval a, gval b) { return same(a, b, 0); }

static int text_cmp(gobj *a, gobj *b) {
    int n = a->len < b->len ? a->len : b->len;
    for (int i = 0; i < n; i++) {
        int x = g_lower((u8)a->s[i]), y = g_lower((u8)b->s[i]);
        if (x != y) return x - y;
    }
    return a->len - b->len;
}

static i64 fx_mul(i64 a, i64 b) { return (a / SC) * b + ((a % SC) * b) / SC; }
static i64 fx_div(i64 a, i64 b) { return (a / b) * SC + ((a % b) * SC) / b; }
static i64 isqrt64(u64 v) {
    if (!v) return 0;
    u64 x = v, y = (x + 1) / 2;
    while (y < x) { x = y; y = (x + v / x) / 2; }
    return (i64)x;
}

static int eval(gp *g, node *n, gval *out);
static int call(gp *g, node *n, gval *out);
static int run_func(gp *g, func *f, gval *args, int na, gval *out, int line);
static int call_value(gp *g, node *n, gval fv, node *argn, gval *out);

static const char *op_name(int op) {
    switch (op) {
    case '+': return "add"; case '-': return "subtract"; case '*': return "multiply"; case '/': return "divide";
    case '%': return "take the remainder of"; default: return "compare";
    }
}

static int binop(gp *g, node *n, gval a, gval b, gval *out) {
    int op = n->op;
    if (op == '=' || op == OP_EQ) { *out = vbool(equal(a, b)); return R_OK; }
    if (op == OP_NE) { *out = vbool(!equal(a, b)); return R_OK; }
    if (op == '+' && (a.t == V_TEXT || b.t == V_TEXT)) {
        sbuf s = {0};
        to_text(a, &s, false);
        to_text(b, &s, false);
        *out = vtext_n(s.s ? s.s : "", s.len);
        gp_mfree(s.s);
        return R_OK;
    }
    if (op == '+' && a.t == V_LIST && b.t == V_LIST) {
        gval l = vlist();
        for (int i = 0; i < a.o->len; i++) list_push(l.o, vref(a.o->items[i]));
        for (int i = 0; i < b.o->len; i++) list_push(l.o, vref(b.o->items[i]));
        *out = l;
        return R_OK;
    }
    if ((op == '<' || op == '>' || op == OP_LE || op == OP_GE) && a.t == V_TEXT && b.t == V_TEXT) {
        int c = text_cmp(a.o, b.o);
        *out = vbool(op == '<' ? c < 0 : op == '>' ? c > 0 : op == OP_LE ? c <= 0 : c >= 0);
        return R_OK;
    }
    if (a.t != V_NUM || b.t != V_NUM) {
        char d[80];
        g_fmt(d, sizeof d, "%s and %s", type_name(a), 0, type_name(b));
        if (a.t == V_NOTHING || b.t == V_NOTHING)
            return err(g, n, "I can't %s %s. (number() gives nothing when the text is not a number.)", op_name(op), d);
        if (a.t == V_TEXT || b.t == V_TEXT)
            return err(g, n, "I can't %s %s. If a text holds a number, use number(...) first.", op_name(op), d);
        return err(g, n, "I can't %s %s.", op_name(op), d);
    }
    i64 x = a.n, y = b.n;
    switch (op) {
    case '+': *out = vnum(x + y); break;
    case '-': *out = vnum(x - y); break;
    case '*': *out = vnum(fx_mul(x, y)); break;
    case '/': if (!y) return err(g, n, "You can't divide by zero.", 0, 0); *out = vnum(fx_div(x, y)); break;
    case '%': {
        if (!y) return err(g, n, "You can't divide by zero.", 0, 0);
        i64 m = x % y;
        if (m && ((m < 0) != (y < 0))) m += y;
        *out = vnum(m);
        break;
    }
    case '<': *out = vbool(x < y); break;
    case '>': *out = vbool(x > y); break;
    case OP_LE: *out = vbool(x <= y); break;
    case OP_GE: *out = vbool(x >= y); break;
    }
    return R_OK;
}

static int index_of(gp *g, node *n, gval container, gval idx, int *out) {
    if (idx.t != V_NUM) return err(g, n, "The number in [ ] must be a number, not %s.", type_name(idx), 0);
    int len = container.o->len;
    i64 i = idx.n / SC;
    if (i < 0) i = len + 1 + i;
    if (i < 1 || i > len) {
        char m[200];
        const char *what = n->a && n->a->k == N_VAR ? n->a->name : (container.t == V_LIST ? "The list" : "The text");
        char num[24];
        fmt_num(idx.n, num);
        if (len == 0) g_fmt(m, sizeof m, "%s is empty, so there is no item %s.", what, 0, num);
        else {
            char ln[24];
            fmt_num((i64)len * SC, ln);
            char m2[100];
            g_fmt(m2, sizeof m2, len == 1 ? "%s has %s item" : "%s has %s items", what, 0, ln);
            g_fmt(m, sizeof m, "%s, so there is no item number %s (counting starts at 1).", m2, 0, num);
        }
        return err(g, n, "%s", m, 0);
    }
    *out = (int)i - 1;
    return R_OK;
}

static int eval_inner(gp *g, node *n, gval *out);
static int eval(gp *g, node *n, gval *out) {
    *out = NOTHING;
    int r = tick(g);
    if (r) return r;
    if (g->evals >= MAX_EVAL) return err(g, n, "This works out too many things at once. Split it into smaller steps.", 0, 0);
    g->evals++;
    r = eval_inner(g, n, out);
    g->evals--;
    return r;
}
static int eval_inner(gp *g, node *n, gval *out) {
    int r;
    gval a, b;
    switch (n->k) {
    case N_NUM: *out = vnum(n->num); return R_OK;
    case N_STR: n->str->refs++; out->t = V_TEXT; out->o = n->str; return R_OK;
    case N_TRUE: *out = vbool(true); return R_OK;
    case N_FALSE: *out = vbool(false); return R_OK;
    case N_NOTHING: return R_OK;
    case N_VAR: {
        var *v = lookup(g, n->name);
        if (!v) {
            for (func *f = g->funcs; f; f = f->next)
                if (f->name == n->name) { out->t = V_FUNC; out->n = (i64)(uptr)f; return R_OK; }
            return err(g, n, "I don't know what '%s' is. Give it a value first, like: %s = 0", n->name, n->name);
        }
        *out = vref(v->v);
        return R_OK;
    }
    case N_LIST: {
        gval l = vlist();
        for (node *i = n->a; i; i = i->next) {
            if ((r = eval(g, i, &a))) { vfree(l); return r; }
            list_push(l.o, a);
        }
        *out = l;
        return R_OK;
    }
    case N_INDEX: {
        if ((r = eval(g, n->a, &a))) return r;
        if ((r = eval(g, n->b, &b))) { vfree(a); return r; }
        if (a.t == V_RECORD) {
            if (b.t != V_TEXT) { vfree(a); vfree(b); return err(g, n, "A record's field name in [ ] must be a text, like person[\"name\"].", 0, 0); }
            int i = rec_find(a.o, b.o->s, b.o->len);
            if (i < 0) { r = err(g, n, "This record has no field '%s'. Use has(record, name) to check first.", b.o->s, 0); vfree(a); vfree(b); return r; }
            *out = vref(a.o->items[i]);
            vfree(a); vfree(b);
            return R_OK;
        }
        if (a.t != V_LIST && a.t != V_TEXT) { vfree(a); vfree(b); return err(g, n, "Only lists, texts and records can use [ ]; this is %s.", type_name(a), 0); }
        int i;
        if ((r = index_of(g, n, a, b, &i))) { vfree(a); vfree(b); return r; }
        *out = a.t == V_LIST ? vref(a.o->items[i]) : vtext_n(a.o->s + i, 1);
        vfree(a); vfree(b);
        return R_OK;
    }
    case N_CALL: return call(g, n, out);
    case N_CALLX:
        if ((r = eval(g, n->b, &a))) return r;
        r = call_value(g, n, a, n->a, out);
        vfree(a);
        return r;
    case N_RECORD: {
        gval rec = vrecord();
        for (node *k = n->a; k; k = k->next->next) {
            if ((r = eval(g, k->next, &b))) { vfree(rec); return r; }
            k->str->refs++;
            gval key = {V_TEXT, 0, k->str};
            rec_set(rec.o, key, b);
        }
        *out = rec;
        return R_OK;
    }
    case N_FIELD: {
        if ((r = eval(g, n->a, &a))) return r;
        if (a.t != V_RECORD) { vfree(a); return err(g, n, "Only a record has fields like .%s; this is %s.", n->name, type_name(a)); }
        int i = rec_find(a.o, n->str->s, n->str->len);
        if (i < 0) {
            sbuf ks = {0};
            sb_add(&ks, "", 0);
            for (int j = 0; j < a.o->len && j < 12; j++) { if (j) sb_add(&ks, ", ", 2); sb_add(&ks, a.o->keys[j].o->s, a.o->keys[j].o->len); }
            r = err(g, n, "This record has no field '%s'. It has: %s", n->name, a.o->len ? ks.s : "no fields yet");
            gp_mfree(ks.s);
            vfree(a);
            return r;
        }
        *out = vref(a.o->items[i]);
        vfree(a);
        return R_OK;
    }
    case N_BIN:
        if ((r = eval(g, n->a, &a))) return r;
        if ((r = eval(g, n->b, &b))) { vfree(a); return r; }
        r = binop(g, n, a, b, out);
        vfree(a); vfree(b);
        return r;
    case N_AND:
        if ((r = eval(g, n->a, &a))) return r;
        if (!truthy(a)) { vfree(a); *out = vbool(false); return R_OK; }
        vfree(a);
        if ((r = eval(g, n->b, &b))) return r;
        *out = vbool(truthy(b)); vfree(b);
        return R_OK;
    case N_OR:
        if ((r = eval(g, n->a, &a))) return r;
        if (truthy(a)) { vfree(a); *out = vbool(true); return R_OK; }
        vfree(a);
        if ((r = eval(g, n->b, &b))) return r;
        *out = vbool(truthy(b)); vfree(b);
        return R_OK;
    case N_NOT:
        if ((r = eval(g, n->a, &a))) return r;
        *out = vbool(!truthy(a)); vfree(a);
        return R_OK;
    case N_NEG:
        if ((r = eval(g, n->a, &a))) return r;
        if (a.t != V_NUM) { vfree(a); return err(g, n, "Only numbers can have a minus sign.", 0, 0); }
        *out = vnum(-a.n);
        return R_OK;
    case N_ASK: {
        gval p = NOTHING;
        if (n->a && (r = eval(g, n->a, &p))) return r;
        gval pt = text_of(p);
        vfree(p);
        char buf[256];
        buf[0] = 0;
        int ok = g->h->ask ? g->h->ask(g->h->u, pt.o->s, buf, sizeof buf) : 0;
        vfree(pt);
        if (!ok) { g->halted = true; return R_HALT; }
        *out = vtext(buf);
        return R_OK;
    }
    }
    return err(g, n, "Something went wrong inside G+.", 0, 0);
}

enum { B_LENGTH = 1, B_TEXT, B_NUMBER, B_ROUND, B_ABS, B_SQRT, B_RANDOM, B_UPPER, B_LOWER, B_JOIN, B_SPLIT, B_CONTAINS,
       B_TIME, B_WAIT, B_MIN, B_MAX, B_RGB, B_WINDOW, B_CLEAR, B_BOX, B_OUTLINE, B_CIRCLE, B_LINE, B_WRITE, B_BUTTON,
       B_INSIDE, B_TIMER, B_QUIT, B_DOT, B_TEXTWIDTH, B_SIN, B_COS, B_HOUR, B_MINUTE, B_SECOND, B_DAY, B_MONTH, B_YEAR,
       B_KEYS, B_HAS, B_TYPE, B_SLICE, B_FIND, B_REPLACE, B_TRIM, B_SORT, B_REVERSE, B_INSERT, B_RANGE, B_CODE, B_CHAR,
       B_ERROR, B_LOAD, B_SAVE, B_FILES, B_COPY, B_PANEL, B_FIELD, B_COUNT };
static const struct { const char *name; int lo, hi; } builtins[B_COUNT] = {
    {0, 0, 0}, {"length", 1, 1}, {"text", 1, 1}, {"number", 1, 1}, {"round", 1, 1}, {"abs", 1, 1}, {"sqrt", 1, 1},
    {"random", 2, 2}, {"upper", 1, 1}, {"lower", 1, 1}, {"join", 1, 2}, {"split", 1, 2}, {"contains", 2, 2},
    {"time", 0, 0}, {"wait", 1, 1}, {"min", 2, 2}, {"max", 2, 2}, {"rgb", 3, 3}, {"window", 3, 3}, {"clear", 0, 1},
    {"box", 5, 5}, {"outline", 5, 5}, {"circle", 4, 4}, {"line", 5, 5}, {"write", 4, 5}, {"button", 5, 6},
    {"inside", 6, 6}, {"timer", 1, 1}, {"quit", 0, 0}, {"dot", 3, 3}, {"textwidth", 1, 2}, {"sin", 1, 1}, {"cos", 1, 1},
    {"hour", 0, 0}, {"minute", 0, 0}, {"second", 0, 0}, {"day", 0, 0}, {"month", 0, 0}, {"year", 0, 0},
    {"keys", 1, 1}, {"has", 2, 2}, {"type", 1, 1}, {"slice", 2, 3}, {"find", 2, 2}, {"replace", 3, 3}, {"trim", 1, 1},
    {"sort", 1, 1}, {"reverse", 1, 1}, {"insert", 3, 3}, {"range", 2, 2}, {"code", 1, 1}, {"char", 1, 1},
    {"error", 1, 1}, {"load", 1, 1}, {"save", 2, 2}, {"files", 0, 0}, {"copy", 1, 1}, {"panel", 4, 4}, {"field", 4, 5}};

static const struct { const char *name; u32 c; } colors[] = {
    {"black", 0x000000}, {"white", 0xFFFFFF}, {"gray", 0x808080}, {"grey", 0x808080}, {"lightgray", 0xC8C8C8},
    {"lightgrey", 0xC8C8C8}, {"darkgray", 0x404040}, {"darkgrey", 0x404040}, {"red", 0xD01818}, {"darkred", 0x800000},
    {"green", 0x20A020}, {"darkgreen", 0x006000}, {"lightgreen", 0x90E090}, {"blue", 0x1F4FA8}, {"darkblue", 0x000080},
    {"lightblue", 0x9CC4F0}, {"yellow", 0xF0D800}, {"orange", 0xF08000}, {"purple", 0x7030A0}, {"pink", 0xF090C0},
    {"brown", 0x804820}, {"cyan", 0x00C0C0}, {"teal", 0x008080}, {"gold", 0xD4A017}, {"face", 0xCCCCCC},
    {"charcoal", 0x505050}, {"shadow", 0x808080}, {"logo", 0x1F4FA8}};

static int get_color(gp *g, node *n, gval v, u32 *c) {
    if (v.t == V_NUM) { *c = (u32)(v.n / SC) & 0xFFFFFF; return R_OK; }
    if (v.t == V_TEXT) {
        char low[32];
        int k = 0;
        for (int i = 0; i < v.o->len && k < 31; i++) if (v.o->s[i] != ' ') low[k++] = g_lower(v.o->s[i]);
        low[k] = 0;
        for (int i = 0; i < (int)(sizeof colors / sizeof colors[0]); i++) if (g_streq(low, colors[i].name)) { *c = colors[i].c; return R_OK; }
        if (low[0] == '#' && k == 7) {
            u32 x = 0;
            for (int i = 1; i < 7; i++) {
                int d = low[i];
                d = g_isdigit(d) ? d - '0' : (d >= 'a' && d <= 'f') ? d - 'a' + 10 : -1;
                if (d < 0) break;
                x = x * 16 + d;
                if (i == 6) { *c = x; return R_OK; }
            }
        }
        return err(g, n, "I don't know the color \"%s\". Try red, green, blue, yellow, orange, purple, black, white, gray or rgb(r, g, b).", v.o->s, 0);
    }
    return err(g, n, "A color must be a name like \"red\" or rgb(255, 0, 0), not %s.", type_name(v), 0);
}

static int need_num(gp *g, node *n, gval v, const char *fname, i64 *out) {
    if (v.t != V_NUM) return err(g, n, "%s needs numbers here, not %s.", fname, type_name(v));
    *out = v.n;
    return R_OK;
}

static const short sin_tab[91] = {0, 175, 349, 523, 698, 872, 1045, 1219, 1392, 1564, 1736, 1908, 2079, 2250, 2419, 2588, 2756, 2924, 3090, 3256, 3420, 3584, 3746, 3907, 4067, 4226, 4384, 4540, 4695, 4848, 5000, 5150, 5299, 5446, 5592, 5736, 5878, 6018, 6157, 6293, 6428, 6561, 6691, 6820, 6947, 7071, 7193, 7314, 7431, 7547, 7660, 7771, 7880, 7986, 8090, 8192, 8290, 8387, 8480, 8572, 8660, 8746, 8829, 8910, 8988, 9063, 9135, 9205, 9272, 9336, 9397, 9455, 9511, 9563, 9613, 9659, 9703, 9744, 9781, 9816, 9848, 9877, 9903, 9925, 9945, 9962, 9976, 9986, 9994, 9998, 10000};
static i64 sin_deg(i64 deg_fx) {
    i64 d = deg_fx / SC % 360;
    if (d < 0) d += 360;
    i64 f = deg_fx % SC; if (f < 0) f += SC;
    i64 a = d, b = d + 1;
    #define SINI(x) ((x) <= 90 ? sin_tab[(x)] : (x) <= 180 ? sin_tab[180 - (x)] : (x) <= 270 ? -sin_tab[(x) - 180] : -sin_tab[360 - (x)])
    i64 sa = SINI(a), sb = SINI(b % 360);
    #undef SINI
    return sa + (sb - sa) * f / SC;
}

static int get_size(gp *g, node *n, gval v, const char *fname, int *size) {
    static const char *const names[] = {"small", "big", "huge", "bold", "italic", "text", "textbold", "textitalic", "heading", "title", "code"};
    if (v.t == V_TEXT) {
        for (int i = 0; i < (int)(sizeof names / sizeof names[0]); i++) if (g_streq(names[i], v.o->s)) { *size = i + 1; return R_OK; }
        return err(g, n, "I don't know the text style \"%s\". Try bold, italic, text, heading, title, big, huge or code.", v.o->s, 0);
    }
    i64 x;
    if (need_num(g, n, v, fname, &x)) return R_ERR;
    *size = (int)(x / SC);
    return R_OK;
}

static u64 rnd(gp *g) {
    g->rng ^= g->rng << 13; g->rng ^= g->rng >> 7; g->rng ^= g->rng << 17;
    return g->rng;
}

static int builtin(gp *g, node *n, int id, gval *a, int na, gval *out) {
    const char *fname = builtins[id].name;
    i64 x[8] = {0};
    int ix[8];
    u32 col = 0;
    gp_host *h = g->h;
    switch (id) {
    case B_LENGTH:
        if (a[0].t != V_TEXT && a[0].t != V_LIST && a[0].t != V_RECORD) return err(g, n, "length() works on a text, a list or a record, not %s.", type_name(a[0]), 0);
        *out = vint(a[0].o->len);
        return R_OK;
    case B_TEXT: *out = text_of(a[0]); return R_OK;
    case B_NUMBER:
        if (a[0].t == V_NUM) { *out = a[0]; return R_OK; }
        if (a[0].t == V_TEXT && parse_number(a[0].o->s, &x[0])) { *out = vnum(x[0]); return R_OK; }
        *out = NOTHING;
        return R_OK;
    case B_ROUND:
        if (need_num(g, n, a[0], fname, &x[0])) return R_ERR;
        *out = vnum(x[0] >= 0 ? (x[0] + SC / 2) / SC * SC : -((-x[0] + SC / 2) / SC * SC));
        return R_OK;
    case B_ABS:
        if (need_num(g, n, a[0], fname, &x[0])) return R_ERR;
        *out = vnum(x[0] < 0 ? -x[0] : x[0]);
        return R_OK;
    case B_SQRT:
        if (need_num(g, n, a[0], fname, &x[0])) return R_ERR;
        if (x[0] < 0) return err(g, n, "sqrt() can't take the square root of a negative number.", 0, 0);
        *out = vnum(isqrt64((u64)x[0] * SC));
        return R_OK;
    case B_RANDOM: {
        if (need_num(g, n, a[0], fname, &x[0]) || need_num(g, n, a[1], fname, &x[1])) return R_ERR;
        i64 lo = x[0] / SC, hi = x[1] / SC;
        if (hi < lo) { i64 t = lo; lo = hi; hi = t; }
        *out = vint(lo + (i64)(rnd(g) % (u64)(hi - lo + 1)));
        return R_OK;
    }
    case B_UPPER: case B_LOWER: {
        gval t = text_of(a[0]);
        gval r = vtext_n(t.o->s, t.o->len);
        for (int i = 0; i < r.o->len; i++) r.o->s[i] = id == B_UPPER ? g_upper(r.o->s[i]) : g_lower(r.o->s[i]);
        vfree(t);
        *out = r;
        return R_OK;
    }
    case B_JOIN: {
        if (a[0].t != V_LIST) return err(g, n, "join() needs a list first, like join(words, \" \").", 0, 0);
        gval sep = na > 1 ? text_of(a[1]) : vtext("");
        sbuf s = {0};
        sb_add(&s, "", 0);
        for (int i = 0; i < a[0].o->len; i++) {
            if (i) sb_add(&s, sep.o->s, sep.o->len);
            to_text(a[0].o->items[i], &s, false);
        }
        vfree(sep);
        *out = vtext_n(s.s, s.len);
        gp_mfree(s.s);
        return R_OK;
    }
    case B_SPLIT: {
        if (a[0].t != V_TEXT) return err(g, n, "split() needs a text first, like split(\"a,b\", \",\").", 0, 0);
        gval sep = na > 1 ? text_of(a[1]) : vtext(" ");
        gval l = vlist();
        const char *s = a[0].o->s;
        int len = a[0].o->len, sl = sep.o->len, start = 0;
        int parts = sl ? 1 : len;
        for (int i = 0; sl && i + sl <= len;) if (!memcmp(s + i, sep.o->s, sl)) { parts++; i += sl; } else i++;
        if (parts > PARTS_LIMIT) { vfree(sep); vfree(l); return err(g, n, "split() would make more than 100000 parts.", 0, 0); }
        if (sl == 0) for (int i = 0; i < len; i++) list_push(l.o, vtext_n(s + i, 1));
        else {
            for (int i = 0; i + sl <= len; ) {
                if (!memcmp(s + i, sep.o->s, sl)) {
                    if (!(sl == 1 && sep.o->s[0] == ' ' && i == start)) list_push(l.o, vtext_n(s + start, i - start));
                    i += sl; start = i;
                } else i++;
            }
            if (start < len || !(sl == 1 && sep.o->s[0] == ' ')) list_push(l.o, vtext_n(s + start, len - start));
        }
        vfree(sep);
        *out = l;
        return R_OK;
    }
    case B_HAS:
    case B_CONTAINS:
        if (a[0].t == V_RECORD) {
            gval k = text_of(a[1]);
            *out = vbool(rec_find(a[0].o, k.o->s, k.o->len) >= 0);
            vfree(k);
            return R_OK;
        }
        if (a[0].t == V_LIST) {
            for (int i = 0; i < a[0].o->len; i++) if (equal(a[0].o->items[i], a[1])) { *out = vbool(true); return R_OK; }
            *out = vbool(false);
            return R_OK;
        }
        if (a[0].t == V_TEXT) {
            gval t = text_of(a[1]);
            bool found = false;
            for (int i = 0; i + t.o->len <= a[0].o->len && !found; i++)
                if (!memcmp(a[0].o->s + i, t.o->s, t.o->len)) found = true;
            vfree(t);
            *out = vbool(found);
            return R_OK;
        }
        return err(g, n, "contains() looks inside a text or a list, not %s.", type_name(a[0]), 0);
    case B_TIME:
        *out = vint(h->millis ? (i64)(h->millis(h->u) - g->start_ms) : 0);
        return R_OK;
    case B_WAIT:
        if (need_num(g, n, a[0], fname, &x[0])) return R_ERR;
        if (h->wait && !h->wait(h->u, (int)(x[0] / SC))) { g->halted = true; return R_HALT; }
        return R_OK;
    case B_MIN: case B_MAX:
        if (need_num(g, n, a[0], fname, &x[0]) || need_num(g, n, a[1], fname, &x[1])) return R_ERR;
        *out = vnum(id == B_MIN ? (x[0] < x[1] ? x[0] : x[1]) : (x[0] > x[1] ? x[0] : x[1]));
        return R_OK;
    case B_RGB:
        for (int i = 0; i < 3; i++) {
            if (need_num(g, n, a[i], fname, &x[i])) return R_ERR;
            x[i] /= SC;
            x[i] = x[i] < 0 ? 0 : x[i] > 255 ? 255 : x[i];
        }
        *out = vint(x[0] << 16 | x[1] << 8 | x[2]);
        return R_OK;
    case B_WINDOW: {
        gval t = text_of(a[0]);
        if (need_num(g, n, a[1], fname, &x[1]) || need_num(g, n, a[2], fname, &x[2])) { vfree(t); return R_ERR; }
        int w = (int)(x[1] / SC), hh = (int)(x[2] / SC);
        if (w < 50 || hh < 50 || w > 1600 || hh > 1000) { vfree(t); return err(g, n, "A window must be between 50 and 1600 wide and between 50 and 1000 high.", 0, 0); }
        if (!h->window || !h->window(h->u, t.o->s, w, hh)) { vfree(t); return err(g, n, "This program can't open a window here.", 0, 0); }
        vfree(t);
        return R_OK;
    }
    case B_CLEAR:
        if (na && get_color(g, n, a[0], &col)) return R_ERR;
        if (!na) col = 0xCCCCCC;
        if (h->draw) h->draw(h->u, GD_CLEAR, ix, 0, 0, col);
        return R_OK;
    case B_BOX: case B_OUTLINE: case B_CIRCLE: case B_LINE: case B_DOT: {
        int nn = id == B_CIRCLE ? 3 : id == B_DOT ? 2 : 4;
        for (int i = 0; i < nn; i++) { if (need_num(g, n, a[i], fname, &x[i])) return R_ERR; ix[i] = (int)(x[i] / SC); }
        if (get_color(g, n, a[nn], &col)) return R_ERR;
        int op = id == B_BOX ? GD_BOX : id == B_OUTLINE ? GD_OUTLINE : id == B_CIRCLE ? GD_CIRCLE : id == B_DOT ? GD_DOT : GD_LINE;
        if (h->draw) h->draw(h->u, op, ix, nn, 0, col);
        return R_OK;
    }
    case B_WRITE: {
        for (int i = 0; i < 2; i++) { if (need_num(g, n, a[i], fname, &x[i])) return R_ERR; ix[i] = (int)(x[i] / SC); }
        if (get_color(g, n, a[3], &col)) return R_ERR;
        ix[2] = 1;
        if (na > 4 && get_size(g, n, a[4], fname, &ix[2])) return R_ERR;
        gval t = text_of(a[2]);
        if (h->draw) h->draw(h->u, GD_TEXT, ix, 3, t.o->s, col);
        vfree(t);
        return R_OK;
    }
    case B_TEXTWIDTH: {
        gval t = text_of(a[0]);
        int size = 1;
        if (na > 1 && get_size(g, n, a[1], fname, &size)) { vfree(t); return R_ERR; }
        *out = vint(h->text_width ? h->text_width(h->u, t.o->s, size) : t.o->len * 7);
        vfree(t);
        return R_OK;
    }
    case B_BUTTON: {
        for (int i = 0; i < 4; i++) { if (need_num(g, n, a[i], fname, &x[i])) return R_ERR; ix[i] = (int)(x[i] / SC); }
        ix[4] = na > 5 ? truthy(a[5]) : 0;
        gval t = text_of(a[4]);
        if (h->draw) h->draw(h->u, GD_BUTTON, ix, 5, t.o->s, 0);
        vfree(t);
        return R_OK;
    }
    case B_INSIDE:
        for (int i = 0; i < 6; i++) if (need_num(g, n, a[i], fname, &x[i])) return R_ERR;
        *out = vbool(x[0] >= x[2] && x[1] >= x[3] && x[0] < x[2] + x[4] && x[1] < x[3] + x[5]);
        return R_OK;
    case B_TIMER:
        if (need_num(g, n, a[0], fname, &x[0])) return R_ERR;
        if (h->timer) h->timer(h->u, (int)(x[0] / SC));
        return R_OK;
    case B_SIN: case B_COS:
        if (need_num(g, n, a[0], fname, &x[0])) return R_ERR;
        *out = vnum(sin_deg(id == B_SIN ? x[0] : x[0] + 90 * SC));
        return R_OK;
    case B_HOUR: case B_MINUTE: case B_SECOND: case B_DAY: case B_MONTH: case B_YEAR: {
        int d[6] = {2026, 1, 1, 0, 0, 0};
        if (h->date) h->date(h->u, d);
        static const int pick[] = {B_YEAR, B_MONTH, B_DAY, B_HOUR, B_MINUTE, B_SECOND};
        for (int i = 0; i < 6; i++) if (pick[i] == id) *out = vint(d[i]);
        return R_OK;
    }
    case B_KEYS: {
        if (a[0].t != V_RECORD) return err(g, n, "keys() needs a record, not %s.", type_name(a[0]), 0);
        gval l = vlist();
        for (int i = 0; i < a[0].o->len; i++) list_push(l.o, vref(a[0].o->keys[i]));
        *out = l;
        return R_OK;
    }
    case B_TYPE: {
        static const char *tn[] = {"nothing", "number", "boolean", "text", "list", "record", "function"};
        *out = vtext(tn[a[0].t]);
        return R_OK;
    }
    case B_SLICE: {
        if (a[0].t != V_TEXT && a[0].t != V_LIST) return err(g, n, "slice() works on a text or a list, not %s.", type_name(a[0]), 0);
        int len = a[0].o->len;
        if (need_num(g, n, a[1], fname, &x[1])) return R_ERR;
        x[2] = (i64)len * SC;
        if (na > 2 && need_num(g, n, a[2], fname, &x[2])) return R_ERR;
        i64 from = x[1] / SC, to = x[2] / SC;
        if (from < 0) from = len + 1 + from;
        if (to < 0) to = len + 1 + to;
        if (from < 1) from = 1;
        if (to > len) to = len;
        if (to < from) { *out = a[0].t == V_TEXT ? vtext("") : vlist(); return R_OK; }
        if (a[0].t == V_TEXT) { *out = vtext_n(a[0].o->s + from - 1, (int)(to - from + 1)); return R_OK; }
        gval l = vlist();
        for (i64 i = from - 1; i < to; i++) list_push(l.o, vref(a[0].o->items[i]));
        *out = l;
        return R_OK;
    }
    case B_FIND: {
        if (a[0].t == V_LIST) {
            for (int i = 0; i < a[0].o->len; i++) if (equal(a[0].o->items[i], a[1])) { *out = vint(i + 1); return R_OK; }
            *out = vint(0);
            return R_OK;
        }
        if (a[0].t != V_TEXT) return err(g, n, "find() looks inside a text or a list, not %s.", type_name(a[0]), 0);
        gval t = text_of(a[1]);
        *out = vint(0);
        for (int i = 0; i + t.o->len <= a[0].o->len; i++)
            if (!memcmp(a[0].o->s + i, t.o->s, t.o->len)) { *out = vint(i + 1); break; }
        vfree(t);
        return R_OK;
    }
    case B_REPLACE: {
        if (a[0].t != V_TEXT) return err(g, n, "replace() needs a text first, like replace(\"hi you\", \"you\", \"me\").", 0, 0);
        gval f = text_of(a[1]), t = text_of(a[2]);
        if (!f.o->len) { vfree(f); vfree(t); *out = vref(a[0]); return R_OK; }
        sbuf b = {0};
        sb_add(&b, "", 0);
        const char *s = a[0].o->s;
        int len = a[0].o->len;
        for (int i = 0; i < len; ) {
            if (i + f.o->len <= len && !memcmp(s + i, f.o->s, f.o->len)) { sb_add(&b, t.o->s, t.o->len); i += f.o->len; }
            else sb_add(&b, s + i++, 1);
        }
        vfree(f); vfree(t);
        *out = vtext_n(b.s, b.len);
        gp_mfree(b.s);
        return R_OK;
    }
    case B_TRIM: {
        gval t = text_of(a[0]);
        int st = 0, en = t.o->len;
        while (st < en && (t.o->s[st] == ' ' || t.o->s[st] == '\t' || t.o->s[st] == '\n' || t.o->s[st] == '\r')) st++;
        while (en > st && (t.o->s[en - 1] == ' ' || t.o->s[en - 1] == '\t' || t.o->s[en - 1] == '\n' || t.o->s[en - 1] == '\r')) en--;
        *out = vtext_n(t.o->s + st, en - st);
        vfree(t);
        return R_OK;
    }
    case B_SORT: {
        if (a[0].t != V_LIST) return err(g, n, "sort() needs a list, not %s.", type_name(a[0]), 0);
        int len = a[0].o->len;
        for (int i = 0; i < len; i++) {
            int t = a[0].o->items[i].t;
            if ((t != V_NUM && t != V_TEXT) || t != a[0].o->items[0].t)
                return err(g, n, "sort() can sort a list of numbers or a list of texts, not a mix.", 0, 0);
        }
        gval l = vlist();
        for (int i = 0; i < len; i++) list_push(l.o, vref(a[0].o->items[i]));
        gval *buf = gp_malloc(sizeof(gval) * (len ? len : 1)), *src = l.o->items;
        for (int w = 1; w < len; w *= 2) {
            for (int lo = 0; lo < len; lo += 2 * w) {
                int mid = lo + w < len ? lo + w : len, hi = lo + 2 * w < len ? lo + 2 * w : len;
                int i = lo, j = mid, k = lo;
                while (i < mid && j < hi) {
                    bool le = src[i].t == V_NUM ? src[i].n <= src[j].n : text_cmp(src[i].o, src[j].o) <= 0;
                    buf[k++] = le ? src[i++] : src[j++];
                }
                while (i < mid) buf[k++] = src[i++];
                while (j < hi) buf[k++] = src[j++];
            }
            memcpy(src, buf, sizeof(gval) * len);
        }
        gp_mfree(buf);
        *out = l;
        return R_OK;
    }
    case B_REVERSE:
        if (a[0].t == V_TEXT) {
            gval t = vtext_n(a[0].o->s, a[0].o->len);
            for (int i = 0, j = t.o->len - 1; i < j; i++, j--) { char c = t.o->s[i]; t.o->s[i] = t.o->s[j]; t.o->s[j] = c; }
            *out = t;
            return R_OK;
        }
        if (a[0].t != V_LIST) return err(g, n, "reverse() needs a list or a text, not %s.", type_name(a[0]), 0);
        *out = vlist();
        for (int i = a[0].o->len - 1; i >= 0; i--) list_push(out->o, vref(a[0].o->items[i]));
        return R_OK;
    case B_INSERT: {
        if (a[0].t != V_LIST) return err(g, n, "insert() needs a list first, like insert(fruits, 1, \"fig\").", 0, 0);
        if (need_num(g, n, a[1], fname, &x[1])) return R_ERR;
        i64 pos = x[1] / SC;
        int len = a[0].o->len;
        if (pos < 1 || pos > len + 1) return err(g, n, "insert() position must be from 1 to one more than the length.", 0, 0);
        list_push(a[0].o, NOTHING);
        if (a[0].o->len == len) return R_OK;
        memmove(a[0].o->items + pos, a[0].o->items + pos - 1, sizeof(gval) * (len - pos + 1));
        a[0].o->items[pos - 1] = vref(a[2]);
        return R_OK;
    }
    case B_RANGE: {
        if (need_num(g, n, a[0], fname, &x[0]) || need_num(g, n, a[1], fname, &x[1])) return R_ERR;
        i64 lo = x[0] / SC, hi = x[1] / SC, st = 1;
        if (hi - lo > 100000) return err(g, n, "range() can make at most 100000 numbers.", 0, 0);
        *out = vlist();
        for (i64 v = lo; st > 0 ? v <= hi : v >= hi; v += st) list_push(out->o, vint(v));
        return R_OK;
    }
    case B_CODE:
        if (a[0].t != V_TEXT || !a[0].o->len) return err(g, n, "code() needs a text with at least one letter.", 0, 0);
        *out = vint((u8)a[0].o->s[0]);
        return R_OK;
    case B_CHAR: {
        if (need_num(g, n, a[0], fname, &x[0])) return R_ERR;
        char c = (char)(x[0] / SC);
        *out = vtext_n(&c, 1);
        return R_OK;
    }
    case B_ERROR: {
        gval t = text_of(a[0]);
        int r = err(g, n, "%s", t.o->s, 0);
        vfree(t);
        return r;
    }
    case B_LOAD: {
        gval t = text_of(a[0]);
        char *data = h->load ? h->load(h->u, t.o->s) : NULL;
        vfree(t);
        if (!data) { *out = NOTHING; return R_OK; }
        *out = vtext(data);
        gp_mfree(data);
        return R_OK;
    }
    case B_SAVE: {
        gval nm = text_of(a[0]), t = text_of(a[1]);
        int ok = h->save ? h->save(h->u, nm.o->s, t.o->s, t.o->len) : 0;
        vfree(nm); vfree(t);
        *out = vbool(ok);
        return R_OK;
    }
    case B_FILES: {
        *out = vlist();
        char *names = h->files ? h->files(h->u) : NULL;
        if (!names) return R_OK;
        char *p = names;
        while (*p) {
            char *e = p;
            while (*e && *e != '\n') e++;
            if (e > p) list_push(out->o, vtext_n(p, (int)(e - p)));
            p = *e ? e + 1 : e;
        }
        gp_mfree(names);
        return R_OK;
    }
    case B_COPY:
        if (a[0].t == V_LIST || a[0].t == V_RECORD) {
            gval c = a[0].t == V_LIST ? vlist() : vrecord();
            for (int i = 0; i < a[0].o->len; i++) {
                if (a[0].t == V_LIST) list_push(c.o, vref(a[0].o->items[i]));
                else rec_set(c.o, vref(a[0].o->keys[i]), vref(a[0].o->items[i]));
            }
            *out = c;
            return R_OK;
        }
        *out = vref(a[0]);
        return R_OK;
    case B_PANEL: case B_FIELD:
        for (int i = 0; i < 4; i++) { if (need_num(g, n, a[i], fname, &x[i])) return R_ERR; ix[i] = (int)(x[i] / SC); }
        col = id == B_PANEL ? 0xCCCCCC : 0xFFFFFF;
        if (na > 4 && get_color(g, n, a[4], &col)) return R_ERR;
        if (h->draw) h->draw(h->u, id == B_PANEL ? GD_PANEL : GD_FIELD, ix, 4, 0, col);
        return R_OK;
    case B_QUIT:
        if (h->quit) h->quit(h->u);
        g->halted = true;
        return R_HALT;
    }
    return R_ERR;
}

static int call(gp *g, node *n, gval *out) {
    if (!n->fn && !n->builtin) {
        for (func *f = g->funcs; f; f = f->next) if (f->name == n->name) n->fn = f;
        if (!n->fn) {
            var *v = lookup(g, n->name);
            if (v && v->v.t == V_FUNC) return call_value(g, n, v->v, n->a, out);
        }
        if (!n->fn) for (int i = 1; i < B_COUNT; i++) if (g_streq(builtins[i].name, n->name)) n->builtin = i;
        if (!n->fn && !n->builtin) {
            if (g_streq(n->name, "print") || g_streq(n->name, "echo")) return err(g, n, "G+ uses 'say' to show things, like: say \"Hello\"", 0, 0);
            if (g_streq(n->name, "input")) return err(g, n, "G+ uses 'ask' to get an answer, like: name = ask \"Your name?\"", 0, 0);
            return err(g, n, "I don't know a function called '%s'. Check the spelling, or write it with: function %s()", n->name, n->name);
        }
    }
    gval a[MAX_ARGS];
    int na = 0, r;
    for (node *x = n->a; x; x = x->next) {
        if ((r = eval(g, x, &a[na]))) { for (int i = 0; i < na; i++) vfree(a[i]); return r; }
        na++;
    }
    if (n->fn) {
        if (na != n->fn->np) {
            for (int i = 0; i < na; i++) vfree(a[i]);
            char m[120];
            g_fmt(m, sizeof m, "%s() needs %d value(s)", n->name, n->fn->np, 0);
            return err(g, n, "%s, but it was given a different number.", m, 0);
        }
        return run_func(g, n->fn, a, na, out, n->line);
    }
    int id = n->builtin;
    if (na < builtins[id].lo || na > builtins[id].hi) {
        for (int i = 0; i < na; i++) vfree(a[i]);
        char m[120];
        if (builtins[id].lo == builtins[id].hi) g_fmt(m, sizeof m, "%s() needs exactly %d value(s)", n->name, builtins[id].lo, 0);
        else g_fmt(m, sizeof m, "%s() needs at least %d value(s)", n->name, builtins[id].lo, 0);
        return err(g, n, "%s, but it was given a different number.", m, 0);
    }
    r = builtin(g, n, id, a, na, out);
    for (int i = 0; i < na; i++) vfree(a[i]);
    return r;
}

static int exec_block(gp *g, node *s);

static int call_value(gp *g, node *n, gval fv, node *argn, gval *out) {
    *out = NOTHING;
    if (fv.t != V_FUNC) return err(g, n, "Only a function can be called with ( ); this is %s.", type_name(fv), 0);
    func *f = (func *)(uptr)fv.n;
    gval a[MAX_ARGS];
    int na = 0, r;
    for (node *x = argn; x; x = x->next) {
        if ((r = eval(g, x, &a[na]))) { for (int i = 0; i < na; i++) vfree(a[i]); return r; }
        na++;
    }
    if (na != f->np) {
        for (int i = 0; i < na; i++) vfree(a[i]);
        char m[120];
        g_fmt(m, sizeof m, "%s() needs %d value(s)", f->name, f->np, 0);
        return err(g, n, "%s, but it was given a different number.", m, 0);
    }
    return run_func(g, f, a, na, out, n->line);
}

static int run_func(gp *g, func *f, gval *args, int na, gval *out, int line) {
    if (g->depth >= MAX_DEPTH) {
        for (int i = 0; i < na; i++) vfree(args[i]);
        fail(g, line, "Functions are calling each other too deeply (more than 50). Does '%s' call itself forever?", f->name, 0);
        return R_ERR;
    }
    scope loc = {0};
    for (int i = 0; i < na && i < f->np; i++) scope_set(&loc, f->params[i], args[i]);
    for (int i = f->np; i < na; i++) vfree(args[i]);
    scope *saved = g->locals;
    g->locals = &loc;
    g->depth++;
    int r = exec_block(g, f->body);
    g->depth--;
    g->locals = saved;
    scope_free(&loc);
    *out = NOTHING;
    if (r == R_RET) { *out = g->ret; g->ret = NOTHING; r = R_OK; }
    if (r == R_STOP || r == R_SKIP) r = R_OK;
    return r;
}

static int exec(gp *g, node *s) {
    int r = tick(g);
    if (r) return r;
    gval a, b, c;
    switch (s->k) {
    case S_DEF: return R_OK;
    case S_SAY: {
        sbuf t = {0};
        sb_add(&t, "", 0);
        for (node *x = s->a; x; x = x->next) {
            if ((r = eval(g, x, &a))) { gp_mfree(t.s); return r; }
            if (x != s->a) sb_add(&t, " ", 1);
            to_text(a, &t, false);
            vfree(a);
        }
        if (g->h->say) g->h->say(g->h->u, t.s);
        gp_mfree(t.s);
        return R_OK;
    }
    case S_SET:
        if ((r = eval(g, s->b, &b))) return r;
        if (s->a->k == N_VAR) { set_var(g, s->a->name, b); return R_OK; }
        if (s->a->k == N_FIELD) {
            if ((r = eval(g, s->a->a, &a))) { vfree(b); return r; }
            if (a.t != V_RECORD) { vfree(a); vfree(b); return err(g, s, "Only a record has fields; this is %s. Make one first, like: p = {}", type_name(a), 0); }
            s->a->str->refs++;
            gval key = {V_TEXT, 0, s->a->str};
            rec_set(a.o, key, b);
            vfree(a);
            return R_OK;
        }
        if ((r = eval(g, s->a->a, &a))) { vfree(b); return r; }
        if (a.t == V_RECORD) {
            if ((r = eval(g, s->a->b, &c))) { vfree(a); vfree(b); return r; }
            if (c.t != V_TEXT) { vfree(a); vfree(b); vfree(c); return err(g, s, "A record's field name in [ ] must be a text.", 0, 0); }
            rec_set(a.o, c, b);
            vfree(a);
            return R_OK;
        }
        if (a.t != V_LIST) {
            vfree(a); vfree(b);
            if (a.t == V_TEXT) return err(g, s, "You can't change one letter of a text. Build a new text instead.", 0, 0);
            return err(g, s, "Only a list can have an item changed with [ ] =.", 0, 0);
        }
        if ((r = eval(g, s->a->b, &c))) { vfree(a); vfree(b); return r; }
        int i;
        if ((r = index_of(g, s->a, a, c, &i))) { vfree(a); vfree(b); vfree(c); return r; }
        vfree(a.o->items[i]);
        a.o->items[i] = b;
        vfree(a); vfree(c);
        return R_OK;
    case S_IF:
        if ((r = eval(g, s->a, &a))) return r;
        bool yes = truthy(a);
        vfree(a);
        if (yes) return exec_block(g, s->body);
        if (s->els) return exec_block(g, s->els);
        return R_OK;
    case S_REPEAT: {
        if ((r = eval(g, s->a, &a))) return r;
        if (a.t != V_NUM) { vfree(a); return err(g, s, "repeat needs a number of times, not %s.", type_name(a), 0); }
        i64 count = a.n / SC;
        for (i64 k = 0; k < count; k++) {
            r = exec_block(g, s->body);
            if (r == R_STOP) break;
            if (r == R_SKIP) continue;
            if (r) return r;
        }
        return R_OK;
    }
    case S_FOR: {
        i64 from, to, step;
        if ((r = eval(g, s->a, &a))) return r;
        if ((r = eval(g, s->b, &b))) { vfree(a); return r; }
        if (a.t != V_NUM || b.t != V_NUM) { vfree(a); vfree(b); return err(g, s, "for ... from ... to ... needs numbers.", 0, 0); }
        from = a.n; to = b.n;
        step = SC;
        if (s->c) {
            if ((r = eval(g, s->c, &c))) return r;
            if (c.t != V_NUM || c.n == 0) { vfree(c); return err(g, s, "step must be a number that is not 0.", 0, 0); }
            step = c.n;
        }
        for (i64 v = from; step > 0 ? v <= to : v >= to; v += step) {
            set_var(g, s->name, vnum(v));
            r = exec_block(g, s->body);
            if (r == R_STOP) break;
            if (r == R_SKIP) continue;
            if (r) return r;
        }
        return R_OK;
    }
    case S_EACH: {
        if ((r = eval(g, s->a, &a))) return r;
        if (a.t != V_LIST && a.t != V_TEXT && a.t != V_RECORD) { vfree(a); return err(g, s, "for each needs a list, a text or a record, not %s.", type_name(a), 0); }
        for (int k = 0; k < a.o->len; k++) {
            set_var(g, s->name, a.t == V_LIST ? vref(a.o->items[k]) : a.t == V_RECORD ? vref(a.o->keys[k]) : vtext_n(a.o->s + k, 1));
            r = exec_block(g, s->body);
            if (r == R_STOP) break;
            if (r == R_SKIP) continue;
            if (r) { vfree(a); return r; }
        }
        vfree(a);
        return R_OK;
    }
    case S_WHILE:
        for (;;) {
            if ((r = eval(g, s->a, &a))) return r;
            bool go = truthy(a);
            vfree(a);
            if (!go) break;
            r = exec_block(g, s->body);
            if (r == R_STOP) break;
            if (r == R_SKIP) continue;
            if (r) return r;
        }
        return R_OK;
    case S_RETURN:
        a = NOTHING;
        if (s->a && (r = eval(g, s->a, &a))) return r;
        vfree(g->ret);
        g->ret = a;
        return R_RET;
    case S_STOP: return R_STOP;
    case S_SKIP: return R_SKIP;
    case S_ADD:
        if ((r = eval(g, s->a, &a))) return r;
        if ((r = eval(g, s->b, &b))) { vfree(a); return r; }
        if (b.t != V_LIST) { vfree(a); vfree(b); return err(g, s, "You can only add things to a list. Make one first, like: fruits = []", 0, 0); }
        list_push(b.o, a);
        vfree(b);
        return R_OK;
    case S_REMOVE: {
        if ((r = eval(g, s->a, &a))) return r;
        if ((r = eval(g, s->b, &b))) { vfree(a); return r; }
        if (b.t != V_LIST) { vfree(a); vfree(b); return err(g, s, "You can only remove items from a list.", 0, 0); }
        int i;
        node tmp = *s;
        tmp.a = s->b;
        if ((r = index_of(g, &tmp, b, a, &i))) { vfree(a); vfree(b); return r; }
        vfree(b.o->items[i]);
        memmove(b.o->items + i, b.o->items + i + 1, sizeof(gval) * (b.o->len - i - 1));
        b.o->len--;
        vfree(a); vfree(b);
        return R_OK;
    }
    case S_EXPR:
        if ((r = eval(g, s->a, &a))) return r;
        vfree(a);
        return R_OK;
    case S_BLOCK:
        return exec_block(g, s->body);
    case S_TRY: {
        int depth = g->depth;
        scope *loc = g->locals;
        r = exec_block(g, s->body);
        if (r != R_ERR) return r;
        g->depth = depth;
        g->locals = loc;
        gval msg = vtext(g->err + g->err_msg_at);
        g->err[0] = 0;
        g->err_line = 0;
        if (s->name) set_var(g, s->name, msg); else vfree(msg);
        return s->els ? exec_block(g, s->els) : R_OK;
    }
    }
    return err(g, s, "Something went wrong inside G+.", 0, 0);
}

static int exec_block(gp *g, node *s) {
    for (; s; s = s->next) {
        int r = exec(g, s);
        if (r) return r;
    }
    return R_OK;
}

gp *gp_new(const char *src, gp_host *h) {
    gp *g = gp_malloc(sizeof(gp));
    memset(g, 0, sizeof *g);
    g->h = h;
    g->rng = 0x9E3779B97F4A7C15ULL ^ (h->millis ? h->millis(h->u) * 2654435761ULL : 1);
    if (!g->rng) g->rng = 1;
    g->start_ms = h->millis ? h->millis(h->u) : 0;
    if (lex(g, src)) g->prog = program(g);
    for (int i = 0; i < g->ntok; i++) if (g->toks[i].t == T_STR) gp_mfree(g->toks[i].s);
    gp_mfree(g->toks);
    g->toks = NULL;
    return g;
}

const char *gp_error(gp *g) { return g->err[0] ? g->err : NULL; }
int gp_error_line(gp *g) { return g->err_line; }
void gp_stop(gp *g) { g->halted = true; }
bool gp_stopped(gp *g) { return g->halted || g->err[0]; }
bool gp_handles(gp *g, int ev) { return ev >= 0 && ev < GE_COUNT && g->on[ev]; }

int gp_run(gp *g) {
    if (g->err[0]) return 0;
    int r = exec_block(g, g->prog);
    if (r == R_STOP || r == R_SKIP) r = R_OK;
    return r == R_OK;
}

static const char *key_name(const char *k) { return k ? k : ""; }

int gp_event(gp *g, int ev, int x, int y, const char *key) {
    if (g->err[0] || g->halted || !gp_handles(g, ev)) return 0;
    func *f = g->on[ev];
    gval args[MAX_PARAMS];
    int na = 0;
    if (ev == GE_CLICK || ev == GE_DRAG) { args[na++] = vint(x); args[na++] = vint(y); }
    else if (ev == GE_KEY) args[na++] = vtext(key_name(key));
    while (na > f->np) vfree(args[--na]);
    while (na < f->np) args[na++] = NOTHING;
    gval out;
    int r = run_func(g, f, args, na, &out, f->line);
    vfree(out);
    return r == R_OK;
}

void gp_free(gp *g) {
    scope_free(&g->globals);
    vfree(g->ret);
    for (node *n = g->all, *nx; n; n = nx) {
        nx = n->all;
        if (n->str) vfree((gval){V_TEXT, 0, n->str});
        gp_mfree(n);
    }
    for (func *f = g->funcs, *nx; f; f = nx) { nx = f->next; gp_mfree(f); }
    for (int i = 0; i < GE_COUNT; i++) gp_mfree(g->on[i]);
    for (intern *i = g->names, *nx; i; i = nx) { nx = i->next; gp_mfree(i); }
    gp_mfree(g);
}
