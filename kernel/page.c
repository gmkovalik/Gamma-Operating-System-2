#include "page.h"

extern const char web_sheet[];

#define SHEET_DEPTH 4
#define WORK_MS 12
#define SWEEP_MORE 4000

static bool is_web(const char *url) { return !strncasecmp(url, "http://", 7) || !strncasecmp(url, "https://", 8); }

static bool safe_mix(const page_t *p, const char *url) { return strncasecmp(p->doc->url, "https://", 8) || strncasecmp(url, "http://", 7); }

page_t *page_new(const page_calls_t *calls, window_t *w, int view_w, int view_h) {
    page_t *p = kcalloc(sizeof *p);
    p->calls = calls;
    p->w = w;
    p->doc = doc_new("about:blank");
    p->doc->view_w = view_w;
    p->doc->view_h = view_h;
    p->last_job = &p->jobs;
    p->loaded = true;
    css_add(p->doc, web_sheet, "", FROM_BROWSER);
    return p;
}

static void trip_free(trip_t *t) {
    kfree(t->url);
    kfree(t->type);
    kfree(t->body);
    kfree(t->headers);
}

static void drop_scripts(script_t *s) {
    for (script_t *next; s; s = next) { next = s->next; kfree(s); }
}

void page_free(page_t *p) {
    if (!p) return;
    page_forget(p, true);
    script_end(p);
    if (p->parsing) parse_end(&p->parser);
    for (job_t *j = p->jobs, *next; j; j = next) { next = j->next; trip_free(&j->trip); kfree(j); }
    for (text_file_t *f = p->files, *next; f; f = next) { next = f->next; kfree(f->url); kfree(f->text); kfree(f); }
    drop_scripts(p->late);
    drop_scripts(p->written);
    doc_free(p->doc);
    kfree(p);
}

static int unhex(char c) { return isdigit(c) ? c - '0' : tolower(c) >= 'a' && tolower(c) <= 'f' ? tolower(c) - 'a' + 10 : -1; }

static int six_bits(int c) {
    if (c >= 'A' && c <= 'Z') return c - 'A';
    if (c >= 'a' && c <= 'z') return c - 'a' + 26;
    return isdigit(c) ? c - '0' + 52 : c == '+' || c == '-' ? 62 : c == '/' || c == '_' ? 63 : -1;
}

static char *data_url(const char *url, int *len) {
    const char *comma = strchr(url, ',');
    if (!comma) return NULL;
    bool coded = comma - url > 7 && !strncasecmp(comma - 7, ";base64", 7);
    char *out = kmalloc(strlen(comma) + 4);
    int n = 0, have = 0;
    u32 bits = 0;
    for (const char *s = comma + 1; *s; s++) {
        int c = (u8)*s;
        if (c == '%' && unhex(s[1]) >= 0 && unhex(s[2]) >= 0) { c = unhex(s[1]) * 16 + unhex(s[2]); s += 2; }
        if (!coded) { out[n++] = c; continue; }
        int v = six_bits(c);
        if (v < 0) continue;
        bits = bits << 6 | v;
        have += 6;
        if (have >= 8) { have -= 8; out[n++] = bits >> have; }
    }
    out[n] = 0;
    *len = n;
    return out;
}

static char *load(page_t *p, const char *url, int *len) {
    if (starts_with(url, "data:")) return data_url(url, len);
    if (!is_web(url)) {
        file_t *f = is_web(p->doc->url) ? NULL : fs_find(url);
        if (!f || fs_private(f->name)) return NULL;
        char *copy = kmalloc(f->size + 1);
        memcpy(copy, f->data, f->size);
        copy[f->size] = 0;
        *len = f->size;
        return copy;
    }
    http_ask_t ask = {.method = "GET", .url = url, .from = p->doc->url, .cancel = &p->cancel};
    http_reply_t *r = kmalloc(sizeof *r);
    int status = http_fetch(&ask, r);
    char *body = r->body;
    *len = r->len;
    if (status < 200 || status >= 300) {
        klog("browser: %s: %s", url, status < 0 ? r->err : "not found");
        kfree(body);
        body = NULL;
    }
    kfree(r);
    return body;
}

static const char *text_file(page_t *p, const char *url, bool may_load) {
    for (text_file_t *f = p->files; f; f = f->next) if (!strcmp(f->url, url)) return f->text;
    if (!may_load) { p->waiting_sheets = true; return NULL; }
    int len;
    char *text = safe_mix(p, url) ? load(p, url, &len) : NULL;
    text_file_t *f = kcalloc(sizeof *f);
    f->url = strdup(url);
    f->text = text;
    f->next = p->files;
    p->files = f;
    return text;
}

static const char *after_space(const char *s) {
    for (;;) {
        while (isspace(*s)) s++;
        if (s[0] != '/' || s[1] != '*') return s;
        const char *end = strstr(s + 2, "*/");
        if (!end) return s + strlen(s);
        s = end + 2;
    }
}

static const char *rule_end(const char *s) {
    char quote = 0;
    for (; *s && (quote || *s != ';'); s++) {
        if (quote) { if (*s == quote) quote = 0; }
        else if (*s == '"' || *s == '\'') quote = *s;
    }
    return s;
}

static void add_sheet(page_t *p, const char *text, const char *base, bool may_load, int depth);

static void add_import(page_t *p, const char *s, const char *end, const char *base, bool may_load, int depth) {
    char *link = kmalloc(URL_MAX), *full = kmalloc(URL_MAX), query[128];
    int n = 0;
    const char *u = after_space(s);
    if (!strncasecmp(u, "url(", 4)) u = after_space(u + 4);
    char mark = *u == '"' || *u == '\'' ? *u++ : 0;
    while (u < end && n < URL_MAX - 1 && (mark ? *u != mark : *u != ')' && !isspace(*u))) link[n++] = *u++;
    link[n] = 0;
    while (u < end && (*u == mark || *u == ')' || isspace(*u))) u++;
    strlcpy(query, u, MIN((int)sizeof query, (int)(end - u) + 1));
    url_join(base, link, full, URL_MAX);
    const char *more = !*query || css_media(query, p->doc->view_w, p->doc->view_h) ? text_file(p, full, may_load) : NULL;
    if (more) add_sheet(p, more, full, may_load, depth + 1);
    kfree(link);
    kfree(full);
}

static void add_sheet(page_t *p, const char *text, const char *base, bool may_load, int depth) {
    const char *s = after_space(text);
    while (!strncasecmp(s, "@charset", 8) || !strncasecmp(s, "@import", 7)) {
        const char *end = rule_end(s);
        if (tolower(s[1]) == 'i' && depth < SHEET_DEPTH) add_import(p, s + 7, end, base, may_load, depth);
        s = after_space(*end ? end + 1 : end);
    }
    css_add(p->doc, s, base, FROM_PAGE);
}

static bool wanted_sheet(page_t *p, dnode_t *n) {
    if (n->tag != TAG_style && n->tag != TAG_link) return false;
    const char *media = attr_get(n, "media"), *type = attr_get(n, "type"), *rel = attr_get(n, "rel");
    if (attr_get(n, "disabled") || (type && *type && strcasecmp(type, "text/css"))) return false;
    if (n->tag == TAG_link && (!rel || !has_word(rel, "stylesheet", 10) || has_word(rel, "alternate", 9) || !attr_get(n, "href"))) return false;
    return !media || !*media || css_media(media, p->doc->view_w, p->doc->view_h);
}

static u32 mixed(u32 h, const char *s) {
    for (; s && *s; s++) h = (h ^ (u8)*s) * 16777619u;
    return h;
}

static u32 sheets_sum(page_t *p) {
    document_t *d = p->doc;
    u32 sum = 2166136261u + d->view_w;
    for (dnode_t *n = d->root; n; n = node_after(n, d->root)) {
        if (!wanted_sheet(p, n)) continue;
        if (n->tag == TAG_link) sum = mixed(sum * 31 + 1, attr_get(n, "href"));
        else for (dnode_t *t = n->first; t; t = t->next) sum = mixed(sum * 31 + 2, t->text);
    }
    return sum;
}

void page_styles(page_t *p, bool may_load) {
    document_t *d = p->doc;
    if (!(d->dirty & DIRTY_STYLE) && !p->waiting_sheets) return;
    u32 sum = sheets_sum(p);
    if (sum == p->sheets_sum && !(p->waiting_sheets && may_load)) return;
    p->sheets_sum = sum;
    p->waiting_sheets = false;

    char *full = kmalloc(URL_MAX);
    for (dnode_t *n = d->root; may_load && n && !p->cancel; n = node_after(n, d->root)) {
        if (n->tag != TAG_link || !wanted_sheet(p, n)) continue;
        url_join(d->base, attr_get(n, "href"), full, URL_MAX);
        text_file(p, full, true);
    }
    css_clear(d);
    css_add(d, web_sheet, "", FROM_BROWSER);
    for (dnode_t *n = d->root; n; n = node_after(n, d->root)) {
        if (!wanted_sheet(p, n)) continue;
        if (n->tag == TAG_style) {
            textbuf_t b = {0};
            node_text(n, &b);
            if (b.s) add_sheet(p, b.s, d->base, may_load, 0);
            kfree(b.s);
            continue;
        }
        url_join(d->base, attr_get(n, "href"), full, URL_MAX);
        const char *text = text_file(p, full, may_load);
        if (text) add_sheet(p, text, full, may_load, 0);
    }
    kfree(full);
}

static void find_base(page_t *p) {
    document_t *d = p->doc;
    dnode_t *n = doc_find_tag(d, TAG_base);
    const char *href = n ? attr_get(n, "href") : NULL;
    if (href) url_join(d->url, href, d->base, sizeof d->base);
    else strlcpy(d->base, d->url, sizeof d->base);
}

void page_layout(page_t *p) {
    if (!p->doc->dirty) return;
    page_styles(p, false);
    doc_refresh(p->doc);
}

static const char *picture_link(const dnode_t *n, char *buf, int size) {
    const char *src = attr_get(n, "src"), *set = attr_get(n, "srcset");
    if (src && *src) return src;
    if (!set) return attr_get(n, "data-src");
    while (isspace(*set)) set++;
    int k = 0;
    while (set[k] && !isspace(set[k]) && set[k] != ',' && k < size - 1) { buf[k] = set[k]; k++; }
    buf[k] = 0;
    return buf;
}

static void find_pictures(page_t *p) {
    document_t *d = p->doc;
    char *buf = kmalloc(URL_MAX);
    for (dnode_t *n = d->root; n; n = node_after(n, d->root)) {
        if (n->picture || (n->tag != TAG_img && n->tag != TAG_input)) continue;
        if (n->tag == TAG_input && strcasecmp(control_kind(n), "image")) continue;
        const char *link = picture_link(n, buf, URL_MAX);
        if (!link || !*link) continue;
        n->picture = picture_for(d, d->base, link);
        d->dirty |= DIRTY_LAYOUT;
    }
    kfree(buf);
}

static void tell_pictures(page_t *p, const picture_t *pic) {
    if (!p->J) return;
    for (dnode_t *n = p->doc->all; n; n = n->all)
        if (n->tag == TAG_img && n->picture == pic) script_fire(p, n, pic->pixels ? "load" : "error", "Event", NULL);
}

static bool one_picture(page_t *p) {
    picture_t *pic = p->doc->pictures;
    while (pic && pic->asked) pic = pic->next;
    if (!pic) return false;
    pic->asked = true;
    int len;
    char *data = load(p, pic->url, &len);
    pic->failed = !data || !picture_decode((u8 *)data, len, pic);
    kfree(data);
    p->doc->dirty |= DIRTY_LAYOUT;
    if (!p->cancel) tell_pictures(p, pic);
    return true;
}

static bool runs(const dnode_t *n) {
    static const char *const kinds[] = {"text/javascript", "application/javascript", "application/x-javascript", "text/ecmascript"};
    const char *type = attr_get(n, "type");
    if (!type || !*type) return true;
    for (int i = 0; i < ARRAY_LEN(kinds); i++) if (!strcasecmp(type, kinds[i])) return true;
    return false;
}

static char *script_text(page_t *p, dnode_t *n, char *name, int size) {
    const char *src = attr_get(n, "src");
    if (!src) {
        textbuf_t b = {0};
        node_text(n, &b);
        strlcpy(name, p->doc->url, size);
        return tb_take(&b);
    }
    int len;
    url_join(p->doc->base, src, name, size);
    char *text = safe_mix(p, name) ? load(p, name, &len) : NULL;
    if (!text) p->calls->status(p->w, "A script could not be loaded");
    return text;
}

static void run_script(page_t *p, dnode_t *n) {
    char *name = kmalloc(URL_MAX), *text = script_text(p, n, name, URL_MAX);
    if (text && !p->cancel && script_start(p)) script_run(p, n, text, name);
    if (!p->cancel && attr_get(n, "src")) script_fire(p, n, text ? "load" : "error", "Event", NULL);
    kfree(text);
    kfree(name);
}

static void later(script_t **at, dnode_t *n) {
    script_t *s = kcalloc(sizeof *s);
    s->node = n;
    while (*at) at = &(*at)->next;
    *at = s;
}

static void found_script(page_t *p, dnode_t *n) {
    if (!runs(n)) return;
    n->checked = true;
    if (attr_get(n, "src") && (attr_get(n, "defer") || attr_get(n, "async"))) { later(&p->late, n); return; }
    find_base(p);
    p->doc->dirty |= DIRTY_STYLE;
    page_styles(p, true);
    if (!p->cancel) run_script(p, n);
}

static void new_scripts(page_t *p) {
    if (!p->J) return;
    for (dnode_t *n = p->doc->root; n; n = node_after(n, p->doc->root))
        if (n->tag == TAG_script && !n->checked && n->script && runs(n) && (n->first || attr_get(n, "src"))) {
            n->checked = true;
            later(&p->late, n);
        }
}

static bool one_script(page_t *p, script_t **list) {
    script_t *s = *list;
    if (!s) return false;
    *list = s->next;
    if (node_contains(p->doc->root, s->node)) run_script(p, s->node);
    kfree(s);
    return true;
}

static bool has_handlers(document_t *d) {
    for (dnode_t *n = d->root; n; n = node_after(n, d->root))
        for (attr_t *a = n->attrs; a; a = a->next)
            if ((a->name[0] == 'o' && a->name[1] == 'n' && a->name[2]) || starts_with(a->value, "javascript:")) return true;
    return false;
}

static void finish_reading(page_t *p) {
    parse_end(&p->parser);
    p->parsing = false;
    find_base(p);
    p->doc->dirty |= DIRTY_STYLE | DIRTY_LAYOUT;
    page_styles(p, true);
    while (!p->cancel && one_script(p, &p->late)) {}
    if (!p->cancel && has_handlers(p->doc)) script_start(p);
    if (!p->cancel) script_tell(p, "ready", NULL, NULL);
}

void page_show(page_t *p, const char *url, const char *html, int len) {
    document_t *d = p->doc;
    strlcpy(d->url, url, sizeof d->url);
    strlcpy(d->base, url, sizeof d->base);
    p->loaded = false;
    p->parsing = true;
    parse_start(&p->parser, d, d->root, html, len, false);
    for (dnode_t *n; !p->cancel && (n = parse_run(&p->parser));) {
        found_script(p, n);
        while (!p->cancel && one_script(p, &p->written)) {}
        p->calls->draw(p->w);
    }
    if (p->cancel) return;
    finish_reading(p);
    p->calls->draw(p->w);
}

static void origin_of(const url_t *u, char *out, int size) {
    snprintf(out, size, "%s://%s", u->secure ? "https" : "http", u->host);
    int n = strlen(out);
    if (u->port != (u->secure ? 443 : 80)) snprintf(out + n, size - n, ":%u", u->port);
}

static int fetch_job(page_t *p, const trip_t *t, http_reply_t *r) {
    url_t from, to, end;
    char origin[300], other[300];
    if (!url_split(p->doc->url, &from) || !url_split(t->url, &to) || !safe_mix(p, t->url)) {
        strlcpy(r->err, "this address cannot be used from this page", sizeof r->err);
        return -1;
    }
    origin_of(&from, origin, sizeof origin);
    origin_of(&to, other, sizeof other);
    bool same = !strcmp(origin, other);
    int n = strlen(origin) + strlen(t->headers) + 32;
    char *extra = kmalloc(n);
    snprintf(extra, n, "Origin: %s\r\n%s", origin, t->headers);
    http_ask_t ask = {.method = t->method, .url = t->url, .type = t->type, .body = t->body, .len = t->len, .headers = extra, .from = p->doc->url, .no_cookies = !same, .cancel = &p->cancel};
    int status = http_fetch(&ask, r);
    kfree(extra);
    if (status < 0) return status;

    if (url_split(r->url, &end)) origin_of(&end, other, sizeof other);
    bool stayed = same && !strcmp(origin, other), allowed = !same && (!strcmp(r->allow, "*") || !strcmp(r->allow, origin));
    if (stayed || allowed) return status;
    strlcpy(r->err, "the other site does not allow this", sizeof r->err);
    return -1;
}

static void one_job(page_t *p) {
    job_t *j = p->jobs;
    p->jobs = j->next;
    if (!p->jobs) p->last_job = &p->jobs;
    http_reply_t *r = kcalloc(sizeof *r);
    int status = fetch_job(p, &j->trip, r);
    const char *body = status < 0 ? r->err : r->body ? r->body : "";
    if (!p->cancel) script_done(p, j->id, MAX(status, 0), r->url, r->type, body, status < 0 ? (int)strlen(body) : r->len);
    kfree(r->body);
    kfree(r);
    trip_free(&j->trip);
    kfree(j);
}

void page_queue(page_t *p, int id, const trip_t *t) {
    job_t *j = kcalloc(sizeof *j);
    j->id = id;
    j->trip = *t;
    *p->last_job = j;
    p->last_job = &j->next;
}

void page_work(page_t *p) {
    u64 start = now_ms();
    if (p->parsing || p->cancel) return;
    script_turn(p);
    if (p->cancel) return;
    new_scripts(p);
    if (one_script(p, &p->late)) return;
    page_styles(p, true);
    while (p->jobs && !p->cancel && now_ms() - start < WORK_MS) one_job(p);
    if (p->cancel) return;
    if (p->doc->dirty) {
        find_pictures(p);
        page_layout(p);
        p->calls->draw(p->w);
    }
    if (one_picture(p) || p->jobs) return;
    if (!p->loaded) {
        p->loaded = true;
        script_tell(p, "load", NULL, NULL);
        p->calls->status(p->w, NULL);
    }
    else if (p->doc->nnodes > p->swept + SWEEP_MORE) {
        page_forget(p, false);
        script_sweep(p);
        p->swept = p->doc->nnodes;
    }
}

void page_resize(page_t *p, int w, int h) {
    document_t *d = p->doc;
    if (d->view_w == w && d->view_h == h) return;
    d->view_w = w;
    d->view_h = h;
    d->dirty |= DIRTY_STYLE | DIRTY_LAYOUT;
    script_tell(p, "resize", NULL, NULL);
}

void page_scrolled(page_t *p) { script_tell(p, "scroll", NULL, NULL); }

void page_title(page_t *p, char *out, int size) {
    textbuf_t b = {0};
    dnode_t *n = doc_find_tag(p->doc, TAG_title);
    if (n) node_text(n, &b);
    int o = 0;
    for (const char *s = b.s ? b.s : ""; *s && o < size - 1; s++) {
        if (!isspace(*s)) out[o++] = *s;
        else if (o && out[o - 1] != ' ') out[o++] = ' ';
    }
    while (o && out[o - 1] == ' ') o--;
    out[o] = 0;
    kfree(b.s);
}

void page_write(page_t *p, const char *html) {
    if (p->parsing) {
        parse_write(&p->parser, html);
        for (dnode_t *n; (n = parse_written(&p->parser));) if (runs(n)) { n->checked = true; later(&p->written, n); }
        return;
    }
    dnode_t *body = doc_find_tag(p->doc, TAG_body);
    if (!body) return;
    dnode_t *box = element_new(p->doc, "div");
    node_set_html(box, html);
    while (box->first && node_insert(body, box->first, NULL)) {}
}

static void scroll_to(page_t *p, const char *name) {
    document_t *d = p->doc;
    page_layout(p);
    dnode_t *n = doc_by_id(d, name);
    for (dnode_t *k = d->root; k && !n; k = node_after(k, d->root)) {
        const char *v = k->tag == TAG_a ? attr_get(k, "name") : NULL;
        if (v && !strcmp(v, name)) n = k;
    }
    if (n) p->calls->scroll(p->w, n->y);
    else if (!*name || !strcmp(name, "top")) p->calls->scroll(p->w, 0);
}

static int hash_at(const char *url) {
    const char *h = strchr(url, '#');
    return h ? (int)(h - url) : (int)strlen(url);
}

static void open_program(page_t *p, const char *link) {
    if (!starts_with(p->doc->url, "gamma:")) p->calls->tell(p->w, "A web page tried to open a program. Only Gamma's own pages may do that.");
    else if (*link == 'e') app_gplus(link + 5);
    else gp_run_file(link + 4);
}

void page_go(page_t *p, const char *link, bool replace, bool new_window) {
    while (isspace(*link)) link++;
    if (!strncasecmp(link, "javascript:", 11)) {
        if (script_start(p)) script_run(p, NULL, link + 11, "link");
        return;
    }
    if (starts_with(link, "edit:") || starts_with(link, "run:")) { open_program(p, link); return; }

    char *full = kmalloc(URL_MAX), *old = strdup(p->doc->url);
    int before = hash_at(old);
    if (*link == '#') snprintf(full, URL_MAX, "%.*s%s", before, old, link);
    else url_join(p->doc->base, link, full, URL_MAX);
    int n = hash_at(full);
    if (full[n] && n == before && !strncmp(full, old, n) && !new_window) {
        strlcpy(p->doc->url, full, sizeof p->doc->url);
        p->calls->moved(p->w, NULL, replace || !strcmp(full, old));
        scroll_to(p, full + n + 1);
        if (strcmp(full, old)) script_tell(p, "hash", old, full);
    }
    else if (is_web(old) && !is_web(full) && !starts_with(full, "gamma:")) p->calls->tell(p->w, "This link needs a program that Gamma 2 does not have");
    else {
        trip_t t = {.url = full, .method = "GET", .replace = replace, .new_window = new_window};
        p->calls->go(p->w, &t);
    }
    kfree(old);
    kfree(full);
}
