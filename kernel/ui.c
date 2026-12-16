#include "gamma.h"

void ui_button(rect_t r, const char *label, bool pressed, bool enabled) {
    gfx_fill(r.x, r.y, r.w, r.h, C_FACE);
    if (pressed) gfx_bevel_pressed(r.x, r.y, r.w, r.h);
    else gfx_bevel_out(r.x, r.y, r.w, r.h);
    int o = pressed ? 1 : 0;
    int ty = r.y + (r.h - font_ui.height) / 2 + o;
    int tx = r.x + (r.w - gfx_text_w(&font_ui, label)) / 2 + o;
    if (!enabled) gfx_text(&font_ui, tx + 1, ty + 1, label, C_WHITE);
    gfx_text(&font_ui, tx, ty, label, enabled ? C_BLACK : C_SHADOW);
}

void ui_field(rect_t r) {
    gfx_fill(r.x + 2, r.y + 2, r.w - 3, r.h - 3, C_WHITE);
    gfx_bevel_in(r.x, r.y, r.w, r.h);
}

void ui_arrow(int cx, int cy, int dir, u32 c) {
    for (int i = 0; i < 4; i++) {
        switch (dir) {
        case 0: gfx_hline(cx - i, cy - 2 + i, 2 * i + 1, c); break;
        case 1: gfx_hline(cx - (3 - i), cy - 1 + i, 2 * (3 - i) + 1, c); break;
        case 2: gfx_vline(cx - 2 + i, cy - i, 2 * i + 1, c); break;
        case 3: gfx_vline(cx - 1 + i, cy - (3 - i), 2 * (3 - i) + 1, c); break;
        }
    }
}

static void thumb_geom(rect_t r, int total, int visible, int pos, int *ty, int *th) {
    int track = r.h - 2 * r.w;
    if (total <= visible || track < 8) { *ty = r.y + r.w; *th = track; return; }
    int h = MAX(16, track * visible / total);
    int maxpos = total - visible;
    *th = h;
    *ty = r.y + r.w + (int)((i64)(track - h) * CLAMP(pos, 0, maxpos) / maxpos);
}

void ui_scrollbar(rect_t r, int total, int visible, int pos) {
    gfx_fill(r.x, r.y, r.w, r.h, 0xE4E4E4);
    rect_t up = R(r.x, r.y, r.w, r.w), dn = R(r.x, r.y + r.h - r.w, r.w, r.w);
    gfx_fill(up.x, up.y, up.w, up.h, C_FACE); gfx_bevel_out(up.x, up.y, up.w, up.h);
    gfx_fill(dn.x, dn.y, dn.w, dn.h, C_FACE); gfx_bevel_out(dn.x, dn.y, dn.w, dn.h);
    ui_arrow(up.x + up.w / 2 - 1, up.y + up.h / 2, 0, total > visible ? C_BLACK : C_SHADOW);
    ui_arrow(dn.x + dn.w / 2 - 1, dn.y + dn.h / 2 - 2, 1, total > visible ? C_BLACK : C_SHADOW);
    if (total > visible) {
        int ty, th;
        thumb_geom(r, total, visible, pos, &ty, &th);
        gfx_fill(r.x, ty, r.w, th, C_FACE);
        gfx_bevel_out(r.x, ty, r.w, th);
    }
}

int ui_scroll_hit(rect_t r, int total, int visible, int pos, int y, int *drag_off) {
    if (y < r.y + r.w) return 1;
    if (y >= r.y + r.h - r.w) return 2;
    if (total <= visible) return 0;
    int ty, th;
    thumb_geom(r, total, visible, pos, &ty, &th);
    if (y < ty) return 3;
    if (y >= ty + th) return 4;
    *drag_off = y - ty;
    return 5;
}

int ui_scroll_from_thumb(rect_t r, int total, int visible, int y, int drag_off) {
    int track = r.h - 2 * r.w;
    int h = MAX(16, track * visible / MAX(total, 1));
    if (track - h <= 0) return 0;
    int p = (int)((i64)(y - drag_off - (r.y + r.w)) * (total - visible) / (track - h));
    return CLAMP(p, 0, MAX(0, total - visible));
}

void ui_check(rect_t r, const char *label, bool on) {
    int bx = r.x, by = r.y + (r.h - 13) / 2;
    gfx_fill(bx + 2, by + 2, 10, 10, C_WHITE);
    gfx_bevel_in(bx, by, 13, 13);
    if (on) {
        for (int i = 0; i < 3; i++) {
            gfx_line(bx + 3, by + 5 + i, bx + 5, by + 7 + i, C_BLACK);
            gfx_line(bx + 5, by + 7 + i, bx + 9, by + 3 + i, C_BLACK);
        }
    }
    gfx_text(&font_ui, bx + 20, r.y + (r.h - font_ui.height) / 2, label, C_BLACK);
}

void le_set(lineedit_t *e, const char *s) {
    strlcpy(e->buf, s, sizeof e->buf);
    e->len = strlen(e->buf);
    e->cur = e->len;
    e->scroll = 0;
    e->sel_all = 0;
}

bool le_key(lineedit_t *e, key_t k) {
    int c = k.key;
    if (e->sel_all && (c >= 32 && c < 127)) { e->len = e->cur = 0; e->buf[0] = 0; }
    if (e->sel_all && (c == K_BACKSPACE || c == K_DELETE)) { e->len = e->cur = 0; e->buf[0] = 0; e->sel_all = 0; return true; }
    e->sel_all = 0;
    if ((k.mods & MOD_CTRL) && (c == 'a' || c == 'A')) { e->sel_all = 1; e->cur = e->len; return true; }
    switch (c) {
    case K_LEFT: if (e->cur > 0) e->cur -= utf8_prev_len(e->buf, e->buf + e->cur); return true;
    case K_RIGHT: if (e->cur < e->len) { const char *p = e->buf + e->cur; utf8_next(&p); e->cur = p - e->buf; } return true;
    case K_HOME: e->cur = 0; return true;
    case K_END: e->cur = e->len; return true;
    case K_BACKSPACE:
        if (e->cur > 0) {
            int n = utf8_prev_len(e->buf, e->buf + e->cur);
            memmove(e->buf + e->cur - n, e->buf + e->cur, e->len - e->cur + 1);
            e->cur -= n; e->len -= n;
        }
        return true;
    case K_DELETE:
        if (e->cur < e->len) {
            const char *p = e->buf + e->cur; utf8_next(&p);
            int n = p - (e->buf + e->cur);
            memmove(e->buf + e->cur, e->buf + e->cur + n, e->len - e->cur - n + 1);
            e->len -= n;
        }
        return true;
    }
    if (c >= 32 && c < 127 && !(k.mods & (MOD_CTRL | MOD_ALT)) && e->len < (int)sizeof e->buf - 2) {
        memmove(e->buf + e->cur + 1, e->buf + e->cur, e->len - e->cur + 1);
        e->buf[e->cur++] = c;
        e->len++;
        return true;
    }
    return false;
}

void le_draw(lineedit_t *e, rect_t r, const font_t *f, bool focus, bool caret_on) {
    ui_field(r);
    rect_t old = gfx_get_clip();
    rect_t in = R(r.x + 3, r.y + 2, r.w - 6, r.h - 4);
    gfx_set_clip(rect_intersect(old, in));
    int cx = gfx_text_wn(f, e->buf, e->cur);
    if (cx - e->scroll > in.w - 2) e->scroll = cx - in.w + 2;
    if (cx - e->scroll < 0) e->scroll = cx;
    int ty = r.y + (r.h - f->height) / 2;
    if (e->sel_all && focus && e->len) {
        int w = gfx_text_w(f, e->buf);
        gfx_fill(in.x - e->scroll, ty, w, f->height, C_SEL);
        gfx_text(f, in.x - e->scroll, ty, e->buf, C_WHITE);
    } else {
        gfx_text(f, in.x - e->scroll, ty, e->buf, C_BLACK);
    }
    if (focus && caret_on && !e->sel_all) gfx_vline(in.x + cx - e->scroll, ty, f->height, C_BLACK);
    gfx_set_clip(old);
}

void le_click(lineedit_t *e, rect_t r, const font_t *f, int x) {
    e->sel_all = 0;
    int target = x - (r.x + 3) + e->scroll;
    int pos = 0, w = 0;
    const char *p = e->buf;
    while (*p) {
        const char *q = p;
        int a = font_glyph(f, utf8_next(&q))->adv;
        if (w + a / 2 > target) break;
        w += a;
        p = q;
    }
    pos = p - e->buf;
    e->cur = pos;
}
