#include "proc.h"
#include "sound.h"

const icon_t *file_icon(const char *name, bool big) {
    if (ends_with_ci(name, ".html") || ends_with_ci(name, ".htm")) return big ? &ic_html_32 : &ic_html_16;
    if (ends_with_ci(name, ".gpi")) return big ? &ic_image_32 : &ic_image_16;
 if (ends_with_ci(name, ".app")) return big ? &ic_gplus_32 : &ic_gplus_16;
    if (ends_with_ci(name, ".gp")) return big ? &ic_gpfile_32 : &ic_gpfile_16;
    return big ? &ic_doc_32 : &ic_doc_16;
}

void open_path(const char *path) {
    if (ends_with_ci(path, ".html") || ends_with_ci(path, ".htm")) app_browser(path);
    else if (ends_with_ci(path, ".gpi")) { extern void app_paint_open(const char *p); app_paint_open(path); }
    else if (ends_with_ci(path, ".gp")) gp_run_file(path);
    else if (ends_with_ci(path, ".app")) proc_open(path);
    else if (ends_with_ci(path, ".wav")) app_player(path);
    else app_notes(path);
}

void app_shredder_drop(const char *path) {
    file_t *f = fs_find(path);
    char msg[128];
    if (!f) return;
    if (f->readonly) { snprintf(msg, sizeof msg, "%s is part of the system and cannot be shredded.", f->name); wm_toast(msg); return; }
    snprintf(msg, sizeof msg, "Shredded %s.", f->name);
    if (!fs_delete(path)) snprintf(msg, sizeof msg, "Not deleted: %s.", fs_error());
    wm_toast(msg);
    wm_invalidate(R(0, 0, scr_w, scr_h));
}

typedef struct {
    int folder;
    int sel;
    int scroll;
    int down_x, down_y, down_idx;
    bool dragging;
} fold_t;

#define CELL_W 100
#define CELL_H 74

static int list_files(int folder, int *out) {
    int n = 0;
    for (int i = 0; i < FS_MAX; i++) if (fs_files[i].used && fs_files[i].folder == folder) out[n++] = i;
    for (int a = 1; a < n; a++)
        for (int b = a; b > 0 && strcasecmp(fs_files[out[b - 1]].name, fs_files[out[b]].name) > 0; b--) {
            int t = out[b]; out[b] = out[b - 1]; out[b - 1] = t;
        }
    return n;
}

static rect_t cell(rect_t c, int k) {
    int cols = MAX(1, (c.w - 10) / CELL_W);
    return R(c.x + 8 + (k % cols) * CELL_W, c.y + 10 + (k / cols) * CELL_H, CELL_W, CELL_H);
}

static void fold_paint(window_t *w, rect_t c) {
    fold_t *f = w->st;
    gfx_fill(c.x, c.y, c.w, c.h, C_WHITE);
    int idx[FS_MAX];
    int n = list_files(f->folder, idx);
    for (int k = 0; k < n; k++) {
        file_t *fl = &fs_files[idx[k]];
        rect_t r = cell(R(c.x, c.y - f->scroll, c.w, c.h - 20), k);
        gfx_icon(file_icon(fl->name, true), r.x + (r.w - 32) / 2, r.y + 2);
        int tw = MIN(gfx_text_w(&font_ui, fl->name), r.w - 6);
        int tx = r.x + (r.w - tw) / 2;
        bool sel = f->sel == idx[k];
        if (sel) gfx_fill(tx - 3, r.y + 37, tw + 6, font_ui.height + 2, C_SEL);
        gfx_text_ellipsis(&font_ui, tx, r.y + 38, r.w - 6, fl->name, sel ? C_WHITE : C_BLACK);
    }
    int sy = c.y + c.h - 20;
    gfx_fill(c.x, sy, c.w, 20, C_FACE);
    gfx_hline(c.x, sy, c.w, C_WHITE);
    char s[96];
    if (f->sel >= 0 && fs_files[f->sel].used) {
        char sz[24];
        fmt_size(sz, sizeof sz, fs_files[f->sel].size);
        snprintf(s, sizeof s, "%s  -  %s%s", fs_files[f->sel].name, sz, fs_files[f->sel].readonly ? "  -  read only" : "");
    } else snprintf(s, sizeof s, "%d objects", n);
    gfx_text(&font_ui, c.x + 8, sy + 3, s, C_DARK);
}

static int hit(window_t *w, int x, int y) {
    fold_t *f = w->st;
    rect_t c = wm_content(w);
    int idx[FS_MAX];
    int n = list_files(f->folder, idx);
    for (int k = 0; k < n; k++) {
        rect_t r = cell(R(0, -f->scroll, c.w, c.h - 20), k);
        if (rect_has(R(r.x + 18, r.y, r.w - 36, 56), x, y)) return idx[k];
    }
    return -1;
}

static void fold_mouse(window_t *w, int ev, int x, int y, int btn) {
    fold_t *f = w->st;
    if (ev == EV_DOWN || ev == EV_DBL) {
        int h = hit(w, x, y);
        if (h != f->sel) { f->sel = h; wm_invalidate_win(w); }
        f->down_idx = h; f->down_x = x; f->down_y = y; f->dragging = false;
        if (ev == EV_DBL && h >= 0 && btn == 1) {
            char p[96];
            fs_path(&fs_files[h], p, sizeof p);
            open_path(p);
        }
    } else if (ev == EV_DRAG && f->down_idx >= 0 && !f->dragging) {
        if ((x - f->down_x) * (x - f->down_x) + (y - f->down_y) * (y - f->down_y) > 36) {
            char p[96];
            fs_path(&fs_files[f->down_idx], p, sizeof p);
            f->dragging = true;
            wm_begin_file_drag(p, file_icon(fs_files[f->down_idx].name, true));
        }
    } else if (ev == EV_UP) {
        f->down_idx = -1;
        f->dragging = false;
        wm_invalidate_win(w);
    } else if (ev == EV_WHEEL) {
        f->scroll = MAX(0, f->scroll + btn * 30);
        wm_invalidate_win(w);
    }
}

static void fold_key(window_t *w, key_t k) {
    fold_t *f = w->st;
    if (k.key == K_ENTER && f->sel >= 0) {
        char p[96];
        fs_path(&fs_files[f->sel], p, sizeof p);
        open_path(p);
    } else if (k.key == K_DELETE && f->sel >= 0) {
        char p[96];
        fs_path(&fs_files[f->sel], p, sizeof p);
        app_shredder_drop(p);
        f->sel = -1;
    }
}

static void fold_close(window_t *w) { kfree(w->st); }

void app_files(int folder) {
    window_t *w = wm_open(folder == FS_SYSTEM ? "System" : folder == FS_GPLUS ? "G+ Programs" : "Documents",
                          folder == FS_SYSTEM ? &ic_system_16 : folder == FS_GPLUS ? &ic_gpfolder_16 : &ic_files_16, 470, 300);
    if (!w) return;
    fold_t *f = kcalloc(sizeof(fold_t));
    f->folder = folder;
    f->sel = -1;
    f->down_idx = -1;
    w->st = f;
    w->paint = fold_paint; w->mouse = fold_mouse; w->key = fold_key; w->close = fold_close;
}

typedef struct {
    char *t; int len, cap;
    int cur, top, left;
    lineedit_t name;
    bool name_focus;
    int pressed;
    int sb_drag, sb_off;
} notes_t;

static rect_t nt_btn(window_t *w, int i) { rect_t c = wm_content(w); return R(c.x + 6 + i * 64, c.y + 5, 60, 22); }
static rect_t nt_name(window_t *w) { rect_t c = wm_content(w); return R(c.x + 6 + 2 * 64 + 50, c.y + 5, MIN(260, c.w - 190), 22); }
static rect_t nt_text(window_t *w) { rect_t c = wm_content(w); return R(c.x, c.y + 33, c.w - 16, c.h - 33); }
static rect_t nt_sb(window_t *w) { rect_t t = nt_text(w); return R(t.x + t.w, t.y, 16, t.h); }
#define LH (font_mono.height + 1)

static int line_of(notes_t *n, int pos) { int l = 0; for (int i = 0; i < pos && i < n->len; i++) if (n->t[i] == '\n') l++; return l; }
static int line_start(notes_t *n, int line) {
    int i = 0;
    for (int l = 0; l < line && i < n->len; i++) if (n->t[i] == '\n') l++;
    return i;
}
static int line_end(notes_t *n, int pos) { while (pos < n->len && n->t[pos] != '\n') pos++; return pos; }
static int lines(notes_t *n) { return line_of(n, n->len) + 1; }

static void nt_insert(window_t *w, const char *s, int k) {
    notes_t *n = w->st;
    if (n->len + k + 1 > n->cap) { n->cap = (n->len + k + 1) * 2; n->t = krealloc(n->t, n->cap); }
    memmove(n->t + n->cur + k, n->t + n->cur, n->len - n->cur + 1);
    memcpy(n->t + n->cur, s, k);
    n->len += k;
    n->cur += k;
    w->unsaved = true;
}

static void nt_title(window_t *w) {
    notes_t *n = w->st;
    char t[96];
    snprintf(t, sizeof t, "Notes - %s%s", n->name.len ? n->name.buf : "untitled", w->unsaved ? " *" : "");
    if (strcmp(t, w->title)) wm_set_title(w, t);
}

static void nt_keep_visible(window_t *w) {
    notes_t *n = w->st;
    rect_t t = nt_text(w);
    int vis = MAX(1, (t.h - 8) / LH);
    int l = line_of(n, n->cur);
    if (l < n->top) n->top = l;
    if (l >= n->top + vis) n->top = l - vis + 1;
    int col = n->cur - line_start(n, l);
    int cx = gfx_text_wn(&font_mono, n->t + line_start(n, l), col);
    if (cx - n->left > t.w - 20) n->left = cx - t.w + 40;
    if (cx < n->left) n->left = MAX(0, cx - 40);
}

static void nt_paint(window_t *w, rect_t c) {
    notes_t *n = w->st;
    nt_title(w);
    gfx_fill(c.x, c.y, c.w, 33, C_FACE);
    ui_button(nt_btn(w, 0), "New", n->pressed == 0, true);
    ui_button(nt_btn(w, 1), "Save", n->pressed == 1, true);
    rect_t nm = nt_name(w);
    gfx_text(&font_ui, nm.x - 44, c.y + 8, "Name:", C_BLACK);
    le_draw(&n->name, nm, &font_ui, n->name_focus && wm_focused() == w, caret_visible);
    rect_t t = nt_text(w);
    gfx_fill(t.x, t.y, t.w, t.h, C_WHITE);
    gfx_bevel_in(t.x, t.y, t.w, t.h);
    rect_t old = gfx_get_clip();
    gfx_set_clip(rect_intersect(old, R(t.x + 2, t.y + 2, t.w - 4, t.h - 4)));
    int vis = (t.h - 8) / LH + 1;
    int pos = line_start(n, n->top);
    int cl = line_of(n, n->cur);
    for (int l = n->top; l < n->top + vis && pos <= n->len; l++) {
        int e = line_end(n, pos);
        int y = t.y + 4 + (l - n->top) * LH;
        gfx_text_n(&font_mono, t.x + 6 - n->left, y, n->t + pos, e - pos, C_BLACK);
        if (l == cl && !n->name_focus && wm_focused() == w && caret_visible) {
            int cx = gfx_text_wn(&font_mono, n->t + pos, n->cur - pos);
            gfx_vline(t.x + 6 - n->left + cx, y, font_mono.height, C_BLACK);
        }
        if (e >= n->len) break;
        pos = e + 1;
    }
    gfx_set_clip(old);
    ui_scrollbar(nt_sb(w), lines(n), (t.h - 8) / LH, n->top);
}

static void nt_save(window_t *w) {
    notes_t *n = w->st;
    if (!n->name.len) { n->name_focus = true; wm_toast("Type a name for the file first, then save."); wm_invalidate_win(w); return; }
    char path[96];
    if (strchr(n->name.buf, '/')) strlcpy(path, n->name.buf, sizeof path);
    else snprintf(path, sizeof path, "docs/%s", n->name.buf);
    file_t *f = fs_find(path);
    if (f && f->readonly) { wm_toast("That file is part of the system. Save it under another name."); return; }
    if (!fs_write(path, n->t, n->len)) { char m[128]; snprintf(m, sizeof m, "Not saved: %s.", fs_error()); wm_toast(m); return; }
    w->unsaved = false;
    char msg[120];
    snprintf(msg, sizeof msg, "Saved %s in Documents.", n->name.buf);
    wm_toast(msg);
    wm_invalidate(R(0, 0, scr_w, scr_h));
}

static void nt_key(window_t *w, key_t k) {
    notes_t *n = w->st;
    if ((k.mods & MOD_CTRL) && (k.key == 's' || k.key == 'S')) { nt_save(w); return; }
    if (n->name_focus) {
        if (k.key == K_ENTER || k.key == K_TAB || k.key == K_ESC) n->name_focus = false;
        else le_key(&n->name, k);
        wm_invalidate_win(w);
        return;
    }
    rect_t t = nt_text(w);
    int vis = MAX(1, (t.h - 8) / LH);
    int l = line_of(n, n->cur), col = n->cur - line_start(n, l);
    switch (k.key) {
    case K_LEFT: if (n->cur > 0) n->cur--; break;
    case K_RIGHT: if (n->cur < n->len) n->cur++; break;
    case K_UP: case K_PGUP: {
        int d = k.key == K_UP ? 1 : vis;
        int nl = MAX(0, l - d), s = line_start(n, nl);
        n->cur = MIN(s + col, line_end(n, s));
        break;
    }
    case K_DOWN: case K_PGDN: {
        int d = k.key == K_DOWN ? 1 : vis;
        int nl = MIN(lines(n) - 1, l + d), s = line_start(n, nl);
        n->cur = MIN(s + col, line_end(n, s));
        break;
    }
    case K_HOME: n->cur = (k.mods & MOD_CTRL) ? 0 : line_start(n, l); break;
    case K_END: n->cur = (k.mods & MOD_CTRL) ? n->len : line_end(n, n->cur); break;
    case K_BACKSPACE:
        if (n->cur > 0) { memmove(n->t + n->cur - 1, n->t + n->cur, n->len - n->cur + 1); n->cur--; n->len--; w->unsaved = true; }
        break;
    case K_DELETE:
        if (n->cur < n->len) { memmove(n->t + n->cur, n->t + n->cur + 1, n->len - n->cur); n->len--; w->unsaved = true; }
        break;
    case K_ENTER: nt_insert(w, "\n", 1); break;
    case K_TAB: nt_insert(w, "    ", 4); break;
    default:
        if (k.key >= 32 && k.key < 127 && !(k.mods & (MOD_CTRL | MOD_ALT))) { char ch = k.key; nt_insert(w, &ch, 1); }
        else return;
    }
    nt_keep_visible(w);
    wm_invalidate_win(w);
}

static void nt_clear(window_t *w) {
    notes_t *n = w->st;
    n->len = n->cur = n->top = n->left = 0;
    n->t[0] = 0;
    le_set(&n->name, "");
    w->unsaved = false;
    wm_invalidate_win(w);
}

static void nt_mouse(window_t *w, int ev, int x, int y, int btn) {
    notes_t *n = w->st;
    rect_t c = wm_content(w);
    x += c.x; y += c.y;
    rect_t t = nt_text(w), sb = nt_sb(w);
    int vis = MAX(1, (t.h - 8) / LH);
    if (ev == EV_MOVE) { w->cursor = (rect_has(t, x, y) || rect_has(nt_name(w), x, y)) ? CUR_TEXT : CUR_ARROW; return; }
    if (ev == EV_WHEEL) { n->top = CLAMP(n->top + btn * 3, 0, MAX(0, lines(n) - vis)); wm_invalidate_win(w); return; }
    if (ev == EV_DRAG) {
        if (n->sb_drag) { n->top = ui_scroll_from_thumb(sb, lines(n), vis, y, n->sb_off); wm_invalidate_win(w); }
        return;
    }
    if (ev == EV_UP) {
        n->sb_drag = 0;
        if (n->pressed >= 0) {
            int p = n->pressed;
            n->pressed = -1;
            if (rect_has(nt_btn(w, p), x, y)) {
                if (p == 0) ask_discard(w, nt_clear);
                else nt_save(w);
            }
            wm_invalidate_win(w);
        }
        return;
    }
    if (ev != EV_DOWN && ev != EV_DBL) return;
    for (int i = 0; i < 2; i++) if (rect_has(nt_btn(w, i), x, y)) { n->pressed = i; wm_invalidate_win(w); return; }
    if (rect_has(nt_name(w), x, y)) { n->name_focus = true; le_click(&n->name, nt_name(w), &font_ui, x); wm_invalidate_win(w); return; }
    n->name_focus = false;
    if (rect_has(sb, x, y)) {
        int h = ui_scroll_hit(sb, lines(n), vis, n->top, y, &n->sb_off);
        if (h == 1) n->top--; else if (h == 2) n->top++; else if (h == 3) n->top -= vis; else if (h == 4) n->top += vis; else if (h == 5) n->sb_drag = 1;
        n->top = CLAMP(n->top, 0, MAX(0, lines(n) - vis));
        wm_invalidate_win(w);
        return;
    }
    if (rect_has(t, x, y)) {
        int l = MIN(n->top + (y - t.y - 4) / LH, lines(n) - 1);
        int s = line_start(n, l), e = line_end(n, s);
        int target = x - (t.x + 6) + n->left, cw = font_glyph(&font_mono, 'm')->adv;
        n->cur = MIN(s + MAX(0, (target + cw / 2) / cw), e);
        wm_invalidate_win(w);
    }
}

static void nt_tick(window_t *w, u64 now) { (void)now; wm_invalidate(((notes_t *)w->st)->name_focus ? nt_name(w) : nt_text(w)); }
static void nt_close(window_t *w) { notes_t *n = w->st; kfree(n->t); kfree(n); }

void app_notes(const char *path) {
    window_t *w = wm_open("Notes", &ic_notes_16, 600, 440);
    if (!w) return;
    notes_t *n = kcalloc(sizeof(notes_t));
    n->cap = 4096;
    n->t = kmalloc(n->cap);
    n->t[0] = 0;
    n->pressed = -1;
    if (path) {
        file_t *f = fs_find(path);
        if (f) {
            if (f->size + 1 > (u32)n->cap) { n->cap = f->size + 1024; n->t = krealloc(n->t, n->cap); }
            memcpy(n->t, f->data, f->size + 1);
            n->len = f->size;
            le_set(&n->name, f->folder == FS_SYSTEM ? path : f->name);
        }
    }
    w->st = n;
    w->min_w = 300;
    w->paint = nt_paint; w->mouse = nt_mouse; w->key = nt_key; w->tick = nt_tick; w->close = nt_close;
}
