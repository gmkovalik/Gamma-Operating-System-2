#include "page.h"

#define HISTORY 32
#define BAR_TOP 33
#define STATUS_H 20
#define SCROLL_W 16
#define WORK_EVERY 20
#define LINE_STEP 40
#define SAVE_LIMIT (4 << 20)
#define SAVE_LINK "gamma:save"
#define SEARCH "https://html.duckduckgo.com/html/?q="

enum { BB_BACK, BB_FORWARD, BB_RELOAD, BB_HOME, BB_GO, BB_COUNT };
static const char *const labels[BB_COUNT] = {"Back", "Forward", "Reload", "Home", "Go"};

typedef struct { char *url, *state; int scroll, doc; } entry_t;

typedef struct {
    page_t *page;
    lineedit_t address;
    bool typing, dragging, busy, cancel, wanted, jumping, scrolled;
    int pressed, grip;
    entry_t history[HISTORY];
    int entries, at, doc, docs;
    trip_t want;
    int want_entry, jump;
    char status[200];
    char *file, file_name[64], from[URL_MAX];
    int file_len;
} browser_t;

static rect_t button_at(window_t *w, int i) {
    rect_t c = wm_content(w);
    static const u8 wide[BB_COUNT] = {46, 62, 56, 48, 36};
    if (i == BB_GO) return R(c.x + c.w - 44, c.y + 5, wide[i], 22);
    int x = c.x + 6;
    for (int k = 0; k < i; k++) x += wide[k] + 4;
    return R(x, c.y + 5, wide[i], 22);
}

static rect_t address_at(window_t *w) {
    rect_t c = wm_content(w), home = button_at(w, BB_HOME);
    int x = home.x + home.w + 8;
    return R(x, c.y + 5, c.x + c.w - 52 - x, 22);
}

static rect_t view_at(window_t *w) {
    rect_t c = wm_content(w);
    return R(c.x, c.y + BAR_TOP, MAX(1, c.w - SCROLL_W), MAX(1, c.h - BAR_TOP - STATUS_H));
}

static rect_t scroll_at(window_t *w) { rect_t v = view_at(w); return R(v.x + v.w, v.y, SCROLL_W, v.h); }
static rect_t status_at(window_t *w) { rect_t c = wm_content(w); return R(c.x, c.y + c.h - STATUS_H, c.w, STATUS_H); }

static void say(window_t *w, const char *text) {
    browser_t *b = w->st;
    strlcpy(b->status, text, sizeof b->status);
    wm_invalidate(status_at(w));
}

static int limit(browser_t *b, window_t *w, int y) { return b->page ? CLAMP(y, 0, MAX(0, b->page->doc->page_h - view_at(w).h)) : 0; }

static void scroll_to(window_t *w, int y) {
    browser_t *b = w->st;
    y = limit(b, w, y);
    if (!b->page || y == b->page->scroll) return;
    b->page->scroll = y;
    b->scrolled = true;
    wm_invalidate(view_at(w));
    wm_invalidate(scroll_at(w));
}

static void trip_drop(trip_t *t) {
    kfree(t->url);
    kfree(t->body);
    kfree(t->type);
    memset(t, 0, sizeof *t);
}

static void want(window_t *w, const trip_t *t, int entry) {
    browser_t *b = w->st;
    trip_t copy = *t;
    copy.url = strdup(t->url);
    copy.type = t->type ? strdup(t->type) : NULL;
    copy.body = t->body ? strndup(t->body, t->len) : NULL;
    copy.headers = NULL;
    trip_drop(&b->want);
    b->want = copy;
    b->want_entry = entry;
    b->wanted = true;
    b->from[0] = 0;
    b->typing = false;
    if (!b->busy) return;
    b->cancel = true;
    if (b->page) b->page->cancel = true;
}

static void show_address(browser_t *b) { if (!b->typing && b->at >= 0) le_set(&b->address, b->history[b->at].url); }

static void entry_drop(entry_t *e) {
    kfree(e->url);
    kfree(e->state);
    memset(e, 0, sizeof *e);
}

static void entry_set(browser_t *b, const char *url, const char *state) {
    entry_t *e = &b->history[b->at], fresh = {strdup(url), state ? strdup(state) : NULL, 0, b->doc};
    entry_drop(e);
    *e = fresh;
}

static void entry_push(browser_t *b, const char *url, const char *state) {
    while (b->entries > b->at + 1) entry_drop(&b->history[--b->entries]);
    if (b->entries == HISTORY) {
        entry_drop(&b->history[0]);
        memmove(b->history, b->history + 1, (HISTORY - 1) * sizeof(entry_t));
        memset(&b->history[HISTORY - 1], 0, sizeof(entry_t));
        b->entries--;
    }
    b->at = b->entries++;
    entry_set(b, url, state);
}

static void save_file(window_t *w) {
    browser_t *b = w->st;
    if (!b->file) return;
    char path[96];
    snprintf(path, sizeof path, "docs/%s", b->file_name);
    if (fs_find(path)) say(w, "Documents already has a file with this name");
    else say(w, fs_write(path, b->file, b->file_len) ? "Saved in Documents" : fs_error());
}

static void on_go(window_t *w, const trip_t *t) {
    if (!strcmp(t->url, SAVE_LINK)) save_file(w);
    else if (t->new_window && !t->body) app_browser(t->url);
    else {
        browser_t *b = w->st;
        want(w, t, -1);
        if (b->page) strlcpy(b->from, b->page->doc->url, sizeof b->from);
    }
}

static void on_moved(window_t *w, const char *state, bool replace) {
    browser_t *b = w->st;
    if (b->at < 0) return;
    const char *url = b->page->doc->url;
    b->history[b->at].scroll = b->page->scroll;
    if (replace) entry_set(b, url, state);
    else entry_push(b, url, state);
    show_address(b);
    wm_invalidate_win(w);
}

static void on_back(window_t *w, int steps) {
    browser_t *b = w->st;
    b->jump = steps;
    b->jumping = true;
}

static void on_status(window_t *w, const char *text) { say(w, text ? text : "Done"); }
static void on_tell(window_t *w, const char *text) { say(w, text); wm_toast(text); }
static void on_draw(window_t *w) { wm_invalidate(view_at(w)); wm_invalidate(scroll_at(w)); }
static int on_entries(window_t *w) { return MAX(1, ((browser_t *)w->st)->entries); }

static const char *on_state(window_t *w) {
    browser_t *b = w->st;
    return b->at >= 0 ? b->history[b->at].state : NULL;
}

static const page_calls_t calls = {on_go, on_moved, on_back, scroll_to, on_tell, on_status, on_draw, on_entries, on_state};

static void add_escaped(textbuf_t *b, const char *s) {
    for (; *s; s++) {
        if (*s == '<') tb_str(b, "&lt;");
        else if (*s == '&') tb_str(b, "&amp;");
        else if (*s == '"') tb_str(b, "&quot;");
        else tb_add(b, s, 1);
    }
}

static char *simple_page(const char *title, const char *before, const char *text, const char *after) {
    textbuf_t b = {0};
    tb_str(&b, "<title>");
    add_escaped(&b, title);
    tb_str(&b, "</title>");
    tb_str(&b, before);
    add_escaped(&b, text);
    tb_str(&b, after);
    return tb_take(&b);
}

static char *system_page(void) {
    char cpu[64], mem[32], heap[32], speed[32], body[2048];
    if (boot.mhz) snprintf(speed, sizeof speed, "about %u MHz", boot.mhz);
    else strlcpy(speed, "not known", sizeof speed);
    cpu_brand(cpu, sizeof cpu);
    fmt_size(mem, sizeof mem, boot.total_mem);
    fmt_size(heap, sizeof heap, heap_used());
    u64 up = now_ms() / 1000;
    snprintf(body, sizeof body,
             "<title>This computer</title><h1>This computer</h1><table border=1>"
             "<tr><th>Item</th><th>Value</th></tr>"
             "<tr><td>Gamma 2 edition</td><td>%d-bit, started by %s</td></tr>"
             "<tr><td>Processor</td><td>%s</td></tr>"
             "<tr><td>Processor speed</td><td>%s</td></tr>"
             "<tr><td>Memory</td><td>%s</td></tr>"
             "<tr><td>Memory in use by Gamma 2</td><td>%s</td></tr>"
             "<tr><td>Screen</td><td>%u x %u, %u-bit color</td></tr>"
             "<tr><td>Idle timer</td><td>%s</td></tr>"
             "<tr><td>Running for</td><td>%u min %u s</td></tr></table>"
             "<p><a href=\"gamma:home\">Back to the start page</a></p>",
             GAMMA_BITS, boot.firmware, cpu, speed, mem, heap, boot.fb_w, boot.fb_h,
             boot.fb_bpp, timer_irq_ok ? "interrupts (the processor sleeps when idle)" : "polling",
             (u32)(up / 60), (u32)(up % 60));
    return strdup(body);
}

static char *missing_page(const char *url) {
    return simple_page("Page not found", "<h1>Page not found</h1><p>There is no page at <b>", url, "</b>.</p><p><a href=\"gamma:home\">Go to the start page</a></p>");
}

static char *failed_page(const char *url, const char *why) {
    textbuf_t b = {0};
    tb_str(&b, "</b></p><p>");
    add_escaped(&b, why);
    tb_str(&b, "</p><p>Type <code>ifconfig</code> in the Terminal to see the network state.</p><p><a href=\"gamma:home\">Go to the start page</a></p>");
    char *after = tb_take(&b), *page = simple_page("Could not open the page", "<h1>Could not open the page</h1><p><b>", url, after);
    kfree(after);
    return page;
}

static bool is_utf8(const char *s, int n) {
    for (int i = 0; i < n;) {
        u8 c = s[i++];
        int more = c < 0x80 ? 0 : c >= 0xC2 && c < 0xE0 ? 1 : c >= 0xE0 && c < 0xF0 ? 2 : c >= 0xF0 && c < 0xF5 ? 3 : -1;
        if (more < 0) return false;
        while (more-- && i < n) if (((u8)s[i++] & 0xC0) != 0x80) return false;
    }
    return true;
}

static char *as_utf8(char *s, int n) {
    if (is_utf8(s, n)) return s;
    char *out = kmalloc((usize)n * 2 + 1);
    int o = 0;
    for (int i = 0; i < n; i++) o += utf8_put(out + o, (u8)s[i]);
    out[o] = 0;
    kfree(s);
    return out;
}

static bool looks_html(const char *s) {
    while (isspace(*s) || (u8)*s == 0xEF || (u8)*s == 0xBB || (u8)*s == 0xBF) s++;
    return *s == '<';
}

static void file_name(const char *url, char *out, int size) {
    const char *end = url + strcspn(url, "?#"), *s = end;
    while (s > url && s[-1] != '/') s--;
    int n = 0;
    for (; s < end && n < size - 1; s++) out[n++] = isalnum(*s) || strchr("._- ", *s) ? *s : '_';
    out[n] = 0;
    if (!n) strlcpy(out, "download", size);
}

static char *file_page(browser_t *b, http_reply_t *r) {
    char note[160], size[32];
    if (r->len > SAVE_LIMIT) return failed_page(r->url, "This file is too large to open here.");
    b->file = r->body;
    b->file_len = r->len;
    r->body = NULL;
    file_name(r->url, b->file_name, sizeof b->file_name);
    fmt_size(size, sizeof size, b->file_len);
    snprintf(note, sizeof note, "</b> (%s)</p><p><a href=\"" SAVE_LINK "\">Save it in Documents</a></p>", size);
    return simple_page(b->file_name, "<h1>This is not a page</h1><p>The Browser cannot show <b>", b->file_name, note);
}

static char *web_page(browser_t *b, const trip_t *t, char *url) {
    http_ask_t ask = {.method = t->method, .url = t->url, .type = t->type, .body = t->body, .len = t->len, .from = b->from, .opens_page = true, .cancel = &b->cancel};
    http_reply_t *r = kcalloc(sizeof *r);
    int status = http_fetch(&ask, r);
    char *html;
    if (status >= 0 && r->url[0]) strlcpy(url, r->url, URL_MAX);
    if (status < 0) html = failed_page(t->url, r->err);
    else if (starts_with(r->type, "image/")) html = simple_page(r->url, "<body style=\"margin:0\"><img src=\"", r->url, "\">");
    else if (!r->len) html = failed_page(t->url, "The site sent an empty page.");
    else if (strstr(r->type, "html") || (!r->type[0] && looks_html(r->body))) { html = as_utf8(r->body, r->len); r->body = NULL; }
    else if (!r->type[0] || starts_with(r->type, "text/") || strstr(r->type, "json") || strstr(r->type, "javascript") || strstr(r->type, "xml")) {
        r->body = as_utf8(r->body, r->len);
        html = simple_page(url, "<pre>", r->body, "</pre>");
    }
    else html = file_page(b, r);
    kfree(r->body);
    kfree(r);
    return html;
}

static char *local_page(const char *url, char *canon) {
    char path[96];
    if (starts_with(url, "gamma:")) {
        if (!strcmp(url, "gamma:system")) return system_page();
        snprintf(path, sizeof path, "system/%.*s.html", (int)strcspn(url + 6, "#"), url + 6);
        file_t *f = fs_find(path);
        return f ? strdup(f->data) : missing_page(url);
    }
    snprintf(path, sizeof path, "%s%s", strchr(url, '/') ? "" : "docs/", url);
    file_t *f = fs_find(path);
    if (!f) return missing_page(url);
    strlcpy(canon, path, URL_MAX);
    if (ends_with_ci(path, ".html") || ends_with_ci(path, ".htm")) return strdup(f->data);
    return simple_page(f->name, "<pre>", f->data, "</pre>");
}

static void open_wanted(window_t *w) {
    browser_t *b = w->st;
    trip_t t = b->want;
    int entry = b->want_entry;
    memset(&b->want, 0, sizeof b->want);
    b->wanted = b->cancel = false;
    kfree(b->file);
    b->file = NULL;

    char note[200], *url = kmalloc(URL_MAX);
    snprintf(note, sizeof note, "Opening %.180s", t.url);
    say(w, note);
    strlcpy(url, t.url, URL_MAX);
    bool web = !strncasecmp(url, "http:", 5) || !strncasecmp(url, "https:", 6);
    char *html = web ? web_page(b, &t, url) : local_page(url, url);
    if (b->cancel) {
        if (!b->wanted) say(w, "Stopped");
        if (b->page) b->page->cancel = false;
        trip_drop(&t);
        kfree(html);
        kfree(url);
        return;
    }
    rect_t v = view_at(w);
    page_t *old = b->page;
    if (old && b->at >= 0) b->history[b->at].scroll = old->scroll;
    int scroll = 0;
    b->doc = ++b->docs;
    if (entry >= 0 && entry < b->entries) {
        b->at = entry;
        b->history[entry].doc = b->doc;
        scroll = b->history[entry].scroll;
        char *state = b->history[entry].state ? strdup(b->history[entry].state) : NULL;
        entry_set(b, url, state);
        kfree(state);
    }
    else if (t.replace && b->at >= 0) entry_set(b, url, NULL);
    else entry_push(b, url, NULL);
    b->page = page_new(&calls, w, v.w, v.h);
    page_free(old);
    show_address(b);
    wm_set_title(w, "Browser");
    wm_invalidate_win(w);
    page_show(b->page, url, html, strlen(html));
    if (!b->page->cancel) {
        page_layout(b->page);
        scroll_to(w, scroll);
        const char *hash = strchr(url, '#');
        if (hash && !scroll) page_go(b->page, hash, true, false);
    }
    trip_drop(&t);
    kfree(html);
    kfree(url);
}

static void jump(window_t *w) {
    browser_t *b = w->st;
    b->jumping = false;
    int to = b->at + b->jump;
    if (to < 0 || to >= b->entries) return;
    entry_t *e = &b->history[to];
    if (!b->jump || e->doc != b->doc) {
        trip_t t = {.url = e->url, .method = "GET"};
        want(w, &t, to);
        return;
    }
    b->history[b->at].scroll = b->page->scroll;
    b->at = to;
    strlcpy(b->page->doc->url, e->url, sizeof b->page->doc->url);
    show_address(b);
    scroll_to(w, e->scroll);
    script_tell(b->page, "pop", NULL, NULL);
    wm_invalidate_win(w);
}

static void name_window(window_t *w) {
    browser_t *b = w->st;
    char name[PAGE_TITLE], title[sizeof w->title];
    page_title(b->page, name, sizeof name);
    snprintf(title, sizeof title, "Browser - %s", name[0] ? name : b->page->doc->url);
    if (strcmp(title, w->title)) wm_set_title(w, title);
}

static void on_timer(window_t *w) {
    browser_t *b = w->st;
    if (b->busy) return;
    b->busy = true;
    if (b->jumping) jump(w);
    if (b->wanted) open_wanted(w);
    else if (b->page) {
        rect_t v = view_at(w);
        page_resize(b->page, v.w, v.h);
        if (b->scrolled) { b->scrolled = false; page_scrolled(b->page); }
        page_work(b->page);
        if (!w->closing && !b->wanted) {
            b->page->cancel = false;
            name_window(w);
            scroll_to(w, b->page->scroll);
        }
    }
    b->busy = false;
}

static void on_stop(window_t *w) {
    browser_t *b = w->st;
    b->cancel = true;
    if (b->page) b->page->cancel = true;
}

static bool enabled(const browser_t *b, int i) {
    if (i == BB_BACK) return b->at > 0;
    if (i == BB_FORWARD) return b->at < b->entries - 1;
    return true;
}

static void on_paint(window_t *w, rect_t c) {
    browser_t *b = w->st;
    rect_t v = view_at(w), s = status_at(w), old = gfx_get_clip();
    gfx_fill(c.x, c.y, c.w, BAR_TOP, C_FACE);
    for (int i = 0; i < BB_COUNT; i++) ui_button(button_at(w, i), labels[i], b->pressed == i, enabled(b, i));
    le_draw(&b->address, address_at(w), &font_ui, b->typing && wm_focused() == w, caret_visible);

    gfx_set_clip(rect_intersect(old, v));
    if (b->page) {
        page_layout(b->page);
        paint_page(b->page->doc, v, b->page->scroll, wm_focused() == w && !b->typing);
    }
    else gfx_fill(v.x, v.y, v.w, v.h, C_WHITE);
    gfx_set_clip(old);
    ui_scrollbar(scroll_at(w), b->page ? b->page->doc->page_h : 0, v.h, b->page ? b->page->scroll : 0);

    const char *link = b->page ? page_link(b->page->doc->hover) : NULL;
    gfx_fill(s.x, s.y, s.w, s.h, C_FACE);
    gfx_hline(s.x, s.y, s.w, C_WHITE);
    gfx_text_ellipsis(&font_ui, s.x + 8, s.y + 3, s.w - 16, link ? link : b->status, C_DARK);
}

static void search_address(const char *words, char *out, int size) {
    static const char hex[] = "0123456789ABCDEF";
    strlcpy(out, SEARCH, size);
    int n = strlen(out);
    for (const u8 *s = (const u8 *)words; *s && n < size - 4; s++) {
        if (isalnum(*s) || strchr("-_.~", *s)) out[n++] = *s;
        else if (*s == ' ') out[n++] = '+';
        else { out[n++] = '%'; out[n++] = hex[*s >> 4]; out[n++] = hex[*s & 15]; }
    }
    out[n] = 0;
}

static void go_typed(window_t *w) {
    browser_t *b = w->st;
    char full[URL_MAX];
    const char *s = b->address.buf;
    while (isspace(*s)) s++;
    strlcpy(full, s, sizeof full);
    for (int n = strlen(full); n && isspace(full[n - 1]); n--) full[n - 1] = 0;
    if (!*full) return;
    const char *now = b->at >= 0 ? b->history[b->at].url : "";
    if (strlen(now) >= sizeof b->address.buf && !strncmp(now, full, strlen(full))) { on_back(w, 0); return; }
    const char *colon = strchr(full, ':');
    if (!colon || isdigit(colon[1]) || (strchr(full, ' ') && strcspn(full, " ") < (usize)(colon - full)) || colon[1] == ' ') {
        int host = strcspn(full, "/?#");
        bool dotted = memchr(full, '.', host) != NULL, file = !full[host] && (ends_with_ci(full, ".html") || ends_with_ci(full, ".txt") || ends_with_ci(full, ".gp") || ends_with_ci(full, ".md"));
        char path[96];
        snprintf(path, sizeof path, "docs/%s", full);
        if (dotted && !file && !strchr(full, ' ') && !fs_find(path)) {
            char site[300];
            snprintf(site, sizeof site, "https://%s%s", full, full[host] ? "" : "/");
            strlcpy(full, site, sizeof full);
        }
        else if (!file && !fs_find(path) && !fs_find(full) && strcasecmp(full, "localhost")) {
            char words[sizeof b->address.buf];
            strlcpy(words, full, sizeof words);
            search_address(words, full, sizeof full);
        }
    }
    trip_t t = {.url = full, .method = "GET"};
    want(w, &t, -1);
}

static void press(window_t *w, int i) {
    browser_t *b = w->st;
    if (!enabled(b, i)) return;
    trip_t home = {.url = "gamma:home", .method = "GET"};
    switch (i) {
    case BB_BACK: on_back(w, -1); break;
    case BB_FORWARD: on_back(w, 1); break;
    case BB_RELOAD: on_back(w, 0); break;
    case BB_HOME: want(w, &home, -1); break;
    case BB_GO: go_typed(w); break;
    }
    if (b->busy) on_stop(w);
}

static void type_address(window_t *w, bool on) {
    browser_t *b = w->st;
    b->typing = on;
    if (on) b->address.sel_all = 1;
    wm_invalidate(address_at(w));
}

static void on_scrollbar(window_t *w, int y) {
    browser_t *b = w->st;
    if (!b->page) return;
    rect_t v = view_at(w);
    int at = b->page->scroll;
    switch (ui_scroll_hit(scroll_at(w), b->page->doc->page_h, v.h, at, y, &b->grip)) {
    case 1: scroll_to(w, at - LINE_STEP); break;
    case 2: scroll_to(w, at + LINE_STEP); break;
    case 3: scroll_to(w, at - v.h + LINE_STEP); break;
    case 4: scroll_to(w, at + v.h - LINE_STEP); break;
    case 5: b->dragging = true; break;
    }
}

static void point(window_t *w, int x, int y) {
    browser_t *b = w->st;
    rect_t v = view_at(w);
    w->cursor = rect_has(address_at(w), x, y) ? CUR_TEXT : CUR_ARROW;
    if (!b->page || !rect_has(v, x, y)) return;
    dnode_t *old = b->page->doc->hover;
    page_move(b->page, x - v.x, y - v.y);
    dnode_t *n = b->page->doc->hover;
    if (n) w->cursor = page_link(n) || (n->style && n->style->hand) ? CUR_HAND : control_text(n) ? CUR_TEXT : CUR_ARROW;
    if (n != old) wm_invalidate(status_at(w));
}

static int script_button(int button) { return button == 1 ? 0 : button == 2 ? 2 : 1; }

static void on_down(window_t *w, int ev, int x, int y, int button) {
    browser_t *b = w->st;
    rect_t v = view_at(w);
    for (int i = 0; i < BB_COUNT && button == 1; i++)
        if (rect_has(button_at(w, i), x, y) && enabled(b, i)) { b->pressed = i; wm_invalidate_win(w); return; }
    if (rect_has(address_at(w), x, y) && button == 1) {
        bool was = b->typing;
        type_address(w, true);
        if (was && ev != EV_DBL) le_click(&b->address, address_at(w), &font_ui, x);
        return;
    }
    if (b->typing) type_address(w, false);
    if (rect_has(scroll_at(w), x, y)) { if (button == 1) on_scrollbar(w, y); }
    else if (b->page && rect_has(v, x, y)) {
        page_down(b->page, x - v.x, y - v.y, script_button(button), 0);
        dnode_t *n = b->page->doc->hover;
        if (ev == EV_DBL && n) script_fire(b->page, n, "dblclick", "MouseEvent", &(input_t){.x = x - v.x, .y = y - v.y});
        wm_invalidate(v);
    }
}

static void on_up(window_t *w, int x, int y, int button) {
    browser_t *b = w->st;
    rect_t v = view_at(w);
    int i = b->pressed;
    if (b->dragging) { b->dragging = false; return; }
    if (i >= 0) {
        b->pressed = -1;
        wm_invalidate_win(w);
        if (rect_has(button_at(w, i), x, y)) press(w, i);
    }
    else if (b->page && rect_has(v, x, y)) {
        page_up(b->page, x - v.x, y - v.y, script_button(button), 0);
        wm_invalidate(v);
    }
}

static void on_mouse(window_t *w, int ev, int x, int y, int button) {
    browser_t *b = w->st;
    rect_t c = wm_content(w);
    x += c.x;
    y += c.y;
    switch (ev) {
    case EV_WHEEL: if (b->page) scroll_to(w, b->page->scroll + button * LINE_STEP); break;
    case EV_MOVE: point(w, x, y); break;
    case EV_DRAG:
        if (b->dragging && b->page) scroll_to(w, ui_scroll_from_thumb(scroll_at(w), b->page->doc->page_h, view_at(w).h, y, b->grip));
        else if (b->pressed < 0) point(w, x, y);
        break;
    case EV_UP: on_up(w, x, y, button); break;
    case EV_DOWN: case EV_DBL: on_down(w, ev, x, y, button); break;
    }
}

static void address_key(window_t *w, key_t k) {
    browser_t *b = w->st;
    if (k.key == K_ENTER) go_typed(w);
    else if (k.key == K_ESC) { type_address(w, false); show_address(b); }
    else if (k.key == K_TAB) type_address(w, false);
    else if (le_key(&b->address, k)) wm_invalidate(address_at(w));
}

static void on_key(window_t *w, key_t k) {
    browser_t *b = w->st;
    if (k.key == K_F5) { press(w, BB_RELOAD); return; }
    if ((k.mods & MOD_ALT) && k.key == K_LEFT) { press(w, BB_BACK); return; }
    if ((k.mods & MOD_ALT) && k.key == K_RIGHT) { press(w, BB_FORWARD); return; }
    if ((k.mods & MOD_CTRL) && tolower(k.key) == 'l') { type_address(w, true); return; }
    if (b->typing) { address_key(w, k); return; }
    if (!b->page) return;
    if (k.key == K_ESC && b->busy) { on_stop(w); return; }
    if (page_key(b->page, k)) { wm_invalidate(view_at(w)); return; }
    int at = b->page->scroll, screen = view_at(w).h - LINE_STEP;
    switch (k.key) {
    case K_UP: scroll_to(w, at - LINE_STEP); break;
    case K_DOWN: scroll_to(w, at + LINE_STEP); break;
    case K_PGUP: scroll_to(w, at - screen); break;
    case K_PGDN: case ' ': scroll_to(w, at + screen); break;
    case K_HOME: scroll_to(w, 0); break;
    case K_END: scroll_to(w, b->page->doc->page_h); break;
    case K_BACKSPACE: press(w, BB_BACK); break;
    }
}

static void on_tick(window_t *w, u64 now) {
    (void)now;
    browser_t *b = w->st;
    if (b->typing) wm_invalidate(address_at(w));
    else if (b->page && b->page->doc->focus && control_text(b->page->doc->focus)) wm_invalidate(view_at(w));
}

static void on_close(window_t *w) {
    browser_t *b = w->st;
    page_free(b->page);
    while (b->entries) entry_drop(&b->history[--b->entries]);
    trip_drop(&b->want);
    kfree(b->file);
    kfree(b);
}

void app_browser(const char *url) {
    window_t *w = wm_open("Browser", &ic_browser_16, MIN(820, scr_w - 100), MIN(600, scr_h - 80));
    if (!w) return;
    browser_t *b = kcalloc(sizeof *b);
    b->pressed = b->at = -1;
    w->st = b;
    w->min_w = 360;
    w->min_h = 200;
    w->paint = on_paint;
    w->mouse = on_mouse;
    w->key = on_key;
    w->tick = on_tick;
    w->close = on_close;
    w->stop = on_stop;
    w->timer = on_timer;
    w->timer_ms = WORK_EVERY;
    trip_t t = {.url = (char *)(url ? url : "gamma:home"), .method = "GET"};
    want(w, &t, -1);
}
