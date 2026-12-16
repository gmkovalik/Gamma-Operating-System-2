#include "jsint.h"

#define SYMBOL_UNNAMED (-7)
#define GEN_NEXT_MARK 7001
#define MIN_INTERVAL_MS 1

void js_methods(js *J, jsobj *o, const method_t *list) {
    for (; list->name; list++) js_method(J, o, list->name, list->fn, list->nargs);
}

jsv js_make_ctor(js *J, const char *name, js_native f, int nargs, jsobj *proto) {
    jsv ctor = js_mkfn(J, name, f, nargs);
    js_defprop(J, ctor.u.o, J->s_prototype, V_OBJ(proto), P_HIDDEN | P_RO);
    js_defprop(J, proto, J->s_constructor, ctor, P_HIDDEN);
    js_defprop(J, J->global, js_istr(J, name), ctor, P_HIDDEN);
    return ctor;
}

jsobj *js_ownkeys(js *J, jsobj *o, int want) {
    jsobj *keys = js_mkarray(J, 0);
    bool hidden = want & KEYS_HIDDEN;
    if (want & KEYS_STRINGS) {
        int count = 0;
        if (o->kind == O_ARRAY || o->kind == O_ARGS) count = o->len;
        if (o->kind == O_BOXED && o->prim.t == JS_STR) count = js_ulen(o->prim.u.s);
        for (int i = 0; i < count; i++) js_array_push(J, keys, V_STR(js_keystr(J, V_NUM(i))));

        int idx, first = keys->len;
        for (int i = 0; i < o->nprops; i++) {
            prop_t *p = &o->props[i];
            if ((p->flags & P_HIDDEN && !hidden) || !js_arrindex(p->k, &idx)) continue;
            js_array_push(J, keys, V_STR(p->k));
            int at = keys->len - 1, other;
            while (at > first && js_arrindex(keys->items[at - 1].u.s, &other) && other > idx) { keys->items[at] = keys->items[at - 1]; at--; }
            keys->items[at] = V_STR(p->k);
        }
        if (hidden && (o->kind == O_ARRAY || (o->kind == O_BOXED && o->prim.t == JS_STR))) js_array_push(J, keys, V_STR(J->s_length));
        for (int i = 0; i < o->nprops; i++) {
            prop_t *p = &o->props[i];
            if (p->k->sym || (p->flags & P_HIDDEN && !hidden) || js_arrindex(p->k, &idx)) continue;
            if (p->k->s[0] == '#' && p->flags & P_HIDDEN) continue;
            js_array_push(J, keys, V_STR(p->k));
        }
    }
    if (want & KEYS_SYMBOLS)
        for (int i = 0; i < o->nprops; i++) {
            prop_t *p = &o->props[i];
            if (p->k->sym && (hidden || !(p->flags & P_HIDDEN))) js_array_push(J, keys, V_STR(p->k));
        }
    return keys;
}

static bool own_property(js *J, jsobj *o, jsstr *k, prop_t *out) {
    int idx;
    memset(out, 0, sizeof *out);
    out->k = k;
    jsobj *text = o->kind == O_BOXED && o->prim.t == JS_STR ? o : NULL;
    bool list = o->kind == O_ARRAY || o->kind == O_ARGS;
    if ((list || text) && js_arrindex(k, &idx)) {
        int n = list ? o->len : js_ulen(o->prim.u.s);
        if (idx < n) {
            out->v = list ? o->items[idx] : V_STR(js_usub(J, o->prim.u.s, idx, idx + 1));
            out->flags = text || o->frozen ? P_RO : 0;
            return true;
        }
    }
    bool callable = IS_CALLABLE(V_OBJ(o));
    prop_t *p = js_ownprop(o, k);
    if (p) { *out = *p; if (o->frozen && !(p->flags & P_ACCESSOR)) out->flags |= P_RO; return true; }
    if ((k == J->s_length && (list || text || callable)) || (callable && k == J->s_name)) {
        out->v = js_getp(J, V_OBJ(o), k);
        out->flags = P_HIDDEN | (list ? 0 : P_RO);
        return true;
    }
    if (k == J->s_prototype && o->kind == O_FUNC) {
        out->v = js_getp(J, V_OBJ(o), k);
        out->flags = P_HIDDEN;
        return out->v.t == JS_OBJ;
    }
    return false;
}

static jsv bound_property(js *J, jsobj *o, jsstr *k) {
    prop_t p;
    if (!own_property(J, o, k, &p)) return JSV_UNDEF;
    bool fixed = k == J->s_length && (o->kind == O_ARRAY || o->kind == O_BOXED);
    jsobj *d = js_mkobj(J, O_PLAIN, J->ObjectProto);
    if (p.flags & P_ACCESSOR) {
        js_defprop(J, d, J->s_get, p.v, 0);
        js_defprop(J, d, J->s_set, p.set, 0);
    } else {
        js_defprop(J, d, J->s_value, p.v, 0);
        js_defprop(J, d, J->s_writable, V_BOOL(!(p.flags & P_RO)), 0);
    }
    js_defprop(J, d, J->s_enumerable, V_BOOL(!(p.flags & P_HIDDEN)), 0);
    js_defprop(J, d, J->s_configurable, V_BOOL(!o->frozen && !o->sealed && !fixed), 0);
    return V_OBJ(d);
}

static void define_property(js *J, jsobj *o, jsstr *k, jsv desc) {
    if (desc.t != JS_OBJ) js_throwf(J, E_TYPE, "a property description must be an object");
    prop_t old;
    bool exists = own_property(J, o, k, &old);
    if (o->frozen || (!exists && o->noext)) js_throwf(J, E_TYPE, "cannot define property '%s', the object is not extensible", k->s);

    u8 flags = exists ? old.flags & (P_HIDDEN | P_RO) : P_HIDDEN | P_RO;
    if (js_hasprop(J, desc.u.o, J->s_enumerable)) flags = js_truthy(js_getp(J, desc, J->s_enumerable)) ? flags & ~P_HIDDEN : flags | P_HIDDEN;
    if (js_hasprop(J, desc.u.o, J->s_writable)) flags = js_truthy(js_getp(J, desc, J->s_writable)) ? flags & ~P_RO : flags | P_RO;

    bool has_get = js_hasprop(J, desc.u.o, J->s_get), has_set = js_hasprop(J, desc.u.o, J->s_set);
    if (has_get || has_set) {
        jsv get = js_getp(J, desc, J->s_get), set = js_getp(J, desc, J->s_set);
        if ((get.t != JS_UNDEF && !IS_CALLABLE(get)) || (set.t != JS_UNDEF && !IS_CALLABLE(set))) js_throwf(J, E_TYPE, "a getter or setter must be a function");
        js_defaccessor(J, o, k, get, set, flags & P_HIDDEN);
        return;
    }
    bool has_value = js_hasprop(J, desc.u.o, J->s_value);
    jsv v = has_value ? js_getp(J, desc, J->s_value) : old.v;
    int idx;
    if (o->kind == O_ARRAY && (k == J->s_length || js_arrindex(k, &idx))) { if (has_value || !exists) js_setp(J, V_OBJ(o), k, v); return; }
    if (exists && old.flags & P_ACCESSOR && !has_value) { js_defaccessor(J, o, k, JSV_UNDEF, JSV_UNDEF, flags & P_HIDDEN); return; }
    js_defprop(J, o, k, v, flags);
}

static void define_all(js *J, jsobj *o, jsv descs) {
    jsobj *src = js_toobject(J, descs);
    jsobj *keys = js_ownkeys(J, src, KEYS_STRINGS | KEYS_SYMBOLS);
    for (int i = 0; i < keys->len; i++) define_property(J, o, keys->items[i].u.s, js_getp(J, V_OBJ(src), keys->items[i].u.s));
}

static bool set_proto(jsobj *o, jsv proto) {
    jsobj *p = proto.t == JS_OBJ ? proto.u.o : NULL;
    if (o->proto == p) return true;
    if (o->noext) return false;
    for (jsobj *q = p; q; q = q->proto) if (q == o) return false;
    o->proto = p;
    return true;
}

static jsobj *need_object(js *J, int argc, jsv *argv, const char *who) {
    jsv v = ARG(argc, argv, 0);
    if (v.t != JS_OBJ) js_throwf(J, E_TYPE, "%s needs an object", who);
    return v.u.o;
}

NATIVE(object_ctor) {
    if (J->newtarget.t == JS_OBJ && J->newtarget.u.o != J->Object) {
        jsobj *proto;
        js_newtarget_proto(J, J->ObjectProto, &proto);
        return V_OBJ(js_mkobj(J, O_PLAIN, proto));
    }
    if (IS_NULLISH(ARG(argc, argv, 0))) return V_OBJ(js_mkobj(J, O_PLAIN, J->ObjectProto));
    return V_OBJ(js_toobject(J, argv[0]));
}
NATIVE(object_keys) { return V_OBJ(js_ownkeys(J, js_toobject(J, ARG(argc, argv, 0)), KEYS_STRINGS)); }
NATIVE(object_values) {
    jsobj *o = js_toobject(J, ARG(argc, argv, 0)), *keys = js_ownkeys(J, o, KEYS_STRINGS);
    for (int i = 0; i < keys->len; i++) keys->items[i] = js_getp(J, V_OBJ(o), keys->items[i].u.s);
    return V_OBJ(keys);
}
NATIVE(object_entries) {
    jsobj *o = js_toobject(J, ARG(argc, argv, 0)), *keys = js_ownkeys(J, o, KEYS_STRINGS);
    for (int i = 0; i < keys->len; i++) {
        jsobj *pair = js_mkarray(J, 2);
        pair->items[0] = keys->items[i];
        pair->items[1] = js_getp(J, V_OBJ(o), keys->items[i].u.s);
        keys->items[i] = V_OBJ(pair);
    }
    return V_OBJ(keys);
}
NATIVE(object_assign) {
    jsv target = V_OBJ(js_toobject(J, ARG(argc, argv, 0)));
    for (int a = 1; a < argc; a++) {
        if (IS_NULLISH(argv[a])) continue;
        jsobj *src = js_toobject(J, argv[a]);
        jsobj *keys = js_ownkeys(J, src, KEYS_STRINGS | KEYS_SYMBOLS);
        for (int i = 0; i < keys->len; i++) js_setp(J, target, keys->items[i].u.s, js_getp(J, V_OBJ(src), keys->items[i].u.s));
    }
    return target;
}
static void lock_object(jsobj *o, bool freeze) {
    o->noext = o->sealed = 1;
    if (freeze) o->frozen = 1;
}
NATIVE(object_freeze) { jsv v = ARG(argc, argv, 0); if (v.t == JS_OBJ) lock_object(v.u.o, true); return v; }
NATIVE(object_seal) { jsv v = ARG(argc, argv, 0); if (v.t == JS_OBJ) lock_object(v.u.o, false); return v; }
NATIVE(object_prevent) { jsv v = ARG(argc, argv, 0); if (v.t == JS_OBJ) v.u.o->noext = 1; return v; }
static bool is_empty(jsobj *o) { return !o->nprops && !o->len; }
NATIVE(object_isfrozen) { jsv v = ARG(argc, argv, 0); return V_BOOL(v.t != JS_OBJ || v.u.o->frozen || (v.u.o->noext && is_empty(v.u.o))); }
NATIVE(object_issealed) { jsv v = ARG(argc, argv, 0); return V_BOOL(v.t != JS_OBJ || v.u.o->sealed || (v.u.o->noext && is_empty(v.u.o))); }
NATIVE(object_isextensible) { jsv v = ARG(argc, argv, 0); return V_BOOL(v.t == JS_OBJ && !v.u.o->noext); }
NATIVE(object_create) {
    jsv proto = ARG(argc, argv, 0);
    if (proto.t != JS_OBJ && proto.t != JS_NULL) js_throwf(J, E_TYPE, "Object.create needs an object or null");
    jsobj *o = js_mkobj(J, O_PLAIN, proto.t == JS_OBJ ? proto.u.o : NULL);
    if (ARG(argc, argv, 1).t != JS_UNDEF) define_all(J, o, argv[1]);
    return V_OBJ(o);
}
NATIVE(object_getproto) { jsobj *p = js_toobject(J, ARG(argc, argv, 0))->proto; return p ? V_OBJ(p) : JSV_NULL; }
NATIVE(object_setproto) {
    jsv o = ARG(argc, argv, 0), p = ARG(argc, argv, 1);
    if (p.t != JS_OBJ && p.t != JS_NULL) js_throwf(J, E_TYPE, "a prototype must be an object or null");
    if (o.t == JS_OBJ && !set_proto(o.u.o, p)) js_throwf(J, E_TYPE, "cannot set this prototype");
    return o;
}
NATIVE(object_defprop) {
    jsobj *o = need_object(J, argc, argv, "Object.defineProperty");
    define_property(J, o, js_keystr(J, ARG(argc, argv, 1)), ARG(argc, argv, 2));
    return V_OBJ(o);
}
NATIVE(object_defprops) { jsobj *o = need_object(J, argc, argv, "Object.defineProperties"); define_all(J, o, ARG(argc, argv, 1)); return V_OBJ(o); }
NATIVE(object_names) { return V_OBJ(js_ownkeys(J, js_toobject(J, ARG(argc, argv, 0)), KEYS_STRINGS | KEYS_HIDDEN)); }
NATIVE(object_symbols) { return V_OBJ(js_ownkeys(J, js_toobject(J, ARG(argc, argv, 0)), KEYS_SYMBOLS | KEYS_HIDDEN)); }
NATIVE(object_getdesc) { return bound_property(J, js_toobject(J, ARG(argc, argv, 0)), js_keystr(J, ARG(argc, argv, 1))); }
NATIVE(object_getdescs) {
    jsobj *o = js_toobject(J, ARG(argc, argv, 0)), *out = js_mkobj(J, O_PLAIN, J->ObjectProto);
    jsobj *keys = js_ownkeys(J, o, KEYS_STRINGS | KEYS_SYMBOLS | KEYS_HIDDEN);
    for (int i = 0; i < keys->len; i++) js_defprop(J, out, keys->items[i].u.s, bound_property(J, o, keys->items[i].u.s), 0);
    return V_OBJ(out);
}
NATIVE(object_fromentries) {
    jsobj *list = js_collect(J, ARG(argc, argv, 0)).u.o, *o = js_mkobj(J, O_PLAIN, J->ObjectProto);
    for (int i = 0; i < list->len; i++) js_defprop(J, o, js_keystr(J, js_getindex(J, list->items[i], 0)), js_getindex(J, list->items[i], 1), 0);
    return V_OBJ(o);
}
NATIVE(object_is) { return V_BOOL(js_samevalue(ARG(argc, argv, 0), ARG(argc, argv, 1), false)); }
NATIVE(object_hasown) { prop_t p; return V_BOOL(own_property(J, js_toobject(J, ARG(argc, argv, 0)), js_keystr(J, ARG(argc, argv, 1)), &p)); }
NATIVE(object_groupby) {
    jsobj *list = js_collect(J, ARG(argc, argv, 0)).u.o, *o = js_mkobj(J, O_PLAIN, NULL);
    for (int i = 0; i < list->len; i++) {
        jsv args[2] = {list->items[i], V_NUM(i)};
        jsstr *key = js_keystr(J, js_callv(J, ARG(argc, argv, 1), JSV_UNDEF, 2, args));
        if (!js_ownprop(o, key)) js_defprop(J, o, key, V_OBJ(js_mkarray(J, 0)), 0);
        js_array_push(J, js_ownprop(o, key)->v.u.o, list->items[i]);
    }
    return V_OBJ(o);
}

NATIVE(objproto_hasown) { prop_t p; jsstr *k = js_keystr(J, ARG(argc, argv, 0)); return V_BOOL(own_property(J, js_toobject(J, t), k, &p)); }
NATIVE(objproto_isproto) {
    jsv v = ARG(argc, argv, 0);
    if (v.t != JS_OBJ || t.t != JS_OBJ) return V_BOOL(0);
    for (jsobj *p = v.u.o->proto; p; p = p->proto) if (p == t.u.o) return V_BOOL(1);
    return V_BOOL(0);
}
NATIVE(objproto_isenum) { prop_t p; return V_BOOL(own_property(J, js_toobject(J, t), js_keystr(J, ARG(argc, argv, 0)), &p) && !(p.flags & P_HIDDEN)); }
static const char *object_tag(js *J, jsv v) {
    if (v.t == JS_UNDEF) return "Undefined";
    if (v.t == JS_NULL) return "Null";
    jsv tag = js_getp(J, v, J->sym_toStringTag);
    if (tag.t == JS_STR) return tag.u.s->s;
    if (IS_CALLABLE(v)) return "Function";
    jsobj *o = js_toobject(J, v);
    switch (o->kind) {
    case O_ARRAY: return "Array";
    case O_ERROR: return "Error";
    case O_DATE: return "Date";
    case O_REGEXP: return "RegExp";
    case O_ARGS: return "Arguments";
    case O_HOST: return o->cls->name;
    case O_BOXED: return o->prim.t == JS_STR ? "String" : o->prim.t == JS_NUM ? "Number" : o->prim.t == JS_BOOL ? "Boolean" : "Symbol";
    }
    return "Object";
}
NATIVE(objproto_tostring) {
    char b[120];
    int n = jsnprintf(b, sizeof b, "[object %.100s]", object_tag(J, t));
    return V_STR(js_mkstr(J, b, n));
}
NATIVE(objproto_tolocale) { return js_callv(J, js_getp(J, t, J->s_toString), t, 0, NULL); }
NATIVE(objproto_valueof) { return V_OBJ(js_toobject(J, t)); }
NATIVE(objproto_getproto) { jsobj *p = js_toobject(J, t)->proto; return p ? V_OBJ(p) : JSV_NULL; }
NATIVE(objproto_setproto) {
    jsv p = ARG(argc, argv, 0);
    if (t.t == JS_OBJ && (p.t == JS_OBJ || p.t == JS_NULL) && !set_proto(t.u.o, p)) js_throwf(J, E_TYPE, "cannot set this prototype");
    return JSV_UNDEF;
}

static void init_object(js *J) {
    static const method_t statics[] = {
        {"keys", object_keys, 1}, {"values", object_values, 1}, {"entries", object_entries, 1}, {"assign", object_assign, 2},
        {"freeze", object_freeze, 1}, {"isFrozen", object_isfrozen, 1}, {"seal", object_seal, 1}, {"isSealed", object_issealed, 1},
        {"preventExtensions", object_prevent, 1}, {"isExtensible", object_isextensible, 1}, {"create", object_create, 2},
        {"getPrototypeOf", object_getproto, 1}, {"setPrototypeOf", object_setproto, 2}, {"defineProperty", object_defprop, 3},
        {"defineProperties", object_defprops, 2}, {"getOwnPropertyNames", object_names, 1}, {"getOwnPropertySymbols", object_symbols, 1},
        {"getOwnPropertyDescriptor", object_getdesc, 2}, {"getOwnPropertyDescriptors", object_getdescs, 1},
        {"fromEntries", object_fromentries, 1}, {"is", object_is, 2}, {"hasOwn", object_hasown, 2}, {"groupBy", object_groupby, 2}, {0}};
    static const method_t methods[] = {
        {"hasOwnProperty", objproto_hasown, 1}, {"isPrototypeOf", objproto_isproto, 1}, {"propertyIsEnumerable", objproto_isenum, 1},
        {"toString", objproto_tostring, 0}, {"toLocaleString", objproto_tolocale, 0}, {"valueOf", objproto_valueof, 0}, {0}};
    J->Object = js_make_ctor(J, "Object", object_ctor, 1, J->ObjectProto).u.o;
    js_methods(J, J->Object, statics);
    js_methods(J, J->ObjectProto, methods);
    js_defaccessor(J, J->ObjectProto, js_istr(J, "__proto__"), js_mkfn(J, "get __proto__", objproto_getproto, 0), js_mkfn(J, "set __proto__", objproto_setproto, 1), P_HIDDEN);
}

jsstr *js_fn_source(js *J, jsobj *f) {
    if (f->kind == O_FUNC && f->fn->sc && f->fn->sc->src) return js_mkstr(J, f->fn->sc->src, f->fn->sc->srclen);
    char b[200];
    jsv name = js_fnname(J, f);
    int n = jsnprintf(b, sizeof b, "function %.140s() { [native code] }", name.t == JS_STR ? name.u.s->s : "");
    return js_mkstr(J, b, n);
}

static jsv run_source(js *J, const char *src, int len, const char *file) {
    char err[300];
    char *copy = js_arena(J, len + 1);
    memcpy(copy, src, len);
    copy[len] = 0;
    node *prog = js_parse(J, copy, len, file, false, err, sizeof err);
    if (!prog) {
        const char *text = strchr(err, ':');
        js_throwf(J, E_SYNTAX, "%s", text ? text + 2 : err);
    }
    return js_run_program(J, prog);
}

NATIVE(function_ctor) {
    jsstr *src = js_istr(J, "(function anonymous(");
    for (int i = 0; i + 1 < argc; i++) {
        if (i) src = js_concat(J, src, js_istr(J, ","));
        src = js_concat(J, src, js_tostring(J, argv[i]));
    }
    src = js_concat(J, src, js_istr(J, "\n) {\n"));
    if (argc) src = js_concat(J, src, js_tostring(J, argv[argc - 1]));
    src = js_concat(J, src, js_istr(J, "\n})"));
    return run_source(J, src->s, src->len, "Function");
}
NATIVE(function_noop) { return JSV_UNDEF; }
NATIVE(function_call) { return js_callv(J, t, ARG(argc, argv, 0), argc > 1 ? argc - 1 : 0, argv + 1); }
static jsobj *arg_list(js *J, jsv list) {
    if (IS_NULLISH(list)) return js_mkarray(J, 0);
    if (list.t != JS_OBJ) js_throwf(J, E_TYPE, "the argument list must be an array");
    if (list.u.o->kind == O_ARRAY) return list.u.o;
    int n = (int)js_lengthof(J, list);
    jsobj *a = js_mkarray(J, n);
    for (int i = 0; i < n; i++) a->items[i] = js_getindex(J, list, i);
    return a;
}
static jsv call_list(js *J, jsv fn, jsv self, jsv list) {
    jsobj *a = arg_list(J, list), *volatile copy = js_mkarray(J, a->len);
    if (a->len) memcpy(copy->items, a->items, a->len * sizeof(jsv));
    return js_callv(J, fn, self, copy->len, copy->items);
}
NATIVE(function_apply) { return call_list(J, t, ARG(argc, argv, 0), ARG(argc, argv, 1)); }
NATIVE(function_bind) {
    if (!IS_CALLABLE(t)) js_throwf(J, E_TYPE, "bind needs a function");
    jsobj *f = js_mkobj(J, O_BOUND, t.u.o->proto);
    f->bfn = t;
    f->bthis = ARG(argc, argv, 0);
    if (argc > 1) {
        f->bargs = js_alloc(J, (argc - 1) * sizeof(jsv));
        memcpy(f->bargs, argv + 1, (argc - 1) * sizeof(jsv));
        f->nbargs = argc - 1;
    }
    double left = js_lengthof(J, t) - f->nbargs;
    js_defprop(J, f, J->s_length, V_NUM(left > 0 ? left : 0), P_HIDDEN | P_RO);
    jsv name = js_getp(J, t, J->s_name);
    js_defprop(J, f, J->s_name, V_STR(js_concat(J, js_istr(J, "bound "), name.t == JS_STR ? name.u.s : J->s_empty)), P_HIDDEN | P_RO);
    return V_OBJ(f);
}
NATIVE(function_tostring) {
    if (!IS_CALLABLE(t)) js_throwf(J, E_TYPE, "this is not a function");
    return V_STR(js_fn_source(J, t.u.o));
}

static void init_function(js *J) {
    static const method_t methods[] = {{"call", function_call, 1}, {"apply", function_apply, 2}, {"bind", function_bind, 1}, {"toString", function_tostring, 0}, {0}};
    js_make_ctor(J, "Function", function_ctor, 1, J->FunctionProto);
    js_methods(J, J->FunctionProto, methods);
}

static jsstr *new_symbol(js *J, const char *text, int len) {
    jsstr *s = js_mkstr(J, text, len);
    s->sym = 1;
    s->hash = ++J->symcount * 2654435761u | 1;
    return s;
}
static jsstr *this_symbol(js *J, jsv t) {
    if (t.t == JS_SYM) return t.u.s;
    if (t.t == JS_OBJ && t.u.o->kind == O_BOXED && t.u.o->prim.t == JS_SYM) return t.u.o->prim.u.s;
    js_throwf(J, E_TYPE, "this is not a Symbol");
}
NATIVE(symbol_ctor) {
    if (J->newtarget.t != JS_UNDEF) js_throwf(J, E_TYPE, "Symbol is not a constructor");
    if (ARG(argc, argv, 0).t == JS_UNDEF) { jsstr *s = new_symbol(J, "", 0); s->cu = SYMBOL_UNNAMED; return V_STR(s); }
    jsstr *text = js_tostring(J, argv[0]);
    return V_STR(new_symbol(J, text->s, text->len));
}
NATIVE(symbol_for) {
    jsstr *key = js_keystr(J, V_STR(js_tostring(J, ARG(argc, argv, 0))));
    jsobj *registry = J->callee_data.u.o;
    prop_t *p = js_ownprop(registry, key);
    if (p) return p->v;
    jsv sym = V_STR(new_symbol(J, key->s, key->len));
    js_defprop(J, registry, key, sym, 0);
    return sym;
}
NATIVE(symbol_keyfor) {
    jsobj *registry = J->callee_data.u.o;
    jsstr *s = this_symbol(J, ARG(argc, argv, 0));
    for (int i = 0; i < registry->nprops; i++) if (registry->props[i].v.u.s == s) return V_STR(registry->props[i].k);
    return JSV_UNDEF;
}
NATIVE(symbol_tostring) {
    jsstr *s = this_symbol(J, t);
    sbuf b = {0, 0, 0, J};
    sb_puts(&b, "Symbol(");
    sb_put(&b, s->s, s->len);
    sb_putc(&b, ')');
    return V_STR(sb_done(&b));
}
NATIVE(symbol_valueof) { return V_STR(this_symbol(J, t)); }
NATIVE(symbol_description) { jsstr *s = this_symbol(J, t); return s->cu == SYMBOL_UNNAMED ? JSV_UNDEF : V_STR(js_mkstr(J, s->s, s->len)); }

static void make_wellknown_symbols(js *J) {
    struct { jsstr **slot; const char *name; } list[] = {
        {&J->sym_iterator, "Symbol.iterator"}, {&J->sym_asyncIterator, "Symbol.asyncIterator"}, {&J->sym_hasInstance, "Symbol.hasInstance"},
        {&J->sym_toPrimitive, "Symbol.toPrimitive"}, {&J->sym_toStringTag, "Symbol.toStringTag"}, {&J->sym_species, "Symbol.species"}};
    for (usize i = 0; i < sizeof list / sizeof list[0]; i++) *list[i].slot = new_symbol(J, list[i].name, (int)strlen(list[i].name));
}
static void init_symbol(js *J) {
    jsobj *P = J->SymbolProto, *C = js_make_ctor(J, "Symbol", symbol_ctor, 0, P).u.o;
    jsstr *known[] = {J->sym_iterator, J->sym_asyncIterator, J->sym_hasInstance, J->sym_toPrimitive, J->sym_toStringTag, J->sym_species};
    for (usize i = 0; i < sizeof known / sizeof known[0]; i++) js_defprop(J, C, js_istr(J, known[i]->s + sizeof "Symbol." - 1), V_STR(known[i]), P_HIDDEN | P_RO);
    jsv registry = V_OBJ(js_mkobj(J, O_PLAIN, NULL));
    js_method(J, C, "for", symbol_for, 1)->data = registry;
    js_method(J, C, "keyFor", symbol_keyfor, 1)->data = registry;
    js_method(J, P, "toString", symbol_tostring, 0);
    js_method(J, P, "valueOf", symbol_valueof, 0);
    js_getter(J, P, "description", symbol_description);
    js_defprop(J, P, J->sym_toPrimitive, js_mkfn(J, "[Symbol.toPrimitive]", symbol_valueof, 1), P_HIDDEN | P_RO);
    js_defprop(J, P, J->sym_toStringTag, V_STR(js_istr(J, "Symbol")), P_HIDDEN | P_RO);
}

NATIVE(boolean_ctor) {
    jsv v = V_BOOL(js_truthy(ARG(argc, argv, 0)));
    if (J->newtarget.t == JS_UNDEF) return v;
    jsobj *proto;
    js_newtarget_proto(J, J->BooleanProto, &proto);
    jsobj *o = js_mkobj(J, O_BOXED, proto);
    o->prim = v;
    return V_OBJ(o);
}
static jsv this_boolean(js *J, jsv t) {
    if (t.t == JS_BOOL) return t;
    if (t.t == JS_OBJ && t.u.o->kind == O_BOXED && t.u.o->prim.t == JS_BOOL) return t.u.o->prim;
    js_throwf(J, E_TYPE, "this is not a boolean");
}
NATIVE(boolean_valueof) { return this_boolean(J, t); }
NATIVE(boolean_tostring) { return V_STR(js_tostring(J, this_boolean(J, t))); }

static void set_stack(js *J, jsobj *e, jsobj *described) {
    jsstr *head = js_tostring(J, js_callv(J, js_getp(J, V_OBJ(J->ErrorProto), J->s_toString), V_OBJ(described), 0, NULL));
    char at[160];
    int n = jsnprintf(at, sizeof at, "\n    at %.120s:%d", J->file ? J->file : "script", J->line);
    js_defprop(J, e, J->s_stack, V_STR(js_concat(J, head, js_mkstr(J, at, n))), P_HIDDEN);
}
NATIVE(error_ctor) {
    int type = (int)J->callee_data.u.n;
    jsobj *proto = js_getp(J, V_OBJ(J->errctor[type]), J->s_prototype).u.o;
    js_newtarget_proto(J, proto, &proto);
    jsobj *e = js_mkobj(J, O_ERROR, proto);
    if (type == E_AGGREGATE) {
        js_defprop(J, e, J->s_errors, js_collect(J, ARG(argc, argv, 0)), P_HIDDEN);
        argc--;
        argv++;
    }
    if (ARG(argc, argv, 0).t != JS_UNDEF) js_defprop(J, e, J->s_message, V_STR(js_tostring(J, argv[0])), P_HIDDEN);
    jsv options = ARG(argc, argv, 1);
    if (options.t == JS_OBJ && js_hasprop(J, options.u.o, J->s_cause)) js_defprop(J, e, J->s_cause, js_getp(J, options, J->s_cause), P_HIDDEN);
    set_stack(J, e, e);
    return V_OBJ(e);
}
NATIVE(error_tostring) {
    jsv name = js_getp(J, t, J->s_name), msg = js_getp(J, t, J->s_message);
    jsstr *n = name.t == JS_UNDEF ? js_istr(J, "Error") : js_tostring(J, name);
    jsstr *m = msg.t == JS_UNDEF ? J->s_empty : js_tostring(J, msg);
    if (!n->len) return V_STR(m);
    if (!m->len) return V_STR(n);
    return V_STR(js_concat(J, js_concat(J, n, js_istr(J, ": ")), m));
}
NATIVE(error_capture) { set_stack(J, need_object(J, argc, argv, "Error.captureStackTrace"), argv[0].u.o); return JSV_UNDEF; }

static void init_errors(js *J) {
    static const char *const names[] = {"Error", "TypeError", "RangeError", "SyntaxError", "ReferenceError", "EvalError", "URIError", "AggregateError"};
    for (int i = 0; i <= E_AGGREGATE; i++) {
        jsobj *proto = i ? js_mkobj(J, O_PLAIN, J->ErrorProto) : J->ErrorProto;
        jsobj *C = js_make_ctor(J, names[i], error_ctor, i == E_AGGREGATE ? 2 : 1, proto).u.o;
        C->data = V_NUM(i);
        if (i) C->proto = J->errctor[E_ERROR];
        J->errctor[i] = C;
        js_defprop(J, proto, J->s_name, V_STR(js_istr(J, names[i])), P_HIDDEN);
        js_defprop(J, proto, J->s_message, V_STR(J->s_empty), P_HIDDEN);
    }
    js_method(J, J->ErrorProto, "toString", error_tostring, 0);
    js_method(J, J->errctor[E_ERROR], "captureStackTrace", error_capture, 1);
}

jsv js_iter_result(js *J, jsv v, bool done) {
    jsobj *o = js_mkobj(J, O_PLAIN, J->ObjectProto);
    js_defprop(J, o, J->s_value, v, 0);
    js_defprop(J, o, J->s_done, V_BOOL(done), 0);
    return V_OBJ(o);
}
jsv js_make_iter(js *J, int kind, jsv target) {
    jsobj *o = js_mkobj(J, O_ITER, J->ArrayIterProto);
    iter_t *it = js_alloc(J, sizeof(iter_t));
    it->kind = kind;
    it->target = target;
    o->ext = it;
    return V_OBJ(o);
}
static jsv pair_of(js *J, jsv a, jsv b) {
    jsobj *p = js_mkarray(J, 2);
    p->items[0] = a;
    p->items[1] = b;
    return V_OBJ(p);
}
static bool advance(js *J, iter_t *it, jsv *out) {
    if (it->target.t == JS_UNDEF) return false;
    if (it->kind == IT_STRING) {
        jsstr *s = it->target.u.s;
        if (it->pos >= s->len) return false;
        int used;
        js_utf8_dec(s->s + it->pos, s->len - it->pos, &used);
        *out = V_STR(js_mkstr(J, s->s + it->pos, used));
        it->pos += used;
        return true;
    }
    if (it->kind <= IT_ENTRIES) {
        if (it->pos >= js_lengthof(J, it->target)) return false;
        int i = it->pos++;
        if (it->kind == IT_KEYS) { *out = V_NUM(i); return true; }
        jsv v = js_getindex(J, it->target, i);
        *out = it->kind == IT_VALUES ? v : pair_of(J, V_NUM(i), v);
        return true;
    }
    map_t *m = it->target.u.o->ext;
    while (it->pos < m->n && m->e[it->pos].dead) it->pos++;
    if (it->pos >= m->n) return false;
    mapent_t e = m->e[it->pos++];
    *out = it->kind == IT_MAP_KEYS ? e.k : it->kind == IT_MAP_VALUES ? e.v : pair_of(J, e.k, e.v);
    return true;
}
NATIVE(iter_next) {
    if (t.t != JS_OBJ || t.u.o->kind != O_ITER) js_throwf(J, E_TYPE, "this is not an iterator");
    iter_t *it = t.u.o->ext;
    jsv v = JSV_UNDEF;
    bool more = advance(J, it, &v);
    if (!more) it->target = JSV_UNDEF;
    return js_iter_result(J, v, !more);
}
NATIVE(iter_self) { return t; }
NATIVE(iter_toarray) { return js_collect(J, t); }

static jsv generator_resume(js *J, jsv t, int mode, jsv v) {
    if (t.t != JS_OBJ || t.u.o->kind != O_GEN || ((gen_t *)t.u.o->ext)->is_async) js_throwf(J, E_TYPE, "this is not a generator");
    bool done;
    jsv out = JSV_UNDEF;
    js_gen_resume(J, t.u.o, mode, v, &out, &done);
    return js_iter_result(J, out, done);
}
NATIVE(generator_next) { return generator_resume(J, t, GEN_NEXT, ARG(argc, argv, 0)); }
NATIVE(generator_throw) { return generator_resume(J, t, GEN_THROW, ARG(argc, argv, 0)); }
NATIVE(generator_return) { return generator_resume(J, t, GEN_RETURN, ARG(argc, argv, 0)); }

static void init_iterators(js *J) {
    js_defprop(J, J->IteratorProto, J->sym_iterator, js_mkfn(J, "[Symbol.iterator]", iter_self, 0), P_HIDDEN);
    js_method(J, J->IteratorProto, "toArray", iter_toarray, 0);
    js_method(J, J->ArrayIterProto, "next", iter_next, 0);
    js_defprop(J, J->ArrayIterProto, J->sym_toStringTag, V_STR(js_istr(J, "Iterator")), P_HIDDEN | P_RO);
    js_method(J, J->GenProto, "next", generator_next, 1)->data = V_NUM(GEN_NEXT_MARK);
    js_method(J, J->GenProto, "throw", generator_throw, 1);
    js_method(J, J->GenProto, "return", generator_return, 1);
    js_defprop(J, J->GenProto, J->sym_toStringTag, V_STR(js_istr(J, "Generator")), P_HIDDEN | P_RO);
}

NATIVE(reflect_apply) { return call_list(J, ARG(argc, argv, 0), ARG(argc, argv, 1), ARG(argc, argv, 2)); }
NATIVE(reflect_construct) {
    jsobj *a = arg_list(J, ARG(argc, argv, 1));
    return js_construct(J, ARG(argc, argv, 0), a->len, a->items, argc > 2 ? argv[2] : ARG(argc, argv, 0));
}
NATIVE(reflect_get) { need_object(J, argc, argv, "Reflect.get"); return js_getv(J, argv[0], ARG(argc, argv, 1)); }
NATIVE(reflect_set) {
    jsobj *o = need_object(J, argc, argv, "Reflect.set");
    prop_t p;
    jsstr *k = js_keystr(J, ARG(argc, argv, 1));
    bool exists = own_property(J, o, k, &p);
    if (o->frozen || (exists ? (p.flags & P_RO) != 0 : o->noext)) return V_BOOL(0);
    js_setp(J, argv[0], k, ARG(argc, argv, 2));
    return V_BOOL(1);
}
NATIVE(reflect_has) { jsobj *o = need_object(J, argc, argv, "Reflect.has"); return V_BOOL(js_hasprop(J, o, js_keystr(J, ARG(argc, argv, 1)))); }
NATIVE(reflect_delete) { jsobj *o = need_object(J, argc, argv, "Reflect.deleteProperty"); return V_BOOL(js_delprop(J, o, js_keystr(J, ARG(argc, argv, 1)))); }
NATIVE(reflect_ownkeys) { return V_OBJ(js_ownkeys(J, need_object(J, argc, argv, "Reflect.ownKeys"), KEYS_HIDDEN | KEYS_STRINGS | KEYS_SYMBOLS)); }
NATIVE(reflect_defprop) {
    jsobj *o = need_object(J, argc, argv, "Reflect.defineProperty");
    if (o->noext || o->frozen) return V_BOOL(0);
    define_property(J, o, js_keystr(J, ARG(argc, argv, 1)), ARG(argc, argv, 2));
    return V_BOOL(1);
}
NATIVE(reflect_setproto) { return V_BOOL(set_proto(need_object(J, argc, argv, "Reflect.setPrototypeOf"), ARG(argc, argv, 1))); }
NATIVE(reflect_prevent) { need_object(J, argc, argv, "Reflect.preventExtensions")->noext = 1; return V_BOOL(1); }

static void init_reflect(js *J) {
    static const method_t methods[] = {
        {"apply", reflect_apply, 3}, {"construct", reflect_construct, 2}, {"get", reflect_get, 2}, {"set", reflect_set, 3}, {"has", reflect_has, 2},
        {"deleteProperty", reflect_delete, 2}, {"ownKeys", reflect_ownkeys, 1}, {"defineProperty", reflect_defprop, 3},
        {"getOwnPropertyDescriptor", object_getdesc, 2}, {"getPrototypeOf", object_getproto, 1}, {"setPrototypeOf", reflect_setproto, 2},
        {"isExtensible", object_isextensible, 1}, {"preventExtensions", reflect_prevent, 1}, {0}};
    jsobj *R = js_mkobj(J, O_PLAIN, J->ObjectProto);
    js_methods(J, R, methods);
    js_defprop(J, J->global, js_istr(J, "Reflect"), V_OBJ(R), P_HIDDEN);
}

static jsv add_timer(js *J, int argc, jsv *argv, bool repeat) {
    jtimer_t timer = {0};
    double delay = js_tonumber(J, ARG(argc, argv, 1));
    if (!(delay > 0)) delay = 0;
    if (IS_CALLABLE(ARG(argc, argv, 0))) timer.fn = argv[0];
    else timer.code = js_tostring(J, ARG(argc, argv, 0));
    if (argc > 2) {
        jsobj *extra = js_mkarray(J, argc - 2);
        memcpy(extra->items, argv + 2, (argc - 2) * sizeof(jsv));
        timer.args = V_OBJ(extra);
    }
    timer.at = (J->host.now ? J->host.now(J->host.u) : 0) + delay;
    if (repeat) timer.every = delay < MIN_INTERVAL_MS ? MIN_INTERVAL_MS : delay;
    timer.id = ++J->timer_id;
    if (J->ntimers == J->ctimers) {
        int cap = J->ctimers * 2 + 8;
        J->timers = js_sysgrow(J, J->timers, cap * sizeof(jtimer_t));
        J->ctimers = cap;
    }
    J->timers[J->ntimers++] = timer;
    return V_NUM(timer.id);
}
NATIVE(global_settimeout) { return add_timer(J, argc, argv, false); }
NATIVE(global_setinterval) { return add_timer(J, argc, argv, true); }
NATIVE(global_cleartimer) {
    if (!argc || argv[0].t != JS_NUM) return JSV_UNDEF;
    for (int i = 0; i < J->ntimers; i++)
        if (J->timers[i].id == argv[0].u.n) { J->timers[i] = J->timers[--J->ntimers]; break; }
    return JSV_UNDEF;
}
NATIVE(global_microtask) {
    if (!IS_CALLABLE(ARG(argc, argv, 0))) js_throwf(J, E_TYPE, "queueMicrotask needs a function");
    js_enqueue(J, JOB_CALL, 0, argv[0], JSV_UNDEF, JSV_UNDEF, JSV_UNDEF, JSV_UNDEF);
    return JSV_UNDEF;
}
NATIVE(global_eval) {
    jsv src = ARG(argc, argv, 0);
    return src.t == JS_STR ? run_source(J, src.u.s->s, src.u.s->len, "eval") : src;
}

static jsobj *boxed_proto(js *J, jsv prim) {
    jsobj *o = js_mkobj(J, O_BOXED, J->ObjectProto);
    o->prim = prim;
    return o;
}
static void make_protos(js *J) {
    J->ObjectProto = js_mkobj(J, O_PLAIN, NULL);
    J->FunctionProto = js_mkobj(J, O_NATIVE, J->ObjectProto);
    J->FunctionProto->native = function_noop;
    jsobj **plain[] = {&J->ArrayProto, &J->SymbolProto, &J->ErrorProto, &J->RegExpProto, &J->DateProto, &J->NumberProto,
                       &J->PromiseProto, &J->IteratorProto, &J->MapProto, &J->SetProto, &J->gen_return};
    for (usize i = 0; i < sizeof plain / sizeof plain[0]; i++) *plain[i] = js_mkobj(J, O_PLAIN, J->ObjectProto);
    J->StringProto = boxed_proto(J, V_STR(J->s_empty));
    J->BooleanProto = boxed_proto(J, V_BOOL(0));
    J->GenProto = js_mkobj(J, O_PLAIN, J->IteratorProto);
    J->ArrayIterProto = js_mkobj(J, O_PLAIN, J->IteratorProto);
}

void js_init_lib(js *J) {
    static const method_t globals[] = {
        {"setTimeout", global_settimeout, 2}, {"setInterval", global_setinterval, 2}, {"clearTimeout", global_cleartimer, 1},
        {"clearInterval", global_cleartimer, 1}, {"queueMicrotask", global_microtask, 1}, {"eval", global_eval, 1}, {0}};
    make_protos(J);
    J->global = js_mkobj(J, O_PLAIN, J->ObjectProto);
    J->genv = js_mkenv(J, NULL);
    J->genv->has_this = 1;
    J->genv->thisv = V_OBJ(J->global);
    J->genv->with = J->global;
    js_defprop(J, J->global, js_istr(J, "globalThis"), V_OBJ(J->global), P_HIDDEN);
    make_wellknown_symbols(J);

    init_object(J);
    init_function(J);
    init_symbol(J);
    init_errors(J);
    init_iterators(J);
    init_reflect(J);
    js_make_ctor(J, "Boolean", boolean_ctor, 1, J->BooleanProto);
    js_method(J, J->BooleanProto, "toString", boolean_tostring, 0);
    js_method(J, J->BooleanProto, "valueOf", boolean_valueof, 0);

    js_init_array(J);
    js_init_string(J);
    js_init_number(J);
    js_init_math(J);
    js_init_date(J);
    js_init_regexp(J);
    js_init_json(J);
    js_init_collections(J);
    js_init_promise(J);
    js_init_console(J);
    js_init_uri(J);
    js_methods(J, J->global, globals);
}
