#pragma once
#include "web.h"

#define CSS_PROPS(X) X(display, "display") X(position, "position") X(float_, "float") X(clear, "clear") X(visibility, "visibility") \
    X(overflow, "overflow") X(overflow_x, "overflow-x") X(overflow_y, "overflow-y") X(opacity, "opacity") X(z_index, "z-index") \
    X(width, "width") X(height, "height") X(min_width, "min-width") X(max_width, "max-width") X(min_height, "min-height") \
    X(max_height, "max-height") X(box_sizing, "box-sizing") X(cursor, "cursor") \
    X(margin, "margin") X(margin_top, "margin-top") X(margin_right, "margin-right") X(margin_bottom, "margin-bottom") X(margin_left, "margin-left") \
    X(margin_inline, "margin-inline") X(margin_block, "margin-block") \
    X(padding, "padding") X(padding_top, "padding-top") X(padding_right, "padding-right") X(padding_bottom, "padding-bottom") \
    X(padding_left, "padding-left") X(padding_inline, "padding-inline") X(padding_block, "padding-block") \
    X(inset, "inset") X(top, "top") X(right, "right") X(bottom, "bottom") X(left, "left") \
    X(border, "border") X(border_top, "border-top") X(border_right, "border-right") X(border_bottom, "border-bottom") X(border_left, "border-left") \
    X(border_width, "border-width") X(border_style, "border-style") X(border_color, "border-color") \
    X(border_top_width, "border-top-width") X(border_right_width, "border-right-width") X(border_bottom_width, "border-bottom-width") \
    X(border_left_width, "border-left-width") X(border_top_color, "border-top-color") X(border_right_color, "border-right-color") \
    X(border_bottom_color, "border-bottom-color") X(border_left_color, "border-left-color") X(border_top_style, "border-top-style") \
    X(border_right_style, "border-right-style") X(border_bottom_style, "border-bottom-style") X(border_left_style, "border-left-style") \
    X(border_radius, "border-radius") X(border_collapse, "border-collapse") X(border_spacing, "border-spacing") \
    X(color, "color") X(background, "background") X(background_color, "background-color") X(background_image, "background-image") \
    X(background_repeat, "background-repeat") X(background_size, "background-size") X(background_position, "background-position") \
    X(font, "font") X(font_size, "font-size") X(font_weight, "font-weight") X(font_style, "font-style") X(font_family, "font-family") \
    X(line_height, "line-height") X(text_align, "text-align") X(text_decoration, "text-decoration") X(text_decoration_line, "text-decoration-line") \
    X(text_transform, "text-transform") X(text_indent, "text-indent") X(white_space, "white-space") X(vertical_align, "vertical-align") \
    X(list_style, "list-style") X(list_style_type, "list-style-type") \
    X(flex, "flex") X(flex_direction, "flex-direction") X(flex_wrap, "flex-wrap") X(flex_flow, "flex-flow") X(flex_grow, "flex-grow") \
    X(flex_shrink, "flex-shrink") X(flex_basis, "flex-basis") X(justify_content, "justify-content") X(align_items, "align-items") \
    X(align_self, "align-self") X(order, "order") X(gap, "gap") X(row_gap, "row-gap") X(column_gap, "column-gap") \
    X(grid_template_columns, "grid-template-columns") X(grid_column, "grid-column") X(place_items, "place-items")
enum {
    CSS_unknown,
#define X(id, name) CSS_##id,
    CSS_PROPS(X)
#undef X
    CSS_custom
};

int css_prop(const char *name);
typedef struct decl { struct decl *next; u8 prop; bool important; const char *name; char *value; } decl_t;
char *arena_text(arena_t *a, const char *s, int n);

typedef struct selector selector_t;
selector_t *css_compile(arena_t *a, const char *text);
bool css_test(const selector_t *s, dnode_t *n);
decl_t *css_parse_decls(arena_t *a, const char *s, int n);

typedef struct match { const decl_t *decls; const char *base; int weight, order, origin; } match_t;
int css_collect(document_t *d, dnode_t *n, match_t *out, int max);
arena_t *css_vars(document_t *d);
void css_apply(document_t *d, dnode_t *n, style_t *s, const style_t *parent, const decl_t *decl, const char *base);
void css_hints(dnode_t *n, style_t *s);
