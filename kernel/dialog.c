#include "sound.h"
#include "gamma.h"

#define BUTTON_W 84
#define BUTTON_H 26

#define READ_FIRST_MS 600

typedef struct { question_t ask; int pressed; u64 opened; } dialog_t;

static rect_t button_at(window_t *w, int i) {
    rect_t c = wm_content(w);
    return R(c.x + c.w - 2 * (BUTTON_W + 8) - 6 + i * (BUTTON_W + 8), c.y + c.h - 36, BUTTON_W, BUTTON_H);
}

static void dialog_paint(window_t *w, rect_t c) {
    dialog_t *d = w->st;
    gfx_fill(c.x, c.y, c.w, c.h, C_FACE);
    gfx_icon(&ic_about_32, c.x + 16, c.y + 16);
    gfx_text(&font_bold, c.x + 62, c.y + 16, d->ask.question, C_BLACK);
    gfx_text(&font_ui, c.x + 62, c.y + 38, d->ask.line1, C_BLACK);
    if (d->ask.line2) gfx_text(&font_ui, c.x + 62, c.y + 56, d->ask.line2, C_BLACK);
    ui_button(button_at(w, 0), d->ask.yes, d->pressed == 0, true);
    ui_button(button_at(w, 1), "Cancel", d->pressed == 1, true);
}

static bool too_soon(const dialog_t *d) { return d->ask.answer && now_ms() - d->opened < READ_FIRST_MS; }

static void answer(window_t *w, int button) {
    if (too_soon(w->st)) return;
    question_t ask = ((dialog_t *)w->st)->ask;
    ((dialog_t *)w->st)->ask.answer = NULL;
    wm_close(w);
    if (ask.answer) { ask.answer(ask.ctx, button == 0); return; }
    if (button == 0 && (!ask.about || wm_alive(ask.about))) ask.then(ask.about);
}

static void dialog_mouse(window_t *w, int ev, int x, int y, int b) {
    dialog_t *d = w->st;
    rect_t c = wm_content(w);
    x += c.x; y += c.y;
    if (ev == EV_DOWN || ev == EV_DBL) {
        for (int i = 0; i < 2; i++) if (rect_has(button_at(w, i), x, y)) d->pressed = i;
        wm_invalidate_win(w);
    }
    else if (ev == EV_UP) {
        int pressed = d->pressed;
        d->pressed = -1;
        wm_invalidate_win(w);
        if (pressed >= 0 && rect_has(button_at(w, pressed), x, y)) answer(w, pressed);
    }
}

static void dialog_key(window_t *w, key_t k) {
    if (k.key == K_ENTER) answer(w, 0);
    else if (k.key == K_ESC) answer(w, 1);
}

static void dialog_close(window_t *w) {
    question_t ask = ((dialog_t *)w->st)->ask;
    kfree(w->st);
    if (ask.answer) ask.answer(ask.ctx, false);
}

void ask_first(const question_t *ask) {
    int width = MAX(gfx_text_w(&font_bold, ask->question), gfx_text_w(&font_ui, ask->line1));
    if (ask->line2) width = MAX(width, gfx_text_w(&font_ui, ask->line2));
    window_t *w = wm_open(ask->title, &ic_about_16, MAX(380, width + 100), 150);
    if (!w) { if (ask->answer) ask->answer(ask->ctx, false); return; }
    dialog_t *d = kcalloc(sizeof *d);
    d->ask = *ask;
    d->pressed = -1;
    d->opened = now_ms();
    w->st = d;
    w->flags |= WF_FIXED;
    w->x = (scr_w - w->w) / 2;
    w->y = (scr_h - w->h) / 2;
    wm_invalidate_win(w);
    w->paint = dialog_paint;
    w->mouse = dialog_mouse;
    w->key = dialog_key;
    w->close = dialog_close;
    tune(TUNE_ASK);
}

void ask_discard(window_t *w, void (*then)(window_t *w)) {
    if (!w->unsaved) { then(w); return; }
    ask_first(&(question_t){
        .title = "Not saved", .question = "Your last changes are not saved.",
        .line1 = "If you go on, they will be lost.", .yes = "Go on", .about = w, .then = then });
}
