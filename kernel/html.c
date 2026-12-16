#include "web.h"

static const struct { const char *name; u16 code; } entities[] = {
    {"amp", '&'}, {"lt", '<'}, {"gt", '>'}, {"quot", '"'}, {"apos", '\''}, {"nbsp", 0xA0}, {"copy", 0xA9}, {"reg", 0xAE},
    {"trade", 0x2122}, {"mdash", 0x2014}, {"ndash", 0x2013}, {"hellip", 0x2026}, {"bull", 0x2022}, {"middot", 0xB7},
    {"Gamma", 0x393}, {"gamma", 0x3B3}, {"deg", 0xB0}, {"times", 0xD7}, {"divide", 0xF7}, {"plusmn", 0xB1}, {"frac12", 0xBD},
    {"frac14", 0xBC}, {"frac34", 0xBE}, {"larr", 0x2190}, {"uarr", 0x2191}, {"rarr", 0x2192}, {"darr", 0x2193},
    {"lsquo", 0x2018}, {"rsquo", 0x2019}, {"sbquo", 0x201A}, {"ldquo", 0x201C}, {"rdquo", 0x201D}, {"bdquo", 0x201E},
    {"laquo", 0xAB}, {"raquo", 0xBB}, {"lsaquo", 0x2039}, {"rsaquo", 0x203A}, {"euro", 0x20AC}, {"pound", 0xA3}, {"yen", 0xA5},
    {"cent", 0xA2}, {"sect", 0xA7}, {"para", 0xB6}, {"micro", 0xB5}, {"ensp", 0x2002}, {"emsp", 0x2003}, {"thinsp", 0x2009},
    {"shy", 0xAD}, {"zwnj", 0x200C}, {"zwj", 0x200D}, {"agrave", 0xE0}, {"aacute", 0xE1}, {"acirc", 0xE2}, {"atilde", 0xE3},
    {"auml", 0xE4}, {"aring", 0xE5}, {"aelig", 0xE6}, {"ccedil", 0xE7}, {"egrave", 0xE8}, {"eacute", 0xE9}, {"ecirc", 0xEA},
    {"euml", 0xEB}, {"igrave", 0xEC}, {"iacute", 0xED}, {"icirc", 0xEE}, {"iuml", 0xEF}, {"ntilde", 0xF1}, {"ograve", 0xF2},
    {"oacute", 0xF3}, {"ocirc", 0xF4}, {"otilde", 0xF5}, {"ouml", 0xF6}, {"oslash", 0xF8}, {"ugrave", 0xF9}, {"uacute", 0xFA},
    {"ucirc", 0xFB}, {"uuml", 0xFC}, {"szlig", 0xDF}, {"Auml", 0xC4}, {"Ouml", 0xD6}, {"Uuml", 0xDC}, {"Eacute", 0xC9},
    {"iexcl", 0xA1}, {"iquest", 0xBF}, {"infin", 0x221E}, {"ne", 0x2260}, {"le", 0x2264}, {"ge", 0x2265}, {"check", 0x2713},
    {"minus", 0x2212}, {"star", 0x2606}, {"dagger", 0x2020}, {"permil", 0x2030}, {"prime", 0x2032}, {"sum", 0x2211},
    {"pi", 0x3C0}, {"alpha", 0x3B1}, {"beta", 0x3B2}, {"delta", 0x3B4}, {"lambda", 0x3BB}, {"mu", 0x3BC}, {"omega", 0x3C9},
    {"Omega", 0x3A9}};

static const u16 windows_codes[32] = {
    0x20AC, 0, 0x201A, 0x192, 0x201E, 0x2026, 0x2020, 0x2021, 0x2C6, 0x2030, 0x160, 0x2039, 0x152, 0, 0x17D, 0,
    0, 0x2018, 0x2019, 0x201C, 0x201D, 0x2022, 0x2013, 0x2014, 0x2DC, 0x2122, 0x161, 0x203A, 0x153, 0, 0x17E, 0x178};

static int digit(char c, int base) {
    int v = isdigit(c) ? c - '0' : isalpha(c) ? tolower(c) - 'a' + 10 : 99;
    return v < base ? v : -1;
}

static u32 numbered(const char *s, int left, int *at) {
    u32 code = 0;
    int i = *at + 1, base = 10;
    if (i < left && tolower(s[i]) == 'x') { base = 16; i++; }
    int first = i;
    for (; i < left && digit(s[i], base) >= 0; i++) if (code < 0x110000) code = code * base + digit(s[i], base);
    if (i == first) return 0;
    *at = i;
    if (code >= 0x80 && code < 0xA0) code = windows_codes[code - 0x80];
    return !code || code > 0xFFFF || (code >= 0xD800 && code < 0xE000) ? 0xFFFD : code;
}

static u32 named(const char *s, int left, int *at) {
    int i = 1;
    while (i < left && i < 12 && isalnum(s[i])) i++;
    u32 code = 0;
    for (int k = 0; k < ARRAY_LEN(entities); k++)
        if ((int)strlen(entities[k].name) == i - 1 && !strncmp(entities[k].name, s + 1, i - 1)) code = entities[k].code;
    if (i < left && s[i] == '=') return 0;
    if ((i >= left || s[i] != ';') && code > 0xFF) return 0;
    *at = i;
    return code;
}

static int entity(const char *s, int left, char *out, int *used) {
    int i = 1;
    u32 code = left > 1 && s[1] == '#' ? numbered(s, left, &i) : named(s, left, &i);
    if (!code) return 0;
    if (i < left && s[i] == ';') i++;
    *used = i;
    return utf8_put(out, code);
}

static char *decoded(const char *s, int n) {
    char *out = kmalloc(n * 2 + 8);
    int o = 0;
    for (int i = 0; i < n;) {
        int used = 0, k = s[i] == '&' ? entity(s + i, n - i, out + o, &used) : 0;
        if (k) { o += k; i += used; }
        else if (s[i] == '\r') {
            if (i + 1 >= n || s[i + 1] != '\n') out[o++] = '\n';
            i++;
        }
        else out[o++] = s[i++];
    }
    out[o] = 0;
    return out;
}

void parse_start(parser_t *p, document_t *d, dnode_t *top, const char *html, int len, bool fragment) {
    memset(p, 0, sizeof *p);
    p->doc = d;
    p->top = p->at = top;
    p->cap = len + 1;
    p->s = kmalloc(p->cap);
    memcpy(p->s, html, len);
    p->s[len] = 0;
    p->len = len;
    p->fragment = fragment;
}

void parse_write(parser_t *p, const char *html) {
    int n = strlen(html);
    if (p->len + n + 1 > p->cap) {
        p->cap = p->len + n + 4096;
        p->s = krealloc(p->s, p->cap);
    }
    if (p->mark < p->pos) p->mark = p->pos;
    memmove(p->s + p->mark + n, p->s + p->mark, p->len - p->mark + 1);
    memcpy(p->s + p->mark, html, n);
    p->len += n;
    p->mark += n;
}

void parse_end(parser_t *p) {
    kfree(p->s);
    p->s = NULL;
}

static int depth(const dnode_t *n) {
    int k = 0;
    for (; n; n = n->parent) k++;
    return k;
}

static void enter(parser_t *p, const char *name) {
    dnode_t *n = element_new(p->doc, name);
    node_insert(p->at, n, NULL);
    p->at = n;
}

static dnode_t *child_tag(dnode_t *n, int tag) {
    for (n = n->first; n && n->tag != tag; n = n->next) {}
    return n;
}

static bool in_head(int tag) {
    return tag == TAG_title || tag == TAG_meta || tag == TAG_link || tag == TAG_base || tag == TAG_style || tag == TAG_script
        || tag == TAG_noscript || tag == TAG_template;
}

static void make_room(parser_t *p, int tag) {
    if (p->fragment || tag == TAG_html) return;
    if (p->at == p->top) {
        dnode_t *html = child_tag(p->top, TAG_html);
        if (html) p->at = html;
        else enter(p, "html");
    }
    if (p->at->tag == TAG_head && !in_head(tag)) p->at = p->at->parent;
    if (p->at->tag != TAG_html || tag == TAG_head || tag == TAG_body) return;

    dnode_t *body = child_tag(p->at, TAG_body), *head = child_tag(p->at, TAG_head);
    if (body) p->at = body;
    else if (!in_head(tag)) enter(p, "body");
    else if (head) p->at = head;
    else enter(p, "head");
}

static bool closes_paragraph(int tag) {
    switch (tag) {
    case TAG_address: case TAG_article: case TAG_aside: case TAG_blockquote: case TAG_center: case TAG_details: case TAG_div: case TAG_dl:
    case TAG_fieldset: case TAG_figure: case TAG_footer: case TAG_form: case TAG_h1: case TAG_h2: case TAG_h3: case TAG_h4: case TAG_h5:
    case TAG_h6: case TAG_header: case TAG_hr: case TAG_main: case TAG_nav: case TAG_ol: case TAG_p: case TAG_pre: case TAG_section:
    case TAG_table: case TAG_ul: case TAG_li: case TAG_dt: case TAG_dd: return true;
    }
    return false;
}

static bool wall(const dnode_t *n) {
    return n->type != NODE_ELEMENT || n->tag == TAG_td || n->tag == TAG_th || n->tag == TAG_table || n->tag == TAG_button
        || n->tag == TAG_body || n->tag == TAG_caption || n->tag == TAG_template;
}

static void close_item(parser_t *p, int tag, int other) {
    for (dnode_t *n = p->at; n && n != p->top && !wall(n); n = n->parent) {
        if (n->tag == tag || n->tag == other) { p->at = n->parent; return; }
        if (n->tag == TAG_ul || n->tag == TAG_ol || n->tag == TAG_dl) return;
    }
}

static void close_table_parts(parser_t *p, int tag) {
    dnode_t *table = p->at;
    while (table && table != p->top && table->tag != TAG_table) table = table->parent;
    if (!table || table->tag != TAG_table) return;
    bool cell = tag == TAG_td || tag == TAG_th, row = tag == TAG_tr;
    dnode_t *n = p->at;
    for (; n != table; n = n->parent) {
        if (n->tag == TAG_tr && cell) break;
        if ((n->tag == TAG_tbody || n->tag == TAG_thead || n->tag == TAG_tfoot) && (cell || row)) break;
        if (n->tag == TAG_colgroup && tag == TAG_col) break;
    }
    p->at = n;
    if (n == table && (cell || row)) enter(p, "tbody");
    if (cell && p->at->tag != TAG_tr) enter(p, "tr");
}

static void imply(parser_t *p, int tag) {
    if (closes_paragraph(tag))
        for (dnode_t *n = p->at; n && n != p->top && !wall(n); n = n->parent)
            if (n->tag == TAG_p) { p->at = n->parent; break; }

    switch (tag) {
    case TAG_li: close_item(p, TAG_li, TAG_li); break;
    case TAG_dt: case TAG_dd: close_item(p, TAG_dt, TAG_dd); break;
    case TAG_option: case TAG_optgroup:
        if (p->at->tag == TAG_option) p->at = p->at->parent;
        if (tag == TAG_optgroup && p->at->tag == TAG_optgroup) p->at = p->at->parent;
        break;
    case TAG_tr: case TAG_td: case TAG_th: case TAG_tbody: case TAG_thead: case TAG_tfoot: case TAG_caption: case TAG_colgroup: case TAG_col:
        close_table_parts(p, tag);
        break;
    }
}

static int read_tag_name(const char *s) {
    int n = 0;
    while (s[n] && !isspace(s[n]) && s[n] != '>' && s[n] != '/') n++;
    return n;
}

static bool read_attributes(parser_t *p, dnode_t *n) {
    bool closed = false;
    for (;;) {
        const char *s = p->s + p->pos;
        while (isspace(*s) || *s == '/') closed = *s++ == '/';
        p->pos = (int)(s - p->s);
        if (!*s) return closed;
        if (*s == '>') { p->pos++; return closed; }
        closed = false;

        int name = 1;
        while (s[name] && !isspace(s[name]) && s[name] != '=' && s[name] != '>' && s[name] != '/') name++;
        const char *v = s + name, *value = "";
        int len = 0;
        while (isspace(*v)) v++;
        if (*v == '=') {
            v++;
            while (isspace(*v)) v++;
            char quote = *v == '"' || *v == '\'' ? *v++ : 0;
            value = v;
            while (*v && (quote ? *v != quote : !isspace(*v) && *v != '>')) v++;
            len = (int)(v - value);
            if (quote && *v) v++;
        }
        else v = s + name;

        const char *key = web_name(s, MIN(name, 100));
        if (!attr_get(n, key)) {
            char *text = decoded(value, len);
            attr_set(n, key, text);
            kfree(text);
        }
        p->pos = (int)(v - p->s);
    }
}

static int find_end(const parser_t *p, const char *name) {
    int n = strlen(name);
    for (int i = p->pos; i < p->len; i++) {
        if (p->s[i] != '<' || p->s[i + 1] != '/' || strncasecmp(p->s + i + 2, name, n)) continue;
        char c = p->s[i + 2 + n];
        if (!c || isspace(c) || c == '>' || c == '/') return i;
    }
    return p->len;
}

static void skip_past(parser_t *p, char c) {
    while (p->pos < p->len && p->s[p->pos] != c) p->pos++;
    if (p->pos < p->len) p->pos++;
}

static void join_text(parser_t *p, dnode_t *last, const char *text) {
    int more = strlen(text);
    if (p->joined != last) {
        p->joined = last;
        p->joined_len = strlen(last->text);
        p->joined_cap = p->joined_len + 1;
    }
    if (p->joined_len + more + 1 > p->joined_cap) {
        int cap = (p->joined_len + more + 1) * 2;
        if (!web_room(p->doc, cap)) return;
        last->text = krealloc(last->text, cap);
        p->joined_cap = cap;
    }
    memcpy(last->text + p->joined_len, text, more + 1);
    p->joined_len += more;
    p->doc->dirty |= DIRTY_LAYOUT;
}

static void add_text(parser_t *p, dnode_t *to, const char *s, int n, bool plain) {
    if (n <= 0) return;
    char *text = plain ? strndup(s, n) : decoded(s, n);
    dnode_t *last = to->last;
    if (last && last->type == NODE_TEXT) join_text(p, last, text);
    else node_insert(to, text_new(to->doc, text, strlen(text)), NULL);
    kfree(text);
}

static void open_outer(parser_t *p, int tag, const char *name) {
    dnode_t *have = doc_find_tag(p->doc, tag);
    if (!have) {
        make_room(p, tag);
        enter(p, name);
        have = p->at;
    }
    else if (tag == TAG_body) p->at = have;
    read_attributes(p, have);
}

static dnode_t *open_element(parser_t *p) {
    const char *s = p->s + p->pos + 1;
    int n = read_tag_name(s);
    const char *name = web_name(s, MIN(n, 100));
    int tag = web_tag(name);
    p->pos += 1 + n;
    if (!p->fragment && (tag == TAG_html || tag == TAG_body || tag == TAG_head)) {
        open_outer(p, tag, name);
        return NULL;
    }
    make_room(p, tag);
    imply(p, tag);
    dnode_t *e = element_new(p->doc, name);
    bool closed = read_attributes(p, e);
    node_insert(p->at, e, NULL);
    if (web_void(tag) || (closed && tag == TAG_other)) return NULL;

    bool text = tag == TAG_textarea || tag == TAG_title;
    if (text || tag == TAG_script || tag == TAG_style || tag == TAG_noscript) {
        int end = find_end(p, name), start = p->pos;
        if (tag == TAG_textarea && p->s[start] == '\n') start++;
        add_text(p, e, p->s + start, end - start, !text);
        p->pos = end;
        skip_past(p, '>');
        return tag == TAG_script ? e : NULL;
    }
    if (depth(e) < WEB_DEPTH) p->at = e;
    if (tag == TAG_pre && p->s[p->pos] == '\n') p->pos++;
    return NULL;
}

static bool table_part(int tag) {
    return tag == TAG_table || tag == TAG_tr || tag == TAG_tbody || tag == TAG_thead || tag == TAG_tfoot || tag == TAG_td || tag == TAG_th
        || tag == TAG_caption;
}

static void close_element(parser_t *p) {
    const char *s = p->s + p->pos + 2;
    const char *name = web_name(s, MIN(read_tag_name(s), 100));
    int tag = web_tag(name);
    skip_past(p, '>');

    if (tag == TAG_html || tag == TAG_body) return;
    if (tag == TAG_br) {
        make_room(p, tag);
        node_insert(p->at, element_new(p->doc, "br"), NULL);
        return;
    }
    bool heading = tag >= TAG_h1 && tag <= TAG_h6;
    for (dnode_t *at = p->at; at && at != p->top; at = at->parent) {
        if (at->name == name || (heading && at->tag >= TAG_h1 && at->tag <= TAG_h6)) { p->at = at->parent; return; }
        if (wall(at) && !table_part(tag)) break;
        if (at->tag == TAG_table) break;
    }
    if (tag == TAG_p) {
        make_room(p, tag);
        node_insert(p->at, element_new(p->doc, "p"), NULL);
    }
}

static bool only_space(const char *s, int n) {
    for (int i = 0; i < n; i++) if (!isspace(s[i])) return false;
    return true;
}

static void read_text(parser_t *p) {
    const char *s = p->s + p->pos;
    int n = 1, at = p->at->tag;
    while (p->pos + n < p->len && s[n] != '<') n++;
    bool outside = !p->fragment && (p->at == p->top || at == TAG_html || at == TAG_head);
    bool between = at == TAG_table || at == TAG_tr || at == TAG_tbody || at == TAG_thead || at == TAG_tfoot;
    if (!(outside || between) || !only_space(s, n)) {
        if (outside) make_room(p, TAG_span);
        add_text(p, p->at, s, n, false);
    }
    p->pos += n;
}

static void read_comment(parser_t *p) {
    const char *s = p->s + p->pos + 4, *end = strstr(s, "-->");
    int n = end ? (int)(end - s) : (int)strlen(s);
    dnode_t *c = node_new(p->doc, NODE_COMMENT);
    c->text = strndup(s, n);
    node_insert(p->at, c, NULL);
    p->pos = MIN(p->pos + 4 + n + 3, p->len);
}

static dnode_t *read_on(parser_t *p) {
    p->joined = NULL;
    while (p->pos < p->len) {
        const char *s = p->s + p->pos;
        if (!web_room(p->doc, 0)) { p->pos = p->len; break; }
        if (s[0] != '<') read_text(p);
        else if (!strncmp(s, "<!--", 4)) read_comment(p);
        else if (s[1] == '!' || s[1] == '?') skip_past(p, '>');
        else if (s[1] == '/' && isalpha(s[2])) close_element(p);
        else if (isalpha(s[1])) {
            dnode_t *script = open_element(p);
            if (script && !p->fragment) return script;
        }
        else read_text(p);
    }
    return NULL;
}

dnode_t *parse_run(parser_t *p) {
    dnode_t *script = read_on(p);
    if (!script && !p->fragment) make_room(p, TAG_span);
    return script;
}

static bool is_whole(const char *s) {
    static const char *const raw[] = {"script", "style", "textarea", "title"};
    const char *tag = strrchr(s, '<');
    if (tag && !strchr(tag, '>')) return false;
    for (int i = 0; i < ARRAY_LEN(raw); i++)
        for (const char *t = s; (t = strchr(t, '<')); t++) {
            int n = strlen(raw[i]);
            if (strncasecmp(t + 1, raw[i], n) || isalnum(t[1 + n])) continue;
            const char *end = t;
            do end = strchr(end + 1, '<'); while (end && (end[1] != '/' || strncasecmp(end + 2, raw[i], n)));
            if (!end) return false;
            t = end;
        }
    return true;
}

dnode_t *parse_written(parser_t *p) {
    if (p->mark <= p->pos) return NULL;
    int whole = p->len;
    char kept = p->s[p->mark];
    p->s[p->mark] = 0;
    dnode_t *script = NULL;
    if (is_whole(p->s + p->pos)) {
        p->len = p->mark;
        script = read_on(p);
        p->len = whole;
    }
    p->s[p->mark] = kept;
    return script;
}

void node_set_html(dnode_t *n, const char *html) {
    while (n->first) node_remove(n->first);
    parser_t p;
    parse_start(&p, n->doc, n, html, strlen(html), true);
    parse_run(&p);
    parse_end(&p);
    for (dnode_t *k = n; k; k = node_after(k, n)) if (k->tag == TAG_script) k->checked = true;
}
