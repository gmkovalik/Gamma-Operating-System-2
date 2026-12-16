#include "gamma.h"
#include "gplus.h"

typedef struct ide ide_t;

#define KEYS_WAITING 32
#define KEY_NAME 12
#define RUN_MAX_LINES 400
#define STATUS_H 24

typedef struct { char *s; u32 c; } rline_t;

typedef struct run {
    gp_host host;
    gp *g;
    window_t *w;
    char name[64];
    char *src;
    rline_t lines[RUN_MAX_LINES];
    int nlines, scroll;
    lineedit_t in;
    bool asking, answered;
    char last_say[160];
    u32 *canvas;
    int cw, ch;
    int busy;
    char keys[KEYS_WAITING][KEY_NAME];
    int nkeys;
    bool closed, quit_req, failed, ended;
    u64 last_pump;
    ide_t *ide;
    void (*on_line)(void *ctx, const char *s);
    void *line_ctx;
} run_t;

static int pump_depth;
static void ide_report(ide_t *s, run_t *r, const char *err, int line);
static void ide_unlink(ide_t *s);

static void run_add(run_t *r, const char *s, u32 color) {
    int cols = 80;
    if (r->w) {
        int adv = font_glyph(&font_mono, 'm')->adv;
        cols = MAX(20, (wm_content(r->w).w - 24) / adv);
    }
    for (;;) {
        const char *nl = strchr(s, '\n');
        int len = nl ? (int)(nl - s) : (int)strlen(s);
        do {
            int k = MIN(len, cols);
            if (r->nlines == RUN_MAX_LINES) {
                kfree(r->lines[0].s);
                memmove(r->lines, r->lines + 1, sizeof(rline_t) * (RUN_MAX_LINES - 1));
                r->nlines--;
            }
            r->lines[r->nlines].s = strndup(s, k);
            r->lines[r->nlines].c = color;
            r->nlines++;
            s += k; len -= k;
        } while (len > 0);
        if (!nl) break;
        s = nl + 1;
    }
    r->scroll = 0;
    if (r->w) wm_invalidate_win(r->w);
}

static void run_free(run_t *r) {
    if (r->ide) ide_unlink(r->ide);
    if (r->g) gp_free(r->g);
    for (int i = 0; i < r->nlines; i++) kfree(r->lines[i].s);
    kfree(r->canvas);
    kfree(r->src);
    kfree(r);
}

static void pump(run_t *r, bool sleep) {
    (void)r;
    pump_depth++;
    wm_pump(sleep);
    pump_depth--;
}

static void h_say(void *u, const char *s) {
    run_t *r = u;
    if (r->on_line) r->on_line(r->line_ctx, s);
    strlcpy(r->last_say, s, sizeof r->last_say);
    run_add(r, s, C_BLACK);
}

static int h_ask(void *u, const char *prompt, char *out, int n) {
    run_t *r = u;
    if (!r->w) return 0;
    if (*prompt) run_add(r, prompt, C_LOGO);
    strlcpy(r->last_say, prompt, sizeof r->last_say);
    le_set(&r->in, "");
    r->asking = true;
    r->answered = false;
    wm_focus(r->w);
    wm_invalidate_win(r->w);
    while (!r->answered && !r->closed && !gp_stopped(r->g)) pump(r, true);
    r->asking = false;
    if (!r->answered) return 0;
    r->answered = false;
    strlcpy(out, r->in.buf, n);
    char echo[280];
    snprintf(echo, sizeof echo, "> %s", r->in.buf);
    run_add(r, echo, C_SHADOW);
    return 1;
}

static int h_poll(void *u) {
    run_t *r = u;
    u64 t = now_ms();
    if (t - r->last_pump >= 15) { r->last_pump = t; pump(r, false); }
    return !r->closed;
}

static int h_wait(void *u, int ms) {
    run_t *r = u;
    u64 until = now_ms() + (u64)MAX(ms, 0);
    while (now_ms() < until && !r->closed) pump(r, true);
    return !r->closed;
}

static rect_t canvas_rect(run_t *r) { rect_t c = wm_content(r->w); return R(c.x, c.y, r->cw, r->ch); }

static int h_window(void *u, const char *title, int w, int h) {
    run_t *r = u;
    if (!r->w) return 0;
    kfree(r->canvas);
    r->canvas = kmalloc((usize)w * h * 4);
    for (int i = 0; i < w * h; i++) r->canvas[i] = C_FACE;
    r->cw = w; r->ch = h;
    window_t *win = r->w;
    wm_invalidate_win(win);
    win->w = MIN(w + 2 * BORDER, scr_w);
    win->h = MIN(h + STATUS_H + 2 * BORDER + TITLE_H, scr_h - BAR_H);
    if (win->x + win->w > scr_w) win->x = MAX(0, scr_w - win->w);
    if (win->y + win->h > scr_h) win->y = MAX(BAR_H, scr_h - win->h);
    win->flags |= WF_FIXED;
    win->cursor = CUR_ARROW;
    wm_set_title(win, title);
    wm_invalidate_win(win);
    return 1;
}

static const font_t *size_font(int size) {
    static const font_t *const fonts[] = {&font_ui, &font_h2, &font_big, &font_bold, &font_ital, &font_body, &font_bodyb, &font_bodyi, &font_h3, &font_h1, &font_mono};
    return fonts[CLAMP(size, 1, ARRAY_LEN(fonts)) - 1];
}

static void h_draw(void *u, int op, const int *a, int na, const char *s, u32 c) {
    run_t *r = u;
    (void)na;
    if (!r->canvas) return;
    gfx_target(r->canvas, r->cw, r->ch);
    switch (op) {
    case GD_CLEAR: gfx_fill(0, 0, r->cw, r->ch, c); break;
    case GD_BOX: gfx_fill(a[0], a[1], a[2], a[3], c); break;
    case GD_OUTLINE: gfx_rect(a[0], a[1], a[2], a[3], c); break;
    case GD_CIRCLE: if (a[2] > 1) gfx_disc_aa(a[0], a[1], a[2], c); else gfx_disc(a[0], a[1], MAX(a[2], 1), c); break;
    case GD_DOT: gfx_pixel(a[0], a[1], c); break;
    case GD_LINE: gfx_line(a[0], a[1], a[2], a[3], c); break;
    case GD_TEXT: gfx_text(size_font(a[2]), a[0], a[1], s, c); break;
    case GD_BUTTON: ui_button(R(a[0], a[1], a[2], a[3]), s, a[4], true); break;
    case GD_PANEL: gfx_fill(a[0], a[1], a[2], a[3], c); gfx_bevel_out(a[0], a[1], a[2], a[3]); break;
    case GD_FIELD: gfx_fill(a[0], a[1], a[2], a[3], c); gfx_bevel_in(a[0], a[1], a[2], a[3]); break;
    }
    gfx_target(NULL, 0, 0);
    if (r->w) wm_invalidate(canvas_rect(r));
}

static int h_text_width(void *u, const char *s, int size) { (void)u; return gfx_text_w(size_font(size), s); }
static void h_timer(void *u, int ms) {
    run_t *r = u;
    if (!r->w) return;
    r->w->timer_ms = ms > 0 ? (u32)MAX(ms, 20) : 0;
    r->w->timer_next = now_ms() + r->w->timer_ms;
}
static void h_quit(void *u) { run_t *r = u; r->quit_req = true; }
static u64 h_millis(void *u) { (void)u; return now_ms(); }
static void h_date(void *u, int *d) {
    (void)u;
    datetime_t t;
    rtc_read(&t);
    d[0] = t.year; d[1] = t.month; d[2] = t.day; d[3] = t.hour; d[4] = t.min; d[5] = t.sec;
}
static file_t *find_named(const char *name) {
    if (strchr(name, '/')) return fs_find(name);
    char p[96];
    snprintf(p, sizeof p, "docs/%s", name);
    file_t *f = fs_find(p);
    if (!f) { snprintf(p, sizeof p, "gplus/%s", name); f = fs_find(p); }
    return f;
}
static char *h_load(void *u, const char *name) {
    (void)u;
    file_t *f = find_named(name);
    char *d = f && !fs_private(f->name) && memory_spare((u64)f->size * 2) ? kmalloc_try(f->size + 1) : NULL;
    if (!d) return NULL;
    memcpy(d, f->data, f->size);
    d[f->size] = 0;
    return d;
}
static int h_save(void *u, const char *name, const char *data, int len) {
    (void)u;
    char p[96];
    if (strchr(name, '/')) { if (!starts_with(name, "docs/")) return 0; strlcpy(p, name, sizeof p); }
    else snprintf(p, sizeof p, "docs/%s", name);
    bool ok = !fs_private(p) && !fs_runs(p) && fs_write(p, data, len) != NULL;
    if (ok) wm_invalidate(R(0, 0, scr_w, scr_h));
    return ok;
}
static char *h_files(void *u) {
    (void)u;
    usize n = 1;
    for (int i = 0; i < FS_MAX; i++) if (fs_files[i].used && fs_files[i].folder == FS_DOCS) n += strlen(fs_files[i].name) + 1;
    char *s = kmalloc(n);
    s[0] = 0;
    for (int i = 0; i < FS_MAX; i++)
        if (fs_files[i].used && fs_files[i].folder == FS_DOCS && !fs_private(fs_files[i].name)) { strlcat(s, fs_files[i].name, n); strlcat(s, "\n", n); }
    return s;
}

static void run_problem(run_t *r) {
    const char *e = gp_error(r->g);
    if (!e) return;
    r->failed = true;
    char m[340];
    snprintf(m, sizeof m, "Problem: %s", e);
    run_add(r, m, 0xC00000);
    strlcpy(r->last_say, m, sizeof r->last_say);
    if (r->ide) ide_report(r->ide, r, e, gp_error_line(r->g));
}

static bool run_after(run_t *r) {
    if (r->busy) return true;
    if (r->closed) { if (!r->w) run_free(r); return false; }
    run_problem(r);
    if (r->quit_req && r->w) wm_close_later(r->w);
    return true;
}

static const char *key_name(key_t k, char *buf) {
    switch (k.key) {
    case K_UP: return "up";
    case K_DOWN: return "down";
    case K_LEFT: return "left";
    case K_RIGHT: return "right";
    case K_ENTER: return "enter";
    case K_ESC: return "escape";
    case K_BACKSPACE: return "backspace";
    case K_TAB: return "tab";
    case K_DELETE: return "delete";
    case K_HOME: return "home";
    case K_END: return "end";
    case K_PGUP: return "pageup";
    case K_PGDN: return "pagedown";
    case ' ': return "space";
    }
    if (k.key >= K_F1 && k.key <= K_F12) { snprintf(buf, 8, "f%d", k.key - K_F1 + 1); return buf; }
    if (k.key > 32 && k.key < 127) { buf[0] = (char)k.key; buf[1] = 0; return buf; }
    return NULL;
}

static void run_event(run_t *r, int ev, int x, int y, const char *key) {
    if (r->failed || !r->g || gp_stopped(r->g) || !gp_handles(r->g, ev)) return;
    if (r->busy) {
        if (ev == GE_KEY && r->nkeys < KEYS_WAITING) strlcpy(r->keys[r->nkeys++], key, KEY_NAME);
        return;
    }
    if (pump_depth > 6) return;
    r->busy++;
    gp_event(r->g, ev, x, y, key);
    for (int done = 0; done < KEYS_WAITING && r->nkeys && !r->closed && !gp_stopped(r->g); done++) {
        char next[KEY_NAME];
        memcpy(next, r->keys[0], KEY_NAME);
        memmove(r->keys[0], r->keys[1], (usize)--r->nkeys * KEY_NAME);
        gp_event(r->g, GE_KEY, 0, 0, next);
    }
    r->busy--;
    run_after(r);
}

static rect_t text_area(window_t *w) { rect_t c = wm_content(w); return R(c.x + 6, c.y + 6, c.w - 12, c.h - 12 - STATUS_H); }
static rect_t input_rect(window_t *w) { rect_t c = wm_content(w); return R(c.x + 6, c.y + c.h - STATUS_H - 2, c.w - 12, STATUS_H); }

static void run_paint(window_t *w, rect_t c) {
    run_t *r = w->st;
    gfx_fill(c.x, c.y, c.w, c.h, C_FACE);
    if (r->canvas) {
        gfx_blit(r->canvas, r->cw, 0, 0, c.x, c.y, MIN(r->cw, c.w), MIN(r->ch, c.h));
        int sy = c.y + r->ch;
        gfx_hline(c.x, sy, c.w, C_WHITE);
        if (r->asking) {
            int tw = gfx_text_w(&font_ui, r->last_say);
            gfx_text(&font_ui, c.x + 6, sy + 5, r->last_say, C_BLACK);
            le_draw(&r->in, R(c.x + tw + 12, sy + 2, c.w - tw - 18, STATUS_H - 3), &font_ui, wm_focused() == w, caret_visible);
        } else {
            gfx_text_ellipsis(&font_ui, c.x + 6, sy + 5, c.w - 12, r->last_say, r->failed ? 0xC00000 : C_BLACK);
        }
        return;
    }
    rect_t t = text_area(w);
    ui_field(t);
    int lh = font_mono.height + 1;
    int vis = (t.h - 8) / lh;
    int first = MAX(0, r->nlines - vis - r->scroll);
    rect_t old = gfx_get_clip();
    gfx_set_clip(rect_intersect(old, R(t.x + 2, t.y + 2, t.w - 4, t.h - 4)));
    int y = t.y + 4;
    for (int i = first; i < r->nlines && i < first + vis; i++, y += lh) gfx_text(&font_mono, t.x + 6, y, r->lines[i].s, r->lines[i].c);
    gfx_set_clip(old);
    rect_t ir = input_rect(w);
    if (r->asking) le_draw(&r->in, ir, &font_mono, wm_focused() == w, caret_visible);
    else {
        const char *st = r->failed ? "The program stopped because of a problem." : r->ended ? "The program has finished. Close this window when you are done."
                       : r->busy ? "Running..." : "Waiting for you.";
        gfx_text_ellipsis(&font_ui, ir.x + 2, ir.y + 5, ir.w - 4, st, r->failed ? 0xC00000 : C_DARK);
    }
}

static void run_key(window_t *w, key_t k) {
    run_t *r = w->st;
    if (r->asking) {
        if (k.key == K_ENTER) { r->answered = true; return; }
        if (le_key(&r->in, k)) wm_invalidate_win(w);
        return;
    }
    if (!r->canvas && (k.key == K_PGUP || k.key == K_PGDN)) {
        r->scroll = CLAMP(r->scroll + (k.key == K_PGUP ? 10 : -10), 0, r->nlines);
        wm_invalidate_win(w);
        return;
    }
    char b[8];
    const char *name = key_name(k, b);
    if (name) run_event(r, GE_KEY, 0, 0, name);
}

static void run_mouse(window_t *w, int ev, int x, int y, int b) {
    run_t *r = w->st;
    if (ev == EV_WHEEL && !r->canvas) { r->scroll = CLAMP(r->scroll + b * 3, 0, r->nlines); wm_invalidate_win(w); return; }
    if (!r->canvas || x >= r->cw || y >= r->ch || x < 0 || y < 0) return;
    if (ev == EV_DOWN || ev == EV_DBL) run_event(r, GE_CLICK, x, y, NULL);
    else if (ev == EV_DRAG) run_event(r, GE_DRAG, x, y, NULL);
}

static void run_tick(window_t *w, u64 now) {
    run_t *r = w->st;
    (void)now;
    if (r->asking) wm_invalidate_win(w);
}

static void run_timer(window_t *w) { run_event(w->st, GE_TICK, 0, 0, NULL); }

static void run_stop(window_t *w) {
    run_t *r = w->st;
    r->closed = true;
    if (r->g) gp_stop(r->g);
}

static void run_close(window_t *w) {
    run_t *r = w->st;
    run_stop(w);
    r->w = NULL;
    if (!r->busy) run_free(r);
}

static void run_start(window_t *w) {
    run_t *r = w->st;
    w->timer_ms = 0;
    w->timer = run_timer;
    r->g = gp_new(r->src, &r->host);
    kfree(r->src);
    r->src = NULL;
    if (gp_error(r->g)) { run_problem(r); return; }
    r->busy++;
    gp_run(r->g);
    r->busy--;
    if (!run_after(r)) return;
    if (!r->failed && !r->canvas && !gp_handles(r->g, GE_KEY)) { r->ended = true; if (r->w) wm_invalidate_win(r->w); }
}

static run_t *run_source(const char *name, const char *src, ide_t *ide) {
    char title[96];
    snprintf(title, sizeof title, "G+ - %s", name);
    window_t *w = wm_open(title, &ic_gpfile_16, 600, 380);
    if (!w) return NULL;
    run_t *r = kcalloc(sizeof(run_t));
    r->w = w;
    r->ide = ide;
    strlcpy(r->name, name, sizeof r->name);
    r->src = strdup(src);
    gp_host h = {r, h_say, h_ask, h_poll, h_wait, h_window, h_draw, h_text_width, h_timer, h_quit, h_millis, h_date, h_load, h_save, h_files};
    r->host = h;
    w->st = r;
    w->paint = run_paint;
    w->key = run_key;
    w->mouse = run_mouse;
    w->tick = run_tick;
    w->close = run_close;
    w->stop = run_stop;
    w->timer = run_start;
    w->timer_ms = 1;
    w->timer_next = 0;
    return r;
}

void gp_run_file(const char *path) {
    file_t *f = find_named(path);
    if (!f) { wm_toast("There is no G+ program with that name."); return; }
    run_source(f->name, f->data, NULL);
}

struct ide {
    window_t *w;
    char *buf;
    int len, cap;
    int cur, anchor;
    int want_col;
    int top, hscroll;
    lineedit_t name;
    bool name_focus, selecting;
    int pressed;
    int err_line;
    char status[200];
    u32 status_color;
    run_t *run;
    int sb_drag, sb_off;
};

static char *clipboard;
enum { TB_NEW, TB_OPEN, TB_SAVE, TB_RUN, TB_STOP, TB_LEARN, TB_COUNT };
static const char *tb_labels[TB_COUNT] = {"New", "Open", "Save", "Run", "Stop", "Learn G+"};
static const int tb_w[TB_COUNT] = {52, 58, 54, 52, 52, 76};

static int adv(void) { return font_glyph(&font_mono, 'm')->adv; }
static int lh(void) { return font_mono.height + 2; }
static rect_t tb_rect(window_t *w, int i) {
    rect_t c = wm_content(w);
    int x = c.x + 6;
    for (int k = 0; k < i; k++) x += tb_w[k] + 4;
    if (i >= TB_RUN) x += 10;
    if (i >= TB_LEARN) x += 10;
    return R(x, c.y + 6, tb_w[i], 24);
}
static rect_t name_rect(window_t *w) { rect_t c = wm_content(w); rect_t l = tb_rect(w, TB_LEARN); int x = l.x + l.w + 56; return R(x, c.y + 6, MAX(80, c.x + c.w - 8 - x), 24); }
static rect_t edit_rect(window_t *w) { rect_t c = wm_content(w); return R(c.x + 6, c.y + 36, c.w - 12, c.h - 36 - 26); }
static rect_t gutter(window_t *w) { rect_t e = edit_rect(w); return R(e.x + 2, e.y + 2, 42, e.h - 4); }
static rect_t text_rect(window_t *w) { rect_t e = edit_rect(w); return R(e.x + 46, e.y + 2, e.w - 46 - 18, e.h - 4); }
static rect_t vbar(window_t *w) { rect_t e = edit_rect(w); return R(e.x + e.w - 18, e.y + 2, 16, e.h - 4); }

static int line_count(ide_t *s) { int n = 1; for (int i = 0; i < s->len; i++) if (s->buf[i] == '\n') n++; return n; }
static int line_of(ide_t *s, int pos) { int n = 0; for (int i = 0; i < pos && i < s->len; i++) if (s->buf[i] == '\n') n++; return n; }
static int line_start(ide_t *s, int line) {
    int pos = 0;
    for (int l = 0; l < line && pos < s->len; pos++) if (s->buf[pos] == '\n') l++;
    return pos;
}
static int line_end(ide_t *s, int pos) { while (pos < s->len && s->buf[pos] != '\n') pos++; return pos; }
static int col_of(ide_t *s, int pos) { int st = pos; while (st > 0 && s->buf[st - 1] != '\n') st--; return pos - st; }
static int vis_lines(window_t *w) { return MAX(1, text_rect(w).h / lh()); }

static void ide_title(ide_t *s) {
    char t[96];
    snprintf(t, sizeof t, "G+ Editor - %s%s", s->name.len ? s->name.buf : "untitled.gp", s->w->unsaved ? " *" : "");
    if (strcmp(t, s->w->title)) wm_set_title(s->w, t);
}
static void set_status(ide_t *s, const char *m, u32 c) { strlcpy(s->status, m, sizeof s->status); s->status_color = c; }

static void ensure_visible(ide_t *s) {
    window_t *w = s->w;
    int l = line_of(s, s->cur), vis = vis_lines(w);
    if (l < s->top) s->top = l;
    if (l >= s->top + vis) s->top = l - vis + 1;
    int x = col_of(s, s->cur) * adv(), tw = text_rect(w).w - 8;
    if (x < s->hscroll) s->hscroll = MAX(0, x - tw / 3);
    if (x > s->hscroll + tw) s->hscroll = x - tw + tw / 3;
}

static void changed(ide_t *s) {
    s->w->unsaved = true;
    s->err_line = 0;
    if (s->status_color == 0xC00000) set_status(s, "", C_BLACK);
    ide_title(s);
}

static bool has_sel(ide_t *s) { return s->anchor >= 0 && s->anchor != s->cur; }
static int sel_a(ide_t *s) { return MIN(s->anchor, s->cur); }
static int sel_b(ide_t *s) { return MAX(s->anchor, s->cur); }

static void insert(ide_t *s, const char *t, int n) {
    if (s->len + n + 1 > s->cap) { s->cap = (s->len + n + 1) * 2; s->buf = krealloc(s->buf, s->cap); }
    memmove(s->buf + s->cur + n, s->buf + s->cur, s->len - s->cur);
    memcpy(s->buf + s->cur, t, n);
    s->len += n;
    s->cur += n;
    s->buf[s->len] = 0;
    changed(s);
}
static void erase(ide_t *s, int a, int b) {
    if (b <= a) return;
    memmove(s->buf + a, s->buf + b, s->len - b);
    s->len -= b - a;
    s->buf[s->len] = 0;
    if (s->cur > b) s->cur -= b - a; else if (s->cur > a) s->cur = a;
    changed(s);
}
static void erase_sel(ide_t *s) { if (has_sel(s)) { int a = sel_a(s), b = sel_b(s); s->cur = a; erase(s, a, b); } s->anchor = -1; }

static void set_text(ide_t *s, const char *t) {
    s->len = strlen(t);
    s->cap = s->len + 256;
    kfree(s->buf);
    s->buf = kmalloc(s->cap);
    memcpy(s->buf, t, s->len + 1);
    s->cur = 0; s->anchor = -1; s->top = 0; s->hscroll = 0; s->err_line = 0;
    s->w->unsaved = false;
}

static const char *const kw[] = {"if", "then", "else", "end", "repeat", "times", "for", "from", "to", "step", "each", "in", "while",
    "function", "return", "say", "ask", "add", "remove", "stop", "skip", "when", "and", "or", "not", "true", "false", "nothing",
    "try", "catch", "use", 0};
static const char *const bi[] = {"length", "text", "number", "round", "abs", "sqrt", "random", "upper", "lower", "join", "split",
    "contains", "time", "wait", "min", "max", "rgb", "window", "clear", "box", "outline", "circle", "line", "write", "button",
    "inside", "timer", "quit", "dot", "textwidth", "sin", "cos", "hour", "minute", "second", "day", "month", "year", "keys", "has",
    "type", "slice", "find", "replace", "trim", "sort", "reverse", "insert", "range", "code", "char", "error", "load", "save",
    "files", "copy", "panel", "field", 0};
static bool word_in(const char *s, int n, const char *const *list) {
    for (int i = 0; list[i]; i++) if ((int)strlen(list[i]) == n && !strncasecmp(list[i], s, n)) return true;
    return false;
}
#define COL_KW 0x1F4FA8
#define COL_BI 0x006868
#define COL_STR 0x9A1010
#define COL_NUM 0x207020
#define COL_REM 0x7A7A7A

static void draw_code_line(const char *p, int n, int x, int y) {
    int a = adv(), i = 0;
    while (i < n) {
        int st = i;
        u32 c = C_BLACK;
        char ch = p[i];
        if (ch == '#') { i = n; c = COL_REM; }
        else if (ch == '"') { i++; while (i < n && p[i] != '"') { if (p[i] == '\\' && i + 1 < n) i++; i++; } if (i < n) i++; c = COL_STR; }
        else if (isdigit(ch)) { while (i < n && (isdigit(p[i]) || p[i] == '.')) i++; c = COL_NUM; }
        else if (isalpha(ch) || ch == '_') {
            while (i < n && (isalnum(p[i]) || p[i] == '_')) i++;
            c = word_in(p + st, i - st, kw) ? COL_KW : word_in(p + st, i - st, bi) ? COL_BI : C_BLACK;
        } else i++;
        gfx_text_n(&font_mono, x + st * a, y, p + st, i - st, c);
    }
}

static void ide_paint(window_t *w, rect_t c) {
    ide_t *s = w->st;
    gfx_fill(c.x, c.y, c.w, c.h, C_FACE);
    for (int i = 0; i < TB_COUNT; i++) {
        bool en = i != TB_STOP || (s->run && s->run->w);
        ui_button(tb_rect(w, i), tb_labels[i], s->pressed == i, en);
    }
    rect_t nr = name_rect(w);
    gfx_text(&font_ui, nr.x - 44, nr.y + 5, "Name:", C_BLACK);
    le_draw(&s->name, nr, &font_ui, s->name_focus && wm_focused() == w, caret_visible);

    rect_t e = edit_rect(w);
    ui_field(e);
    rect_t g = gutter(w), t = text_rect(w);
    gfx_fill(g.x, g.y, g.w, g.h, 0xE4E4E4);
    gfx_vline(g.x + g.w, g.y, g.h, C_SHADOW);
    int a = adv(), h = lh(), vis = vis_lines(w), total = line_count(s);
    int pos = line_start(s, s->top);
    int ca = has_sel(s) ? sel_a(s) : -1, cb = has_sel(s) ? sel_b(s) : -1;
    rect_t old = gfx_get_clip();
    for (int l = s->top; l < total && l < s->top + vis; l++) {
        int y = t.y + (l - s->top) * h;
        int end = line_end(s, pos);
        char num[12];
        snprintf(num, sizeof num, "%d", l + 1);
        bool errl = s->err_line == l + 1;
        if (errl) gfx_fill(g.x, y, g.w, h, 0xE8A0A0);
        gfx_text(&font_mono, g.x + g.w - 6 - gfx_text_w(&font_mono, num), y + 1, num, errl ? 0x800000 : C_SHADOW);
        gfx_set_clip(rect_intersect(old, t));
        int x0 = t.x + 4 - s->hscroll;
        if (errl) gfx_fill(t.x, y, t.w, h, 0xF8DADA);
        if (ca >= 0 && cb > pos && ca <= end) {
            int sa = MAX(ca, pos), sb = MIN(cb, end);
            int ex = (cb > end) ? a / 2 : 0;
            gfx_fill(x0 + (sa - pos) * a, y, (sb - sa) * a + ex, h, 0xB8C8E8);
        }
        draw_code_line(s->buf + pos, end - pos, x0, y + 1);
        if (s->cur >= pos && s->cur <= end && wm_focused() == w && !s->name_focus && caret_visible)
            gfx_fill(x0 + (s->cur - pos) * a, y, 2, h, C_BLACK);
        gfx_set_clip(old);
        pos = end + 1;
    }
    ui_scrollbar(vbar(w), total, vis, s->top);
    int sy = c.y + c.h - 22;
    gfx_hline(c.x, sy - 2, c.w, C_WHITE);
    char pos_s[40];
    snprintf(pos_s, sizeof pos_s, "Line %d, column %d", line_of(s, s->cur) + 1, col_of(s, s->cur) + 1);
    gfx_text(&font_ui, c.x + 8, sy + 2, pos_s, C_DARK);
    const char *st = s->status[0] ? s->status : "F5 runs the program.  Ctrl+S saves it in Documents.";
    gfx_text_ellipsis(&font_ui, c.x + 160, sy + 2, c.w - 170, st, s->status[0] ? s->status_color : C_DARK);
}

static void ide_save(ide_t *s) {
    if (!s->name.len) { s->name_focus = true; set_status(s, "Type a name for the program first, then save.", 0xC00000); wm_invalidate_win(s->w); return; }
    char nm[80], path[96];
    strlcpy(nm, s->name.buf, sizeof nm);
    const char *base = strrchr(nm, '/') ? strrchr(nm, '/') + 1 : nm;
    snprintf(path, sizeof path, "docs/%s%s", base, ends_with_ci(base, ".gp") ? "" : ".gp");
    if (!fs_write(path, s->buf, s->len)) {
        char m[128];
        snprintf(m, sizeof m, "Not saved: %s.", fs_error());
        set_status(s, m, 0xC00000);
        wm_invalidate_win(s->w);
        return;
    }
    le_set(&s->name, path + 5);
    s->w->unsaved = false;
    char m[120];
    snprintf(m, sizeof m, "Saved in Documents as %s.", path + 5);
    set_status(s, m, C_BLACK);
    ide_title(s);
    wm_invalidate(R(0, 0, scr_w, scr_h));
}

static void ide_unlink(ide_t *s) { s->run = NULL; if (s->w) wm_invalidate_win(s->w); }

static void ide_report(ide_t *s, run_t *r, const char *err, int line) {
    (void)r;
    set_status(s, err, 0xC00000);
    if (line > 0) {
        s->err_line = line;
        s->cur = line_start(s, line - 1);
        s->anchor = -1;
        ensure_visible(s);
    }
    wm_invalidate_win(s->w);
}

static void ide_stop(ide_t *s) {
    if (s->run && s->run->w) wm_close_later(s->run->w);
}

static void ide_run(ide_t *s) {
    if (s->run) {
        run_t *old = s->run;
        old->ide = NULL;
        s->run = NULL;
        if (old->w) wm_close_later(old->w);
    }
    s->err_line = 0;
    set_status(s, "Running...", C_BLACK);
    s->run = run_source(s->name.len ? s->name.buf : "untitled.gp", s->buf, s);
    wm_invalidate_win(s->w);
}

static char open_names[40][72];
static const char *open_ptrs[40];
static int open_n;
static window_t *open_for;

static void ide_load(ide_t *s, const char *path) {
    file_t *f = find_named(path);
    if (!f) { set_status(s, "That file was not found.", 0xC00000); return; }
    set_text(s, f->data);
    le_set(&s->name, f->name);
    char m[120];
    snprintf(m, sizeof m, f->folder == FS_GPLUS ? "Opened the example %s. Saving puts your copy in Documents." : "Opened %s.", f->name);
    set_status(s, m, C_BLACK);
    ide_title(s);
}

static void open_chosen(int i, void *ctx) {
    (void)ctx;
    if (!wm_alive(open_for) || i < 0 || i >= open_n || !open_names[i][0]) return;
    ide_load(open_for->st, open_names[i]);
    wm_invalidate_win(open_for);
}

static void ide_new(window_t *w) {
    ide_t *s = w->st;
    set_text(s, "# A new G+ program\nsay \"Hello!\"\n");
    le_set(&s->name, "untitled.gp");
    set_status(s, "", C_BLACK);
    ide_title(s);
    wm_invalidate_win(w);
}

static void ide_open_menu(window_t *w) {
    ide_t *s = w->st;
    open_n = 0;
    for (int pass = 0; pass < 2; pass++) {
        int folder = pass == 0 ? FS_GPLUS : FS_DOCS;
        if (pass == 1 && open_n) { open_names[open_n][0] = 0; open_ptrs[open_n] = open_names[open_n]; open_n++; }
        for (int i = 0; i < FS_MAX && open_n < 39; i++) {
            file_t *f = &fs_files[i];
            if (!f->used || f->folder != folder || !ends_with_ci(f->name, ".gp")) continue;
            snprintf(open_names[open_n], 72, "%s/%s", folder == FS_GPLUS ? "gplus" : "docs", f->name);
            open_ptrs[open_n] = open_names[open_n];
            open_n++;
        }
    }
    open_for = w;
    rect_t b = tb_rect(s->w, TB_OPEN);
    wm_popup(s->w, b.x, b.y + b.h, open_ptrs, open_n, open_chosen, NULL);
}

static void tb_action(ide_t *s, int i) {
    switch (i) {
    case TB_NEW: ask_discard(s->w, ide_new); break;
    case TB_OPEN: ask_discard(s->w, ide_open_menu); break;
    case TB_SAVE: ide_save(s); break;
    case TB_RUN: ide_run(s); break;
    case TB_STOP: ide_stop(s); break;
    case TB_LEARN: app_browser("gamma:gplus"); break;
    }
}

static int pos_at(ide_t *s, int x, int y) {
    rect_t t = text_rect(s->w);
    int l = CLAMP(s->top + (y - t.y) / lh(), 0, line_count(s) - 1);
    int st = line_start(s, l), en = line_end(s, st);
    int col = (x - t.x - 4 + s->hscroll + adv() / 2) / adv();
    return st + CLAMP(col, 0, en - st);
}

static void ide_mouse(window_t *w, int ev, int x, int y, int b) {
    ide_t *s = w->st;
    rect_t c = wm_content(w);
    x += c.x; y += c.y;
    rect_t t = text_rect(w), vb = vbar(w);
    int total = line_count(s), vis = vis_lines(w);
    if (ev == EV_MOVE) { w->cursor = rect_has(t, x, y) || rect_has(name_rect(w), x, y) ? CUR_TEXT : CUR_ARROW; return; }
    if (ev == EV_WHEEL) { s->top = CLAMP(s->top + b * 3, 0, MAX(0, total - vis)); wm_invalidate_win(w); return; }
    if (ev == EV_DOWN || ev == EV_DBL) {
        for (int i = 0; i < TB_COUNT; i++) if (rect_has(tb_rect(w, i), x, y)) { s->pressed = i; wm_invalidate_win(w); return; }
        s->name_focus = rect_has(name_rect(w), x, y);
        if (s->name_focus) { le_click(&s->name, name_rect(w), &font_ui, x); wm_invalidate_win(w); return; }
        if (rect_has(vb, x, y)) {
            int hit = ui_scroll_hit(vb, total, vis, s->top, y, &s->sb_off);
            if (hit == 1) s->top--;
            else if (hit == 2) s->top++;
            else if (hit == 3) s->top -= vis;
            else if (hit == 4) s->top += vis;
            else if (hit == 5) s->sb_drag = 1;
            s->top = CLAMP(s->top, 0, MAX(0, total - vis));
            wm_invalidate_win(w);
            return;
        }
        if (rect_has(edit_rect(w), x, y)) {
            int p = pos_at(s, x, y);
            if (ev == EV_DBL) {
                int a = p, e = p;
                while (a > 0 && (isalnum(s->buf[a - 1]) || s->buf[a - 1] == '_')) a--;
                while (e < s->len && (isalnum(s->buf[e]) || s->buf[e] == '_')) e++;
                s->anchor = a; s->cur = e;
            } else { s->cur = p; s->anchor = p; s->selecting = true; }
            s->want_col = col_of(s, s->cur);
            wm_invalidate_win(w);
        }
    } else if (ev == EV_DRAG) {
        if (s->sb_drag) { s->top = CLAMP(ui_scroll_from_thumb(vb, total, vis, y, s->sb_off), 0, MAX(0, total - vis)); wm_invalidate_win(w); return; }
        if (s->selecting) {
            if (y < t.y && s->top > 0) s->top--;
            if (y > t.y + t.h && s->top < total - vis) s->top++;
            s->cur = pos_at(s, x, y);
            wm_invalidate_win(w);
        }
    } else if (ev == EV_UP) {
        s->sb_drag = 0;
        s->selecting = false;
        if (s->anchor == s->cur) s->anchor = -1;
        if (s->pressed >= 0) {
            int i = s->pressed;
            s->pressed = -1;
            wm_invalidate_win(w);
            if (rect_has(tb_rect(w, i), x, y)) tb_action(s, i);
        }
    }
}

static bool block_starter(const char *p, int n) {
    while (n && *p == ' ') p++, n--;
    static const char *const st[] = {"if ", "else", "repeat ", "for ", "while ", "function ", "when ", "try", "catch", 0};
    for (int i = 0; st[i]; i++) { int k = strlen(st[i]); if (n >= k && !strncasecmp(p, st[i], k)) return true; }
    return false;
}

static void ide_key(window_t *w, key_t k) {
    ide_t *s = w->st;
    bool ctrl = k.mods & MOD_CTRL, shift = k.mods & MOD_SHIFT;
    if (k.key == K_F5) { ide_run(s); return; }
    if (ctrl && (k.key == 's' || k.key == 'S')) { ide_save(s); return; }
    if (s->name_focus) {
        if (k.key == K_ENTER || k.key == K_TAB || k.key == K_ESC) s->name_focus = false;
        else if (le_key(&s->name, k)) { ide_title(s); }
        wm_invalidate_win(w);
        return;
    }
    int l = line_of(s, s->cur), ls = line_start(s, l), le = line_end(s, ls);
    bool move = false;
    int before = s->cur;
    if (ctrl && (k.key == 'a' || k.key == 'A')) { s->anchor = 0; s->cur = s->len; wm_invalidate_win(w); return; }
    if (ctrl && (k.key == 'c' || k.key == 'C' || k.key == 'x' || k.key == 'X')) {
        if (has_sel(s)) {
            kfree(clipboard);
            clipboard = strndup(s->buf + sel_a(s), sel_b(s) - sel_a(s));
            if (k.key == 'x' || k.key == 'X') erase_sel(s);
        }
        ensure_visible(s);
        wm_invalidate_win(w);
        return;
    }
    if (ctrl && (k.key == 'v' || k.key == 'V')) {
        if (clipboard) { erase_sel(s); insert(s, clipboard, strlen(clipboard)); }
        ensure_visible(s);
        wm_invalidate_win(w);
        return;
    }
    switch (k.key) {
    case K_LEFT: if (s->cur > 0) s->cur--; move = true; s->want_col = col_of(s, s->cur); break;
    case K_RIGHT: if (s->cur < s->len) s->cur++; move = true; s->want_col = col_of(s, s->cur); break;
    case K_UP: case K_DOWN: case K_PGUP: case K_PGDN: {
        int d = k.key == K_UP ? -1 : k.key == K_DOWN ? 1 : k.key == K_PGUP ? -vis_lines(w) : vis_lines(w);
        int nl = CLAMP(l + d, 0, line_count(s) - 1);
        int st = line_start(s, nl), en = line_end(s, st);
        s->cur = st + MIN(s->want_col, en - st);
        if (k.key == K_PGUP || k.key == K_PGDN) s->top = CLAMP(s->top + d, 0, MAX(0, line_count(s) - vis_lines(w)));
        move = true;
        break;
    }
    case K_HOME: {
        if (ctrl) s->cur = 0;
        else {
            int f = ls;
            while (f < le && s->buf[f] == ' ') f++;
            s->cur = s->cur == f ? ls : f;
        }
        move = true;
        s->want_col = col_of(s, s->cur);
        break;
    }
    case K_END: s->cur = ctrl ? s->len : le; move = true; s->want_col = col_of(s, s->cur); break;
    case K_ESC: s->anchor = -1; break;
    case K_ENTER: {
        erase_sel(s);
        int ind = 0;
        while (ls + ind < le && s->buf[ls + ind] == ' ') ind++;
        if (block_starter(s->buf + ls, s->cur - ls)) ind += 4;
        char t[80];
        t[0] = '\n';
        for (int i = 0; i < ind && i < 70; i++) t[1 + i] = ' ';
        insert(s, t, 1 + MIN(ind, 70));
        break;
    }
    case K_TAB: erase_sel(s); insert(s, "    ", 4 - col_of(s, s->cur) % 4); break;
    case K_BACKSPACE:
        if (has_sel(s)) erase_sel(s);
        else if (s->cur > 0) {
            int c = col_of(s, s->cur), n = 1;
            bool spaces = true;
            for (int i = ls; i < s->cur; i++) if (s->buf[i] != ' ') spaces = false;
            if (spaces && c > 0) n = c % 4 ? c % 4 : 4;
            erase(s, s->cur - n, s->cur);
        }
        break;
    case K_DELETE:
        if (has_sel(s)) erase_sel(s);
        else if (s->cur < s->len) erase(s, s->cur, s->cur + 1);
        break;
    default:
        if (k.key >= 32 && k.key < 127 && !(k.mods & (MOD_CTRL | MOD_ALT))) {
            erase_sel(s);
            char ch = (char)k.key;
            insert(s, &ch, 1);
            int nls = line_start(s, line_of(s, s->cur)), f = nls;
            while (f < s->cur && s->buf[f] == ' ') f++;
            int wl = s->cur - f;
            bool lone = line_end(s, s->cur) == s->cur;
            if (lone && f - nls >= 4 && ((wl == 3 && !strncmp(s->buf + f, "end", 3)) || (wl == 4 && !strncmp(s->buf + f, "else", 4)) ||
                                         (wl == 5 && !strncmp(s->buf + f, "catch", 5)))) {
                int sv = s->cur;
                s->cur = nls;
                erase(s, nls, nls + 4);
                s->cur = sv - 4;
            }
        }
        break;
    }
    if (move) {
        if (shift) { if (s->anchor < 0) s->anchor = before; }
        else s->anchor = -1;
    } else if (k.key != K_ESC) s->want_col = col_of(s, s->cur);
    ensure_visible(s);
    wm_invalidate_win(w);
}

static void ide_tick(window_t *w, u64 now) { (void)now; wm_invalidate(edit_rect(w)); if (((ide_t *)w->st)->name_focus) wm_invalidate(name_rect(w)); }

static void ide_close(window_t *w) {
    ide_t *s = w->st;
    if (s->run) s->run->ide = NULL;
    if (open_for == s->w) open_for = NULL;
    kfree(s->buf);
    kfree(s);
}

void app_gplus(const char *path) {
    window_t *w = wm_open("G+ Editor", &ic_gplus_16, 720, 520);
    if (!w) return;
    ide_t *s = kcalloc(sizeof(ide_t));
    s->w = w;
    s->pressed = -1;
    s->anchor = -1;
    w->st = s;
    w->min_w = 520;
    w->min_h = 260;
    w->paint = ide_paint;
    w->mouse = ide_mouse;
    w->key = ide_key;
    w->tick = ide_tick;
    w->close = ide_close;
    set_text(s, "# My first G+ program\n# Press F5 (or the Run button) to run it.\n\nname = ask \"What is your name?\"\nsay \"Hello, \" + name + \"!\"\n");
    le_set(&s->name, "hello-me.gp");
    if (path && *path) ide_load(s, path);
    ide_title(s);
}

typedef struct { void (*out)(void *ctx, const char *s); void *ctx; const bool *stop; u64 last_pump; } inline_t;

static void inline_say(void *u, const char *s) { inline_t *l = u; l->out(l->ctx, s); }
static int inline_poll(void *u) {
    inline_t *l = u;
    u64 t = now_ms();
    if (t - l->last_pump >= 15) { l->last_pump = t; wm_pump(false); }
    return !*l->stop;
}

void gp_run_inline(const char *code, void (*out)(void *ctx, const char *s), void *ctx, const bool *stop) {
    inline_t line = {out, ctx, stop, now_ms()};
    gp_host h = {0};
    h.say = inline_say;
    h.poll = inline_poll;
    h.u = &line;
    h.millis = h_millis;
    h.date = h_date;
    h.load = h_load;
    h.save = h_save;
    h.files = h_files;
    h.text_width = h_text_width;
    gp *g = gp_new(code, &h);
    if (!gp_error(g)) gp_run(g);
    if (gp_error(g)) {
        char m[340];
        snprintf(m, sizeof m, "g+: %s", gp_error(g));
        out(ctx, m);
    }
    gp_free(g);
}
