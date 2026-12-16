#include "web.h"

static u32 faded(u32 c, int opacity) { return (c >> 24) * opacity / 1000 << 24 | (c & 0xFFFFFF); }

static void fill(int x, int y, int w, int h, u32 c) {
    u32 a = c >> 24;
    if (a == 255) gfx_fill(x, y, w, h, c & 0xFFFFFF);
    else if (a) gfx_fill_blend(x, y, w, h, c & 0xFFFFFF, a);
}

static int corner(int r, int row) {
    int d = r - row, x = 0;
    while ((r - x) * (r - x) + d * d > r * r) x++;
    return x;
}

static void fill_round(int x, int y, int w, int h, int r, u32 c) {
    r = MIN(r, MIN(w, h) / 2);
    if (r < 2) { fill(x, y, w, h, c); return; }
    for (int i = 0; i < r; i++) {
        int in = corner(r, i);
        fill(x + in, y + i, w - in * 2, 1, c);
        fill(x + in, y + h - 1 - i, w - in * 2, 1, c);
    }
    fill(x, y + r, w, h - r * 2, c);
}

static void ring(int x, int y, int w, int h, int r, int thick, u32 c) {
    r = MIN(r, MIN(w, h) / 2);
    int inner = MAX(r - thick, 0);
    for (int i = 0; i < h; i++) {
        int from_edge = MIN(i, h - 1 - i), out = from_edge < r ? corner(r, from_edge) : 0;
        if (from_edge < thick) { fill(x + out, y + i, w - out * 2, 1, c); continue; }
        int in = thick + (from_edge - thick < inner ? corner(inner, from_edge - thick) : 0);
        fill(x + out, y + i, in - out, 1, c);
        fill(x + w - in, y + i, in - out, 1, c);
    }
}

static u32 tint(u32 c, int how) {
    int r = c >> 16 & 255, g = c >> 8 & 255, b = c & 255;
    if (how > 0) { r += (255 - r) / 2; g += (255 - g) / 2; b += (255 - b) / 2; }
    else { r /= 2; g /= 2; b /= 2; }
    return (c & 0xFF000000) | r << 16 | g << 8 | b;
}

static void edge(int side, int x, int y, int w, int h, int kind, u32 c) {
    if (kind == LINE_OUTSET) c = tint(c, side == SIDE_TOP || side == SIDE_LEFT ? 1 : -1);
    if (kind == LINE_INSET) c = tint(c, side == SIDE_TOP || side == SIDE_LEFT ? -1 : 1);
    if (kind != LINE_DASHED) { fill(x, y, w, h, c); return; }
    bool across = side == SIDE_TOP || side == SIDE_BOTTOM;
    int thick = across ? h : w, step = MAX(thick * 2, 4), length = across ? w : h;
    for (int i = 0; i < length; i += step * 2) {
        int n = MIN(step, length - i);
        if (across) fill(x + i, y, n, h, c);
        else fill(x, y + i, w, n, c);
    }
}

static u32 over(u32 under, u32 c) {
    u32 a = c >> 24;
    if (a == 255) return c & 0xFFFFFF;
    if (!a) return under;
    u32 rb = ((c & 0xFF00FF) * a + (under & 0xFF00FF) * (255 - a)) >> 8, g = ((c & 0xFF00) * a + (under & 0xFF00) * (255 - a)) >> 8;
    return (rb & 0xFF00FF) | (g & 0xFF00);
}

static u32 average(const picture_t *p, int x0, int y0, int x1, int y1) {
    int sx = MAX((x1 - x0) / 4, 1), sy = MAX((y1 - y0) / 4, 1);
    u32 a = 0, r = 0, g = 0, b = 0, n = 0;
    for (int y = y0; y < MAX(y1, y0 + 1) && y < p->h; y += sy)
        for (int x = x0; x < MAX(x1, x0 + 1) && x < p->w; x += sx) {
            u32 c = p->pixels[(usize)y * p->w + x], k = c >> 24;
            a += k;
            r += (c >> 16 & 255) * k;
            g += (c >> 8 & 255) * k;
            b += (c & 255) * k;
            n++;
        }
    if (!a) return 0;
    return (a / n) << 24 | (r / a) << 16 | (g / a) << 8 | (b / a);
}

void picture_draw(const picture_t *p, int x, int y, int w, int h) {
    rect_t c = rect_intersect(gfx_get_clip(), R(x, y, w, h));
    if (rect_empty(c) || w <= 0 || h <= 0) return;
    bool shrink = p->w > w || p->h > h;
    for (int j = c.y; j < c.y + c.h; j++) {
        int sy = (int)((i64)(j - y) * p->h / h), sy1 = (int)((i64)(j - y + 1) * p->h / h);
        u32 *out = bb + (usize)j * scr_w;
        const u32 *row = p->pixels + (usize)sy * p->w;
        for (int i = c.x; i < c.x + c.w; i++) {
            int sx = (int)((i64)(i - x) * p->w / w);
            u32 from = shrink ? average(p, sx, sy, (int)((i64)(i - x + 1) * p->w / w), sy1) : row[sx];
            out[i] = over(out[i], from);
        }
    }
}

static int spot(const measure_t *m, int room) { return m->kind == M_SET ? m->px + (int)((i64)m->part * room / WHOLE) : 0; }

static void back_picture(const style_t *s, int x, int y, int w, int h) {
    const picture_t *p = s->picture;
    if (!p || !p->pixels) return;
    rect_t old = gfx_get_clip();
    gfx_set_clip(rect_intersect(old, R(x, y, w, h)));
    if (s->cover) {
        int pw = w, ph = (int)((i64)p->h * w / p->w);
        if (ph < h) { ph = h; pw = (int)((i64)p->w * h / p->h); }
        picture_draw(p, x - (pw - w) / 2, y - (ph - h) / 2, pw, ph);
    }
    else {
        int px = x + spot(&s->spot_x, w - p->w), py = y + spot(&s->spot_y, h - p->h);
        if (s->tile_x) px = x - (int)(((i64)(x - px) % p->w + p->w) % p->w);
        if (s->tile_y) py = y - (int)(((i64)(y - py) % p->h + p->h) % p->h);
        for (int j = py; j < y + h; j += p->h) {
            for (int i = px; i < x + w; i += p->w) { picture_draw(p, i, j, p->w, p->h); if (!s->tile_x) break; }
            if (!s->tile_y) break;
        }
    }
    gfx_set_clip(old);
}

static u32 between(u32 a, u32 b, int i, int n) {
    u32 out = 0;
    for (int k = 0; k < 32; k += 8) {
        int from = a >> k & 255, to = b >> k & 255;
        out |= (u32)(from + (to - from) * i / MAX(n - 1, 1)) << k;
    }
    return out;
}

static void paint_box(const item_t *t, int x, int y) {
    const style_t *s = t->node->style;
    int w = t->w, h = t->h, op = s->opacity;
    if (w <= 0 || h <= 0) return;
    if (s->fade == FADE_DOWN) for (int i = 0; i < h; i++) fill(x, y + i, w, 1, faded(between(s->back, s->back2, i, h), op));
    else if (s->fade) for (int i = 0; i < w; i++) fill(x + i, y, 1, h, faded(between(s->back, s->back2, i, w), op));
    else fill_round(x, y, w, h, s->radius, faded(s->back, op));
    back_picture(s, x + s->border[3], y + s->border[0], w - s->border[1] - s->border[3], h - s->border[0] - s->border[2]);

    const int *b = s->border;
    if (!(b[0] | b[1] | b[2] | b[3])) return;
    if (s->radius > 1 && b[0] == b[1] && b[0] == b[2] && b[0] == b[3]) { ring(x, y, w, h, s->radius, b[0], faded(s->border_color[0], op)); return; }
    edge(SIDE_TOP, x, y, w, b[0], s->line[0], faded(s->border_color[0], op));
    edge(SIDE_BOTTOM, x, y + h - b[2], w, b[2], s->line[2], faded(s->border_color[2], op));
    edge(SIDE_LEFT, x, y + b[0], b[3], h - b[0] - b[2], s->line[3], faded(s->border_color[3], op));
    edge(SIDE_RIGHT, x + w - b[1], y + b[0], b[1], h - b[0] - b[2], s->line[1], faded(s->border_color[1], op));
}

static void paint_text(const item_t *t, int x, int y, int opacity) {
    u32 c = t->color & 0xFFFFFF, a = (t->color >> 24) * opacity / 1000;
    if (a < 24) return;
    if (a < 250) {
        rect_t r = rect_intersect(gfx_get_clip(), R(x, y, t->w, t->h));
        if (rect_empty(r)) return;
        c = over(bb[(usize)(r.y + r.h / 2) * scr_w + r.x], a << 24 | c);
    }
    gfx_text_n(t->font, x, y, t->text, t->len, c);
    if (t->under) gfx_hline(x, y + t->font->ascent + 2, t->w, c);
    if (t->strike) gfx_hline(x, y + t->font->ascent * 2 / 3, t->w, c);
}

static void paint_picture(const item_t *t, int x, int y) {
    dnode_t *n = t->node;
    if (n->tag == TAG_svg) return;
    if (n->tag == TAG_img && n->picture && n->picture->pixels) { picture_draw(n->picture, x, y, t->w, t->h); return; }
    const char *alt = attr_get(n, n->tag == TAG_img ? "alt" : "title");
    if (n->tag != TAG_img) gfx_rect(x, y, t->w, t->h, C_SHADOW);
    if (n->tag == TAG_video) alt = "This browser cannot play video";
    if (n->tag == TAG_iframe && !alt) alt = attr_get(n, "src");
    if (alt && t->w > 20) gfx_text_ellipsis(web_font(n->style), x + 4, y + 2, t->w - 8, alt, n->style->color & 0xFFFFFF);
}

static void paint_item(const item_t *t, int x, int y, bool focused) {
    const style_t *s = t->node->type == NODE_TEXT ? t->node->parent->style : t->node->style;
    if (!s || s->hide || !s->opacity) return;
    switch (t->kind) {
    case ITEM_BOX: paint_box(t, x, y); break;
    case ITEM_TEXT: paint_text(t, x, y, s->opacity); break;
    case ITEM_PICTURE: paint_picture(t, x, y); break;
    case ITEM_CONTROL: control_paint(t->node, R(x, y, t->w, t->h), focused && t->node->doc->focus == t->node); break;
    case ITEM_CANVAS:
        if (t->node->canvas) {
            picture_t p = {.pixels = t->node->canvas, .w = t->node->canvas_w, .h = t->node->canvas_h};
            picture_draw(&p, x, y, t->w, t->h);
        }
        break;
    case ITEM_MARK:
        if (t->len == MARK_SQUARE) gfx_fill(x + 1, y + 1, 5, 5, t->color & 0xFFFFFF);
        else if (t->len == MARK_CIRCLE) gfx_ring(x + 3, y + 3, 3, 1, t->color & 0xFFFFFF);
        else gfx_disc_aa(x + 3, y + 3, 3, t->color & 0xFFFFFF);
        break;
    }
}

void paint_page(document_t *d, rect_t view, int scroll, bool focused) {
    rect_t old = gfx_get_clip(), all = rect_intersect(old, view);
    gfx_set_clip(all);
    gfx_fill(view.x, view.y, view.w, view.h, over(0xFFFFFF, d->back));
    for (int i = 0; i < d->nitems; i++) {
        const item_t *t = &d->items[i];
        int dy = view.y - (t->fixed ? 0 : scroll), x = view.x + t->x, y = dy + t->y;
        if (y >= all.y + all.h || y + t->h + 2 < all.y || x >= all.x + all.w) continue;
        if (t->clipped) {
            rect_t r = rect_intersect(all, R(view.x + t->clip.x, dy + t->clip.y, t->clip.w, t->clip.h));
            if (rect_empty(r)) continue;
            gfx_set_clip(r);
        }
        paint_item(t, x, y, focused);
        if (t->clipped) gfx_set_clip(all);
    }
    dnode_t *n = d->focus;
    if (focused && n && !control_is(n) && n->w > 0) gfx_rect(view.x + n->x - 2, view.y + n->y - scroll - 2, n->w + 4, n->h + 4, C_LOGO);
    gfx_set_clip(old);
}
