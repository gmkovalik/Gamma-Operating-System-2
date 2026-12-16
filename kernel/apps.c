#include "gamma.h"
#include "accounts.h"
#include "sound.h"

#define SCALE 1000000LL
typedef struct { i64 acc, cur; char op; bool fresh, err; int decimals; int pressed; } calc_t;
static const char *calc_keys[5][4] = {
    {"C", "CE", "\xC2\xB1", "\xC3\xB7"}, {"7", "8", "9", "\xC3\x97"}, {"4", "5", "6", "-"}, {"1", "2", "3", "+"}, {"0", ".", "%", "="}};

static rect_t calc_key(window_t *w, int r, int c) {
    rect_t a = wm_content(w);
    int kw = (a.w - 16 - 3 * 6) / 4, kh = 32;
    return R(a.x + 8 + c * (kw + 6), a.y + 56 + r * (kh + 6), kw, kh);
}

static void calc_text(calc_t *c, char *out, int n) {
    if (c->err) { strlcpy(out, "Error", n); return; }
    i64 v = c->cur;
    bool neg = v < 0;
    u64 a = neg ? -(u64)v : (u64)v;
    u64 ip = a / SCALE, fp = a % SCALE;
    char frac[8];
    snprintf(frac, sizeof frac, "%06u", (u32)fp);
    int fl = 6;
    if (!c->fresh && c->decimals >= 0) fl = c->decimals;
    else while (fl > 0 && frac[fl - 1] == '0') fl--;
    frac[fl] = 0;
    if (fl || (!c->fresh && c->decimals == 0)) snprintf(out, n, "%s%llu.%s", neg ? "-" : "", ip, frac);
    else snprintf(out, n, "%s%llu", neg ? "-" : "", ip);
}

static void calc_paint(window_t *w, rect_t a) {
    calc_t *c = w->st;
    gfx_fill(a.x, a.y, a.w, a.h, C_FACE);
    rect_t d = R(a.x + 8, a.y + 10, a.w - 16, 34);
    ui_field(d);
    char t[48];
    calc_text(c, t, sizeof t);
    gfx_text(&font_h2, d.x + d.w - 10 - gfx_text_w(&font_h2, t), d.y + 3, t, C_BLACK);
    for (int r = 0; r < 5; r++)
        for (int k = 0; k < 4; k++) ui_button(calc_key(w, r, k), calc_keys[r][k], c->pressed == r * 4 + k, true);
}

static i64 calc_apply(calc_t *c, i64 a, i64 b, char op) {
    switch (op) {
    case '+': return a + b;
    case '-': return a - b;
    case '*': return a / 1000 * (b / 1000);
    case '/': if (!b) { c->err = true; return 0; } return (a * 1000) / (b / 1000 ? b / 1000 : 1);
    }
    return b;
}

static void calc_press(calc_t *c, const char *k) {
    if (c->err && strcmp(k, "C")) return;
    if (isdigit(k[0])) {
        if (c->fresh) { c->cur = 0; c->fresh = false; c->decimals = -1; }
        int d = k[0] - '0';
        bool neg = c->cur < 0;
        i64 a = neg ? -c->cur : c->cur;
        if (c->decimals < 0) { if (a / SCALE < 100000000000LL) a = (a / SCALE * 10 + d) * SCALE; }
        else if (c->decimals < 6) {
            i64 unit = SCALE;
            for (int i = 0; i <= c->decimals; i++) unit /= 10;
            a += d * unit;
            c->decimals++;
        }
        c->cur = neg ? -a : a;
    } else if (!strcmp(k, ".")) {
        if (c->fresh) { c->cur = 0; c->fresh = false; }
        if (c->decimals < 0) c->decimals = 0;
    } else if (!strcmp(k, "C")) { memset(c, 0, sizeof *c); c->pressed = -1; c->fresh = true; c->decimals = -1; }
    else if (!strcmp(k, "CE")) { c->cur = 0; c->decimals = -1; }
    else if (!strcmp(k, "\xC2\xB1")) c->cur = -c->cur;
    else if (!strcmp(k, "%")) c->cur = c->cur / 100;
    else {
        char op = !strcmp(k, "\xC3\xB7") ? '/' : !strcmp(k, "\xC3\x97") ? '*' : k[0];
        if (c->op && !c->fresh) c->cur = calc_apply(c, c->acc, c->cur, c->op);
        else if (!c->op) { }
        c->acc = c->cur;
        c->op = op == '=' ? 0 : op;
        c->fresh = true;
        c->decimals = -1;
    }
}

static void calc_mouse(window_t *w, int ev, int x, int y, int b) {
    calc_t *c = w->st;
    rect_t a = wm_content(w);
    x += a.x; y += a.y;
    if (ev == EV_DOWN || ev == EV_DBL) {
        for (int r = 0; r < 5; r++) for (int k = 0; k < 4; k++)
            if (rect_has(calc_key(w, r, k), x, y)) { c->pressed = r * 4 + k; wm_invalidate_win(w); }
    } else if (ev == EV_UP && c->pressed >= 0) {
        int p = c->pressed;
        c->pressed = -1;
        if (rect_has(calc_key(w, p / 4, p % 4), x, y)) calc_press(c, calc_keys[p / 4][p % 4]);
        wm_invalidate_win(w);
    }
    (void)b;
}
static void calc_key_in(window_t *w, key_t k) {
    calc_t *c = w->st;
    char s[2] = {(char)k.key, 0};
    if (isdigit(k.key) || k.key == '.' || k.key == '+' || k.key == '-' || k.key == '%') calc_press(c, s);
    else if (k.key == '*') calc_press(c, "\xC3\x97");
    else if (k.key == '/') calc_press(c, "\xC3\xB7");
    else if (k.key == K_ENTER || k.key == '=') calc_press(c, "=");
    else if (k.key == K_ESC) calc_press(c, "C");
    else if (k.key == K_BACKSPACE) calc_press(c, "CE");
    else return;
    wm_invalidate_win(w);
}
static void calc_close(window_t *w) { kfree(w->st); }

void app_calc(void) {
    window_t *w = wm_open("Calculator", &ic_calc_16, 250, 280 + TITLE_H);
    if (!w) return;
    calc_t *c = kcalloc(sizeof(calc_t));
    c->pressed = -1; c->fresh = true; c->decimals = -1;
    w->st = c;
    w->flags |= WF_FIXED;
    w->paint = calc_paint; w->mouse = calc_mouse; w->key = calc_key_in; w->close = calc_close;
}

#define PW 640
#define PH 400
typedef struct { u32 *px; u32 color; int size; int lx, ly; bool drawing; lineedit_t name; bool name_focus; int pressed; } paint_t;
static const u32 pal16[16] = {0x000000, 0x808080, 0x800000, 0x808000, 0x008000, 0x008080, 0x000080, 0x800080,
                              0xFFFFFF, 0xC0C0C0, 0xFF0000, 0xFFFF00, 0x00FF00, 0x00FFFF, 0x0000FF, 0xFF00FF};

static rect_t pt_canvas(window_t *w) { rect_t c = wm_content(w); return R(c.x + 52, c.y + 36, MIN(PW, c.w - 60), MIN(PH, c.h - 44)); }
static rect_t pt_swatch(window_t *w, int i) { rect_t c = wm_content(w); return R(c.x + 6 + (i % 2) * 20, c.y + 36 + (i / 2) * 20, 18, 18); }
static rect_t pt_size(window_t *w, int i) { rect_t c = wm_content(w); return R(c.x + 6, c.y + 210 + i * 26, 38, 22); }
static rect_t pt_btn(window_t *w, int i) { rect_t c = wm_content(w); return R(c.x + 6 + i * 64, c.y + 6, 60, 22); }
static rect_t pt_name(window_t *w) { rect_t c = wm_content(w); return R(c.x + 6 + 2 * 64 + 50, c.y + 6, 200, 22); }

static void pt_paint(window_t *w, rect_t c) {
    paint_t *p = w->st;
    gfx_fill(c.x, c.y, c.w, c.h, C_FACE);
    ui_button(pt_btn(w, 0), "Clear", p->pressed == 0, true);
    ui_button(pt_btn(w, 1), "Save", p->pressed == 1, true);
    gfx_text(&font_ui, pt_name(w).x - 44, c.y + 9, "Name:", C_BLACK);
    le_draw(&p->name, pt_name(w), &font_ui, p->name_focus && wm_focused() == w, caret_visible);
    for (int i = 0; i < 16; i++) {
        rect_t s = pt_swatch(w, i);
        gfx_fill(s.x, s.y, s.w, s.h, pal16[i]);
        gfx_bevel_in(s.x, s.y, s.w, s.h);
        if (pal16[i] == p->color) gfx_rect(s.x - 1, s.y - 1, s.w + 2, s.h + 2, C_BLACK);
    }
    static const int sizes[3] = {1, 4, 9};
    for (int i = 0; i < 3; i++) {
        rect_t s = pt_size(w, i);
        gfx_fill(s.x, s.y, s.w, s.h, C_FACE);
        if (p->size == sizes[i]) gfx_bevel_pressed(s.x, s.y, s.w, s.h); else gfx_bevel_out(s.x, s.y, s.w, s.h);
        gfx_disc(s.x + s.w / 2, s.y + s.h / 2, sizes[i] / 2 + 1, C_BLACK);
    }
    rect_t cv = pt_canvas(w);
    gfx_blit(p->px, PW, 0, 0, cv.x, cv.y, cv.w, cv.h);
    gfx_bevel_in(cv.x - 2, cv.y - 2, cv.w + 4, cv.h + 4);
}

static void pt_dot(paint_t *p, int x, int y) {
    int r = p->size / 2;
    for (int j = -r; j <= r; j++) for (int i = -r; i <= r; i++) {
        if (i * i + j * j > r * r + r) continue;
        int xx = x + i, yy = y + j;
        if (xx >= 0 && yy >= 0 && xx < PW && yy < PH) p->px[yy * PW + xx] = p->color;
    }
}
static void pt_line(paint_t *p, int x0, int y0, int x1, int y1) {
    int dx = x1 > x0 ? x1 - x0 : x0 - x1, dy = y1 > y0 ? y1 - y0 : y0 - y1, n = MAX(dx, dy);
    for (int i = 0; i <= n; i++) pt_dot(p, x0 + (x1 - x0) * i / MAX(n, 1), y0 + (y1 - y0) * i / MAX(n, 1));
}

static void pt_save(window_t *w) {
    paint_t *p = w->st;
    if (!p->name.len) { p->name_focus = true; wm_toast("Type a name for the picture first, then save."); wm_invalidate_win(w); return; }
    char path[96];
    snprintf(path, sizeof path, "docs/%s%s", p->name.buf, ends_with_ci(p->name.buf, ".gpi") ? "" : ".gpi");
    u32 size = 12 + PW * PH * 4;
    char *buf = kmalloc(size);
    memcpy(buf, "GPI1", 4);
    *(u32 *)(buf + 4) = PW;
    *(u32 *)(buf + 8) = PH;
    memcpy(buf + 12, p->px, PW * PH * 4);
    if (fs_write(path, buf, size)) {
        w->unsaved = false;
        wm_toast("Picture saved in Documents.");
        wm_invalidate(R(0, 0, scr_w, scr_h));
    }
    else {
        char m[128];
        snprintf(m, sizeof m, "Not saved: %s.", fs_error());
        wm_toast(m);
    }
    kfree(buf);
}

static void pt_clear(window_t *w) {
    paint_t *p = w->st;
    for (int i = 0; i < PW * PH; i++) p->px[i] = 0xFFFFFF;
    w->unsaved = false;
    wm_invalidate_win(w);
}

static void pt_mouse(window_t *w, int ev, int x, int y, int b) {
    paint_t *p = w->st;
    rect_t c = wm_content(w);
    x += c.x; y += c.y;
    rect_t cv = pt_canvas(w);
    if (ev == EV_MOVE) { w->cursor = rect_has(cv, x, y) ? CUR_MOVE : rect_has(pt_name(w), x, y) ? CUR_TEXT : CUR_ARROW; return; }
    if (ev == EV_DOWN || ev == EV_DBL) {
        p->name_focus = rect_has(pt_name(w), x, y);
        if (p->name_focus) { le_click(&p->name, pt_name(w), &font_ui, x); wm_invalidate_win(w); return; }
        for (int i = 0; i < 2; i++) if (rect_has(pt_btn(w, i), x, y)) { p->pressed = i; wm_invalidate_win(w); return; }
        for (int i = 0; i < 16; i++) if (rect_has(pt_swatch(w, i), x, y)) { p->color = pal16[i]; wm_invalidate_win(w); return; }
        static const int sizes[3] = {1, 4, 9};
        for (int i = 0; i < 3; i++) if (rect_has(pt_size(w, i), x, y)) { p->size = sizes[i]; wm_invalidate_win(w); return; }
        if (rect_has(cv, x, y)) {
            u32 save = p->color;
            if (b == 2) p->color = 0xFFFFFF;
            p->drawing = w->unsaved = true;
            p->lx = x - cv.x; p->ly = y - cv.y;
            pt_dot(p, p->lx, p->ly);
            if (b == 2) p->color = save;
            wm_invalidate(cv);
        }
    } else if (ev == EV_DRAG && p->drawing) {
        u32 save = p->color;
        if (b == 2) p->color = 0xFFFFFF;
        int nx = x - cv.x, ny = y - cv.y;
        pt_line(p, p->lx, p->ly, nx, ny);
        wm_invalidate(R(cv.x + MIN(p->lx, nx) - 10, cv.y + MIN(p->ly, ny) - 10, (p->lx > nx ? p->lx - nx : nx - p->lx) + 20, (p->ly > ny ? p->ly - ny : ny - p->ly) + 20));
        p->lx = nx; p->ly = ny;
        if (b == 2) p->color = save;
    } else if (ev == EV_UP) {
        p->drawing = false;
        if (p->pressed >= 0) {
            int k = p->pressed;
            p->pressed = -1;
            if (rect_has(pt_btn(w, k), x, y)) {
                if (k == 0) ask_discard(w, pt_clear);
                else pt_save(w);
            }
            wm_invalidate_win(w);
        }
    }
}
static void pt_key(window_t *w, key_t k) {
    paint_t *p = w->st;
    if (p->name_focus) { if (k.key == K_ENTER) p->name_focus = false; else le_key(&p->name, k); wm_invalidate_win(w); }
}
static void pt_close(window_t *w) { paint_t *p = w->st; kfree(p->px); kfree(p); }

void app_paint_open(const char *path) {
    window_t *w = wm_open("Paint", &ic_paint_16, PW + 70, PH + 80 + TITLE_H);
    if (!w) return;
    paint_t *p = kcalloc(sizeof(paint_t));
    p->px = kmalloc(PW * PH * 4);
    for (int i = 0; i < PW * PH; i++) p->px[i] = 0xFFFFFF;
    p->color = 0x000000;
    p->size = 4;
    p->pressed = -1;
    if (path) {
        file_t *f = fs_find(path);
        if (f && f->size >= 12 + PW * PH * 4 && !memcmp(f->data, "GPI1", 4)) {
            memcpy(p->px, f->data + 12, PW * PH * 4);
            le_set(&p->name, f->name);
        }
    }
    w->st = p;
    w->paint = pt_paint; w->mouse = pt_mouse; w->key = pt_key; w->close = pt_close;
}
void app_paint(void) { app_paint_open(NULL); }

typedef struct { int tab, top, grip; bool dragging; const char *problem; } set_t;
enum { TAB_DESKTOP, TAB_MOUSE, TAB_CLOCK, TAB_SOUND, TAB_ACCOUNTS, TAB_SYSTEM, TABS };
static const char *tabs[TABS] = {"Desktop", "Mouse", "Clock", "Sound", "Accounts", "System"};
#define PAPER_ROW 20
#define PAPER_ROWS 11

static rect_t set_tab(window_t *w, int i) { rect_t c = wm_content(w); return R(c.x + 10 + i * 74, c.y + 10, 72, 24); }
static rect_t set_page(window_t *w) { rect_t c = wm_content(w); return R(c.x + 10, c.y + 33, c.w - 20, c.h - 43); }
static rect_t set_item(window_t *w, int i) { rect_t p = set_page(w); return R(p.x + 20, p.y + 40 + i * 30, 260, 24); }

static rect_t volume_bar(window_t *w) { rect_t r = set_item(w, 0); return R(r.x, r.y, 300, 24); }

static rect_t paper_list(window_t *w) { rect_t p = set_page(w); return R(p.x + 20, p.y + 36, 170, PAPER_ROW * PAPER_ROWS + 4); }
static rect_t paper_bar(window_t *w) { rect_t l = paper_list(w); return R(l.x + l.w, l.y, 16, l.h); }

static int paper_count(void) {
    int n = 0;
    while (wallpaper_name(n)) n++;
    return n;
}

static void papers_paint(window_t *w) {
    set_t *s = w->st;
    rect_t l = paper_list(w), show = R(l.x + l.w + 32, l.y, 190, 190 * scr_h / scr_w);
    ui_field(R(l.x, l.y, l.w, l.h));
    for (int i = 0; i < PAPER_ROWS; i++) {
        const char *name = wallpaper_name(s->top + i);
        if (!name) break;
        bool on = !strcmp(name, wallpaper_current());
        int y = l.y + 2 + i * PAPER_ROW;
        if (on) gfx_fill(l.x + 2, y, l.w - 4, PAPER_ROW, C_TITLE);
        gfx_text_ellipsis(&font_ui, l.x + 8, y + 1, l.w - 16, name, on ? C_WHITE : C_BLACK);
    }
    ui_scrollbar(paper_bar(w), paper_count(), PAPER_ROWS, s->top);
    wallpaper_preview(show);
    gfx_rect(show.x, show.y, show.w, show.h, C_BLACK);
    gfx_text(&font_ui, show.x, show.y + show.h + 10, s->problem ? "That did not work:" : "Your own pictures from", C_DARK);
    gfx_text_ellipsis(&font_ui, show.x, show.y + show.h + 28, show.w, s->problem ? s->problem : "Documents are listed too.", C_DARK);
}

static void papers_scroll(window_t *w, int top) {
    set_t *s = w->st;
    s->top = CLAMP(top, 0, MAX(paper_count() - PAPER_ROWS, 0));
    wm_invalidate_win(w);
}

static bool papers_mouse(window_t *w, int ev, int x, int y, int b) {
    set_t *s = w->st;
    rect_t l = paper_list(w), bar = paper_bar(w);
    if (ev == EV_UP) s->dragging = false;
    else if (ev == EV_WHEEL) papers_scroll(w, s->top + b * 3);
    else if (ev == EV_DRAG && s->dragging) papers_scroll(w, ui_scroll_from_thumb(bar, paper_count(), PAPER_ROWS, y, s->grip));
    else if ((ev == EV_DOWN || ev == EV_DBL) && rect_has(bar, x, y)) {
        static const int steps[] = {0, -1, 1, -PAPER_ROWS, PAPER_ROWS, 0};
        int hit = ui_scroll_hit(bar, paper_count(), PAPER_ROWS, s->top, y, &s->grip);
        s->dragging = hit == 5;
        papers_scroll(w, s->top + steps[hit]);
    } else if ((ev == EV_DOWN || ev == EV_DBL) && rect_has(l, x, y)) {
        const char *name = wallpaper_name(s->top + (y - l.y - 2) / PAPER_ROW);
        if (name) s->problem = wallpaper_set(name);
        wm_invalidate_win(w);
    } else return false;
    return true;
}

static void set_paint(window_t *w, rect_t c) {
    set_t *s = w->st;
    gfx_fill(c.x, c.y, c.w, c.h, C_FACE);
    rect_t pg = set_page(w);
    gfx_bevel_out(pg.x, pg.y, pg.w, pg.h);
    for (int i = 0; i < TABS; i++) {
        rect_t t = set_tab(w, i);
        bool on = i == s->tab;
        if (on) t.y -= 2, t.h += 3;
        gfx_fill(t.x, t.y, t.w, t.h, C_FACE);
        gfx_hline(t.x, t.y, t.w - 1, C_WHITE);
        gfx_vline(t.x, t.y, t.h, C_WHITE);
        gfx_vline(t.x + t.w - 1, t.y, t.h - 1, C_DARK);
        gfx_vline(t.x + t.w - 2, t.y + 1, t.h - 2, C_SHADOW);
        if (on) gfx_hline(t.x + 1, t.y + t.h - 1, t.w - 3, C_FACE);
        gfx_text_center(on ? &font_bold : &font_ui, t.x, t.y + 4, t.w, tabs[i], C_BLACK);
    }
    int x = pg.x + 20, y = pg.y + 14;
    char b[96];
    switch (s->tab) {
    case TAB_DESKTOP:
        gfx_text(&font_bold, x, y, "Desktop background", C_BLACK);
        papers_paint(w);
        break;
    case TAB_MOUSE:
        gfx_text(&font_bold, x, y, "Pointer speed", C_BLACK);
        for (int i = 0; i < 3; i++) ui_check(set_item(w, i), i == 0 ? "Slow" : i == 1 ? "Normal" : "Fast", mouse_speed == i + 1);
        gfx_text(&font_ui, x, set_item(w, 4).y, mouse_has_wheel ? "A scroll wheel was found." : "No scroll wheel was found.", C_DARK);
        break;
    case TAB_CLOCK:
        gfx_text(&font_bold, x, y, "Clock in the top bar", C_BLACK);
        ui_check(set_item(w, 0), "Show seconds", clock_seconds);
        break;
    case TAB_SOUND: {
        rect_t v = volume_bar(w);
        gfx_text(&font_bold, x, y, "Volume", C_BLACK);
        ui_field(v);
        gfx_fill(v.x + 2, v.y + 2, (v.w - 4) * sound_volume() / 100, v.h - 4, sound_muted() ? C_SHADOW : C_TITLE);
        snprintf(b, sizeof b, "%d%%", sound_volume());
        gfx_text(&font_ui, v.x + v.w + 12, v.y + 4, b, C_BLACK);
        ui_check(set_item(w, 1), "Sound off", sound_muted());
        ui_check(set_item(w, 2), "System sounds", sounds_on());
        gfx_text_ellipsis(&font_ui, x, set_item(w, 4).y, pg.w - 40, sound_name() ? sound_name() : "No sound card that Gamma can use was found.", C_DARK);
        break;
    }
    case TAB_ACCOUNTS: accounts_paint(w, pg); break;
    case TAB_SYSTEM: {
        char cpu[64], m[24], u[24];
        cpu_brand(cpu, sizeof cpu);
        fmt_size(m, sizeof m, boot.total_mem);
        fmt_size(u, sizeof u, heap_used());
        gfx_text(&font_bold, x, y, "This computer", C_BLACK);
        const char *lab[6] = {"Edition", "Processor", "Memory", "Screen", "Gamma 2 is using", "Idle sleep"};
        for (int i = 0; i < 6; i++) {
            int yy = pg.y + 44 + i * 24;
            gfx_text(&font_ui, x, yy, lab[i], C_DARK);
            switch (i) {
            case 0: snprintf(b, sizeof b, "%d-bit, started by %s", GAMMA_BITS, boot.firmware); break;
            case 1: snprintf(b, sizeof b, "%s", cpu); break;
            case 2: snprintf(b, sizeof b, "%s", m); break;
            case 3: snprintf(b, sizeof b, "%u x %u, %u-bit color", boot.fb_w, boot.fb_h, boot.fb_bpp); break;
            case 4: snprintf(b, sizeof b, "%s of memory", u); break;
            case 5: snprintf(b, sizeof b, "%s", timer_irq_ok ? "on (the processor rests between events)" : "polling"); break;
            }
            gfx_text_ellipsis(&font_ui, x + 130, yy, pg.w - 170, b, C_BLACK);
        }
        break;
    }
    }
}

static void set_mouse(window_t *w, int ev, int x, int y, int b) {
    set_t *s = w->st;
    rect_t c = wm_content(w);
    x += c.x; y += c.y;
    if (s->tab == TAB_SOUND && (ev == EV_DOWN || ev == EV_DBL || ev == EV_DRAG) && rect_has(volume_bar(w), x, y)) {
        sound_set_volume((x - volume_bar(w).x - 2) * 100 / (volume_bar(w).w - 5));
        if (ev != EV_DRAG) sound_tone(880, 80);
        wm_invalidate_win(w);
    }
    if (s->tab == TAB_DESKTOP && papers_mouse(w, ev, x, y, b)) return;
    if (s->tab == TAB_ACCOUNTS && rect_has(set_page(w), x, y)) { accounts_mouse(w, set_page(w), ev, x, y); return; }
    if (ev != EV_DOWN && ev != EV_DBL) return;
    for (int i = 0; i < TABS; i++) if (rect_has(set_tab(w, i), x, y)) { s->tab = i; wm_invalidate_win(w); return; }
    for (int i = 0; i < 6; i++) {
        if (!rect_has(set_item(w, i), x, y)) continue;
        if (s->tab == TAB_SOUND && i == 1) { sound_toggle_mute(); wm_invalidate_win(w); }
        else if (s->tab == TAB_SOUND && i == 2) { sounds_toggle(); wm_invalidate_win(w); }
        else if (s->tab == TAB_MOUSE && i < 3) { mouse_speed = i + 1; wm_invalidate_win(w); }
        else if (s->tab == TAB_CLOCK && i == 0) { clock_seconds = !clock_seconds; wm_invalidate(R(0, 0, scr_w, scr_h)); }
    }
}
static void set_close(window_t *w) { kfree(w->st); }

void app_settings(void) {
    window_t *w = wm_open("Settings", &ic_settings_16, 470, 340);
    if (!w) return;
    w->st = kcalloc(sizeof(set_t));
    w->flags |= WF_FIXED;
    w->paint = set_paint; w->mouse = set_mouse; w->close = set_close;
}

static void about_paint(window_t *w, rect_t c) {
    (void)w;
    gfx_fill(c.x, c.y, c.w, c.h, C_FACE);
    gfx_mask(&logo_mid, c.x + 24, c.y + 22, C_LOGO);
    gfx_text(&font_h2, c.x + 40 + logo_mid.w, c.y + 20, GAMMA_NAME, C_BLACK);
    char b[96];
    snprintf(b, sizeof b, "Version %s, %d-bit edition", GAMMA_VERSION, GAMMA_BITS);
    gfx_text(&font_ui, c.x + 40 + logo_mid.w, c.y + 48, b, C_DARK);
    gfx_hline(c.x + 20, c.y + 86, c.w - 40, C_SHADOW);
    gfx_hline(c.x + 20, c.y + 87, c.w - 40, C_WHITE);
    gfx_text(&font_ui, c.x + 24, c.y + 100, "A small operating system with its own kernel,", C_BLACK);
    gfx_text(&font_ui, c.x + 24, c.y + 118, "written from scratch for PCs from 2005 to today.", C_BLACK);
    gfx_text(&font_ui, c.x + 24, c.y + 146, "Fonts: Noto Sans and Noto Serif (SIL OFL),", C_DARK);
    gfx_text(&font_ui, c.x + 24, c.y + 164, "DejaVu Sans Mono (Bitstream Vera license).", C_DARK);
}
void app_about(void) {
    window_t *w = wm_open("About Gamma 2", &ic_about_16, 400, 230 + TITLE_H);
    if (!w) return;
    w->flags |= WF_FIXED;
    w->paint = about_paint;
}
