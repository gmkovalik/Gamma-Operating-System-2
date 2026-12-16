#include "web.h"

#define MAX_COLUMNS 100
#define HUGE 1000000
#define AGAIN_LIMIT 3
#define HANGING 3

typedef struct { int x, y, w, h; bool right; } float_t;
typedef struct { float_t *list; int n, cap; } flow_t;
typedef struct { dnode_t *node, *owner; int x, y; } waiting_t;
typedef struct { int m[4], p[4], b[4]; int across, along; } edges_t;

typedef struct {
    document_t *d;
    waiting_t *waiting;
    int nwaiting, cwaiting;
    int layer, again, tail, checks;
    bool fixed, given_up;
    u64 until;
} layout_t;

#define TIME_LIMIT_MS 4000
#define LONG_WORD 2048

static bool late(layout_t *L) {
    if (!L->given_up && !(++L->checks & 63) && now_ms() > L->until) {
        L->given_up = true;
        klog("browser: %s is too large, only a part of it is shown", L->d->url);
    }
    return L->given_up;
}

static void box(layout_t *L, dnode_t *n, int x, int y, int w, int set_h, int base, int tall, flow_t *outer);
static int children(layout_t *L, dnode_t *n, int x, int y, int w, int tall, flow_t *flow, bool top_open);
static void widths(layout_t *L, dnode_t *n);

const font_t *web_font(const style_t *s) {
    if (s->mono && s->font <= 22) return &font_mono;
    if (s->font <= 14) return s->bold ? &font_bold : s->italic ? &font_ital : &font_ui;
    if (s->font <= 17) return s->bold ? &font_bodyb : s->italic ? &font_bodyi : &font_body;
    return s->font <= 20 ? &font_h3 : s->font <= 25 ? &font_h2 : s->font <= 32 ? &font_h1 : &font_big;
}

static int line_height(const style_t *s, const font_t *f) {
    int h = s->line_height < 0 ? -s->line_height * s->font / 1000 : s->line_height;
    return MAX(h, f->height);
}

static bool out_of_flow(const dnode_t *n) { return n->type == NODE_ELEMENT && n->style->place >= PLACE_ABSOLUTE; }
static bool floats(const dnode_t *n) { return n->type == NODE_ELEMENT && n->style->side; }

static bool inline_level(const dnode_t *n) {
    if (n->type == NODE_TEXT) return true;
    int show = n->style->show;
    return show == SHOW_INLINE || show == SHOW_INLINE_BLOCK || show == SHOW_INLINE_FLEX || show == SHOW_INLINE_TABLE;
}

static bool skipped(const dnode_t *n) {
    if (n->type == NODE_TEXT) return false;
    return n->type != NODE_ELEMENT || !n->style || n->style->show == SHOW_NONE;
}

static bool opened_out(const dnode_t *n) { return n->type == NODE_ELEMENT && n->style->show == SHOW_CONTENTS; }

static dnode_t *settle_on(dnode_t *n, dnode_t *top) {
    for (;;) {
        while (!n) return NULL;
        if (!skipped(n)) {
            if (!opened_out(n)) return n;
            if (n->first) { n = n->first; continue; }
        }
        while (!n->next && n->parent != top) n = n->parent;
        n = n->next;
    }
}

static dnode_t *first_in(dnode_t *top) { return settle_on(top->first, top); }

static dnode_t *next_in(dnode_t *n, dnode_t *top) {
    while (!n->next && n->parent != top) n = n->parent;
    return settle_on(n->next, top);
}

static bool blank(const char *s) {
    while (isspace(*s)) s++;
    return !*s;
}

static bool keeps_spaces(const style_t *s) { return s->space == SPACE_PRE || s->space == SPACE_PRE_WRAP; }
static bool empty_text(const dnode_t *n) { return n->type == NODE_TEXT && blank(n->text) && !keeps_spaces(n->parent->style); }

static int resolve(const measure_t *m, int base) { return m->kind == M_SET ? m->px + (int)((i64)m->part * base / WHOLE) : 0; }

static edges_t edges_of(const dnode_t *n, int base) {
    const style_t *s = n->style;
    edges_t e;
    for (int i = 0; i < 4; i++) {
        e.m[i] = resolve(&s->margin[i], base);
        e.p[i] = MAX(resolve(&s->padding[i], base), 0);
        e.b[i] = s->border[i];
    }
    e.across = e.p[1] + e.p[3] + e.b[1] + e.b[3];
    e.along = e.p[0] + e.p[2] + e.b[0] + e.b[2];
    return e;
}

static bool replaced(const dnode_t *n) {
    switch (n->tag) {
    case TAG_img: case TAG_canvas: case TAG_video: case TAG_iframe: case TAG_embed: case TAG_svg: return true;
    }
    return control_is(n);
}

static int limited(const dnode_t *n, int w, int base, const edges_t *e) {
    const style_t *s = n->style;
    int more = s->box ? 0 : e->across;
    if (s->max_w.kind == M_SET && (base > 0 || !s->max_w.part)) w = MIN(w, resolve(&s->max_w, base) + more);
    if (s->min_w.kind == M_SET && (base > 0 || !s->min_w.part)) w = MAX(w, resolve(&s->min_w, base) + more);
    return MAX(w, e->across);
}

static int limited_height(const dnode_t *n, int h, int tall, const edges_t *e) {
    const style_t *s = n->style;
    int more = s->box ? 0 : e->along;
    if (s->max_h.kind == M_SET && !s->scroll && (tall >= 0 || !s->max_h.part)) h = MIN(h, resolve(&s->max_h, tall) + more);
    if (s->min_h.kind == M_SET && (tall >= 0 || !s->min_h.part)) h = MAX(h, resolve(&s->min_h, tall) + more);
    return MAX(h, e->along);
}

static int set_height(const dnode_t *n, int tall, const edges_t *e) {
    const style_t *s = n->style;
    if (s->height.kind != M_SET || (s->height.part && tall < 0)) return -1;
    return limited_height(n, resolve(&s->height, tall) + (s->box ? 0 : e->along), tall, e);
}

static void natural(dnode_t *n, int *w, int *h) {
    *w = *h = 0;
    if (control_is(n)) { control_size(n, w, h); return; }
    if (n->tag == TAG_img) {
        const picture_t *p = n->picture;
        if (p && p->pixels) { *w = p->w; *h = p->h; }
        else {
            const char *alt = attr_get(n, "alt");
            const font_t *f = web_font(n->style);
            if (alt && *alt) { *w = gfx_text_w(f, alt) + 8; *h = f->height + 4; }
        }
    }
    else if (n->tag == TAG_canvas) {
        const char *cw = attr_get(n, "width"), *ch = attr_get(n, "height");
        *w = cw ? (int)CLAMP(atoi64(cw), 0, 4096) : 300;
        *h = ch ? (int)CLAMP(atoi64(ch), 0, 4096) : 150;
    }
    else if (n->tag == TAG_svg) {
        const char *sw = attr_get(n, "width"), *sh = attr_get(n, "height");
        *w = sw && isdigit(*sw) && !strchr(sw, '%') ? (int)CLAMP(atoi64(sw), 0, 2000) : 16;
        *h = sh && isdigit(*sh) && !strchr(sh, '%') ? (int)CLAMP(atoi64(sh), 0, 2000) : 16;
    }
    else { *w = 300; *h = 150; }
}

static void replaced_size(dnode_t *n, int base, int tall, int *w, int *h) {
    edges_t e = edges_of(n, MAX(base, 0));
    const style_t *s = n->style;
    int nw, nh, more = s->box ? 0 : e.across;
    natural(n, &nw, &nh);
    bool own = control_is(n);
    if (own) { nw += e.across; nh += e.along; }
    bool wide = s->width.kind == M_SET && (base > 0 || !s->width.part);
    int sh = set_height(n, tall, &e);
    *w = wide ? resolve(&s->width, base) + more : own ? nw : nw + e.across;
    *h = sh >= 0 ? sh : own ? nh : nh + e.along;
    bool ratio = !own && nw > 0 && nh > 0;
    if (ratio && !wide && sh >= 0) *w = (int)((i64)(sh - e.along) * nw / nh) + e.across;
    int before = *w;
    *w = limited(n, *w, base, &e);
    if (ratio && sh < 0 && (wide || *w != before)) *h = (int)((i64)(*w - e.across) * nh / nw) + e.along;
    *h = limited_height(n, *h, tall, &e);
}

static item_t *item_add(layout_t *L, int kind, dnode_t *n, int x, int y, int w, int h) {
    document_t *d = L->d;
    if (d->nitems == d->citems) {
        if (d->nitems && !memory_spare((u64)d->citems * 2 * sizeof(item_t))) d->nitems--;
        else {
            d->citems = MAX(256, d->citems * 2);
            d->items = krealloc(d->items, d->citems * sizeof(item_t));
        }
    }
    item_t *i = &d->items[d->nitems++];
    *i = (item_t){.kind = kind, .x = x, .y = y, .w = w, .h = h, .node = n, .layer = L->layer, .fixed = L->fixed};
    return i;
}

static void shift(layout_t *L, dnode_t *n, int from, int to, int dx, int dy) {
    if (!dx && !dy) return;
    for (int i = from; i < to; i++) {
        item_t *t = &L->d->items[i];
        t->x += dx;
        t->y += dy;
        t->clip.x += dx;
        t->clip.y += dy;
    }
    for (dnode_t *k = n; k; k = node_after(k, n)) { k->x += dx; k->y += dy; }
    for (int i = 0; i < L->nwaiting; i++)
        if (node_contains(n, L->waiting[i].node)) { L->waiting[i].x += dx; L->waiting[i].y += dy; }
}

static void shift_inside(layout_t *L, dnode_t *n, int from, int dx, int dy) {
    int x = n->x, y = n->y;
    shift(L, n, from, L->d->nitems, dx, dy);
    n->x = x;
    n->y = y;
}

static void room(const flow_t *f, int y, int h, int *lo, int *hi) {
    for (int i = 0; i < f->n; i++) {
        const float_t *k = &f->list[i];
        if (k->y >= y + MAX(h, 1) || k->y + k->h <= y) continue;
        if (k->right) *hi = MIN(*hi, k->x);
        else *lo = MAX(*lo, k->x + k->w);
    }
}

static int next_bottom(const flow_t *f, int y) {
    int best = HUGE * 100;
    for (int i = 0; i < f->n; i++) if (f->list[i].y + f->list[i].h > y) best = MIN(best, f->list[i].y + f->list[i].h);
    return best == HUGE * 100 ? y : best;
}

static int below(const flow_t *f, int side, int y) {
    for (int i = 0; i < f->n; i++)
        if (side == FLOAT_BOTH || (side == FLOAT_RIGHT) == f->list[i].right) y = MAX(y, f->list[i].y + f->list[i].h);
    return y;
}

static int used_width(layout_t *L, dnode_t *n, int base, int avail, bool shrink) {
    if (replaced(n)) {
        int w, h;
        replaced_size(n, base, -1, &w, &h);
        return w;
    }
    edges_t e = edges_of(n, base);
    const style_t *s = n->style;
    int w = avail;
    if (s->width.kind == M_SET) w = resolve(&s->width, base) + (s->box ? 0 : e.across);
    else if (shrink) {
        widths(L, n);
        w = MAX(n->narrow, MIN(n->wide, avail));
    }
    return limited(n, w, base, &e);
}

static void place_float(layout_t *L, flow_t *flow, dnode_t *n, int left, int right, int y, int tall) {
    edges_t e = edges_of(n, right - left);
    int w = used_width(L, n, right - left, right - left - e.m[1] - e.m[3], true), need = w + e.m[1] + e.m[3];
    if (n->style->clear) y = below(flow, n->style->clear, y);
    int lo, hi;
    for (;;) {
        lo = left;
        hi = right;
        room(flow, y, 1, &lo, &hi);
        int next = next_bottom(flow, y);
        if (hi - lo >= need || next == y) break;
        y = next;
    }
    bool to_right = n->style->side == FLOAT_RIGHT;
    int x = to_right ? hi - need : lo;
    box(L, n, x + e.m[3], y + e.m[0], w, -1, right - left, tall, NULL);
    if (flow->n == flow->cap) {
        flow->cap = MAX(8, flow->cap * 2);
        flow->list = krealloc(flow->list, flow->cap * sizeof(float_t));
    }
    flow->list[flow->n++] = (float_t){x, y, need, MAX(n->h + e.m[0] + e.m[2], 0), to_right};
}

static void wait_for(layout_t *L, dnode_t *n, int x, int y) {
    if (L->nwaiting == L->cwaiting) {
        L->cwaiting = MAX(16, L->cwaiting * 2);
        L->waiting = krealloc(L->waiting, L->cwaiting * sizeof(waiting_t));
    }
    dnode_t *owner = NULL;
    if (n->style->place == PLACE_ABSOLUTE)
        for (owner = n->parent; owner && (!owner->style || owner->style->place == PLACE_STATIC); owner = owner->parent) {}
    L->waiting[L->nwaiting++] = (waiting_t){n, owner, x, y};
}

static void place_absolute(layout_t *L, waiting_t *at, rect_t r) {
    dnode_t *n = at->node;
    const style_t *s = n->style;
    edges_t e = edges_of(n, r.w);
    bool left = s->inset[SIDE_LEFT].kind, right = s->inset[SIDE_RIGHT].kind, top = s->inset[SIDE_TOP].kind, bottom = s->inset[SIDE_BOTTOM].kind;
    int l = resolve(&s->inset[SIDE_LEFT], r.w), rt = resolve(&s->inset[SIDE_RIGHT], r.w);
    int t = resolve(&s->inset[SIDE_TOP], r.h), bt = resolve(&s->inset[SIDE_BOTTOM], r.h);
    int avail = MAX(r.w - (left ? l : 0) - (right ? rt : 0) - e.m[1] - e.m[3], 0);
    int w = used_width(L, n, r.w, avail, !(left && right));
    int h = top && bottom && s->height.kind == M_AUTO && !replaced(n) ? MAX(r.h - t - bt - e.m[0] - e.m[2], 0) : -1;
    int x = left ? r.x + l + e.m[3] : right ? r.x + r.w - rt - e.m[1] - w : at->x + e.m[3];
    int spare = avail - w;
    if (left && right && spare > 0 && s->margin[SIDE_LEFT].kind == M_AUTO) x += s->margin[SIDE_RIGHT].kind == M_AUTO ? spare / 2 : spare;

    int from = L->d->nitems;
    box(L, n, x, top ? r.y + t + e.m[0] : at->y + e.m[0], w, h, r.w, r.h, NULL);
    if (!top && bottom) shift(L, n, from, L->d->nitems, 0, r.y + r.h - bt - e.m[2] - n->h - n->y);
    if (top && bottom && s->margin[SIDE_TOP].kind == M_AUTO && s->margin[SIDE_BOTTOM].kind == M_AUTO)
        shift(L, n, from, L->d->nitems, 0, MAX(0, (r.h - t - bt - n->h) / 2));
}

static void place_waiting(layout_t *L, dnode_t *owner, int mark, rect_t r) {
    for (int i = mark; i < L->nwaiting; i++) {
        waiting_t at = L->waiting[i];
        if (at.owner != owner || !at.node) continue;
        L->waiting[i].node = NULL;
        bool was = L->fixed;
        if (at.node->style->place == PLACE_FIXED) L->fixed = true;
        place_absolute(L, &at, r);
        L->fixed = was;
    }
    int kept = mark;
    for (int i = mark; i < L->nwaiting; i++) if (L->waiting[i].node) L->waiting[kept++] = L->waiting[i];
    L->nwaiting = kept;
}

enum { PART_TEXT, PART_BOX, PART_BACK };
typedef struct { dnode_t *node; int item, end, x, w, up, down; u8 kind, valign; } piece_t;
typedef struct { dnode_t *node; int part; } open_t;
typedef struct {
    layout_t *L;
    flow_t *flow;
    const style_t *style;
    int left, right, lo, hi, x, y, tall;
    piece_t *parts;
    int nparts, cparts;
    open_t *open;
    int nopen, copen;
    int space;
    bool any, first;
} line_t;

static void line_edges(line_t *l) {
    l->lo = l->left;
    l->hi = l->right;
    room(l->flow, l->y, web_font(l->style)->height, &l->lo, &l->hi);
}

static piece_t *part_add(line_t *l, int kind, dnode_t *n, int w) {
    if (l->nparts == l->cparts) {
        if (l->nparts && !memory_spare((u64)l->cparts * 2 * sizeof(piece_t))) l->nparts--;
        else {
            l->cparts = MAX(16, l->cparts * 2);
            l->parts = krealloc(l->parts, l->cparts * sizeof(piece_t));
        }
    }
    piece_t *p = &l->parts[l->nparts++];
    *p = (piece_t){.node = n, .item = l->L->d->nitems, .end = l->L->d->nitems, .x = l->x, .w = w, .kind = kind};
    return p;
}

static bool shows_back(const style_t *s) {
    return (s->back >> 24) || s->picture || s->fade || s->border[0] || s->border[1] || s->border[2] || s->border[3];
}

static void open_back(line_t *l, open_t *o) {
    o->part = -1;
    if (!shows_back(o->node->style)) return;
    o->part = l->nparts;
    piece_t *p = part_add(l, PART_BACK, o->node, 0);
    item_add(l->L, ITEM_BOX, o->node, l->x, l->y, 0, 0);
    p->end = l->L->d->nitems;
}

static void line_begin(line_t *l, int y) {
    l->y = y;
    l->nparts = 0;
    l->space = 0;
    l->any = false;
    line_edges(l);
    l->x = l->lo;
    if (l->first) { l->x += l->style->indent; l->first = false; }
    for (int i = 0; i < l->nopen; i++) open_back(l, &l->open[i]);
}

static const style_t *style_of(const dnode_t *n) { return n->type == NODE_TEXT ? n->parent->style : n->style; }

static void part_height(const piece_t *p, int *up, int *down, int *drop) {
    *drop = 0;
    if (p->kind == PART_BOX) { *up = p->up; *down = p->down; return; }
    const style_t *s = style_of(p->node);
    const font_t *f = web_font(s);
    int spare = line_height(s, f) - f->height;
    *up = f->ascent + spare / 2;
    *down = f->height - f->ascent + spare - spare / 2;
    for (const dnode_t *n = p->node->type == NODE_TEXT ? p->node->parent : p->node; n && n->style && n->style->show == SHOW_INLINE; n = n->parent) {
        if (n->style->valign == VALIGN_SUPER) *drop -= 5;
        if (n->style->valign == VALIGN_SUB) *drop += 4;
    }
}

static void line_end(line_t *l, bool forced) {
    layout_t *L = l->L;
    if (!l->any && !forced) return;
    const font_t *f = web_font(l->style);
    int spare = line_height(l->style, f) - f->height, up = f->ascent + spare / 2, down = f->height - f->ascent + spare - spare / 2;
    int tallest = 0, u, d, drop;
    for (int i = 0; i < l->nopen; i++) {
        const open_t *o = &l->open[i];
        if (o->part >= 0) l->parts[o->part].w = l->x - l->parts[o->part].x;
    }
    for (int i = 0; i < l->nparts; i++) {
        const piece_t *p = &l->parts[i];
        if (p->kind == PART_BACK) continue;
        part_height(p, &u, &d, &drop);
        if (p->kind == PART_BOX && (p->valign == VALIGN_TOP || p->valign == VALIGN_BOTTOM)) { tallest = MAX(tallest, u + d); continue; }
        if (p->kind == PART_BOX && p->valign == VALIGN_MIDDLE) { int h = u + d; u = h / 2 + f->ascent / 3; d = h - u; }
        up = MAX(up, u - drop);
        down = MAX(down, d + drop);
    }
    down = MAX(down, tallest - up);

    int gap = l->hi - l->x, dx = gap > 0 ? l->style->align == ALIGN_CENTER ? gap / 2 : l->style->align == ALIGN_RIGHT ? gap : 0 : 0;
    for (int i = 0; i < l->nparts; i++) {
        piece_t *p = &l->parts[i];
        const style_t *s = style_of(p->node);
        part_height(p, &u, &d, &drop);
        int top = l->y + up - u + drop, h = u + d;
        if (p->kind == PART_BOX) {
            if (p->valign == VALIGN_TOP) top = l->y;
            else if (p->valign == VALIGN_BOTTOM) top = l->y + up + down - h;
            else if (p->valign == VALIGN_MIDDLE) top = l->y + up - h / 2 - f->ascent / 3;
            edges_t e = edges_of(p->node, l->right - l->left);
            shift(L, p->node, p->item, p->end, p->x + dx + e.m[3] - p->node->x, top + e.m[0] - p->node->y);
            continue;
        }
        const font_t *pf = web_font(s);
        item_t *t = &L->d->items[p->item];
        t->x = p->x + dx;
        t->y = l->y + up + drop - pf->ascent;
        if (p->kind == PART_BACK) {
            edges_t e = edges_of(p->node, l->right - l->left);
            t->y -= e.p[0] + e.b[0];
            t->w = p->w;
            t->h = pf->height + e.along;
        }
    }
    line_begin(l, l->y + up + down);
}

static bool may_wrap(const style_t *s) { return s->space == SPACE_NORMAL || s->space == SPACE_PRE_WRAP || s->space == SPACE_PRE_LINE; }

static void make_fit(line_t *l, int w, bool wraps) {
    int need = l->x + l->space + w;
    if (l->any && wraps && need > l->hi) line_end(l, false);
    if (!l->any && l->x + w > l->hi && l->flow->n) {
        while (l->x + w > l->hi) {
            int next = next_bottom(l->flow, l->y);
            if (next == l->y) break;
            line_begin(l, next);
        }
    }
    if (l->any) l->x += l->space;
    l->space = 0;
}

static void put_text(line_t *l, dnode_t *n, const style_t *s, const char *t, int len) {
    document_t *d = l->L->d;
    const font_t *f = web_font(s);
    bool wraps = may_wrap(s);
    while (len > 0 && !late(l->L)) {
        int use = MIN(len, LONG_WORD);
        while (use < len && use > 1 && (t[use] & 0xC0) == 0x80) use--;
        int w = gfx_text_wn(f, t, use), had = l->space;
        bool full = false;
        bool joined = l->any && l->nparts && had;
        int parts = l->nparts;
        int y = l->y;
        if (had || len > HANGING || !l->any) make_fit(l, w, wraps);
        if (wraps && !l->any && l->x + w > l->hi && l->hi - l->x > f->height) {
            use = MIN(gfx_text_fit(f, t, l->hi - l->x), use);
            full = true;
            if (!use) { const char *after = t; utf8_next(&after); use = MIN((int)(after - t), len); }
            w = gfx_text_wn(f, t, use);
        }
        item_t *last = joined && l->y == y && l->nparts == parts && d->nitems ? &d->items[d->nitems - 1] : NULL;
        if (last && last->kind == ITEM_TEXT && last->node == n && last->text + last->len + 1 == t && t[-1] == ' ') {
            last->len += use + 1;
            last->w += w + had;
            l->parts[l->nparts - 1].w = last->w;
        }
        else {
            piece_t *p = part_add(l, PART_TEXT, n, w);
            item_t *i = item_add(l->L, ITEM_TEXT, n, l->x, l->y, w, f->height);
            i->font = f;
            i->text = t;
            i->len = use;
            i->color = s->color;
            i->under = s->under;
            i->strike = s->strike;
            p->end = d->nitems;
        }
        l->x += w;
        l->any = true;
        t += use;
        len -= use;
        if (len > 0 && full) line_end(l, false);
    }
}

static char *changed_letters(document_t *d, const char *t, int how, bool tabs) {
    if (!memory_spare((u64)strlen(t) * 8)) t = "";
    char *out = arena_get(&d->words, strlen(t) * (tabs ? 8 : 1) + 1), *o = out;
    bool start = true;
    for (; *t; t++) {
        if (*t == '\t' && tabs) { do *o++ = ' '; while ((o - out) % 8); continue; }
        *o++ = how == CASE_UPPER || (how == CASE_TITLE && start) ? toupper(*t) : how == CASE_LOWER ? tolower(*t) : *t;
        start = isspace(*t);
    }
    *o = 0;
    return out;
}

static const char *text_for(document_t *d, const dnode_t *n, const style_t *s) {
    bool tabs = keeps_spaces(s) && strchr(n->text, '\t');
    return s->letters || tabs ? changed_letters(d, n->text, s->letters, tabs) : n->text;
}

static void add_text(line_t *l, dnode_t *n) {
    const style_t *s = n->parent->style;
    const font_t *f = web_font(s);
    bool keeps = keeps_spaces(s), lines = keeps || s->space == SPACE_PRE_LINE;
    for (const char *t = text_for(l->L->d, n, s); *t;) {
        if (*t == '\n' && lines) { line_end(l, true); t++; continue; }
        const char *e = t;
        if (isspace(*t) && !keeps) {
            while (isspace(*e) && !(lines && *e == '\n')) e++;
            if (l->any) l->space = font_glyph(f, ' ')->adv;
            t = e;
            continue;
        }
        if (s->space == SPACE_PRE) while (*e && *e != '\n') e++;
        else if (isspace(*t)) { while (*e == ' ') e++; if (e == t) e++; }
        else while (*e && !isspace(*e)) e++;
        put_text(l, n, s, t, (int)(e - t));
        t = e;
    }
}

static int box_baseline(layout_t *L, const dnode_t *n, int from, int h) {
    if (n->tag == TAG_img || n->tag == TAG_canvas || n->tag == TAG_textarea || n->style->clip) return h;
    for (int i = L->d->nitems - 1; i >= from; i--) {
        const item_t *t = &L->d->items[i];
        if (t->kind == ITEM_TEXT && t->y >= n->y) return MIN(t->y - n->y + t->font->ascent, h);
    }
    if (control_is(n)) return MIN(h, h / 2 + web_font(n->style)->ascent / 2 - 1);
    return h;
}

static void add_box(line_t *l, dnode_t *n) {
    layout_t *L = l->L;
    int base = l->right - l->left;
    edges_t e = edges_of(n, base);
    int w = used_width(L, n, base, MAX(base - e.m[1] - e.m[3], 0), true), full = w + e.m[1] + e.m[3];
    make_fit(l, full, may_wrap(l->style));
    piece_t *p = part_add(l, PART_BOX, n, full);
    int at = l->nparts - 1, from = p->item;
    box(L, n, l->x + e.m[3], l->y + e.m[0], w, -1, base, l->tall, NULL);
    p = &l->parts[at];
    p->end = L->d->nitems;
    p->up = box_baseline(L, n, from, n->h) + e.m[0];
    p->down = n->h + e.m[0] + e.m[2] - p->up;
    p->valign = n->style->valign;
    l->x += full;
    l->any = true;
}

static void inline_run(line_t *l, dnode_t *n);

static void inline_one(line_t *l, dnode_t *n) {
    if (late(l->L)) return;
    layout_t *L = l->L;
    if (n->type == NODE_TEXT) { add_text(l, n); return; }
    if (out_of_flow(n)) { wait_for(L, n, l->x + l->space, l->y); return; }
    if (floats(n)) {
        int old = l->lo;
        place_float(L, l->flow, n, l->left, l->right, l->y, l->tall);
        line_edges(l);
        for (int i = 0; i < l->nparts; i++) l->parts[i].x += l->lo - old;
        l->x += l->lo - old;
        return;
    }
    if (n->tag == TAG_br) {
        line_end(l, true);
        if (n->style->clear) line_begin(l, below(l->flow, n->style->clear, l->y));
        return;
    }
    if (n->tag == TAG_wbr) return;
    if (n->style->show != SHOW_INLINE || replaced(n)) { add_box(l, n); return; }

    edges_t e = edges_of(n, l->right - l->left);
    int before = e.m[3] + e.p[3] + e.b[3], after = e.m[1] + e.p[1] + e.b[1];
    if (before && l->space) { l->x += l->space; l->space = 0; }
    l->x += e.m[3];
    if (l->nopen == l->copen) {
        l->copen = MAX(8, l->copen * 2);
        l->open = krealloc(l->open, l->copen * sizeof(open_t));
    }
    l->open[l->nopen].node = n;
    if (shows_back(n->style) && l->space) { l->x += l->space; l->space = 0; }
    open_back(l, &l->open[l->nopen++]);
    l->x += e.p[3] + e.b[3];
    n->x = l->x;
    n->y = l->y;
    n->w = n->h = 0;
    inline_run(l, n);
    const open_t *o = &l->open[--l->nopen];
    l->x += e.p[1] + e.b[1];
    if (o->part >= 0) l->parts[o->part].w = l->x - l->parts[o->part].x;
    l->x += after - e.p[1] - e.b[1];
    if (before + after > 0 && shows_back(n->style)) l->any = true;
}

static void inline_run(line_t *l, dnode_t *top) {
    for (dnode_t *n = first_in(top); n; n = next_in(n, top)) inline_one(l, n);
}

static dnode_t *inline_lines(layout_t *L, dnode_t *top, const style_t *s, dnode_t *n, bool only, int x, int w, int *y, int tall, flow_t *flow) {
    line_t l = {.L = L, .flow = flow, .style = s, .left = x, .right = x + w, .tall = tall, .first = true};
    line_begin(&l, *y);
    do {
        inline_one(&l, n);
        n = next_in(n, top);
    } while (!only && n && (inline_level(n) || floats(n) || out_of_flow(n)));
    line_end(&l, false);
    *y = l.y;
    kfree(l.parts);
    kfree(l.open);
    return n;
}

static bool own_flow(const dnode_t *n) {
    const style_t *s = n->style;
    return s->clip || s->side || s->place >= PLACE_ABSOLUTE || s->show == SHOW_INLINE_BLOCK || s->show == SHOW_FLEX || s->show == SHOW_GRID || s->show == SHOW_TABLE
        || s->show == SHOW_CELL || s->show == SHOW_INLINE_FLEX || s->show == SHOW_INLINE_TABLE || s->show == SHOW_CAPTION || replaced(n)
        || (n->parent && n->parent->style && (n->parent->style->show == SHOW_FLEX || n->parent->style->show == SHOW_INLINE_FLEX || n->parent->style->show == SHOW_GRID));
}

static bool passes_margin(const dnode_t *n, int side) {
    const style_t *s = n->style;
    return (s->show == SHOW_BLOCK || s->show == SHOW_LIST) && !own_flow(n) && !s->border[side] && !s->padding[side].px && !s->padding[side].part
        && n->tag != TAG_html;
}

static int top_margin(dnode_t *n, int base) {
    int m = resolve(&n->style->margin[SIDE_TOP], base);
    if (!passes_margin(n, SIDE_TOP)) return m;
    for (dnode_t *k = first_in(n); k; k = next_in(k, n)) {
        if (empty_text(k) || out_of_flow(k) || floats(k)) continue;
        if (inline_level(k)) return m;
        int inner = top_margin(k, base);
        return inner > 0 && m > 0 ? MAX(inner, m) : inner < 0 && m < 0 ? MIN(inner, m) : inner + m;
    }
    return m;
}

static int joined(int a, int b) { return a > 0 && b > 0 ? MAX(a, b) : a < 0 && b < 0 ? MIN(a, b) : a + b; }

static int children(layout_t *L, dnode_t *top, int x, int y, int w, int tall, flow_t *flow, bool top_open) {
    int owed = 0;
    bool started = !top_open;
    for (dnode_t *n = first_in(top); n;) {
        if (empty_text(n)) { n = next_in(n, top); continue; }
        if (out_of_flow(n)) { wait_for(L, n, x, y + owed); n = next_in(n, top); continue; }
        if (floats(n)) { place_float(L, flow, n, x, x + w, y + owed, tall); n = next_in(n, top); continue; }
        if (inline_level(n)) {
            y += owed;
            owed = 0;
            started = true;
            n = inline_lines(L, top, top->style, n, false, x, w, &y, tall, flow);
            continue;
        }
        edges_t e = edges_of(n, w);
        const style_t *s = n->style;
        int above = top_margin(n, w);
        y += started ? joined(owed, above) : 0;
        started = true;
        if (s->clear) y = below(flow, s->clear, y);

        int left = x, right = x + w;
        bool table = s->show == SHOW_TABLE;
        if (own_flow(n) && flow->n) {
            room(flow, y, 1, &left, &right);
            int need = s->width.kind == M_SET ? used_width(L, n, w, w, false) : 120;
            while (right - left < MIN(need, w)) {
                int next = next_bottom(flow, y);
                if (next == y) break;
                y = next;
                left = x;
                right = x + w;
                room(flow, y, 1, &left, &right);
            }
        }
        int avail = right - left - e.m[1] - e.m[3], used = used_width(L, n, w, MAX(avail, 0), table), spare = right - left - used - e.m[1] - e.m[3];
        int at = left + e.m[3];
        bool la = s->margin[SIDE_LEFT].kind == M_AUTO, ra = s->margin[SIDE_RIGHT].kind == M_AUTO;
        if (spare > 0 && la) at += ra ? spare / 2 : spare;
        else if (spare > 0 && top->style && top->tag == TAG_center) at += spare / 2;
        L->tail = 0;
        box(L, n, at, y, used, -1, w, tall, flow);
        owed = joined(e.m[2], L->tail);
        L->tail = 0;
        y = n->y + n->h;
        if (s->place == PLACE_RELATIVE) y -= resolve(&s->inset[SIDE_TOP], MAX(tall, 0)) - (s->inset[SIDE_TOP].kind ? 0 : resolve(&s->inset[SIDE_BOTTOM], MAX(tall, 0)));
        n = next_in(n, top);
    }
    L->tail = owed;
    return y;
}

typedef struct { dnode_t *node; int size, least, grow, shrink, from, to, order; edges_t e; bool text, frozen; int main, cross; } part_flex_t;

static int gap_of(const measure_t *m, int base) { return MAX(resolve(m, MAX(base, 0)), 0); }

static void text_widths(layout_t *L, dnode_t *n, int *wide, int *narrow);

static int flex_items(layout_t *L, dnode_t *top, int base, part_flex_t **out) {
    part_flex_t *list = NULL;
    int n = 0, cap = 0;
    bool down = top->style->down;
    for (dnode_t *k = first_in(top); k; k = next_in(k, top)) {
        if (empty_text(k)) continue;
        if (out_of_flow(k)) { wait_for(L, k, top->x + edges_of(top, base).p[3], top->y + edges_of(top, base).p[0]); continue; }
        if (n == cap) { cap = MAX(8, cap * 2); list = krealloc(list, cap * sizeof *list); }
        part_flex_t *p = &list[n++];
        memset(p, 0, sizeof *p);
        p->node = k;
        if (k->type == NODE_TEXT) {
            p->text = true;
            p->shrink = 100;
            text_widths(L, k, &p->size, &p->least);
            continue;
        }
        const style_t *s = k->style;
        p->e = edges_of(k, base);
        p->grow = s->grow;
        p->shrink = s->shrink;
        p->order = s->order;
        if (down) continue;
        widths(L, k);
        int more = s->box ? 0 : p->e.across;
        bool set = s->basis.kind == M_SET;
        p->size = set ? resolve(&s->basis, base) + more : s->width.kind == M_SET || replaced(k) ? used_width(L, k, base, base, true) : k->wide;
        p->least = s->clip || s->min_w.kind == M_SET ? p->e.across : MIN(k->narrow, s->width.kind == M_SET ? used_width(L, k, base, base, true) : k->narrow);
        p->size = limited(k, MAX(p->size, p->e.across), base, &p->e);
        p->least = limited(k, p->least, base, &p->e);
    }
    for (int i = 1; i < n; i++)
        for (int j = i; j > 0 && list[j].order < list[j - 1].order; j--) { part_flex_t t = list[j]; list[j] = list[j - 1]; list[j - 1] = t; }
    *out = list;
    return n;
}

static int outer_w(const part_flex_t *p) { return p->size + p->e.m[1] + p->e.m[3]; }

static void flex_sizes(part_flex_t *p, int n, int width, int gap) {
    for (int round = 0; round < n + 1; round++) {
        int free = width - gap * (n - 1);
        i64 weight = 0;
        for (int i = 0; i < n; i++) free -= outer_w(&p[i]);
        for (int i = 0; i < n; i++) if (!p[i].frozen) weight += free > 0 ? p[i].grow : (i64)p[i].shrink * p[i].size / 16;
        if (!free || weight <= 0) return;
        bool held = false;
        if (free > 0 && weight < 100) free = (int)(free * weight / 100);
        for (int i = 0; i < n; i++) {
            if (p[i].frozen) continue;
            i64 share = free > 0 ? p[i].grow : (i64)p[i].shrink * p[i].size / 16;
            int want = p[i].size + (int)(free * share / weight), got = want;
            if (!p[i].text) got = limited(p[i].node, want, width, &p[i].e);
            got = MAX(got, p[i].least);
            if (got != want) {
                held = true;
                p[i].frozen = true;
                p[i].size = got;
            }
        }
        if (held) continue;
        int left = free;
        for (int i = 0, last = -1; i <= n; i++) {
            if (i == n) { if (last >= 0) p[last].size += left; break; }
            if (p[i].frozen) continue;
            int add = (int)(free * (free > 0 ? p[i].grow : (i64)p[i].shrink * p[i].size / 16) / weight);
            if (add) last = i;
            p[i].size += add;
            left -= add;
        }
        return;
    }
}

static void flex_lay(layout_t *L, dnode_t *top, part_flex_t *p, int x, int y, int set_h, int base, int tall) {
    p->from = L->d->nitems;
    if (p->text) {
        flow_t own = {0};
        int bottom = y;
        inline_lines(L, top, top->style, p->node, true, x, MAX(p->size, 1), &bottom, tall, &own);
        p->cross = bottom - y;
        p->node->x = x;
        p->node->y = y;
        kfree(own.list);
    }
    else {
        box(L, p->node, x + p->e.m[3], y + p->e.m[0], p->size, set_h, base, tall, NULL);
        p->cross = p->node->h + p->e.m[0] + p->e.m[2];
    }
    p->to = L->d->nitems;
}

static void spread(int how, int free, int n, int *before, int *between) {
    *before = *between = 0;
    if (how == ALONG_CENTER) *before = free / 2;
    else if (how == ALONG_END) *before = free;
    if (free <= 0 || how < ALONG_BETWEEN || how > ALONG_EVENLY) return;
    if (how == ALONG_BETWEEN) *between = n > 1 ? free / (n - 1) : 0;
    else if (how == ALONG_AROUND) { *between = free / n; *before = *between / 2; }
    else *before = *between = free / (n + 1);
}

static int align_for(const part_flex_t *p, const style_t *s) { return p->text || p->node->style->self == ALONG_AUTO ? s->items : p->node->style->self; }

static bool holds_flex(const dnode_t *n) {
    int show = n->style->show;
    return show == SHOW_FLEX || show == SHOW_INLINE_FLEX || show == SHOW_GRID;
}

static int stretch(layout_t *L, dnode_t *top, part_flex_t *p, int h, int base, int x, int y) {
    document_t *d = L->d;
    if (p->text || h <= p->node->h) return 0;
    if (!holds_flex(p->node) || L->again >= AGAIN_LIMIT) {
        d->items[p->from].h += h - p->node->h;
        p->node->h = h;
        return 0;
    }
    int keep = 0, after = d->nitems - p->to, old = p->to;
    for (int i = 0; i < L->nwaiting; i++) if (!node_contains(p->node, L->waiting[i].node)) L->waiting[keep++] = L->waiting[i];
    L->nwaiting = keep;
    item_t *rest = kmalloc((after + 1) * sizeof(item_t));
    memcpy(rest, d->items + p->to, after * sizeof(item_t));
    d->nitems = p->from;
    L->again++;
    flex_lay(L, top, p, x, y, h, base, -1);
    L->again--;
    for (int i = 0; i < after; i++) {
        item_add(L, rest[i].kind, rest[i].node, 0, 0, 0, 0);
        d->items[d->nitems - 1] = rest[i];
    }
    kfree(rest);
    return p->to - old;
}

static int flex_row(layout_t *L, dnode_t *top, part_flex_t *p, int n, int x, int y, int w, int h) {
    const style_t *s = top->style;
    int gap = gap_of(&s->gap_x, w), gap_y = gap_of(&s->gap_y, w), start_y = y;
    for (int i = 0; i < n;) {
        int count = 0, used = 0;
        while (i + count < n) {
            int next = used + outer_w(&p[i + count]) + (count ? gap : 0);
            if (s->wrap && count && next > w) break;
            used = next;
            count++;
        }
        part_flex_t *line = p + i;
        flex_sizes(line, count, w, gap);
        int free = w - gap * (count - 1), autos = 0, tallest = 0, before, between;
        for (int k = 0; k < count; k++) {
            free -= outer_w(&line[k]);
            if (!line[k].text) autos += (line[k].node->style->margin[SIDE_LEFT].kind == M_AUTO) + (line[k].node->style->margin[SIDE_RIGHT].kind == M_AUTO);
        }
        spread(autos && free > 0 ? ALONG_START : s->justify, free, count, &before, &between);
        int at = x + before;
        bool single = !s->wrap || (i == 0 && count == n);
        for (int j = 0; j < count; j++) {
            part_flex_t *k = &line[s->reverse ? count - 1 - j : j];
            if (autos && free > 0 && !k->text && k->node->style->margin[SIDE_LEFT].kind == M_AUTO) at += free / autos;
            k->main = at;
            bool fill = single && h >= 0 && !k->text && align_for(k, s) == ALONG_STRETCH && k->node->style->height.kind == M_AUTO && !replaced(k->node);
            flex_lay(L, top, k, at, y, fill ? MAX(h - k->e.m[0] - k->e.m[2], 0) : -1, w, h);
            at += outer_w(k) + gap + between;
            if (autos && free > 0 && !k->text && k->node->style->margin[SIDE_RIGHT].kind == M_AUTO) at += free / autos;
            tallest = MAX(tallest, k->cross);
        }
        if (single && h >= 0) tallest = h;
        for (int j = count - 1; j >= 0; j--) {
            part_flex_t *k = &line[s->reverse ? count - 1 - j : j];
            int how = align_for(k, s), dy = 0;
            bool vauto = !k->text && (k->node->style->margin[SIDE_TOP].kind == M_AUTO || k->node->style->margin[SIDE_BOTTOM].kind == M_AUTO);
            if (vauto) dy = k->node->style->margin[SIDE_TOP].kind != M_AUTO ? 0 : k->node->style->margin[SIDE_BOTTOM].kind == M_AUTO ? (tallest - k->cross) / 2 : tallest - k->cross;
            else if (how == ALONG_CENTER) dy = (tallest - k->cross) / 2;
            else if (how == ALONG_END) dy = tallest - k->cross;
            else if (how == ALONG_STRETCH && !k->text && k->node->style->height.kind == M_AUTO && !replaced(k->node))
                stretch(L, top, k, tallest - k->e.m[0] - k->e.m[2], w, k->main, y);
            if (dy) shift(L, k->node, k->from, k->to, 0, dy);
        }
        y += tallest + gap_y;
        i += count;
    }
    return n ? y - gap_y : start_y;
}

static int flex_column(layout_t *L, dnode_t *top, part_flex_t *p, int n, int x, int y, int w, int h) {
    const style_t *s = top->style;
    int gap = gap_of(&s->gap_y, w), at = y, total = gap * MAX(n - 1, 0), grow = 0, autos = 0;
    for (int j = 0; j < n; j++) {
        part_flex_t *k = &p[s->reverse ? n - 1 - j : j];
        int how = align_for(k, s), room_w = w - k->e.m[1] - k->e.m[3], dx = 0;
        if (k->text) k->size = how == ALONG_STRETCH ? w : MIN(k->size, w);
        else {
            bool side_auto = k->node->style->margin[SIDE_LEFT].kind == M_AUTO;
            k->size = used_width(L, k->node, w, MAX(room_w, 0), how != ALONG_STRETCH || side_auto);
            if (side_auto) how = k->node->style->margin[SIDE_RIGHT].kind == M_AUTO ? ALONG_CENTER : ALONG_END;
            grow += k->grow;
            autos += (k->node->style->margin[SIDE_TOP].kind == M_AUTO) + (k->node->style->margin[SIDE_BOTTOM].kind == M_AUTO);
        }
        if (how == ALONG_CENTER) dx = (room_w - k->size) / 2;
        else if (how == ALONG_END) dx = room_w - k->size;
        k->main = at;
        flex_lay(L, top, k, x + dx, at, -1, w, h);
        if (!k->text && k->node->style->basis.kind == M_SET && !k->node->style->basis.part && k->node->style->basis.px > k->node->h) {
            L->d->items[k->from].h += k->node->style->basis.px - k->node->h;
            k->cross += k->node->style->basis.px - k->node->h;
            k->node->h = k->node->style->basis.px;
        }
        at += k->cross + gap;
        total += k->cross;
    }
    int free = h >= 0 ? h - total : 0;
    if (free > 0 && grow) {
        int moved = 0;
        for (int j = 0; j < n; j++) {
            part_flex_t *k = &p[s->reverse ? n - 1 - j : j];
            shift(L, k->node, k->from, k->to, 0, moved);
            if (k->text || !k->grow) continue;
            int add = (int)((i64)free * k->grow / MAX(grow, 100));
            int more = stretch(L, top, k, k->node->h + add, w, k->node->x - k->e.m[3], k->node->y - k->e.m[0]);
            for (int i = j + 1; i < n; i++) {
                part_flex_t *later = &p[s->reverse ? n - 1 - i : i];
                later->from += more;
                later->to += more;
            }
            moved += add;
        }
        return y + h;
    }
    if (free > 0) {
        int before, between;
        spread(autos ? ALONG_START : s->justify, free, n, &before, &between);
        for (int j = 0, moved = before; j < n; j++) {
            part_flex_t *k = &p[s->reverse ? n - 1 - j : j];
            if (autos && !k->text && k->node->style->margin[SIDE_TOP].kind == M_AUTO) moved += free / autos;
            shift(L, k->node, k->from, k->to, 0, moved);
            if (autos && !k->text && k->node->style->margin[SIDE_BOTTOM].kind == M_AUTO) moved += free / autos;
            moved += between;
        }
    }
    return n ? y + total : y;
}

static int flex(layout_t *L, dnode_t *top, int x, int y, int w, int h) {
    part_flex_t *p;
    int n = flex_items(L, top, w, &p);
    int bottom = top->style->down ? flex_column(L, top, p, n, x, y, w, h) : flex_row(L, top, p, n, x, y, w, h);
    kfree(p);
    return bottom;
}

static int grid_tracks(layout_t *L, dnode_t *top, int w, int gap, int *size) {
    const style_t *s = top->style;
    int n = s->ntracks;
    if (s->fill) {
        n = CLAMP((w + gap) / MAX(s->fill + gap, 1), 1, MAX_COLUMNS);
        for (int i = 0; i < n; i++) size[i] = (w - gap * (n - 1)) / n;
        return n;
    }
    if (!n) { size[0] = w; return 1; }
    int left = w - gap * (n - 1), shares = 0, at = 0;
    int least[WEB_TRACKS] = {0}, most[WEB_TRACKS] = {0};
    for (dnode_t *k = first_in(top); k; k = next_in(k, top)) {
        if (empty_text(k) || out_of_flow(k)) continue;
        int span = k->type == NODE_TEXT ? 1 : MIN(k->style->span, n), wide, narrow;
        if (at + span > n) at = 0;
        if (span == 1) {
            if (k->type == NODE_TEXT) text_widths(L, k, &wide, &narrow);
            else { widths(L, k); edges_t e = edges_of(k, w); wide = k->wide + e.m[1] + e.m[3]; narrow = k->narrow + e.m[1] + e.m[3]; }
            least[at] = MAX(least[at], narrow);
            most[at] = MAX(most[at], wide);
        }
        at = (at + span) % n;
    }
    int autos = 0;
    for (int i = 0; i < n; i++) {
        const track_t *t = &s->tracks[i];
        size[i] = t->share ? 0 : t->size.kind == M_SET ? resolve(&t->size, w) : least[i];
        shares += t->share;
        if (!t->share && t->size.kind == M_AUTO) autos++;
        left -= size[i];
    }
    for (int i = 0; i < n && left > 0; i++)
        if (!s->tracks[i].share && s->tracks[i].size.kind == M_AUTO) {
            int add = MIN(left, most[i] - least[i]);
            size[i] += add;
            left -= add;
        }
    if (shares) {
        int rest = MAX(left, 0);
        for (int i = 0; i < n; i++) if (s->tracks[i].share) size[i] = (int)((i64)rest * s->tracks[i].share / MAX(shares, 100));
    }
    else if (left > 0 && autos) for (int i = 0; i < n; i++) if (!s->tracks[i].share && s->tracks[i].size.kind == M_AUTO) size[i] += left / autos;
    return n;
}

static int grid(layout_t *L, dnode_t *top, int x, int y, int w) {
    int size[MAX_COLUMNS], gap = gap_of(&top->style->gap_x, w), gap_y = gap_of(&top->style->gap_y, w);
    int n = grid_tracks(L, top, w, gap, size);
    part_flex_t *p;
    style_t *s = top->style;
    bool down = s->down;
    s->down = true;
    int count = flex_items(L, top, w, &p), bottom = y;
    s->down = down;
    for (int i = 0; i < count;) {
        int at = 0, left = x, tallest = 0, first = i;
        while (i < count) {
            part_flex_t *k = &p[i];
            int span = k->text ? 1 : MIN(k->node->style->span, n), cell = 0;
            if (at + span > n && at) break;
            for (int c = at; c < at + span; c++) cell += size[c] + (c > at ? gap : 0);
            int how = k->text ? ALONG_STRETCH : s->justify == ALONG_CENTER && s->ntracks == 0 ? ALONG_CENTER : ALONG_STRETCH;
            k->size = k->text ? cell : used_width(L, k->node, cell, MAX(cell - k->e.m[1] - k->e.m[3], 0), how != ALONG_STRETCH);
            flex_lay(L, top, k, left, y, -1, cell, -1);
            k->main = left;
            k->least = cell;
            tallest = MAX(tallest, k->cross);
            left += cell + gap;
            at += span;
            i++;
        }
        for (int j = i - 1; j >= first; j--) {
            part_flex_t *k = &p[j];
            int how = align_for(k, s);
            if (how == ALONG_CENTER) shift(L, k->node, k->from, k->to, 0, (tallest - k->cross) / 2);
            else if (how == ALONG_END) shift(L, k->node, k->from, k->to, 0, tallest - k->cross);
            else if (!k->text && k->node->style->height.kind == M_AUTO && !replaced(k->node))
                stretch(L, top, k, tallest - k->e.m[0] - k->e.m[2], k->least, k->main, y);
        }
        bottom = y + tallest;
        y = bottom + gap_y;
    }
    kfree(p);
    return bottom;
}

typedef struct { dnode_t *node, *row; int at, col, cols, rows, from, to; } cell_t;
typedef struct {
    cell_t *cells;
    int ncells, ccells, nrows, crows, ncols;
    dnode_t **rows;
    int least[MAX_COLUMNS], most[MAX_COLUMNS], fixed[MAX_COLUMNS], part[MAX_COLUMNS], size[MAX_COLUMNS];
    int gap;
} table_t;

static void add_row(table_t *t, dnode_t *row, int *until) {
    if (t->nrows == t->crows) { t->crows = MAX(16, t->crows * 2); t->rows = krealloc(t->rows, t->crows * sizeof *t->rows); }
    t->rows[t->nrows] = row;
    int col = 0;
    for (dnode_t *c = first_in(row); c; c = next_in(c, row)) {
        if (empty_text(c) || c->type == NODE_TEXT || out_of_flow(c)) continue;
        while (col < MAX_COLUMNS && until[col] > t->nrows) col++;
        if (col >= MAX_COLUMNS) break;
        const char *cs = attr_get(c, "colspan"), *rs = attr_get(c, "rowspan");
        int cols = cs ? (int)CLAMP(atoi64(cs), 1, MAX_COLUMNS - col) : 1, rows = rs ? (int)CLAMP(atoi64(rs), 1, 1000) : 1;
        if (t->ncells == t->ccells) { t->ccells = MAX(32, t->ccells * 2); t->cells = krealloc(t->cells, t->ccells * sizeof(cell_t)); }
        t->cells[t->ncells++] = (cell_t){c, row, t->nrows, col, cols, rows, 0, 0};
        for (int i = col; i < col + cols; i++) until[i] = t->nrows + rows;
        col += cols;
        t->ncols = MAX(t->ncols, col);
    }
    t->nrows++;
}

static void table_read(layout_t *L, dnode_t *top, table_t *t) {
    int until[MAX_COLUMNS] = {0};
    memset(t, 0, sizeof *t);
    for (dnode_t *k = first_in(top); k; k = next_in(k, top)) {
        if (k->type != NODE_ELEMENT) continue;
        if (k->style->show == SHOW_ROW) add_row(t, k, until);
        else if (k->style->show == SHOW_ROWS)
            for (dnode_t *r = first_in(k); r; r = next_in(r, k)) if (r->type == NODE_ELEMENT && r->style->show == SHOW_ROW) add_row(t, r, until);
    }
    t->gap = top->style->collapse ? t->ncells && t->cells[0].node->style->border[0] ? -t->cells[0].node->style->border[0] : 0 : top->style->spacing;
    for (int pass = 0; pass < 2; pass++)
        for (int i = 0; i < t->ncells; i++) {
            const cell_t *c = &t->cells[i];
            if ((c->cols > 1) != pass) continue;
            const style_t *s = c->node->style;
            edges_t e = edges_of(c->node, 0);
            widths(L, c->node);
            int least = c->node->narrow, most = MAX(c->node->wide, least);
            if (!pass) {
                t->least[c->col] = MAX(t->least[c->col], least);
                t->most[c->col] = MAX(t->most[c->col], most);
                if (s->width.kind == M_SET && s->width.part) t->part[c->col] = MAX(t->part[c->col], s->width.part);
                else if (s->width.kind == M_SET) t->fixed[c->col] = MAX(t->fixed[c->col], MAX(s->width.px + (s->box ? 0 : e.across), least));
                continue;
            }
            int have_least = t->gap * (c->cols - 1), have_most = have_least;
            for (int k = c->col; k < c->col + c->cols; k++) { have_least += t->least[k]; have_most += t->most[k]; }
            for (int k = c->col; k < c->col + c->cols; k++) {
                if (least > have_least) t->least[k] += (least - have_least) / c->cols;
                if (most > have_most) t->most[k] += (most - have_most) / c->cols;
                t->most[k] = MAX(t->most[k], t->least[k]);
            }
        }
}

#define TABLE_WIDEST 100000

static void table_widths(layout_t *L, dnode_t *top, int *wide, int *narrow) {
    table_t t;
    table_read(L, top, &t);
    *wide = *narrow = t.ncols ? t.gap * (t.ncols + 1) : 0;
    i64 plain = 0, parts = 0, needed = 0;
    for (int i = 0; i < t.ncols; i++) {
        int size = t.fixed[i] ? t.fixed[i] : t.most[i];
        *wide += size;
        *narrow += t.least[i];
        if (!t.part[i]) { plain += size; continue; }
        parts += t.part[i];
        needed = MAX(needed, (i64)size * WHOLE / t.part[i]);
    }
    if (parts && parts < WHOLE) needed = MAX(needed, plain * WHOLE / (WHOLE - parts));
    if (parts) *wide = MAX(*wide, (int)MIN(needed, TABLE_WIDEST));
    kfree(t.cells);
    kfree(t.rows);
}

static void share_columns(table_t *t, int w) {
    int left = w - t->gap * (t->ncols + 1);
    for (int i = 0; i < t->ncols; i++) { t->size[i] = t->least[i]; left -= t->least[i]; }
    for (int pass = 0; pass < 3 && left > 0; pass++) {
        i64 wanted = 0;
        int want[MAX_COLUMNS];
        for (int i = 0; i < t->ncols; i++) {
            int goal = t->part[i] ? pass == 0 ? (int)((i64)t->part[i] * w / WHOLE) : 0 : t->fixed[i] ? pass == 1 ? t->fixed[i] : 0 : pass == 2 ? t->most[i] : 0;
            want[i] = MAX(goal - t->size[i], 0);
            wanted += want[i];
        }
        if (!wanted) continue;
        i64 give = MIN(wanted, (i64)left);
        for (int i = 0; i < t->ncols; i++) { int add = (int)(want[i] * give / wanted); t->size[i] += add; left -= add; }
    }
    if (left <= 0) return;
    i64 weight = 0;
    bool autos = false;
    for (int i = 0; i < t->ncols; i++) if (!t->fixed[i] && !t->part[i]) autos = true;
    for (int i = 0; i < t->ncols; i++) if (!autos || (!t->fixed[i] && !t->part[i])) weight += t->size[i] + 1;
    int rest = left;
    for (int i = 0; i < t->ncols; i++)
        if (!autos || (!t->fixed[i] && !t->part[i])) { int add = (int)((i64)rest * (t->size[i] + 1) / weight); t->size[i] += add; left -= add; }
    if (t->ncols) t->size[t->ncols - 1] += left;
}

static int table(layout_t *L, dnode_t *top, int x, int y, int w) {
    for (dnode_t *k = first_in(top); k; k = next_in(k, top)) {
        if (k->type != NODE_ELEMENT || k->style->show != SHOW_CAPTION) continue;
        edges_t e = edges_of(k, w);
        box(L, k, x + e.m[3], y + e.m[0], MAX(w - e.m[1] - e.m[3], 1), -1, w, -1, NULL);
        y = k->y + k->h + e.m[2];
    }
    table_t *t = kmalloc(sizeof *t);
    table_read(L, top, t);
    share_columns(t, w);
    int *tops = kcalloc((t->nrows + 2) * sizeof(int));
    int left[MAX_COLUMNS + 1], next = 0;
    left[0] = x + t->gap;
    for (int i = 0; i < t->ncols; i++) left[i + 1] = left[i] + t->size[i] + t->gap;
    y += t->nrows ? t->gap : 0;

    dnode_t *group = NULL;
    int group_slot = 0;
    for (int r = 0; r < t->nrows; r++) {
        dnode_t *row = t->rows[r], *parent = row->parent != top && row->parent->style->show == SHOW_ROWS ? row->parent : NULL;
        if (parent != group) {
            group = parent;
            group_slot = L->d->nitems;
            if (group) {
                item_add(L, ITEM_BOX, group, x, y, w, 0);
                group->x = x; group->y = y; group->w = w;
            }
        }
        tops[r] = y;
        int slot = L->d->nitems, first = next, tall = 0;
        item_add(L, ITEM_BOX, row, x, y, w, 0);
        for (; next < t->ncells && t->cells[next].at == r; next++) {
            cell_t *c = &t->cells[next];
            c->from = L->d->nitems;
            box(L, c->node, left[c->col], y, left[c->col + c->cols] - t->gap - left[c->col], -1, w, -1, NULL);
            c->to = L->d->nitems;
            if (c->rows == 1) tall = MAX(tall, c->node->h);
        }
        edges_t re = edges_of(row, w);
        tall = MAX(tall, set_height(row, -1, &re));
        for (int i = 0; i < next; i++) {
            cell_t *c = &t->cells[i];
            if (c->rows > 1 && (c->at + c->rows - 1 == r || (r == t->nrows - 1 && c->at + c->rows > r))) tall = MAX(tall, c->node->h - (y - tops[c->at]));
        }
        row->x = x; row->y = y; row->w = w; row->h = tall;
        L->d->items[slot].h = tall;
        for (int i = first; i < next; i++) if (t->cells[i].rows == 1) t->cells[i].at = r;
        y += tall + t->gap;
        tops[r + 1] = y;
        if (group) { group->h = y - t->gap - group->y; L->d->items[group_slot].h = group->h; }
    }
    for (int i = 0; i < t->ncells; i++) {
        cell_t *c = &t->cells[i];
        int end = MIN(c->at + c->rows, t->nrows), full = tops[end] - t->gap - tops[c->at], spare = full - c->node->h;
        if (spare <= 0) continue;
        int how = c->node->style->valign, dy = how == VALIGN_MIDDLE ? spare / 2 : how == VALIGN_BOTTOM ? spare : 0;
        L->d->items[c->from].h = full;
        if (dy) {
            int cx = c->node->x, cy = c->node->y;
            shift(L, c->node, c->from + 1, c->to, 0, dy);
            c->node->x = cx;
            c->node->y = cy;
        }
        c->node->h = full;
    }
    kfree(tops);
    kfree(t->cells);
    kfree(t->rows);
    kfree(t);
    return y;
}

static void number_text(int kind, int v, char *out, int size) {
    static const struct { int value; const char *s; } roman[] = {{1000, "m"}, {900, "cm"}, {500, "d"}, {400, "cd"}, {100, "c"}, {90, "xc"}, {50, "l"},
                                                                  {40, "xl"}, {10, "x"}, {9, "ix"}, {5, "v"}, {4, "iv"}, {1, "i"}};
    if (kind == MARK_ALPHA && v > 0 && v <= 26) { snprintf(out, size, "%c.", 'a' + v - 1); return; }
    if (kind != MARK_ROMAN || v <= 0 || v > 3999) { snprintf(out, size, "%d.", v); return; }
    out[0] = 0;
    for (int i = 0; i < ARRAY_LEN(roman); i++) while (v >= roman[i].value) { strlcat(out, roman[i].s, size); v -= roman[i].value; }
    strlcat(out, ".", size);
}

static void add_mark(layout_t *L, dnode_t *n, int x, int y) {
    const style_t *s = n->style;
    if (s->mark == MARK_NONE) return;
    const font_t *f = web_font(s);
    int top = y + (line_height(s, f) - f->height) / 2;
    if (s->mark < MARK_DECIMAL) {
        item_t *i = item_add(L, ITEM_MARK, n, x - 16, top + f->ascent - 8, 7, 7);
        i->color = s->color;
        i->len = s->mark;
        return;
    }
    const char *start = n->parent ? attr_get(n->parent, "start") : NULL;
    int v = start ? (int)atoi64(start) : 1;
    for (const dnode_t *k = n->prev; k; k = k->prev) if (k->tag == TAG_li) v++;
    char text[24];
    number_text(s->mark, v, text, sizeof text);
    char *kept = arena_get(&L->d->words, strlen(text) + 1);
    memcpy(kept, text, strlen(text) + 1);
    int w = gfx_text_w(f, kept);
    item_t *i = item_add(L, ITEM_TEXT, n, x - 6 - w, top, w, f->height);
    i->font = f;
    i->text = kept;
    i->len = strlen(kept);
    i->color = s->color;
}

static void sort_layers(document_t *d, int from, int to) {
    bool mixed = false;
    for (int i = from + 1; i < to; i++) if (d->items[i].layer < d->items[i - 1].layer) mixed = true;
    if (!mixed) return;
    item_t *a = d->items, *b = kmalloc((to - from) * sizeof(item_t));
    int n = to - from;
    for (int size = 1; size < n; size *= 2) {
        for (int lo = 0; lo < n; lo += size * 2) {
            int mid = MIN(lo + size, n), hi = MIN(lo + size * 2, n), i = lo, j = mid;
            for (int k = lo; k < hi; k++) b[k] = i < mid && (j >= hi || a[from + i].layer <= a[from + j].layer) ? a[from + i++] : a[from + j++];
        }
        memcpy(a + from, b, n * sizeof(item_t));
    }
    kfree(b);
}

static int contents(layout_t *L, dnode_t *n, int x, int y, int w, int h, flow_t *outer) {
    switch (n->style->show) {
    case SHOW_FLEX: case SHOW_INLINE_FLEX: return flex(L, n, x, y, w, h);
    case SHOW_GRID: return grid(L, n, x, y, w);
    case SHOW_TABLE: case SHOW_INLINE_TABLE: return table(L, n, x, y, w);
    }
    flow_t own = {0};
    bool fresh = !outer || own_flow(n);
    int bottom = children(L, n, x, y, w, h, fresh ? &own : outer, passes_margin(n, SIDE_TOP));
    if (fresh) bottom = MAX(bottom, below(&own, FLOAT_BOTH, bottom));
    kfree(own.list);
    return bottom;
}

static void cut_items(layout_t *L, int from, rect_t r) {
    for (int i = from; i < L->d->nitems; i++) {
        item_t *t = &L->d->items[i];
        if (t->fixed && !L->fixed) continue;
        t->clip = t->clipped ? rect_intersect(t->clip, r) : r;
        t->clipped = true;
    }
}

static void box(layout_t *L, dnode_t *n, int x, int y, int w, int set_h, int base, int tall, flow_t *outer) {
    const style_t *s = n->style;
    edges_t e = edges_of(n, base);
    int mark = L->nwaiting, from = L->d->nitems, old_layer = L->layer, h;
    bool placed = s->place != PLACE_STATIC, stacked = placed && s->has_z;
    if (placed) L->layer = stacked ? s->z >= 0 ? s->z * 2 + 1 : s->z * 2 : MAX(1, L->layer);
    n->x = x;
    n->y = y;
    n->w = w;
    item_add(L, ITEM_BOX, n, x, y, w, 0);
    if (s->show == SHOW_LIST) add_mark(L, n, x + e.b[3] + e.p[3], y + e.b[0] + e.p[0]);
    L->tail = 0;

    if (replaced(n)) {
        int rw;
        replaced_size(n, base, tall, &rw, &h);
        if (set_h >= 0) h = set_h;
        int kind = control_is(n) ? ITEM_CONTROL : n->tag == TAG_canvas ? ITEM_CANVAS : ITEM_PICTURE;
        item_add(L, kind, n, x + e.b[3] + e.p[3], y + e.b[0] + e.p[0], MAX(w - e.across, 0), MAX(h - e.along, 0));
    }
    else {
        int own = set_h >= 0 ? set_h : set_height(n, tall, &e);
        int inner = own >= 0 ? MAX(own - e.along, 0) : -1, cy = y + e.b[0] + e.p[0];
        int bottom = contents(L, n, x + e.b[3] + e.p[3], cy, MAX(w - e.across, 0), inner, outer), tail = L->tail;
        L->tail = 0;
        bool passes = own < 0 && passes_margin(n, SIDE_BOTTOM);
        if (passes) L->tail = tail;
        else bottom += MAX(tail, 0);
        int grown = bottom + e.p[2] + e.b[2] - y;
        h = own < 0 || (s->scroll && grown > own) || s->show == SHOW_TABLE || s->show == SHOW_CELL ? MAX(grown, own) : own;
        if (set_h < 0 || s->scroll) h = limited_height(n, h, tall, &e);
        if (bottom == cy && own < 0 && passes && h == 0) L->tail = joined(tail, 0);
        int spare = h - e.along - (bottom - cy);
        if (n->tag == TAG_button && spare > 1) shift_inside(L, n, from + 1, 0, spare / 2);
        else if (own < 0 && spare > 0 && s->show == SHOW_FLEX && L->again < AGAIN_LIMIT) {
            L->d->nitems = from;
            L->nwaiting = mark;
            L->layer = old_layer;
            L->again++;
            box(L, n, x, y, w, h, base, tall, outer);
            L->again--;
            return;
        }
    }
    n->h = h;
    L->d->items[from].h = h;
    rect_t inside = {x + e.b[3], y + e.b[0], w - e.b[1] - e.b[3], h - e.b[0] - e.b[2]};
    int tail = L->tail;
    if (placed) place_waiting(L, n, mark, inside);
    if (s->clip && !s->scroll && n->tag != TAG_body && n->tag != TAG_html) cut_items(L, from + 1, inside);
    if (stacked) {
        sort_layers(L->d, from + 1, L->d->nitems);
        for (int i = from; i < L->d->nitems; i++) L->d->items[i].layer = L->d->items[from].layer;
    }
    L->layer = old_layer;
    if (s->place == PLACE_RELATIVE) {
        int dx = s->inset[SIDE_LEFT].kind ? resolve(&s->inset[SIDE_LEFT], base) : -resolve(&s->inset[SIDE_RIGHT], base);
        int dy = s->inset[SIDE_TOP].kind ? resolve(&s->inset[SIDE_TOP], MAX(tall, 0)) : -resolve(&s->inset[SIDE_BOTTOM], MAX(tall, 0));
        shift(L, n, from, L->d->nitems, dx, dy);
    }
    L->tail = tail;
}

typedef struct { int line, wide, narrow, space; } ruler_t;

static void ruler_break(ruler_t *r) {
    r->wide = MAX(r->wide, r->line);
    r->line = r->space = 0;
}

static void ruler_add(ruler_t *r, int wide, int narrow) {
    if (r->line) r->line += r->space;
    r->space = 0;
    r->line += wide;
    r->narrow = MAX(r->narrow, narrow);
}

static void ruler_text(layout_t *L, ruler_t *r, dnode_t *n) {
    const style_t *s = n->parent->style;
    const font_t *f = web_font(s);
    bool keeps = keeps_spaces(s);
    for (const char *t = text_for(L->d, n, s); *t;) {
        const char *e = t;
        if (*t == '\n' && (keeps || s->space == SPACE_PRE_LINE)) { ruler_break(r); t++; continue; }
        if (isspace(*t) && !keeps) {
            while (isspace(*e)) e++;
            if (r->line) r->space = font_glyph(f, ' ')->adv;
            t = e;
            continue;
        }
        if (keeps) while (*e && *e != '\n') e++;
        else while (*e && !isspace(*e)) e++;
        int w = gfx_text_wn(f, t, (int)(e - t));
        ruler_add(r, w, may_wrap(s) ? MIN(w, 260) : 0);
        if (!may_wrap(s)) r->narrow = MAX(r->narrow, r->line);
        t = e;
    }
}

static void text_widths(layout_t *L, dnode_t *n, int *wide, int *narrow) {
    ruler_t r = {0};
    ruler_text(L, &r, n);
    ruler_break(&r);
    *wide = r.wide;
    *narrow = r.narrow;
}

static void ruler_inline(layout_t *L, ruler_t *r, dnode_t *n) {
    if (n->type == NODE_TEXT) { ruler_text(L, r, n); return; }
    if (out_of_flow(n)) return;
    if (n->tag == TAG_br) { ruler_break(r); return; }
    edges_t e = edges_of(n, 0);
    if (n->style->show != SHOW_INLINE || replaced(n) || floats(n)) {
        widths(L, n);
        ruler_add(r, n->wide + e.m[1] + e.m[3], n->narrow + e.m[1] + e.m[3]);
        return;
    }
    if (e.across + e.m[1] + e.m[3]) ruler_add(r, e.across + e.m[1] + e.m[3], 0);
    for (dnode_t *k = first_in(n); k; k = next_in(k, n)) ruler_inline(L, r, k);
}

static void widths(layout_t *L, dnode_t *n) {
    if (late(L)) return;
    if (n->measured == L->d->generation) return;
    n->measured = L->d->generation;
    const style_t *s = n->style;
    edges_t e = edges_of(n, 0);
    if (replaced(n)) {
        int h;
        replaced_size(n, 0, -1, &n->wide, &h);
        n->narrow = s->width.part || s->max_w.part ? MIN(n->wide, 20) : n->wide;
        return;
    }
    if (s->width.kind == M_SET && !s->width.part && s->show != SHOW_TABLE) {
        n->wide = n->narrow = limited(n, s->width.px + (s->box ? 0 : e.across), 0, &e);
        return;
    }
    int wide = 0, narrow = 0;
    if (s->show == SHOW_TABLE || s->show == SHOW_INLINE_TABLE) {
        table_widths(L, n, &wide, &narrow);
        if (s->width.kind == M_SET && !s->width.part) wide = narrow = MAX(narrow, s->width.px - (s->box ? e.across : 0));
    }
    else {
        bool row = (s->show == SHOW_FLEX || s->show == SHOW_INLINE_FLEX) && !s->down, cells = s->show == SHOW_GRID && s->ntracks > 1;
        int gap = gap_of(&s->gap_x, 0), count = 0;
        ruler_t r = {0};
        for (dnode_t *k = first_in(n); k; k = next_in(k, n)) {
            if (out_of_flow(k) || empty_text(k)) { if (!row && !cells && k->type == NODE_TEXT) ruler_inline(L, &r, k); continue; }
            if (!row && !cells && (inline_level(k) || floats(k))) { ruler_inline(L, &r, k); continue; }
            int kw, kn;
            if (k->type == NODE_TEXT) text_widths(L, k, &kw, &kn);
            else {
                edges_t ke = edges_of(k, 0);
                widths(L, k);
                kw = k->wide + ke.m[1] + ke.m[3];
                kn = k->narrow + ke.m[1] + ke.m[3];
            }
            if (cells) { wide = MAX(wide, kw); narrow = MAX(narrow, kn); }
            else if (row) {
                wide += kw + (count ? gap : 0);
                narrow = s->wrap ? MAX(narrow, kn) : narrow + kn + (count ? gap : 0);
            }
            else {
                ruler_break(&r);
                r.wide = MAX(r.wide, kw);
                r.narrow = MAX(r.narrow, kn);
            }
            count++;
        }
        if (cells) { wide = wide * s->ntracks + gap * (s->ntracks - 1); narrow = narrow * s->ntracks + gap * (s->ntracks - 1); }
        ruler_break(&r);
        wide = MAX(wide, r.wide);
        narrow = MAX(narrow, r.narrow);
    }
    n->wide = limited(n, MAX(wide, narrow) + e.across, 0, &e);
    n->narrow = limited(n, narrow + e.across, 0, &e);
}

static bool open_up(dnode_t *n) {
    bool blocks = false;
    for (dnode_t *k = n->first; k; k = k->next) {
        if (k->type != NODE_ELEMENT || !k->style || k->style->show == SHOW_NONE) continue;
        bool inside = open_up(k);
        if (k->style->show == SHOW_INLINE && inside && !replaced(k)) k->style->show = SHOW_BLOCK;
        if (k->style->show == SHOW_CONTENTS ? inside : !inline_level(k) && !k->style->side && k->style->place < PLACE_ABSOLUTE) blocks = true;
    }
    return blocks;
}

static void cover_inlines(document_t *d) {
    for (int i = 0; i < d->nitems; i++) {
        const item_t *t = &d->items[i];
        for (dnode_t *n = t->kind == ITEM_TEXT && t->node->type == NODE_TEXT ? t->node->parent : t->node->parent; n && n->style && n->style->show == SHOW_INLINE; n = n->parent) {
            rect_t r = {t->x, t->y, t->w, t->h}, have = {n->x, n->y, n->w, n->h};
            if (have.w) r = rect_union(have, r);
            n->x = r.x; n->y = r.y; n->w = r.w; n->h = r.h;
        }
    }
}

static void page_color(document_t *d, dnode_t *html) {
    dnode_t *body = doc_find_tag(d, TAG_body);
    d->back = 0xFFFFFFFF;
    if (html->style && (html->style->back >> 24)) d->back = html->style->back;
    else if (body && body->style && (body->style->back >> 24)) d->back = body->style->back;
}

void layout_page(document_t *d) {
    layout_t L = {.d = d, .until = now_ms() + TIME_LIMIT_MS};
    d->nitems = 0;
    d->generation++;
    d->page_w = d->view_w;
    d->page_h = d->view_h;
    arena_free(&d->words);
    dnode_t *html = d->root->first;
    while (html && (html->type != NODE_ELEMENT || !html->style || html->style->show == SHOW_NONE)) html = html->next;
    if (!html) return;
    page_color(d, html);
    open_up(html);
    if (html->style->show != SHOW_FLEX && html->style->show != SHOW_GRID) html->style->show = SHOW_BLOCK;
    edges_t e = edges_of(html, d->view_w);
    int w = used_width(&L, html, d->view_w, d->view_w - e.m[1] - e.m[3], false);
    box(&L, html, e.m[3], e.m[0], w, -1, d->view_w, d->view_h, NULL);
    place_waiting(&L, NULL, 0, R(0, 0, d->view_w, d->view_h));
    kfree(L.waiting);

    for (int i = 0; i < d->nitems; i++) {
        const item_t *t = &d->items[i];
        if (t->fixed || (!t->w && t->kind == ITEM_BOX)) continue;
        int right = t->x + t->w, bottom = t->y + t->h;
        if (t->clipped) { right = MIN(right, t->clip.x + t->clip.w); bottom = MIN(bottom, t->clip.y + t->clip.h); }
        d->page_w = MAX(d->page_w, right);
        d->page_h = MAX(d->page_h, bottom);
    }
    d->page_h = MAX(d->page_h, html->y + html->h + e.m[2]);
    cover_inlines(d);
    sort_layers(d, 0, d->nitems);
}

void doc_refresh(document_t *d) {
    if (d->dirty & DIRTY_STYLE) css_update(d);
    if (d->dirty) layout_page(d);
    d->dirty = 0;
}

dnode_t *page_hit(document_t *d, int x, int y, int scroll) {
    for (int i = d->nitems - 1; i >= 0; i--) {
        const item_t *t = &d->items[i];
        int py = t->fixed ? y : y + scroll;
        if (t->clipped && !rect_has(t->clip, x, py)) continue;
        if (!rect_has(R(t->x, t->y, t->w, t->h), x, py)) continue;
        dnode_t *n = t->node->type == NODE_TEXT ? t->node->parent : t->node;
        if (n->style && n->style->hide) continue;
        return n;
    }
    return doc_find_tag(d, TAG_body);
}
