#include "drivers.h"

#define ROW 40
#define BOTTOM 74
#define REFRESH_MS 2000
#define WHEEL_ROWS 2

enum { FIND, REFRESH, BUTTONS };

typedef struct {
    driver_job_t job;
    device_t items[DEVICES_MAX];
    int count, chosen, top, pressed, grip;
    bool dragging;
} state_t;

static const u32 state_colors[] = {0x1E9A3A, 0xC8A000, 0xE07000, 0xC02020};

static rect_t list_at(window_t *w) { rect_t c = wm_content(w); return R(c.x + 10, c.y + 10, c.w - 20 - 16, c.h - BOTTOM - 10); }
static rect_t bar_at(window_t *w) { rect_t l = list_at(w); return R(l.x + l.w, l.y, 16, l.h); }
static rect_t button_at(window_t *w, int i) { rect_t c = wm_content(w); return R(c.x + 10 + i * 116, c.y + c.h - 34, 110, 26); }
static int rows_shown(window_t *w) { return MAX(1, (list_at(w).h - 4) / ROW); }

static const device_t *chosen(const state_t *s) { return s->chosen >= 0 && s->chosen < s->count ? &s->items[s->chosen] : NULL; }
static bool can_find(const state_t *s) { const device_t *d = chosen(s); return d && !s->job.busy && (d->state == DEVICE_NEEDS_FILE || d->state == DEVICE_NO_DRIVER); }

static void collect(window_t *w) {
    state_t *s = w->st;
    device_t was = chosen(s) ? *chosen(s) : (device_t){0};
    s->count = devices_list(s->items, DEVICES_MAX);
    s->chosen = -1;
    for (int i = 0; was.name[0] && i < s->count && s->chosen < 0; i++)
        if (!strcmp(s->items[i].name, was.name) && s->items[i].vendor == was.vendor && s->items[i].product == was.product) s->chosen = i;
    s->top = CLAMP(s->top, 0, MAX(0, s->count - rows_shown(w)));
    wm_invalidate_win(w);
}

static void paint(window_t *w, rect_t c) {
    state_t *s = w->st;
    rect_t l = list_at(w);
    int shown = rows_shown(w);
    gfx_fill(c.x, c.y, c.w, c.h, C_FACE);
    ui_field(R(l.x, l.y, l.w + 16, l.h));
    for (int i = 0; i < shown && s->top + i < s->count; i++) {
        const device_t *d = &s->items[s->top + i];
        int y = l.y + 2 + i * ROW;
        bool on = s->top + i == s->chosen;
        u32 ink = on ? C_WHITE : C_BLACK;
        char id[16];
        if (on) gfx_fill(l.x + 2, y, l.w - 2, ROW, C_SEL);
        gfx_fill(l.x + 10, y + 8, 10, 10, state_colors[d->state]);
        gfx_rect(l.x + 10, y + 8, 10, 10, ink);
        gfx_text_ellipsis(&font_bold, l.x + 30, y + 4, l.w - 220, d->name, ink);
        gfx_text_ellipsis(&font_ui, l.x + 30, y + 21, l.w - 40, d->about, on ? C_WHITE : C_DARK);
        gfx_text(&font_ui, l.x + l.w - 178, y + 4, device_state_name(d->state), ink);
        snprintf(id, sizeof id, "%04x:%04x", d->vendor, d->product);
        if (d->vendor) gfx_text(&font_ui, l.x + l.w - 78, y + 4, id, ink);
    }
    ui_scrollbar(bar_at(w), s->count, shown, s->top);
    gfx_text_ellipsis(&font_ui, c.x + 12, c.y + c.h - BOTTOM + 14, c.w - 24, s->job.status, C_BLACK);
    ui_button(button_at(w, FIND), "Find driver", s->pressed == FIND, can_find(s));
    ui_button(button_at(w, REFRESH), "Refresh", s->pressed == REFRESH, true);
}

static void scroll_to(window_t *w, int top) {
    state_t *s = w->st;
    s->top = CLAMP(top, 0, MAX(0, s->count - rows_shown(w)));
    wm_invalidate_win(w);
}

static void press(window_t *w, int button) {
    state_t *s = w->st;
    if (button == REFRESH) collect(w);
    else if (can_find(s)) { device_t d = *chosen(s); driver_get(&s->job, &d); }
}

static void mouse(window_t *w, int ev, int x, int y, int b) {
    state_t *s = w->st;
    rect_t c = wm_content(w), l = list_at(w), bar = bar_at(w);
    int shown = rows_shown(w);
    x += c.x; y += c.y;
    if (ev == EV_WHEEL) scroll_to(w, s->top + b * WHEEL_ROWS);
    else if (ev == EV_DRAG && s->dragging) scroll_to(w, ui_scroll_from_thumb(bar, s->count, shown, y, s->grip));
    else if (ev == EV_DOWN || ev == EV_DBL) {
        if (rect_has(bar, x, y)) {
            const int steps[] = {0, -1, 1, -shown, shown, 0};
            int hit = ui_scroll_hit(bar, s->count, shown, s->top, y, &s->grip);
            s->dragging = hit == 5;
            scroll_to(w, s->top + steps[hit]);
        }
        int row = y >= l.y + 2 ? (y - l.y - 2) / ROW : shown;
        if (rect_has(l, x, y) && row < shown && s->top + row < s->count) {
            s->chosen = s->top + row;
            if (!s->job.busy) strlcpy(s->job.status, s->items[s->chosen].about, sizeof s->job.status);
        }
        for (int i = 0; i < BUTTONS; i++) if (rect_has(button_at(w, i), x, y)) s->pressed = i;
        wm_invalidate_win(w);
    }
    else if (ev == EV_UP) {
        int was = s->pressed;
        s->pressed = -1;
        s->dragging = false;
        wm_invalidate_win(w);
        if (was >= 0 && rect_has(button_at(w, was), x, y)) press(w, was);
    }
}

static void key(window_t *w, key_t k) {
    state_t *s = w->st;
    int step = k.key == K_UP ? -1 : k.key == K_DOWN ? 1 : 0;
    if (k.key == K_ESC) s->job.cancel = true;
    if (k.key == K_ENTER) press(w, FIND);
    if (!step || !s->count) return;
    s->chosen = CLAMP(s->chosen + step, 0, s->count - 1);
    if (!s->job.busy) strlcpy(s->job.status, s->items[s->chosen].about, sizeof s->job.status);
    if (s->chosen < s->top) s->top = s->chosen;
    scroll_to(w, MAX(s->top, s->chosen - rows_shown(w) + 1));
}

static void stop(window_t *w) { ((state_t *)w->st)->job.cancel = true; }
static void closed(window_t *w) { kfree(w->st); }

void app_devices(void) {
    state_t *s = kmalloc_try(sizeof *s);
    if (!s) { wm_toast("There is not enough memory for the Devices window."); return; }
    window_t *w = wm_open("Devices", &ic_system_16, 640, 460);
    if (!w) { kfree(s); return; }
    memset(s, 0, sizeof *s);
    s->job.window = w;
    s->chosen = s->pressed = -1;
    w->st = s;
    w->paint = paint; w->mouse = mouse; w->key = key; w->stop = stop; w->close = closed;
    w->timer = collect;
    w->timer_ms = REFRESH_MS;
    collect(w);
    int missing = 0;
    for (int i = 0; i < s->count; i++) missing += s->items[i].state == DEVICE_NEEDS_FILE || s->items[i].state == DEVICE_NO_DRIVER;
    if (missing) snprintf(s->job.status, sizeof s->job.status, "%d of %d devices have no driver. Choose one and press \"Find driver\".", missing, s->count);
    else snprintf(s->job.status, sizeof s->job.status, "All %d devices have what they need.", s->count);
}
