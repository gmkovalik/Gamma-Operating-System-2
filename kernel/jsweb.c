#include "js.h"
#include "css.h"
#include "page.h"
#include "crypto.h"

#define SCRIPT_MEMORY (128u << 20)
#define LAYOUT_STACK (300 * 1024)
#define STORE_ENTRIES 512
#define STORE_LIMIT (512 * 1024)

static bool node_get(js *J, jsv self, void *ptr, const char *key, jsv *out) { return false; }
static bool node_set(js *J, jsv self, void *ptr, const char *key, jsv v) { return false; }
static void node_mark(js *J, void *ptr);
static void node_gone(void *ptr) { ((dnode_t *)ptr)->script = NULL; }
static const js_class node_class = {"Node", node_get, node_set, node_mark, node_gone};

static dnode_t *top_of(dnode_t *n) {
    while (n->parent) n = n->parent;
    return n;
}

static jsv object(void *o) { return (jsv){.t = JS_OBJ, .u.o = o}; }
static jsv wrapper(const dnode_t *n) { return object(n->script); }

static void node_mark(js *J, void *ptr) {
    dnode_t *top = top_of(ptr);
    if (top->type == NODE_DOCUMENT || top->hot) return;
    top->hot = true;
    for (dnode_t *n = top; n; n = node_after(n, top)) if (n->script) js_mark(J, wrapper(n));
}

static page_t *page_of(js *J) { return js_user(J); }
static const js_class style_class;

static dnode_t *node_of(jsv v) {
    dnode_t *n = js_hostptr(v, &node_class);
    return n ? n : js_hostptr(v, &style_class);
}

static void mark_roots(js *J, void *u) {
    page_t *p = u;
    if (p->native) js_mark(J, object(p->native));
    for (dnode_t *n = p->doc->all; n; n = n->all) {
        n->hot = false;
        if (n->script && top_of(n) == p->doc->root) js_mark(J, wrapper(n));
    }
}

static jsv native_of(js *J) { return object(page_of(J)->native); }

static jsv wrap(js *J, dnode_t *n) {
    if (!n) return js_null();
    if (n->script) return wrapper(n);
    jsv protos = js_get(J, native_of(J), "protos"), proto = js_undef();
    if (n->type == NODE_ELEMENT) proto = js_get(J, js_get(J, protos, "tags"), n->name);
    char kind[4];
    snprintf(kind, sizeof kind, "%d", n->type);
    if (!js_isobj(proto)) proto = js_get(J, protos, kind);
    jsv v = js_newhost(J, &node_class, n, proto);
    n->script = v.u.o;
    return v;
}

#define HOOK(name) static jsv name(js *J, jsv self, int argc, jsv *argv)
#define ARG(i) ((i) < argc ? argv[i] : js_undef())

static dnode_t *need_node(js *J, jsv v) {
    dnode_t *n = node_of(v);
    if (!n) js_throw_error(J, "TypeError", "this is not a page element");
    return n;
}
#define NODE(i) need_node(J, ARG(i))
#define TEXT(i) js_tostr(J, ARG(i))
#define NUM(i) ((int)clamp_num(js_tonum(J, ARG(i))))

static double clamp_num(double v) { return v != v ? 0 : v < -1e9 ? -1e9 : v > 1e9 ? 1e9 : v; }

static bool has_any(const char *s, const char *set) {
    for (; *s; s++) if (strchr(set, *s)) return true;
    return false;
}

static jsv text_or_null(js *J, const char *s) { return s ? js_str(J, s) : js_null(); }

HOOK(n_type) { return js_num(NODE(0)->type); }
HOOK(n_name) { return js_str(J, NODE(0)->name); }
HOOK(n_parent) { return wrap(J, NODE(0)->parent); }
HOOK(n_first) { return wrap(J, NODE(0)->first); }
HOOK(n_last) { return wrap(J, NODE(0)->last); }
HOOK(n_next) { return wrap(J, NODE(0)->next); }
HOOK(n_prev) { return wrap(J, NODE(0)->prev); }
HOOK(n_contains) { return js_bool(node_contains(NODE(0), NODE(1))); }
HOOK(n_root) { return wrap(J, doc_find_tag(page_of(J)->doc, TAG_html)); }
HOOK(n_find) { return wrap(J, doc_find_tag(page_of(J)->doc, web_tag(TEXT(0)))); }
HOOK(n_byid) { return wrap(J, doc_by_id(page_of(J)->doc, TEXT(0))); }
HOOK(n_after) { return wrap(J, node_after(NODE(0), NODE(1))); }
HOOK(n_script) { return wrap(J, page_of(J)->script); }
HOOK(n_focused) { return wrap(J, page_of(J)->doc->focus); }

HOOK(n_before) {
    dnode_t *a = NODE(0), *b = NODE(1), *top = top_of(a);
    for (dnode_t *n = top; n; n = node_after(n, top)) { if (n == a) return js_bool(true); if (n == b) break; }
    return js_bool(false);
}

HOOK(n_kids) {
    jsv list = js_newarray(J);
    bool elements = js_truthy(ARG(1));
    for (dnode_t *k = NODE(0)->first; k; k = k->next) if (!elements || k->type == NODE_ELEMENT) js_push(J, list, wrap(J, k));
    return list;
}

HOOK(n_make) {
    document_t *d = page_of(J)->doc;
    int type = NUM(0);
    const char *s = TEXT(1);
    if (!web_room(d, strlen(s))) return js_throw_error(J, "RangeError", "the page has too many elements");
    dnode_t *n = type == NODE_ELEMENT ? element_new(d, s) : node_new(d, type);
    if (type == NODE_TEXT || type == NODE_COMMENT) n->text = strdup(s);
    return wrap(J, n);
}

HOOK(n_text) {
    dnode_t *n = NODE(0);
    if (n->type == NODE_COMMENT) return js_str(J, n->text);
    textbuf_t b = {0};
    node_text(n, &b);
    jsv v = js_strn(J, b.s ? b.s : "", b.len);
    kfree(b.s);
    return v;
}

HOOK(n_set_text) { node_replace_text(NODE(0), TEXT(1)); return js_undef(); }
HOOK(n_insert) { dnode_t *before = node_of(ARG(2)); return js_bool(node_insert(NODE(0), NODE(1), before)); }
HOOK(n_remove) { node_remove(NODE(0)); return js_undef(); }
HOOK(n_attr) { return text_or_null(J, attr_get(NODE(0), TEXT(1))); }
HOOK(n_del_attr) { attr_remove(NODE(0), TEXT(1)); return js_undef(); }
HOOK(n_clone) { return wrap(J, node_clone(NODE(0), js_truthy(ARG(1)))); }
HOOK(n_set_html) { node_set_html(NODE(0), TEXT(1)); return js_undef(); }

static void size_canvas(dnode_t *n) {
    const char *w = attr_get(n, "width"), *h = attr_get(n, "height");
    int cw = w ? (int)CLAMP(atoi64(w), 1, 4096) : 300, ch = h ? (int)CLAMP(atoi64(h), 1, 4096) : 150;
    kfree(n->canvas);
    n->canvas = kmalloc_try((usize)cw * ch * 4);
    if (n->canvas) memset(n->canvas, 0, (usize)cw * ch * 4);
    n->canvas_w = n->canvas ? cw : 0;
    n->canvas_h = n->canvas ? ch : 0;
}

HOOK(n_set_attr) {
    dnode_t *n = NODE(0);
    const char *name = TEXT(1);
    attr_set(n, name, TEXT(2));
    if (n->tag == TAG_canvas && n->canvas && (!strcmp(name, "width") || !strcmp(name, "height"))) size_canvas(n);
    return js_undef();
}

HOOK(n_attrs) {
    jsv list = js_newarray(J);
    for (attr_t *a = NODE(0)->attrs; a; a = a->next) js_push(J, list, js_str(J, a->name));
    return list;
}

HOOK(n_html) {
    textbuf_t b = {0};
    node_html(NODE(0), js_truthy(ARG(1)), &b);
    if (b.full) { kfree(b.s); return js_throw_error(J, "RangeError", "the page is too large for the memory"); }
    jsv v = js_strn(J, b.s ? b.s : "", b.len);
    kfree(b.s);
    return v;
}

static selector_t *compiled(js *J, arena_t *a, const char *text) {
    selector_t *s = css_compile(a, text);
    if (s) return s;
    arena_free(a);
    char why[160];
    snprintf(why, sizeof why, "\"%.100s\" is not a proper selector", text);
    js_throw_error(J, "SyntaxError", why);
    return NULL;
}

HOOK(n_matches) {
    arena_t a = {0};
    dnode_t *n = NODE(0);
    bool ok = css_test(compiled(J, &a, TEXT(1)), n);
    arena_free(&a);
    return js_bool(ok);
}

HOOK(n_query) {
    arena_t a = {0};
    dnode_t *top = NODE(0);
    selector_t *s = compiled(J, &a, TEXT(1));
    bool all = js_truthy(ARG(2));
    int count = 0, cap = 16;
    dnode_t **found = kmalloc(cap * sizeof *found);
    for (dnode_t *n = node_after(top, top); n && (all || !count); n = node_after(n, top)) {
        if (!css_test(s, n)) continue;
        if (count == cap) { cap *= 2; found = krealloc(found, cap * sizeof *found); }
        found[count++] = n;
    }
    arena_free(&a);
    jsv list = js_newarray(J);
    for (int i = 0; i < count; i++) js_push(J, list, wrap(J, found[i]));
    kfree(found);
    return list;
}

HOOK(n_value) { return js_str(J, control_value(NODE(0))); }
HOOK(n_set_value) { control_set(NODE(0), TEXT(1)); return js_undef(); }
HOOK(n_kind) { return js_str(J, control_kind(NODE(0))); }
HOOK(n_checked) { return js_bool(control_checked(NODE(0))); }
HOOK(n_choice) { return js_num(select_choice(NODE(0))); }

HOOK(n_set_checked) {
    dnode_t *n = NODE(0);
    if (control_checked(n) != js_truthy(ARG(1))) n->checked = !n->checked;
    n->doc->dirty |= DIRTY_STYLE | DIRTY_LAYOUT;
    return js_undef();
}

HOOK(n_set_choice) {
    dnode_t *n = NODE(0);
    int count, i = NUM(1);
    select_option(n, 0, &count);
    if (i >= 0 && i < count) n->choice = i;
    n->doc->dirty |= DIRTY_LAYOUT;
    return js_undef();
}

static void fresh_layout(js *J) {
    if (js_room(J) >= LAYOUT_STACK) page_layout(page_of(J));
}

HOOK(n_rect) {
    dnode_t *n = NODE(0);
    fresh_layout(J);
    bool shown = n->style && n->style->show != SHOW_NONE && node_contains(n->doc->root, n), fixed = false;
    for (dnode_t *k = n; k; k = k->parent) if (k->style && k->style->place == PLACE_FIXED) fixed = true;
    int v[6] = {shown ? n->x : 0, shown ? n->y : 0, shown ? n->w : 0, shown ? n->h : 0, fixed, shown};
    jsv list = js_newarray(J);
    for (int i = 0; i < 6; i++) js_push(J, list, js_num(v[i]));
    return list;
}

HOOK(n_view) {
    document_t *d = page_of(J)->doc;
    if (d->root->first) fresh_layout(J);
    int v[6] = {d->view_w, d->view_h, d->page_w, d->page_h, scr_w, scr_h};
    jsv list = js_newarray(J);
    for (int i = 0; i < 6; i++) js_push(J, list, js_num(v[i]));
    return list;
}

HOOK(n_natural) {
    const picture_t *p = NODE(0)->picture;
    jsv list = js_newarray(J);
    js_push(J, list, js_num(p && p->pixels ? p->w : 0));
    js_push(J, list, js_num(p && p->pixels ? p->h : 0));
    js_push(J, list, js_bool(p && (p->pixels || p->failed)));
    return list;
}

HOOK(n_css) {
    char out[512];
    dnode_t *n = NODE(0);
    fresh_layout(J);
    css_value(n, TEXT(1), out, sizeof out);
    return js_str(J, out);
}

HOOK(n_decl) {
    char out[2048] = "";
    css_declared(attr_get(NODE(0), "style"), TEXT(1), out, sizeof out);
    return js_str(J, out);
}

HOOK(n_set_decl) {
    const char *name = TEXT(1), *value = TEXT(2);
    if (!has_any(name, ";:{}") && !has_any(value, ";{}")) css_declare(NODE(0), name, value);
    return js_undef();
}

static void dashed(const char *key, char *out, int size) {
    int o = 0;
    if (!strcmp(key, "cssFloat")) { strlcpy(out, "float", size); return; }
    for (; *key && o < size - 2; key++) {
        if (*key >= 'A' && *key <= 'Z') out[o++] = '-';
        out[o++] = tolower(*key);
    }
    out[o] = 0;
}

static bool style_get(js *J, jsv self, void *ptr, const char *key, jsv *out) {
    char name[64], value[2048] = "";
    dnode_t *n = ptr;
    if (!strcmp(key, "cssText")) { *out = js_str(J, attr_get(n, "style") ? attr_get(n, "style") : ""); return true; }
    dashed(key, name, sizeof name);
    if (css_prop(name) == 0) return false;
    css_declared(attr_get(n, "style"), name, value, sizeof value);
    *out = js_str(J, value);
    return true;
}

static bool style_set(js *J, jsv self, void *ptr, const char *key, jsv v) {
    char name[64];
    const char *value = v.t == JS_NULL || v.t == JS_UNDEF ? "" : js_tostr(J, v);
    if (!strcmp(key, "cssText")) { attr_set(ptr, "style", value); return true; }
    dashed(key, name, sizeof name);
    if (!css_prop(name)) return false;
    if (!has_any(value, ";{}")) css_declare(ptr, name, value);
    return true;
}

static void owner_mark(js *J, void *ptr) { if (((dnode_t *)ptr)->script) js_mark(J, wrapper(ptr)); }
static const js_class style_class = {"CSSStyleDeclaration", style_get, style_set, owner_mark, NULL};

static bool computed_get(js *J, jsv self, void *ptr, const char *key, jsv *out) {
    char name[64], value[512];
    dashed(key, name, sizeof name);
    if (!css_prop(name)) return false;
    fresh_layout(J);
    css_value(ptr, name, value, sizeof value);
    *out = js_str(J, value);
    return true;
}
static const js_class computed_class = {"CSSStyleDeclaration", computed_get, node_set, owner_mark, NULL};

static void data_name(const char *key, char *out, int size) {
    strlcpy(out, "data-", size);
    int o = strlen(out);
    for (; *key && o < size - 2; key++) {
        if (*key >= 'A' && *key <= 'Z') out[o++] = '-';
        out[o++] = tolower(*key);
    }
    out[o] = 0;
}

static bool data_get(js *J, jsv self, void *ptr, const char *key, jsv *out) {
    char name[128];
    data_name(key, name, sizeof name);
    const char *v = attr_get(ptr, name);
    if (!v) return false;
    *out = js_str(J, v);
    return true;
}

static bool data_set(js *J, jsv self, void *ptr, const char *key, jsv v) {
    char name[128];
    data_name(key, name, sizeof name);
    attr_set(ptr, name, js_tostr(J, v));
    return true;
}
static const js_class data_class = {"DOMStringMap", data_get, data_set, owner_mark, NULL};

static jsv held(js *J, const js_class *cls, jsv node, jsv proto) {
    jsv v = js_newhost(J, cls, need_node(J, node), proto);
    js_set(J, v, "\x01node", node);
    return v;
}

HOOK(n_style) { return held(J, &style_class, ARG(0), ARG(1)); }
HOOK(n_computed) { return held(J, &computed_class, ARG(0), ARG(1)); }
HOOK(n_data) { return held(J, &data_class, ARG(0), js_undef()); }

HOOK(n_focus) {
    page_t *p = page_of(J);
    dnode_t *n = NODE(0);
    if (js_truthy(ARG(1))) page_focus(p, n);
    else if (p->doc->focus == n) page_focus(p, NULL);
    return js_undef();
}

HOOK(n_scroll) { return js_num(page_of(J)->scroll); }
HOOK(n_set_scroll) { page_t *p = page_of(J); fresh_layout(J); p->calls->scroll(p->w, NUM(0)); return js_undef(); }
HOOK(n_url) { return js_str(J, page_of(J)->doc->url); }
HOOK(n_alert) { page_t *p = page_of(J); p->calls->tell(p->w, TEXT(0)); return js_undef(); }
HOOK(n_write) { page_write(page_of(J), TEXT(0)); return js_undef(); }
HOOK(n_act) { page_click(page_of(J), NODE(0)); return js_undef(); }
HOOK(n_hit) { page_t *p = page_of(J); fresh_layout(J); return wrap(J, page_hit(p->doc, NUM(0), NUM(1), p->scroll)); }
HOOK(n_submit) { form_submit(page_of(J), NODE(0), node_of(ARG(1))); return js_undef(); }
HOOK(n_reset) { form_reset(NODE(0)); return js_undef(); }
HOOK(n_entries) { page_t *p = page_of(J); return js_num(p->calls->entries(p->w)); }
HOOK(n_state) { page_t *p = page_of(J); return text_or_null(J, p->calls->state(p->w)); }
HOOK(n_back) { page_t *p = page_of(J); p->calls->back(p->w, NUM(0)); return js_undef(); }
HOOK(n_open) { page_go(page_of(J), TEXT(0), false, true); return js_undef(); }
HOOK(n_media) { document_t *d = page_of(J)->doc; return js_bool(css_media(TEXT(0), d->view_w, d->view_h)); }
HOOK(n_random) { u32 v; rng_bytes((u8 *)&v, sizeof v); return js_num(v); }

HOOK(n_go) {
    page_t *p = page_of(J);
    const char *to = TEXT(0);
    page_go(p, *to ? to : p->doc->url, js_truthy(ARG(1)), false);
    return js_undef();
}

HOOK(n_join) {
    const char *base = js_isstr(ARG(1)) ? js_tostr(J, argv[1]) : page_of(J)->doc->base, *link = TEXT(0);
    char *full = kmalloc(URL_MAX);
    url_join(base, link, full, URL_MAX);
    jsv v = js_str(J, full);
    kfree(full);
    return v;
}

HOOK(n_push) {
    page_t *p = page_of(J);
    const char *state = TEXT(0), *to = TEXT(1);
    char *full = kmalloc(URL_MAX);
    url_t a, b;
    url_join(p->doc->base, to, full, URL_MAX);
    bool same = !*to || (url_split(full, &a) && url_split(p->doc->url, &b) && a.secure == b.secure && a.port == b.port && !strcmp(a.host, b.host));
    if (same && *to) strlcpy(p->doc->url, full, sizeof p->doc->url);
    kfree(full);
    if (!same) return js_throw_error(J, "Error", "a page may only change its address within its own site");
    p->calls->moved(p->w, state, js_truthy(ARG(2)));
    return js_undef();
}

HOOK(n_cookie) {
    url_t u;
    char *out = kmalloc(4096);
    *out = 0;
    if (url_split(page_of(J)->doc->url, &u)) cookie_get(&u, true, FROM_HERE, out, 4096);
    jsv v = js_str(J, out);
    kfree(out);
    return v;
}

HOOK(n_set_cookie) {
    url_t u;
    if (url_split(page_of(J)->doc->url, &u)) cookie_set(&u, TEXT(0), true);
    return js_undef();
}

HOOK(n_send) {
    trip_t t = {0};
    const char *method = TEXT(1);
    static const char *const known[] = {"GET", "POST", "PUT", "DELETE", "PATCH", "HEAD", "OPTIONS"};
    for (int i = 0; i < ARRAY_LEN(known); i++) if (!strcasecmp(method, known[i])) t.method = known[i];
    if (!t.method) return js_throw_error(J, "TypeError", "this request method is not supported");
    t.url = strdup(TEXT(2));
    t.headers = strdup(TEXT(3));
    t.type = strdup(TEXT(4));
    if (js_isstr(ARG(5))) { t.body = strdup(TEXT(5)); t.len = strlen(t.body); }
    page_queue(page_of(J), NUM(0), &t);
    return js_undef();
}

typedef struct { js *J; jsv list; } pairs_t;

static void add_pair(void *ctx, const char *name, const char *value) {
    pairs_t *p = ctx;
    jsv pair = js_newarray(p->J);
    js_push(p->J, pair, js_str(p->J, name));
    js_push(p->J, pair, js_str(p->J, value));
    js_push(p->J, p->list, pair);
}

HOOK(n_fields) {
    pairs_t p = {J, js_newarray(J)};
    form_fields(NODE(0), node_of(ARG(1)), add_pair, &p);
    return p.list;
}

typedef struct { char *site, *key, *value; u8 kind; } stored_t;
static stored_t store[STORE_ENTRIES];

static void site_of(js *J, char *out, int size) {
    url_t u;
    if (url_split(page_of(J)->doc->url, &u)) snprintf(out, size, "%s:%u", u.host, u.port);
    else strlcpy(out, "gamma", size);
}

static stored_t *stored(js *J, int kind, const char *key) {
    char site[280];
    site_of(J, site, sizeof site);
    for (int i = 0; i < STORE_ENTRIES; i++)
        if (store[i].key && store[i].kind == kind && !strcmp(store[i].site, site) && !strcmp(store[i].key, key)) return &store[i];
    return NULL;
}

static void forget(stored_t *s) {
    kfree(s->site);
    kfree(s->key);
    kfree(s->value);
    memset(s, 0, sizeof *s);
}

static bool keep(js *J, int kind, const char *key, const char *value) {
    char site[280];
    usize total = strlen(value);
    site_of(J, site, sizeof site);
    stored_t *s = stored(J, kind, key);
    for (int i = 0; i < STORE_ENTRIES; i++) if (store[i].key && !strcmp(store[i].site, site)) total += strlen(store[i].value);
    if (total > STORE_LIMIT) return false;
    if (s) {
        char *fresh = strdup(value);
        kfree(s->value);
        s->value = fresh;
        return true;
    }
    for (int i = 0; i < STORE_ENTRIES && !s; i++) if (!store[i].key) s = &store[i];
    if (!s) return false;
    *s = (stored_t){strdup(site), strdup(key), strdup(value), kind};
    return true;
}

HOOK(n_item) {
    const stored_t *s = stored(J, NUM(0), TEXT(1));
    return text_or_null(J, s ? s->value : NULL);
}

HOOK(n_item_keys) {
    char site[280];
    int kind = NUM(0);
    jsv list = js_newarray(J);
    site_of(J, site, sizeof site);
    for (int i = 0; i < STORE_ENTRIES; i++) if (store[i].key && store[i].kind == kind && !strcmp(store[i].site, site)) js_push(J, list, js_str(J, store[i].key));
    return list;
}

HOOK(n_set_item) {
    int kind = NUM(0);
    if (js_isstr(ARG(2))) return js_bool(keep(J, kind, TEXT(1), TEXT(2)));
    if (js_isstr(ARG(1))) {
        stored_t *s = stored(J, kind, TEXT(1));
        if (s) forget(s);
        return js_bool(true);
    }
    char site[280];
    site_of(J, site, sizeof site);
    for (int i = 0; i < STORE_ENTRIES; i++) if (store[i].key && store[i].kind == kind && !strcmp(store[i].site, site)) forget(&store[i]);
    return js_bool(true);
}

static bool store_get(js *J, jsv self, void *ptr, const char *key, jsv *out) {
    const stored_t *s = stored(J, (int)(uptr)ptr - 1, key);
    if (!s) return false;
    *out = js_str(J, s->value);
    return true;
}

static bool store_set(js *J, jsv self, void *ptr, const char *key, jsv v) {
    if (!keep(J, (int)(uptr)ptr - 1, key, js_tostr(J, v))) js_throw_error(J, "Error", "the storage for this site is full");
    return true;
}
static const js_class store_class = {"Storage", store_get, store_set, NULL, NULL};

HOOK(n_storage) { return js_newhost(J, &store_class, (void *)(uptr)(NUM(0) + 1), ARG(1)); }

HOOK(n_document) {
    dnode_t *root = page_of(J)->doc->root;
    jsv v = js_newhost(J, &node_class, root, ARG(0));
    root->script = v.u.o;
    return v;
}

static u32 mix(u32 under, u32 c, u32 alpha) {
    u32 a = (c >> 24) * alpha / 255, ua = under >> 24;
    if (a == 255 || (a && !ua)) return a << 24 | (c & 0xFFFFFF);
    if (!a) return under;
    u32 out = a + ua * (255 - a) / 255, r = 0;
    for (int k = 0; k < 24; k += 8) r |= ((c >> k & 255) * a + (under >> k & 255) * (ua * (255 - a) / 255)) / out << k;
    return out << 24 | r;
}

static dnode_t *canvas_of(js *J, jsv v) {
    dnode_t *n = need_node(J, v);
    if (n->tag != TAG_canvas) js_throw_error(J, "TypeError", "this is not a canvas");
    if (!n->canvas) size_canvas(n);
    return n;
}

static u32 color_of(js *J, jsv v, bool *clear) {
    u32 c = 0xFF000000;
    *clear = v.t == JS_NULL;
    if (!*clear) css_color(js_tostr(J, v), &c);
    return c;
}

static void span(dnode_t *n, int y, int x0, int x1, u32 c, u32 alpha, bool clear) {
    if (y < 0 || y >= n->canvas_h) return;
    x0 = MAX(x0, 0);
    x1 = MIN(x1, n->canvas_w);
    u32 *row = n->canvas + (usize)y * n->canvas_w;
    for (int x = x0; x < x1; x++) row[x] = clear ? 0 : mix(row[x], c, alpha);
}

typedef struct { double *xy; int *ends; int npoints, nshapes; } shape_t;

static shape_t read_shape(js *J, jsv paths) {
    shape_t s = {0};
    int n = js_length(J, paths), total = 0;
    for (int i = 0; i < n; i++) total += js_length(J, js_index(J, paths, i)) / 2;
    s.xy = kmalloc((total + 1) * 2 * sizeof(double));
    s.ends = kmalloc((n + 1) * sizeof(int));
    for (int i = 0; i < n; i++) {
        jsv path = js_index(J, paths, i);
        int len = js_length(J, path) / 2;
        for (int k = 0; k < len && s.npoints < total; k++, s.npoints++) {
            jsv x = js_index(J, path, k * 2), y = js_index(J, path, k * 2 + 1);
            s.xy[s.npoints * 2] = clamp_num(x.t == JS_NUM ? x.u.n : 0);
            s.xy[s.npoints * 2 + 1] = clamp_num(y.t == JS_NUM ? y.u.n : 0);
        }
        s.ends[s.nshapes++] = s.npoints;
    }
    return s;
}

static void shape_free(shape_t *s) { kfree(s->xy); kfree(s->ends); }

static void fill_shape(dnode_t *n, const shape_t *s, u32 c, u32 alpha, bool clear) {
    double low = 1e9, high = -1e9;
    for (int i = 0; i < s->npoints; i++) { low = MIN(low, s->xy[i * 2 + 1]); high = MAX(high, s->xy[i * 2 + 1]); }
    int y0 = (int)MAX(low, 0), y1 = (int)MIN(high + 1, n->canvas_h);
    typedef struct { double x; int way; } cross_t;
    cross_t *hits = kmalloc((s->npoints + 1) * sizeof *hits);
    for (int y = y0; y < y1; y++) {
        double mid = y + 0.5;
        int count = 0, start = 0, wind = 0;
        for (int k = 0; k < s->nshapes; start = s->ends[k++])
            for (int i = start; i < s->ends[k]; i++) {
                const double *a = &s->xy[i * 2], *b = &s->xy[(i + 1 < s->ends[k] ? i + 1 : start) * 2];
                if ((a[1] <= mid) == (b[1] <= mid)) continue;
                cross_t hit = {a[0] + (mid - a[1]) * (b[0] - a[0]) / (b[1] - a[1]), a[1] < b[1] ? 1 : -1};
                int at = count++;
                for (; at > 0 && hits[at - 1].x > hit.x; at--) hits[at] = hits[at - 1];
                hits[at] = hit;
            }
        for (int i = 0; i + 1 < count; i++) {
            wind += hits[i].way;
            if (wind) span(n, y, (int)(clamp_num(hits[i].x) + 0.5), (int)(clamp_num(hits[i + 1].x) + 0.5), c, alpha, clear);
        }
    }
    kfree(hits);
    n->doc->dirty |= DIRTY_LAYOUT;
}

static u32 alpha_of(js *J, jsv v) { double a = js_tonum(J, v); return a >= 1 ? 255 : a > 0 ? (u32)(a * 255) : 0; }

HOOK(n_fill) {
    dnode_t *n = canvas_of(J, ARG(0));
    bool clear;
    u32 c = color_of(J, ARG(2), &clear), alpha = alpha_of(J, ARG(3));
    shape_t s = read_shape(J, ARG(1));
    fill_shape(n, &s, c, alpha, clear);
    shape_free(&s);
    return js_undef();
}

static double root(double v) {
    double r = v > 1 ? v : 1;
    for (int i = 0; i < 40; i++) r = (r + v / r) / 2;
    return r;
}

HOOK(n_stroke) {
    dnode_t *n = canvas_of(J, ARG(0));
    bool clear;
    u32 c = color_of(J, ARG(2), &clear), alpha = alpha_of(J, ARG(3));
    double half = clamp_num(js_tonum(J, ARG(4))) / 2;
    half = half < 0.5 ? 0.5 : half;
    shape_t s = read_shape(J, ARG(1));
    for (int k = 0, i = 0; k < s.nshapes; i = s.ends[k++])
        for (; i + 1 < s.ends[k]; i++) {
            const double *a = &s.xy[i * 2], *b = a + 2;
            double dx = b[0] - a[0], dy = b[1] - a[1], len = root(dx * dx + dy * dy);
            if (len < 0.01) continue;
            dx = dx / len * half;
            dy = dy / len * half;
            double join = half > 1 ? 0.5 : 0;
            double xy[8] = {a[0] + dy - dx * join, a[1] - dx - dy * join, b[0] + dy + dx * join, b[1] - dx + dy * join, b[0] - dy + dx * join, b[1] + dx + dy * join, a[0] - dy - dx * join, a[1] + dx - dy * join};
            int end = 4;
            shape_t line = {xy, &end, 4, 1};
            fill_shape(n, &line, c, alpha, clear);
        }
    shape_free(&s);
    return js_undef();
}

static const font_t *canvas_font(const char *css) {
    style_t s = {.font = 10};
    for (const char *t = css; *t; t++)
        if (isdigit(*t)) {
            int v = (int)atoi64(t);
            while (isdigit(*t) || *t == '.') t++;
            if (starts_with(t, "px") || starts_with(t, "pt") || starts_with(t, "em")) { s.font = *t == 'e' ? v * 16 : v; break; }
        }
    s.bold = strstr(css, "bold") || strstr(css, "700");
    s.italic = strstr(css, "italic") != NULL;
    s.mono = strstr(css, "monospace") || strstr(css, "ourier") || strstr(css, "onsolas");
    return web_font(&s);
}

HOOK(n_text_width) { return js_num(gfx_text_w(canvas_font(TEXT(0)), TEXT(1))); }

HOOK(n_letters) {
    dnode_t *n = canvas_of(J, ARG(0));
    const char *s = TEXT(1), *base = TEXT(5);
    const font_t *f = canvas_font(TEXT(4));
    bool clear;
    int x = NUM(2), y = NUM(3), w = MIN(gfx_text_w(f, s) + 4, 4096), h = f->height;
    u32 c = color_of(J, ARG(6), &clear), alpha = alpha_of(J, ARG(7));
    y -= !strcmp(base, "top") || !strcmp(base, "hanging") ? 0 : !strcmp(base, "middle") ? h / 2 : !strcmp(base, "bottom") ? h : f->ascent;
    u32 *cover = kmalloc_try((usize)w * h * 4);
    if (!cover) return js_undef();
    memset(cover, 0, (usize)w * h * 4);
    gfx_target(cover, w, h);
    gfx_text(f, 2, 0, s, 0xFFFFFF);
    gfx_target(NULL, 0, 0);
    for (int j = 0; j < h; j++)
        for (int i = 0; i < w; i++) {
            int px = x - 2 + i, py = y + j;
            u32 k = cover[(usize)j * w + i] & 255;
            if (k && px >= 0 && py >= 0 && px < n->canvas_w && py < n->canvas_h) {
                u32 *to = &n->canvas[(usize)py * n->canvas_w + px];
                *to = mix(*to, c, k * alpha / 255);
            }
        }
    kfree(cover);
    n->doc->dirty |= DIRTY_LAYOUT;
    return js_undef();
}

HOOK(n_picture) {
    dnode_t *n = canvas_of(J, ARG(0)), *from = NODE(1);
    const u32 *px = from->tag == TAG_canvas ? from->canvas : from->picture ? from->picture->pixels : NULL;
    int fw = from->tag == TAG_canvas ? from->canvas_w : from->picture ? from->picture->w : 0, fh = from->tag == TAG_canvas ? from->canvas_h : from->picture ? from->picture->h : 0;
    int v[8];
    for (int i = 0; i < 8; i++) v[i] = NUM(i + 2);
    if (!px || v[2] <= 0 || v[3] <= 0 || v[6] <= 0 || v[7] <= 0) return js_undef();
    for (int y = MAX(v[5], 0); y < MIN(v[5] + v[7], n->canvas_h); y++)
        for (int x = MAX(v[4], 0); x < MIN(v[4] + v[6], n->canvas_w); x++) {
            int sx = v[0] + (int)((i64)(x - v[4]) * v[2] / v[6]), sy = v[1] + (int)((i64)(y - v[5]) * v[3] / v[7]);
            if (sx < 0 || sy < 0 || sx >= fw || sy >= fh) continue;
            u32 *to = &n->canvas[(usize)y * n->canvas_w + x];
            *to = mix(*to, px[(usize)sy * fw + sx], 255);
        }
    n->doc->dirty |= DIRTY_LAYOUT;
    return js_undef();
}

HOOK(n_pixels) {
    dnode_t *n = canvas_of(J, ARG(0));
    int x0 = NUM(1), y0 = NUM(2), w = NUM(3), h = NUM(4);
    if (w <= 0 || h <= 0 || (i64)w * h > 1 << 20) return js_throw_error(J, "RangeError", "this piece of the canvas is too large to read");
    jsv list = js_newarray(J);
    for (int y = y0; y < y0 + h; y++)
        for (int x = x0; x < x0 + w; x++) {
            u32 c = x >= 0 && y >= 0 && x < n->canvas_w && y < n->canvas_h ? n->canvas[(usize)y * n->canvas_w + x] : 0;
            js_push(J, list, js_num(c >> 16 & 255));
            js_push(J, list, js_num(c >> 8 & 255));
            js_push(J, list, js_num(c & 255));
            js_push(J, list, js_num(c >> 24));
        }
    return list;
}

HOOK(n_put_pixels) {
    dnode_t *n = canvas_of(J, ARG(0));
    int x0 = NUM(1), y0 = NUM(2), w = NUM(3), h = NUM(4), len = js_length(J, ARG(5));
    for (int i = 0; i + 3 < len && w > 0 && i / 4 < w * h; i += 4) {
        int x = x0 + i / 4 % w, y = y0 + i / 4 / w;
        u32 c[4];
        for (int k = 0; k < 4; k++) c[k] = (u32)CLAMP((int)clamp_num(js_tonum(J, js_index(J, ARG(5), i + k))), 0, 255);
        if (x >= 0 && y >= 0 && x < n->canvas_w && y < n->canvas_h) n->canvas[(usize)y * n->canvas_w + x] = c[3] << 24 | c[0] << 16 | c[1] << 8 | c[2];
    }
    n->doc->dirty |= DIRTY_LAYOUT;
    return js_undef();
}

static const struct { const char *name; js_native run; int args; } natives[] = {
    {"type", n_type, 1}, {"name", n_name, 1}, {"parent", n_parent, 1}, {"first", n_first, 1}, {"last", n_last, 1}, {"next", n_next, 1}, {"prev", n_prev, 1},
    {"kids", n_kids, 2}, {"contains", n_contains, 2}, {"before", n_before, 2}, {"after", n_after, 2}, {"root", n_root, 0}, {"find", n_find, 1}, {"byId", n_byid, 1},
    {"script", n_script, 0}, {"focused", n_focused, 0}, {"make", n_make, 2}, {"text", n_text, 1}, {"setText", n_set_text, 2}, {"insert", n_insert, 3}, {"remove", n_remove, 1},
    {"attr", n_attr, 2}, {"setAttr", n_set_attr, 3}, {"delAttr", n_del_attr, 2}, {"attrs", n_attrs, 1}, {"clone", n_clone, 2}, {"html", n_html, 2}, {"setHtml", n_set_html, 2},
    {"matches", n_matches, 2}, {"query", n_query, 3}, {"value", n_value, 1}, {"setValue", n_set_value, 2}, {"kind", n_kind, 1}, {"checked", n_checked, 1},
    {"setChecked", n_set_checked, 2}, {"choice", n_choice, 1}, {"setChoice", n_set_choice, 2}, {"rect", n_rect, 1}, {"view", n_view, 0}, {"natural", n_natural, 1},
    {"css", n_css, 2}, {"decl", n_decl, 2}, {"setDecl", n_set_decl, 3}, {"style", n_style, 2}, {"computed", n_computed, 2}, {"data", n_data, 1}, {"focus", n_focus, 2},
    {"scroll", n_scroll, 0}, {"setScroll", n_set_scroll, 1}, {"url", n_url, 0}, {"alert", n_alert, 1}, {"write", n_write, 1}, {"act", n_act, 1}, {"hit", n_hit, 2},
    {"submit", n_submit, 2}, {"reset", n_reset, 1}, {"entries", n_entries, 0}, {"state", n_state, 0}, {"back", n_back, 1}, {"open", n_open, 1}, {"media", n_media, 1},
    {"random", n_random, 0}, {"go", n_go, 2}, {"join", n_join, 2}, {"push", n_push, 3}, {"cookie", n_cookie, 0}, {"setCookie", n_set_cookie, 1}, {"send", n_send, 6},
    {"fields", n_fields, 2}, {"item", n_item, 2}, {"setItem", n_set_item, 3}, {"itemKeys", n_item_keys, 1}, {"storage", n_storage, 2}, {"document", n_document, 1},
    {"fill", n_fill, 4}, {"stroke", n_stroke, 5}, {"textWidth", n_text_width, 2}, {"letters", n_letters, 8}, {"picture", n_picture, 10}, {"pixels", n_pixels, 5},
    {"putPixels", n_put_pixels, 6}};

static const char library[] = {
#embed "page.js"
    , 0};

static bool named_element(js *J, void *u, const char *name, jsv *out) {
    dnode_t *n = doc_by_id(((page_t *)u)->doc, name);
    if (n) *out = wrap(J, n);
    return n != NULL;
}

static void print(void *u, int level, const char *text) {
    page_t *p = u;
    if (level < 2) return;
    klog("page script: %.300s", text);
    p->calls->status(p->w, text);
}

static double clock_now(void *u) {
    static double started;
    if (!started) {
        datetime_t d;
        rtc_read(&d);
        started = js_make_time(d.year, d.month - 1, d.day, d.hour, d.min, d.sec, 0) - (double)now_ms();
    }
    return started + (double)now_ms();
}

static void forget_wrappers(page_t *p) { for (dnode_t *n = p->doc->all; n; n = n->all) n->script = NULL; }

static void add_natives(js *J, void *ctx) {
    page_t *p = ctx;
    jsv native = js_newobject(J);
    p->native = native.u.o;
    js_set(J, js_global(J), "__native", native);
    for (int i = 0; i < ARRAY_LEN(natives); i++) js_set(J, native, natives[i].name, js_func(J, natives[i].name, natives[i].run, natives[i].args));
}

bool script_start(page_t *p) {
    if (p->J) return true;
    u64 spare = (heap_total() - heap_used()) / 2;
    js_host host = {.u = p, .print = print, .now = clock_now, .mark_roots = mark_roots, .missing = named_element, .stack_base = __builtin_frame_address(0),
                    .one_chance = true, .mem_limit = spare < SCRIPT_MEMORY ? (usize)spare : SCRIPT_MEMORY};
    p->native = NULL;
    p->J = js_new(&host);
    if (!p->J) { p->calls->status(p->w, "There is not enough memory for this page's scripts"); return false; }
    if (!js_do(p->J, add_natives, p) && !js_eval(p->J, library, "gamma:page")) return true;
    klog("browser: the page library did not start: %s", js_last_error(p->J));
    script_end(p);
    return false;
}

void script_end(page_t *p) {
    if (!p->J) return;
    js *J = p->J;
    js_free(J);
    p->J = NULL;
    p->native = NULL;
    forget_wrappers(p);
}

void script_run(page_t *p, dnode_t *n, const char *src, const char *name) {
    dnode_t *was = p->script;
    p->script = n;
    js_eval(p->J, src, name);
    p->script = was;
    js_run_jobs(p->J);
}

static void key_names(const key_t *k, char *name, char *code, int size) {
    static const struct { int key; const char *name; } known[] = {
        {K_ESC, "Escape"}, {K_BACKSPACE, "Backspace"}, {K_TAB, "Tab"}, {K_ENTER, "Enter"}, {K_UP, "ArrowUp"}, {K_DOWN, "ArrowDown"}, {K_LEFT, "ArrowLeft"},
        {K_RIGHT, "ArrowRight"}, {K_HOME, "Home"}, {K_END, "End"}, {K_PGUP, "PageUp"}, {K_PGDN, "PageDown"}, {K_INSERT, "Insert"}, {K_DELETE, "Delete"}};
    *name = *code = 0;
    for (int i = 0; i < ARRAY_LEN(known); i++) if (known[i].key == k->key) { strlcpy(name, known[i].name, size); strlcpy(code, name, size); }
    if (*name) return;
    if (k->key >= K_F1 && k->key <= K_F12) { snprintf(name, size, "F%d", k->key - K_F1 + 1); strlcpy(code, name, size); return; }
    if (k->key < ' ' || k->key >= K_UP) { strlcpy(name, "Unidentified", size); return; }
    name[0] = k->key;
    name[1] = 0;
    if (k->key == ' ') strlcpy(code, "Space", size);
    else if (isalpha(k->key)) snprintf(code, size, "Key%c", toupper(k->key));
    else if (isdigit(k->key)) snprintf(code, size, "Digit%c", k->key);
}

static int old_code(const key_t *k) {
    static const u8 codes[] = {38, 40, 37, 39, 36, 35, 33, 34, 45, 46};
    if (k->key >= K_UP && k->key <= K_DELETE) return codes[k->key - K_UP];
    if (k->key >= K_F1 && k->key <= K_F12) return 112 + k->key - K_F1;
    return toupper(k->key);
}

static void put_num(js *J, jsv o, const char *name, int v) { js_set(J, o, name, js_num(v)); }

static jsv details(js *J, page_t *p, dnode_t *n, const char *type, const input_t *in) {
    static const char *const quiet[] = {"focus", "blur", "mouseenter", "mouseleave", "load", "error", "toggle"};
    static const char *const fixed[] = {"input", "change", "focus", "blur", "focusin", "focusout", "load", "error", "toggle"};
    jsv o = js_newobject(J);
    bool bubbles = true, cancel = true;
    for (int i = 0; i < ARRAY_LEN(quiet); i++) if (!strcmp(type, quiet[i])) bubbles = false;
    for (int i = 0; i < ARRAY_LEN(fixed); i++) if (!strcmp(type, fixed[i])) cancel = false;
    js_set(J, o, "bubbles", js_bool(bubbles));
    js_set(J, o, "cancelable", js_bool(cancel));
    js_set(J, o, "composed", js_bool(true));
    if (!in) return o;
    put_num(J, o, "clientX", in->x);
    put_num(J, o, "clientY", in->y);
    put_num(J, o, "pageX", in->x);
    put_num(J, o, "pageY", in->y + p->scroll);
    put_num(J, o, "screenX", in->x);
    put_num(J, o, "screenY", in->y);
    put_num(J, o, "offsetX", in->x - n->x);
    put_num(J, o, "offsetY", in->y + p->scroll - n->y);
    put_num(J, o, "button", in->button);
    put_num(J, o, "buttons", !strcmp(type, "mousedown") || !strcmp(type, "pointerdown") ? 1 : 0);
    put_num(J, o, "detail", !strcmp(type, "click"));
    js_set(J, o, "shiftKey", js_bool(in->mods & MOD_SHIFT));
    js_set(J, o, "ctrlKey", js_bool(in->mods & MOD_CTRL));
    js_set(J, o, "altKey", js_bool(in->mods & MOD_ALT));
    if (!in->key) return o;
    char name[16], code[16];
    key_names(in->key, name, code, sizeof name);
    js_set(J, o, "key", js_str(J, name));
    js_set(J, o, "code", js_str(J, code));
    int number = !strcmp(type, "keypress") ? in->key->key : old_code(in->key);
    put_num(J, o, "keyCode", number);
    put_num(J, o, "which", number);
    return o;
}

typedef struct { page_t *p; dnode_t *n; const char *type, *kind; const input_t *in; bool on; } fire_t;

static void fire_task(js *J, void *ctx) {
    fire_t *f = ctx;
    jsv out = js_undef(), args[4] = {wrap(J, f->n), js_str(J, f->type), js_str(J, f->kind), details(J, f->p, f->n, f->type, f->in)};
    if (!js_call(J, js_get(J, native_of(J), "fire"), js_undef(), 4, args, &out)) f->on = js_truthy(out);
}

bool script_fire(page_t *p, dnode_t *n, const char *type, const char *kind, const input_t *in) {
    fire_t f = {p, n, type, kind, in, true};
    if (p->J && !p->cancel) js_do(p->J, fire_task, &f);
    return f.on;
}

typedef struct { const char *what, *a, *b; } tell_t;

static void tell_task(js *J, void *ctx) {
    const tell_t *t = ctx;
    jsv args[3] = {js_str(J, t->what), js_str(J, t->a ? t->a : ""), js_str(J, t->b ? t->b : "")};
    js_call(J, js_get(J, native_of(J), "tell"), js_undef(), 3, args, NULL);
}

void script_tell(page_t *p, const char *what, const char *a, const char *b) {
    tell_t t = {what, a, b};
    if (p->J && !p->cancel) js_do(p->J, tell_task, &t);
}

typedef struct { int id, status, len; const char *url, *type, *body; } done_t;

static void done_task(js *J, void *ctx) {
    const done_t *d = ctx;
    jsv args[5] = {js_num(d->id), js_num(d->status), js_str(J, d->url), js_str(J, d->type), js_strn(J, d->body, d->len)};
    js_call(J, js_get(J, native_of(J), "done"), js_undef(), 5, args, NULL);
}

void script_done(page_t *p, int id, int status, const char *url, const char *type, const char *body, int len) {
    done_t d = {id, status, len, url, type, body};
    if (p->J) js_do(p->J, done_task, &d);
}

void script_turn(page_t *p) { if (p->J) js_run_jobs(p->J); }

void script_sweep(page_t *p) {
    if (p->J) js_gc(p->J);
    doc_sweep(p->doc);
}
