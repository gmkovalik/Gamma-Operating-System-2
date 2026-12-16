#include "gamma.h"
#include "accounts.h"
#include "crypto.h"
#include "proc.h"
#include "drivers.h"
#include "usb.h"
#include "acpi.h"
#include "sound.h"
#include "wifi.h"
#include "service.h"
#include "install.h"

bool clock_seconds;
bool caret_visible = true;

#define MAXWIN 32
#define ABS_DIFF_OK(a, b) (((a) - (b)) * ((a) - (b)) <= 16)
static window_t *wins[MAXWIN];
static int nwin;

static int mx, my, mbtn;
static rect_t dirty[24];
static int ndirty;

void wm_invalidate(rect_t r) {
    r = rect_intersect(r, R(0, 0, scr_w, scr_h));
    if (rect_empty(r)) return;
    for (int i = 0; i < ndirty; i++) {
        rect_t u = rect_union(dirty[i], r);
        if ((i64)u.w * u.h <= (i64)dirty[i].w * dirty[i].h + (i64)r.w * r.h + 4096) { dirty[i] = u; return; }
    }
    if (ndirty < 24) { dirty[ndirty++] = r; return; }
    for (int i = 1; i < ndirty; i++) dirty[0] = rect_union(dirty[0], dirty[i]);
    dirty[0] = rect_union(dirty[0], r);
    ndirty = 1;
}
static rect_t wrect(window_t *w) { return R(w->x, w->y, w->w, w->h); }
void wm_invalidate_win(window_t *w) { wm_invalidate(wrect(w)); }
rect_t wm_content(window_t *w) { return R(w->x + BORDER, w->y + BORDER + TITLE_H, w->w - 2 * BORDER, w->h - 2 * BORDER - TITLE_H); }

#define MI_SEP 1
#define MI_BOLD 2
typedef struct { char label[72]; const icon_t *icon; int id; int flags; } mitem_t;
typedef void (*menu_cb)(int id, void *ctx);
static struct {
    bool open;
    rect_t r;
    mitem_t it[40];
    int n, hover;
    menu_cb cb;
    void *ctx;
    window_t *owner;
} menu;
static window_t *listed[MAXWIN];

static void window_free(window_t *w) {
    if (w->close) w->close(w);
    kfree(w);
}
static void window_enter(window_t *w) { if (w) w->busy++; }
static void window_leave(window_t *w) { if (w && !--w->busy && w->closing) window_free(w); }

static void send_mouse(window_t *w, int ev, int x, int y, int button) {
    if (!w->mouse) return;
    rect_t c = wm_content(w);
    window_enter(w);
    w->mouse(w, ev, x - c.x, y - c.y, button);
    window_leave(w);
}

static int item_h(mitem_t *m) { return (m->flags & MI_SEP) ? 8 : 22; }
static void menu_close(void) { if (menu.open) { menu.open = false; wm_invalidate(menu.r); } }

static void menu_open(window_t *owner, int x, int y, mitem_t *items, int n, menu_cb cb, void *ctx) {
    menu_close();
    menu.n = MIN(n, 40);
    memcpy(menu.it, items, sizeof(mitem_t) * menu.n);
    int w = 140, h = 6;
    bool icons = false;
    for (int i = 0; i < menu.n; i++) {
        if (menu.it[i].icon) icons = true;
        w = MAX(w, gfx_text_w(&font_bold, menu.it[i].label) + 40);
        h += item_h(&menu.it[i]);
    }
    if (icons) w += 22;
    if (x + w > scr_w) x = scr_w - w;
    if (y + h > scr_h) y = MAX(0, scr_h - h);
    menu.r = R(x, y, w, h);
    menu.hover = -1;
    menu.cb = cb;
    menu.ctx = ctx;
    menu.owner = owner;
    menu.open = true;
    wm_invalidate(menu.r);
}

static int menu_hit(int x, int y) {
    if (!rect_has(menu.r, x, y)) return -1;
    int yy = menu.r.y + 3;
    for (int i = 0; i < menu.n; i++) {
        int h = item_h(&menu.it[i]);
        if (y >= yy && y < yy + h) return (menu.it[i].flags & MI_SEP) ? -1 : i;
        yy += h;
    }
    return -1;
}

static void menu_paint(void) {
    rect_t r = menu.r;
    gfx_fill(r.x, r.y, r.w, r.h, C_FACE);
    gfx_bevel_out(r.x, r.y, r.w, r.h);
    bool icons = false;
    for (int i = 0; i < menu.n; i++) if (menu.it[i].icon) icons = true;
    int yy = r.y + 3;
    for (int i = 0; i < menu.n; i++) {
        mitem_t *m = &menu.it[i];
        if (m->flags & MI_SEP) {
            gfx_hline(r.x + 6, yy + 3, r.w - 12, C_SHADOW);
            gfx_hline(r.x + 6, yy + 4, r.w - 12, C_WHITE);
            yy += 8;
            continue;
        }
        bool hov = i == menu.hover;
        if (hov) gfx_fill(r.x + 3, yy, r.w - 6, 22, C_SEL);
        int tx = r.x + 14;
        if (icons) { if (m->icon) gfx_icon(m->icon, r.x + 8, yy + 3); tx += 20; }
        gfx_text((m->flags & MI_BOLD) ? &font_bold : &font_ui, tx, yy + 3, m->label, hov ? C_WHITE : C_BLACK);
        yy += 22;
    }
}

static void menu_choose(int i) {
    if (i < 0 || i >= menu.n) return;
    menu_cb cb = menu.cb;
    void *ctx = menu.ctx;
    int id = menu.it[i].id;
    window_t *owner = menu.owner;
    menu_close();
    if (!cb) return;
    window_enter(owner);
    cb(id, ctx);
    window_leave(owner);
}

static int mi_add(mitem_t *it, int n, const char *label, const icon_t *ic, int id, int flags) {
    strlcpy(it[n].label, label, sizeof it[n].label);
    it[n].icon = ic;
    it[n].id = id;
    it[n].flags = flags;
    return n + 1;
}

static struct { void (*cb)(int, void *); void *ctx; } popup;
static void popup_cb(int id, void *ctx) { (void)ctx; if (popup.cb) popup.cb(id, popup.ctx); }
void wm_popup(window_t *owner, int x, int y, const char *const *labels, int n, void (*cb)(int i, void *ctx), void *ctx) {
    mitem_t it[40];
    int k = 0;
    for (int i = 0; i < n && k < 40; i++) k = mi_add(it, k, labels[i], NULL, i, labels[i][0] ? 0 : MI_SEP);
    popup.cb = cb;
    popup.ctx = ctx;
    menu_open(owner, x, y, it, k, popup_cb, NULL);
}

static char toast_msg[128];
static u64 toast_until;
static rect_t toast_rect(void) {
    int w = gfx_text_w(&font_ui, toast_msg) + 32;
    return R((scr_w - w) / 2, scr_h - 60, w, 30);
}
void wm_toast(const char *msg) {
    if (toast_until) wm_invalidate(toast_rect());
    strlcpy(toast_msg, msg, sizeof toast_msg);
    toast_until = now_ms() + 2600;
    tune(TUNE_NOTE);
    wm_invalidate(toast_rect());
}

#define SHORTCUTS_MAX 24
enum { O_BROWSER, O_APPS, O_DOCS, O_SYSTEM, O_NOTES, O_CONSOLE, O_CALC, O_PAINT, O_SETTINGS, O_GPLUS, O_GPROGS, O_GUIDE, O_SHREDDER, O_COUNT };
typedef struct { const char *label; const icon_t *ic32, *ic16; int x, y; } dobj_t;
static dobj_t objs[O_COUNT + SHORTCUTS_MAX] = {
    {"Browser", &ic_browser_32, &ic_browser_16}, {"Apps", &ic_apps_32, &ic_apps_16}, {"Documents", &ic_files_32, &ic_files_16},
    {"System", &ic_system_32, &ic_system_16}, {"Notes", &ic_notes_32, &ic_notes_16},
    {"Console", &ic_console_32, &ic_console_16}, {"Calculator", &ic_calc_32, &ic_calc_16},
    {"Paint", &ic_paint_32, &ic_paint_16}, {"Settings", &ic_settings_32, &ic_settings_16},
    {"G+ Editor", &ic_gplus_32, &ic_gplus_16}, {"G+ Programs", &ic_gpfolder_32, &ic_gpfolder_16},
    {"Guide", &ic_about_32, &ic_about_16}, {"Shredder", &ic_shredder_32, &ic_shredder_16}};
static struct { char target[64], label[32]; } shortcuts[SHORTCUTS_MAX];
static int nobjs = O_COUNT;
static int obj_sel = -1;
#define OBJ_W 76
#define OBJ_H 60

static rect_t obj_rect(int i) { return R(objs[i].x, objs[i].y, OBJ_W, OBJ_H); }

static void shortcuts_save(int from) {
    for (int i = from; i < SHORTCUTS_MAX; i++) {
        char key[16], value[96], old[96];
        bool used = O_COUNT + i < nobjs;
        snprintf(key, sizeof key, "shortcut%d", i + 1);
        bool had = setting_get(key, old, sizeof old);
        if (used) snprintf(value, sizeof value, "%d %d %s", objs[O_COUNT + i].x, objs[O_COUNT + i].y, shortcuts[i].target);
        if (used ? had && !strcmp(old, value) : !had) continue;
        if (!setting_set(key, used ? value : NULL)) { wm_toast("The desktop icons could not be saved."); return; }
    }
}

static bool spot_free(rect_t spot) {
    for (int i = 0; i < nobjs; i++) if (!rect_empty(rect_intersect(spot, obj_rect(i)))) return false;
    return true;
}

static rect_t find_spot(void) {
    for (int x = 14; x + OBJ_W <= scr_w; x += OBJ_W + 10)
        for (int y = BAR_H + 14; y + OBJ_H <= scr_h - 10; y += OBJ_H + 8)
            if (spot_free(R(x, y, OBJ_W, OBJ_H))) return R(x, y, OBJ_W, OBJ_H);
    return R(14, BAR_H + 14, OBJ_W, OBJ_H);
}

static void shortcut_show(const char *target, int x, int y) {
    int n = nobjs - O_COUNT;
    const char *name = strrchr(target, '/');
    strlcpy(shortcuts[n].target, target, sizeof shortcuts[n].target);
    if (name || !app_title(target, shortcuts[n].label, sizeof shortcuts[n].label)) strlcpy(shortcuts[n].label, name ? name + 1 : target, sizeof shortcuts[n].label);
    char *label = shortcuts[n].label;
    for (int len = strlen(label); len > 4 && gfx_text_w(&font_ui, label) > OBJ_W - 4; len--) strlcpy(label + len - 3, "..", 3);
    objs[nobjs++] = (dobj_t){label, file_icon(target, true), file_icon(target, false), x, y};
    wm_invalidate(obj_rect(nobjs - 1));
}

static int shortcut_at(const char *target) {
    for (int i = 0; i < nobjs - O_COUNT; i++) if (!strcasecmp(shortcuts[i].target, target)) return i;
    return -1;
}

bool shortcut_exists(const char *target) { return shortcut_at(target) >= 0; }

static void shortcut_add_at(const char *target, rect_t spot) {
    if (shortcut_exists(target)) { wm_toast("That is already on the desktop."); return; }
    if (nobjs == ARRAY_LEN(objs)) { wm_toast("The desktop has room for 24 shortcuts."); return; }
    if (strlen(target) >= sizeof shortcuts[0].target) { wm_toast("That name is too long for a shortcut."); return; }
    shortcut_show(target, spot.x, spot.y);
    shortcuts_save(nobjs - O_COUNT - 1);
}

void shortcut_add(const char *target) { shortcut_add_at(target, find_spot()); }

void shortcut_remove(const char *target) {
    int gone = shortcut_at(target), count = nobjs - O_COUNT;
    if (gone < 0) return;
    for (int i = gone; i < count; i++) wm_invalidate(obj_rect(O_COUNT + i));
    for (int i = gone; i < count - 1; i++) {
        shortcuts[i] = shortcuts[i + 1];
        objs[O_COUNT + i] = objs[O_COUNT + i + 1];
        objs[O_COUNT + i].label = shortcuts[i].label;
    }
    nobjs--;
    obj_sel = -1;
    shortcuts_save(gone);
}

static void shortcuts_load(void) {
    for (int i = 0; i < SHORTCUTS_MAX; i++) {
        char key[16], value[96];
        int at[2];
        snprintf(key, sizeof key, "shortcut%d", i + 1);
        if (!setting_get(key, value, sizeof value)) continue;
        const char *p = value;
        for (int k = 0; k < 2; k++) {
            at[k] = (int)CLAMP(atoi64(p), 0, scr_w);
            p += strcspn(p, " ");
            if (*p) p++;
        }
        if (!*p || strlen(p) >= sizeof shortcuts[0].target || shortcut_exists(p)) continue;
        shortcut_show(p, MIN(at[0], scr_w - OBJ_W), CLAMP(at[1], BAR_H, scr_h - OBJ_H));
    }
}

static void shortcut_drop(const char *path) {
    const char *name = strrchr(path, '/');
    char title[32];
    rect_t spot = R(CLAMP(mx - OBJ_W / 2, 0, scr_w - OBJ_W), CLAMP(my - 16, BAR_H, scr_h - OBJ_H), OBJ_W, OBJ_H);
    shortcut_add_at(name && app_title(name + 1, title, sizeof title) ? name + 1 : path, spot);
}

static void shortcut_open(int i) {
    const char *target = shortcuts[i].target;
    if (!strchr(target, '/')) { if (!app_open(target)) wm_toast("That app is no longer here."); }
    else if (fs_find(target)) open_path(target);
    else wm_toast("That file is no longer here.");
}

static void arrange_objects(void) {
    int x = 14, y = BAR_H + 14;
    for (int i = 0; i < nobjs; i++) {
        if (i == O_SHREDDER) {
            objs[i].x = scr_w - OBJ_W - 14;
            objs[i].y = scr_h - OBJ_H - 14;
            continue;
        }
        if (y + OBJ_H > scr_h - 10) { y = BAR_H + 14; x += OBJ_W + 10; }
        objs[i].x = x;
        objs[i].y = y;
        y += OBJ_H + 8;
    }
    wm_invalidate(R(0, BAR_H, scr_w, scr_h - BAR_H));
}

static void open_object(int i) {
    if (i >= O_COUNT) { shortcut_open(i - O_COUNT); return; }
    switch (i) {
    case O_BROWSER: app_browser("gamma:home"); break;
    case O_APPS: app_store(); break;
    case O_DOCS: app_files(FS_DOCS); break;
    case O_SYSTEM: app_files(FS_SYSTEM); break;
    case O_NOTES: app_notes(NULL); break;
    case O_CONSOLE: app_console(); break;
    case O_CALC: app_calc(); break;
    case O_PAINT: app_paint(); break;
    case O_SETTINGS: app_settings(); break;
    case O_GUIDE: app_browser("gamma:guide"); break;
    case O_GPLUS: app_gplus(NULL); break;
    case O_GPROGS: app_files(FS_GPLUS); break;
    case O_SHREDDER: wm_toast("Drag a file onto the Shredder to delete it."); break;
    }
}

static void draw_object(int i) {
    dobj_t *o = &objs[i];
    gfx_icon(o->ic32, o->x + (OBJ_W - 32) / 2, o->y + 2);
    if (i >= O_COUNT) {
        int ax = o->x + (OBJ_W - 32) / 2 - 1, ay = o->y + 24;
        gfx_fill(ax, ay, 11, 11, C_WHITE);
        gfx_rect(ax, ay, 11, 11, C_BLACK);
        gfx_line(ax + 3, ay + 7, ax + 7, ay + 3, C_BLACK);
        gfx_hline(ax + 4, ay + 3, 4, C_BLACK);
        gfx_vline(ax + 7, ay + 3, 4, C_BLACK);
    }
    int tw = gfx_text_w(&font_ui, o->label);
    int tx = o->x + (OBJ_W - tw) / 2, ty = o->y + 38;
    if (i == obj_sel) {
        gfx_fill(tx - 3, ty - 1, tw + 6, font_ui.height + 2, C_SEL);
    } else {
        gfx_text(&font_ui, tx + 1, ty + 1, o->label, 0x000030);
    }
    gfx_text(&font_ui, tx, ty, o->label, C_WHITE);
}

static struct { bool on; char path[80]; const icon_t *ic; } dnd;
void wm_begin_file_drag(const char *path, const icon_t *ic) {
    dnd.on = true;
    strlcpy(dnd.path, path, sizeof dnd.path);
    dnd.ic = ic;
    gfx_set_cursor(mx, my, CUR_MOVE);
}

#define BATTERY_W 70
#define NET_W 26
enum { B_MENU, B_WINLIST, B_TRAY0, B_TRAY1, B_TRAY2, B_TRAY3, B_TRAY4, B_TRAYSW, B_POWER, B_CLOCK, B_CPU, B_BATTERY, B_NET, B_COUNT };
static rect_t bar_btn[B_COUNT];
static int bar_pressed = -1;
static int tray = 0;
static const int trays[2][5] = {
    {O_BROWSER, O_DOCS, O_NOTES, O_CONSOLE, O_CALC},
    {O_PAINT, O_SETTINGS, O_GPLUS, O_GUIDE, O_SHREDDER}};
static u8 cpu_hist[20];
static char clock_text[40];

static void bar_layout(void) {
    bar_btn[B_MENU] = R(3, 3, 52, 24);
    bar_btn[B_WINLIST] = R(57, 3, 44, 24);
    for (int i = 0; i < 5; i++) bar_btn[B_TRAY0 + i] = R(112 + i * 27, 3, 26, 24);
    bar_btn[B_TRAYSW] = R(112 + 5 * 27, 3, 30, 24);
    int rx = scr_w - 3;
    bar_btn[B_POWER] = R(rx - 26, 3, 26, 24);
    rx -= 30;
    int cw = gfx_text_w(&font_ui, "Wed 30 Sep   12:00:00 PM") + 16;
    bar_btn[B_CLOCK] = R(rx - cw, 4, cw, 22);
    rx -= cw + 6;
    bar_btn[B_CPU] = R(rx - 46, 4, 46, 22);
    bar_btn[B_NET] = R(rx - 46 - 42 - NET_W - 4, 3, NET_W, 24);
    bar_btn[B_BATTERY] = battery_now()->present ? R(bar_btn[B_NET].x - BATTERY_W - 12, 4, BATTERY_W, 22) : R(0, 0, 0, 0);
}

static void groove(int x) { gfx_vline(x, 4, BAR_H - 8, C_SHADOW); gfx_vline(x + 1, 4, BAR_H - 8, C_WHITE); }
static void tri_down(int x, int y) { for (int i = 0; i < 4; i++) gfx_hline(x + i, y + i, 7 - 2 * i, C_BLACK); }

static void bar_button(int b) {
    rect_t r = bar_btn[b];
    gfx_fill(r.x, r.y, r.w, r.h, C_FACE);
    if (bar_pressed == b) gfx_bevel_pressed(r.x, r.y, r.w, r.h);
    else gfx_bevel_out(r.x, r.y, r.w, r.h);
}

static void battery_paint(void) {
    const battery_t *b = battery_now();
    rect_t r = bar_btn[B_BATTERY];
    char text[16];
    if (!b->present) return;
    gfx_rect(r.x, r.y + 5, 24, 12, C_BLACK);
    gfx_fill(r.x + 24, r.y + 8, 2, 6, C_BLACK);
    gfx_fill(r.x + 1, r.y + 6, 22, 10, C_WHITE);
    gfx_fill(r.x + 2, r.y + 7, 20 * b->percent / 100, 8, b->percent <= 10 && !b->plugged ? 0xC02020 : 0x1E9A3A);
    snprintf(text, sizeof text, "%d%%%s", b->percent, b->plugged ? "+" : "");
    gfx_text(&font_ui, r.x + 31, 7, text, C_BLACK);
    groove(r.x - 8);
}

enum { NET_NONE, NET_CABLE, NET_WIFI };
typedef struct { int kind, bars; bool ready; } netlook_t;

static netlook_t net_look(void) {
    const nic_t *n = net_nic();
    if (!n || !net.link) return (netlook_t){0};
    if (!wifi_now() || !starts_with(n->name, "wifi")) return (netlook_t){NET_CABLE, 0, net.ip != 0};
    return (netlook_t){NET_WIFI, CLAMP((wifi_signal() + 95) / 10, 1, 4), net.ip != 0};
}

static void net_paint(void) {
    netlook_t now = net_look();
    bar_button(B_NET);
    int o = bar_pressed == B_NET, x = bar_btn[B_NET].x + 4 + o, y = bar_btn[B_NET].y + 4 + o;
    if (now.kind == NET_WIFI)
        for (int i = 0; i < 4; i++) gfx_fill(x + 1 + i * 4, y + 11 - i * 3, 3, 4 + i * 3, i < now.bars ? 0x1E9A3A : C_SHADOW);
    else {
        gfx_fill(x + 1, y + 1, 15, 10, C_BLACK);
        gfx_fill(x + 2, y + 2, 13, 8, now.kind ? C_TITLE : C_SHADOW);
        gfx_fill(x + 7, y + 11, 3, 3, C_BLACK);
        gfx_hline(x, y + 14, 17, C_BLACK);
    }
    if (now.kind && !now.ready) gfx_fill(x + 13, y - 1, 5, 5, 0xE0A000);
    if (!now.kind) for (int i = 0; i < 8; i++) { gfx_fill(x + 9 + i, y + 7 + i, 2, 2, 0xC02020); gfx_fill(x + 16 - i, y + 7 + i, 2, 2, 0xC02020); }
}

static void bar_paint(void) {
    gfx_fill(0, 0, scr_w, BAR_H, C_FACE);
    gfx_bevel_out(0, 0, scr_w, BAR_H);
    int o;
    bar_button(B_MENU);
    o = bar_pressed == B_MENU;
    gfx_mask(&logo_small, bar_btn[B_MENU].x + 5 + o, bar_btn[B_MENU].y + (24 - logo_small.h) / 2 + o, C_LOGO);
    tri_down(bar_btn[B_MENU].x + 39 + o, bar_btn[B_MENU].y + 10 + o);
    bar_button(B_WINLIST);
    o = bar_pressed == B_WINLIST;
    for (int k = 0; k < 3; k++) {
        int x = bar_btn[B_WINLIST].x + 6 + k * 4 + o, y = bar_btn[B_WINLIST].y + 4 + k * 3 + o;
        gfx_fill(x, y, 14, 11, C_WHITE);
        gfx_rect(x, y, 14, 11, C_BLACK);
        gfx_fill(x + 1, y + 1, 12, 3, C_TITLE);
    }
    tri_down(bar_btn[B_WINLIST].x + 30 + o, bar_btn[B_WINLIST].y + 10 + o);
    groove(106);
    for (int i = 0; i < 5; i++) {
        bar_button(B_TRAY0 + i);
        o = bar_pressed == B_TRAY0 + i;
        gfx_icon(objs[trays[tray][i]].ic16, bar_btn[B_TRAY0 + i].x + 5 + o, bar_btn[B_TRAY0 + i].y + 4 + o);
    }
    bar_button(B_TRAYSW);
    o = bar_pressed == B_TRAYSW;
    gfx_text(&font_bold, bar_btn[B_TRAYSW].x + 6 + o, bar_btn[B_TRAYSW].y + 4 + o, tray ? "2" : "1", C_BLACK);
    tri_down(bar_btn[B_TRAYSW].x + 18 + o, bar_btn[B_TRAYSW].y + 10 + o);
    bar_button(B_POWER);
    o = bar_pressed == B_POWER;
    {
        int cx = bar_btn[B_POWER].x + 13 + o, cy = bar_btn[B_POWER].y + 13 + o;
        gfx_ring(cx, cy, 7, 2, 0x202020);
        gfx_fill(cx - 3, cy - 9, 7, 7, C_FACE);
        gfx_fill(cx - 1, cy - 9, 2, 8, 0x202020);
    }
    rect_t c = bar_btn[B_CLOCK];
    gfx_bevel_thin_in(c.x, c.y, c.w, c.h);
    gfx_text_center(&font_ui, c.x, c.y + 3, c.w, clock_text, C_BLACK);
    rect_t m = bar_btn[B_CPU];
    gfx_bevel_thin_in(m.x, m.y, m.w, m.h);
    for (int i = 0; i < 20; i++) {
        int h = cpu_hist[i] * 18 / 100;
        if (h) gfx_fill(m.x + 3 + i * 2, m.y + m.h - 2 - h, 2, h, 0x1E9A3A);
    }
    gfx_text(&font_ui, m.x - 34, 7, "CPU", C_DARK);
    groove(m.x - 42);
    net_paint();
    battery_paint();
}

static rect_t btn_rect(window_t *w, int k) { return R(w->x + w->w - BORDER - (3 - k) * 20, w->y + BORDER, 20, 20); }
static rect_t sys_rect(window_t *w) { return R(w->x + BORDER, w->y + BORDER, 20, 20); }
static window_t *pressed_win;
static int pressed_btn = -1;

static void frame_paint(window_t *w, bool active) {
    int x = w->x, y = w->y;
    gfx_fill(x, y, w->w, w->h < 28 ? w->h : BORDER + TITLE_H, C_FACE);
    gfx_fill(x, y, BORDER, w->h, C_FACE);
    gfx_fill(x + w->w - BORDER, y, BORDER, w->h, C_FACE);
    gfx_fill(x, y + w->h - BORDER, w->w, BORDER, C_FACE);
    gfx_bevel_out(x, y, w->w, w->h);
    gfx_rect(x + 3, y + 3, w->w - 6, w->h - 6, C_SHADOW);
    gfx_fill(x + BORDER, y + BORDER, w->w - 2 * BORDER, TITLE_H, active ? C_TITLE : C_TITLE_IN);
    rect_t s = sys_rect(w);
    gfx_fill(s.x, s.y, s.w, s.h, C_FACE);
    gfx_bevel_out(s.x, s.y, s.w, s.h);
    if (w->icon) gfx_icon(w->icon, s.x + 2, s.y + 2);
    int left = s.x + s.w + 4, right = btn_rect(w, 0).x - 4;
    int tw = gfx_text_w(&font_bold, w->title);
    int tx = x + (w->w - tw) / 2;
    if (tx < left) tx = left;
    rect_t old = gfx_get_clip();
    gfx_set_clip(rect_intersect(old, R(left, y + BORDER, MAX(0, right - left), TITLE_H)));
    if (tw > right - left) gfx_text_ellipsis(&font_bold, left, y + BORDER + 2, right - left, w->title, active ? C_WHITE : 0x303030);
    else gfx_text(&font_bold, tx, y + BORDER + 2, w->title, active ? C_WHITE : 0x303030);
    gfx_set_clip(old);
    for (int k = 0; k < 3; k++) {
        rect_t b = btn_rect(w, k);
        bool pr = pressed_win == w && pressed_btn == k && rect_has(b, mx, my);
        gfx_fill(b.x, b.y, b.w, b.h, C_FACE);
        if (pr) gfx_bevel_pressed(b.x, b.y, b.w, b.h); else gfx_bevel_out(b.x, b.y, b.w, b.h);
        int cx = b.x + 9 + pr, cy = b.y + 9 + pr;
        if (k == 0) {
            if (w->flags & WF_FOLDED) ui_arrow(cx, cy + 2, 1, C_BLACK);
            else gfx_fill(cx - 1, cy + 1, 4, 4, C_BLACK);
        } else if (k == 1) {
            if (w->flags & WF_MAX) { gfx_rect(cx - 2, cy - 5, 9, 8, C_BLACK); gfx_fill(cx - 5, cy - 2, 9, 8, C_FACE); gfx_rect(cx - 5, cy - 2, 9, 8, C_BLACK); gfx_hline(cx - 5, cy - 1, 9, C_BLACK); }
            else { gfx_rect(cx - 5, cy - 5, 12, 11, C_BLACK); gfx_hline(cx - 5, cy - 4, 12, C_BLACK); }
        } else {
            for (int t = 0; t < 2; t++) { gfx_line(cx - 3 + t, cy - 3, cx + 4 + t, cy + 4, C_BLACK); gfx_line(cx - 3 + t, cy + 4, cx + 4 + t, cy - 3, C_BLACK); }
        }
    }
}

static void window_paint(window_t *w, rect_t d) {
    bool active = nwin && wins[nwin - 1] == w;
    frame_paint(w, active);
    if (w->flags & WF_FOLDED) return;
    rect_t c = wm_content(w);
    rect_t cc = rect_intersect(c, d);
    if (rect_empty(cc)) return;
    gfx_set_clip(cc);
    if (w->paint) w->paint(w, c);
    else gfx_fill(c.x, c.y, c.w, c.h, C_FACE);
    gfx_set_clip(d);
}

static void repaint(rect_t d) {
    gfx_set_clip(d);
    if (login_shown()) {
        login_paint();
        gfx_set_clip(R(0, 0, scr_w, scr_h));
        gfx_present(d);
        return;
    }
    wallpaper_draw(d);
    for (int i = 0; i < nobjs; i++)
        if (!rect_empty(rect_intersect(obj_rect(i), d))) draw_object(i);
    for (int i = 0; i < nwin; i++)
        if (!rect_empty(rect_intersect(wrect(wins[i]), d))) window_paint(wins[i], d);
    if (d.y < BAR_H) bar_paint();
    if (menu.open && !rect_empty(rect_intersect(menu.r, d))) menu_paint();
    if (toast_until) {
        rect_t t = toast_rect();
        if (!rect_empty(rect_intersect(t, d))) {
            gfx_fill(t.x, t.y, t.w, t.h, 0xFFFFE1);
            gfx_rect(t.x, t.y, t.w, t.h, C_BLACK);
            gfx_text_center(&font_ui, t.x, t.y + 7, t.w, toast_msg, C_BLACK);
        }
    }
    gfx_set_clip(R(0, 0, scr_w, scr_h));
    gfx_present(d);
}

static void flush(void) {
    while (ndirty) {
        rect_t d = dirty[--ndirty];
        repaint(d);
    }
}

window_t *wm_focused(void) { return nwin ? wins[nwin - 1] : NULL; }
int wm_window_count(void) { return nwin; }
window_t *wm_window(int i) { return i >= 0 && i < nwin ? wins[i] : NULL; }

void wm_focus(window_t *w) {
    int i;
    for (i = 0; i < nwin && wins[i] != w; i++) {}
    if (i == nwin) return;
    window_t *old = wm_focused();
    if (old == w) return;
    for (; i < nwin - 1; i++) wins[i] = wins[i + 1];
    wins[nwin - 1] = w;
    if (old) wm_invalidate_win(old);
    wm_invalidate_win(w);
}

static int cascade;
window_t *wm_open(const char *title, const icon_t *icon, int w, int h) {
    if (nwin >= MAXWIN) { wm_toast("Too many windows are open."); return NULL; }
    window_t *win = kcalloc(sizeof(window_t));
    strlcpy(win->title, title, sizeof win->title);
    win->icon = icon;
    w = MIN(w, scr_w - 20);
    h = MIN(h, scr_h - BAR_H - 20);
    win->w = w; win->h = h;
    win->x = 110 + cascade * 26;
    win->y = BAR_H + 20 + cascade * 26;
    if (win->x + w > scr_w - 8 || win->y + h > scr_h - 8) { cascade = 0; win->x = MAX(8, (scr_w - w) / 2); win->y = BAR_H + 12; }
    cascade = (cascade + 1) % 8;
    win->min_w = 180; win->min_h = 100;
    win->cursor = CUR_ARROW;
    window_t *old = wm_focused();
    wins[nwin++] = win;
    if (old) wm_invalidate_win(old);
    wm_invalidate_win(win);
    return win;
}

static void forget_pointer(window_t *w);
void wm_close(window_t *w) {
    int i;
    for (i = 0; i < nwin && wins[i] != w; i++) {}
    if (i == nwin) return;
    wm_invalidate_win(w);
    for (; i < nwin - 1; i++) wins[i] = wins[i + 1];
    nwin--;
    if (menu.open && menu.owner == w) menu_close();
    forget_pointer(w);
    if (w->busy) {
        w->closing = true;
        if (w->stop) w->stop(w);
    }
    else window_free(w);
    if (nwin) wm_invalidate_win(wins[nwin - 1]);
}

void wm_set_title(window_t *w, const char *t) {
    strlcpy(w->title, t, sizeof w->title);
    wm_invalidate(R(w->x, w->y, w->w, BORDER + TITLE_H));
}

static void toggle_fold(window_t *w) {
    wm_invalidate_win(w);
    if (w->flags & WF_FOLDED) { w->flags &= ~WF_FOLDED; w->h = w->rh; }
    else { w->flags |= WF_FOLDED; w->rh = w->h; w->h = 2 * BORDER + TITLE_H; }
    wm_invalidate_win(w);
}

static void toggle_max(window_t *w) {
    if (w->flags & WF_FIXED) return;
    if (w->flags & WF_FOLDED) toggle_fold(w);
    wm_invalidate_win(w);
    if (w->flags & WF_MAX) { w->flags &= ~WF_MAX; w->x = w->rx; w->y = w->ry; w->w = w->rw; w->h = w->rh; }
    else { w->flags |= WF_MAX; w->rx = w->x; w->ry = w->y; w->rw = w->w; w->rh = w->h; w->x = 0; w->y = BAR_H; w->w = scr_w; w->h = scr_h - BAR_H; }
    wm_invalidate_win(w);
    rect_t c = wm_content(w);
    send_mouse(w, EV_LEAVE, c.x, c.y, 0);
}

enum { M_OPEN_OBJ = 100, M_ARRANGE = 200, M_ADD, M_SOUNDS, M_TAKE_OFF, M_WINLIST, M_REST, M_LOCK, M_LEAVE, M_SHUTDOWN, M_RESTART, M_ABOUT, M_SETTINGS, M_NETWORK, M_DEVICES, M_INSTALL,
       M_RESTORE = 300, M_FOLD, M_MAX, M_CLOSE, M_WIN = 400 };

static void shutdown_dialog(bool restart);

static void shell_menu_cb(int id, void *ctx) {
    if (id >= M_OPEN_OBJ && id < M_OPEN_OBJ + nobjs) { open_object(id - M_OPEN_OBJ); return; }
    if (id >= M_WIN && id < M_WIN + MAXWIN) {
        window_t *w = listed[id - M_WIN];
        if (!wm_alive(w)) return;
        if (w->flags & WF_FOLDED) toggle_fold(w);
        wm_focus(w);
        return;
    }
    window_t *w = ctx;
    switch (id) {
    case M_ARRANGE: arrange_objects(); shortcuts_save(0); break;
    case M_ADD: app_store(); break;
    case M_SOUNDS: app_player(NULL); break;
    case M_TAKE_OFF: if (obj_sel >= O_COUNT) shortcut_remove(shortcuts[obj_sel - O_COUNT].target); break;
    case M_REST: wm_rest(); break;
    case M_LOCK: login_lock(); break;
    case M_LEAVE: login_leave(); break;
    case M_SHUTDOWN: shutdown_dialog(false); break;
    case M_RESTART: shutdown_dialog(true); break;
    case M_ABOUT: app_about(); break;
    case M_SETTINGS: app_settings(); break;
    case M_NETWORK: app_network(); break;
    case M_DEVICES: app_devices(); break;
    case M_INSTALL: app_installer(); break;
    case M_RESTORE: if (w->flags & WF_MAX) toggle_max(w); else if (w->flags & WF_FOLDED) toggle_fold(w); break;
    case M_FOLD: toggle_fold(w); break;
    case M_MAX: toggle_max(w); break;
    case M_CLOSE: ask_discard(w, wm_close); break;
    }
    if (id == M_WINLIST) {
        mitem_t it[MAXWIN + 2];
        int n = 0;
        if (!nwin) n = mi_add(it, n, "(no open windows)", NULL, -1, 0);
        for (int i = nwin - 1; i >= 0; i--) n = mi_add(it, n, wins[i]->title, wins[i]->icon, M_WIN + i, i == nwin - 1 ? MI_BOLD : 0);
        memcpy(listed, wins, sizeof listed);
        menu_open(NULL, bar_btn[B_WINLIST].x, BAR_H, it, n, shell_menu_cb, NULL);
    }
}

static void gamma_menu(int x, int y) {
    mitem_t it[28];
    int n = 0;
    static const int order[] = {O_BROWSER, O_APPS, O_DOCS, O_SYSTEM, O_NOTES, O_CONSOLE, O_CALC, O_PAINT, O_SETTINGS, O_GPLUS, O_GPROGS, O_GUIDE};
    for (int i = 0; i < ARRAY_LEN(order); i++) n = mi_add(it, n, objs[order[i]].label, objs[order[i]].ic16, M_OPEN_OBJ + order[i], 0);
    n = mi_add(it, n, "Network", &ic_browser_16, M_NETWORK, 0);
    n = mi_add(it, n, "Devices", &ic_system_16, M_DEVICES, 0);
    if (strcmp(GAMMA_CPU, "aarch64")) n = mi_add(it, n, "Install Gamma 2...", &ic_system_16, M_INSTALL, 0);
    n = mi_add(it, n, "", NULL, 0, MI_SEP);
    n = mi_add(it, n, "About Gamma 2", NULL, M_ABOUT, 0);
    n = mi_add(it, n, "", NULL, 0, MI_SEP);
    if (accounts_count()) {
        n = mi_add(it, n, "Lock", NULL, M_LOCK, 0);
        n = mi_add(it, n, "Log out...", NULL, M_LEAVE, 0);
    }
    n = mi_add(it, n, "Restart...", NULL, M_RESTART, 0);
    n = mi_add(it, n, "Rest", NULL, M_REST, 0);
    n = mi_add(it, n, "Shut down...", NULL, M_SHUTDOWN, MI_BOLD);
    menu_open(NULL, x, y, it, n, shell_menu_cb, NULL);
}

static void desktop_menu(int x, int y) {
    mitem_t it[12];
    int n = 0;
    n = mi_add(it, n, "Window list", NULL, M_WINLIST, 0);
    n = mi_add(it, n, "Arrange icons", NULL, M_ARRANGE, 0);
    n = mi_add(it, n, "Add an app icon...", &ic_apps_16, M_ADD, 0);
    n = mi_add(it, n, "Sounds", &ic_doc_16, M_SOUNDS, 0);
    n = mi_add(it, n, "Settings", &ic_settings_16, M_SETTINGS, 0);
    n = mi_add(it, n, "", NULL, 0, MI_SEP);
    n = mi_add(it, n, "Shut down...", NULL, M_SHUTDOWN, 0);
    menu_open(NULL, x, y, it, n, shell_menu_cb, NULL);
}

static void object_menu(int i, int x, int y) {
    mitem_t it[8];
    int n = 0;
    n = mi_add(it, n, "Open", NULL, M_OPEN_OBJ + i, MI_BOLD);
    if (i >= O_COUNT) n = mi_add(it, n, "Take off the desktop", NULL, M_TAKE_OFF, 0);
    n = mi_add(it, n, "", NULL, 0, MI_SEP);
    n = mi_add(it, n, "Arrange icons", NULL, M_ARRANGE, 0);
    menu_open(NULL, x, y, it, n, shell_menu_cb, NULL);
}

static void system_menu(window_t *w) {
    mitem_t it[10];
    int n = 0;
    n = mi_add(it, n, "Restore", NULL, M_RESTORE, 0);
    n = mi_add(it, n, (w->flags & WF_FOLDED) ? "Unfold" : "Fold", NULL, M_FOLD, 0);
    if (!(w->flags & WF_FIXED)) n = mi_add(it, n, (w->flags & WF_MAX) ? "Restore size" : "Maximize", NULL, M_MAX, 0);
    n = mi_add(it, n, "Close", NULL, M_CLOSE, MI_BOLD);
    n = mi_add(it, n, "", NULL, 0, MI_SEP);
    n = mi_add(it, n, "Window list", NULL, M_WINLIST, 0);
    rect_t s = sys_rect(w);
    menu_open(w, s.x, s.y + s.h, it, n, shell_menu_cb, w);
}

#define GOODBYE_MS 2500

static bool resting;
static u64 used_at;

void wm_rest(void) {
    login_lock();
    resting = true;
    flush();
    gfx_set_clip(R(0, 0, scr_w, scr_h));
    gfx_fill(0, 0, scr_w, scr_h, 0);
    gfx_set_cursor(-100, -100, CUR_NONE);
    gfx_present(R(0, 0, scr_w, scr_h));
}

static bool wake_up(void) {
    if (!resting) return false;
    resting = false;
    gfx_set_cursor(mx, my, CUR_ARROW);
    wm_invalidate(R(0, 0, scr_w, scr_h));
    return true;
}

static void say_goodbye(void) {
    flush();
    sounds_save();
    sound_stop();
    tune(TUNE_BYE);
    sound_finish(GOODBYE_MS);
    sound_stop();
    journal_save();
}
static void turn_off(window_t *none) { say_goodbye(); power_off(); }
static void turn_on_again(window_t *none) { say_goodbye(); power_reboot(); }

static void shutdown_dialog(bool restart) {
    bool kept = storage_ready();
    ask_first(&(question_t){
        .title = restart ? "Restart" : "Shut Down",
        .question = restart ? "Restart the computer?" : "Shut down the computer?",
        .line1 = kept ? "Your Documents are safe on the disk." : "No disk is in use: everything you saved",
        .line2 = kept ? "Work you have not saved will be lost." : "will be lost (see usedisk in the Terminal).",
        .yes = "OK", .then = restart ? turn_on_again : turn_off });
}

void wm_turn_off(void) { turn_off(NULL); }
void wm_restart(void) { turn_on_again(NULL); }
void wm_ask_power(void) { wake_up(); if (login_shown()) wm_turn_off(); else shutdown_dialog(false); }

void wm_leave(void) {
    proc_info_t p;
    if (menu.open) menu_close();
    services_stop();
    while (nwin) wm_close(wins[nwin - 1]);
    while (proc_info(0, &p)) proc_stop(p.pid);
    cookies_forget();
    sounds_forget();
    wifi_forget_all();
    nobjs = O_COUNT;
    obj_sel = -1;
    toast_until = 0;
}

void wm_enter(void) {
    nobjs = O_COUNT;
    shortcuts_load();
    wallpaper_init();
    sounds_load();
    tune(TUNE_HELLO);
    services_start();
    if (!nwin) app_browser("gamma:home");
    wm_invalidate(R(0, 0, scr_w, scr_h));
}

enum { D_NONE, D_MOVE, D_SIZE, D_CONTENT, D_OBJ, D_BTN, D_BAR };
static int drag, drag_dx, drag_dy, size_edges, drag_btn;
static window_t *drag_win;
static int obj_drag, obj_start_x, obj_start_y;
static bool obj_moved;

static void forget_pointer(window_t *w) {
    if (pressed_win == w) pressed_win = NULL;
    if (drag_win == w) drag_win = NULL;
    if (drag == D_BTN && !pressed_win) drag = D_NONE;
    if ((drag == D_MOVE || drag == D_SIZE || drag == D_CONTENT) && !drag_win) { drag = D_NONE; dnd.on = false; }
}
static u64 last_click_t;
static int last_click_x, last_click_y, last_click_b;
static int cur_shape = CUR_ARROW;

static window_t *win_at(int x, int y) {
    for (int i = nwin - 1; i >= 0; i--) if (rect_has(wrect(wins[i]), x, y)) return wins[i];
    return NULL;
}
static int obj_at(int x, int y) {
    for (int i = nobjs - 1; i >= 0; i--) {
        dobj_t *o = &objs[i];
        if (rect_has(R(o->x + (OBJ_W - 36) / 2, o->y, 36, 36), x, y)) return i;
        int tw = gfx_text_w(&font_ui, o->label);
        if (rect_has(R(o->x + (OBJ_W - tw) / 2 - 3, o->y + 36, tw + 6, 20), x, y)) return i;
    }
    return -1;
}
static int edges_at(window_t *w, int x, int y) {
    if (w->flags & (WF_FIXED | WF_FOLDED | WF_MAX)) return 0;
    int e = 0;
    if (x < w->x + BORDER) e |= 1;
    if (x >= w->x + w->w - BORDER - (y >= w->y + w->h - 14 ? 10 : 0)) e |= 2;
    if (y >= w->y + w->h - BORDER - (x >= w->x + w->w - 14 ? 10 : 0)) e |= 8;
    if (y < w->y + 3) e |= 4;
    return e;
}

static void set_cursor(int s) {
    if (dnd.on) s = CUR_MOVE;
    if (s != cur_shape) { cur_shape = s; gfx_set_cursor(mx, my, s); }
}

static void select_obj(int i) {
    if (obj_sel == i) return;
    if (obj_sel >= 0) wm_invalidate(obj_rect(obj_sel));
    obj_sel = i;
    if (i >= 0) wm_invalidate(obj_rect(i));
}

static void bar_click(int b, int btn) {
    if (b == B_MENU) gamma_menu(bar_btn[B_MENU].x, BAR_H);
    else if (b == B_WINLIST) shell_menu_cb(M_WINLIST, NULL);
    else if (b >= B_TRAY0 && b <= B_TRAY0 + 4) open_object(trays[tray][b - B_TRAY0]);
    else if (b == B_TRAYSW) { tray ^= 1; wm_invalidate(R(0, 0, scr_w, BAR_H)); }
    else if (b == B_POWER) shutdown_dialog(false);
    else if (b == B_NET) app_network();
    (void)btn;
}

void wm_mouse(int dx, int dy, int buttons, int wheel) {
    int moves[] = {dx, dy, buttons, wheel};
    rng_mix(moves, sizeof moves);
    used_at = now_ms();
    if (wake_up()) return;
    int ox = mx, oy = my;
    mx = CLAMP(mx + dx, 0, scr_w - 1);
    my = CLAMP(my + dy, 0, scr_h - 1);
    int pressed = buttons & ~mbtn, released = mbtn & ~buttons;
    mbtn = buttons;
    bool moved = mx != ox || my != oy;
    if (moved) gfx_move_cursor(mx, my);
    if (login_shown()) { login_mouse(mx, my, pressed, released); return; }

    if (wheel) {
        window_t *w = win_at(mx, my);
        if (w && !(w->flags & WF_FOLDED)) send_mouse(w, EV_WHEEL, mx, my, wheel);
    }

    if (menu.open) {
        int h = menu_hit(mx, my);
        if (h != menu.hover) { menu.hover = h; wm_invalidate(menu.r); }
        if (pressed) {
            if (rect_has(menu.r, mx, my)) { if (h >= 0) menu_choose(h); }
            else {
                menu_close();
                if (rect_has(bar_btn[B_MENU], mx, my) || rect_has(bar_btn[B_WINLIST], mx, my)) return;
                goto press;
            }
        } else if (released && h >= 0 && rect_has(menu.r, mx, my) && drag == D_BAR) {
            menu_choose(h);
        }
        if (released) drag = D_NONE;
        return;
    }

    if (drag != D_NONE) {
        if (moved) {
            switch (drag) {
            case D_MOVE: {
                window_t *w = drag_win;
                int nx = mx - drag_dx, ny = MAX(BAR_H - TITLE_H, my - drag_dy);
                if (nx != w->x || ny != w->y) { wm_invalidate_win(w); w->x = nx; w->y = ny; wm_invalidate_win(w); }
                break;
            }
            case D_SIZE: {
                window_t *w = drag_win;
                wm_invalidate_win(w);
                if (size_edges & 2) w->w = MAX(w->min_w, mx - w->x + drag_dx);
                if (size_edges & 8) w->h = MAX(w->min_h, my - w->y + drag_dy);
                if (size_edges & 1) { int r = w->x + w->w; int nx = MIN(mx - drag_dx, r - w->min_w); w->w = r - nx; w->x = nx; }
                if (size_edges & 4) { int b = w->y + w->h; int ny = CLAMP(my - drag_dy, BAR_H, b - w->min_h); w->h = b - ny; w->y = ny; }
                wm_invalidate_win(w);
                break;
            }
            case D_CONTENT: send_mouse(drag_win, EV_DRAG, mx, my, drag_btn); break;
            case D_OBJ: {
                if (!obj_moved && (mx - obj_start_x) * (mx - obj_start_x) + (my - obj_start_y) * (my - obj_start_y) > 25) obj_moved = true;
                if (obj_moved) {
                    dobj_t *o = &objs[obj_drag];
                    wm_invalidate(obj_rect(obj_drag));
                    o->x = CLAMP(mx - drag_dx, 0, scr_w - OBJ_W);
                    o->y = CLAMP(my - drag_dy, BAR_H, scr_h - OBJ_H);
                    wm_invalidate(obj_rect(obj_drag));
                }
                break;
            }
            case D_BTN: wm_invalidate(R(pressed_win->x, pressed_win->y, pressed_win->w, BORDER + TITLE_H)); break;
            }
        }
        if (drag != D_NONE && (released & drag_btn)) {
            int d = drag;
            drag = D_NONE;
            if (d == D_CONTENT) {
                window_t *w = drag_win;
                if (dnd.on) {
                    dnd.on = false;
                    if (!win_at(mx, my) && my >= BAR_H) {
                        if (obj_at(mx, my) == O_SHREDDER) app_shredder_drop(dnd.path);
                        else shortcut_drop(dnd.path);
                    }
                    set_cursor(CUR_ARROW);
                }
                if (wm_alive(w)) send_mouse(w, EV_UP, mx, my, drag_btn);
            } else if (d == D_OBJ && obj_moved && obj_drag >= O_COUNT) {
                if (rect_has(obj_rect(O_SHREDDER), mx, my)) shortcut_remove(shortcuts[obj_drag - O_COUNT].target);
                else shortcuts_save(obj_drag - O_COUNT);
            } else if (d == D_BTN) {
                window_t *w = pressed_win;
                int k = pressed_btn;
                pressed_win = NULL;
                pressed_btn = -1;
                wm_invalidate(R(w->x, w->y, w->w, BORDER + TITLE_H));
                if (rect_has(btn_rect(w, k), mx, my)) {
                    if (k == 0) toggle_fold(w);
                    else if (k == 1) toggle_max(w);
                    else ask_discard(w, wm_close);
                }
            } else if (d == D_BAR) {
                int b = bar_pressed;
                bar_pressed = -1;
                wm_invalidate(R(0, 0, scr_w, BAR_H));
                if (b >= 0 && rect_has(bar_btn[b], mx, my) && b != B_MENU && b != B_WINLIST) bar_click(b, 1);
            }
        }
        return;
    }

    if (!pressed) {
        int shape = CUR_ARROW;
        window_t *w = win_at(mx, my);
        if (w) {
            int e = edges_at(w, mx, my);
            rect_t c = wm_content(w);
            if (e) shape = CUR_SIZE;
            else if (rect_has(c, mx, my) && !(w->flags & WF_FOLDED)) {
                if (moved) send_mouse(w, EV_MOVE, mx, my, 0);
                if (wm_alive(w)) shape = w->cursor;
            }
        }
        set_cursor(shape);
        return;
    }

press:;
    int b = (pressed & 1) ? 1 : (pressed & 2) ? 2 : 4;
    u64 t = now_ms();
    bool dbl = b == last_click_b && t - last_click_t < 450 && ABS_DIFF_OK(mx, last_click_x) && ABS_DIFF_OK(my, last_click_y);
    last_click_t = dbl ? 0 : t;
    last_click_x = mx; last_click_y = my; last_click_b = b;

    if (my < BAR_H) {
        for (int i = 0; i < B_COUNT; i++) {
            if (i == B_CLOCK || i == B_CPU || i == B_BATTERY) continue;
            if (rect_has(bar_btn[i], mx, my)) {
                bar_pressed = i;
                drag = D_BAR;
                drag_btn = b;
                wm_invalidate(R(0, 0, scr_w, BAR_H));
                if (i == B_MENU || i == B_WINLIST) bar_click(i, b);
                return;
            }
        }
        return;
    }

    window_t *w = win_at(mx, my);
    if (w) {
        select_obj(-1);
        wm_focus(w);
        rect_t c = wm_content(w);
        int e = edges_at(w, mx, my);
        if (e && b == 1) {
            drag = D_SIZE; drag_win = w; size_edges = e; drag_btn = b;
            drag_dx = (e & 2) ? w->x + w->w - mx : mx - w->x;
            drag_dy = (e & 8) ? w->y + w->h - my : my - w->y;
            return;
        }
        if (rect_has(sys_rect(w), mx, my)) {
            if (dbl) ask_discard(w, wm_close); else system_menu(w);
            return;
        }
        for (int k = 0; k < 3; k++) {
            if (rect_has(btn_rect(w, k), mx, my) && b == 1) {
                pressed_win = w; pressed_btn = k; drag = D_BTN; drag_btn = b;
                wm_invalidate(R(w->x, w->y, w->w, BORDER + TITLE_H));
                return;
            }
        }
        if (my < w->y + BORDER + TITLE_H) {
            if (b == 2) { system_menu(w); return; }
            if (dbl) { toggle_max(w); return; }
            if (!(w->flags & WF_MAX)) { drag = D_MOVE; drag_win = w; drag_dx = mx - w->x; drag_dy = my - w->y; drag_btn = b; }
            return;
        }
        if (rect_has(c, mx, my) && !(w->flags & WF_FOLDED)) {
            drag = D_CONTENT; drag_win = w; drag_btn = b;
            send_mouse(w, dbl ? EV_DBL : EV_DOWN, mx, my, b);
        }
        return;
    }

    int o = obj_at(mx, my);
    if (o >= 0) {
        select_obj(o);
        if (b == 2) { object_menu(o, mx, my); return; }
        if (dbl && b == 1) { open_object(o); return; }
        if (b == 1) {
            drag = D_OBJ; obj_drag = o; drag_btn = b; obj_moved = false;
            obj_start_x = mx; obj_start_y = my;
            drag_dx = mx - objs[o].x; drag_dy = my - objs[o].y;
        }
        return;
    }
    select_obj(-1);
    if (b == 2) desktop_menu(mx, my);
    else if (b == 4) shell_menu_cb(M_WINLIST, NULL);
}

void wm_key(key_t k) {
    rng_mix(&k, sizeof k);
    used_at = now_ms();
    if (wake_up()) return;
    if (login_shown()) { login_key(k); return; }
    if (menu.open) {
        int step = 0;
        if (k.key == K_ESC) { menu_close(); return; }
        if (k.key == K_DOWN) step = 1;
        if (k.key == K_UP) step = -1;
        if (step) {
            int h = menu.hover;
            for (int i = 0; i < menu.n; i++) {
                h = (h + step + menu.n) % menu.n;
                if (!(menu.it[h].flags & MI_SEP) && menu.it[h].id >= 0) break;
            }
            menu.hover = h;
            wm_invalidate(menu.r);
            return;
        }
        if (k.key == K_ENTER && menu.hover >= 0) { menu_choose(menu.hover); return; }
        return;
    }
    if ((k.key == K_ESC && (k.mods & MOD_CTRL)) || (k.key == K_GAMMA && (k.mods & MOD_CTRL))) { shell_menu_cb(M_WINLIST, NULL); if (menu.n) { menu.hover = 0; } return; }
    if (k.key == K_GAMMA) { gamma_menu(bar_btn[B_MENU].x, BAR_H); return; }
    if (k.key == K_TAB && (k.mods & MOD_ALT)) {
        if (nwin > 1) wm_focus(wins[0]);
        return;
    }
    if (k.key == K_F4 && (k.mods & MOD_ALT)) { if (nwin) ask_discard(wins[nwin - 1], wm_close); return; }
    window_t *w = wm_focused();
    if (w && w->key) { window_enter(w); w->key(w, k); window_leave(w); return; }
    if (!w && obj_sel >= 0 && k.key == K_ENTER) open_object(obj_sel);
}

static void update_clock(void) {
    datetime_t dt;
    rtc_read(&dt);
    static const char *days[] = {"Sun", "Mon", "Tue", "Wed", "Thu", "Fri", "Sat"};
    static const char *mons[] = {"Jan", "Feb", "Mar", "Apr", "May", "Jun", "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"};
    static const int tt[] = {0, 3, 2, 5, 0, 3, 5, 1, 4, 6, 2, 4};
    int y = dt.year - (dt.month < 3);
    int dow = (y + y / 4 - y / 100 + y / 400 + tt[(dt.month + 11) % 12] + dt.day) % 7;
    int h12 = dt.hour % 12 ? dt.hour % 12 : 12;
    char buf[40];
    if (clock_seconds)
        snprintf(buf, sizeof buf, "%s %d %s   %d:%02d:%02d %s", days[dow], dt.day, mons[CLAMP(dt.month - 1, 0, 11)], h12, dt.min, dt.sec, dt.hour < 12 ? "AM" : "PM");
    else
        snprintf(buf, sizeof buf, "%s %d %s   %d:%02d %s", days[dow], dt.day, mons[CLAMP(dt.month - 1, 0, 11)], h12, dt.min, dt.hour < 12 ? "AM" : "PM");
    if (strcmp(buf, clock_text)) { strlcpy(clock_text, buf, sizeof clock_text); wm_invalidate(bar_btn[B_CLOCK]); }
}

static void update_net(void) {
    static netlook_t shown;
    netlook_t now = net_look();
    if (now.kind == shown.kind && now.bars == shown.bars && now.ready == shown.ready) return;
    shown = now;
    wm_invalidate(bar_btn[B_NET]);
}

static void update_battery(void) {
    static battery_t shown;
    if (!memcmp(&shown, battery_now(), sizeof shown)) return;
    shown = *battery_now();
    bar_layout();
    wm_invalidate(R(0, 0, scr_w, BAR_H));
}

void wm_init(void) {
    mx = scr_w / 2;
    my = scr_h / 2;
    bar_layout();
    arrange_objects();
    shortcuts_load();
    update_clock();
    wm_invalidate(R(0, 0, scr_w, scr_h));
    gfx_set_cursor(mx, my, CUR_ARROW);
}

bool wm_alive(window_t *w) {
    for (int i = 0; i < nwin; i++) if (wins[i] == w) return true;
    return false;
}

static window_t *close_queue[8];
static int nclose;
void wm_close_later(window_t *w) {
    for (int i = 0; i < nclose; i++) if (close_queue[i] == w) return;
    if (nclose < 8) close_queue[nclose++] = w;
}
int wm_mouse_x(void) { return mx; }
int wm_mouse_y(void) { return my; }

void wm_pump(bool may_sleep) {
    static u64 last_blink, last_clock, last_cpu, busy_tsc, idle_tsc;
    if (!last_cpu) last_cpu = now_ms();
    u64 t0 = rdtsc();
    while (nclose) {
        window_t *w = close_queue[--nclose];
        if (wm_alive(w)) wm_close(w);
    }
    input_poll();
    usb_poll();
    acpi_poll();
    sound_poll();
    sounds_tick();
    if (resting) { if (may_sleep) cpu_idle(); return; }
    net_poll();
    u64 t = now_ms();
    if (t - last_blink >= 530) {
        last_blink = t;
        caret_visible = !caret_visible;
        window_t *w = wm_focused();
        if (w && w->tick) { window_enter(w); w->tick(w, t); window_leave(w); }
    }
    window_t *snap[MAXWIN];
    int ns = nwin;
    memcpy(snap, wins, sizeof(window_t *) * ns);
    for (int i = 0; i < ns; i++) {
        window_t *w = snap[i];
        if (!wm_alive(w) || !w->timer_ms || !w->timer || t < w->timer_next) continue;
        w->timer_next = t + w->timer_ms;
        window_enter(w);
        w->timer(w);
        window_leave(w);
    }
    login_idle(t > used_at ? t - used_at : 0);
    if (t - last_clock >= 250) { last_clock = t; update_clock(); update_battery(); update_net(); }
    if (toast_until && t > toast_until) { wm_invalidate(toast_rect()); toast_until = 0; }
    flush();
    proc_turn();
    services_tick();
    journal_tick();
    u64 t1 = rdtsc();
    busy_tsc += t1 - t0;
    if (may_sleep && !proc_busy()) cpu_idle();
    idle_tsc += rdtsc() - t1;
    if (t - last_cpu >= 500) {
        last_cpu = t;
        u64 total = busy_tsc + idle_tsc;
        int pct = total ? (int)(busy_tsc * 100 / total) : 0;
        memmove(cpu_hist, cpu_hist + 1, 19);
        cpu_hist[19] = CLAMP(pct, 1, 100);
        busy_tsc = idle_tsc = 0;
        wm_invalidate(bar_btn[B_CPU]);
    }
}

void wm_run(void) {
    for (;;) { wm_pump(true); clock_tick(); }
}
