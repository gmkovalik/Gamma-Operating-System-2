#include "page.h"

#define PART_MARK "----GammaFormPart7d41b838"

dnode_t *form_of(dnode_t *n) {
    const char *id = attr_get(n, "form");
    dnode_t *f = id ? doc_by_id(n->doc, id) : node_parent_tag(n, TAG_form);
    return f && f->tag == TAG_form ? f : NULL;
}

static bool is_field(const dnode_t *n) { return control_is(n) || n->tag == TAG_button; }
static bool same(const char *a, const char *b) { return a && !strcasecmp(a, b); }

void form_fields(dnode_t *form, dnode_t *by, field_fn add, void *ctx) {
    document_t *d = form->doc;
    for (dnode_t *n = d->root; n; n = node_after(n, d->root)) {
        if (!is_field(n) || form_of(n) != form || attr_get(n, "disabled")) continue;
        const char *name = attr_get(n, "name"), *kind = control_kind(n);
        bool tick = same(kind, "checkbox") || same(kind, "radio");
        bool press = n->tag == TAG_button || same(kind, "submit") || same(kind, "button") || same(kind, "reset") || same(kind, "image");
        if (!name || !*name || same(kind, "file")) continue;
        if ((press && n != by) || (tick && !control_checked(n))) continue;
        if (n->tag == TAG_select && !select_option(n, 0, NULL)) continue;
        const char *value = n->tag == TAG_button ? attr_get(n, "value") : control_value(n);
        add(ctx, name, value ? value : "");
    }
}

static void encoded(textbuf_t *b, const char *s) {
    char before = 0;
    for (; *s; before = *s++) {
        char hex[4];
        if (isalnum(*s) || strchr("*-._", *s)) tb_add(b, s, 1);
        else if (*s == ' ') tb_str(b, "+");
        else if (*s == '\n' && before != '\r') tb_str(b, "%0D%0A");
        else { snprintf(hex, sizeof hex, "%%%02X", (u8)*s); tb_str(b, hex); }
    }
}

static void add_pair(void *ctx, const char *name, const char *value) {
    textbuf_t *b = ctx;
    if (b->len) tb_str(b, "&");
    encoded(b, name);
    tb_str(b, "=");
    encoded(b, value);
}

static void add_part(void *ctx, const char *name, const char *value) {
    textbuf_t *b = ctx;
    tb_str(b, "--" PART_MARK "\r\nContent-Disposition: form-data; name=\"");
    for (const char *s = name; *s; s++) {
        if (*s == '"') tb_str(b, "%22");
        else if (*s != '\r' && *s != '\n') tb_add(b, s, 1);
    }
    tb_str(b, "\"\r\n\r\n");
    tb_str(b, value);
    tb_str(b, "\r\n");
}

static const char *either(dnode_t *by, const char *own, dnode_t *form, const char *name) {
    const char *v = by ? attr_get(by, own) : NULL;
    return v ? v : attr_get(form, name);
}

static void send_to(page_t *p, trip_t *t) {
    if (strlen(t->url) >= URL_MAX) p->calls->tell(p->w, "This form has too much text to send");
    else p->calls->go(p->w, t);
}

void form_submit(page_t *p, dnode_t *form, dnode_t *by) {
    const char *action = either(by, "formaction", form, "action"), *method = either(by, "formmethod", form, "method");
    const char *coding = either(by, "formenctype", form, "enctype");
    if (same(method, "dialog")) return;
    bool post = same(method, "post"), parts = post && same(coding, "multipart/form-data");
    textbuf_t data = {0}, full = {0};
    form_fields(form, by, parts ? add_part : add_pair, &data);
    if (parts) tb_str(&data, "--" PART_MARK "--\r\n");

    char *url = kmalloc(URL_MAX);
    url_join(p->doc->base, action ? action : "", url, URL_MAX);
    char *hash = strchr(url, '#');
    if (hash) *hash = 0;
    trip_t t = {.url = url, .method = "GET", .new_window = same(attr_get(form, "target"), "_blank")};
    if (post) {
        t.method = "POST";
        t.body = data.s ? data.s : "";
        t.len = data.len;
        t.type = parts ? "multipart/form-data; boundary=" PART_MARK : "application/x-www-form-urlencoded";
    }
    else {
        char *query = strchr(url, '?');
        if (query) *query = 0;
        tb_str(&full, url);
        tb_str(&full, "?");
        if (data.s) tb_str(&full, data.s);
        t.url = full.s;
    }
    send_to(p, &t);
    kfree(full.s);
    kfree(data.s);
    kfree(url);
}

void form_reset(dnode_t *form) {
    document_t *d = form->doc;
    for (dnode_t *n = d->root; n; n = node_after(n, d->root)) {
        if (!is_field(n) || form_of(n) != form) continue;
        n->changed_value = n->checked = false;
        n->choice = -1;
        n->caret = 0;
    }
    d->dirty |= DIRTY_LAYOUT | DIRTY_STYLE;
}
