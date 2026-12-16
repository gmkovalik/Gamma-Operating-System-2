#pragma once
#include "gamma.h"

#define WEB_DEPTH 160
#define WHOLE 100000
#define WEB_NODES 200000

enum { NODE_ELEMENT = 1, NODE_TEXT = 3, NODE_COMMENT = 8, NODE_DOCUMENT = 9, NODE_FRAGMENT = 11 };

#define WEB_TAGS(X) X(a) X(address) X(article) X(aside) X(audio) X(b) X(base) X(blockquote) X(body) X(br) X(button) X(canvas) \
    X(caption) X(center) X(code) X(col) X(colgroup) X(dd) X(details) X(div) X(dl) X(dt) X(em) X(embed) X(fieldset) X(figure) \
    X(font) X(footer) X(form) X(h1) X(h2) X(h3) X(h4) X(h5) X(h6) X(head) X(header) X(hr) X(html) X(i) X(iframe) X(img) \
    X(input) X(label) X(legend) X(li) X(link) X(main) X(meta) X(nav) X(noscript) X(ol) X(optgroup) X(option) X(p) X(param) X(pre) \
    X(script) X(section) X(select) X(source) X(span) X(style) X(summary) X(svg) X(table) X(tbody) X(td) X(template) \
    X(textarea) X(tfoot) X(th) X(thead) X(title) X(tr) X(track) X(u) X(ul) X(video) X(wbr)
enum {
    TAG_other,
#define X(t) TAG_##t,
    WEB_TAGS(X)
#undef X
    TAG_COUNT
};

typedef struct attr { struct attr *next; const char *name; char *value; } attr_t;

typedef struct picture {
    struct picture *next;
    char *url;
    u32 *pixels;
    int w, h;
    bool asked, failed, clear;
} picture_t;

typedef struct { int px, part; u8 kind; } measure_t;
enum { M_AUTO, M_SET };
typedef struct var { struct var *next; char *name, *value; int uses; } var_t;

enum { SHOW_NONE, SHOW_INLINE, SHOW_BLOCK, SHOW_INLINE_BLOCK, SHOW_LIST, SHOW_FLEX, SHOW_INLINE_FLEX, SHOW_GRID, SHOW_TABLE,
       SHOW_INLINE_TABLE, SHOW_ROWS, SHOW_ROW, SHOW_CELL, SHOW_CAPTION, SHOW_COLUMN, SHOW_CONTENTS };
enum { PLACE_STATIC, PLACE_RELATIVE, PLACE_ABSOLUTE, PLACE_FIXED };
enum { ALIGN_LEFT, ALIGN_CENTER, ALIGN_RIGHT };
enum { ALONG_START, ALONG_CENTER, ALONG_END, ALONG_BETWEEN, ALONG_AROUND, ALONG_EVENLY, ALONG_STRETCH, ALONG_AUTO };
enum { SIDE_TOP, SIDE_RIGHT, SIDE_BOTTOM, SIDE_LEFT };
enum { FLOAT_NONE, FLOAT_LEFT, FLOAT_RIGHT, FLOAT_BOTH };
enum { LINE_NONE, LINE_SOLID, LINE_DASHED, LINE_INSET, LINE_OUTSET };
enum { SPACE_NORMAL, SPACE_PRE, SPACE_NOWRAP, SPACE_PRE_WRAP, SPACE_PRE_LINE };
enum { MARK_DISC, MARK_CIRCLE, MARK_SQUARE, MARK_DECIMAL, MARK_ALPHA, MARK_ROMAN, MARK_NONE };
enum { VALIGN_BASE, VALIGN_TOP, VALIGN_MIDDLE, VALIGN_BOTTOM, VALIGN_SUPER, VALIGN_SUB };
enum { CASE_NONE, CASE_UPPER, CASE_LOWER, CASE_TITLE };
enum { FADE_NONE, FADE_DOWN, FADE_ACROSS };

#define WEB_TRACKS 12
typedef struct { measure_t size; int share; } track_t;

typedef struct style {
    u8 show, place, side, clear, space, align, valign, letters, mark, hand;
    u8 down, reverse, wrap, justify, items, self, box, hide, clip, scroll, collapse, fade;
    u8 line[4];
    bool bold, italic, mono, under, strike, tile_x, tile_y, cover, has_z;
    int font, line_height, indent;
    u32 color, back, back2;
    picture_t *picture;
    measure_t spot_x, spot_y;
    measure_t width, height, min_w, max_w, min_h, max_h, margin[4], padding[4], inset[4], basis, gap_x, gap_y;
    int border[4], radius, z, grow, shrink, opacity, spacing, order;
    u32 border_color[4];
    int ntracks, span, fill;
    track_t tracks[WEB_TRACKS];
    var_t *vars;
} style_t;

typedef struct chunk { struct chunk *next; int used; } chunk_t;
typedef struct arena { chunk_t *chunks; } arena_t;
void *arena_get(arena_t *a, usize n);
void arena_free(arena_t *a);

struct document;
typedef struct dnode {
    u8 type, tag;
    bool checked, changed_value, edited, hot;
    const char *name;
    struct dnode *parent, *first, *last, *prev, *next, *all;
    attr_t *attrs;
    char *text;
    struct document *doc;
    style_t *style;
    char *value;
    int caret, choice;
    int x, y, w, h;
    int wide, narrow;
    u32 measured;
    void *script;
    picture_t *picture;
    u32 *canvas;
    int canvas_w, canvas_h;
} dnode_t;

enum { DIRTY_STYLE = 1, DIRTY_LAYOUT = 2 };

typedef struct item {
    u8 kind, under, strike, clipped, fixed;
    int x, y, w, h;
    u32 color, back;
    const font_t *font;
    const char *text;
    int len, layer, order;
    dnode_t *node;
    rect_t clip;
} item_t;
enum { ITEM_BOX, ITEM_TEXT, ITEM_PICTURE, ITEM_CONTROL, ITEM_MARK, ITEM_CANVAS };

struct rules;
typedef struct document {
    dnode_t *root, *all;
    int nnodes;
    u32 dirty, generation;
    char url[URL_MAX], base[URL_MAX];
    picture_t *pictures;
    struct rules *rules;
    dnode_t *focus, *hover, *pressed;
    item_t *items;
    int nitems, citems;
    int view_w, view_h, page_w, page_h;
    u32 back;
    style_t *plain;
    arena_t words;
} document_t;

bool web_room(const document_t *d, usize bytes);
const char *web_name(const char *s, int n);
int web_tag(const char *name);
bool web_void(int tag);
document_t *doc_new(const char *url);
void doc_free(document_t *d);
void doc_sweep(document_t *d);
dnode_t *node_new(document_t *d, int type);
dnode_t *element_new(document_t *d, const char *name);
dnode_t *text_new(document_t *d, const char *s, int n);
bool node_insert(dnode_t *parent, dnode_t *n, dnode_t *before);
void node_remove(dnode_t *n);
bool node_contains(const dnode_t *a, const dnode_t *n);
dnode_t *node_after(dnode_t *n, dnode_t *top);
dnode_t *node_clone(dnode_t *n, bool deep);
void node_set_text(dnode_t *n, const char *s, int len);
void node_replace_text(dnode_t *n, const char *s);
const char *attr_get(const dnode_t *n, const char *name);
void attr_set(dnode_t *n, const char *name, const char *value);
void attr_remove(dnode_t *n, const char *name);
bool has_word(const char *list, const char *word, int n);
dnode_t *doc_by_id(document_t *d, const char *id);
dnode_t *doc_find_tag(document_t *d, int tag);
dnode_t *node_parent_tag(dnode_t *n, int tag);

typedef struct { char *s; int len, cap; bool full; } textbuf_t;
void tb_add(textbuf_t *b, const char *s, int n);
void tb_str(textbuf_t *b, const char *s);
char *tb_take(textbuf_t *b);
void node_text(const dnode_t *n, textbuf_t *b);
void node_html(const dnode_t *n, bool itself, textbuf_t *b);

typedef struct parser { document_t *doc; dnode_t *top, *at; char *s; int len, pos, cap, mark; bool fragment;
    dnode_t *joined;
    int joined_len, joined_cap;
} parser_t;
void parse_start(parser_t *p, document_t *d, dnode_t *top, const char *html, int len, bool fragment);
dnode_t *parse_run(parser_t *p);
void parse_write(parser_t *p, const char *html);
dnode_t *parse_written(parser_t *p);
void parse_end(parser_t *p);
void node_set_html(dnode_t *n, const char *html);

enum { FROM_BROWSER, FROM_PAGE };
void css_add(document_t *d, const char *text, const char *base, int origin);
void css_clear(document_t *d);
void css_update(document_t *d);
void css_style_free(style_t *s);
bool css_color(const char *v, u32 *out);
bool css_declared(const char *list, const char *name, char *out, int n);
void css_declare(dnode_t *n, const char *name, const char *value);
void css_value(dnode_t *n, const char *name, char *out, int size);
bool css_hot(document_t *d);
bool css_media(const char *query, int w, int h);
picture_t *picture_for(document_t *d, const char *base, const char *url);

const font_t *web_font(const style_t *s);
void doc_refresh(document_t *d);
void layout_page(document_t *d);
void paint_page(document_t *d, rect_t view, int scroll, bool focused);
dnode_t *page_hit(document_t *d, int x, int y, int scroll);

bool control_is(const dnode_t *n);
bool control_text(const dnode_t *n);
const char *control_kind(const dnode_t *n);
const char *control_value(dnode_t *n);
void control_set(dnode_t *n, const char *value);
bool control_checked(const dnode_t *n);
dnode_t *select_option(dnode_t *n, int index, int *count);
int select_choice(dnode_t *n);
void control_size(dnode_t *n, int *w, int *h);
void control_paint(dnode_t *n, rect_t r, bool focused);
bool control_key(dnode_t *n, key_t k);
void control_click(dnode_t *n, int x, int y);

void picture_draw(const picture_t *p, int x, int y, int w, int h);
bool picture_decode(const u8 *data, int len, picture_t *out);
bool jpeg_decode(const u8 *data, int len, picture_t *out);
