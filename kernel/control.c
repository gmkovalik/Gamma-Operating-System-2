#include "web.h"

#define VALUE_LIMIT 65536
#define LINE_GAP 2

const char *control_kind(const dnode_t *n) {
    const char *t = attr_get(n, "type");
    return n->tag == TAG_input ? t && *t ? t : "text" : n->tag == TAG_textarea ? "textarea" : n->tag == TAG_select ? "select-one" : "submit";
}

static bool kind_is(const dnode_t *n, const char *kind) { return n->tag == TAG_input && !strcasecmp(control_kind(n), kind); }
static bool tick_box(const dnode_t *n) { return kind_is(n, "checkbox") || kind_is(n, "radio"); }
static bool push_button(const dnode_t *n) { return kind_is(n, "submit") || kind_is(n, "button") || kind_is(n, "reset") || kind_is(n, "file"); }

bool control_is(const dnode_t *n) {
    return n->type == NODE_ELEMENT && (n->tag == TAG_select || n->tag == TAG_textarea || n->tag == TAG_input);
}

bool control_text(const dnode_t *n) {
    if (n->tag == TAG_textarea) return true;
    return n->tag == TAG_input && !tick_box(n) && !push_button(n) && !kind_is(n, "hidden") && !kind_is(n, "image") && !kind_is(n, "range") && !kind_is(n, "color");
}

dnode_t *select_option(dnode_t *n, int index, int *count) {
    dnode_t *found = NULL;
    int i = 0;
    for (dnode_t *k = node_after(n, n); k; k = node_after(k, n))
        if (k->tag == TAG_option) { if (i == index) found = k; i++; }
    if (count) *count = i;
    return found;
}

int select_choice(dnode_t *n) {
    int i = 0, picked = 0;
    if (n->choice >= 0) return n->choice;
    for (dnode_t *k = node_after(n, n); k; k = node_after(k, n))
        if (k->tag == TAG_option) { if (attr_get(k, "selected")) picked = i; i++; }
    return picked;
}

static void own_value(dnode_t *n, const char *v) {
    char *fresh = strdup(v);
    kfree(n->value);
    n->value = fresh;
    n->caret = MIN(n->caret, (int)strlen(fresh));
}

const char *control_value(dnode_t *n) {
    if (n->tag == TAG_select) {
        dnode_t *o = select_option(n, select_choice(n), NULL);
        return o ? control_value(o) : "";
    }
    if (n->tag == TAG_option || n->tag == TAG_textarea) {
        const char *v = n->tag == TAG_option ? attr_get(n, "value") : NULL;
        if (v) return v;
        if (n->changed_value && n->value) return n->value;
        textbuf_t b = {0};
        node_text(n, &b);
        char *text = tb_take(&b);
        if (!n->value || strcmp(n->value, text)) own_value(n, text);
        kfree(text);
        return n->value;
    }
    if (n->changed_value && n->value) return n->value;
    const char *v = attr_get(n, "value");
    return v ? v : tick_box(n) ? "on" : "";
}

void control_set(dnode_t *n, const char *value) {
    if (n->tag == TAG_select) {
        int count, i;
        select_option(n, 0, &count);
        for (i = 0; i < count; i++) if (!strcmp(control_value(select_option(n, i, NULL)), value)) { n->choice = i; break; }
    }
    else if (control_text(n) || kind_is(n, "range")) {
        own_value(n, value);
        n->changed_value = true;
        n->caret = strlen(value);
    }
    else attr_set(n, "value", value);
    n->doc->dirty |= DIRTY_LAYOUT;
}

bool control_checked(const dnode_t *n) { return n->checked != (attr_get(n, "checked") != NULL); }

static const char *shown(dnode_t *n, char *buf, int size) {
    if (kind_is(n, "password")) {
        int count = 0;
        for (const char *v = control_value(n); *v; utf8_next(&v)) count++;
        count = MIN(count, size - 1);
        memset(buf, '*', count);
        buf[count] = 0;
        return buf;
    }
    if (n->tag == TAG_select) {
        dnode_t *o = select_option(n, select_choice(n), NULL);
        textbuf_t b = {0};
        if (o) node_text(o, &b);
        const char *label = o ? attr_get(o, "label") : NULL, *s = label ? label : b.s ? b.s : "";
        while (isspace(*s)) s++;
        strlcpy(buf, s, size);
        for (int k = strlen(buf); k && isspace(buf[k - 1]); k--) buf[k - 1] = 0;
        kfree(b.s);
        return buf;
    }
    if (push_button(n)) {
        const char *v = attr_get(n, "value");
        return v ? v : kind_is(n, "submit") ? "Submit" : kind_is(n, "reset") ? "Reset" : kind_is(n, "file") ? "Choose file" : "";
    }
    return control_value(n);
}

static int number(const dnode_t *n, const char *name, int none, int most) {
    const char *v = attr_get(n, name);
    return v && isdigit(*v) ? (int)CLAMP(atoi64(v), 1, most) : none;
}

void control_size(dnode_t *n, int *w, int *h) {
    const font_t *f = web_font(n->style);
    char buf[256];
    *h = f->height;
    if (tick_box(n)) *w = *h = 13;
    else if (kind_is(n, "range")) { *w = 129; *h = 18; }
    else if (kind_is(n, "color")) { *w = 40; *h = 18; }
    else if (kind_is(n, "image")) {
        picture_t *p = n->picture;
        *w = p && p->pixels ? p->w : 60;
        *h = p && p->pixels ? p->h : 20;
    }
    else if (push_button(n)) *w = gfx_text_w(f, shown(n, buf, sizeof buf)) + 8;
    else if (n->tag == TAG_select) {
        int widest = 20;
        for (dnode_t *k = node_after(n, n); k; k = node_after(k, n)) {
            if (k->tag != TAG_option) continue;
            textbuf_t b = {0};
            node_text(k, &b);
            const char *s = b.s ? b.s : "";
            while (isspace(*s)) s++;
            widest = MAX(widest, gfx_text_w(f, s));
            kfree(b.s);
        }
        *w = MIN(widest, 400) + 22;
    }
    else if (n->tag == TAG_textarea) {
        *w = number(n, "cols", 20, 300) * (font_glyph(f, 'n')->adv) + 4;
        *h = number(n, "rows", 2, 200) * f->height;
    }
    else *w = number(n, "size", 20, 300) * font_glyph(f, 'n')->adv;
}

static int letter(const char *s) {
    const char *p = s;
    if (*s) utf8_next(&p);
    return (int)(p - s);
}

static int line_start(const char *v, int at) {
    while (at > 0 && v[at - 1] != '\n') at--;
    return at;
}

static int row_end(const font_t *f, const char *v, int from, int width) {
    int i = from, space = -1, w = 0;
    while (v[i] && v[i] != '\n') {
        const char *p = v + i;
        w += font_glyph(f, utf8_next(&p))->adv;
        if (w > width && i > from) return space > from ? space + 1 : i;
        if (v[i] == ' ') space = i;
        i = (int)(p - v);
    }
    return i;
}

static int next_row(const char *v, int end) { return v[end] == '\n' ? end + 1 : end; }

static void paint_lines(dnode_t *n, rect_t r, const font_t *f, u32 color, bool focused) {
    const char *v = control_value(n);
    int rows = MAX(r.h / f->height, 1), caret_row = 0, row = 0;
    for (int at = 0;;) {
        int end = row_end(f, v, at, r.w - LINE_GAP);
        if (n->caret >= at && (n->caret <= end)) caret_row = row;
        if (!v[end]) break;
        at = next_row(v, end);
        row++;
    }
    int top = focused ? MAX(0, caret_row - rows + 1) : 0;
    row = 0;
    for (int at = 0;; row++) {
        int end = row_end(f, v, at, r.w - LINE_GAP), y = r.y + (row - top) * f->height;
        if (row >= top && row < top + rows) {
            gfx_text_n(f, r.x, y, v + at, end - at, color);
            if (focused && caret_visible && row == caret_row) gfx_vline(r.x + gfx_text_wn(f, v + at, n->caret - at), y + 1, f->height - 2, color);
        }
        if (!v[end]) return;
        at = next_row(v, end);
    }
}

static void paint_tick(dnode_t *n, rect_t r) {
    bool on = control_checked(n);
    if (kind_is(n, "radio")) {
        int cx = r.x + r.w / 2, cy = r.y + r.h / 2, k = MIN(r.w, r.h) / 2;
        gfx_disc_aa(cx, cy, k, C_WHITE);
        gfx_ring(cx, cy, k, 1, C_SHADOW);
        if (on) gfx_disc_aa(cx, cy, k / 2, C_LOGO);
        return;
    }
    gfx_fill(r.x, r.y, r.w, r.h, C_WHITE);
    gfx_rect(r.x, r.y, r.w, r.h, C_SHADOW);
    if (!on) return;
    for (int i = 0; i < 2; i++) {
        gfx_line(r.x + 3, r.y + r.h / 2 + i, r.x + r.w / 2 - 1, r.y + r.h - 5 + i, C_LOGO);
        gfx_line(r.x + r.w / 2 - 1, r.y + r.h - 5 + i, r.x + r.w - 4, r.y + 2 + i, C_LOGO);
    }
}

static void range_of(dnode_t *n, int *lo, int *hi, int *v) {
    const char *a = attr_get(n, "min"), *b = attr_get(n, "max"), *c = control_value(n);
    *lo = a ? (int)CLAMP(atoi64(a), -1000000, 1000000) : 0;
    *hi = b ? (int)CLAMP(atoi64(b), -1000000, 1000000) : 100;
    if (*hi <= *lo) *hi = *lo + 1;
    *v = *c ? CLAMP((int)CLAMP(atoi64(c), -1000000, 1000000), *lo, *hi) : (*lo + *hi) / 2;
}

void control_paint(dnode_t *n, rect_t r, bool focused) {
    const style_t *s = n->style;
    const font_t *f = web_font(s);
    u32 color = attr_get(n, "disabled") ? C_SHADOW : s->color & 0xFFFFFF;
    char buf[512];
    if (tick_box(n)) {
        paint_tick(n, r);
        if (focused) gfx_rect(r.x - 2, r.y - 2, r.w + 4, r.h + 4, C_LOGO);
        return;
    }
    if (kind_is(n, "range")) {
        int lo, hi, v;
        range_of(n, &lo, &hi, &v);
        gfx_bevel_thin_in(r.x, r.y + r.h / 2 - 2, r.w, 4);
        int x = r.x + (int)((i64)(v - lo) * (r.w - 10) / (hi - lo));
        gfx_fill(x, r.y, 10, r.h, C_FACE);
        gfx_bevel_out(x, r.y, 10, r.h);
        return;
    }
    if (kind_is(n, "color")) {
        u32 c = 0xFF000000;
        css_color(control_value(n), &c);
        gfx_fill(r.x, r.y, r.w, r.h, c & 0xFFFFFF);
        return;
    }
    if (kind_is(n, "image")) return;

    rect_t old = gfx_get_clip();
    gfx_set_clip(rect_intersect(old, r));
    const char *text = shown(n, buf, sizeof buf), *hint = attr_get(n, "placeholder");
    int y = r.y + (r.h - f->height) / 2;
    if (push_button(n)) gfx_text_center(f, r.x, y, r.w, text, color);
    else if (n->tag == TAG_select) {
        gfx_text_ellipsis(f, r.x + 2, y, r.w - 18, text, color);
        ui_arrow(r.x + r.w - 9, r.y + r.h / 2, 1, color);
    }
    else if (!*text && hint && !focused) gfx_text_ellipsis(f, r.x, n->tag == TAG_textarea ? r.y : y, r.w, hint, 0x757575);
    else if (n->tag == TAG_textarea) paint_lines(n, r, f, color, focused);
    else {
        n->caret = CLAMP(n->caret, 0, (int)strlen(control_value(n)));
        int at = gfx_text_wn(f, text, MIN(n->caret, (int)strlen(text)));
        int x = r.x - (focused ? MAX(0, at - r.w + 4) : 0);
        gfx_text(f, x, y, text, color);
        if (focused && caret_visible) gfx_vline(x + at, y + 1, f->height - 2, color);
    }
    gfx_set_clip(old);
    if (focused && (push_button(n) || n->tag == TAG_select)) gfx_rect(r.x - 1, r.y - 1, r.w + 2, r.h + 2, C_LOGO);
}

static void replace(dnode_t *n, int from, int to, const char *with, int len) {
    const char *v = control_value(n);
    int total = strlen(v);
    if (total - (to - from) + len > VALUE_LIMIT) return;
    char *fresh = kmalloc(total - (to - from) + len + 1);
    memcpy(fresh, v, from);
    memcpy(fresh + from, with, len);
    strlcpy(fresh + from + len, v + to, total - to + 1);
    kfree(n->value);
    n->value = fresh;
    n->changed_value = true;
    n->caret = from + len;
}

static void step_choice(dnode_t *n, int by) {
    int count;
    select_option(n, 0, &count);
    if (count) n->choice = CLAMP(select_choice(n) + by, 0, count - 1);
}

static void step_range(dnode_t *n, int by) {
    int lo, hi, v;
    char buf[24];
    range_of(n, &lo, &hi, &v);
    const char *step = attr_get(n, "step");
    by *= step ? (int)CLAMP(atoi64(step), 1, 1000000) : 1;
    snprintf(buf, sizeof buf, "%d", CLAMP(v + by, lo, hi));
    control_set(n, buf);
}

static int vertical(dnode_t *n, int by) {
    const char *v = control_value(n);
    int start = line_start(v, n->caret), col = n->caret - start, to = start;
    if (by < 0) { if (!start) return n->caret; to = line_start(v, start - 1); }
    else {
        while (v[to] && v[to] != '\n') to++;
        if (!v[to]) return n->caret;
        to++;
    }
    while (col > 0 && v[to] && v[to] != '\n') { to++; col--; }
    while (to > 0 && ((u8)v[to] & 0xC0) == 0x80) to--;
    return to;
}

bool control_key(dnode_t *n, key_t k) {
    bool up = k.key == K_UP || k.key == K_LEFT;
    if (attr_get(n, "disabled")) return false;
    if (n->tag == TAG_select || kind_is(n, "range")) {
        if (k.key != K_UP && k.key != K_DOWN && k.key != K_LEFT && k.key != K_RIGHT) return false;
        if (n->tag == TAG_select) step_choice(n, up ? -1 : 1);
        else step_range(n, k.key == K_LEFT || k.key == K_DOWN ? -1 : 1);
        return true;
    }
    if (!control_text(n)) return false;
    const char *v = control_value(n);
    int len = strlen(v), at = n->caret = CLAMP(n->caret, 0, len);
    bool fixed = attr_get(n, "readonly") != NULL, lines = n->tag == TAG_textarea;
    switch (k.key) {
    case K_LEFT: if (at) n->caret -= utf8_prev_len(v, v + at); return true;
    case K_RIGHT: n->caret = MIN(at + letter(v + at), len); return true;
    case K_HOME: n->caret = lines ? line_start(v, at) : 0; return true;
    case K_END: if (!lines) n->caret = len; else while (v[n->caret] && v[n->caret] != '\n') n->caret++; return true;
    case K_UP: if (lines) n->caret = vertical(n, -1); return lines;
    case K_DOWN: if (lines) n->caret = vertical(n, 1); return lines;
    case K_BACKSPACE: if (at && !fixed) replace(n, at - utf8_prev_len(v, v + at), at, "", 0); return true;
    case K_DELETE: if (v[at] && !fixed) replace(n, at, MIN(at + letter(v + at), len), "", 0); return true;
    case K_ENTER: if (lines && !fixed) replace(n, at, at, "\n", 1); return lines;
    }
    if (k.key < 32 || k.key >= K_UP || (k.mods & (MOD_CTRL | MOD_ALT)) || fixed) return false;
    const char *most = attr_get(n, "maxlength");
    if (most && isdigit(*most) && len >= atoi64(most)) return true;
    char c = k.key;
    replace(n, at, at, &c, 1);
    return true;
}

void control_click(dnode_t *n, int x, int y) {
    const font_t *f = web_font(n->style);
    const style_t *s = n->style;
    x -= n->x + s->border[3] + s->padding[3].px;
    y -= n->y + s->border[0] + s->padding[0].px;
    if (kind_is(n, "range")) {
        int lo, hi, v;
        char buf[24];
        range_of(n, &lo, &hi, &v);
        snprintf(buf, sizeof buf, "%d", lo + (int)((i64)CLAMP(x - 5, 0, MAX(n->w - 10, 1)) * (hi - lo) / MAX(n->w - 10, 1)));
        control_set(n, buf);
        return;
    }
    if (!control_text(n)) return;
    const char *v = control_value(n);
    if (n->tag != TAG_textarea) {
        char buf[512];
        n->caret = MIN(gfx_text_fit(f, shown(n, buf, sizeof buf), MAX(x + 3, 0)), (int)strlen(v));
        return;
    }
    int at = 0, width = n->w - s->border[1] - s->border[3] - s->padding[1].px - s->padding[3].px - LINE_GAP;
    for (int row = y / f->height; row > 0; row--) {
        int end = row_end(f, v, at, width);
        if (!v[end]) break;
        at = next_row(v, end);
    }
    n->caret = MIN(at + gfx_text_fit(f, v + at, MAX(x + 3, 0)), row_end(f, v, at, width));
}
