#include "css.h"

#define THOUSAND 1000
#define ROOT_FONT 16
#define MAX_MATCHES 200
#define VALUE_MAX 2048
#define FAR_AWAY 100000

static const struct { const char *name; u32 color; } color_names[] = {
    {"aqua", 0x00FFFF}, {"aliceblue", 0xF0F8FF}, {"antiquewhite", 0xFAEBD7}, {"aquamarine", 0x7FFFD4}, {"azure", 0xF0FFFF}, {"beige", 0xF5F5DC},
    {"black", 0x000000}, {"blue", 0x0000FF}, {"blueviolet", 0x8A2BE2}, {"brown", 0xA52A2A}, {"burlywood", 0xDEB887}, {"cadetblue", 0x5F9EA0},
    {"chocolate", 0xD2691E}, {"coral", 0xFF7F50}, {"cornflowerblue", 0x6495ED}, {"cornsilk", 0xFFF8DC}, {"crimson", 0xDC143C}, {"cyan", 0x00FFFF},
    {"darkblue", 0x00008B}, {"darkcyan", 0x008B8B}, {"darkgray", 0xA9A9A9}, {"darkgreen", 0x006400}, {"darkgrey", 0xA9A9A9}, {"darkorange", 0xFF8C00},
    {"darkred", 0x8B0000}, {"darkslategray", 0x2F4F4F}, {"deeppink", 0xFF1493}, {"deepskyblue", 0x00BFFF}, {"dimgray", 0x696969},
    {"dodgerblue", 0x1E90FF}, {"firebrick", 0xB22222}, {"floralwhite", 0xFFFAF0}, {"forestgreen", 0x228B22}, {"fuchsia", 0xFF00FF},
    {"gainsboro", 0xDCDCDC}, {"ghostwhite", 0xF8F8FF}, {"gold", 0xFFD700}, {"goldenrod", 0xDAA520}, {"gray", 0x808080}, {"green", 0x008000},
    {"greenyellow", 0xADFF2F}, {"grey", 0x808080}, {"honeydew", 0xF0FFF0}, {"hotpink", 0xFF69B4}, {"indianred", 0xCD5C5C}, {"indigo", 0x4B0082},
    {"ivory", 0xFFFFF0}, {"khaki", 0xF0E68C}, {"lavender", 0xE6E6FA}, {"lightblue", 0xADD8E6}, {"lightcyan", 0xE0FFFF}, {"lightgray", 0xD3D3D3},
    {"lightgreen", 0x90EE90}, {"lightgrey", 0xD3D3D3}, {"lightpink", 0xFFB6C1}, {"lightskyblue", 0x87CEFA}, {"lightyellow", 0xFFFFE0}, {"lime", 0x00FF00},
    {"limegreen", 0x32CD32}, {"linen", 0xFAF0E6}, {"magenta", 0xFF00FF}, {"maroon", 0x800000}, {"mediumblue", 0x0000CD}, {"midnightblue", 0x191970},
    {"mintcream", 0xF5FFFA}, {"moccasin", 0xFFE4B5}, {"navy", 0x000080}, {"olive", 0x808000}, {"orange", 0xFFA500}, {"orangered", 0xFF4500},
    {"orchid", 0xDA70D6}, {"palegreen", 0x98FB98}, {"peachpuff", 0xFFDAB9}, {"pink", 0xFFC0CB}, {"plum", 0xDDA0DD}, {"purple", 0x800080},
    {"rebeccapurple", 0x663399}, {"red", 0xFF0000}, {"royalblue", 0x4169E1}, {"salmon", 0xFA8072}, {"seagreen", 0x2E8B57}, {"silver", 0xC0C0C0},
    {"skyblue", 0x87CEEB}, {"slateblue", 0x6A5ACD}, {"slategray", 0x708090}, {"snow", 0xFFFAFA}, {"springgreen", 0x00FF7F}, {"steelblue", 0x4682B4},
    {"tan", 0xD2B48C}, {"teal", 0x008080}, {"thistle", 0xD8BFD8}, {"tomato", 0xFF6347}, {"turquoise", 0x40E0D0}, {"violet", 0xEE82EE},
    {"wheat", 0xF5DEB3}, {"white", 0xFFFFFF}, {"whitesmoke", 0xF5F5F5}, {"yellow", 0xFFFF00}, {"yellowgreen", 0x9ACD32}};

typedef struct { int font, view_w, view_h; } units_t;
typedef struct { i64 px, part; bool plain; } sum_t;

static i64 decimal(const char **s, bool *ok) {
    i64 v = 0, unit = THOUSAND / 10;
    bool minus = **s == '-';
    if (minus || **s == '+') ++*s;
    *ok = isdigit(**s) || (**s == '.' && isdigit((*s)[1]));
    while (isdigit(**s)) { if (v < 100000000) v = v * 10 + **s - '0'; ++*s; }
    v *= THOUSAND;
    if (**s == '.' && isdigit((*s)[1])) for (++*s; isdigit(**s); ++*s) { v += (**s - '0') * unit; unit /= 10; }
    return minus ? -v : v;
}

static bool unit_of(const char **s, const units_t *u, i64 v, sum_t *out) {
    static const struct { const char *name; int scale; } fixed[] = {
        {"px", 1000}, {"pt", 1333}, {"pc", 16000}, {"cm", 37795}, {"mm", 3780}, {"in", 96000}};
    int n = 0;
    while (isalpha((*s)[n])) n++;
    const char *name = *s;
    *out = (sum_t){0, 0, false};
    if (**s == '%') { out->part = v; ++*s; return true; }
    *s += n;
    if (!n) { out->px = v; out->plain = true; return true; }
    for (int i = 0; i < ARRAY_LEN(fixed); i++) if (n == 2 && !strncasecmp(name, fixed[i].name, 2)) { out->px = v * fixed[i].scale / THOUSAND; return true; }
    if (n == 2 && !strncasecmp(name, "em", 2)) out->px = v * u->font;
    else if (n == 3 && !strncasecmp(name, "rem", 3)) out->px = v * ROOT_FONT;
    else if (n == 2 && (!strncasecmp(name, "ch", 2) || !strncasecmp(name, "ex", 2))) out->px = v * u->font / 2;
    else if (tolower(name[n - 1]) == 'w' && (n == 2 || n == 3)) out->px = v * u->view_w / 100;
    else if (tolower(name[n - 1]) == 'h' && (n == 2 || n == 3)) out->px = v * u->view_h / 100;
    else if (n == 4 && !strncasecmp(name, "vmin", 4)) out->px = v * MIN(u->view_w, u->view_h) / 100;
    else if (n == 4 && !strncasecmp(name, "vmax", 4)) out->px = v * MAX(u->view_w, u->view_h) / 100;
    else return false;
    return true;
}

static void spaces(const char **s) { while (isspace(**s)) ++*s; }
static bool add_up(const char **s, const units_t *u, sum_t *out, int depth);

static i64 rough(const sum_t *v, const units_t *u) { return v->px + v->part * u->view_w / 100; }

static bool one_value(const char **s, const units_t *u, sum_t *out, int depth) {
    spaces(s);
    if (depth > 12) return false;
    static const char *const calls[] = {"calc(", "min(", "max(", "clamp("};
    int call = -1;
    for (int i = 0; i < ARRAY_LEN(calls); i++) if (!strncasecmp(*s, calls[i], strlen(calls[i]))) call = i;
    if (call >= 0 || **s == '(') {
        *s += call >= 0 ? strlen(calls[call]) : 1;
        sum_t v[3] = {0};
        int count = 0;
        for (;;) {
            if (!add_up(s, u, &v[MIN(count, 2)], depth + 1)) return false;
            if (count == 1 && call == 1 && rough(&v[1], u) < rough(&v[0], u)) v[0] = v[1];
            if (count == 1 && call == 2 && rough(&v[1], u) > rough(&v[0], u)) v[0] = v[1];
            if ((call == 1 || call == 2) && count == 1) count = 0;
            count++;
            spaces(s);
            if (**s != ',') break;
            ++*s;
        }
        if (**s == ')') ++*s;
        if (call == 3 && count >= 3) *out = rough(&v[1], u) < rough(&v[0], u) ? v[0] : rough(&v[1], u) > rough(&v[2], u) ? v[2] : v[1];
        else *out = v[0];
        return true;
    }
    bool ok;
    i64 v = decimal(s, &ok);
    return ok && unit_of(s, u, v, out);
}

static bool product(const char **s, const units_t *u, sum_t *out, int depth) {
    if (!one_value(s, u, out, depth)) return false;
    for (;;) {
        spaces(s);
        char op = **s;
        if (op != '*' && op != '/') return true;
        ++*s;
        sum_t by;
        if (!one_value(s, u, &by, depth)) return false;
        if (op == '/') {
            if (!by.plain || !by.px) return false;
            out->px = out->px * THOUSAND / by.px;
            out->part = out->part * THOUSAND / by.px;
        } else {
            if (!by.plain) { sum_t swap = *out; *out = by; by = swap; }
            if (!by.plain) return false;
            out->px = out->px * by.px / THOUSAND;
            out->part = out->part * by.px / THOUSAND;
        }
    }
}

static bool add_up(const char **s, const units_t *u, sum_t *out, int depth) {
    if (!product(s, u, out, depth)) return false;
    for (;;) {
        spaces(s);
        char op = **s;
        if (op != '+' && op != '-') return true;
        ++*s;
        sum_t more;
        if (!product(s, u, &more, depth)) return false;
        out->px += op == '+' ? more.px : -more.px;
        out->part += op == '+' ? more.part : -more.part;
        out->plain = out->plain && more.plain;
    }
}

static int rounded(i64 v) {
    i64 r = v >= 0 ? (v + THOUSAND / 2) / THOUSAND : -((-v + THOUSAND / 2) / THOUSAND);
    return (int)CLAMP(r, -10000000, 10000000);
}

static bool measure(const char *v, const units_t *u, measure_t *out) {
    if (!strncasecmp(v, "auto", 4) || !strncasecmp(v, "none", 4) || !strncasecmp(v, "normal", 6)) { *out = (measure_t){0, 0, M_AUTO}; return true; }
    if (strstr(v, "-content")) { *out = (measure_t){0, 0, M_AUTO}; return true; }
    sum_t sum;
    if (!one_value(&v, u, &sum, 0)) return false;
    *out = (measure_t){rounded(sum.px), (int)CLAMP(sum.part, -10000000, 10000000), M_SET};
    if (!out->px && sum.px > 0) out->px = 1;
    return true;
}

static int part_of_color(const char **s, int whole) {
    bool ok;
    while (isspace(**s) || **s == ',' || **s == '/') ++*s;
    i64 v = decimal(s, &ok);
    if (**s == '%') { ++*s; v = v * whole / 100; }
    while (isalpha(**s)) ++*s;
    return ok ? rounded(v) : 0;
}

static int hue_part(int p, int q, int h) {
    h = (h + 360) % 360;
    if (h < 60) return p + (q - p) * h / 60;
    if (h < 180) return q;
    if (h < 240) return p + (q - p) * (240 - h) / 60;
    return p;
}

static u32 from_hue(int h, int s, int l) {
    s = CLAMP(s, 0, 100) * 10;
    l = CLAMP(l, 0, 100) * 10;
    int q = l < 500 ? l * (1000 + s) / 1000 : l + s - l * s / 1000, p = 2 * l - q;
    h = ((h % 360) + 360) % 360;
    return (u32)(hue_part(p, q, h + 120) * 255 / 1000) << 16 | (u32)(hue_part(p, q, h) * 255 / 1000) << 8 | (u32)(hue_part(p, q, h - 120) * 255 / 1000);
}

static bool hex_color(const char *v, u32 *out) {
    u32 c = 0;
    int n = 0;
    for (; isalnum(v[n]) && n < 9; n++) {
        int d = isdigit(v[n]) ? v[n] - '0' : tolower(v[n]) - 'a' + 10;
        if (d > 15) return false;
        c = c * 16 + d;
    }
    if (n == 3) c = c << 4 | 15;
    if (n == 3 || n == 4) {
        *out = (c & 15) * 0x11000000 | (c >> 12 & 15) * 0x110000 | (c >> 8 & 15) * 0x1100 | (c >> 4 & 15) * 0x11;
        return true;
    }
    if (n == 6) { *out = 0xFF000000 | c; return true; }
    if (n == 8) { *out = c << 24 | c >> 8; return true; }
    return false;
}

bool css_color(const char *v, u32 *out) {
    spaces(&v);
    if (*v == '#') return hex_color(v + 1, out);
    bool rgb = !strncasecmp(v, "rgb", 3), hsl = !strncasecmp(v, "hsl", 3);
    if (rgb || hsl) {
        v = strchr(v, '(');
        if (!v) return false;
        v++;
        int whole = rgb ? 255 : 100;
        int a = part_of_color(&v, rgb ? 255 : 360), b = part_of_color(&v, whole), c = part_of_color(&v, whole), alpha = 255;
        while (isspace(*v)) v++;
        if (*v == ',' || *v == '/') {
            v++;
            spaces(&v);
            bool ok;
            i64 k = decimal(&v, &ok);
            alpha = ok ? (int)CLAMP(*v == '%' ? k * 255 / 100000 : k * 255 / THOUSAND, 0, 255) : 255;
        }
        u32 color = rgb ? (u32)CLAMP(a, 0, 255) << 16 | (u32)CLAMP(b, 0, 255) << 8 | (u32)CLAMP(c, 0, 255) : from_hue(a, b, c);
        *out = (u32)alpha << 24 | color;
        return true;
    }
    int n = 0;
    while (isalpha(v[n])) n++;
    if (n == 11 && !strncasecmp(v, "transparent", 11)) { *out = 0; return true; }
    for (int i = 0; i < ARRAY_LEN(color_names); i++)
        if (!strncasecmp(v, color_names[i].name, n) && n && !color_names[i].name[n]) { *out = 0xFF000000 | color_names[i].color; return true; }
    return false;
}

static bool next_part(const char **s, char *out, int size) {
    spaces(s);
    int depth = 0, n = 0;
    char quote = 0;
    while (**s && (depth || quote || !isspace(**s))) {
        char c = *(*s)++;
        if (quote) { if (c == quote) quote = 0; }
        else if (c == '"' || c == '\'') quote = c;
        else if (c == '(') depth++;
        else if (c == ')') depth--;
        if (n < size - 1) out[n++] = c;
    }
    out[n] = 0;
    return n > 0;
}

static bool is(const char *v, const char *word) {
    int n = strlen(word);
    return !strncasecmp(v, word, n) && !isalnum(v[n]) && v[n] != '-';
}

static int choose(const char *v, const char *const *words, int none) {
    for (int i = 0; words[i]; i++) if (is(v, words[i])) return i;
    return none;
}

static void four(const char *v, const units_t *u, measure_t *out) {
    char part[128];
    measure_t m[4];
    int n = 0;
    while (n < 4 && next_part(&v, part, sizeof part)) if (!measure(part, u, &m[n++])) return;
    if (!n) return;
    out[0] = m[0];
    out[1] = n > 1 ? m[1] : m[0];
    out[2] = n > 2 ? m[2] : m[0];
    out[3] = n > 3 ? m[3] : n > 1 ? m[1] : m[0];
}

static void two(const char *v, const units_t *u, measure_t *a, measure_t *b) {
    char part[128];
    if (!next_part(&v, part, sizeof part) || !measure(part, u, a)) return;
    *b = *a;
    if (next_part(&v, part, sizeof part)) measure(part, u, b);
}

static int line_kind(const char *v) {
    static const char *const words[] = {"none", "solid", "dashed", "inset", "outset", "hidden", "dotted", "double", "groove", "ridge", NULL};
    static const u8 kinds[] = {LINE_NONE, LINE_SOLID, LINE_DASHED, LINE_INSET, LINE_OUTSET, LINE_NONE, LINE_DASHED, LINE_SOLID, LINE_INSET, LINE_OUTSET};
    int k = choose(v, words, -1);
    return k < 0 ? -1 : kinds[k];
}

static int line_width(const char *v, const units_t *u) {
    measure_t m;
    if (is(v, "thin")) return 1;
    if (is(v, "medium")) return 3;
    if (is(v, "thick")) return 5;
    return (isdigit(*v) || *v == '.' || !strncasecmp(v, "calc", 4)) && measure(v, u, &m) ? MAX(m.px, 0) : -1;
}

static void read_line(style_t *s, const char *v, const units_t *u, int from, int to) {
    char part[128];
    int width = 3, kind = LINE_NONE;
    u32 color = s->color;
    while (next_part(&v, part, sizeof part)) {
        int k = line_kind(part), w = line_width(part, u);
        if (k >= 0) kind = k;
        else if (w >= 0) width = w;
        else css_color(part, &color);
    }
    for (int i = from; i <= to; i++) {
        s->border[i] = width;
        s->line[i] = kind;
        s->border_color[i] = color;
    }
}

static void sides(style_t *s, const char *v, const units_t *u, int what) {
    char part[128];
    int got[4], n = 0;
    u32 colors[4] = {0};
    while (n < 4 && next_part(&v, part, sizeof part)) {
        if (what == 0) got[n] = line_width(part, u);
        else if (what == 1) got[n] = line_kind(part);
        else if (is(part, "currentcolor")) colors[n] = s->color, got[n] = 1;
        else got[n] = css_color(part, &colors[n]) ? 1 : -1;
        if (got[n++] < 0) return;
    }
    static const u8 from[4][4] = {{0, 0, 0, 0}, {0, 1, 0, 1}, {0, 1, 2, 1}, {0, 1, 2, 3}};
    for (int i = 0; n && i < 4; i++) {
        int k = from[n - 1][i];
        if (what == 0) s->border[i] = got[k];
        else if (what == 1) s->line[i] = got[k];
        else s->border_color[i] = colors[k];
    }
}

picture_t *picture_for(document_t *d, const char *base, const char *url) {
    char full[URL_MAX];
    if (!*url) return NULL;
    if (starts_with(url, "data:")) {
        picture_t *p = kcalloc(sizeof *p);
        for (picture_t *k = d->pictures; k; k = k->next) if (!strcmp(k->url, url)) { kfree(p); return k; }
        p->url = strdup(url);
        p->next = d->pictures;
        return d->pictures = p;
    }
    url_join(base, url, full, sizeof full);
    for (picture_t *p = d->pictures; p; p = p->next) if (!strcmp(p->url, full)) return p;
    picture_t *p = kcalloc(sizeof *p);
    p->url = strdup(full);
    p->next = d->pictures;
    return d->pictures = p;
}

static void read_picture(document_t *d, style_t *s, const char *v, const char *base) {
    const char *url = strstr(v, "url(");
    if (url) {
        char link[VALUE_MAX];
        url += 4;
        spaces(&url);
        char quote = *url == '"' || *url == '\'' ? *url++ : 0;
        int n = 0;
        while (*url && n < (int)sizeof link - 1 && *url != (quote ? quote : ')')) link[n++] = *url++;
        while (!quote && n && isspace(link[n - 1])) n--;
        link[n] = 0;
        if (n < (int)sizeof link - 1) s->picture = picture_for(d, base, link);
        return;
    }
    const char *fade = strstr(v, "gradient(");
    if (!fade) return;
    const char *p = fade + 9;
    char part[128];
    u32 colors[8];
    int n = 0;
    spaces(&p);
    bool across = !strncasecmp(p, "to right", 8) || !strncasecmp(p, "to left", 7) || !strncasecmp(p, "90deg", 5), back = !strncasecmp(p, "to left", 7) || !strncasecmp(p, "to top", 6) || !strncasecmp(p, "0deg", 4);
    while (*p && *p != ')' && n < 8) {
        while (*p == ',' || isspace(*p)) p++;
        int k = 0, depth = 0;
        while (*p && (depth || (*p != ',' && *p != ')')) && k < (int)sizeof part - 1) {
            if (*p == '(') depth++;
            if (*p == ')') depth--;
            part[k++] = *p++;
        }
        part[k] = 0;
        if (!k) break;
        if (css_color(part, &colors[n])) n++;
    }
    if (!n) return;
    s->fade = across ? FADE_ACROSS : FADE_DOWN;
    s->back = colors[back ? n - 1 : 0];
    s->back2 = colors[back ? 0 : n - 1];
}

static bool read_spot(const char *word, const units_t *u, style_t *s, int *seen) {
    measure_t m = {0, WHOLE / 2, M_SET};
    bool across = is(word, "left") || is(word, "right"), down = is(word, "top") || is(word, "bottom");
    if (across || down) m.part = is(word, "right") || is(word, "bottom") ? WHOLE : 0;
    else if (!is(word, "center") && ((!isdigit(*word) && *word != '-' && *word != '.' && *word != '+') || !measure(word, u, &m))) return false;
    if (down || (!across && *seen == 1)) s->spot_y = m;
    else s->spot_x = m;
    if (!*seen && !down) s->spot_y = (measure_t){0, WHOLE / 2, M_SET};
    (*seen)++;
    return true;
}

static void read_position(const char *v, const units_t *u, style_t *s) {
    char part[VALUE_MAX];
    int seen = 0;
    while (next_part(&v, part, sizeof part) && read_spot(part, u, s, &seen)) {}
}

static bool read_tiles(style_t *s, const char *word) {
    if (!is(word, "repeat") && !is(word, "repeat-x") && !is(word, "repeat-y") && !is(word, "no-repeat")) return false;
    s->tile_x = is(word, "repeat") || is(word, "repeat-x");
    s->tile_y = is(word, "repeat") || is(word, "repeat-y");
    return true;
}

static void read_background(document_t *d, style_t *s, const char *v, const char *base, const units_t *u) {
    int seen = 0;
    char part[VALUE_MAX];
    s->back = 0;
    s->picture = NULL;
    s->fade = FADE_NONE;
    s->tile_x = s->tile_y = true;
    s->spot_x = s->spot_y = (measure_t){0, 0, M_SET};
    while (next_part(&v, part, sizeof part)) {
        u32 c;
        if (strstr(part, "url(") || strstr(part, "gradient(")) read_picture(d, s, part, base);
        else if (read_tiles(s, part) || read_spot(part, u, s, &seen)) continue;
        else if (is(part, "cover") || is(part, "contain")) s->cover = true;
        else if (css_color(part, &c) && !s->fade) s->back = c;
    }
}

static void read_family(style_t *s, const char *v) {
    const char *comma = strchr(v, ',');
    int first = comma ? (int)(comma - v) : (int)strlen(v);
    static const char *const mono[] = {"monospace", "courier", "consolas", "menlo", "monaco", "lucida console"};
    s->mono = false;
    char name[64];
    int n = 0;
    for (int i = 0; i < first && n < (int)sizeof name - 1; i++) if (v[i] != '"' && v[i] != '\'') name[n++] = tolower(v[i]);
    name[n] = 0;
    for (int i = 0; i < ARRAY_LEN(mono); i++) if (strstr(name, mono[i])) s->mono = true;
    if (strstr(v, "monospace") && !strstr(v, "sans")) s->mono = true;
}

static void read_font_size(style_t *s, const style_t *parent, const char *v, units_t u) {
    static const char *const words[] = {"xx-small", "x-small", "small", "medium", "large", "x-large", "xx-large", NULL};
    static const int sizes[] = {9, 10, 13, 16, 18, 24, 32};
    u.font = parent->font;
    int k = choose(v, words, -1);
    measure_t m;
    if (k >= 0) s->font = sizes[k];
    else if (is(v, "smaller")) s->font = parent->font * 5 / 6;
    else if (is(v, "larger")) s->font = parent->font * 6 / 5;
    else if (measure(v, &u, &m) && m.kind == M_SET) s->font = m.px + (int)((i64)m.part * parent->font / 100000);
    s->font = CLAMP(s->font, 1, 400);
}

static void read_line_height(style_t *s, const char *v, const units_t *u) {
    sum_t sum;
    if (is(v, "normal")) { s->line_height = 0; return; }
    if (!one_value(&v, u, &sum, 0)) return;
    s->line_height = sum.plain ? -(int)CLAMP(sum.px, 0, 100000) : sum.part ? -(int)CLAMP(sum.part / 100, 0, 100000) : rounded(sum.px);
}

static bool read_weight(style_t *s, const char *v) {
    if (is(v, "bold") || is(v, "bolder")) s->bold = true;
    else if (is(v, "normal") || is(v, "lighter")) s->bold = false;
    else if (isdigit(*v) && !strchr("pe%r./", v[3] ? v[3] : 'x') && atoi64(v) >= 100) s->bold = atoi64(v) >= 600;
    else return false;
    return true;
}

static void read_font(style_t *s, const style_t *parent, const char *v, const units_t *u) {
    char part[128];
    s->bold = s->italic = false;
    while (next_part(&v, part, sizeof part)) {
        if (is(part, "italic") || is(part, "oblique")) { s->italic = true; continue; }
        if (is(part, "normal") || is(part, "small-caps")) continue;
        if (read_weight(s, part)) continue;
        char *slash = strchr(part, '/');
        if (slash) { *slash = 0; read_line_height(s, slash + 1, u); }
        read_font_size(s, parent, part, *u);
        break;
    }
    spaces(&v);
    if (*v) read_family(s, v);
}

static int along(const char *v, int none) {
    static const char *const words[] = {"start", "center", "end", "space-between", "space-around", "space-evenly", "stretch", "auto",
                                        "flex-start", "flex-end", "left", "right", "normal", "baseline", "first", NULL};
    static const u8 values[] = {ALONG_START, ALONG_CENTER, ALONG_END, ALONG_BETWEEN, ALONG_AROUND, ALONG_EVENLY, ALONG_STRETCH, ALONG_AUTO,
                                ALONG_START, ALONG_END, ALONG_START, ALONG_END, ALONG_STRETCH, ALONG_START, ALONG_START};
    int k = choose(v, words, -1);
    return k < 0 ? none : values[k];
}

static bool read_track(const char *part, const units_t *u, track_t *t, int *least) {
    char piece[128];
    if (!strncasecmp(part, "minmax(", 7)) {
        const char *comma = strchr(part, ',');
        if (!comma) return false;
        strlcpy(piece, part + 7, MIN((int)sizeof piece, (int)(comma - part) - 6));
        measure_t m;
        if (least && measure(piece, u, &m)) *least = m.px;
        strlcpy(piece, comma + 1, sizeof piece);
        part = piece;
        spaces(&part);
    }
    const char *end = part;
    bool ok;
    i64 v = decimal(&end, &ok);
    if (ok && !strncasecmp(end, "fr", 2)) { *t = (track_t){{0, 0, M_AUTO}, (int)MAX(v / 10, 1)}; return true; }
    *t = (track_t){{0, 0, M_AUTO}, 0};
    return measure(part, u, &t->size);
}

static void read_tracks(style_t *s, const char *v, const units_t *u) {
    char part[512];
    s->ntracks = 0;
    s->fill = 0;
    while (next_part(&v, part, sizeof part) && s->ntracks < WEB_TRACKS) {
        if (*part == '[') continue;
        if (strncasecmp(part, "repeat(", 7)) { if (read_track(part, u, &s->tracks[s->ntracks], NULL)) s->ntracks++; continue; }
        const char *comma = strchr(part, ',');
        if (!comma) return;
        char inside[400];
        strlcpy(inside, comma + 1, sizeof inside);
        int n = strlen(inside);
        if (n && inside[n - 1] == ')') inside[n - 1] = 0;
        if (!isdigit(part[7])) {
            const char *one = inside;
            spaces(&one);
            int least = 0;
            if (read_track(one, u, &s->tracks[0], &least)) s->fill = MAX(least ? least : s->tracks[0].size.px, 1);
            s->ntracks = 1;
            return;
        }
        for (int times = (int)atoi64(part + 7); times > 0 && s->ntracks < WEB_TRACKS; times--) {
            const char *p = inside;
            char one[128];
            while (s->ntracks < WEB_TRACKS && next_part(&p, one, sizeof one)) if (read_track(one, u, &s->tracks[s->ntracks], NULL)) s->ntracks++;
        }
    }
}

static void read_flex(style_t *s, const char *v, const units_t *u) {
    char part[128];
    int numbers = 0;
    s->grow = s->shrink = 100;
    s->basis = (measure_t){0, 0, M_SET};
    if (is(v, "none")) { s->grow = s->shrink = 0; s->basis.kind = M_AUTO; return; }
    if (is(v, "auto") || is(v, "initial")) { s->grow = is(v, "auto") ? 100 : 0; s->basis.kind = M_AUTO; return; }
    while (next_part(&v, part, sizeof part)) {
        const char *end = part;
        bool ok;
        i64 n = decimal(&end, &ok);
        if (ok && !*end && numbers < 2) { *(numbers++ ? &s->shrink : &s->grow) = (int)CLAMP(n / 10, 0, 100000); }
        else measure(part, u, &s->basis);
    }
    if (!numbers) s->grow = 100;
}

static int display_of(const char *v) {
    static const char *const words[] = {"none", "inline", "block", "inline-block", "list-item", "flex", "inline-flex", "grid", "table", "inline-table",
                                        "table-row-group", "table-row", "table-cell", "table-caption", "table-column", "contents", "flow-root",
                                        "inline-grid", "table-header-group", "table-footer-group", "table-column-group", NULL};
    static const u8 kinds[] = {SHOW_NONE, SHOW_INLINE, SHOW_BLOCK, SHOW_INLINE_BLOCK, SHOW_LIST, SHOW_FLEX, SHOW_INLINE_FLEX, SHOW_GRID, SHOW_TABLE,
                               SHOW_INLINE_TABLE, SHOW_ROWS, SHOW_ROW, SHOW_CELL, SHOW_CAPTION, SHOW_COLUMN, SHOW_CONTENTS, SHOW_BLOCK,
                               SHOW_INLINE_BLOCK, SHOW_ROWS, SHOW_ROWS, SHOW_COLUMN};
    int k = choose(v, words, -1);
    return k < 0 ? -1 : kinds[k];
}

static void set_choice(u8 *field, const char *v, const char *const *words, const u8 *values) {
    int k = choose(v, words, -1);
    if (k >= 0) *field = values ? values[k] : k;
}

static const char *find_var(const style_t *s, const char *name, int n) {
    for (const var_t *v = s->vars; v; v = v->next) if (!strncmp(v->name, name, n) && !v->name[n]) return v->value;
    return NULL;
}

static bool fill_vars(const style_t *s, const char *v, char *out, int size, int depth) {
    textbuf_t b = {0};
    bool ok = depth < 8;
    while (ok && *v) {
        const char *at = strstr(v, "var(");
        if (!at) { tb_str(&b, v); break; }
        tb_add(&b, v, (int)(at - v));
        const char *name = at + 4, *end = name;
        int level = 1;
        while (*end && level) { if (*end == '(') level++; else if (*end == ')') level--; end++; }
        spaces(&name);
        int n = 0;
        while (name[n] && name[n] != ',' && name[n] != ')' && !isspace(name[n])) n++;
        const char *value = find_var(s, name, n);
        char other[VALUE_MAX];
        if (!value) {
            const char *comma = name + n;
            spaces(&comma);
            if (*comma == ',' && end - comma - 1 < (int)sizeof other) { strlcpy(other, comma + 1, end - comma - 1); value = other; }
        }
        char full[VALUE_MAX];
        ok = value && fill_vars(s, value, full, sizeof full, depth + 1);
        if (ok) tb_str(&b, full);
        ok = ok && b.len < size;
        v = end;
    }
    ok = ok && b.len < size;
    if (ok) strlcpy(out, b.s ? b.s : "", size);
    kfree(b.s);
    return ok;
}

static void copy_inherited(style_t *s, const style_t *p) {
    s->color = p->color;
    s->font = p->font;
    s->line_height = p->line_height;
    s->bold = p->bold;
    s->italic = p->italic;
    s->mono = p->mono;
    s->align = p->align;
    s->space = p->space;
    s->letters = p->letters;
    s->mark = p->mark;
    s->hide = p->hide;
    s->hand = p->hand;
    s->indent = p->indent;
    s->collapse = p->collapse;
    s->spacing = p->spacing;
    s->vars = p->vars;
    s->under = p->under;
    s->strike = p->strike;
    s->opacity = p->opacity;
}

static void apply_one(document_t *d, style_t *s, const style_t *parent, int prop, const char *v, const char *base) {
    units_t u = {s->font, d->view_w, d->view_h};
    measure_t m;
    u32 c;
    switch (prop) {
    case CSS_display: { int k = display_of(v); if (k >= 0) s->show = k; break; }
    case CSS_position: {
        static const char *const words[] = {"static", "relative", "absolute", "fixed", "sticky", NULL};
        static const u8 values[] = {PLACE_STATIC, PLACE_RELATIVE, PLACE_ABSOLUTE, PLACE_FIXED, PLACE_RELATIVE};
        set_choice(&s->place, v, words, values);
        if (is(v, "sticky")) for (int i = 0; i < 4; i++) s->inset[i].kind = M_AUTO;
        break;
    }
    case CSS_float_: case CSS_clear: {
        static const char *const words[] = {"none", "left", "right", "both", NULL};
        set_choice(prop == CSS_float_ ? &s->side : &s->clear, v, words, NULL);
        break;
    }
    case CSS_visibility: s->hide = is(v, "hidden") || is(v, "collapse"); break;
    case CSS_overflow: case CSS_overflow_x: case CSS_overflow_y:
        s->clip = !is(v, "visible");
        s->scroll = is(v, "auto") || is(v, "scroll");
        break;
    case CSS_opacity: {
        bool ok;
        i64 k = decimal(&v, &ok);
        if (ok) s->opacity = (int)(CLAMP(k, 0, THOUSAND) * parent->opacity / THOUSAND);
        break;
    }
    case CSS_z_index: s->has_z = !is(v, "auto"); s->z = s->has_z ? (int)CLAMP(atoi64(v), -FAR_AWAY, FAR_AWAY) : 0; break;
    case CSS_width: if (measure(v, &u, &m)) s->width = m; break;
    case CSS_height: if (measure(v, &u, &m)) s->height = m; break;
    case CSS_min_width: if (measure(v, &u, &m)) s->min_w = m; break;
    case CSS_max_width: if (measure(v, &u, &m)) s->max_w = m; break;
    case CSS_min_height: if (measure(v, &u, &m)) s->min_h = m; break;
    case CSS_max_height: if (measure(v, &u, &m)) s->max_h = m; break;
    case CSS_box_sizing: s->box = is(v, "border-box"); break;
    case CSS_cursor: s->hand = is(v, "pointer"); break;

    case CSS_margin: four(v, &u, s->margin); break;
    case CSS_margin_top: case CSS_margin_right: case CSS_margin_bottom: case CSS_margin_left:
        if (measure(v, &u, &m)) s->margin[prop - CSS_margin_top] = m;
        break;
    case CSS_margin_inline: two(v, &u, &s->margin[SIDE_LEFT], &s->margin[SIDE_RIGHT]); break;
    case CSS_margin_block: two(v, &u, &s->margin[SIDE_TOP], &s->margin[SIDE_BOTTOM]); break;
    case CSS_padding: four(v, &u, s->padding); break;
    case CSS_padding_top: case CSS_padding_right: case CSS_padding_bottom: case CSS_padding_left:
        if (measure(v, &u, &m)) s->padding[prop - CSS_padding_top] = m;
        break;
    case CSS_padding_inline: two(v, &u, &s->padding[SIDE_LEFT], &s->padding[SIDE_RIGHT]); break;
    case CSS_padding_block: two(v, &u, &s->padding[SIDE_TOP], &s->padding[SIDE_BOTTOM]); break;
    case CSS_inset: four(v, &u, s->inset); break;
    case CSS_top: case CSS_right: case CSS_bottom: case CSS_left: if (measure(v, &u, &m)) s->inset[prop - CSS_top] = m; break;

    case CSS_border: read_line(s, v, &u, 0, 3); break;
    case CSS_border_top: case CSS_border_right: case CSS_border_bottom: case CSS_border_left:
        read_line(s, v, &u, prop - CSS_border_top, prop - CSS_border_top);
        break;
    case CSS_border_width: sides(s, v, &u, 0); break;
    case CSS_border_style: sides(s, v, &u, 1); break;
    case CSS_border_color: sides(s, v, &u, 2); break;
    case CSS_border_top_width: case CSS_border_right_width: case CSS_border_bottom_width: case CSS_border_left_width: {
        int w = line_width(v, &u);
        if (w >= 0) s->border[prop - CSS_border_top_width] = w;
        break;
    }
    case CSS_border_top_color: case CSS_border_right_color: case CSS_border_bottom_color: case CSS_border_left_color:
        if (css_color(v, &c)) s->border_color[prop - CSS_border_top_color] = c;
        break;
    case CSS_border_top_style: case CSS_border_right_style: case CSS_border_bottom_style: case CSS_border_left_style: {
        int k = line_kind(v);
        if (k >= 0) s->line[prop - CSS_border_top_style] = k;
        break;
    }
    case CSS_border_radius: if (measure(v, &u, &m)) s->radius = m.part ? FAR_AWAY : MAX(m.px, 0); break;
    case CSS_border_collapse: s->collapse = is(v, "collapse"); break;
    case CSS_border_spacing: if (measure(v, &u, &m)) s->spacing = MAX(m.px, 0); break;

    case CSS_color: if (css_color(v, &c)) s->color = c; break;
    case CSS_background: read_background(d, s, v, base, &u); break;
    case CSS_background_color: if (css_color(v, &c)) s->back = c; break;
    case CSS_background_image: s->picture = NULL; s->fade = FADE_NONE; read_picture(d, s, v, base); break;
    case CSS_background_repeat: read_tiles(s, v); break;
    case CSS_background_position: read_position(v, &u, s); break;
    case CSS_background_size: s->cover = is(v, "cover") || is(v, "contain") || strstr(v, "100%"); break;

    case CSS_font: read_font(s, parent, v, &u); break;
    case CSS_font_size: read_font_size(s, parent, v, u); break;
    case CSS_font_weight: read_weight(s, v); break;
    case CSS_font_style: s->italic = is(v, "italic") || is(v, "oblique"); break;
    case CSS_font_family: read_family(s, v); break;
    case CSS_line_height: read_line_height(s, v, &u); break;
    case CSS_text_align: {
        static const char *const words[] = {"left", "center", "right", "start", "end", "justify", "-webkit-center", NULL};
        static const u8 values[] = {ALIGN_LEFT, ALIGN_CENTER, ALIGN_RIGHT, ALIGN_LEFT, ALIGN_RIGHT, ALIGN_LEFT, ALIGN_CENTER};
        set_choice(&s->align, v, words, values);
        break;
    }
    case CSS_text_decoration: case CSS_text_decoration_line:
        s->under = strstr(v, "underline") != NULL;
        s->strike = strstr(v, "line-through") != NULL;
        break;
    case CSS_text_transform: {
        static const char *const words[] = {"none", "uppercase", "lowercase", "capitalize", NULL};
        set_choice(&s->letters, v, words, NULL);
        break;
    }
    case CSS_text_indent: if (measure(v, &u, &m)) s->indent = m.px; break;
    case CSS_white_space: {
        static const char *const words[] = {"normal", "pre", "nowrap", "pre-wrap", "pre-line", "break-spaces", NULL};
        static const u8 values[] = {SPACE_NORMAL, SPACE_PRE, SPACE_NOWRAP, SPACE_PRE_WRAP, SPACE_PRE_LINE, SPACE_PRE_WRAP};
        set_choice(&s->space, v, words, values);
        break;
    }
    case CSS_vertical_align: {
        static const char *const words[] = {"baseline", "top", "middle", "bottom", "super", "sub", "text-top", "text-bottom", NULL};
        static const u8 values[] = {VALIGN_BASE, VALIGN_TOP, VALIGN_MIDDLE, VALIGN_BOTTOM, VALIGN_SUPER, VALIGN_SUB, VALIGN_TOP, VALIGN_BOTTOM};
        set_choice(&s->valign, v, words, values);
        break;
    }
    case CSS_list_style: case CSS_list_style_type: {
        static const char *const words[] = {"disc", "circle", "square", "decimal", "lower-alpha", "upper-roman", "none", "lower-roman", "upper-alpha", NULL};
        static const u8 values[] = {MARK_DISC, MARK_CIRCLE, MARK_SQUARE, MARK_DECIMAL, MARK_ALPHA, MARK_ROMAN, MARK_NONE, MARK_ROMAN, MARK_ALPHA};
        char part[64];
        while (next_part(&v, part, sizeof part)) set_choice(&s->mark, part, words, values);
        break;
    }

    case CSS_flex: read_flex(s, v, &u); break;
    case CSS_flex_flow: case CSS_flex_direction: case CSS_flex_wrap: {
        char part[64];
        while (next_part(&v, part, sizeof part)) {
            if (is(part, "row") || is(part, "row-reverse")) { s->down = false; s->reverse = is(part, "row-reverse"); }
            else if (is(part, "column") || is(part, "column-reverse")) { s->down = true; s->reverse = is(part, "column-reverse"); }
            else s->wrap = is(part, "wrap") || is(part, "wrap-reverse");
        }
        break;
    }
    case CSS_flex_grow: case CSS_flex_shrink: {
        bool ok;
        i64 k = decimal(&v, &ok);
        if (ok) *(prop == CSS_flex_grow ? &s->grow : &s->shrink) = (int)CLAMP(k / 10, 0, 100000);
        break;
    }
    case CSS_flex_basis: if (measure(v, &u, &m)) s->basis = m; break;
    case CSS_justify_content: s->justify = along(v, s->justify); break;
    case CSS_align_items: case CSS_place_items: s->items = along(v, s->items); break;
    case CSS_align_self: s->self = along(v, s->self); break;
    case CSS_order: s->order = (int)CLAMP(atoi64(v), -FAR_AWAY, FAR_AWAY); break;
    case CSS_gap: two(v, &u, &s->gap_y, &s->gap_x); break;
    case CSS_row_gap: if (measure(v, &u, &m)) s->gap_y = m; break;
    case CSS_column_gap: if (measure(v, &u, &m)) s->gap_x = m; break;
    case CSS_grid_template_columns: read_tracks(s, v, &u); break;
    case CSS_grid_column: {
        const char *span = strstr(v, "span");
        if (span) { span += 4; spaces(&span); s->span = (int)CLAMP(atoi64(span), 1, WEB_TRACKS); }
        else if (strstr(v, "/ -1") || strstr(v, "/-1")) s->span = WEB_TRACKS;
        else if (strchr(v, '/')) s->span = (int)CLAMP(atoi64(strchr(v, '/') + 1) - atoi64(v), 1, WEB_TRACKS);
        break;
    }
    }
}

static void use_inherited(style_t *s, const style_t *from, int prop) {
    style_t kept = *s;
    switch (prop) {
    case CSS_color: s->color = from->color; break;
    case CSS_font_size: s->font = from->font; break;
    case CSS_font_weight: s->bold = from->bold; break;
    case CSS_font_family: s->mono = from->mono; break;
    case CSS_line_height: s->line_height = from->line_height; break;
    case CSS_text_align: s->align = from->align; break;
    case CSS_font: copy_inherited(s, from); s->color = kept.color; s->align = kept.align; s->space = kept.space; s->under = kept.under; break;
    case CSS_background: case CSS_background_color: s->back = from->back; break;
    case CSS_display: s->show = from->show; break;
    case CSS_width: s->width = from->width; break;
    case CSS_height: s->height = from->height; break;
    case CSS_text_decoration: s->under = from->under; s->strike = from->strike; break;
    case CSS_border: memcpy(s->border, from->border, sizeof s->border); memcpy(s->line, from->line, sizeof s->line); memcpy(s->border_color, from->border_color, sizeof s->border_color); break;
    }
}

void css_apply(document_t *d, dnode_t *n, style_t *s, const style_t *parent, const decl_t *decl, const char *base) {
    char full[VALUE_MAX];
    (void)n;
    if (decl->prop == CSS_custom) {
        var_t *v = arena_get(css_vars(d), sizeof *v);
        v->name = (char *)decl->name;
        v->value = decl->value;
        v->next = s->vars;
        s->vars = v;
        return;
    }
    const char *v = decl->value;
    if (strstr(v, "var(")) {
        if (!fill_vars(s, v, full, sizeof full, 0)) return;
        v = full;
        spaces(&v);
    }
    if (is(v, "inherit")) { use_inherited(s, parent, decl->prop); return; }
    if (is(v, "initial") || is(v, "unset") || is(v, "revert")) {
        bool passes_down = decl->prop == CSS_color || (decl->prop >= CSS_font && decl->prop <= CSS_line_height) || decl->prop == CSS_text_align;
        use_inherited(s, passes_down && !is(v, "initial") ? parent : d->plain, decl->prop);
        return;
    }
    if (is(v, "currentcolor") && decl->prop != CSS_color) {
        if (decl->prop == CSS_background_color) s->back = s->color;
        if (decl->prop == CSS_border_color) for (int i = 0; i < 4; i++) s->border_color[i] = s->color;
        return;
    }
    apply_one(d, s, parent, decl->prop, v, base);
}

static void hint_size(const dnode_t *n, const char *name, measure_t *out) {
    const char *v = attr_get(n, name);
    if (!v || !isdigit(*v)) return;
    int number = (int)CLAMP(atoi64(v), 0, FAR_AWAY);
    *out = strchr(v, '%') ? (measure_t){0, number * THOUSAND, M_SET} : (measure_t){number, 0, M_SET};
}

static void hint_color(const dnode_t *n, const char *name, u32 *out) {
    const char *v = attr_get(n, name);
    u32 c;
    if (!v) return;
    if (css_color(v, &c) || hex_color(v, &c)) *out = c;
}

static void hint_border(style_t *s, int width, int kind, u32 color) {
    for (int i = 0; i < 4; i++) { s->border[i] = width; s->line[i] = width ? kind : LINE_NONE; s->border_color[i] = color; }
}

void css_hints(dnode_t *n, style_t *s) {
    const char *v;
    int tag = n->tag;
    if (attr_get(n, "hidden")) s->show = SHOW_NONE;
    if (tag == TAG_input && !strcasecmp(control_kind(n), "hidden")) s->show = SHOW_NONE;
    if (tag == TAG_font) {
        hint_color(n, "color", &s->color);
        static const int sizes[] = {10, 13, 16, 18, 24, 32, 48};
        if ((v = attr_get(n, "size"))) s->font = sizes[CLAMP((int)atoi64(v) + (*v == '+' || *v == '-' ? 3 : 0), 1, 7) - 1];
    }
    if (tag == TAG_body || tag == TAG_table || tag == TAG_tr || tag == TAG_td || tag == TAG_th) {
        hint_color(n, "bgcolor", &s->back);
        if (tag == TAG_body) hint_color(n, "text", &s->color);
    }
    if (tag == TAG_table || tag == TAG_td || tag == TAG_th || tag == TAG_img || tag == TAG_canvas || tag == TAG_hr || tag == TAG_col || tag == TAG_video || tag == TAG_iframe) {
        hint_size(n, "width", &s->width);
        hint_size(n, "height", &s->height);
    }
    if (tag == TAG_table) {
        if ((v = attr_get(n, "border"))) hint_border(s, *v ? (int)CLAMP(atoi64(v), 0, 20) : 1, LINE_OUTSET, 0xFF808080);
        if ((v = attr_get(n, "cellspacing"))) s->spacing = (int)CLAMP(atoi64(v), 0, 100);
        if ((v = attr_get(n, "align")) && !strcasecmp(v, "center")) s->margin[SIDE_LEFT].kind = s->margin[SIDE_RIGHT].kind = M_AUTO;
    }
    if (tag == TAG_td || tag == TAG_th) {
        dnode_t *table = node_parent_tag(n, TAG_table);
        if (table && (v = attr_get(table, "border")) && atoi64(v) > 0) hint_border(s, 1, LINE_INSET, 0xFF808080);
        if (table && (v = attr_get(table, "cellpadding"))) for (int i = 0; i < 4; i++) s->padding[i] = (measure_t){(int)CLAMP(atoi64(v), 0, 100), 0, M_SET};
        if (attr_get(n, "nowrap")) s->space = SPACE_NOWRAP;
    }
    if (tag != TAG_table && tag != TAG_img && (v = attr_get(n, "align")))
        s->align = !strcasecmp(v, "center") || !strcasecmp(v, "middle") ? ALIGN_CENTER : !strcasecmp(v, "right") ? ALIGN_RIGHT : ALIGN_LEFT;
    if ((tag == TAG_td || tag == TAG_th || tag == TAG_tr) && (v = attr_get(n, "valign")))
        s->valign = !strcasecmp(v, "top") ? VALIGN_TOP : !strcasecmp(v, "bottom") ? VALIGN_BOTTOM : VALIGN_MIDDLE;
    if (tag == TAG_img && (v = attr_get(n, "align"))) s->side = !strcasecmp(v, "left") ? FLOAT_LEFT : !strcasecmp(v, "right") ? FLOAT_RIGHT : FLOAT_NONE;
    if (tag == TAG_ol && (v = attr_get(n, "type"))) s->mark = tolower(*v) == 'a' ? MARK_ALPHA : tolower(*v) == 'i' ? MARK_ROMAN : MARK_DECIMAL;
}

static void fresh(style_t *s, const style_t *parent, const style_t *plain) {
    *s = *plain;
    copy_inherited(s, parent);
}

static style_t *make_plain(void) {
    style_t *s = kcalloc(sizeof *s);
    s->show = SHOW_INLINE;
    s->font = ROOT_FONT;
    s->color = 0xFF000000;
    s->opacity = THOUSAND;
    s->shrink = 100;
    s->items = ALONG_STRETCH;
    s->self = ALONG_AUTO;
    s->spacing = 2;
    s->span = 1;
    s->tile_x = s->tile_y = true;
    for (int i = 0; i < 4; i++) s->margin[i].kind = s->padding[i].kind = M_SET;
    return s;
}

static void settle(dnode_t *n, style_t *s) {
    for (int i = 0; i < 4; i++) if (s->line[i] == LINE_NONE) s->border[i] = 0;
    if (s->side || s->place >= PLACE_ABSOLUTE) {
        if (s->show == SHOW_INLINE || s->show == SHOW_INLINE_BLOCK) s->show = SHOW_BLOCK;
        else if (s->show == SHOW_INLINE_FLEX) s->show = SHOW_FLEX;
        else if (s->show == SHOW_INLINE_TABLE) s->show = SHOW_TABLE;
    }
    if (s->place >= PLACE_ABSOLUTE) s->side = FLOAT_NONE;
    if (n->tag == TAG_details) return;
    dnode_t *p = n->parent;
    if (p && p->tag == TAG_details && n->tag != TAG_summary && !attr_get(p, "open")) s->show = SHOW_NONE;
}

static void style_one(document_t *d, dnode_t *n, const style_t *parent) {
    static match_t found[MAX_MATCHES];
    if (!n->style) n->style = kmalloc(sizeof(style_t));
    style_t *s = n->style;
    fresh(s, parent, d->plain);
    int count = css_collect(d, n, found, MAX_MATCHES), page = 0;
    while (page < count && found[page].origin == FROM_BROWSER) page++;
    const char *inside = attr_get(n, "style");
    const decl_t *mine = inside ? css_parse_decls(css_vars(d), inside, strlen(inside)) : NULL;

    for (int important = 0; important < 2; important++) {
        for (int i = 0; i < count; i++) {
            if (i == page && !important) css_hints(n, s);
            for (const decl_t *k = found[i].decls; k; k = k->next) if (k->important == important) css_apply(d, n, s, parent, k, found[i].base);
        }
        if (page == count && !important) css_hints(n, s);
        for (const decl_t *k = mine; k; k = k->next) if (k->important == important) css_apply(d, n, s, parent, k, d->base);
    }
    settle(n, s);
}

void css_update(document_t *d) {
    if (!d->plain) d->plain = make_plain();
    arena_free(css_vars(d));
    for (dnode_t *n = d->root->first; n;) {
        bool inside = n->type == NODE_ELEMENT;
        if (inside) {
            const style_t *parent = n->parent->style ? n->parent->style : d->plain;
            style_one(d, n, parent);
            inside = n->style->show != SHOW_NONE;
        }
        if (inside && n->first) { n = n->first; continue; }
        if (!inside && n->type == NODE_ELEMENT)
            for (dnode_t *k = node_after(n, n); k; k = node_after(k, n)) { css_style_free(k->style); k->style = NULL; }
        while (n != d->root && !n->next) n = n->parent;
        n = n == d->root ? NULL : n->next;
    }
}

void css_style_free(style_t *s) { kfree(s); }

bool css_declared(const char *list, const char *name, char *out, int size) {
    arena_t a = {0};
    bool found = false;
    for (decl_t *k = list ? css_parse_decls(&a, list, strlen(list)) : NULL; k; k = k->next)
        if (!strcasecmp(k->name, name)) { strlcpy(out, k->value, size); found = true; }
    arena_free(&a);
    return found;
}

void css_declare(dnode_t *n, const char *name, const char *value) {
    arena_t a = {0};
    textbuf_t b = {0};
    const char *list = attr_get(n, "style");
    bool done = !*value;
    for (decl_t *k = list ? css_parse_decls(&a, list, strlen(list)) : NULL; k; k = k->next) {
        bool same = !strcasecmp(k->name, name);
        if (same && done) continue;
        tb_str(&b, k->name);
        tb_str(&b, ": ");
        tb_str(&b, same ? value : k->value);
        tb_str(&b, k->important ? " !important; " : "; ");
        if (same) done = true;
    }
    if (!done) { tb_str(&b, name); tb_str(&b, ": "); tb_str(&b, value); tb_str(&b, ";"); }
    const char *fresh_list = b.s ? b.s : "";
    if (!list || strcmp(list, fresh_list)) attr_set(n, "style", fresh_list);
    kfree(b.s);
    arena_free(&a);
}

static void color_text(u32 c, char *out, int size) {
    int alpha = c >> 24;
    if (alpha == 255) snprintf(out, size, "rgb(%u, %u, %u)", c >> 16 & 255, c >> 8 & 255, c & 255);
    else snprintf(out, size, "rgba(%u, %u, %u, 0.%03d)", c >> 16 & 255, c >> 8 & 255, c & 255, alpha * 999 / 255);
}

static void length_text(const measure_t *m, char *out, int size) {
    if (m->kind == M_AUTO) strlcpy(out, "auto", size);
    else if (m->part) snprintf(out, size, "%d%%", m->part / THOUSAND);
    else snprintf(out, size, "%dpx", m->px);
}

void css_value(dnode_t *n, const char *name, char *out, int size) {
    static const char *const shows[] = {"none", "inline", "block", "inline-block", "list-item", "flex", "inline-flex", "grid", "table", "inline-table",
                                        "table-row-group", "table-row", "table-cell", "table-caption", "table-column", "contents"};
    static const char *const places[] = {"static", "relative", "absolute", "fixed"};
    static const char *const aligns[] = {"left", "center", "right"};
    const style_t *s = n->style;
    out[0] = 0;
    if (!s) { if (!strcmp(name, "display")) strlcpy(out, "none", size); return; }
    if (name[0] == '-' && name[1] == '-') {
        const char *v = find_var(s, name, strlen(name));
        strlcpy(out, v ? v : "", size);
        return;
    }
    int prop = css_prop(name);
    switch (prop) {
    case CSS_display: strlcpy(out, shows[s->show], size); break;
    case CSS_position: strlcpy(out, places[s->place], size); break;
    case CSS_text_align: strlcpy(out, aligns[s->align], size); break;
    case CSS_visibility: strlcpy(out, s->hide ? "hidden" : "visible", size); break;
    case CSS_overflow: strlcpy(out, s->scroll ? "auto" : s->clip ? "hidden" : "visible", size); break;
    case CSS_color: color_text(s->color, out, size); break;
    case CSS_background_color: color_text(s->back, out, size); break;
    case CSS_font_size: snprintf(out, size, "%dpx", s->font); break;
    case CSS_font_weight: strlcpy(out, s->bold ? "700" : "400", size); break;
    case CSS_font_style: strlcpy(out, s->italic ? "italic" : "normal", size); break;
    case CSS_opacity: snprintf(out, size, s->opacity == THOUSAND ? "1" : "0.%03d", s->opacity); break;
    case CSS_z_index: if (s->has_z) snprintf(out, size, "%d", s->z); else strlcpy(out, "auto", size); break;
    case CSS_width: snprintf(out, size, "%dpx", MAX(0, n->w - (s->box ? 0 : s->border[1] + s->border[3] + s->padding[1].px + s->padding[3].px))); break;
    case CSS_height: snprintf(out, size, "%dpx", MAX(0, n->h - (s->box ? 0 : s->border[0] + s->border[2] + s->padding[0].px + s->padding[2].px))); break;
    case CSS_margin_top: case CSS_margin_right: case CSS_margin_bottom: case CSS_margin_left: length_text(&s->margin[prop - CSS_margin_top], out, size); break;
    case CSS_padding_top: case CSS_padding_right: case CSS_padding_bottom: case CSS_padding_left: length_text(&s->padding[prop - CSS_padding_top], out, size); break;
    case CSS_top: case CSS_right: case CSS_bottom: case CSS_left: length_text(&s->inset[prop - CSS_top], out, size); break;
    }
}

static bool media_part(const char *s, int w, int h) {
    units_t u = {ROOT_FONT, w, h};
    char name[40];
    int n = 0;
    while (isspace(*s) || *s == '(') s++;
    while ((isalpha(*s) || *s == '-') && n < (int)sizeof name - 1) name[n++] = tolower(*s++);
    name[n] = 0;
    while (isspace(*s) || *s == ':') s++;
    measure_t m = {0, 0, M_AUTO};
    measure(s, &u, &m);
    if (!strcmp(name, "min-width")) return w >= m.px;
    if (!strcmp(name, "max-width")) return w <= m.px;
    if (!strcmp(name, "min-height")) return h >= m.px;
    if (!strcmp(name, "max-height")) return h <= m.px;
    if (!strcmp(name, "width") && (*s == '<' || *s == '>')) {
        bool below = *s == '<';
        while (*s == '<' || *s == '>' || *s == '=' || isspace(*s)) s++;
        return measure(s, &u, &m) && (below ? w <= m.px : w >= m.px);
    }
    if (!strcmp(name, "orientation")) return is(s, w >= h ? "landscape" : "portrait");
    if (!strcmp(name, "prefers-color-scheme")) return is(s, "light");
    if (!strcmp(name, "hover") || !strcmp(name, "any-hover")) return is(s, "hover");
    if (!strcmp(name, "pointer") || !strcmp(name, "any-pointer")) return is(s, "fine");
    if (!strcmp(name, "prefers-reduced-motion")) return is(s, "reduce");
    return !strcmp(name, "screen") || !strcmp(name, "all") || !strcmp(name, "only") || !n;
}

bool css_media(const char *query, int w, int h) {
    for (const char *q = query;;) {
        const char *end = strchr(q, ',');
        if (!end) end = q + strlen(q);
        bool fits = true, opposite = false;
        while (q < end) {
            while (q < end && isspace(*q)) q++;
            const char *stop = q;
            if (*q == '(') { while (stop < end && *stop != ')') stop++; if (stop < end) stop++; }
            else while (stop < end && !isspace(*stop) && *stop != '(') stop++;
            if (stop == q) break;
            if (is(q, "not")) opposite = true;
            else if (!is(q, "and") && !is(q, "only")) fits = fits && media_part(q, w, h);
            q = stop;
        }
        if (fits != opposite) return true;
        if (!*end) return false;
        q = end + 1;
    }
}
