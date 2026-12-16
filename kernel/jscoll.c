#include "jsint.h"

#define FIRST_SLOTS 16

static u32 key_hash(jsv k) {
    u32 h = 2166136261u;
    switch (k.t) {
    case JS_STR:
        for (int i = 0; i < k.u.s->len; i++) h = (h ^ (u8)k.u.s->s[i]) * 16777619u;
        return h;
    case JS_NUM: {
        if (k.u.n == 0 || jm_isnan(k.u.n)) return (u32)k.t;
        union { double d; u64 bits; } n = {k.u.n};
        return (u32)(n.bits ^ n.bits >> 32) * 2654435761u >> 3;
    }
    case JS_SYM: case JS_OBJ: return (u32)((uptr)k.u.o >> 4) * 2654435761u >> 3;
    case JS_BOOL: return 11 + k.u.b;
    }
    return 7u + k.t;
}

static int find_entry(map_t *m, jsv k) {
    if (!m->icap) return -1;
    u32 mask = m->icap - 1;
    for (u32 h = key_hash(k) & mask; m->idx[h]; h = (h + 1) & mask) {
        mapent_t *e = &m->e[m->idx[h] - 1];
        if (!e->dead && js_samevalue(e->k, k, true)) return m->idx[h] - 1;
    }
    return -1;
}
static void index_entry(map_t *m, int at) {
    u32 mask = m->icap - 1, h = key_hash(m->e[at].k) & mask;
    while (m->idx[h]) h = (h + 1) & mask;
    m->idx[h] = at + 1;
}
static void put_entry(js *J, map_t *m, jsv k, jsv v) {
    int at = find_entry(m, k);
    if (at >= 0) { m->e[at].v = v; return; }
    if (m->n == m->cap) {
        int cap = m->cap ? m->cap * 2 : FIRST_SLOTS / 2;
        m->e = js_realloc(J, m->e, cap * sizeof(mapent_t));
        m->cap = cap;
    }
    if (k.t == JS_NUM && k.u.n == 0) k.u.n = 0;
    m->e[m->n++] = (mapent_t){k, v, false};
    m->live++;
    if (m->n * 2 <= m->icap) { index_entry(m, m->n - 1); return; }
    int slots = m->icap ? m->icap * 2 : FIRST_SLOTS;
    int *fresh = js_alloc(J, slots * sizeof(int));
    js_dealloc(m->idx);
    m->idx = fresh;
    m->icap = slots;
    memset(fresh, 0, slots * sizeof(int));
    for (int i = 0; i < m->n; i++) if (!m->e[i].dead) index_entry(m, i);
}

void js_map_mark(js *J, map_t *m) {
    for (int i = 0; i < m->n; i++) if (!m->e[i].dead) { js_mark(J, m->e[i].k); js_mark(J, m->e[i].v); }
}
void js_map_free(map_t *m) { js_dealloc(m->e); js_dealloc(m->idx); }

static map_t *this_map(js *J, jsv t, int kind) {
    if (t.t != JS_OBJ || t.u.o->kind != kind) js_throwf(J, E_TYPE, "this is not a %s", kind == O_MAP ? "Map" : "Set");
    return t.u.o->ext;
}

static jsv make_collection(js *J, int argc, jsv *argv, int kind) {
    if (J->newtarget.t == JS_UNDEF) js_throwf(J, E_TYPE, "a %s needs 'new'", kind == O_MAP ? "Map" : "Set");
    jsobj *proto;
    js_newtarget_proto(J, kind == O_MAP ? J->MapProto : J->SetProto, &proto);
    jsobj *o = js_mkobj(J, kind, proto);
    o->ext = js_alloc(J, sizeof(map_t));
    if (IS_NULLISH(ARG(argc, argv, 0))) return V_OBJ(o);
    jsobj *items = js_collect(J, argv[0]).u.o;
    for (int i = 0; i < items->len; i++) {
        jsv item = items->items[i];
        if (kind == O_SET) { put_entry(J, o->ext, item, item); continue; }
        if (item.t != JS_OBJ) js_throwf(J, E_TYPE, "a Map needs [key, value] pairs");
        jsv key = js_getindex(J, item, 0), value = js_getindex(J, item, 1);
        put_entry(J, o->ext, key, value);
    }
    return V_OBJ(o);
}
static bool remove_entry(map_t *m, jsv k) {
    int at = find_entry(m, k);
    if (at < 0) return false;
    m->e[at] = (mapent_t){JSV_UNDEF, JSV_UNDEF, true};
    m->live--;
    return true;
}
static void clear_entries(map_t *m) {
    for (int i = 0; i < m->n; i++) m->e[i] = (mapent_t){JSV_UNDEF, JSV_UNDEF, true};
    m->live = 0;
    if (m->icap) memset(m->idx, 0, m->icap * sizeof(int));
}
static jsv each_entry(js *J, jsv t, map_t *m, int argc, jsv *argv) {
    if (!IS_CALLABLE(ARG(argc, argv, 0))) js_throwf(J, E_TYPE, "forEach needs a function");
    for (int i = 0; i < m->n; i++) {
        if (m->e[i].dead) continue;
        jsv args[3] = {m->e[i].v, m->e[i].k, t};
        js_callv(J, argv[0], ARG(argc, argv, 1), 3, args);
    }
    return JSV_UNDEF;
}

NATIVE(map_ctor) { return make_collection(J, argc, argv, O_MAP); }
NATIVE(map_get) { map_t *m = this_map(J, t, O_MAP); int at = find_entry(m, ARG(argc, argv, 0)); return at < 0 ? JSV_UNDEF : m->e[at].v; }
NATIVE(map_set) { put_entry(J, this_map(J, t, O_MAP), ARG(argc, argv, 0), ARG(argc, argv, 1)); return t; }
NATIVE(map_has) { return V_BOOL(find_entry(this_map(J, t, O_MAP), ARG(argc, argv, 0)) >= 0); }
NATIVE(map_delete) { return V_BOOL(remove_entry(this_map(J, t, O_MAP), ARG(argc, argv, 0))); }
NATIVE(map_clear) { clear_entries(this_map(J, t, O_MAP)); return JSV_UNDEF; }
NATIVE(map_size) { return V_NUM(this_map(J, t, O_MAP)->live); }
NATIVE(map_foreach) { return each_entry(J, t, this_map(J, t, O_MAP), argc, argv); }
NATIVE(map_keys) { this_map(J, t, O_MAP); return js_make_iter(J, IT_MAP_KEYS, t); }
NATIVE(map_values) { this_map(J, t, O_MAP); return js_make_iter(J, IT_MAP_VALUES, t); }
NATIVE(map_entries) { this_map(J, t, O_MAP); return js_make_iter(J, IT_MAP_ENTRIES, t); }

NATIVE(set_ctor) { return make_collection(J, argc, argv, O_SET); }
NATIVE(set_add) { put_entry(J, this_map(J, t, O_SET), ARG(argc, argv, 0), ARG(argc, argv, 0)); return t; }
NATIVE(set_has) { return V_BOOL(find_entry(this_map(J, t, O_SET), ARG(argc, argv, 0)) >= 0); }
NATIVE(set_delete) { return V_BOOL(remove_entry(this_map(J, t, O_SET), ARG(argc, argv, 0))); }
NATIVE(set_clear) { clear_entries(this_map(J, t, O_SET)); return JSV_UNDEF; }
NATIVE(set_size) { return V_NUM(this_map(J, t, O_SET)->live); }
NATIVE(set_foreach) { return each_entry(J, t, this_map(J, t, O_SET), argc, argv); }
NATIVE(set_values) { this_map(J, t, O_SET); return js_make_iter(J, IT_MAP_KEYS, t); }
NATIVE(set_entries) { this_map(J, t, O_SET); return js_make_iter(J, IT_MAP_ENTRIES, t); }

static void tag_proto(js *J, jsobj *proto, const char *name) { js_defprop(J, proto, J->sym_toStringTag, V_STR(js_istr(J, name)), P_HIDDEN | P_RO); }

void js_init_collections(js *J) {
    static const method_t map_core[] = {{"get", map_get, 1}, {"set", map_set, 2}, {"has", map_has, 1}, {"delete", map_delete, 1}, {0}};
    static const method_t map_walk[] = {{"clear", map_clear, 0}, {"forEach", map_foreach, 1}, {"keys", map_keys, 0}, {"values", map_values, 0}, {0}};
    static const method_t set_core[] = {{"add", set_add, 1}, {"has", set_has, 1}, {"delete", set_delete, 1}, {0}};
    static const method_t set_walk[] = {{"clear", set_clear, 0}, {"forEach", set_foreach, 1}, {"entries", set_entries, 0}, {0}};

    jsobj *M = J->MapProto, *S = J->SetProto;
    js_make_ctor(J, "Map", map_ctor, 0, M);
    js_methods(J, M, map_core);
    js_methods(J, M, map_walk);
    js_getter(J, M, "size", map_size);
    js_defprop(J, M, J->sym_iterator, V_OBJ(js_method(J, M, "entries", map_entries, 0)), P_HIDDEN);
    tag_proto(J, M, "Map");

    js_make_ctor(J, "Set", set_ctor, 0, S);
    js_methods(J, S, set_core);
    js_methods(J, S, set_walk);
    js_getter(J, S, "size", set_size);
    jsv values = V_OBJ(js_method(J, S, "values", set_values, 0));
    js_defprop(J, S, js_istr(J, "keys"), values, P_HIDDEN);
    js_defprop(J, S, J->sym_iterator, values, P_HIDDEN);
    tag_proto(J, S, "Set");

    jsobj *WM = js_mkobj(J, O_PLAIN, J->ObjectProto), *WS = js_mkobj(J, O_PLAIN, J->ObjectProto);
    js_make_ctor(J, "WeakMap", map_ctor, 0, WM);
    js_methods(J, WM, map_core);
    tag_proto(J, WM, "WeakMap");
    js_make_ctor(J, "WeakSet", set_ctor, 0, WS);
    js_methods(J, WS, set_core);
    tag_proto(J, WS, "WeakSet");
}
