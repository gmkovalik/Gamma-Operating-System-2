#include "jsint.h"

enum { R_CHAR = 1, R_ANY, R_CLASS, R_BOL, R_EOL, R_WORDB, R_NWORDB, R_GROUP, R_NCGROUP, R_ALT, R_QUANT, R_BACKREF, R_LOOK, R_EMPTY };
typedef struct { u32 lo, hi; } range_t;
typedef struct rnode {
    u8 type, neg, greedy, behind;
    struct rnode *next;
    u32 ch;
    range_t *r; int nr;
    int group;
    struct rnode *body;
    struct rnode **alts; int nalts;
    int min, max;
    int group_from, group_to;
} rnode;

struct rx {
    int refs;
    char flags[8];
    bool icase, global, multiline, dotall, sticky, unicode;
    int ngroups;
    char **names;
    rnode *root;
    u8 *mem; usize used, cap;
    u32 first;
    bool anchored;
};

typedef struct { js *J; rx_t *r; const char *s, *e; char *err; int errn; bool fail; } rcomp;
static void *ralloc(rcomp *c, usize n) {
    n = (n + 7) & ~(usize)7;
    rx_t *r = c->r;
    if (r->used + n > r->cap) {

        usize cap = n > 4096 ? n + 64 : 4096;
        u8 *blk = js_sysgrow(c->J, NULL, cap + sizeof(void *));
        *(void **)blk = r->mem;
        r->mem = blk;
        r->used = sizeof(void *);
        r->cap = cap + sizeof(void *);
    }
    void *p = r->mem + r->used;
    r->used += n;
    memset(p, 0, n);
    return p;
}
static void rerr(rcomp *c, const char *m) { if (!c->fail) { jsnprintf(c->err, c->errn, "%s", m); c->fail = true; } c->s = c->e; }
static rnode *rnew(rcomp *c, int t) { rnode *n = ralloc(c, sizeof(rnode)); n->type = (u8)t; return n; }

static void add_range(rcomp *c, rnode *n, u32 lo, u32 hi) {
    if (n->nr % 8 == 0) {
        range_t *nr = ralloc(c, (n->nr + 8) * sizeof(range_t));
        if (n->nr) memcpy(nr, n->r, n->nr * sizeof(range_t));
        n->r = nr;
    }
    n->r[n->nr].lo = lo;
    n->r[n->nr].hi = hi;
    n->nr++;
}
static const range_t SPACE[] = {{9, 13}, {32, 32}, {0xA0, 0xA0}, {0x1680, 0x1680}, {0x2000, 0x200A}, {0x2028, 0x2029}, {0x202F, 0x202F}, {0x205F, 0x205F}, {0x3000, 0x3000}, {0xFEFF, 0xFEFF}};
static const range_t WORD[] = {{'0', '9'}, {'A', 'Z'}, {'_', '_'}, {'a', 'z'}};
static const range_t DIGIT[] = {{'0', '9'}};
static void add_set(rcomp *c, rnode *n, const range_t *set, int k, bool neg) {
    if (!neg) { for (int i = 0; i < k; i++) add_range(c, n, set[i].lo, set[i].hi); return; }
    u32 lo = 0;
    for (int i = 0; i < k; i++) { if (set[i].lo > lo) add_range(c, n, lo, set[i].lo - 1); lo = set[i].hi + 1; }
    add_range(c, n, lo, 0x10FFFF);
}
static bool add_class_escape(rcomp *c, rnode *n, char e) {
    switch (e) {
    case 'd': add_set(c, n, DIGIT, 1, false); return true;
    case 'D': add_set(c, n, DIGIT, 1, true); return true;
    case 'w': add_set(c, n, WORD, 4, false); return true;
    case 'W': add_set(c, n, WORD, 4, true); return true;
    case 's': add_set(c, n, SPACE, 10, false); return true;
    case 'S': add_set(c, n, SPACE, 10, true); return true;
    }
    return false;
}
static int hexv(char c) { return c >= '0' && c <= '9' ? c - '0' : (c | 32) >= 'a' && (c | 32) <= 'f' ? (c | 32) - 'a' + 10 : -1; }

static u32 read_esc(rcomp *c, bool in_class) {
    if (c->s >= c->e) { rerr(c, "\\ at end of pattern"); return 0; }
    char e = *c->s++;
    switch (e) {
    case 'n': return '\n';
    case 'r': return '\r';
    case 't': return '\t';
    case 'v': return '\v';
    case 'f': return '\f';
    case '0': return 0;
    case 'b': return in_class ? 8 : 'b';
    case 'c': if (c->s < c->e && (((*c->s | 32) >= 'a' && (*c->s | 32) <= 'z'))) return (u32)(*c->s++ & 31); return '\\';
    case 'x':
        if (c->s + 2 <= c->e && hexv(c->s[0]) >= 0 && hexv(c->s[1]) >= 0) { u32 v = hexv(c->s[0]) * 16 + hexv(c->s[1]); c->s += 2; return v; }
        return 'x';
    case 'u':
        if (c->s < c->e && *c->s == '{') {
            const char *p = c->s + 1;
            u32 v = 0;
            while (p < c->e && hexv(*p) >= 0) v = v * 16 + hexv(*p++);
            if (p < c->e && *p == '}') { c->s = p + 1; return v; }
            return 'u';
        }
        if (c->s + 4 <= c->e && hexv(c->s[0]) >= 0 && hexv(c->s[1]) >= 0 && hexv(c->s[2]) >= 0 && hexv(c->s[3]) >= 0) {
            u32 v = 0;
            for (int i = 0; i < 4; i++) v = v * 16 + hexv(c->s[i]);
            c->s += 4;
            if (v >= 0xD800 && v < 0xDC00 && c->s + 6 <= c->e && c->s[0] == '\\' && c->s[1] == 'u') {
                u32 lo = 0;
                bool ok = true;
                for (int i = 0; i < 4; i++) { int h = hexv(c->s[2 + i]); if (h < 0) ok = false; lo = lo * 16 + (h < 0 ? 0 : h); }
                if (ok && lo >= 0xDC00 && lo < 0xE000) { c->s += 6; v = 0x10000 + ((v - 0xD800) << 10) + (lo - 0xDC00); }
            }
            return v;
        }
        return 'u';
    }
    if ((u8)e >= 0x80) { int used; u32 cp = js_utf8_dec(c->s - 1, (int)(c->e - c->s + 1), &used); c->s += used - 1; return cp; }
    return (u8)e;
}
static u32 read_char(rcomp *c) {
    int used;
    u32 cp = js_utf8_dec(c->s, (int)(c->e - c->s), &used);
    c->s += used;
    return cp;
}

static rnode *parse_alt(rcomp *c);

static rnode *parse_class(rcomp *c) {
    rnode *n = rnew(c, R_CLASS);
    if (c->s < c->e && *c->s == '^') { n->neg = 1; c->s++; }
    bool first = true;
    while (c->s < c->e && (*c->s != ']' || (first && 0))) {
        first = false;
        u32 lo;
        if (*c->s == '\\') {
            c->s++;
            if (c->s < c->e && add_class_escape(c, n, *c->s)) { c->s++; continue; }
            lo = read_esc(c, true);
        } else lo = read_char(c);
        u32 hi = lo;
        if (c->s + 1 < c->e && *c->s == '-' && c->s[1] != ']') {
            c->s++;
            if (*c->s == '\\') {
                c->s++;
                if (c->s < c->e && add_class_escape(c, n, *c->s)) { c->s++; add_range(c, n, lo, lo); add_range(c, n, '-', '-'); continue; }
                hi = read_esc(c, true);
            } else hi = read_char(c);
            if (hi < lo) { rerr(c, "range out of order in character class"); return n; }
        }
        add_range(c, n, lo, hi);
    }
    if (c->s >= c->e) { rerr(c, "missing ] in pattern"); return n; }
    c->s++;
    return n;
}

static int add_group(rcomp *c) {
    rx_t *r = c->r;
    r->names = js_sysgrow(c->J, r->names, (r->ngroups + 2) * sizeof(char *));
    r->names[++r->ngroups] = NULL;
    return r->ngroups;
}

static rnode *parse_atom(rcomp *c) {
    char ch = *c->s;
    rnode *n;
    switch (ch) {
    case '^': c->s++; return rnew(c, R_BOL);
    case '$': c->s++; return rnew(c, R_EOL);
    case '.': c->s++; return rnew(c, R_ANY);
    case '[': c->s++; return parse_class(c);
    case '(': {
        c->s++;
        if (c->s + 1 < c->e && c->s[0] == '?') {
            char k = c->s[1];
            if (k == ':') { c->s += 2; n = rnew(c, R_NCGROUP); n->body = parse_alt(c); }
            else if (k == '=' || k == '!') { c->s += 2; n = rnew(c, R_LOOK); n->neg = k == '!'; n->body = parse_alt(c); }
            else if (k == '<' && c->s + 2 < c->e && (c->s[2] == '=' || c->s[2] == '!')) { n = rnew(c, R_LOOK); n->behind = 1; n->neg = c->s[2] == '!'; c->s += 3; n->body = parse_alt(c); }
            else if (k == '<') {
                c->s += 2;
                const char *nm = c->s;
                while (c->s < c->e && *c->s != '>') c->s++;
                int len = (int)(c->s - nm);
                c->s++;
                n = rnew(c, R_GROUP);
                n->group = add_group(c);
                char *name = js_sysgrow(c->J, NULL, len + 1);
                memcpy(name, nm, len);
                name[len] = 0;
                c->r->names[n->group] = name;
                n->body = parse_alt(c);
            } else { rerr(c, "invalid group"); return rnew(c, R_EMPTY); }
        } else {
            n = rnew(c, R_GROUP);
            n->group = add_group(c);
            n->body = parse_alt(c);
        }
        if (c->s >= c->e || *c->s != ')') { rerr(c, "missing ) in pattern"); return n; }
        c->s++;
        return n;
    }
    case '\\': {
        c->s++;
        if (c->s >= c->e) { rerr(c, "\\ at end of pattern"); return rnew(c, R_EMPTY); }
        char e = *c->s;
        if (e == 'b' || e == 'B') { c->s++; return rnew(c, e == 'b' ? R_WORDB : R_NWORDB); }
        if (e == 'd' || e == 'D' || e == 'w' || e == 'W' || e == 's' || e == 'S') { c->s++; n = rnew(c, R_CLASS); add_class_escape(c, n, e); return n; }
        if (e >= '1' && e <= '9') {
            int v = 0;
            while (c->s < c->e && *c->s >= '0' && *c->s <= '9') v = v * 10 + (*c->s++ - '0');
            n = rnew(c, R_BACKREF);
            n->group = v;
            return n;
        }
        if (e == 'k' && c->s + 1 < c->e && c->s[1] == '<') {
            const char *nm = c->s + 2, *p = nm;
            while (p < c->e && *p != '>') p++;
            n = rnew(c, R_BACKREF);
            n->group = -1;
            n->ch = 0;

            char *name = ralloc(c, (p - nm) + 1);
            memcpy(name, nm, p - nm);
            n->r = (range_t *)name;
            c->s = p < c->e ? p + 1 : p;
            return n;
        }
        n = rnew(c, R_CHAR);
        n->ch = read_esc(c, false);
        return n;
    }
    }
    n = rnew(c, R_CHAR);
    n->ch = read_char(c);
    return n;
}

static bool parse_quant(rcomp *c, int *mn, int *mx) {
    char ch = *c->s;
    if (ch == '*') { *mn = 0; *mx = 0x7FFFFFFF; c->s++; return true; }
    if (ch == '+') { *mn = 1; *mx = 0x7FFFFFFF; c->s++; return true; }
    if (ch == '?') { *mn = 0; *mx = 1; c->s++; return true; }
    if (ch == '{') {
        const char *p = c->s + 1;
        if (p >= c->e || *p < '0' || *p > '9') return false;
        int a = 0, b;
        while (p < c->e && *p >= '0' && *p <= '9') a = a * 10 + (*p++ - '0');
        b = a;
        if (p < c->e && *p == ',') {
            p++;
            if (p < c->e && *p >= '0' && *p <= '9') { b = 0; while (p < c->e && *p >= '0' && *p <= '9') b = b * 10 + (*p++ - '0'); }
            else b = 0x7FFFFFFF;
        }
        if (p >= c->e || *p != '}') return false;
        c->s = p + 1;
        *mn = a;
        *mx = b;
        return true;
    }
    return false;
}

static rnode *parse_seq(rcomp *c) {
    rnode *head = NULL, **tail = &head;
    while (c->s < c->e && *c->s != '|' && *c->s != ')') {
        int groups_before = c->r->ngroups;
        rnode *a = parse_atom(c);
        int mn, mx;
        if (c->s < c->e && a->type != R_BOL && a->type != R_EOL && parse_quant(c, &mn, &mx)) {
            rnode *q = rnew(c, R_QUANT);
            q->body = a;
            q->min = mn;
            q->max = mx;
            q->group_from = groups_before + 1;
            q->group_to = c->r->ngroups;
            q->greedy = 1;
            if (c->s < c->e && *c->s == '?') { q->greedy = 0; c->s++; }
            a = q;
        }
        *tail = a;
        tail = &a->next;
    }
    if (!head) head = rnew(c, R_EMPTY);
    return head;
}

static rnode *parse_alt(rcomp *c) {
    rnode *first = parse_seq(c);
    if (c->s >= c->e || *c->s != '|') return first;
    rnode *alt = rnew(c, R_ALT);
    rnode *list[256];
    int n = 0;
    list[n++] = first;
    while (c->s < c->e && *c->s == '|') { c->s++; if (n < 256) list[n++] = parse_seq(c); }
    alt->alts = ralloc(c, n * sizeof(rnode *));
    memcpy(alt->alts, list, n * sizeof(rnode *));
    alt->nalts = n;
    return alt;
}

static void resolve_names(rx_t *r, rnode *n) {
    for (; n; n = n->next) {
        if (n->type == R_BACKREF && n->group < 0) {
            const char *name = (const char *)n->r;
            n->group = 0;
            for (int i = 1; i <= r->ngroups; i++) if (r->names[i] && !strcmp(r->names[i], name)) n->group = i;
        }
        if (n->body) resolve_names(r, n->body);
        for (int i = 0; i < n->nalts; i++) resolve_names(r, n->alts[i]);
    }
}

rx_t *rx_compile(js *J, const char *src, int n, const char *flags, char *err, int errn) {
    rx_t *volatile made = js_sysgrow(J, NULL, sizeof(rx_t));
    rx_t *r = made;
    memset(r, 0, sizeof *r);
    r->refs = 1;
    int k = 0;
    for (const char *f = flags; *f && k < 7; f++) {
        if (strchr(r->flags, *f) || !strchr("dgimsuyv", *f)) { jsnprintf(err, errn, "invalid regular expression flags '%s'", flags); rx_free(r); return NULL; }
        r->flags[k++] = *f;
        if (*f == 'i') r->icase = true;
        if (*f == 'g') r->global = true;
        if (*f == 'm') r->multiline = true;
        if (*f == 's') r->dotall = true;
        if (*f == 'y') r->sticky = true;
        if (*f == 'u' || *f == 'v') r->unicode = true;
    }
    jtry guard;
    js_try_push(J, &guard);
    if (js_setjmp(&guard.buf)) { js_try_pop(J, &guard); rx_free(made); js_throwv(J, J->exc); }
    r->names = js_sysgrow(J, NULL, sizeof(char *));
    r->names[0] = NULL;
    rcomp c = {J, r, src, src + n, err, errn, false};
    r->root = parse_alt(&c);
    if (!c.fail && c.s < c.e) rerr(&c, "unmatched ) in pattern");
    js_try_pop(J, &guard);
    if (c.fail) { rx_free(r); return NULL; }
    resolve_names(r, r->root);
    if (r->root->type == R_CHAR && !r->icase) r->first = r->root->ch;
    if (r->root->type == R_BOL && !r->multiline) r->anchored = true;
    return r;
}

void rx_free(rx_t *r) {
    if (!r || --r->refs > 0) return;
    for (u8 *b = r->mem; b;) { u8 *n = *(u8 **)b; jfree(b); b = n; }
    if (r->names) for (int i = 0; i <= r->ngroups; i++) jfree(r->names[i]);
    jfree(r->names);
    jfree(r);
}

#define MAX_STEPS 5000000u

typedef struct kont { int kind; rnode *n; struct kont *up; int count, start; } kont;
enum { K_SEQ, K_GROUP, K_LOOP, K_LOOKEND };
typedef struct {
    rx_t *r;
    const char *s;
    int len;
    int *caps;
    int end;
    int look_target;
    u8 *stack_limit;
    bool aborted;
    u32 steps;
} mctx;

static u32 fold(u32 c) {
    if (c >= 'A' && c <= 'Z') return c + 32;
    if (c >= 0xC0 && c <= 0xDE && c != 0xD7) return c + 32;
    if (c >= 0x391 && c <= 0x3A9) return c + 32;
    if (c >= 0x410 && c <= 0x42F) return c + 32;
    if (c >= 0x400 && c <= 0x40F) return c + 80;
    return c;
}
static bool in_class(rnode *n, u32 cp, bool icase) {
    bool hit = false;
    for (int i = 0; i < n->nr && !hit; i++) if (cp >= n->r[i].lo && cp <= n->r[i].hi) hit = true;
    if (!hit && icase) {
        u32 f = fold(cp);
        u32 up = (cp >= 'a' && cp <= 'z') ? cp - 32 : (cp >= 0xE0 && cp <= 0xFE && cp != 0xF7) ? cp - 32 : cp;
        for (int i = 0; i < n->nr && !hit; i++) {
            if ((f >= n->r[i].lo && f <= n->r[i].hi) || (up >= n->r[i].lo && up <= n->r[i].hi)) hit = true;
        }
    }
    return hit != (n->neg != 0);
}
static bool is_word(const char *s, int len, int pos) {
    if (pos < 0 || pos >= len) return false;
    char c = s[pos];
    return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_';
}
static int prev_pos(const char *s, int pos) { pos--; while (pos > 0 && ((u8)s[pos] & 0xC0) == 0x80) pos--; return pos; }

static int match_one(mctx *m, rnode *n, int pos) {
    if (pos >= m->len) return -1;
    int used;
    u32 cp = js_utf8_dec(m->s + pos, m->len - pos, &used);
    switch (n->type) {
    case R_CHAR:
        if (cp == n->ch || (m->r->icase && fold(cp) == fold(n->ch))) return pos + used;
        return -1;
    case R_ANY:
        if (!m->r->dotall && (cp == '\n' || cp == '\r' || cp == 0x2028 || cp == 0x2029)) return -1;
        return pos + used;
    case R_CLASS:
        return in_class(n, cp, m->r->icase) ? pos + used : -1;
    }
    return -1;
}
static bool simple(rnode *n) { return (n->type == R_CHAR || n->type == R_ANY || n->type == R_CLASS) && !n->next; }

static bool match(mctx *m, rnode *n, int pos, kont *k);

static bool match_body(mctx *m, rnode *q, int pos, int count, kont *after) {
    kont again = {K_LOOP, q, after, count, pos};
    int slots = (q->group_to - q->group_from + 1) * 2, *caps = m->caps + q->group_from * 2;
    if (slots <= 0) return match(m, q->body, pos, &again);
    int saved[slots];
    memcpy(saved, caps, sizeof saved);
    for (int i = 0; i < slots; i++) caps[i] = -1;
    if (match(m, q->body, pos, &again)) return true;
    memcpy(caps, saved, sizeof saved);
    return false;
}
static bool loop_step(mctx *m, rnode *q, int pos, int count, kont *after) {
    if (q->greedy) {
        if (count < q->max) {
            if (match_body(m, q, pos, count, after)) return true;
            if (m->aborted) return false;
        }
        if (count >= q->min) return match(m, NULL, pos, after);
        return false;
    }
    if (count >= q->min && match(m, NULL, pos, after)) return true;
    if (m->aborted) return false;
    return count < q->max && match_body(m, q, pos, count, after);
}

static bool match(mctx *m, rnode *n, int pos, kont *k) {
    u8 here;
    if (&here < m->stack_limit || ++m->steps > MAX_STEPS) { m->aborted = true; return false; }
    for (;;) {
        if (!n) {
            if (!k) { m->end = pos; return true; }
            switch (k->kind) {
            case K_SEQ: n = k->n; k = k->up; continue;
            case K_GROUP: {
                int g = k->n->group;
                int os = m->caps[2 * g], oe = m->caps[2 * g + 1];
                m->caps[2 * g] = k->start;
                m->caps[2 * g + 1] = pos;
                if (match(m, k->n->next, pos, k->up)) return true;
                m->caps[2 * g] = os;
                m->caps[2 * g + 1] = oe;
                return false;
            }
            case K_LOOP: {
                rnode *q = k->n;
                int count = k->count + 1;
                if (pos == k->start && count > q->min) return false;
                return loop_step(m, q, pos, count, k->up);
            }
            case K_LOOKEND:
                if (m->look_target >= 0 && pos != m->look_target) return false;
                m->end = pos;
                return true;
            }
        }
        switch (n->type) {
        case R_EMPTY: n = n->next; continue;
        case R_CHAR: case R_ANY: case R_CLASS:
            pos = match_one(m, n, pos);
            if (pos < 0) return false;
            n = n->next;
            continue;
        case R_BOL:
            if (pos == 0 || (m->r->multiline && (m->s[pos - 1] == '\n' || m->s[pos - 1] == '\r'))) { n = n->next; continue; }
            return false;
        case R_EOL:
            if (pos == m->len || (m->r->multiline && (m->s[pos] == '\n' || m->s[pos] == '\r'))) { n = n->next; continue; }
            return false;
        case R_WORDB: case R_NWORDB: {
            bool a = is_word(m->s, m->len, pos - 1), b = is_word(m->s, m->len, pos);
            if ((a != b) == (n->type == R_WORDB)) { n = n->next; continue; }
            return false;
        }
        case R_GROUP: {
            kont kk = {K_GROUP, n, k, 0, pos};
            return match(m, n->body, pos, &kk);
        }
        case R_NCGROUP: {
            kont kk = {K_SEQ, n->next, k, 0, 0};
            return match(m, n->body, pos, &kk);
        }
        case R_ALT: {
            kont kk = {K_SEQ, n->next, k, 0, 0};
            for (int i = 0; i < n->nalts; i++) {
                if (match(m, n->alts[i], pos, &kk)) return true;
                if (m->aborted) return false;
            }
            return false;
        }
        case R_QUANT: {
            kont after = {K_SEQ, n->next, k, 0, 0};
            if (simple(n->body)) {

                int ps[64];
                int *pp = ps, cap = 64, cnt = 0;
                pp[0] = pos;
                int p = pos;
                int lim = n->greedy ? n->max : n->min;
                while (cnt < lim) {
                    int np = match_one(m, n->body, p);
                    if (np < 0) break;
                    cnt++;
                    if (cnt >= cap) {
                        int nc = cap * 2;
                        int *q = jmalloc(nc * sizeof(int));
                        if (!q) { if (pp != ps) jfree(pp); m->aborted = true; return false; }
                        memcpy(q, pp, cap * sizeof(int));
                        if (pp != ps) jfree(pp);
                        pp = q;
                        cap = nc;
                    }
                    pp[cnt] = p = np;
                }
                bool ok = false;
                if (n->greedy) {
                    for (int i = cnt; i >= n->min; i--) {
                        if (match(m, NULL, pp[i], &after)) { ok = true; break; }
                        if (m->aborted) break;
                    }
                } else if (cnt >= n->min) {
                    int i = cnt;
                    p = pp[i];
                    for (;;) {
                        if (match(m, NULL, p, &after)) { ok = true; break; }
                        if (m->aborted || i >= n->max) break;
                        int np = match_one(m, n->body, p);
                        if (np < 0) break;
                        p = np;
                        i++;
                    }
                }
                if (pp != ps) jfree(pp);
                return ok;
            }
            return loop_step(m, n, pos, 0, &after);
        }
        case R_BACKREF: {
            int g = n->group;
            if (g < 1 || g > m->r->ngroups || m->caps[2 * g] < 0) { n = n->next; continue; }
            int a = m->caps[2 * g], b = m->caps[2 * g + 1], l = b - a;
            if (pos + l > m->len) return false;
            if (m->r->icase) { for (int i = 0; i < l; i++) if (fold((u8)m->s[a + i]) != fold((u8)m->s[pos + i])) return false; }
            else if (memcmp(m->s + a, m->s + pos, l)) return false;
            pos += l;
            n = n->next;
            continue;
        }
        case R_LOOK: {
            int saved[2 * 32];
            int ng = m->r->ngroups < 31 ? m->r->ngroups : 31;
            memcpy(saved, m->caps, 2 * (ng + 1) * sizeof(int));
            int st = m->look_target, se = m->end;
            kont end = {K_LOOKEND, NULL, NULL, 0, 0};
            bool ok = false;
            if (!n->behind) {
                m->look_target = -1;
                ok = match(m, n->body, pos, &end);
            } else {
                m->look_target = pos;
                for (int s = pos; s >= 0 && !ok; s = s ? prev_pos(m->s, s) : -1) {
                    ok = match(m, n->body, s, &end);
                    if (!s) break;
                }
            }
            m->look_target = st;
            m->end = se;
            if (m->aborted) return false;
            if (n->neg) memcpy(m->caps, saved, 2 * (ng + 1) * sizeof(int));
            if (ok == (n->neg != 0)) return false;
            n = n->next;
            continue;
        }
        }
        return false;
    }
}

int rx_exec(rx_t *r, const char *s, int len, int start, int *caps) {
    mctx m = {r, s, len, caps, 0, -1, js_stack_lo ? js_stack_lo + 24 * 1024 : NULL, false, 0};
    int ng = r->ngroups;
    for (int pos = start; pos <= len;) {
        if (r->first && !r->sticky) {
            const char *p = memchr(s + pos, (int)(r->first < 0x80 ? r->first : (u8)0), len - pos);
            if (r->first < 0x80) { if (!p) return -1; pos = (int)(p - s); }
        }
        for (int i = 0; i < 2 * (ng + 1); i++) caps[i] = -1;
        if (match(&m, r->root, pos, NULL)) {
            caps[0] = pos;
            caps[1] = m.end;
            return pos;
        }
        if (m.aborted) return RX_TOO_COMPLEX;
        if (r->sticky || r->anchored || pos >= len) return -1;
        pos++;
        while (pos < len && ((u8)s[pos] & 0xC0) == 0x80) pos++;
    }
    return -1;
}

static struct { char *src; char flags[8]; rx_t *r; } cache[64];
static int cache_next;

static rx_t *compile_cached(js *J, jsstr *src, const char *flags) {
    for (int i = 0; i < 64; i++)
        if (cache[i].r && !strcmp(cache[i].flags, flags) && !strcmp(cache[i].src, src->s)) { cache[i].r->refs++; return cache[i].r; }
    char err[200];
    rx_t *r = rx_compile(J, src->s, src->len, flags, err, sizeof err);
    if (!r) js_throwf(J, E_SYNTAX, "invalid regular expression /%s/: %s", src->s, err);
    int i = cache_next++ & 63;
    char *text = jmalloc(src->len + 1);
    if (!text) return r;
    if (cache[i].r) { rx_free(cache[i].r); jfree(cache[i].src); }
    memcpy(text, src->s, src->len + 1);
    cache[i].src = text;
    memcpy(cache[i].flags, flags, strlen(flags) + 1);
    cache[i].r = r;
    r->refs++;
    return r;
}

static int run_pattern(js *J, rx_t *r, jsstr *s, int start, int *caps, int *borrowed) {
    int at = rx_exec(r, s->s, s->len, start, caps);
    if (at != RX_TOO_COMPLEX) return at;
    if (caps != borrowed) jfree(caps);
    js_throwf(J, E_RANGE, "the regular expression is too complex for this text");
}

jsv js_regexp_make(js *J, jsstr *src, jsstr *flags) {
    rx_t *r = compile_cached(J, src, flags ? flags->s : "");
    jsobj *o = js_mkobj(J, O_REGEXP, J->RegExpProto);
    o->rx = r;
    o->prim = V_STR(src);
    js_defprop(J, o, J->s_lastIndex, V_NUM(0), P_HIDDEN);
    return V_OBJ(o);
}

static rx_t *this_rx(js *J, jsv t) {
    if (t.t != JS_OBJ || t.u.o->kind != O_REGEXP) js_throwf(J, E_TYPE, "this is not a RegExp");
    return t.u.o->rx;
}

static jsv rx_run(js *J, jsv re, jsstr *s, bool update_last) {
    rx_t *r = this_rx(J, re);
    int start = 0;
    bool useli = r->global || r->sticky;
    if (useli) {
        double li = js_tonumber(J, js_getp(J, re, J->s_lastIndex));
        if (li > js_ulen(s)) { js_setp(J, re, J->s_lastIndex, V_NUM(0)); return JSV_NULL; }
        start = js_uoff(s, li < 0 ? 0 : (int)li);
    }
    int caps[2 * 100];
    int ng = r->ngroups < 99 ? r->ngroups : 99;
    int *cp = caps;
    if (r->ngroups >= 99) cp = js_sysgrow(J, NULL, 2 * (r->ngroups + 1) * sizeof(int));
    int at = run_pattern(J, r, s, start, cp, caps);
    if (at < 0) {
        if (cp != caps) jfree(cp);
        if (useli && update_last) js_setp(J, re, J->s_lastIndex, V_NUM(0));
        return JSV_NULL;
    }
    if (useli && update_last) js_setp(J, re, J->s_lastIndex, V_NUM(js_uidx(s, cp[1])));
    jsobj *a = js_mkarray(J, 0);
    jsobj *volatile keep = a;
    for (int i = 0; i <= r->ngroups; i++) {
        if (cp[2 * i] < 0) js_array_push(J, a, JSV_UNDEF);
        else js_array_push(J, a, V_STR(js_mkstr(J, s->s + cp[2 * i], cp[2 * i + 1] - cp[2 * i])));
    }
    js_defprop(J, a, J->s_index, V_NUM(js_uidx(s, cp[0])), 0);
    js_defprop(J, a, J->s_input, V_STR(s), 0);
    jsv groups = JSV_UNDEF;
    for (int i = 1; i <= r->ngroups; i++) if (r->names[i]) {
        if (groups.t == JS_UNDEF) groups = V_OBJ(js_mkobj(J, O_PLAIN, J->ObjectProto));
        js_defprop(J, groups.u.o, js_istr(J, r->names[i]), a->items[i], 0);
    }
    js_defprop(J, a, J->s_groups, groups, 0);
    if (cp != caps) jfree(cp);
    (void)ng; (void)keep;
    return V_OBJ(a);
}

static jsv re_ctor(js *J, jsv t, int argc, jsv *argv) {
    (void)t;
    jsv p = ARG(argc, argv, 0), f = ARG(argc, argv, 1);
    jsstr *src, *flags;
    if (p.t == JS_OBJ && p.u.o->kind == O_REGEXP) {
        if (J->newtarget.t == JS_UNDEF && f.t == JS_UNDEF) return p;
        src = p.u.o->prim.u.s;
        flags = f.t == JS_UNDEF ? js_istr(J, p.u.o->rx->flags) : js_tostring(J, f);
    } else {
        src = p.t == JS_UNDEF ? js_istr(J, "(?:)") : js_tostring(J, p);
        flags = f.t == JS_UNDEF ? J->s_empty : js_tostring(J, f);
    }
    jsv re = js_regexp_make(J, src, flags);
    js_newtarget_proto(J, J->RegExpProto, &re.u.o->proto);
    return re;
}
static jsv re_exec(js *J, jsv t, int argc, jsv *argv) { return rx_run(J, t, js_tostring(J, ARG(argc, argv, 0)), true); }
static jsv re_test(js *J, jsv t, int argc, jsv *argv) {
    jsstr *s = js_tostring(J, ARG(argc, argv, 0));
    rx_t *r = this_rx(J, t);
    if (!r->global && !r->sticky) {
        int caps[2 * 100];
        int *cp = r->ngroups >= 99 ? js_sysgrow(J, NULL, 2 * (r->ngroups + 1) * sizeof(int)) : caps;
        int at = run_pattern(J, r, s, 0, cp, caps);
        if (cp != caps) jfree(cp);
        return V_BOOL(at >= 0);
    }
    return V_BOOL(rx_run(J, t, s, true).t != JS_NULL);
}
static jsv re_tostring(js *J, jsv t, int argc, jsv *argv) {
    (void)argc; (void)argv;
    jsv src = js_getp(J, t, js_istr(J, "source")), fl = js_getp(J, t, js_istr(J, "flags"));
    jsstr *a = js_tostring(J, src), *b = js_tostring(J, fl);
    sbuf o = {0, 0, 0, J};
    sb_putc(&o, '/');
    sb_put(&o, a->s, a->len);
    sb_putc(&o, '/');
    sb_put(&o, b->s, b->len);
    return V_STR(sb_done(&o));
}
static jsv re_source(js *J, jsv t, int argc, jsv *argv) {
    (void)argc; (void)argv;
    if (t.t == JS_OBJ && t.u.o == J->RegExpProto) return V_STR(js_istr(J, "(?:)"));
    this_rx(J, t);
    jsstr *s = t.u.o->prim.u.s;
    if (!s->len) return V_STR(js_istr(J, "(?:)"));
    return V_STR(s);
}
static jsv re_flags(js *J, jsv t, int argc, jsv *argv) {
    (void)argc; (void)argv;
    if (t.t == JS_OBJ && t.u.o == J->RegExpProto) return V_STR(J->s_empty);
    rx_t *r = this_rx(J, t);
    char f[9];
    int k = 0;
    const char *order = "dgimsuvy";
    for (const char *o = order; *o; o++) if (strchr(r->flags, *o)) f[k++] = *o;
    f[k] = 0;
    return V_STR(js_istr(J, f));
}
static jsv re_flag(js *J, jsv t, int argc, jsv *argv) {
    (void)argc; (void)argv;
    if (t.t == JS_OBJ && t.u.o == J->RegExpProto) return JSV_UNDEF;
    rx_t *r = this_rx(J, t);
    return V_BOOL(strchr(r->flags, (int)J->callee_data.u.n) != NULL);
}

static bool is_re(jsv v) { return v.t == JS_OBJ && v.u.o->kind == O_REGEXP; }

static void expand_replacement(js *J, sbuf *o, jsstr *rep, jsstr *s, int ms, int me, jsobj *m, jsv groups) {
    const char *p = rep->s, *e = p + rep->len;
    int ncap = m ? m->len - 1 : 0;
    while (p < e) {
        if (*p != '$' || p + 1 >= e) { sb_putc(o, *p++); continue; }
        char c = p[1];
        if (c == '$') { sb_putc(o, '$'); p += 2; }
        else if (c == '&') { sb_put(o, s->s + ms, me - ms); p += 2; }
        else if (c == '`') { sb_put(o, s->s, ms); p += 2; }
        else if (c == '\'') { sb_put(o, s->s + me, s->len - me); p += 2; }
        else if (c >= '0' && c <= '9') {
            int g = c - '0', used = 2;
            if (p + 2 < e && p[2] >= '0' && p[2] <= '9' && g * 10 + (p[2] - '0') <= ncap) { g = g * 10 + (p[2] - '0'); used = 3; }
            if (g >= 1 && g <= ncap) {
                jsv v = m->items[g];
                if (v.t == JS_STR) sb_put(o, v.u.s->s, v.u.s->len);
                p += used;
            } else { sb_putc(o, '$'); p++; }
        } else if (c == '<' && groups.t == JS_OBJ) {
            const char *q = p + 2;
            while (q < e && *q != '>') q++;
            if (q >= e) { sb_putc(o, '$'); p++; continue; }
            jsv v = js_getp(J, groups, js_intern(J, p + 2, (int)(q - p - 2)));
            if (v.t != JS_UNDEF) { jsstr *vs = js_tostring(J, v); sb_put(o, vs->s, vs->len); }
            p = q + 1;
        } else { sb_putc(o, '$'); p++; }
    }
}

jsv js_str_replace(js *J, jsstr *s, jsv pat, jsv rep, bool all) {
    bool fn = IS_CALLABLE(rep);
    jsstr *reps = fn ? NULL : js_tostring(J, rep);
    sbuf o = {0, 0, 0, J};
    jtry tr;
    js_try_push(J, &tr);
    if (js_setjmp(&tr.buf)) { js_try_pop(J, &tr); sb_free(&o); js_throwv(J, J->exc); }
    if (is_re(pat)) {
        rx_t *r = pat.u.o->rx;
        bool global = r->global;
        if (all && !global) js_throwf(J, E_TYPE, "replaceAll needs a global (g) regular expression");
        if (global) js_setp(J, pat, J->s_lastIndex, V_NUM(0));
        int last = 0;
        for (;;) {
            jsv m = rx_run(J, pat, s, true);
            if (m.t == JS_NULL) break;
            jsobj *mo = m.u.o;
            int ms = js_uoff(s, (int)js_tonumber(J, js_getp(J, m, J->s_index)));
            jsstr *whole = mo->items[0].u.s;
            int me = ms + whole->len;
            sb_put(&o, s->s + last, ms - last);
            jsv groups = js_getp(J, m, J->s_groups);
            if (fn) {
                jsv args[104];
                int n = 0;
                for (int i = 0; i < mo->len && n < 100; i++) args[n++] = mo->items[i];
                args[n++] = V_NUM(js_uidx(s, ms));
                args[n++] = V_STR(s);
                if (groups.t == JS_OBJ) args[n++] = groups;
                jsstr *rs = js_tostring(J, js_callv(J, rep, JSV_UNDEF, n, args));
                sb_put(&o, rs->s, rs->len);
            } else expand_replacement(J, &o, reps, s, ms, me, mo, groups);
            last = me;
            if (!global) break;
            if (me == ms) {
                double li = js_tonumber(J, js_getp(J, pat, J->s_lastIndex));
                js_setp(J, pat, J->s_lastIndex, V_NUM(li + 1));
            }
        }
        sb_put(&o, s->s + last, s->len - last);
    } else {
        jsstr *p = js_tostring(J, pat);
        int last = 0, pos = 0;
        bool any = false;
        while (pos <= s->len) {
            int at = -1;
            if (p->len == 0) at = pos;
            else { const char *f = s->len - pos >= p->len ? strstr(s->s + pos, p->s) : NULL; if (f) at = (int)(f - s->s); }
            if (at < 0) break;
            any = true;
            sb_put(&o, s->s + last, at - last);
            if (fn) {
                jsv args[3] = {V_STR(p), V_NUM(js_uidx(s, at)), V_STR(s)};
                jsstr *rs = js_tostring(J, js_callv(J, rep, JSV_UNDEF, 3, args));
                sb_put(&o, rs->s, rs->len);
            } else expand_replacement(J, &o, reps, s, at, at + p->len, NULL, JSV_UNDEF);
            last = at + p->len;
            if (!all) break;
            if (p->len == 0) {
                if (at < s->len) { int u; js_utf8_dec(s->s + at, s->len - at, &u); sb_put(&o, s->s + at, u); last = at + u; pos = at + u; }
                else break;
            } else pos = last;
        }
        (void)any;
        sb_put(&o, s->s + last, s->len - last);
    }
    js_try_pop(J, &tr);
    return V_STR(sb_done(&o));
}

jsv js_str_split(js *J, jsstr *s, jsv sep, u32 limit) {
    jsobj *a = js_mkarray(J, 0);
    jsobj *volatile keep = a;
    if (limit == 0) return V_OBJ(a);
    if (sep.t == JS_UNDEF) { js_array_push(J, a, V_STR(s)); return V_OBJ(a); }
    if (is_re(sep)) {
        rx_t *r = sep.u.o->rx;
        if (!s->len) {
            int caps[200];
            int *cp = r->ngroups >= 99 ? js_sysgrow(J, NULL, 2 * (r->ngroups + 1) * sizeof(int)) : caps;
            int at = run_pattern(J, r, s, 0, cp, caps);
            if (cp != caps) jfree(cp);
            if (at < 0) js_array_push(J, a, V_STR(s));
            return V_OBJ(a);
        }
        int *cp = js_sysgrow(J, NULL, 2 * (r->ngroups + 1) * sizeof(int));
        int p = 0, q = 0;
        while (q < s->len) {
            int at = run_pattern(J, r, s, q, cp, NULL);
            if (at < 0 && !r->sticky) break;
            int e = cp[1];
            if (at < 0 || (e == at && at == q)) {
                int u;
                js_utf8_dec(s->s + q, s->len - q, &u);
                q += u;
                continue;
            }
            if (e == at && at >= s->len) break;
            js_array_push(J, a, V_STR(js_mkstr(J, s->s + p, at - p)));
            if ((u32)a->len >= limit) { jfree(cp); return V_OBJ(a); }
            for (int g = 1; g <= r->ngroups; g++) {
                js_array_push(J, a, cp[2 * g] < 0 ? JSV_UNDEF : V_STR(js_mkstr(J, s->s + cp[2 * g], cp[2 * g + 1] - cp[2 * g])));
                if ((u32)a->len >= limit) { jfree(cp); return V_OBJ(a); }
            }
            p = e;
            q = e == at ? e + 1 : e;
        }

        jfree(cp);
        js_array_push(J, a, V_STR(js_mkstr(J, s->s + p, s->len - p)));
        return V_OBJ(a);
    }
    jsstr *d = js_tostring(J, sep);
    if (!d->len) {
        int ul = js_ulen(s);
        for (int i = 0; i < ul && (u32)a->len < limit; i++) js_array_push(J, a, V_STR(js_usub(J, s, i, i + 1)));
        return V_OBJ(a);
    }
    int p = 0;
    for (;;) {
        const char *f = s->len - p >= d->len ? strstr(s->s + p, d->s) : NULL;
        if (!f) break;
        int at = (int)(f - s->s);
        js_array_push(J, a, V_STR(js_mkstr(J, s->s + p, at - p)));
        if ((u32)a->len >= limit) return V_OBJ(a);
        p = at + d->len;
    }
    js_array_push(J, a, V_STR(js_mkstr(J, s->s + p, s->len - p)));
    (void)keep;
    return V_OBJ(a);
}

jsv js_str_match(js *J, jsstr *s, jsv pat, bool all) {
    jsv re = pat;
    if (!is_re(pat)) {
        jsstr *src = pat.t == JS_UNDEF ? J->s_empty : js_tostring(J, pat);
        re = js_regexp_make(J, src, all ? js_istr(J, "g") : J->s_empty);
    }
    rx_t *r = re.u.o->rx;
    if (all) {
        if (!r->global) js_throwf(J, E_TYPE, "matchAll needs a global (g) regular expression");

        jsobj *list = js_mkarray(J, 0);
        jsobj *volatile keep = list;
        jsobj *copy = js_regexp_make(J, re.u.o->prim.u.s, js_istr(J, r->flags)).u.o;
        js_setp(J, V_OBJ(copy), J->s_lastIndex, js_getp(J, re, J->s_lastIndex));
        for (;;) {
            jsv m = rx_run(J, V_OBJ(copy), s, true);
            if (m.t == JS_NULL) break;
            js_array_push(J, list, m);
            if (m.u.o->items[0].u.s->len == 0) {
                double li = js_tonumber(J, js_getp(J, V_OBJ(copy), J->s_lastIndex));
                js_setp(J, V_OBJ(copy), J->s_lastIndex, V_NUM(li + 1));
            }
        }
        (void)keep;
        return js_make_iter(J, 1, V_OBJ(list));
    }
    if (!r->global) return rx_run(J, re, s, true);
    js_setp(J, re, J->s_lastIndex, V_NUM(0));
    jsobj *a = js_mkarray(J, 0);
    jsobj *volatile keep = a;
    for (;;) {
        jsv m = rx_run(J, re, s, true);
        if (m.t == JS_NULL) break;
        jsstr *w = m.u.o->items[0].u.s;
        js_array_push(J, a, V_STR(w));
        if (!w->len) {
            double li = js_tonumber(J, js_getp(J, re, J->s_lastIndex));
            js_setp(J, re, J->s_lastIndex, V_NUM(li + 1));
        }
    }
    (void)keep;
    return a->len ? V_OBJ(a) : JSV_NULL;
}

jsv js_str_search(js *J, jsstr *s, jsv pat) {
    rx_t *r;
    rx_t *own = NULL;
    if (is_re(pat)) r = pat.u.o->rx;
    else {
        jsstr *src = pat.t == JS_UNDEF ? J->s_empty : js_tostring(J, pat);
        own = r = compile_cached(J, src, "");
    }
    int *cp = js_sysgrow(J, NULL, 2 * (r->ngroups + 1) * sizeof(int));
    int at = run_pattern(J, r, s, 0, cp, NULL);
    jfree(cp);
    if (own) rx_free(own);
    return V_NUM(at < 0 ? -1 : js_uidx(s, at));
}

void js_init_regexp(js *J) {
    jsobj *P = J->RegExpProto;
    jsv C = js_mkfn(J, "RegExp", re_ctor, 2);
    js_defprop(J, C.u.o, J->s_prototype, V_OBJ(P), P_HIDDEN | P_RO);
    js_defprop(J, P, J->s_constructor, C, P_HIDDEN);
    js_defprop(J, J->global, js_istr(J, "RegExp"), C, P_HIDDEN);
    js_method(J, P, "exec", re_exec, 1);
    js_method(J, P, "test", re_test, 1);
    js_method(J, P, "toString", re_tostring, 0);
    js_getter(J, P, "source", re_source);
    js_getter(J, P, "flags", re_flags);
    static const struct { const char *n; char f; } fl[] = {{"global", 'g'}, {"ignoreCase", 'i'}, {"multiline", 'm'}, {"dotAll", 's'},
                                                             {"unicode", 'u'}, {"sticky", 'y'}, {"hasIndices", 'd'}, {0, 0}};
    for (int i = 0; fl[i].n; i++) {
        char gn[40];
        jsnprintf(gn, sizeof gn, "get %s", fl[i].n);
        jsv g = js_mkfn(J, gn, re_flag, 0);
        g.u.o->data = V_NUM(fl[i].f);
        js_defaccessor(J, P, js_istr(J, fl[i].n), g, JSV_UNDEF, P_HIDDEN);
    }
}
