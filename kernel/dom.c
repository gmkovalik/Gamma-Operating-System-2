#include "web.h"

#define NAME_SLOTS 1024
#define NAMES_MAX 50000
#define ATTRS_MAX 1000

typedef struct name { struct name *next; int tag; char s[1]; } name_t;
static name_t *names[NAME_SLOTS], nameless = {.tag = TAG_other};
static int known;

static const char *const tag_names[TAG_COUNT] = {
    "",
#define X(t) #t,
    WEB_TAGS(X)
#undef X
};

static name_t *name_find(const char *s, int n, int tag) {
    u32 h = 5381;
    for (int i = 0; i < n; i++) h = h * 33 + (u8)tolower(s[i]);
    name_t **slot = &names[h % NAME_SLOTS];
    for (name_t *k = *slot; k; k = k->next) if (!strncasecmp(k->s, s, n) && !k->s[n]) return k;
    if (known >= NAMES_MAX) return &nameless;
    known++;
    name_t *k = kmalloc(sizeof *k + n);
    for (int i = 0; i < n; i++) k->s[i] = tolower(s[i]);
    k->s[n] = 0;
    k->tag = tag;
    k->next = *slot;
    return *slot = k;
}

static void name_setup(void) {
    static bool ready;
    if (ready) return;
    ready = true;
    for (int i = 1; i < TAG_COUNT; i++) name_find(tag_names[i], strlen(tag_names[i]), i);
}

const char *web_name(const char *s, int n) {
    name_setup();
    return name_find(s, n, TAG_other)->s;
}

int web_tag(const char *name) {
    name_setup();
    return name_find(name, strlen(name), TAG_other)->tag;
}

#define COPIES 4
#define LAYOUT_PART 8
#define NODE_EXTRA 64
#define TEXT_MAX (256 << 20)

bool web_room(const document_t *d, usize bytes) {
    return d->nnodes <= WEB_NODES && memory_spare((u64)bytes * COPIES) && memory_left((u64)bytes * COPIES + (u64)d->nnodes * (sizeof(style_t) + NODE_EXTRA) + heap_total() / LAYOUT_PART);
}

dnode_t *node_new(document_t *d, int type) {
    dnode_t *n = kcalloc(sizeof *n);
    n->type = type;
    n->doc = d;
    n->name = "";
    n->choice = -1;
    n->all = d->all;
    d->all = n;
    d->nnodes++;
    return n;
}

dnode_t *element_new(document_t *d, const char *name) {
    dnode_t *n = node_new(d, NODE_ELEMENT);
    n->name = web_name(name, strlen(name));
    n->tag = web_tag(n->name);
    return n;
}

dnode_t *text_new(document_t *d, const char *s, int len) {
    dnode_t *n = node_new(d, NODE_TEXT);
    n->text = strndup(s, web_room(d, len) ? len : 0);
    return n;
}

static void node_free(dnode_t *n) {
    for (attr_t *a = n->attrs, *next; a; a = next) {
        next = a->next;
        kfree(a->value);
        kfree(a);
    }
    kfree(n->text);
    kfree(n->value);
    kfree(n->canvas);
    css_style_free(n->style);
    kfree(n);
}

document_t *doc_new(const char *url) {
    document_t *d = kcalloc(sizeof *d);
    strlcpy(d->url, url, sizeof d->url);
    strlcpy(d->base, url, sizeof d->base);
    d->root = node_new(d, NODE_DOCUMENT);
    d->dirty = DIRTY_STYLE | DIRTY_LAYOUT;
    return d;
}

void doc_free(document_t *d) {
    if (!d) return;
    for (dnode_t *n = d->all, *next; n; n = next) { next = n->all; node_free(n); }
    for (picture_t *p = d->pictures, *next; p; p = next) {
        next = p->next;
        kfree(p->url);
        kfree(p->pixels);
        kfree(p);
    }
    css_clear(d);
    css_style_free(d->plain);
    arena_free(&d->words);
    kfree(d->items);
    kfree(d);
}

static dnode_t *top_of(dnode_t *n) {
    while (n->parent) n = n->parent;
    return n;
}

void doc_sweep(document_t *d) {
    for (dnode_t *n = d->all; n; n = n->all) n->hot = false;
    d->root->hot = true;
    for (dnode_t *n = d->all; n; n = n->all) if (n->script) top_of(n)->hot = true;

    dnode_t *dead = NULL;
    for (dnode_t **at = &d->all; *at;) {
        dnode_t *n = *at;
        if (top_of(n)->hot) { at = &n->all; continue; }
        *at = n->all;
        n->all = dead;
        dead = n;
    }
    d->nitems = 0;
    d->dirty |= DIRTY_LAYOUT;
    while (dead) {
        dnode_t *next = dead->all;
        if (d->focus == dead) d->focus = NULL;
        if (d->hover == dead) d->hover = NULL;
        if (d->pressed == dead) d->pressed = NULL;
        node_free(dead);
        d->nnodes--;
        dead = next;
    }
}

bool node_contains(const dnode_t *a, const dnode_t *n) {
    for (; n; n = n->parent) if (n == a) return true;
    return false;
}

dnode_t *node_after(dnode_t *n, dnode_t *top) {
    if (n->first) return n->first;
    while (n != top && !n->next) n = n->parent;
    return n == top ? NULL : n->next;
}

void node_remove(dnode_t *n) {
    dnode_t *p = n->parent;
    if (!p) return;
    document_t *d = n->doc;
    if (node_contains(n, d->focus)) d->focus = NULL;
    if (node_contains(n, d->hover)) d->hover = NULL;
    if (node_contains(n, d->pressed)) d->pressed = NULL;

    if (n->prev) n->prev->next = n->next; else p->first = n->next;
    if (n->next) n->next->prev = n->prev; else p->last = n->prev;
    n->parent = n->prev = n->next = NULL;
    d->dirty |= DIRTY_STYLE | DIRTY_LAYOUT;
}

static int depth_of(const dnode_t *n) {
    int depth = 0;
    for (; n; n = n->parent) depth++;
    return depth;
}

static int height_of(dnode_t *n) {
    int best = 0, level = 0;
    for (dnode_t *at = n;;) {
        best = MAX(best, level);
        if (at->first) { at = at->first; level++; continue; }
        while (at != n && !at->next) { at = at->parent; level--; }
        if (at == n) return best;
        at = at->next;
    }
}

bool node_insert(dnode_t *parent, dnode_t *n, dnode_t *before) {
    if (node_contains(n, parent) || (before && before->parent != parent)) return false;
    if (n->type == NODE_FRAGMENT) {
        while (n->first) if (!node_insert(parent, n->first, before)) return false;
        return true;
    }
    if (before == n) return true;
    if (depth_of(parent) + height_of(n) > WEB_DEPTH) return false;
    node_remove(n);
    n->parent = parent;
    n->next = before;
    n->prev = before ? before->prev : parent->last;
    if (n->prev) n->prev->next = n; else parent->first = n;
    if (before) before->prev = n; else parent->last = n;
    n->doc->dirty |= DIRTY_STYLE | DIRTY_LAYOUT;
    return true;
}

void node_set_text(dnode_t *n, const char *s, int len) {
    char *fresh = strndup(s, web_room(n->doc, len) ? len : 0);
    kfree(n->text);
    n->text = fresh;
    n->doc->dirty |= DIRTY_LAYOUT;
}

void node_replace_text(dnode_t *n, const char *s) {
    if (n->type != NODE_ELEMENT && n->type != NODE_FRAGMENT) {
        if (n->type != NODE_DOCUMENT) node_set_text(n, s, strlen(s));
        return;
    }
    if (n->first && n->first == n->last && n->first->type == NODE_TEXT && *s) {
        node_set_text(n->first, s, strlen(s));
        return;
    }
    while (n->first) node_remove(n->first);
    if (*s) node_insert(n, text_new(n->doc, s, strlen(s)), NULL);
}

const char *attr_get(const dnode_t *n, const char *name) {
    for (attr_t *a = n->attrs; a; a = a->next) if (!strcmp(a->name, name)) return a->value;
    return NULL;
}

void attr_set(dnode_t *n, const char *name, const char *value) {
    const char *key = web_name(name, strlen(name));
    if (!*key || !web_room(n->doc, strlen(value))) return;
    char *fresh = strdup(value);
    n->doc->dirty |= DIRTY_STYLE | DIRTY_LAYOUT;
    if (!strcmp(key, "src")) n->picture = NULL;
    attr_t **at = &n->attrs;
    int count = 0;
    for (; *at; at = &(*at)->next, count++)
        if ((*at)->name == key) {
            kfree((*at)->value);
            (*at)->value = fresh;
            return;
        }
    if (count >= ATTRS_MAX) { kfree(fresh); return; }
    attr_t *a = kcalloc(sizeof *a);
    a->name = key;
    a->value = fresh;
    *at = a;
}

void attr_remove(dnode_t *n, const char *name) {
    for (attr_t **at = &n->attrs; *at; at = &(*at)->next) {
        attr_t *a = *at;
        if (strcmp(a->name, name)) continue;
        *at = a->next;
        kfree(a->value);
        kfree(a);
        n->doc->dirty |= DIRTY_STYLE | DIRTY_LAYOUT;
        return;
    }
}

dnode_t *node_clone(dnode_t *n, bool deep) {
    dnode_t *c = node_new(n->doc, n->type);
    c->name = n->name;
    c->tag = n->tag;
    c->checked = n->checked;
    c->changed_value = n->changed_value;
    if (n->value) c->value = strdup(web_room(n->doc, strlen(n->value)) ? n->value : "");
    if (n->text) c->text = strdup(web_room(n->doc, strlen(n->text)) ? n->text : "");
    for (attr_t *a = n->attrs; a; a = a->next) attr_set(c, a->name, a->value);
    if (deep) for (dnode_t *k = n->first; k; k = k->next) node_insert(c, node_clone(k, true), NULL);
    return c;
}

bool has_word(const char *list, const char *word, int n) {
    while (list && *list) {
        while (isspace(*list)) list++;
        const char *start = list;
        while (*list && !isspace(*list)) list++;
        if (n && list - start == n && !strncmp(start, word, n)) return true;
    }
    return false;
}

dnode_t *doc_by_id(document_t *d, const char *id) {
    for (dnode_t *n = d->root; n; n = node_after(n, d->root)) {
        const char *v = n->attrs ? attr_get(n, "id") : NULL;
        if (v && !strcmp(v, id)) return n;
    }
    return NULL;
}

dnode_t *doc_find_tag(document_t *d, int tag) {
    for (dnode_t *n = d->root; n; n = node_after(n, d->root)) if (n->tag == tag && n->type == NODE_ELEMENT) return n;
    return NULL;
}

dnode_t *node_parent_tag(dnode_t *n, int tag) {
    while (n && n->tag != tag) n = n->parent;
    return n;
}

void tb_add(textbuf_t *b, const char *s, int n) {
    if (b->full) return;
    if (b->len + n + 1 > b->cap) {
        if (n > TEXT_MAX - b->len || !memory_spare(((u64)b->len + n) * 2 + 64)) { b->full = true; return; }
        b->cap = (b->len + n + 1) * 2 + 32;
        b->s = krealloc(b->s, b->cap);
    }
    memcpy(b->s + b->len, s, n);
    b->len += n;
    b->s[b->len] = 0;
}

void tb_str(textbuf_t *b, const char *s) { tb_add(b, s, strlen(s)); }

char *tb_take(textbuf_t *b) {
    char *s = b->s ? b->s : strdup("");
    memset(b, 0, sizeof *b);
    return s;
}

void node_text(const dnode_t *n, textbuf_t *b) {
    for (dnode_t *at = (dnode_t *)n; at; at = node_after(at, (dnode_t *)n)) if (at->type == NODE_TEXT) tb_str(b, at->text);
}

static const char *escape_for(char c, bool quote) {
    if (c == '&') return "&amp;";
    if (quote) return c == '"' ? "&quot;" : NULL;
    return c == '<' ? "&lt;" : c == '>' ? "&gt;" : NULL;
}

static void escaped(textbuf_t *b, const char *s, bool quote) {
    for (const char *e = s;; e++) {
        const char *as = escape_for(*e, quote);
        if (*e && !as) continue;
        tb_add(b, s, (int)(e - s));
        if (!*e) return;
        tb_str(b, as);
        s = e + 1;
    }
}

bool web_void(int tag) {
    return tag == TAG_base || tag == TAG_br || tag == TAG_col || tag == TAG_embed || tag == TAG_hr || tag == TAG_img || tag == TAG_input
        || tag == TAG_link || tag == TAG_meta || tag == TAG_param || tag == TAG_source || tag == TAG_track || tag == TAG_wbr;
}

static bool raw_text(int tag) { return tag == TAG_script || tag == TAG_style || tag == TAG_noscript; }

static void open_tag(const dnode_t *n, textbuf_t *b) {
    tb_str(b, "<");
    tb_str(b, n->name);
    for (attr_t *a = n->attrs; a; a = a->next) {
        tb_str(b, " ");
        tb_str(b, a->name);
        tb_str(b, "=\"");
        escaped(b, a->value, true);
        tb_str(b, "\"");
    }
    tb_str(b, ">");
}

static void close_tag(const dnode_t *n, textbuf_t *b) {
    if (n->type != NODE_ELEMENT || web_void(n->tag)) return;
    tb_str(b, "</");
    tb_str(b, n->name);
    tb_str(b, ">");
}

static void write_one(const dnode_t *n, textbuf_t *b) {
    if (n->type == NODE_ELEMENT) open_tag(n, b);
    else if (n->type == NODE_TEXT) {
        if (n->parent && raw_text(n->parent->tag)) tb_str(b, n->text);
        else escaped(b, n->text, false);
    }
    else if (n->type == NODE_COMMENT) {
        tb_str(b, "<!--");
        tb_str(b, n->text);
        tb_str(b, "-->");
    }
}

void node_html(const dnode_t *top, bool itself, textbuf_t *b) {
    const dnode_t *n = top;
    for (;;) {
        if (n != top || itself) write_one(n, b);
        if (n->first) { n = n->first; continue; }
        for (;;) {
            if (n != top || itself) close_tag(n, b);
            if (n == top) return;
            if (n->next) { n = n->next; break; }
            n = n->parent;
        }
    }
}
