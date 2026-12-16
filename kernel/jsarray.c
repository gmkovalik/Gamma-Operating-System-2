#include "jsint.h"

static bool fast(jsv o) { return o.t == JS_OBJ && o.u.o->kind == O_ARRAY; }
double js_lengthof(js *J, jsv o) {
    if (o.t == JS_OBJ && (o.u.o->kind == O_ARRAY || o.u.o->kind == O_ARGS)) return o.u.o->len;
    double d = js_tointeger(js_tonumber(J, js_getp(J, o, J->s_length)));
    return d < 0 ? 0 : d > 9007199254740991.0 ? 9007199254740991.0 : d;
}
jsv js_getindex(js *J, jsv o, double i) {
    if (o.t == JS_OBJ && (o.u.o->kind == O_ARRAY || o.u.o->kind == O_ARGS) && i < o.u.o->len) return o.u.o->items[(int)i];
    return js_getv(J, o, V_NUM(i));
}
static void set_i(js *J, jsv o, double i, jsv v) { js_setv(J, o, V_NUM(i), v); }
static void set_len(js *J, jsv o, double n) { js_setp(J, o, J->s_length, V_NUM(n)); }
static void del_i(js *J, jsv o, double i) { if (o.t == JS_OBJ) js_delprop(J, o.u.o, js_keystr(J, V_NUM(i))); }
double js_relindex(js *J, jsv v, double len, double dflt) {
    if (v.t == JS_UNDEF) return dflt;
    double r = js_tointeger(js_tonumber(J, v));
    if (r < 0) { r += len; if (r < 0) r = 0; }
    else if (r > len) r = len;
    return r;
}
static jsv this_obj(js *J, jsv t) { return V_OBJ(js_toobject(J, t)); }
static void check_frozen(js *J, jsv o) { if (o.t == JS_OBJ && o.u.o->frozen) js_throwf(J, E_TYPE, "cannot change a frozen array"); }
static jsv callback(js *J, int argc, jsv *argv) {
    jsv f = ARG(argc, argv, 0);
    if (!IS_CALLABLE(f)) js_throwf(J, E_TYPE, "%s is not a function", js_tostring(J, f.t == JS_OBJ ? V_STR(js_istr(J, "object")) : f)->s);
    return f;
}
static jsv call3(js *J, jsv f, jsv thisv, jsv a, double i, jsv o) {
    jsv args[3] = {a, V_NUM(i), o};
    return js_callv(J, f, thisv, 3, args);
}

NATIVE(a_ctor) {
    jsobj *proto;
    js_newtarget_proto(J, J->ArrayProto, &proto);
    jsobj *a;
    if (argc == 1 && argv[0].t == JS_NUM) {
        double d = argv[0].u.n;
        if (d < 0 || d != (double)(u32)d || d > 1e8) js_throwf(J, E_RANGE, "invalid array length");
        a = js_mkarray(J, (int)d);
    } else {
        a = js_mkarray(J, argc);
        for (int i = 0; i < argc; i++) a->items[i] = argv[i];
    }
    a->proto = proto;
    return V_OBJ(a);
}
NATIVE(a_isarray) { jsv v = ARG(argc, argv, 0); return V_BOOL(v.t == JS_OBJ && v.u.o->kind == O_ARRAY); }
NATIVE(a_of) { jsobj *a = js_mkarray(J, argc); for (int i = 0; i < argc; i++) a->items[i] = argv[i]; return V_OBJ(a); }
NATIVE(a_from) {
    jsv src = ARG(argc, argv, 0), fn = ARG(argc, argv, 1), th = ARG(argc, argv, 2);
    if (IS_NULLISH(src)) js_throwf(J, E_TYPE, "Array.from needs an array-like or iterable object");
    jsv it = js_getp(J, src, J->sym_iterator);
    jsobj *a;
    if (IS_CALLABLE(it)) a = js_collect(J, src).u.o;
    else {
        double n = js_lengthof(J, src);
        a = js_mkarray(J, 0);
        for (double i = 0; i < n; i++) js_array_push(J, a, js_getindex(J, src, i));
    }
    if (fn.t != JS_UNDEF) {
        if (!IS_CALLABLE(fn)) js_throwf(J, E_TYPE, "Array.from: the map function is not a function");
        for (int i = 0; i < a->len; i++) { jsv args[2] = {a->items[i], V_NUM(i)}; jsv r = js_callv(J, fn, th, 2, args); a->items[i] = r; }
    }
    return V_OBJ(a);
}

NATIVE(a_push) {
    jsv o = this_obj(J, t);
    check_frozen(J, o);
    if (fast(o)) { for (int i = 0; i < argc; i++) js_array_push(J, o.u.o, argv[i]); return V_NUM(o.u.o->len); }
    double n = js_lengthof(J, o);
    for (int i = 0; i < argc; i++) set_i(J, o, n++, argv[i]);
    set_len(J, o, n);
    return V_NUM(n);
}
NATIVE(a_pop) {
    jsv o = this_obj(J, t);
    check_frozen(J, o);
    if (fast(o)) { jsobj *a = o.u.o; if (!a->len) return JSV_UNDEF; jsv v = a->items[a->len - 1]; a->len--; return v; }
    double n = js_lengthof(J, o);
    if (!n) { set_len(J, o, 0); return JSV_UNDEF; }
    jsv v = js_getindex(J, o, n - 1);
    del_i(J, o, n - 1);
    set_len(J, o, n - 1);
    return v;
}
NATIVE(a_shift) {
    jsv o = this_obj(J, t);
    check_frozen(J, o);
    if (fast(o)) {
        jsobj *a = o.u.o;
        if (!a->len) return JSV_UNDEF;
        jsv v = a->items[0];
        memmove(a->items, a->items + 1, (a->len - 1) * sizeof(jsv));
        a->len--;
        return v;
    }
    double n = js_lengthof(J, o);
    if (!n) { set_len(J, o, 0); return JSV_UNDEF; }
    jsv v = js_getindex(J, o, 0);
    for (double i = 1; i < n; i++) set_i(J, o, i - 1, js_getindex(J, o, i));
    del_i(J, o, n - 1);
    set_len(J, o, n - 1);
    return v;
}
NATIVE(a_unshift) {
    jsv o = this_obj(J, t);
    check_frozen(J, o);
    if (fast(o)) {
        jsobj *a = o.u.o;
        int n = a->len;
        js_array_setlen(J, a, n + argc);
        memmove(a->items + argc, a->items, n * sizeof(jsv));
        for (int i = 0; i < argc; i++) a->items[i] = argv[i];
        return V_NUM(a->len);
    }
    double n = js_lengthof(J, o);
    for (double i = n - 1; i >= 0; i--) set_i(J, o, i + argc, js_getindex(J, o, i));
    for (int i = 0; i < argc; i++) set_i(J, o, i, argv[i]);
    set_len(J, o, n + argc);
    return V_NUM(n + argc);
}
NATIVE(a_slice) {
    jsv o = this_obj(J, t);
    double n = js_lengthof(J, o);
    double a = js_relindex(J, ARG(argc, argv, 0), n, 0), b = js_relindex(J, ARG(argc, argv, 1), n, n);
    jsobj *r = js_mkarray(J, b > a ? (int)(b - a) : 0);
    if (fast(o)) { if (b > a) memcpy(r->items, o.u.o->items + (int)a, (int)(b - a) * sizeof(jsv)); return V_OBJ(r); }
    for (double i = a; i < b; i++) r->items[(int)(i - a)] = js_getindex(J, o, i);
    return V_OBJ(r);
}
static jsv splice_impl(js *J, jsv o, int argc, jsv *argv, bool copy) {
    double n = js_lengthof(J, o);
    double start = js_relindex(J, ARG(argc, argv, 0), n, 0);
    double del;
    if (argc == 0) del = 0;
    else if (argc == 1) del = n - start;
    else { del = js_tointeger(js_tonumber(J, argv[1])); if (del < 0) del = 0; if (del > n - start) del = n - start; }
    int add = argc > 2 ? argc - 2 : 0;
    jsv *items = argc > 2 ? argv + 2 : NULL;
    if (copy) {
        jsobj *r = js_mkarray(J, 0);
        for (double i = 0; i < start; i++) js_array_push(J, r, js_getindex(J, o, i));
        for (int i = 0; i < add; i++) js_array_push(J, r, items[i]);
        for (double i = start + del; i < n; i++) js_array_push(J, r, js_getindex(J, o, i));
        return V_OBJ(r);
    }
    check_frozen(J, o);
    jsobj *removed = js_mkarray(J, (int)del);
    for (int i = 0; i < (int)del; i++) removed->items[i] = js_getindex(J, o, start + i);
    if (fast(o)) {
        jsobj *a = o.u.o;
        int s = (int)start, d = (int)del, old = a->len, nl = old - d + add;
        if (nl > old) js_array_setlen(J, a, nl);
        memmove(a->items + s + add, a->items + s + d, (old - s - d) * sizeof(jsv));
        for (int i = 0; i < add; i++) a->items[s + i] = items[i];
        if (nl < old) a->len = nl;
        return V_OBJ(removed);
    }
    double nl = n - del + add;
    if (add < del) {
        for (double i = start; i < n - del; i++) set_i(J, o, i + add, js_getindex(J, o, i + del));
        for (double i = n; i > nl; i--) del_i(J, o, i - 1);
    } else if (add > del) {
        for (double i = n - del; i > start; i--) set_i(J, o, i + add - 1, js_getindex(J, o, i + del - 1));
    }
    for (int i = 0; i < add; i++) set_i(J, o, start + i, items[i]);
    set_len(J, o, nl);
    return V_OBJ(removed);
}
NATIVE(a_splice) { return splice_impl(J, this_obj(J, t), argc, argv, false); }
NATIVE(a_tospliced) { return splice_impl(J, this_obj(J, t), argc, argv, true); }
NATIVE(a_concat) {
    jsv o = this_obj(J, t);
    jsobj *r = js_mkarray(J, 0);
    for (int k = -1; k < argc; k++) {
        jsv v = k < 0 ? o : argv[k];
        if (v.t == JS_OBJ && v.u.o->kind == O_ARRAY) {
            int n = v.u.o->len;
            for (int i = 0; i < n; i++) js_array_push(J, r, v.u.o->items[i]);
        } else js_array_push(J, r, v);
    }
    return V_OBJ(r);
}
static jsobj *joining[64];
static int njoining;
static jsstr *join(js *J, jsv o, jsstr *sep) {
    if (o.t == JS_OBJ) {
        for (int i = 0; i < njoining; i++) if (joining[i] == o.u.o) return J->s_empty;
        if (njoining >= 64) return J->s_empty;
    }
    double n = js_lengthof(J, o);
    sbuf b = {0, 0, 0, J};
    jtry tr;
    js_try_push(J, &tr);
    if (js_setjmp(&tr.buf)) { js_try_pop(J, &tr); njoining--; sb_free(&b); js_throwv(J, J->exc); }
    joining[njoining++] = o.u.o;
    for (double i = 0; i < n; i++) {
        if (i > 0) sb_put(&b, sep->s, sep->len);
        jsv v = js_getindex(J, o, i);
        if (IS_NULLISH(v)) continue;
        jsstr *s = js_tostring(J, v);
        sb_put(&b, s->s, s->len);
    }
    njoining--;
    js_try_pop(J, &tr);
    return sb_done(&b);
}
NATIVE(a_join) {
    jsv o = this_obj(J, t);
    jsv s = ARG(argc, argv, 0);
    return V_STR(join(J, o, s.t == JS_UNDEF ? js_istr(J, ",") : js_tostring(J, s)));
}
NATIVE(a_tostring) {
    jsv o = this_obj(J, t);
    jsv j = js_getp(J, o, js_istr(J, "join"));
    if (IS_CALLABLE(j)) return js_callv(J, j, o, 0, NULL);
    return V_STR(js_istr(J, "[object Array]"));
}
static void reverse_impl(js *J, jsv o) {
    double n = js_lengthof(J, o);
    for (double i = 0, k = n - 1; i < k; i++, k--) {
        jsv a = js_getindex(J, o, i), b = js_getindex(J, o, k);
        set_i(J, o, i, b);
        set_i(J, o, k, a);
    }
}
NATIVE(a_reverse) { jsv o = this_obj(J, t); check_frozen(J, o); reverse_impl(J, o); return o; }
NATIVE(a_toreversed) {
    jsv o = this_obj(J, t);
    double n = js_lengthof(J, o);
    jsobj *r = js_mkarray(J, (int)n);
    for (int i = 0; i < (int)n; i++) r->items[i] = js_getindex(J, o, n - 1 - i);
    return V_OBJ(r);
}
static double index_of(js *J, jsv o, jsv x, double from, int mode) {
    double n = js_lengthof(J, o);
    for (double i = from; i < n; i++) {
        jsv v = js_getindex(J, o, i);
        if (mode ? js_samevalue(v, x, true) : js_strict_eq(v, x)) return i;
    }
    return -1;
}
NATIVE(a_indexof) {
    jsv o = this_obj(J, t);
    double n = js_lengthof(J, o);
    return V_NUM(index_of(J, o, ARG(argc, argv, 0), js_relindex(J, ARG(argc, argv, 1), n, 0), 0));
}
NATIVE(a_includes) {
    jsv o = this_obj(J, t);
    double n = js_lengthof(J, o);
    return V_BOOL(index_of(J, o, ARG(argc, argv, 0), js_relindex(J, ARG(argc, argv, 1), n, 0), 1) >= 0);
}
NATIVE(a_lastindexof) {
    jsv o = this_obj(J, t);
    double n = js_lengthof(J, o);
    double from = n - 1;
    if (argc > 1) { from = js_tointeger(js_tonumber(J, argv[1])); if (from < 0) from += n; if (from > n - 1) from = n - 1; }
    for (double i = from; i >= 0; i--) if (js_strict_eq(js_getindex(J, o, i), ARG(argc, argv, 0))) return V_NUM(i);
    return V_NUM(-1);
}

static jsv iterate(js *J, jsv t, int argc, jsv *argv, int kind) {
    jsv o = this_obj(J, t);
    double n = js_lengthof(J, o);
    jsv f = callback(J, argc, argv), th = ARG(argc, argv, 1);
    jsobj *r = kind == 1 ? js_mkarray(J, (int)n) : kind == 2 ? js_mkarray(J, 0) : NULL;
    bool back = kind == 7 || kind == 8;
    for (double k = 0; k < n; k++) {
        double i = back ? n - 1 - k : k;
        if (kind <= 4 && i >= js_lengthof(J, o)) break;
        jsv v = js_getindex(J, o, i);
        jsv res = call3(J, f, th, v, i, o);
        switch (kind) {
        case 1: if ((int)i < r->len) r->items[(int)i] = res; break;
        case 2: if (js_truthy(res)) js_array_push(J, r, v); break;
        case 3: if (js_truthy(res)) return V_BOOL(1); break;
        case 4: if (!js_truthy(res)) return V_BOOL(0); break;
        case 5: case 7: if (js_truthy(res)) return v; break;
        case 6: case 8: if (js_truthy(res)) return V_NUM(i); break;
        }
    }
    switch (kind) {
    case 1: case 2: return V_OBJ(r);
    case 3: return V_BOOL(0);
    case 4: return V_BOOL(1);
    case 6: case 8: return V_NUM(-1);
    }
    return JSV_UNDEF;
}
NATIVE(a_foreach) { return iterate(J, t, argc, argv, 0); }
NATIVE(a_map) { return iterate(J, t, argc, argv, 1); }
NATIVE(a_filter) { return iterate(J, t, argc, argv, 2); }
NATIVE(a_some) { return iterate(J, t, argc, argv, 3); }
NATIVE(a_every) { return iterate(J, t, argc, argv, 4); }
NATIVE(a_find) { return iterate(J, t, argc, argv, 5); }
NATIVE(a_findindex) { return iterate(J, t, argc, argv, 6); }
NATIVE(a_findlast) { return iterate(J, t, argc, argv, 7); }
NATIVE(a_findlastindex) { return iterate(J, t, argc, argv, 8); }
static jsv reduce(js *J, jsv t, int argc, jsv *argv, bool right) {
    jsv o = this_obj(J, t);
    double n = js_lengthof(J, o);
    jsv f = callback(J, argc, argv);
    double k = 0;
    jsv acc;
    if (argc > 1) acc = argv[1];
    else {
        if (!n) js_throwf(J, E_TYPE, "reduce of an empty array with no initial value");
        acc = js_getindex(J, o, right ? n - 1 : 0);
        k = 1;
    }
    for (; k < n; k++) {
        double i = right ? n - 1 - k : k;
        jsv args[4] = {acc, js_getindex(J, o, i), V_NUM(i), o};
        acc = js_callv(J, f, JSV_UNDEF, 4, args);
    }
    return acc;
}
NATIVE(a_reduce) { return reduce(J, t, argc, argv, false); }
NATIVE(a_reduceright) { return reduce(J, t, argc, argv, true); }
NATIVE(a_fill) {
    jsv o = this_obj(J, t);
    check_frozen(J, o);
    double n = js_lengthof(J, o);
    double a = js_relindex(J, ARG(argc, argv, 1), n, 0), b = js_relindex(J, ARG(argc, argv, 2), n, n);
    for (double i = a; i < b; i++) set_i(J, o, i, ARG(argc, argv, 0));
    return o;
}
NATIVE(a_copywithin) {
    jsv o = this_obj(J, t);
    double n = js_lengthof(J, o);
    double to = js_relindex(J, ARG(argc, argv, 0), n, 0), from = js_relindex(J, ARG(argc, argv, 1), n, 0), end = js_relindex(J, ARG(argc, argv, 2), n, n);
    double cnt = end - from;
    if (cnt > n - to) cnt = n - to;
    if (from < to && to < from + cnt) for (double i = cnt - 1; i >= 0; i--) set_i(J, o, to + i, js_getindex(J, o, from + i));
    else for (double i = 0; i < cnt; i++) set_i(J, o, to + i, js_getindex(J, o, from + i));
    return o;
}
NATIVE(a_at) {
    jsv o = this_obj(J, t);
    double n = js_lengthof(J, o), i = js_tointeger(js_tonumber(J, ARG(argc, argv, 0)));
    if (i < 0) i += n;
    if (i < 0 || i >= n) return JSV_UNDEF;
    return js_getindex(J, o, i);
}
NATIVE(a_with) {
    jsv o = this_obj(J, t);
    double n = js_lengthof(J, o), i = js_tointeger(js_tonumber(J, ARG(argc, argv, 0)));
    if (i < 0) i += n;
    if (i < 0 || i >= n) js_throwf(J, E_RANGE, "invalid index");
    jsobj *r = js_mkarray(J, (int)n);
    for (int k = 0; k < (int)n; k++) r->items[k] = k == (int)i ? ARG(argc, argv, 1) : js_getindex(J, o, k);
    return V_OBJ(r);
}
static void flatten(js *J, jsobj *r, jsv src, double depth) {
    double n = js_lengthof(J, src);
    for (double i = 0; i < n; i++) {
        jsv v = js_getindex(J, src, i);
        if (depth > 0 && v.t == JS_OBJ && v.u.o->kind == O_ARRAY) { js_stackcheck(J); flatten(J, r, v, depth - 1); }
        else js_array_push(J, r, v);
    }
}
NATIVE(a_flat) {
    jsv o = this_obj(J, t);
    double d = argc && argv[0].t != JS_UNDEF ? js_tointeger(js_tonumber(J, argv[0])) : 1;
    jsobj *r = js_mkarray(J, 0);
    flatten(J, r, o, d);
    return V_OBJ(r);
}
NATIVE(a_flatmap) {
    jsv m = iterate(J, t, argc, argv, 1);
    jsobj *r = js_mkarray(J, 0);
    flatten(J, r, m, 1);
    return V_OBJ(r);
}

typedef struct { js *J; jsv cmp; jsobj *vals, *strs; } sortctx;
static int sort_cmp(sortctx *c, int x, int y) {
    jsv a = c->vals->items[x], b = c->vals->items[y];
    if (a.t == JS_UNDEF) return b.t == JS_UNDEF ? 0 : 1;
    if (b.t == JS_UNDEF) return -1;
    if (c->cmp.t != JS_UNDEF) {
        jsv args[2] = {a, b};
        double r = js_tonumber(c->J, js_callv(c->J, c->cmp, JSV_UNDEF, 2, args));
        return r < 0 ? -1 : r > 0 ? 1 : 0;
    }
    if (a.t == JS_NUM && b.t == JS_NUM && c->strs == NULL) return a.u.n < b.u.n ? -1 : a.u.n > b.u.n ? 1 : 0;
    jsstr *p = c->strs->items[x].u.s, *q = c->strs->items[y].u.s;
    int m = p->len < q->len ? p->len : q->len;
    int r = memcmp(p->s, q->s, m);
    if (r) return r < 0 ? -1 : 1;
    return p->len < q->len ? -1 : p->len > q->len ? 1 : 0;
}
static void sort_positions(sortctx *c, int *pos, int *tmp, int n) {
    for (int w = 1; w < n; w *= 2) {
        for (int lo = 0; lo < n; lo += 2 * w) {
            int mid = lo + w < n ? lo + w : n, hi = lo + 2 * w < n ? lo + 2 * w : n;
            int i = lo, j = mid, k = lo;
            while (i < mid && j < hi) tmp[k++] = sort_cmp(c, pos[j], pos[i]) < 0 ? pos[j++] : pos[i++];
            while (i < mid) tmp[k++] = pos[i++];
            while (j < hi) tmp[k++] = pos[j++];
        }
        memcpy(pos, tmp, n * sizeof(int));
    }
}
static jsobj *sorted_copy(js *J, jsv o, jsv cmp) {
    if (cmp.t != JS_UNDEF && !IS_CALLABLE(cmp)) js_throwf(J, E_TYPE, "the comparison function must be a function");
    double n = js_lengthof(J, o);
    jsobj *vals = js_mkarray(J, (int)n);
    for (int i = 0; i < (int)n; i++) vals->items[i] = js_getindex(J, o, i);
    jsobj *strs = NULL;
    if (cmp.t == JS_UNDEF) {
        bool allnum = true;
        for (int i = 0; i < vals->len; i++) if (vals->items[i].t != JS_NUM && vals->items[i].t != JS_UNDEF) allnum = false;

        (void)allnum;
        strs = js_mkarray(J, vals->len);
        for (int i = 0; i < vals->len; i++) if (vals->items[i].t != JS_UNDEF) strs->items[i] = V_STR(js_tostring(J, vals->items[i]));
    }
    int cnt = vals->len;
    int *pos = js_sysgrow(J, NULL, (cnt + 1) * 2 * sizeof(int));
    for (int i = 0; i < cnt; i++) pos[i] = i;
    sortctx c = {J, cmp, vals, strs};
    jtry tr;
    js_try_push(J, &tr);
    if (js_setjmp(&tr.buf)) { js_try_pop(J, &tr); jfree(pos); js_throwv(J, J->exc); }
    sort_positions(&c, pos, pos + cnt + 1, cnt);
    js_try_pop(J, &tr);
    jsobj *r = js_mkarray(J, cnt);
    for (int i = 0; i < cnt; i++) r->items[i] = vals->items[pos[i]];
    jfree(pos);
    return r;
}
NATIVE(a_sort) {
    jsv o = this_obj(J, t);
    check_frozen(J, o);
    jsobj *r = sorted_copy(J, o, ARG(argc, argv, 0));
    for (int i = 0; i < r->len; i++) set_i(J, o, i, r->items[i]);
    return o;
}
NATIVE(a_tosorted) { return V_OBJ(sorted_copy(J, this_obj(J, t), ARG(argc, argv, 0))); }
NATIVE(a_keys) { return js_make_iter(J, 0, this_obj(J, t)); }
NATIVE(a_values) { return js_make_iter(J, 1, this_obj(J, t)); }
NATIVE(a_entries) { return js_make_iter(J, 2, this_obj(J, t)); }

void js_init_array(js *J) {

    jsobj *A = J->ArrayProto;
    jsv C = js_mkfn(J, "Array", a_ctor, 1);
    J->Array = C.u.o;
    js_defprop(J, C.u.o, J->s_prototype, V_OBJ(A), P_HIDDEN | P_RO);
    js_defprop(J, A, J->s_constructor, C, P_HIDDEN);
    js_defprop(J, J->global, js_istr(J, "Array"), C, P_HIDDEN);
    js_method(J, C.u.o, "isArray", a_isarray, 1);
    js_method(J, C.u.o, "of", a_of, 0);
    js_method(J, C.u.o, "from", a_from, 1);
    static const struct { const char *n; js_native f; int a; } am[] = {
        {"push", a_push, 1}, {"pop", a_pop, 0}, {"shift", a_shift, 0}, {"unshift", a_unshift, 1}, {"slice", a_slice, 2},
        {"splice", a_splice, 2}, {"toSpliced", a_tospliced, 2}, {"concat", a_concat, 1}, {"join", a_join, 1},
        {"toString", a_tostring, 0}, {"toLocaleString", a_tostring, 0}, {"reverse", a_reverse, 0}, {"toReversed", a_toreversed, 0},
        {"indexOf", a_indexof, 1}, {"lastIndexOf", a_lastindexof, 1}, {"includes", a_includes, 1}, {"forEach", a_foreach, 1},
        {"map", a_map, 1}, {"filter", a_filter, 1}, {"some", a_some, 1}, {"every", a_every, 1}, {"find", a_find, 1},
        {"findIndex", a_findindex, 1}, {"findLast", a_findlast, 1}, {"findLastIndex", a_findlastindex, 1},
        {"reduce", a_reduce, 1}, {"reduceRight", a_reduceright, 1}, {"fill", a_fill, 1}, {"copyWithin", a_copywithin, 2},
        {"at", a_at, 1}, {"with", a_with, 2}, {"flat", a_flat, 0}, {"flatMap", a_flatmap, 1}, {"sort", a_sort, 1},
        {"toSorted", a_tosorted, 1}, {"keys", a_keys, 0}, {"entries", a_entries, 0}, {0, 0, 0}};
    for (int i = 0; am[i].n; i++) js_method(J, A, am[i].n, am[i].f, am[i].a);
    J->array_values = js_method(J, A, "values", a_values, 0);
    js_defprop(J, A, J->sym_iterator, V_OBJ(J->array_values), P_HIDDEN);
}
