#include "sound.h"

#define ROW 20
#define ROWS 9
#define REFRESH_MS 250
#define LIST_MAX 200
#define BAR_W 16

enum { PLAY, STOP, BEFORE, NEXT, BUTTONS };

typedef struct {
    int files[LIST_MAX], count, top, chosen, pressed;
    bool started;
    char playing[64], problem[160];
} player_t;

static rect_t list_at(window_t *w) { rect_t c = wm_content(w); return R(c.x + 12, c.y + 12, c.w - 24 - BAR_W, ROWS * ROW + 4); }
static rect_t bar_at(window_t *w) { rect_t l = list_at(w); return R(l.x + l.w, l.y, BAR_W, l.h); }
static rect_t place_at(window_t *w) { rect_t l = list_at(w); return R(l.x, l.y + l.h + 34, l.w + BAR_W - 100, 16); }
static rect_t button_at(window_t *w, int i) { rect_t l = list_at(w); return R(l.x + i * 76, l.y + l.h + 62, 70, 26); }
static rect_t volume_at(window_t *w) { rect_t l = list_at(w); return R(l.x + BUTTONS * 76 + 10, l.y + l.h + 67, l.w + BAR_W - BUTTONS * 76 - 10, 16); }

static void collect(player_t *p) {
    p->count = 0;
    for (int i = 0; i < FS_MAX && p->count < LIST_MAX; i++)
        if (fs_files[i].used && fs_files[i].folder == FS_DOCS && ends_with_ci(fs_files[i].name, ".wav")) p->files[p->count++] = i;
    for (int i = 1; i < p->count; i++)
        for (int k = i; k > 0 && strcasecmp(fs_files[p->files[k]].name, fs_files[p->files[k - 1]].name) < 0; k--) {
            int t = p->files[k];
            p->files[k] = p->files[k - 1];
            p->files[k - 1] = t;
        }
    p->chosen = CLAMP(p->chosen, 0, MAX(p->count - 1, 0));
}

static void gauge(rect_t r, int part, int whole) {
    ui_field(r);
    if (whole > 0) gfx_fill(r.x + 2, r.y + 2, (int)((i64)(r.w - 4) * MIN(part, whole) / whole), r.h - 4, C_TITLE);
}

static void paint(window_t *w, rect_t c) {
    player_t *p = w->st;
    rect_t l = list_at(w), place = place_at(w);
    int at, total;
    char text[96];
    bool held, on = sound_song_where(&at, &total, &held);
    collect(p);
    gfx_fill(c.x, c.y, c.w, c.h, C_FACE);
    ui_field(l);
    if (!p->count) gfx_text(&font_ui, l.x + 10, l.y + 8, "No .wav sounds in Documents yet.", C_DARK);
    for (int i = 0; i < ROWS && p->top + i < p->count; i++) {
        bool chosen = p->top + i == p->chosen;
        if (chosen) gfx_fill(l.x + 2, l.y + 2 + i * ROW, l.w - 4, ROW, C_SEL);
        gfx_text_ellipsis(&font_ui, l.x + 10, l.y + 4 + i * ROW, l.w - 20, fs_files[p->files[p->top + i]].name, chosen ? C_WHITE : C_BLACK);
    }
    ui_scrollbar(bar_at(w), p->count, ROWS, p->top);
    gfx_text_ellipsis(&font_bold, l.x, l.y + l.h + 12, l.w, p->problem[0] ? p->problem : on && p->playing[0] ? p->playing : "Nothing is playing", C_BLACK);
    gauge(place, on ? at : 0, total);
    snprintf(text, sizeof text, "%d:%02d / %d:%02d", on ? at / 60000 : 0, on ? at / 1000 % 60 : 0, on ? total / 60000 : 0, on ? total / 1000 % 60 : 0);
    gfx_text(&font_ui, place.x + place.w + 10, place.y, text, C_BLACK);
    for (int i = 0; i < BUTTONS; i++) {
        static const char *const labels[] = {"Play", "Stop", "Before", "Next"};
        ui_button(button_at(w, i), i == PLAY && on && !held ? "Pause" : labels[i], p->pressed == i, true);
    }
    gauge(volume_at(w), sound_muted() ? 0 : sound_volume(), 100);
}

static void play(window_t *w, int i) {
    player_t *p = w->st;
    collect(p);
    if (i < 0 || i >= p->count) return;
    const file_t *f = &fs_files[p->files[i]];
    const char *why = sound_song((u8 *)f->data, f->size);
    p->chosen = i;
    p->top = CLAMP(p->top, MAX(i - ROWS + 1, 0), i);
    p->started = !why;
    strlcpy(p->playing, why ? "" : f->name, sizeof p->playing);
    p->problem[0] = 0;
    if (why) snprintf(p->problem, sizeof p->problem, "%s: %s", f->name, why);
    wm_invalidate_win(w);
}

static void press(window_t *w, int button) {
    player_t *p = w->st;
    int at, total;
    bool held;
    switch (button) {
    case PLAY: if (sound_song_where(&at, &total, &held)) sound_song_hold(!held); else play(w, p->chosen); break;
    case STOP: p->started = false; sound_song_end(); break;
    case BEFORE: play(w, p->chosen - 1); break;
    case NEXT: play(w, p->chosen + 1); break;
    }
    wm_invalidate_win(w);
}

static void mouse(window_t *w, int ev, int x, int y, int b) {
    static const int steps[] = {0, -1, 1, -ROWS, ROWS, 0};
    player_t *p = w->st;
    rect_t c = wm_content(w), l = list_at(w), bar = bar_at(w), place = place_at(w), loud = volume_at(w);
    int grip, most = MAX(p->count - ROWS, 0);
    x += c.x;
    y += c.y;
    bool down = ev == EV_DOWN || ev == EV_DBL;
    if (ev == EV_WHEEL) p->top = CLAMP(p->top + b * 3, 0, most);
    else if (down && rect_has(l, x, y)) {
        int i = p->top + (y - l.y - 2) / ROW;
        if (i < p->count) p->chosen = i;
        if (i < p->count && ev == EV_DBL) play(w, i);
    }
    else if (down && rect_has(bar, x, y)) p->top = CLAMP(p->top + steps[ui_scroll_hit(bar, p->count, ROWS, p->top, y, &grip)], 0, most);
    else if (down && rect_has(place, x, y)) sound_song_seek((x - place.x - 2) * 1000 / MAX(place.w - 4, 1));
    else if ((down || ev == EV_DRAG) && rect_has(loud, x, y)) sound_set_volume((x - loud.x - 2) * 100 / MAX(loud.w - 5, 1));
    else if (down) { for (int i = 0; i < BUTTONS; i++) if (rect_has(button_at(w, i), x, y)) p->pressed = i; }
    else if (ev == EV_UP) {
        int pressed = p->pressed;
        p->pressed = -1;
        if (pressed >= 0 && rect_has(button_at(w, pressed), x, y)) press(w, pressed);
    }
    if (ev != EV_MOVE) wm_invalidate_win(w);
}

static void key(window_t *w, key_t k) {
    player_t *p = w->st;
    if (k.key == ' ') press(w, PLAY);
    else if (k.key == K_ENTER) play(w, p->chosen);
    else if (k.key == K_UP || k.key == K_DOWN) {
        p->chosen = CLAMP(p->chosen + (k.key == K_UP ? -1 : 1), 0, MAX(p->count - 1, 0));
        p->top = CLAMP(p->top, MAX(p->chosen - ROWS + 1, 0), p->chosen);
        wm_invalidate_win(w);
    }
}

static void timer(window_t *w) {
    player_t *p = w->st;
    int at, total;
    bool held;
    if (p->started && !sound_song_where(&at, &total, &held)) {
        p->started = false;
        if (p->chosen + 1 < p->count) play(w, p->chosen + 1);
    }
    wm_invalidate_win(w);
}

static void close(window_t *w) { sound_song_end(); kfree(w->st); }

void app_player(const char *path) {
    window_t *w = NULL;
    for (int i = 0; i < wm_window_count(); i++) if (wm_window(i)->paint == paint) w = wm_window(i);
    if (w) wm_focus(w);
    else {
        w = wm_open("Sounds", &ic_doc_16, 480, 340);
        if (!w) return;
        player_t *fresh = kcalloc(sizeof *fresh);
        fresh->pressed = -1;
        w->st = fresh;
        w->flags |= WF_FIXED;
        w->paint = paint;
        w->mouse = mouse;
        w->key = key;
        w->timer = timer;
        w->timer_ms = REFRESH_MS;
        w->close = close;
    }
    player_t *p = w->st;
    collect(p);
    for (int i = 0; path && i < p->count; i++) if (!strcasecmp(fs_files[p->files[i]].name, path + (starts_with(path, "docs/") ? 5 : 0))) { play(w, i); return; }
}
