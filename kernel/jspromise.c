#include "jsint.h"

#define PROMISE_THEN_MARK 7002

enum { GROUP_RESULT, GROUP_VALUES, GROUP_LEFT, GROUP_SIZE };
enum { MEMBER_GROUP, MEMBER_INDEX, MEMBER_CALLED, MEMBER_SIZE };

static jsv data_fn(js *J, js_native f, jsv data) {
    jsv fn = js_mkfn(J, "", f, 1);
    fn.u.o->data = data;
    return fn;
}
static jsobj *this_promise(js *J, jsv t) {
    if (t.t != JS_OBJ || t.u.o->kind != O_PROMISE) js_throwf(J, E_TYPE, "this is not a Promise");
    return t.u.o;
}

NATIVE(promise_ctor) {
    jsv executor = ARG(argc, argv, 0);
    if (J->newtarget.t == JS_UNDEF) js_throwf(J, E_TYPE, "a Promise needs 'new'");
    if (!IS_CALLABLE(executor)) js_throwf(J, E_TYPE, "the Promise executor is not a function");
    jsv p = js_promise_new(J);
    js_newtarget_proto(J, J->PromiseProto, &p.u.o->proto);
    jsv args[2] = {data_fn(J, js_promise_resolve_fn, p), data_fn(J, js_promise_reject_fn, p)};
    jtry guard;
    js_try_push(J, &guard);
    if (!js_setjmp(&guard.buf)) {
        js_callv(J, executor, JSV_UNDEF, 2, args);
        js_try_pop(J, &guard);
    } else {
        js_try_pop(J, &guard);
        jsv reason = J->exc;
        js_callv(J, args[1], JSV_UNDEF, 1, &reason);
    }
    return p;
}
NATIVE(promise_then) { return js_promise_then(J, this_promise(J, t), ARG(argc, argv, 0), ARG(argc, argv, 1)); }
static jsv chain(js *J, jsv p, jsv ok, jsv err) {
    jsv args[2] = {ok, err};
    return js_callv(J, js_getp(J, p, J->s_then), p, 2, args);
}
NATIVE(promise_catch) { return chain(J, t, JSV_UNDEF, ARG(argc, argv, 0)); }

NATIVE(give_value) { return J->callee_data; }
NATIVE(throw_value) { js_throwv(J, J->callee_data); }
static jsv after_finally(js *J, int argc, jsv *argv, js_native settle) {
    jsv cleanup = J->callee_data, v = ARG(argc, argv, 0);
    jsv waited = js_promise_resolve(J, js_callv(J, cleanup, JSV_UNDEF, 0, NULL));
    return js_promise_then(J, waited.u.o, data_fn(J, settle, v), JSV_UNDEF);
}
NATIVE(finally_ok) { return after_finally(J, argc, argv, give_value); }
NATIVE(finally_err) { return after_finally(J, argc, argv, throw_value); }
NATIVE(promise_finally) {
    jsv f = ARG(argc, argv, 0);
    if (!IS_CALLABLE(f)) return chain(J, t, f, f);
    return chain(J, t, data_fn(J, finally_ok, f), data_fn(J, finally_err, f));
}

NATIVE(promise_resolve) { return js_promise_resolve(J, ARG(argc, argv, 0)); }
NATIVE(promise_reject) {
    jsv p = js_promise_new(J);
    js_promise_settle(J, p.u.o, PR_ERR, ARG(argc, argv, 0));
    return p;
}

static jsv make_member(js *J, jsobj *group, int index) {
    jsobj *m = js_mkarray(J, MEMBER_SIZE);
    m->items[MEMBER_GROUP] = V_OBJ(group);
    m->items[MEMBER_INDEX] = V_NUM(index);
    m->items[MEMBER_CALLED] = V_BOOL(0);
    return V_OBJ(m);
}
static bool store_member(js *J, jsv v, jsobj **group) {
    jsobj *m = J->callee_data.u.o;
    if (m->items[MEMBER_CALLED].u.b) return false;
    m->items[MEMBER_CALLED] = V_BOOL(1);
    *group = m->items[MEMBER_GROUP].u.o;
    (*group)->items[GROUP_VALUES].u.o->items[(int)m->items[MEMBER_INDEX].u.n] = v;
    return --(*group)->items[GROUP_LEFT].u.n == 0;
}
static void finish_group(js *J, jsobj *group) { js_promise_resolve_with(J, group->items[GROUP_RESULT].u.o, group->items[GROUP_VALUES]); }
static void reject_any(js *J, jsobj *group) {
    jsv e = js_mkerror(J, E_AGGREGATE, "all promises were rejected");
    js_defprop(J, e.u.o, J->s_errors, group->items[GROUP_VALUES], P_HIDDEN);
    js_promise_settle(J, group->items[GROUP_RESULT].u.o, PR_ERR, e);
}

NATIVE(all_ok) { jsobj *g; if (store_member(J, ARG(argc, argv, 0), &g)) finish_group(J, g); return JSV_UNDEF; }
NATIVE(any_err) { jsobj *g; if (store_member(J, ARG(argc, argv, 0), &g)) reject_any(J, g); return JSV_UNDEF; }
static jsv settled(js *J, jsv v, const char *status, jsstr *field) {
    jsobj *o = js_mkobj(J, O_PLAIN, J->ObjectProto), *g;
    js_defprop(J, o, J->s_status, V_STR(js_istr(J, status)), 0);
    js_defprop(J, o, field, v, 0);
    if (store_member(J, V_OBJ(o), &g)) finish_group(J, g);
    return JSV_UNDEF;
}
NATIVE(settled_ok) { return settled(J, ARG(argc, argv, 0), "fulfilled", J->s_value); }
NATIVE(settled_err) { return settled(J, ARG(argc, argv, 0), "rejected", J->s_reason); }

static jsv combine(js *J, jsv iterable, js_native on_ok, js_native on_err) {
    jsv result = js_promise_new(J);
    jtry guard;
    js_try_push(J, &guard);
    if (js_setjmp(&guard.buf)) {
        js_try_pop(J, &guard);
        js_promise_settle(J, result.u.o, PR_ERR, J->exc);
        return result;
    }
    jsobj *items = js_collect(J, iterable).u.o, *group = js_mkarray(J, GROUP_SIZE);
    group->items[GROUP_RESULT] = result;
    group->items[GROUP_VALUES] = V_OBJ(js_mkarray(J, items->len));
    group->items[GROUP_LEFT] = V_NUM(items->len);
    for (int i = 0; i < items->len; i++) {
        jsv p = js_promise_resolve(J, items->items[i]);
        jsv member = make_member(J, group, i);
        jsv ok = data_fn(J, on_ok, on_ok == js_promise_resolve_fn ? result : member);
        jsv err = data_fn(J, on_err, on_err == js_promise_reject_fn ? result : member);
        chain(J, p, ok, err);
    }
    if (!items->len && on_err == any_err) reject_any(J, group);
    else if (!items->len && on_ok != js_promise_resolve_fn) finish_group(J, group);
    js_try_pop(J, &guard);
    return result;
}
NATIVE(promise_all) { return combine(J, ARG(argc, argv, 0), all_ok, js_promise_reject_fn); }
NATIVE(promise_allsettled) { return combine(J, ARG(argc, argv, 0), settled_ok, settled_err); }
NATIVE(promise_any) { return combine(J, ARG(argc, argv, 0), js_promise_resolve_fn, any_err); }
NATIVE(promise_race) { return combine(J, ARG(argc, argv, 0), js_promise_resolve_fn, js_promise_reject_fn); }
NATIVE(promise_withresolvers) {
    jsobj *o = js_mkobj(J, O_PLAIN, J->ObjectProto);
    jsv p = js_promise_new(J);
    js_defprop(J, o, js_istr(J, "promise"), p, 0);
    js_defprop(J, o, js_istr(J, "resolve"), data_fn(J, js_promise_resolve_fn, p), 0);
    js_defprop(J, o, js_istr(J, "reject"), data_fn(J, js_promise_reject_fn, p), 0);
    return V_OBJ(o);
}

void js_init_promise(js *J) {
    static const method_t statics[] = {
        {"resolve", promise_resolve, 1}, {"reject", promise_reject, 1}, {"all", promise_all, 1}, {"allSettled", promise_allsettled, 1},
        {"any", promise_any, 1}, {"race", promise_race, 1}, {"withResolvers", promise_withresolvers, 0}, {0}};
    jsobj *P = J->PromiseProto;
    J->Promise = js_make_ctor(J, "Promise", promise_ctor, 1, P).u.o;
    js_methods(J, J->Promise, statics);
    js_method(J, P, "then", promise_then, 2)->data = V_NUM(PROMISE_THEN_MARK);
    js_method(J, P, "catch", promise_catch, 1);
    js_method(J, P, "finally", promise_finally, 1);
    js_defprop(J, P, J->sym_toStringTag, V_STR(js_istr(J, "Promise")), P_HIDDEN | P_RO);
}
