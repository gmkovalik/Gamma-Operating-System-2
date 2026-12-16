#include "install.h"

#define ROW 34
#define ROWS 5
#define STEP_MS 1
#define SLICE_MS 40
#define EDGE 14

enum { GO, SHUT, BUTTONS };

typedef struct {
    int chosen, pressed;
    bool sure, erase, finished;
    const char *problem;
} installer_t;

static rect_t list_at(window_t *w) { rect_t c = wm_content(w); return R(c.x + EDGE, c.y + 34, c.w - 2 * EDGE, ROWS * ROW + 4); }
static rect_t under(window_t *w, int y, int h) { rect_t l = list_at(w); return R(l.x, l.y + l.h + y, l.w, h); }
static rect_t update_at(window_t *w) { return under(w, 12, 20); }
static rect_t erase_at(window_t *w) { return under(w, 36, 20); }
static rect_t sure_at(window_t *w) { rect_t r = under(w, 60, 20); r.x += 20; r.w -= 20; return r; }
static rect_t button_at(window_t *w, int i) { rect_t c = wm_content(w); return R(c.x + c.w - EDGE - (BUTTONS - i) * 106 + 6, c.y + c.h - 38, 100, 26); }

static int nth_disk(int n) {
    for (int i = 0; i < ndisks; i++) if (disks[i].read && disks[i].write && !n--) return i;
    return -1;
}

static disk_t *chosen_disk(const installer_t *s) { int i = s->chosen < 0 ? -1 : nth_disk(s->chosen); return i < 0 ? NULL : &disks[i]; }
static install_how_t way(const installer_t *s) { return s->erase ? INSTALL_ERASE : INSTALL_UPDATE; }

static const char *hint(const installer_t *s) {
    disk_t *d = chosen_disk(s);
    if (s->problem) return s->problem;
    if (!d) return "Choose the disk that Gamma should live on.";
    const char *why = install_refused(d, way(s));
    if (why) return why;
    if (!s->erase) return "The system is replaced. Documents, accounts and settings stay.";
    return s->sure ? "Press Install. This cannot be undone." : "Everything on this disk will be lost, also other systems.";
}

static bool ready(const installer_t *s) { return chosen_disk(s) && !install_refused(chosen_disk(s), way(s)) && (!s->erase || s->sure); }

static void paint_disks(window_t *w, const installer_t *s) {
    rect_t l = list_at(w);
    ui_field(l);
    for (int row = 0, i; (i = nth_disk(row)) >= 0 && row < ROWS; row++) {
        bool on = row == s->chosen;
        u32 ink = on ? C_WHITE : C_BLACK;
        char size[24], text[120];
        fmt_size(size, sizeof size, disks[i].sectors * 512);
        if (on) gfx_fill(l.x + 2, l.y + 2 + row * ROW, l.w - 4, ROW, C_SEL);
        snprintf(text, sizeof text, "%s  (%s)", disks[i].model[0] ? disks[i].model : "Disk", size);
        gfx_text_ellipsis(&font_bold, l.x + 10, l.y + 4 + row * ROW, l.w - 20, text, ink);
        snprintf(text, sizeof text, "%s, %s%s", disks[i].name, disks[i].removable ? "USB" : "inside the computer", install_has_gamma(&disks[i]) ? ", has Gamma 2" : "");
        gfx_text_ellipsis(&font_ui, l.x + 10, l.y + 18 + row * ROW, l.w - 20, text, ink);
    }
}

static void paint(window_t *w, rect_t c) {
    installer_t *s = w->st;
    rect_t line = under(w, 92, 16), bar = under(w, 40, 20);
    gfx_fill(c.x, c.y, c.w, c.h, C_FACE);
    if (install_running() || s->finished) {
        const char *now = s->finished ? "Gamma 2 is on the disk." : install_doing();
        int percent = install_percent();
        gfx_text(&font_bold, c.x + EDGE, c.y + 12, s->finished ? "Finished" : "Installing Gamma 2", C_BLACK);
        gfx_text(&font_ui, c.x + EDGE, c.y + 50, now, C_BLACK);
        bar = R(c.x + EDGE, c.y + 76, c.w - 2 * EDGE, 20);
        ui_field(bar);
        gfx_fill(bar.x + 2, bar.y + 2, (bar.w - 4) * percent / 100, bar.h - 4, C_TITLE);
        gfx_text(&font_ui, c.x + EDGE, c.y + 112, s->finished ? "Take the USB stick out, then press Restart." : "Do not turn the computer off or take a disk out.", C_BLACK);
        if (s->finished) ui_button(button_at(w, GO), "Restart", s->pressed == GO, true);
        ui_button(button_at(w, SHUT), "Close", s->pressed == SHUT, s->finished);
        return;
    }
    disk_t *d = chosen_disk(s);
    bool has = d && install_has_gamma(d);
    gfx_text(&font_bold, c.x + EDGE, c.y + 12, "Where should Gamma 2 go?", C_BLACK);
    paint_disks(w, s);
    if (has) ui_check(update_at(w), "Update Gamma and keep the Documents", !s->erase);
    if (d) ui_check(erase_at(w), "Erase the whole disk and install Gamma", s->erase);
    if (d && s->erase) ui_check(sure_at(w), "Yes, erase everything on this disk", s->sure);
    gfx_text_ellipsis(&font_ui, line.x, line.y, line.w, hint(s), C_BLACK);
    ui_button(button_at(w, GO), s->erase || !d ? "Install" : "Update", s->pressed == GO, ready(s));
    ui_button(button_at(w, SHUT), "Close", s->pressed == SHUT, true);
}

static void choose(installer_t *s, int row) {
    if (nth_disk(row) < 0) return;
    s->chosen = row;
    s->sure = false;
    s->problem = NULL;
    s->erase = !install_has_gamma(chosen_disk(s));
}

static void press(window_t *w, int button) {
    installer_t *s = w->st;
    if (button == SHUT) { if (!install_running()) wm_close(w); return; }
    if (s->finished) { wm_restart(); return; }
    if (install_running() || !ready(s)) return;
    s->problem = install_begin(chosen_disk(s), way(s));
}

static void mouse(window_t *w, int ev, int x, int y, int b) {
    (void)b;
    installer_t *s = w->st;
    rect_t c = wm_content(w), l = list_at(w);
    x += c.x;
    y += c.y;
    if (ev == EV_DOWN || ev == EV_DBL) {
        for (int i = 0; i < BUTTONS; i++) if (rect_has(button_at(w, i), x, y)) s->pressed = i;
        if (!install_running() && !s->finished) {
            if (rect_has(l, x, y)) choose(s, (y - l.y - 2) / ROW);
            else if (chosen_disk(s) && rect_has(update_at(w), x, y) && install_has_gamma(chosen_disk(s))) { s->erase = s->sure = false; s->problem = NULL; }
            else if (chosen_disk(s) && rect_has(erase_at(w), x, y)) { s->erase = true; s->problem = NULL; }
            else if (s->erase && rect_has(sure_at(w), x, y)) s->sure = !s->sure;
        }
    }
    else if (ev == EV_UP) {
        int pressed = s->pressed;
        s->pressed = -1;
        if (pressed >= 0 && rect_has(button_at(w, pressed), x, y)) { press(w, pressed); if (!wm_alive(w)) return; }
    }
    if (ev != EV_MOVE) wm_invalidate_win(w);
}

static void timer(window_t *w) {
    installer_t *s = w->st;
    if (!install_running()) return;
    u64 until = now_ms() + SLICE_MS;
    while (install_step() && now_ms() < until) {}
    if (!install_running()) {
        s->problem = install_problem();
        s->finished = !s->problem;
        s->sure = false;
    }
    wm_invalidate_win(w);
}

static void close(window_t *w) {
    if (install_running()) { install_cancel(); wm_toast("Gamma 2 was not installed completely."); }
    kfree(w->st);
}

void app_installer(void) {
    for (int i = 0; i < wm_window_count(); i++) if (wm_window(i)->paint == paint) { wm_focus(wm_window(i)); return; }
    window_t *w = wm_open("Install Gamma 2", &ic_system_16, 460, 400);
    if (!w) return;
    installer_t *s = kcalloc(sizeof *s);
    s->chosen = s->pressed = -1;
    w->st = s;
    w->flags |= WF_FIXED;
    w->paint = paint;
    w->mouse = mouse;
    w->timer = timer;
    w->timer_ms = STEP_MS;
    w->close = close;
}
