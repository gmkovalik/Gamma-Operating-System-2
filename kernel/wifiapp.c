#include "wifi.h"

#define ROW 22
#define ROWS 8
#define REFRESH_MS 1000

enum { JOIN, LEAVE, FORGET, SEARCH, BUTTONS };
static const char *labels[BUTTONS] = {"Connect", "Disconnect", "Forget", "Search"};

typedef struct {
    char chosen[33], problem[160];
    lineedit_t password;
    wifi_net_t shown[ROWS];
    int count, pressed;
} state_t;

static rect_t list_at(window_t *w) { rect_t c = wm_content(w); return R(c.x + 12, c.y + 34, c.w - 24, ROWS * ROW + 4); }
static rect_t field_at(window_t *w) { rect_t l = list_at(w); return R(l.x + 76, l.y + l.h + 12, l.w - 76, 24); }
static rect_t button_at(window_t *w, int i) { rect_t l = list_at(w); return R(l.x + i * 96, l.y + l.h + 46, 90, 26); }

static void collect(state_t *s) {
    const wifi_net_t *list;
    int n = wifi_networks(&list);
    s->count = 0;
    for (int i = 0; i < n; i++) {
        int at = 0;
        while (at < s->count && strcmp(s->shown[at].ssid, list[i].ssid)) at++;
        if (at < s->count) { if (list[i].signal > s->shown[at].signal) s->shown[at] = list[i]; continue; }
        if (s->count < ROWS) { s->shown[s->count++] = list[i]; continue; }
        for (int k = at = 0; k < ROWS; k++) if (s->shown[k].signal < s->shown[at].signal) at = k;
        if (list[i].signal > s->shown[at].signal) s->shown[at] = list[i];
    }
    for (int i = 1; i < s->count; i++)
        for (int k = i; k > 0 && strcmp(s->shown[k].ssid, s->shown[k - 1].ssid) < 0; k--) { wifi_net_t t = s->shown[k]; s->shown[k] = s->shown[k - 1]; s->shown[k - 1] = t; }
}

static void paint(window_t *w, rect_t c) {
    state_t *s = w->st;
    rect_t l = list_at(w), f = field_at(w);
    lineedit_t hidden = s->password;
    gfx_fill(c.x, c.y, c.w, c.h, C_FACE);
    gfx_text_ellipsis(&font_bold, c.x + 12, c.y + 12, c.w - 24, s->problem[0] ? s->problem : wifi_status(), C_BLACK);
    ui_field(l);
    for (int i = 0; i < s->count; i++) {
        const wifi_net_t *n = &s->shown[i];
        int y = l.y + 2 + i * ROW;
        bool on = !strcmp(n->ssid, s->chosen);
        u32 ink = on ? C_WHITE : C_BLACK;
        if (on) gfx_fill(l.x + 2, y, l.w - 4, ROW, C_SEL);
        for (int bar = 0; bar < 4; bar++) gfx_fill(l.x + 8 + bar * 5, y + 14 - bar * 3, 4, 4 + bar * 3, n->signal > -85 + bar * 10 ? ink : C_SHADOW);
        gfx_text_ellipsis(&font_ui, l.x + 36, y + 3, l.w - 190, n->ssid, ink);
        gfx_text(&font_ui, l.x + l.w - 150, y + 3, n->lock == WIFI_OPEN ? "open" : n->lock == WIFI_WPA2 ? "password" : "not supported", ink);
        if (wifi_known(n->ssid)) gfx_text(&font_ui, l.x + l.w - 48, y + 3, "saved", ink);
    }
    gfx_text(&font_ui, l.x, f.y + 5, "Password", C_BLACK);
    memset(hidden.buf, '*', hidden.len);
    le_draw(&hidden, f, &font_ui, wm_focused() == w, true);
    for (int i = 0; i < BUTTONS; i++) ui_button(button_at(w, i), labels[i], s->pressed == i, true);
}

static void press(window_t *w, int button) {
    state_t *s = w->st;
    const char *why = NULL;
    switch (button) {
    case JOIN:
        why = s->chosen[0] ? wifi_join(s->chosen, s->password.buf) : "Choose a network first";
        if (!why) le_set(&s->password, "");
        break;
    case LEAVE: wifi_leave(); break;
    case FORGET: if (!s->chosen[0] || !wifi_forget(s->chosen)) why = "This network is not saved"; break;
    case SEARCH: why = wifi_search(); break;
    }
    strlcpy(s->problem, why ? why : "", sizeof s->problem);
    wm_invalidate_win(w);
}

static void mouse(window_t *w, int ev, int x, int y, int b) {
    state_t *s = w->st;
    rect_t c = wm_content(w), l = list_at(w);
    x += c.x; y += c.y;
    if (ev == EV_DOWN || ev == EV_DBL) {
        int row = (y - l.y - 2) / ROW;
        if (rect_has(l, x, y) && row >= 0 && row < s->count) {
            strlcpy(s->chosen, s->shown[row].ssid, sizeof s->chosen);
            s->problem[0] = 0;
            if (ev == EV_DBL) press(w, JOIN);
        }
        if (rect_has(field_at(w), x, y)) le_click(&s->password, field_at(w), &font_ui, x);
        for (int i = 0; i < BUTTONS; i++) if (rect_has(button_at(w, i), x, y)) s->pressed = i;
        wm_invalidate_win(w);
    }
    else if (ev == EV_UP) {
        int was = s->pressed;
        s->pressed = -1;
        if (was >= 0 && rect_has(button_at(w, was), x, y)) press(w, was);
        wm_invalidate_win(w);
    }
}

static void key(window_t *w, key_t k) {
    state_t *s = w->st;
    if (k.key == K_ENTER) press(w, JOIN);
    else if (le_key(&s->password, k)) wm_invalidate_win(w);
}

static void timer(window_t *w) { collect(w->st); wm_invalidate_win(w); }

static void closed(window_t *w) { memset(w->st, 0, sizeof(state_t)); kfree(w->st); }

void app_wifi(void) {
    window_t *w = wm_open("Wi-Fi", &ic_browser_16, 420, 340);
    if (!w) return;
    state_t *s = kcalloc(sizeof *s);
    s->pressed = -1;
    le_set(&s->password, "");
    if (wifi_now()) strlcpy(s->chosen, wifi_now(), sizeof s->chosen);
    collect(s);
    w->st = s;
    w->flags |= WF_FIXED;
    w->paint = paint; w->mouse = mouse; w->key = key; w->close = closed;
    w->timer = timer;
    w->timer_ms = REFRESH_MS;
}
