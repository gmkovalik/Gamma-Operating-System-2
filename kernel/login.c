#include "sound.h"
#include "accounts.h"
#include "vault.h"

#define PANEL_W 510
#define PANEL_H 350
#define FIELDS 3
#define ROW 22
#define IDLE_LOCK_MS (10 * 60 * 1000)
#define LATER "accounts"
#define NO_AUTOLOCK "autolock"

typedef struct {
    int kind, focus, pick, pressed;
    bool manager;
    lineedit_t field[FIELDS];
    char problem[120];
} form_t;

static const struct {
    const char *title, *line[2], *label[FIELDS], *go, *other;
    bool secret[FIELDS];
} kinds[] = {
    [FORM_ENTER] = {"Log in", {"Choose your account and type your password.", ""}, {"Password"}, "Log in", "Shut down", {true}},
    [FORM_FIRST] = {"Create your account", {"Your Documents will be encrypted with your password.", "Nobody can bring them back if you forget it."},
        {"Name", "Password", "Again"}, "Create", "Not now", {false, true, true}},
    [FORM_ADD] = {"Add an account", {"The new person gets Documents of their own.", "They can change this password later."},
        {"Name", "Password", "Again"}, "Add", "Cancel", {false, true, true}},
    [FORM_PASSWORD] = {"Change your password", {"Nobody can bring your Documents back", "if you forget the new password."},
        {"Old one", "New one", "Again"}, "Change", "Cancel", {true, true, true}},
    [FORM_REMOVE] = {"Remove an account", {"Its Documents are deleted. If it is the only account,", "your own Documents stay, but are not encrypted any more."},
        {"Name", "Password"}, "Remove", "Cancel", {false, true}},
};

static form_t screen;
static bool shown;

bool login_shown(void) { return shown; }

static void clear(form_t *f, int kind) {
    vault_wipe(f, sizeof *f);
    f->kind = kind;
    f->pressed = -1;
    f->pick = account_number() >= 0 ? account_number() : 0;
}

static bool locked(const form_t *f) { return f->kind == FORM_ENTER && account_number() >= 0; }
static int names(const form_t *f) { return f->kind != FORM_ENTER ? 0 : locked(f) ? 1 : accounts_count(); }
static int name_shown(const form_t *f, int i) { return locked(f) ? account_number() : i; }
static rect_t name_at(rect_t r, int i) { return R(r.x + 110 + (i & 1) * 166, r.y + 62 + (i >> 1) * ROW, 160, ROW - 2); }
static rect_t field_at(const form_t *f, rect_t r, int i) { return R(r.x + 110, r.y + (f->kind == FORM_ENTER ? 164 : 72) + i * 34, r.w - 134, 24); }
static rect_t check_at(rect_t r) { return R(r.x + 110, r.y + 176, 200, 20); }
static rect_t button_at(rect_t r, int i) { return R(r.x + r.w - 2 * 116 + i * 112 - 4, r.y + r.h - 44, 106, 28); }

static const char *button_text(const form_t *f, int i) {
    if (locked(f)) return i ? "Log out" : "Unlock";
    return i ? kinds[f->kind].other : kinds[f->kind].go;
}

static void paint(form_t *f, rect_t r, bool focused) {
    const char *line = locked(f) ? "This computer is locked." : kinds[f->kind].line[0], *more = locked(f) ? "Logging out closes every window without saving." : kinds[f->kind].line[1];
    gfx_fill(r.x, r.y, r.w, r.h, C_FACE);
    gfx_mask(&logo_mid, r.x + 22, r.y + 18, C_LOGO);
    gfx_text(&font_bold, r.x + 110, r.y + 16, line, C_BLACK);
    gfx_text(&font_ui, r.x + 110, r.y + 36, more, C_BLACK);
    for (int i = 0; i < names(f); i++) {
        rect_t n = name_at(r, i);
        bool on = name_shown(f, i) == f->pick;
        gfx_fill(n.x, n.y, n.w, n.h, on ? C_SEL : C_WHITE);
        gfx_rect(n.x, n.y, n.w, n.h, C_SHADOW);
        gfx_text_ellipsis(&font_ui, n.x + 8, n.y + 2, n.w - 12, account_name(name_shown(f, i)), on ? C_WHITE : C_BLACK);
    }
    for (int i = 0; i < FIELDS && kinds[f->kind].label[i]; i++) {
        rect_t at = field_at(f, r, i);
        lineedit_t text = f->field[i];
        if (kinds[f->kind].secret[i]) memset(text.buf, '*', text.len);
        gfx_text(&font_ui, r.x + 22, at.y + 5, kinds[f->kind].label[i], C_BLACK);
        le_draw(&text, at, &font_ui, focused && f->focus == i, true);
        f->field[i].scroll = text.scroll;
        vault_wipe(&text, sizeof text);
    }
    if (f->kind == FORM_ADD) ui_check(check_at(r), "May manage accounts", f->manager);
    gfx_text_ellipsis(&font_bold, r.x + 22, r.y + r.h - 78, r.w - 44, f->problem, 0x901818);
    for (int i = 0; i < 2; i++) ui_button(button_at(r, i), button_text(f, i), f->pressed == i, true);
}

static int last_field(const form_t *f) {
    int n = 0;
    while (n < FIELDS && kinds[f->kind].label[n]) n++;
    return n - 1;
}

static const char *submit(form_t *f) {
    const char *a = f->field[0].buf, *b = f->field[1].buf, *c = f->field[2].buf;
    if (last_field(f) == 2 && strcmp(b, c)) return "The two passwords are not the same.";
    switch (f->kind) {
    case FORM_ENTER: return account_enter(f->pick, a);
    case FORM_PASSWORD: return account_password(a, b);
    case FORM_REMOVE: return account_remove(a, b);
    }
    return account_add(a, b, f->manager);
}

static void show(int kind) {
    clear(&screen, kind);
    shown = true;
    wm_invalidate(R(0, 0, scr_w, scr_h));
}

static void hide(bool fresh) {
    clear(&screen, FORM_ENTER);
    shown = false;
    if (fresh) wm_enter();
    wm_invalidate(R(0, 0, scr_w, scr_h));
}

static void leave_now(window_t *none) {
    (void)none;
    tune(TUNE_BYE);
    wm_leave();
    account_leave();
    wallpaper_init();
    show(FORM_ENTER);
}

static void screen_press(int button) {
    bool was_locked = locked(&screen);
    if (button == 1) {
        if (was_locked) leave_now(NULL);
        else if (screen.kind == FORM_ENTER) wm_turn_off();
        else { setting_set(LATER, "later"); hide(true); }
        return;
    }
    const char *why = submit(&screen);
    if (!why || (screen.kind == FORM_FIRST && accounts_count())) { hide(!was_locked); if (why) wm_toast(why); return; }
    strlcpy(screen.problem, why, sizeof screen.problem);
    tune(TUNE_WRONG);
    if (screen.kind == FORM_ENTER) le_set(&screen.field[0], "");
    wm_invalidate(R(0, 0, scr_w, scr_h));
}

bool login_start(void) {
    char later[16];
    if (accounts_count()) show(FORM_ENTER);
    else if (storage_ready() && !setting_get(LATER, later, sizeof later)) show(FORM_FIRST);
    return shown;
}

void login_lock(void) { if (accounts_count() && !(shown && screen.kind == FORM_ENTER)) show(FORM_ENTER); }

void login_leave(void) {
    ask_first(&(question_t){.title = "Log out", .question = "Log out now?", .line1 = "Every window and program is closed.",
        .line2 = "Work you have not saved will be lost.", .yes = "Log out", .then = leave_now});
}

static bool autolock(void) {
    char value[8];
    return accounts_count() && !setting_get(NO_AUTOLOCK, value, sizeof value);
}

void login_idle(u64 quiet_ms) { if (!shown && quiet_ms >= IDLE_LOCK_MS && autolock()) login_lock(); }

static rect_t panel(void) { return R((scr_w - PANEL_W) / 2, (scr_h - PANEL_H) / 2, PANEL_W, PANEL_H); }
static rect_t inner(void) { rect_t p = panel(); return R(p.x + 3, p.y + 26, p.w - 6, p.h - 29); }

void login_paint(void) {
    rect_t p = panel();
    wallpaper_draw(R(0, 0, scr_w, scr_h));
    gfx_fill(p.x, p.y, p.w, p.h, C_FACE);
    gfx_bevel_out(p.x, p.y, p.w, p.h);
    gfx_fill(p.x + 3, p.y + 3, p.w - 6, 22, C_TITLE);
    gfx_text_center(&font_bold, p.x, p.y + 6, p.w, kinds[screen.kind].title, C_WHITE);
    paint(&screen, inner(), true);
}

static int form_key(form_t *f, key_t k) {
    int last = last_field(f);
    f->problem[0] = 0;
    if (k.key == K_TAB) f->focus = (f->focus + (k.mods & MOD_SHIFT ? last : 1)) % (last + 1);
    else if (k.key == K_ENTER) { if (f->focus == last) return 0; f->focus++; }
    else if (names(f) > 1 && (k.key == K_UP || k.key == K_DOWN)) f->pick = (f->pick + (k.key == K_UP ? names(f) - 1 : 1)) % names(f);
    else le_key(&f->field[f->focus], k);
    return -1;
}

static int form_mouse(form_t *f, rect_t r, int x, int y, bool down, bool up) {
    if (down) {
        for (int i = 0; i < 2; i++) if (rect_has(button_at(r, i), x, y)) f->pressed = i;
        for (int i = 0; i <= last_field(f); i++) if (rect_has(field_at(f, r, i), x, y)) { f->focus = i; f->field[i].cur = f->field[i].len; f->field[i].sel_all = 0; }
        for (int i = 0; i < names(f); i++) if (rect_has(name_at(r, i), x, y)) f->pick = name_shown(f, i);
        if (f->kind == FORM_ADD && rect_has(check_at(r), x, y)) f->manager = !f->manager;
    }
    if (!up) return -1;
    int pressed = f->pressed;
    f->pressed = -1;
    return pressed >= 0 && rect_has(button_at(r, pressed), x, y) ? pressed : -1;
}

void login_key(key_t k) {
    int press = form_key(&screen, k);
    wm_invalidate(panel());
    if (press >= 0) screen_press(press);
}

void login_mouse(int x, int y, int pressed, int released) {
    if (!pressed && !released) return;
    int press = form_mouse(&screen, inner(), x, y, pressed, released);
    wm_invalidate(panel());
    if (press >= 0) screen_press(press);
}

static void window_press(window_t *w, int button) {
    form_t *f = w->st;
    if (button == 1) { wm_close(w); return; }
    const char *why = submit(f);
    if (!why) { wm_toast("Done."); wm_close(w); return; }
    strlcpy(f->problem, why, sizeof f->problem);
    tune(TUNE_WRONG);
    wm_invalidate_win(w);
}

static void window_paint(window_t *w, rect_t c) { paint(w->st, c, wm_focused() == w); }

static void window_key(window_t *w, key_t k) {
    int press = form_key(w->st, k);
    wm_invalidate_win(w);
    if (press >= 0) window_press(w, press);
}

static void window_mouse(window_t *w, int ev, int x, int y, int b) {
    (void)b;
    rect_t c = wm_content(w);
    int press = form_mouse(w->st, c, x + c.x, y + c.y, ev == EV_DOWN || ev == EV_DBL, ev == EV_UP);
    if (ev != EV_MOVE) wm_invalidate_win(w);
    if (press >= 0) window_press(w, press);
}

static void window_close(window_t *w) { vault_wipe(w->st, sizeof(form_t)); kfree(w->st); }

void app_account(int kind) {
    if (kind == FORM_FIRST && accounts_count()) kind = FORM_ADD;
    window_t *w = wm_open(kinds[kind].title, &ic_settings_16, PANEL_W, PANEL_H);
    if (!w) return;
    w->st = kcalloc(sizeof(form_t));
    clear(w->st, kind);
    w->flags |= WF_FIXED;
    w->paint = window_paint;
    w->key = window_key;
    w->mouse = window_mouse;
    w->close = window_close;
}

enum { LOCK_NOW, NEW_PASSWORD, NEW_ACCOUNT, OLD_ACCOUNT, BUTTONS };
static const char *const labels[BUTTONS] = {"Lock now", "Change password...", "Add an account...", "Remove an account..."};
static rect_t choice_at(rect_t r, int i) { return R(r.x + 20 + (i & 1) * 186, r.y + 144 + (i >> 1) * 34, 176, 26); }
static rect_t auto_at(rect_t r) { return R(r.x + 20, r.y + 112, 320, 20); }
static bool offered(int i) { return accounts_count() ? i < NEW_ACCOUNT || account_may_manage() : i == NEW_ACCOUNT; }

void accounts_paint(window_t *w, rect_t r) {
    (void)w;
    char line[160];
    int x = r.x + 20, y = r.y + 14;
    if (!accounts_count()) {
        gfx_text(&font_bold, x, y, "Nobody has to log in on this computer", C_BLACK);
        gfx_text(&font_ui, x, y + 26, "Anyone who can use it can read your Documents.", C_DARK);
        gfx_text(&font_ui, x, y + 44, "With an account they are encrypted with your password.", C_DARK);
    }
    else {
        snprintf(line, sizeof line, "You are %s%s", account_now(), account_may_manage() ? ", and you may manage accounts" : "");
        gfx_text(&font_bold, x, y, line, C_BLACK);
        strlcpy(line, "Accounts: ", sizeof line);
        for (int i = 0; i < accounts_count(); i++) { strlcat(line, i ? ", " : "", sizeof line); strlcat(line, account_name(i), sizeof line); }
        gfx_text_ellipsis(&font_ui, x, y + 26, r.w - 40, line, C_DARK);
        gfx_text(&font_ui, x, y + 48, "Your Documents are encrypted on the disk.", C_DARK);
        ui_check(auto_at(r), "Lock after 10 minutes without use", autolock());
    }
    for (int i = 0; i < BUTTONS; i++) if (offered(i)) ui_button(choice_at(r, i), labels[i], false, true);
}

void accounts_mouse(window_t *w, rect_t r, int ev, int x, int y) {
    static const int forms[] = {[NEW_PASSWORD] = FORM_PASSWORD, [NEW_ACCOUNT] = FORM_ADD, [OLD_ACCOUNT] = FORM_REMOVE};
    if (ev != EV_DOWN) return;
    if (accounts_count() && rect_has(auto_at(r), x, y)) { setting_set(NO_AUTOLOCK, autolock() ? "off" : NULL); wm_invalidate_win(w); }
    for (int i = 0; i < BUTTONS; i++) {
        if (!offered(i) || !rect_has(choice_at(r, i), x, y)) continue;
        if (i == LOCK_NOW) login_lock();
        else app_account(i == NEW_ACCOUNT && !accounts_count() ? FORM_FIRST : forms[i]);
        return;
    }
}
