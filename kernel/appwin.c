#include "store.h"

#define ROW_H 46
#define HEAD_H 40
#define STATUS_H 24
#define BAR_W 16
#define BUTTON_W 76
#define ROW_BUTTONS 3
#define STEPS_PER_WHEEL 2

enum { VIEW_HERE, VIEW_MORE };

typedef struct {
    apps_t here, more;
    int view, top, grip;
    bool dragging, loaded, loading, cancel;
    char status[200], line1[160];
    char asked[40];
} store_t;

static rect_t tab_rect(int i) { return R(10 + i * 108, 7, 102, 27); }
static rect_t tool_rect(window_t *w) { return R(wm_content(w).w - 126, 7, 116, 27); }
static rect_t list_rect(window_t *w) { rect_t c = wm_content(w); return R(10, HEAD_H, c.w - 20 - BAR_W, c.h - HEAD_H - STATUS_H - 4); }
static rect_t bar_rect(window_t *w) { rect_t l = list_rect(w); return R(l.x + l.w, l.y, BAR_W, l.h); }
static int rows_shown(window_t *w) { return MAX((list_rect(w).h - 4) / ROW_H, 1); }
static rect_t at(window_t *w, rect_t r) { rect_t c = wm_content(w); return R(c.x + r.x, c.y + r.y, r.w, r.h); }

static int visible(const store_t *s, int *out) {
    const apps_t *list = s->view == VIEW_HERE ? &s->here : &s->more;
    int n = 0;
    for (int i = 0; i < list->count; i++) if (!app_hidden(&list->items[i])) out[n++] = i;
    return n;
}

static int count_updates(const store_t *s) {
    int n = 0;
    for (int i = 0; i < s->more.count; i++) if (app_state(&s->more.items[i]) == APP_OLD) n++;
    return n;
}

static rect_t row_button(rect_t l, int row, int i) { return R(l.x + l.w - (i + 1) * (BUTTON_W + 6), l.y + 2 + row * ROW_H + 10, BUTTON_W, 26); }

static const char *row_label(const store_t *s, const app_t *app, int button) {
    if (s->view == VIEW_HERE) return !button ? "Open" : button == 1 ? shortcut_exists(app->file) ? "Hide icon" : "Add icon" : app_in_documents(app->file) ? "Remove" : NULL;
    if (button) return NULL;
    int state = app_state(app);
    return state == APP_NEW ? "Install" : state == APP_OLD ? "Update" : "Open";
}

static void tool_label(const store_t *s, char *out, int size) {
    int n = s->view == VIEW_MORE ? count_updates(s) : 0;
    out[0] = 0;
    if (s->loading) strlcpy(out, "Stop", size);
    else if (n) snprintf(out, size, "Update all (%d)", n);
    else if (s->view == VIEW_MORE) strlcpy(out, "Check again", size);
}

static void store_paint(window_t *w, rect_t c) {
    store_t *s = w->st;
    static const char *const names[] = {"My apps", "Get more"};
    char tool[32];
    gfx_fill(c.x, c.y, c.w, c.h, C_FACE);
    apps_here(&s->here);
    for (int i = 0; i < 2; i++) ui_button(at(w, tab_rect(i)), names[i], s->view == i, true);
    tool_label(s, tool, sizeof tool);
    if (tool[0]) ui_button(at(w, tool_rect(w)), tool, false, true);
    rect_t l = at(w, list_rect(w));
    ui_field(l);
    int order[APPS_MAX], n = visible(s, order), shown = rows_shown(w);
    s->top = CLAMP(s->top, 0, MAX(n - shown, 0));
    rect_t old = gfx_get_clip();
    gfx_set_clip(rect_intersect(old, R(l.x + 2, l.y + 2, l.w - 4, l.h - 4)));
    for (int i = 0; i < shown && s->top + i < n; i++) {
        const app_t *app = &(s->view == VIEW_HERE ? &s->here : &s->more)->items[order[s->top + i]];
        int y = l.y + 2 + i * ROW_H, wide = l.w - 62;
        for (int b = 0; b < ROW_BUTTONS; b++) {
            const char *label = row_label(s, app, b);
            if (!label) continue;
            ui_button(row_button(l, i, b), label, false, !s->loading);
            wide -= BUTTON_W + 6;
        }
        gfx_icon(&ic_gpfile_32, l.x + 10, y + 7);
        gfx_text(&font_bold, l.x + 52, y + 5, app->title, C_BLACK);
        char detail[64];
        snprintf(detail, sizeof detail, "%s  %s", app->group, app->version);
        gfx_text(&font_ui, l.x + 62 + gfx_text_w(&font_bold, app->title), y + 5, detail, C_SHADOW);
        gfx_text_ellipsis(&font_ui, l.x + 52, y + 24, wide, app->about, C_DARK);
        gfx_hline(l.x + 8, y + ROW_H - 1, l.w - 16, 0xDCDCDC);
    }
    if (!n) gfx_text(&font_ui, l.x + 16, l.y + 14, s->loading ? "Getting the list..." : "Nothing to show yet.", C_DARK);
    gfx_set_clip(old);
    ui_scrollbar(at(w, bar_rect(w)), n, shown, s->top);
    gfx_text_ellipsis(&font_ui, c.x + 12, c.y + c.h - STATUS_H + 2, c.w - 24, s->status, C_DARK);
}

static void set_status(window_t *w, const char *text) {
    store_t *s = w->st;
    strlcpy(s->status, text, sizeof s->status);
    wm_invalidate_win(w);
}

static void begin(window_t *w, const char *text) {
    store_t *s = w->st;
    s->loading = true;
    s->cancel = false;
    set_status(w, text);
}

static void check_list(window_t *w) {
    store_t *s = w->st;
    char why[160], text[200];
    begin(w, "Getting the list of apps...");
    apps_t *fresh = kmalloc_try(sizeof *fresh);
    bool good = fresh && apps_fetch(fresh, why, sizeof why, &s->cancel);
    if (!fresh) strlcpy(why, "there is not enough memory", sizeof why);
    s->loading = false;
    if (good) {
        s->more = *fresh;
        s->loaded = true;
        int n = count_updates(s);
        if (n) snprintf(text, sizeof text, "%d %s be updated.", n, n == 1 ? "app can" : "apps can");
        else strlcpy(text, "Everything you have is up to date.", sizeof text);
    }
    else snprintf(text, sizeof text, "The list could not be read: %s.", why);
    kfree(fresh);
    set_status(w, text);
}

static bool install(window_t *w, const app_t *app) {
    store_t *s = w->st;
    char why[160], text[200];
    snprintf(text, sizeof text, "Installing %s...", app->title);
    begin(w, text);
    bool good = app_install(&s->more, app, why, sizeof why, &s->cancel);
    s->loading = false;
    if (good) snprintf(text, sizeof text, "%s %s is ready.", app->title, app->version);
    else snprintf(text, sizeof text, "%s was not installed: %s.", app->title, why);
    set_status(w, text);
    return good;
}

static void install_asked(window_t *w) {
    store_t *s = w->st;
    const app_t *app = s->loading ? NULL : app_named(&s->more, s->asked);
    if (app) install(w, app);
}

static void remove_asked(window_t *w) {
    store_t *s = w->st;
    char text[200];
    if (app_remove(s->asked)) snprintf(text, sizeof text, "%s was removed from Documents.", s->asked);
    else snprintf(text, sizeof text, "%s could not be removed: %s.", s->asked, fs_error());
    set_status(w, text);
}

static void update_all(window_t *w) {
    store_t *s = w->st;
    int done = 0, kept = 0;
    char text[200];
    for (int i = 0; i < s->more.count && !s->cancel; i++) {
        const app_t *app = &s->more.items[i];
        if (app_state(app) != APP_OLD) continue;
        if (app_changed_here(app->file)) { kept++; continue; }
        if (!install(w, app)) return;
        done++;
    }
    int n = snprintf(text, sizeof text, "%d updated.", done);
    if (kept) snprintf(text + n, sizeof text - n, " %d left alone, because you changed your own copy. Press Update to replace it.", kept);
    set_status(w, text);
}

static void press_row(window_t *w, const app_t *app, int button) {
    store_t *s = w->st;
    question_t ask = {.about = w, .line1 = s->line1};
    strlcpy(s->asked, app->file, sizeof s->asked);
    if (s->view == VIEW_HERE && button == 1) {
        if (shortcut_exists(app->file)) shortcut_remove(app->file);
        else shortcut_add(app->file);
        wm_invalidate_win(w);
    }
    else if (s->view == VIEW_HERE && button) {
        ask.title = "Remove"; ask.question = "Remove this app?"; ask.yes = "Remove"; ask.then = remove_asked;
        snprintf(s->line1, sizeof s->line1, "%s is deleted from Documents. What you made with it stays.", app->file);
        ask_first(&ask);
    }
    else if (s->view == VIEW_HERE || app_state(app) == APP_READY) { if (!app_open(app->file)) set_status(w, "That app could not be opened."); }
    else if (app_changed_here(app->file)) {
        ask.title = "Update"; ask.question = "Replace your own copy?"; ask.yes = "Replace"; ask.then = install_asked;
        snprintf(s->line1, sizeof s->line1, "You changed %s in Documents. Your changes would be lost.", app->file);
        ask_first(&ask);
    }
    else install(w, app);
}

static void scroll_to(window_t *w, int top) {
    ((store_t *)w->st)->top = top;
    wm_invalidate_win(w);
}

static void pick_view(window_t *w, int view) {
    store_t *s = w->st;
    s->view = view;
    s->top = 0;
    wm_invalidate_win(w);
    if (view == VIEW_MORE && !s->loaded && !s->loading) check_list(w);
}

static void press_list(window_t *w, int x, int y) {
    store_t *s = w->st;
    int order[APPS_MAX], n = visible(s, order), row = (y - list_rect(w).y - 2) / ROW_H;
    if (s->loading || y < list_rect(w).y + 2 || s->top + row >= n || row >= rows_shown(w)) return;
    app_t app = (s->view == VIEW_HERE ? &s->here : &s->more)->items[order[s->top + row]];
    for (int b = 0; b < ROW_BUTTONS; b++) if (row_label(s, &app, b) && rect_has(row_button(list_rect(w), row, b), x, y)) { press_row(w, &app, b); return; }
}

static void store_mouse(window_t *w, int ev, int x, int y, int b) {
    store_t *s = w->st;
    int order[APPS_MAX], n = visible(s, order), shown = rows_shown(w);
    rect_t bar = bar_rect(w);
    if (ev == EV_UP) s->dragging = false;
    else if (ev == EV_WHEEL) scroll_to(w, s->top + b * STEPS_PER_WHEEL);
    else if (ev == EV_DRAG && s->dragging) scroll_to(w, ui_scroll_from_thumb(bar, n, shown, y, s->grip));
    if (ev != EV_DOWN && ev != EV_DBL) return;
    if (rect_has(bar, x, y)) {
        const int steps[] = {0, -1, 1, -shown, shown, 0};
        int hit = ui_scroll_hit(bar, n, shown, s->top, y, &s->grip);
        s->dragging = hit == 5;
        scroll_to(w, s->top + steps[hit]);
        return;
    }
    for (int i = 0; i < 2; i++) if (rect_has(tab_rect(i), x, y)) { pick_view(w, i); return; }
    char tool[32];
    tool_label(s, tool, sizeof tool);
    if (tool[0] && rect_has(tool_rect(w), x, y)) {
        if (s->loading) s->cancel = true;
        else if (count_updates(s)) { s->cancel = false; update_all(w); }
        else check_list(w);
        return;
    }
    if (rect_has(list_rect(w), x, y)) press_list(w, x, y);
}

static void store_key(window_t *w, key_t k) {
    store_t *s = w->st;
    if (k.key == K_TAB) pick_view(w, !s->view);
    else if (k.key == K_UP) scroll_to(w, s->top - 1);
    else if (k.key == K_DOWN) scroll_to(w, s->top + 1);
    else if (k.key == K_PGUP) scroll_to(w, s->top - rows_shown(w));
    else if (k.key == K_PGDN) scroll_to(w, s->top + rows_shown(w));
    else if (k.key == K_ESC) s->cancel = true;
}

static void store_stop(window_t *w) { ((store_t *)w->st)->cancel = true; }
static void store_close(window_t *w) { kfree(w->st); }

void app_store(void) {
    store_t *s = kmalloc_try(sizeof *s);
    if (!s) { wm_toast("There is not enough memory for the Apps window."); return; }
    window_t *w = wm_open("Apps", &ic_apps_16, 620, 480);
    if (!w) { kfree(s); return; }
    memset(s, 0, sizeof *s);
    apps_here(&s->here);
    snprintf(s->status, sizeof s->status, "%d apps. \"Get more\" looks for new ones and for updates.", s->here.count);
    w->st = s;
    w->paint = store_paint; w->mouse = store_mouse; w->key = store_key; w->stop = store_stop; w->close = store_close;
}
