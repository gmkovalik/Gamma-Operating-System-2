#include "css.h"

#define CHUNK 32768
#define BUCKETS 256
#define MAX_PARTS 64

enum { TEST_ID, TEST_CLASS, TEST_ATTR, TEST_NTH, TEST_NTH_LAST, TEST_NTH_TYPE, TEST_NOT, TEST_ANY, TEST_HOVER, TEST_FOCUS, TEST_ACTIVE,
       TEST_CHECKED, TEST_DISABLED, TEST_ENABLED, TEST_ROOT, TEST_EMPTY, TEST_LINK, TEST_ONLY, TEST_NEVER, TEST_BROKEN };

typedef struct test { struct test *next; u8 kind; char op; const char *name; const char *value; int a, b; selector_t *inner; } test_t;
typedef struct compound { struct compound *left; char how; const char *tag; test_t *tests; } compound_t;
struct selector { selector_t *next; compound_t *last; int weight; };

typedef struct rule { struct rule *next; const selector_t *selector; const decl_t *decls; const char *base; int order, origin; } rule_t;
typedef struct rules {
    arena_t text, vars;
    rule_t *by_id[BUCKETS], *by_class[BUCKETS], *by_tag[BUCKETS], *others;
    int count;
    bool hover;
} rules_t;

void *arena_get(arena_t *a, usize n) {
    n = (n + 15) & ~(usize)15;
    chunk_t *c = a->chunks;
    if (!c || c->used + n > CHUNK) {
        usize size = MAX(n, (usize)CHUNK) + 16;
        c = kcalloc(size);
        c->next = a->chunks;
        a->chunks = c;
        if (n > CHUNK / 2 && c->next) {
            a->chunks = c->next;
            c->next = a->chunks->next;
            a->chunks->next = c;
        }
    }
    void *p = (u8 *)c + 16 + c->used;
    c->used += (int)n;
    return p;
}

char *arena_text(arena_t *a, const char *s, int n) {
    char *t = arena_get(a, n + 1);
    memcpy(t, s, n);
    t[n] = 0;
    return t;
}

void arena_free(arena_t *a) {
    while (a->chunks) {
        chunk_t *next = a->chunks->next;
        kfree(a->chunks);
        a->chunks = next;
    }
}

static const char *const prop_names[] = {
    "",
#define X(id, name) name,
    CSS_PROPS(X)
#undef X
};

static int prop_id(const char *name, int n) {
    if (n > 2 && name[0] == '-' && name[1] == '-') return CSS_custom;
    for (int i = 1; i < ARRAY_LEN(prop_names); i++) if (!strncasecmp(prop_names[i], name, n) && !prop_names[i][n]) return i;
    return CSS_unknown;
}

int css_prop(const char *name) { return prop_id(name, strlen(name)); }

static const char *skip_space(const char *s, const char *end) {
    for (;;) {
        while (s < end && isspace(*s)) s++;
        if (s + 1 >= end || s[0] != '/' || s[1] != '*') return s;
        s += 2;
        while (s + 1 < end && !(s[0] == '*' && s[1] == '/')) s++;
        s = MIN(s + 2, end);
    }
}

static const char *skip_to(const char *s, const char *end, const char *stops) {
    int depth = 0;
    while (s < end) {
        if (!depth && strchr(stops, *s)) return s;
        if (*s == '"' || *s == '\'') {
            char quote = *s++;
            while (s < end && *s != quote) s += *s == '\\' && s + 1 < end ? 2 : 1;
            if (s < end) s++;
            continue;
        }
        if (s[0] == '/' && s + 1 < end && s[1] == '*') {
            const char *after = skip_space(s, end);
            s = after > s ? after : s + 1;
            continue;
        }
        if (*s == '\\' && s + 1 < end) s++;
        else if (*s == '(' || *s == '[' || *s == '{') depth++;
        else if ((*s == ')' || *s == ']' || *s == '}') && depth) depth--;
        s++;
    }
    return end;
}

static int trimmed(const char *s, int n) {
    while (n && isspace(s[n - 1])) n--;
    return n;
}

decl_t *css_parse_decls(arena_t *a, const char *s, int n) {
    const char *end = s + n;
    decl_t *first = NULL, **last = &first;
    while ((s = skip_space(s, end)) < end) {
        const char *stop = skip_to(s, end, ";"), *colon = s;
        while (colon < stop && *colon != ':') colon++;
        if (colon < stop && colon > s) {
            const char *value = skip_space(colon + 1, stop);
            int len = trimmed(value, (int)(stop - value)), name = trimmed(s, (int)(colon - s));
            bool important = false;
            if (len > 10 && !strncasecmp(value + len - 9, "important", 9)) {
                int k = trimmed(value, len - 9);
                if (k && value[k - 1] == '!') { important = true; len = trimmed(value, k - 1); }
            }
            int prop = prop_id(s, name);
            if (prop != CSS_unknown) {
                decl_t *d = arena_get(a, sizeof *d);
                d->prop = prop;
                d->important = important;
                d->name = prop == CSS_custom ? arena_text(a, s, name) : prop_names[prop];
                d->value = arena_text(a, value, len);
                *last = d;
                last = &d->next;
            }
        }
        s = stop + 1;
    }
    return first;
}

static bool name_char(char c) { return isalnum(c) || c == '-' || c == '_' || c == '\\' || (u8)c >= 0x80; }

static const char *read_name(arena_t *a, const char **s) {
    const char *start = *s;
    while (name_char(**s)) *s += **s == '\\' && (*s)[1] ? 2 : 1;
    char *t = arena_text(a, start, (int)(*s - start)), *o = t;
    for (char *i = t; *i; i++) if (*i != '\\') *o++ = *i;
    *o = 0;
    return t;
}

static void read_nth(const char *s, int *a, int *b) {
    while (*s == ' ') s++;
    *a = *b = 0;
    if (!strncasecmp(s, "odd", 3)) { *a = 2; *b = 1; return; }
    if (!strncasecmp(s, "even", 4)) { *a = 2; return; }
    int sign = 1, value = 0;
    bool digits = false;
    for (; *s; s++) {
        if (*s == '-') sign = -1;
        else if (*s == '+') sign = 1;
        else if (isdigit(*s)) { value = MIN(value * 10 + *s - '0', 100000); digits = true; }
        else if (*s == 'n') { *a = sign * (digits ? value : 1); value = 0; sign = 1; digits = false; }
    }
    *b = sign * value;
}

static selector_t *compile_list(arena_t *a, const char *text, int depth);

static int pseudo_kind(const char *name, int *x, int *y) {
    static const struct { const char *name; u8 kind; int a, b; } known[] = {
        {"first-child", TEST_NTH, 0, 1}, {"last-child", TEST_NTH_LAST, 0, 1}, {"nth-child", TEST_NTH, 0, 0}, {"nth-last-child", TEST_NTH_LAST, 0, 0},
        {"first-of-type", TEST_NTH_TYPE, 0, 1}, {"nth-of-type", TEST_NTH_TYPE, 0, 0}, {"only-child", TEST_ONLY, 0, 0}, {"not", TEST_NOT, 0, 0},
        {"is", TEST_ANY, 0, 0}, {"where", TEST_ANY, 0, 0}, {"matches", TEST_ANY, 0, 0}, {"hover", TEST_HOVER, 0, 0}, {"focus", TEST_FOCUS, 0, 0},
        {"focus-visible", TEST_FOCUS, 0, 0}, {"active", TEST_ACTIVE, 0, 0}, {"checked", TEST_CHECKED, 0, 0}, {"disabled", TEST_DISABLED, 0, 0},
        {"enabled", TEST_ENABLED, 0, 0}, {"root", TEST_ROOT, 0, 0}, {"empty", TEST_EMPTY, 0, 0}, {"link", TEST_LINK, 0, 0}, {"any-link", TEST_LINK, 0, 0}};
    for (int i = 0; i < ARRAY_LEN(known); i++)
        if (!strcasecmp(known[i].name, name)) { *x = known[i].a; *y = known[i].b; return known[i].kind; }
    return TEST_NEVER;
}

static test_t *read_attr_test(arena_t *a, const char **s, test_t *t) {
    ++*s;
    while (isspace(**s)) ++*s;
    const char *name = read_name(a, s);
    t->kind = TEST_ATTR;
    t->name = web_name(name, strlen(name));
    while (isspace(**s)) ++*s;
    if (**s && **s != ']') {
        t->op = **s;
        ++*s;
        if (t->op != '=' && **s == '=') ++*s;
        while (isspace(**s)) ++*s;
        char quote = **s == '"' || **s == '\'' ? *(*s)++ : 0;
        const char *start = *s;
        while (**s && (quote ? **s != quote : **s != ']' && !isspace(**s))) ++*s;
        t->value = arena_text(a, start, (int)(*s - start));
    }
    while (**s && **s != ']') ++*s;
    if (**s) ++*s;
    else t->kind = TEST_BROKEN;
    return t;
}

static test_t *read_test(arena_t *a, const char **s, int *weight, int depth) {
    test_t *t = arena_get(a, sizeof *t);
    char c = **s;
    if (c == '[') { *weight += 256; return read_attr_test(a, s, t); }
    ++*s;
    if (c == '#' || c == '.') {
        t->kind = c == '#' ? TEST_ID : TEST_CLASS;
        *weight += c == '#' ? 65536 : 256;
        t->name = read_name(a, s);
        return t;
    }
    bool element = **s == ':';
    if (element) ++*s;
    const char *name = read_name(a, s);
    t->kind = element || !strcasecmp(name, "before") || !strcasecmp(name, "after") ? TEST_NEVER : pseudo_kind(name, &t->a, &t->b);
    bool counted = true;
    if (**s == '(') {
        const char *start = ++*s;
        const char *end = start + strlen(start);
        *s = skip_to(start, end, ")");
        char *inside = arena_text(a, start, (int)(*s - start));
        if (**s) ++*s;
        if (t->kind == TEST_NOT || t->kind == TEST_ANY) {
            t->inner = depth < 4 ? compile_list(a, inside, depth + 1) : NULL;
            if (!t->inner) t->kind = TEST_NEVER;
            else if (strcasecmp(name, "where")) *weight += t->inner->weight;
            counted = false;
        }
        else read_nth(inside, &t->a, &t->b);
    }
    if (counted) *weight += 256;
    return t;
}

static bool starts_test(char c) { return c == '#' || c == '.' || c == '[' || c == ':'; }

static selector_t *compile_one(arena_t *a, const char *s, int depth) {
    selector_t *out = arena_get(a, sizeof *out);
    char how = 0;
    for (int parts = 0; parts < MAX_PARTS; parts++) {
        compound_t *c = arena_get(a, sizeof *c);
        c->left = out->last;
        c->how = how;
        if (*s == '*') s++;
        else if (name_char(*s)) {
            const char *name = read_name(a, &s);
            c->tag = web_name(name, strlen(name));
            out->weight++;
        }
        else if (!starts_test(*s)) return NULL;
        while (starts_test(*s)) {
            test_t *t = read_test(a, &s, &out->weight, depth);
            if (t->kind == TEST_BROKEN) return NULL;
            t->next = c->tests;
            c->tests = t;
        }
        out->last = c;

        how = isspace(*s) ? ' ' : 0;
        while (isspace(*s)) s++;
        if (!*s) return out;
        if (*s == '>' || *s == '+' || *s == '~') {
            how = *s++;
            while (isspace(*s)) s++;
        }
        else if (!how) return NULL;
    }
    return NULL;
}

static selector_t *compile_list(arena_t *a, const char *text, int depth) {
    selector_t *first = NULL, **last = &first;
    const char *end = text + strlen(text);
    for (const char *s = text; s < end;) {
        const char *stop = skip_to(s, end, ",");
        s = skip_space(s, stop);
        char *one = arena_text(a, s, trimmed(s, (int)(stop - s)));
        selector_t *made = *one ? compile_one(a, one, depth) : NULL;
        if (!made && !depth) return NULL;
        if (made) { *last = made; last = &made->next; }
        s = stop + 1;
    }
    return first;
}

selector_t *css_compile(arena_t *a, const char *text) { return compile_list(a, text, 0); }

static dnode_t *sibling(dnode_t *n, int step) {
    do n = step < 0 ? n->prev : n->next; while (n && n->type != NODE_ELEMENT);
    return n;
}

static bool nth(const test_t *t, int index) {
    int d = index - t->b;
    return t->a ? d % t->a == 0 && d / t->a >= 0 : d == 0;
}

static int position(dnode_t *n, int step, bool type) {
    int index = 1;
    for (dnode_t *s = sibling(n, step); s; s = sibling(s, step)) if (!type || s->name == n->name) index++;
    return index;
}

static bool attr_fits(const test_t *t, const char *v) {
    if (!v) return false;
    if (!t->value) return true;
    int n = strlen(t->value), len = strlen(v);
    switch (t->op) {
    case '=': return !strcmp(v, t->value);
    case '~': return has_word(v, t->value, n);
    case '^': return n && !strncmp(v, t->value, n);
    case '$': return n && len >= n && !strcmp(v + len - n, t->value);
    case '*': return n && strstr(v, t->value);
    case '|': return !strncmp(v, t->value, n) && (!v[n] || v[n] == '-');
    }
    return false;
}

static bool disabled(const dnode_t *n) { return attr_get(n, "disabled") != NULL; }

static bool passes(const test_t *t, dnode_t *n) {
    switch (t->kind) {
    case TEST_ID: { const char *id = attr_get(n, "id"); return id && !strcmp(id, t->name); }
    case TEST_CLASS: return has_word(attr_get(n, "class"), t->name, strlen(t->name));
    case TEST_ATTR: return attr_fits(t, attr_get(n, t->name));
    case TEST_NTH: return nth(t, position(n, -1, false));
    case TEST_NTH_LAST: return nth(t, position(n, 1, false));
    case TEST_NTH_TYPE: return nth(t, position(n, -1, true));
    case TEST_ONLY: return !sibling(n, -1) && !sibling(n, 1);
    case TEST_NOT: return !css_test(t->inner, n);
    case TEST_ANY: return css_test(t->inner, n);
    case TEST_HOVER: return node_contains(n, n->doc->hover);
    case TEST_ACTIVE: return node_contains(n, n->doc->pressed);
    case TEST_FOCUS: return n->doc->focus == n;
    case TEST_CHECKED: return n->tag == TAG_input ? control_checked(n) : n->tag == TAG_option && attr_get(n, "selected");
    case TEST_DISABLED: return disabled(n);
    case TEST_ENABLED: return control_is(n) && !disabled(n);
    case TEST_ROOT: return n->tag == TAG_html;
    case TEST_EMPTY: return !n->first;
    case TEST_LINK: return n->tag == TAG_a && attr_get(n, "href");
    }
    return false;
}

static bool fits(const compound_t *c, dnode_t *n) {
    if (c->tag && c->tag != n->name) return false;
    for (const test_t *t = c->tests; t; t = t->next) if (!passes(t, n)) return false;
    return true;
}

static bool chain_fits(const compound_t *c, dnode_t *n) {
    for (; c->left; c = c->left) {
        if (c->how == ' ') {
            for (n = n->parent; n; n = n->parent) if (n->type == NODE_ELEMENT && fits(c->left, n) && chain_fits(c->left, n)) return true;
            return false;
        }
        if (c->how == '~') {
            for (n = sibling(n, -1); n; n = sibling(n, -1)) if (fits(c->left, n) && chain_fits(c->left, n)) return true;
            return false;
        }
        n = c->how == '>' ? n->parent : sibling(n, -1);
        if (!n || n->type != NODE_ELEMENT || !fits(c->left, n)) return false;
    }
    return true;
}

static bool one_fits(const selector_t *s, dnode_t *n) { return fits(s->last, n) && chain_fits(s->last, n); }

bool css_test(const selector_t *s, dnode_t *n) {
    if (n->type != NODE_ELEMENT) return false;
    for (; s; s = s->next) if (one_fits(s, n)) return true;
    return false;
}

static u32 hash(const char *s, int n) {
    u32 h = 5381;
    for (int i = 0; i < n; i++) h = h * 33 + (u8)s[i];
    return h % BUCKETS;
}

static bool mentions(const selector_t *s, int kind) {
    for (; s; s = s->next)
        for (const compound_t *c = s->last; c; c = c->left)
            for (const test_t *t = c->tests; t; t = t->next) if (t->kind == kind || (t->inner && mentions(t->inner, kind))) return true;
    return false;
}

static void add_rule(rules_t *r, const selector_t *s, const decl_t *decls, const char *base, int origin) {
    rule_t *rule = arena_get(&r->text, sizeof *rule);
    rule->selector = s;
    rule->decls = decls;
    rule->base = base;
    rule->order = r->count++;
    rule->origin = origin;
    const test_t *id = NULL, *cls = NULL;
    for (const test_t *t = s->last->tests; t; t = t->next) {
        if (t->kind == TEST_ID) id = t;
        if (t->kind == TEST_CLASS) cls = t;
    }
    rule_t **slot = id ? &r->by_id[hash(id->name, strlen(id->name))] : cls ? &r->by_class[hash(cls->name, strlen(cls->name))]
        : s->last->tag ? &r->by_tag[hash(s->last->tag, strlen(s->last->tag))] : &r->others;
    rule->next = *slot;
    *slot = rule;
}

static void read_sheet(document_t *d, const char *s, const char *end, const char *base, int origin, int depth) {
    rules_t *r = d->rules;
    while ((s = skip_space(s, end)) < end) {
        if (!strncmp(s, "<!--", 4) || !strncmp(s, "-->", 3)) { s += *s == '<' ? 4 : 3; continue; }
        const char *open = skip_to(s, end, "{;}");
        if (open >= end) return;
        if (*open != '{') { s = open + 1; continue; }
        const char *close = skip_to(open + 1, end, "}");
        if (*s == '@') {
            bool media = !strncasecmp(s, "@media", 6);
            if (media || !strncasecmp(s, "@supports", 9) || !strncasecmp(s, "@layer", 6)) {
                char query[256];
                strlcpy(query, media ? s + 6 : "", MIN((int)sizeof query, (int)(open - s) - 5));
                if (depth < 4 && (!media || css_media(query, d->view_w, d->view_h))) read_sheet(d, open + 1, close, base, origin, depth + 1);
            }
        }
        else {
            if (!web_room(d, close - s)) return;
            selector_t *sel = css_compile(&r->text, arena_text(&r->text, s, (int)(open - s)));
            decl_t *decls = sel ? css_parse_decls(&r->text, open + 1, (int)(close - open) - 1) : NULL;
            if (decls) {
                if (mentions(sel, TEST_HOVER) || mentions(sel, TEST_ACTIVE)) r->hover = true;
                for (; sel; sel = sel->next) add_rule(r, sel, decls, base, origin);
            }
        }
        s = close + 1;
    }
}

void css_add(document_t *d, const char *text, const char *base, int origin) {
    if (!d->rules) d->rules = kcalloc(sizeof(rules_t));
    read_sheet(d, text, text + strlen(text), arena_text(&d->rules->text, base, strlen(base)), origin, 0);
    d->dirty |= DIRTY_STYLE | DIRTY_LAYOUT;
}

void css_clear(document_t *d) {
    if (!d->rules) return;
    arena_free(&d->rules->text);
    arena_free(&d->rules->vars);
    kfree(d->rules);
    d->rules = NULL;
}

bool css_hot(document_t *d) { return d->rules && d->rules->hover; }
arena_t *css_vars(document_t *d) { return &d->rules->vars; }

static int collect(const rule_t *r, dnode_t *n, match_t *out, int count, int max) {
    for (; r; r = r->next)
        if (count < max && one_fits(r->selector, n))
            out[count++] = (match_t){r->decls, r->base, r->selector->weight, r->order, r->origin};
    return count;
}

int css_collect(document_t *d, dnode_t *n, match_t *out, int max) {
    const rules_t *r = d->rules;
    int count = collect(r->others, n, out, 0, max);
    count = collect(r->by_tag[hash(n->name, strlen(n->name))], n, out, count, max);
    const char *id = attr_get(n, "id");
    if (id) count = collect(r->by_id[hash(id, strlen(id))], n, out, count, max);

    bool seen[BUCKETS] = {0};
    for (const char *c = attr_get(n, "class"); c && *c;) {
        while (isspace(*c)) c++;
        const char *start = c;
        while (*c && !isspace(*c)) c++;
        u32 h = hash(start, (int)(c - start));
        if (c > start && !seen[h]) count = collect(r->by_class[h], n, out, count, max);
        seen[h] = true;
    }
    for (int i = 1; i < count; i++) {
        match_t m = out[i];
        int k = i;
        for (; k > 0; k--) {
            const match_t *o = &out[k - 1];
            bool later = o->origin != m.origin ? o->origin > m.origin : o->weight != m.weight ? o->weight > m.weight : o->order > m.order;
            if (!later) break;
            out[k] = *o;
        }
        out[k] = m;
    }
    return count;
}
