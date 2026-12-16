#include "drivers.h"
#include "wifi.h"

#define ROW 22
#define ROWS 8
#define REFRESH_MS 1000

enum { JOIN, LEAVE, FORGET, SEARCH, DRIVER, DEVICES, BUTTONS };
static const char *const labels[BUTTONS] = {"Connect", "Disconnect", "Forget", "Search", "Install driver", "Devices..."};

typedef struct {
    driver_job_t job;
    char chosen[33];
    nic_t *cable, *cables[NIC_MAX];
    lineedit_t password;
    wifi_net_t shown[ROWS];
    device_t devices[DEVICES_MAX];
    const device_t *missing;
    int ncables, count, pressed;
} state_t;

static rect_t list_at(window_t *w) { rect_t c = wm_content(w); return R(c.x + 12, c.y + 54, c.w - 24, ROWS * ROW + 4); }
static rect_t field_at(window_t *w) { rect_t l = list_at(w); return R(l.x + 76, l.y + l.h + 12, l.w - 76, 24); }
static rect_t button_at(window_t *w, int i) {
    rect_t l = list_at(w);
    if (i >= DRIVER) return R(l.x + (i - DRIVER) * 120, l.y + l.h + 134, 114, 26);
    return R(l.x + i * 102, l.y + l.h + 46, 96, 26);
}
static bool is_wifi(const nic_t *n) { return starts_with(n->name, "wifi"); }

static void collect(state_t *s) {
    const wifi_net_t *list;
    int n = wifi_networks(&list), known = devices_list(s->devices, DEVICES_MAX);
    s->missing = NULL;
    for (int i = 0; i < known; i++) {
        const device_t *d = &s->devices[i];
        if (d->network && !s->missing && (d->state == DEVICE_NEEDS_FILE || d->state == DEVICE_NO_DRIVER)) s->missing = d;
    }
    s->ncables = s->count = 0;
    for (int i = 0; i < nnics; i++) if (!is_wifi(&nics[i])) s->cables[s->ncables++] = &nics[i];
    for (int i = 0; i < n; i++) {
        int at = 0;
        while (at < s->count && strcmp(s->shown[at].ssid, list[i].ssid)) at++;
        if (at < s->count) { if (list[i].signal > s->shown[at].signal) s->shown[at] = list[i]; continue; }
        if (s->count < ROWS - s->ncables) { s->shown[s->count++] = list[i]; continue; }
        for (int k = at = 0; k < s->count; k++) if (s->shown[k].signal < s->shown[at].signal) at = k;
        if (s->count && list[i].signal > s->shown[at].signal) s->shown[at] = list[i];
    }
    for (int i = 1; i < s->count; i++)
        for (int k = i; k > 0 && strcmp(s->shown[k].ssid, s->shown[k - 1].ssid) < 0; k--) { wifi_net_t t = s->shown[k]; s->shown[k] = s->shown[k - 1]; s->shown[k - 1] = t; }
}

static void describe(char *state, int size, char *address, int room) {
    const nic_t *n = net_nic();
    char ip[16], gw[16], dns[16];
    address[0] = 0;
    if (!n) { strlcpy(state, "Gamma has no driver for a network card in this computer", size); return; }
    if (!net.link) { strlcpy(state, wifi_usable() ? wifi_status() : "No cable is plugged in", size); return; }
    if (!net.ip) { snprintf(state, size, "%s; waiting for an address", is_wifi(n) ? wifi_status() : "The cable is connected"); return; }
    if (is_wifi(n)) strlcpy(state, wifi_status(), size);
    else snprintf(state, size, "Connected with a cable (%s)", n->model);
    ip_str(net.ip, ip); ip_str(net.gw, gw); ip_str(net.dns, dns);
    snprintf(address, room, "Address %s, router %s, DNS %s", ip, gw, dns);
}

static void paint_cable(rect_t l, int y, const nic_t *n, bool on) {
    u32 ink = on ? C_WHITE : C_BLACK;
    if (on) gfx_fill(l.x + 2, y, l.w - 4, ROW, C_SEL);
    gfx_rect(l.x + 9, y + 5, 14, 11, ink);
    gfx_fill(l.x + 13, y + 2, 6, 4, ink);
    gfx_text_ellipsis(&font_ui, l.x + 36, y + 3, l.w - 190, n->model, ink);
    gfx_text(&font_ui, l.x + l.w - 150, y + 3, !n->link((nic_t *)n) ? "cable, not plugged in" : n == net_nic() ? "cable, in use" : "cable, ready", ink);
}

static void paint(window_t *w, rect_t c) {
    state_t *s = w->st;
    rect_t l = list_at(w), f = field_at(w);
    lineedit_t hidden = s->password;
    gfx_fill(c.x, c.y, c.w, c.h, C_FACE);
    char now[200], address[100];
    describe(now, sizeof now, address, sizeof address);
    gfx_text_ellipsis(&font_bold, c.x + 12, c.y + 10, c.w - 24, now, C_BLACK);
    gfx_text_ellipsis(&font_ui, c.x + 12, c.y + 29, c.w - 24, address, C_DARK);
    ui_field(l);
    for (int i = 0; i < s->ncables; i++) paint_cable(l, l.y + 2 + i * ROW, s->cables[i], s->cables[i] == s->cable);
    if (!s->count && s->ncables < ROWS) gfx_text_ellipsis(&font_ui, l.x + 12, l.y + 5 + s->ncables * ROW, l.w - 24, wifi_status(), C_DARK);
    for (int i = 0; i < s->count; i++) {
        const wifi_net_t *n = &s->shown[i];
        int y = l.y + 2 + (s->ncables + i) * ROW;
        bool on = !s->cable && !strcmp(n->ssid, s->chosen);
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
    gfx_text_ellipsis(&font_ui, l.x, l.y + l.h + 84, l.w, s->job.status, C_BLACK);
    gfx_hline(l.x, l.y + l.h + 106, l.w, C_SHADOW);
    char need[200];
    if (s->missing) snprintf(need, sizeof need, "%s: %s", s->missing->name, s->missing->about);
    else strlcpy(need, "Every network card in this computer has its driver.", sizeof need);
    gfx_text_ellipsis(&font_ui, l.x, l.y + l.h + 112, l.w, need, C_DARK);
    for (int i = 0; i < BUTTONS; i++) ui_button(button_at(w, i), labels[i], s->pressed == i, i != DRIVER || (s->missing && !s->job.busy));
}

static const char *use_cable(nic_t *n) {
    if (!n->link(n)) return "Plug the network cable in first";
    if (n == net_nic()) net_dhcp_start();
    net_choose(n);
    return NULL;
}

static void use_wifi(void) { for (int i = 0; i < nnics; i++) if (is_wifi(&nics[i])) net_choose(&nics[i]); }

static void press(window_t *w, int button) {
    state_t *s = w->st;
    const char *why = NULL;
    switch (button) {
    case JOIN:
        if (s->cable) { why = use_cable(s->cable); break; }
        why = s->chosen[0] ? wifi_join(s->chosen, s->password.buf) : "Choose a network first";
        if (!why) { le_set(&s->password, ""); use_wifi(); }
        break;
    case LEAVE:
        if (s->cable) why = "Pull the cable out to disconnect it, or connect to a Wi-Fi network";
        else wifi_leave();
        break;
    case FORGET: if (!s->chosen[0] || !wifi_forget(s->chosen)) why = "This network is not saved"; break;
    case SEARCH: why = wifi_search(); break;
    case DEVICES: app_devices(); break;
    case DRIVER:
        if (s->missing) { device_t d = *s->missing; driver_get(&s->job, &d); }
        return;
    }
    if (!s->job.busy) { strlcpy(s->job.status, why ? why : "", sizeof s->job.status); s->job.status[0] = toupper(s->job.status[0]); }
    wm_invalidate_win(w);
}

static void mouse(window_t *w, int ev, int x, int y, int b) {
    state_t *s = w->st;
    rect_t c = wm_content(w), l = list_at(w);
    x += c.x; y += c.y;
    if (ev == EV_DOWN || ev == EV_DBL) {
        int row = (y - l.y - 2) / ROW;
        bool cable = row < s->ncables;
        if (rect_has(l, x, y) && y >= l.y + 2 && row < s->ncables + s->count) {
            s->cable = cable ? s->cables[row] : NULL;
            strlcpy(s->chosen, cable ? "" : s->shown[row - s->ncables].ssid, sizeof s->chosen);
            if (!s->job.busy) s->job.status[0] = 0;
            if (ev == EV_DBL) press(w, JOIN);
        }
        if (rect_has(field_at(w), x, y)) le_click(&s->password, field_at(w), &font_ui, x);
        for (int i = 0; i < BUTTONS; i++) if (rect_has(button_at(w, i), x, y)) s->pressed = i;
        wm_invalidate_win(w);
    }
    else if (ev == EV_UP) {
        int was = s->pressed;
        s->pressed = -1;
        wm_invalidate_win(w);
        if (was >= 0 && rect_has(button_at(w, was), x, y)) press(w, was);
    }
}

static void key(window_t *w, key_t k) {
    state_t *s = w->st;
    if (k.key == K_ENTER) press(w, JOIN);
    else if (le_key(&s->password, k)) wm_invalidate_win(w);
}

static void timer(window_t *w) { collect(w->st); wm_invalidate_win(w); }

static void stop(window_t *w) { ((state_t *)w->st)->job.cancel = true; }
static void closed(window_t *w) { memset(w->st, 0, sizeof(state_t)); kfree(w->st); }

void app_network(void) {
    state_t *s = kmalloc_try(sizeof *s);
    if (!s) { wm_toast("There is not enough memory for the Network window."); return; }
    window_t *w = wm_open("Network", &ic_browser_16, 470, 440);
    if (!w) { kfree(s); return; }
    memset(s, 0, sizeof *s);
    s->job.window = w;
    s->pressed = -1;
    le_set(&s->password, "");
    if (wifi_now()) strlcpy(s->chosen, wifi_now(), sizeof s->chosen);
    collect(s);
    w->st = s;
    w->flags |= WF_FIXED;
    if (net_nic() && !is_wifi(net_nic())) s->cable = net_nic();
    w->stop = stop;
    w->paint = paint; w->mouse = mouse; w->key = key; w->close = closed;
    w->timer = timer;
    w->timer_ms = REFRESH_MS;
}
