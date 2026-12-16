#include "gamma.h"

u32 *bb;
int scr_w, scr_h;
static u8 *fb;
static u32 pitch, bpp;
static bool fast32;
static rect_t clip;

#define CW 18
#define CH 24
typedef struct { u8 px[CH][CW]; int hx, hy, w, h; } cursor_t;
static cursor_t cursors[5];
static int cur_x = -100, cur_y = -100, cur_shape = CUR_ARROW;

static const char *arrow_art[] = {
    "X", "XX", "X.X", "X..X", "X...X", "X....X", "X.....X", "X......X", "X.......X", "X........X",
    "X.....XXXXX", "X..X..X", "X.X X..X", "XX  X..X", "X    X..X", "     X..X", "      X..X",
    "      X..X", "       XX", 0};
static const char *hand_art[] = {
    "    XX", "   X..X", "   X..X", "   X..X", "   X..XXX", "   X..X..XXX", "   X..X..X..XX",
    "XX X..X..X..X.X", "X..X..........X", "X.............X", " X............X", "  X...........X",
    "  X..........X", "   X.........X", "   X........X", "    X.......X", "    XXXXXXXXX", 0};
static const char *text_art[] = {
    ".XX.XX.", " ..X.. ", "  .X.  ", "  .X.  ", "  .X.  ", "  .X.  ", "  .X.  ", "  .X.  ",
    "  .X.  ", "  .X.  ", "  .X.  ", "  .X.  ", "  .X.  ", "  .X.  ", " ..X.. ", ".XX.XX.", 0};
static const char *size_art[] = {
    "XXXXXXX    ", "X.....X    ", "X....X     ", "X.....X    ", "X..X...X   ", "X.X X...X  ",
    "XX   X...X ", "     X...X XX", "      X...X.X", "       X....X", "        X...X", "       X....X",
    "      X.....X", "      XXXXXXX", 0};
static const char *move_art[] = {
    "      X      ", "     X.X     ", "    X...X    ", "   XXX.XXX   ", "  X  X.X  X  ",
    " XX  X.X  XX ", "X..XXX.XXX..X", "X...........X", "X..XXX.XXX..X", " XX  X.X  XX ",
    "  X  X.X  X  ", "   XXX.XXX   ", "    X...X    ", "     X.X     ", "      X      ", 0};

static void make_cursor(cursor_t *c, const char **art, int hx, int hy) {
    memset(c, 0, sizeof *c);
    c->hx = hx; c->hy = hy;
    for (int y = 0; art[y] && y < CH; y++) {
        for (int x = 0; art[y][x] && x < CW; x++) {
            char ch = art[y][x];
            c->px[y][x] = ch == 'X' ? 1 : ch == '.' ? 2 : 0;
            if (x + 1 > c->w) c->w = x + 1;
        }
        c->h = y + 1;
    }
}

void gfx_init(void) {
    scr_w = boot.fb_w;
    scr_h = boot.fb_h;
    fb = (u8 *)(uptr)boot.fb_addr;
    pitch = boot.fb_pitch;
    bpp = boot.fb_bpp;
    fast32 = bpp == 32 && boot.r_pos == 16 && boot.g_pos == 8 && boot.b_pos == 0;
    bb = kmalloc((usize)scr_w * scr_h * 4);
    clip = R(0, 0, scr_w, scr_h);
    make_cursor(&cursors[CUR_ARROW], arrow_art, 0, 0);
    make_cursor(&cursors[CUR_HAND], hand_art, 5, 0);
    make_cursor(&cursors[CUR_TEXT], text_art, 3, 8);
    make_cursor(&cursors[CUR_SIZE], size_art, 6, 6);
    make_cursor(&cursors[CUR_MOVE], move_art, 6, 7);
}

rect_t rect_intersect(rect_t a, rect_t b) {
    int x0 = MAX(a.x, b.x), y0 = MAX(a.y, b.y);
    int x1 = MIN(a.x + a.w, b.x + b.w), y1 = MIN(a.y + a.h, b.y + b.h);
    if (x1 <= x0 || y1 <= y0) return R(0, 0, 0, 0);
    return R(x0, y0, x1 - x0, y1 - y0);
}
rect_t rect_union(rect_t a, rect_t b) {
    if (rect_empty(a)) return b;
    if (rect_empty(b)) return a;
    int x0 = MIN(a.x, b.x), y0 = MIN(a.y, b.y);
    int x1 = MAX(a.x + a.w, b.x + b.w), y1 = MAX(a.y + a.h, b.y + b.h);
    return R(x0, y0, x1 - x0, y1 - y0);
}

void gfx_set_clip(rect_t r) { clip = rect_intersect(r, R(0, 0, scr_w, scr_h)); }
rect_t gfx_get_clip(void) { return clip; }

static inline u32 blend(u32 d, u32 s, u32 a) {
    u32 ia = 255 - a;
    u32 rb = ((s & 0xFF00FF) * a + (d & 0xFF00FF) * ia + 0x800080) >> 8;
    u32 g = ((s & 0x00FF00) * a + (d & 0x00FF00) * ia + 0x008000) >> 8;
    return (rb & 0xFF00FF) | (g & 0x00FF00);
}

void gfx_fill(int x, int y, int w, int h, u32 c) {
    rect_t r = rect_intersect(R(x, y, w, h), clip);
    if (rect_empty(r)) return;
    for (int j = 0; j < r.h; j++) {
        u32 *p = bb + (usize)(r.y + j) * scr_w + r.x;
        usize n = r.w;
        fill32(p, c, n);
    }
}
void gfx_fill_blend(int x, int y, int w, int h, u32 c, int a) {
    rect_t r = rect_intersect(R(x, y, w, h), clip);
    for (int j = 0; j < r.h; j++) {
        u32 *p = bb + (usize)(r.y + j) * scr_w + r.x;
        for (int i = 0; i < r.w; i++) p[i] = blend(p[i], c, a);
    }
}
void gfx_hline(int x, int y, int w, u32 c) { gfx_fill(x, y, w, 1, c); }
void gfx_vline(int x, int y, int h, u32 c) { gfx_fill(x, y, 1, h, c); }
void gfx_rect(int x, int y, int w, int h, u32 c) {
    gfx_hline(x, y, w, c); gfx_hline(x, y + h - 1, w, c);
    gfx_vline(x, y, h, c); gfx_vline(x + w - 1, y, h, c);
}
void gfx_pixel(int x, int y, u32 c) { if (rect_has(clip, x, y)) bb[(usize)y * scr_w + x] = c; }
void gfx_line(int x0, int y0, int x1, int y1, u32 c) {
    int dx = x1 > x0 ? x1 - x0 : x0 - x1, sx = x0 < x1 ? 1 : -1;
    int dy = y1 > y0 ? y0 - y1 : y1 - y0, sy = y0 < y1 ? 1 : -1;
    int err = dx + dy;
    for (;;) {
        gfx_pixel(x0, y0, c);
        if (x0 == x1 && y0 == y1) break;
        int e2 = 2 * err;
        if (e2 >= dy) { err += dy; x0 += sx; }
        if (e2 <= dx) { err += dx; y0 += sy; }
    }
}
void gfx_disc(int cx, int cy, int r, u32 c) {
    for (int y = -r; y <= r; y++) {
        int w = 0;
        while ((w + 1) * (w + 1) + y * y <= r * r) w++;
        gfx_hline(cx - w, cy + y, 2 * w + 1, c);
    }
}
void gfx_bevel_out(int x, int y, int w, int h) {
    gfx_hline(x, y, w, C_WHITE);
    gfx_vline(x, y, h, C_WHITE);
    gfx_hline(x, y + h - 1, w, C_DARK);
    gfx_vline(x + w - 1, y, h, C_DARK);
    gfx_hline(x + 1, y + h - 2, w - 2, C_SHADOW);
    gfx_vline(x + w - 2, y + 1, h - 2, C_SHADOW);
}
void gfx_bevel_pressed(int x, int y, int w, int h) {
    gfx_hline(x, y, w, C_DARK);
    gfx_vline(x, y, h, C_DARK);
    gfx_hline(x + 1, y + 1, w - 2, C_SHADOW);
    gfx_vline(x + 1, y + 1, h - 2, C_SHADOW);
    gfx_hline(x, y + h - 1, w, C_WHITE);
    gfx_vline(x + w - 1, y, h, C_WHITE);
}
void gfx_bevel_in(int x, int y, int w, int h) {
    gfx_hline(x, y, w, C_SHADOW);
    gfx_vline(x, y, h, C_SHADOW);
    gfx_hline(x + 1, y + 1, w - 2, C_DARK);
    gfx_vline(x + 1, y + 1, h - 2, C_DARK);
    gfx_hline(x, y + h - 1, w, C_WHITE);
    gfx_vline(x + w - 1, y, h, C_WHITE);
}
void gfx_bevel_thin_in(int x, int y, int w, int h) {
    gfx_hline(x, y, w, C_SHADOW);
    gfx_vline(x, y, h, C_SHADOW);
    gfx_hline(x, y + h - 1, w, C_WHITE);
    gfx_vline(x + w - 1, y, h, C_WHITE);
}

void gfx_icon(const icon_t *ic, int x, int y) {
    rect_t r = rect_intersect(R(x, y, ic->w, ic->h), clip);
    for (int j = r.y; j < r.y + r.h; j++) {
        const u32 *s = ic->px + (j - y) * ic->w;
        u32 *d = bb + (usize)j * scr_w;
        for (int i = r.x; i < r.x + r.w; i++) {
            u32 p = s[i - x], a = p >> 24;
            if (a == 255) d[i] = p & 0xFFFFFF;
            else if (a) d[i] = blend(d[i], p, a);
        }
    }
}
void gfx_mask(const mask_t *m, int x, int y, u32 c) {
    rect_t r = rect_intersect(R(x, y, m->w, m->h), clip);
    for (int j = r.y; j < r.y + r.h; j++) {
        const u8 *s = m->a + (j - y) * m->w;
        u32 *d = bb + (usize)j * scr_w;
        for (int i = r.x; i < r.x + r.w; i++) {
            u32 a = s[i - x];
            if (a == 255) d[i] = c;
            else if (a) d[i] = blend(d[i], c, a);
        }
    }
}
void gfx_blit(const u32 *src, int sw, int sx, int sy, int x, int y, int w, int h) {
    rect_t r = rect_intersect(R(x, y, w, h), clip);
    for (int j = r.y; j < r.y + r.h; j++)
        memcpy(bb + (usize)j * scr_w + r.x, src + (usize)(sy + j - y) * sw + sx + (r.x - x), r.w * 4);
}

const glyph_t *font_glyph(const font_t *f, u32 cp) {
    if (cp >= 32 && cp < 127) return &f->g[cp - 32];
    if (cp == '\t') return &f->g[0];
    int lo = 95, hi = f->count - 1;
    while (lo <= hi) {
        int mid = (lo + hi) / 2;
        if (f->g[mid].cp == cp) return &f->g[mid];
        if (f->g[mid].cp < cp) lo = mid + 1;
        else hi = mid - 1;
    }
    return &f->g['?' - 32];
}
int gfx_text_n(const font_t *f, int x, int y, const char *s, int n, u32 c) {
    const char *e = s + n;
    while (s < e && *s) {
        u32 cp = utf8_next(&s);
        const glyph_t *g = font_glyph(f, cp);
        if (g->w && x + g->xoff < clip.x + clip.w && x + g->xoff + g->w > clip.x) {
            int gx = x + g->xoff, gy = y + g->yoff;
            rect_t r = rect_intersect(R(gx, gy, g->w, g->h), clip);
            const u8 *a = f->a + g->off;
            for (int j = r.y; j < r.y + r.h; j++) {
                const u8 *row = a + (j - gy) * g->w;
                u32 *d = bb + (usize)j * scr_w;
                for (int i = r.x; i < r.x + r.w; i++) {
                    u32 al = row[i - gx];
                    if (al == 255) d[i] = c;
                    else if (al) d[i] = blend(d[i], c, al);
                }
            }
        }
        x += g->adv;
    }
    return x;
}
int gfx_text(const font_t *f, int x, int y, const char *s, u32 c) { return gfx_text_n(f, x, y, s, 1 << 30, c); }
int gfx_text_wn(const font_t *f, const char *s, int n) {
    int w = 0;
    const char *e = s + n;
    while (s < e && *s) w += font_glyph(f, utf8_next(&s))->adv;
    return w;
}
int gfx_text_w(const font_t *f, const char *s) { return gfx_text_wn(f, s, 1 << 30); }
int gfx_text_fit(const font_t *f, const char *s, int maxw) {
    int w = 0;
    const char *p = s;
    while (*p) {
        const char *q = p;
        int a = font_glyph(f, utf8_next(&q))->adv;
        if (w + a > maxw) break;
        w += a;
        p = q;
    }
    return (int)(p - s);
}
void gfx_text_center(const font_t *f, int x, int y, int w, const char *s, u32 c) {
    gfx_text(f, x + (w - gfx_text_w(f, s)) / 2, y, s, c);
}
void gfx_text_ellipsis(const font_t *f, int x, int y, int maxw, const char *s, u32 c) {
    if (gfx_text_w(f, s) <= maxw) { gfx_text(f, x, y, s, c); return; }
    int dots = gfx_text_w(f, "\xE2\x80\xA6");
    int n = gfx_text_fit(f, s, maxw - dots);
    x = gfx_text_n(f, x, y, s, n, c);
    gfx_text(f, x, y, "\xE2\x80\xA6", c);
}

static inline void put_fb(int x, int y, u32 c) {
    u8 *p = fb + (usize)y * pitch;
    u32 r = c >> 16 & 255, g = c >> 8 & 255, b = c & 255;
    if (bpp == 32) {
        ((u32 *)p)[x] = (r >> (8 - boot.r_size)) << boot.r_pos | (g >> (8 - boot.g_size)) << boot.g_pos |
                        (b >> (8 - boot.b_size)) << boot.b_pos;
    } else if (bpp == 24) {
        u32 v = r << boot.r_pos | g << boot.g_pos | b << boot.b_pos;
        p += x * 3; p[0] = v; p[1] = v >> 8; p[2] = v >> 16;
    } else {
        ((u16 *)p)[x] = (r >> (8 - boot.r_size)) << boot.r_pos | (g >> (8 - boot.g_size)) << boot.g_pos |
                        (b >> (8 - boot.b_size)) << boot.b_pos;
    }
}

void gfx_present(rect_t r) {
    r = rect_intersect(r, R(0, 0, scr_w, scr_h));
    if (rect_empty(r)) return;
    for (int j = r.y; j < r.y + r.h; j++) {
        u32 *s = bb + (usize)j * scr_w + r.x;
        if (fast32) {
            memcpy(fb + (usize)j * pitch + r.x * 4, s, r.w * 4);
        } else {
            for (int i = 0; i < r.w; i++) put_fb(r.x + i, j, s[i]);
        }
    }
    if (cur_shape == CUR_NONE) return;
    cursor_t *c = &cursors[cur_shape];
    rect_t cr = rect_intersect(R(cur_x - c->hx, cur_y - c->hy, c->w, c->h), r);
    for (int j = cr.y; j < cr.y + cr.h; j++)
        for (int i = cr.x; i < cr.x + cr.w; i++) {
            u8 v = c->px[j - (cur_y - c->hy)][i - (cur_x - c->hx)];
            if (v) put_fb(i, j, v == 1 ? C_BLACK : C_WHITE);
        }
}

static rect_t cursor_rect(void) {
    if (cur_shape == CUR_NONE) return R(0, 0, 0, 0);
    cursor_t *c = &cursors[cur_shape];
    return R(cur_x - c->hx, cur_y - c->hy, c->w, c->h);
}
void gfx_set_cursor(int x, int y, int shape) {
    rect_t old = cursor_rect();
    cur_x = x; cur_y = y; cur_shape = shape;
    gfx_present(old);
    gfx_present(cursor_rect());
}
void gfx_move_cursor(int x, int y) { gfx_set_cursor(x, y, cur_shape); }

u8 *rle_decode(const rlemask_t *m) {
    usize n = (usize)m->w * m->h, o = 0;
    u8 *out = kmalloc(n);
    const u8 *p = m->rle;
    while (o < n) {
        u8 t = *p++;
        if (t < 0x80) { int c = t + 1; while (c-- && o < n) out[o++] = 0; }
        else if (t < 0xC0) { int c = t - 0x80 + 1; while (c-- && o < n) out[o++] = 255; }
        else { int c = t - 0xC0 + 1; while (c-- && o < n) out[o++] = *p++; }
    }
    return out;
}

void gfx_mask_scaled(const u8 *a, int aw, int ah, int x, int y, int w, int h, u32 c, int alpha) {
    if (w <= 0 || h <= 0) return;
    rect_t r = rect_intersect(R(x, y, w, h), clip);
    u32 sx = ((u32)aw << 16) / w, sy = ((u32)ah << 16) / h;
    for (int j = r.y; j < r.y + r.h; j++) {
        u32 fy = (u32)(j - y) * sy;
        int y0 = fy >> 16, y1 = MIN(y0 + 1, ah - 1);
        u32 wy = (fy >> 8) & 255;
        u32 *d = bb + (usize)j * scr_w;
        for (int i = r.x; i < r.x + r.w; i++) {
            u32 fx = (u32)(i - x) * sx;
            int x0 = fx >> 16, x1 = MIN(x0 + 1, aw - 1);
            u32 wx = (fx >> 8) & 255;
            u32 top = a[y0 * aw + x0] * (256 - wx) + a[y0 * aw + x1] * wx;
            u32 bot = a[y1 * aw + x0] * (256 - wx) + a[y1 * aw + x1] * wx;
            u32 v = ((top >> 8) * (256 - wy) + (bot >> 8) * wy) >> 8;
            v = v * alpha / 255;
            if (v >= 255) d[i] = c;
            else if (v) d[i] = blend(d[i], c, v);
        }
    }
}

static u32 isqrt(u32 n) {
    u32 r = 0, b = 1u << 30;
    while (b > n) b >>= 2;
    while (b) { if (n >= r + b) { n -= r + b; r = (r >> 1) + b; } else r >>= 1; b >>= 2; }
    return r;
}

void gfx_disc_aa(int cx, int cy, int rad, u32 c) {
    rect_t rr = rect_intersect(R(cx - rad - 1, cy - rad - 1, 2 * rad + 3, 2 * rad + 3), clip);
    for (int j = rr.y; j < rr.y + rr.h; j++) {
        u32 *d = bb + (usize)j * scr_w;
        for (int i = rr.x; i < rr.x + rr.w; i++) {
            int dx = i - cx, dy = j - cy;
            int dist = isqrt((u32)((dx * dx + dy * dy) * 256));
            int cov = rad * 16 + 8 - dist;
            if (cov >= 16) d[i] = c;
            else if (cov > 0) d[i] = blend(d[i], c, cov * 16);
        }
    }
}
void gfx_ring(int cx, int cy, int rad, int thick, u32 c) {
    rect_t rr = rect_intersect(R(cx - rad - 1, cy - rad - 1, 2 * rad + 3, 2 * rad + 3), clip);
    int ro = rad * 16, ri = (rad - thick) * 16;
    for (int j = rr.y; j < rr.y + rr.h; j++) {
        u32 *d = bb + (usize)j * scr_w;
        int dy = j - cy;
        for (int i = rr.x; i < rr.x + rr.w; i++) {
            int dx = i - cx;
            int dist = isqrt((u32)((dx * dx + dy * dy) * 256));
            int a = ro + 8 - dist, b = dist - ri + 8;
            int cov = MIN(a, b);
            if (cov >= 16) d[i] = c;
            else if (cov > 0) d[i] = blend(d[i], c, cov * 16);
        }
    }
}

static u32 *saved_bb;
static int saved_w, saved_h;
static rect_t saved_clip;
void gfx_target(u32 *buf, int w, int h) {
    if (buf) {
        if (!saved_bb) { saved_bb = bb; saved_w = scr_w; saved_h = scr_h; saved_clip = clip; }
        bb = buf; scr_w = w; scr_h = h; clip = R(0, 0, w, h);
    } else if (saved_bb) {
        bb = saved_bb; scr_w = saved_w; scr_h = saved_h; clip = saved_clip;
        saved_bb = NULL;
    }
}
