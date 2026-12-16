#include "board.h"

#define TREE_MAGIC 0xD00DFEEDu
#define DEEPEST 16

enum { NODE_START = 1, NODE_END, VALUE, NOTHING, TREE_END = 9 };

static const u8 *tree;
static u32 structure, strings, end;

static u32 get(const u8 *p) { return (u32)p[0] << 24 | p[1] << 16 | p[2] << 8 | p[3]; }
static const char *text(u32 at) { return (const char *)tree + at; }

bool tree_open(const void *at) {
    const u8 *p = at;
    if (!p || get(p) != TREE_MAGIC) return false;
    tree = p;
    structure = get(p + 8);
    strings = get(p + 12);
    end = structure + get(p + 36);
    return true;
}

u32 tree_size(void) { return tree ? get(tree + 4) : 0; }

static u32 next(u32 at) {
    switch (get(tree + at)) {
    case NODE_START: return at + 4 + (((u32)strlen(text(at + 4)) + 4) & ~3u);
    case VALUE: return at + 12 + ((get(tree + at + 4) + 3) & ~3u);
    case TREE_END: return end;
    }
    return at + 4;
}

const u8 *tree_value(int node, const char *name, int *len) {
    if (len) *len = 0;
    for (u32 at = next(node); at < end; at = next(at)) {
        u32 kind = get(tree + at);
        if (kind == NODE_START || kind == NODE_END) break;
        if (kind != VALUE || strcmp(text(strings + get(tree + at + 8)), name)) continue;
        if (len) *len = get(tree + at + 4);
        return tree + at + 12;
    }
    return NULL;
}

static int above(int node) {
    int path[DEEPEST], depth = 0;
    for (u32 at = structure; at < end; at = next(at)) {
        u32 kind = get(tree + at);
        if ((int)at == node) return depth ? path[depth - 1] : -1;
        if (kind == NODE_START && depth < DEEPEST) path[depth++] = at;
        else if (kind == NODE_END && depth) depth--;
    }
    return -1;
}

static bool has_text(const u8 *list, int len, const char *want) {
    int n = strlen(want) + 1;
    while (len >= n) {
        if (!memcmp(list, want, n)) return true;
        int skip = strlen((const char *)list) + 1;
        list += skip;
        len -= skip;
    }
    return false;
}

bool tree_on(int node) {
    const char *state = (const char *)tree_value(node, "status", NULL);
    return !state || !strcmp(state, "okay") || !strcmp(state, "ok");
}

int tree_find(const char *compatible, int after) {
    for (u32 at = after < 0 ? structure : next(after); at < end; at = next(at)) {
        int len;
        if (get(tree + at) != NODE_START) continue;
        const u8 *list = tree_value(at, "compatible", &len);
        if (list && has_text(list, len, compatible)) return at;
    }
    return -1;
}

int tree_child(int parent, int after) {
    for (u32 at = next(after < 0 ? parent : after); at < end; at = next(at))
        if (get(tree + at) == NODE_START && above(at) == parent) return at;
    return -1;
}

int tree_named(const char *name, int after) {
    int n = strlen(name);
    for (u32 at = after < 0 ? structure : next(after); at < end; at = next(at)) {
        const char *here = text(at + 4);
        if (get(tree + at) == NODE_START && !strncmp(here, name, n) && (!here[n] || here[n] == '@')) return at;
    }
    return -1;
}

static int cells(int node, const char *name, int usual) {
    const u8 *v = node < 0 ? NULL : tree_value(node, name, NULL);
    return v ? (int)get(v) : usual;
}

static u64 number(const u8 *p, int count) {
    u64 v = 0;
    for (int i = 0; i < count; i++) v = v << 32 | get(p + i * 4);
    return v;
}

bool tree_window(int node, int index, u32 *kind, u64 *from, u64 *to, u64 *size) {
    int len, a = cells(node, "#address-cells", 2), b = cells(above(node), "#address-cells", 2), s = cells(node, "#size-cells", 1);
    const u8 *v = tree_value(node, "ranges", &len);
    int one = (a + b + s) * 4;
    if (!v || !one || (index + 1) * one > len) return false;
    v += index * one;
    *kind = a == 3 ? get(v) : 0;
    *from = number(v, a);
    *to = number(v + a * 4, b);
    *size = number(v + (a + b) * 4, s);
    return true;
}

bool tree_place(int node, int index, u64 *at, u64 *size) {
    int len, up = above(node);
    if (up < 0) return false;
    int a = cells(up, "#address-cells", 2), s = cells(up, "#size-cells", 1), one = (a + s) * 4;
    const u8 *v = tree_value(node, "reg", &len);
    if (!v || !one || (index + 1) * one > len) return false;
    u64 here = number(v + index * one, a);
    if (size) *size = number(v + index * one + a * 4, s);
    for (int bus = up; above(bus) >= 0; bus = above(bus)) {
        u64 from, to, room;
        u32 kind;
        if (!tree_value(bus, "ranges", &len)) return false;
        bool found = !len;
        for (int i = 0; !found && tree_window(bus, i, &kind, &from, &to, &room); i++)
            if (here >= from && here - from < room) { here = here - from + to; found = true; }
        if (!found) return false;
    }
    *at = here;
    return true;
}
