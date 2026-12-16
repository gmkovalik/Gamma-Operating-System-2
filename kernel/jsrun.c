#include "jsint.h"

static jsv eval(js *J, node *n, env_t *e);
static int exec(js *J, node *n, env_t *e);
static int exec_labeled(js *J, node *n, env_t *e, jsstr *label);
enum { B_ASSIGN, B_INIT, B_DECL };
static void bind(js *J, node *pat, jsv v, env_t *e, int mode, bool cnst);
static jsv run_fn(js *J, jsobj *f, jsv thisv, int argc, jsv *argv, jsv nt, env_t **envout);

static var_t *env_find(env_t *e, jsstr *k) {
    for (; e; e = e->parent) {
        var_t *v = e->vars;
        for (int i = 0, n = e->n; i < n; i++) if (v[i].k == k) return &v[i];
    }
    return NULL;
}
static var_t *env_own(env_t *e, jsstr *k) {
    for (int i = 0; i < e->n; i++) if (e->vars[i].k == k) return &e->vars[i];
    return NULL;
}
static void env_declare(js *J, env_t *e, jsstr *k, jsv v, u8 flags) {
    var_t *x = env_own(e, k);
    if (x) { x->v = v; x->flags = flags; return; }
    if (e->n == e->cap) {
        int nc = e->cap ? e->cap * 2 : 4;
        e->vars = js_realloc(J, e->vars, nc * sizeof(var_t));
        e->cap = nc;
    }
    e->vars[e->n].k = k;
    e->vars[e->n].v = v;
    e->vars[e->n].flags = flags;
    e->n++;
}
static env_t *this_env(env_t *e) {
    while (e && !e->has_this) e = e->parent;
    return e;
}

static jsv lookup(js *J, env_t *e, jsstr *k) {
    var_t *v = env_find(e, k);
    if (v) {
        if (v->flags & 2) js_throwf(J, E_REFERENCE, "cannot access '%s' before it is set", k->s);
        return v->v;
    }
    jsobj *g = J->global;
    prop_t *p = js_findprop(g, k);
    if (p) return (p->flags & P_ACCESSOR) ? js_getp(J, V_OBJ(g), k) : p->v;
    if (js_hasprop(J, g, k)) return js_getp(J, V_OBJ(g), k);
    jsv found;
    if (J->host.missing && !k->sym && J->host.missing(J, J->host.u, k->s, &found)) return found;
    js_throwf(J, E_REFERENCE, "%s is not defined", k->s);
}
static void assign_ident(js *J, env_t *e, jsstr *k, jsv val) {
    var_t *v = env_find(e, k);
    if (v) {
        if (v->flags & 2) js_throwf(J, E_REFERENCE, "cannot access '%s' before it is set", k->s);
        if (v->flags & 1) js_throwf(J, E_TYPE, "assignment to constant variable '%s'", k->s);
        v->v = val;
        return;
    }
    js_setp(J, V_OBJ(J->global), k, val);
}
static void init_ident(js *J, env_t *e, jsstr *k, jsv val, bool cnst) {
    var_t *v = env_find(e, k);
    if (v) { v->v = val; v->flags = cnst ? 1 : 0; return; }
    env_declare(J, e, k, val, cnst ? 1 : 0);
}

jsobj *js_make_closure(js *J, node *fn, env_t *scope) {
    jsobj *f = js_mkobj(J, O_FUNC, J->FunctionProto);
    f->fn = fn;
    f->scope = scope;
    return f;
}

static void hoist(js *J, scope_t *sc, env_t *e) {
    if (!sc) return;
    for (int i = 0; i < sc->nlex; i++) env_declare(J, e, sc->lex[i], JSV_UNDEF, 2 | (sc->lexc[i] ? 1 : 0));
    for (int i = 0; i < sc->nfuncs; i++) {
        node *fn = sc->funcs[i];
        jsobj *f = js_make_closure(J, fn, e);
        env_declare(J, e, fn->a->str, V_OBJ(f), 0);
    }
}

static env_t *copy_env(js *J, env_t *e) {
    env_t *c = js_mkenv(J, e->parent);
    if (e->n) {
        c->vars = js_alloc(J, e->n * sizeof(var_t));
        memcpy(c->vars, e->vars, e->n * sizeof(var_t));
        c->n = c->cap = e->n;
    }
    return c;
}

#define STEPS_BETWEEN_LOOKS 16384
static inline void tick(js *J) {
    if (++J->steps < STEPS_BETWEEN_LOOKS) return;
    J->steps = 0;
    if (J->ending || (J->host.now && J->host.now(J->host.u) > J->deadline)) {
        J->ending = J->overran = true;
        js_throwf(J, E_ERROR, "the script ran for too long and was stopped");
    }
}

static const char *node_desc(node *n, char *buf, int sz) {
    if (n->type == N_IDENT) return n->str->s;
    if (n->type == N_MEMBER) {
        char a[80];
        jsnprintf(buf, sz, "%s.%s", node_desc(n->a, a, sizeof a), n->str->s);
        return buf;
    }
    if (n->type == N_THIS) return "this";
    if (n->type == N_INDEX) { char a[80]; jsnprintf(buf, sz, "%s[...]", node_desc(n->a, a, sizeof a)); return buf; }
    if (n->type == N_CALL) { char a[80]; jsnprintf(buf, sz, "%s(...)", node_desc(n->a, a, sizeof a)); return buf; }
    return "expression";
}

static bool anon_fn(node *n) { return (n->type == N_FUNC && !n->a) || (n->type == N_CLASS && !n->a); }

static jsv super_base(js *J, env_t *e) {
    env_t *te = this_env(e);
    jsobj *home = te ? te->home : NULL;
    if (!home) js_throwf(J, E_SYNTAX, "'super' outside of a method");
    return home->proto ? V_OBJ(home->proto) : JSV_NULL;
}
static jsv get_from(js *J, jsv start, jsstr *k, jsv receiver) {
    if (start.t != JS_OBJ) return JSV_UNDEF;
    for (jsobj *o = start.u.o; o; o = o->proto) {
        prop_t *p = js_ownprop(o, k);
        if (p) {
            if (p->flags & P_ACCESSOR) return IS_CALLABLE(p->v) ? js_callv(J, p->v, receiver, 0, NULL) : JSV_UNDEF;
            return p->v;
        }
        if (o->kind != O_PLAIN) { jsv r = js_getp(J, V_OBJ(o), k); if (r.t != JS_UNDEF) return r; }
    }
    return JSV_UNDEF;
}

#define MAXSTACKARGS 12
static jsv *eval_args(js *J, node **list, int n, env_t *e, jsv *buf, int *argc, jsobj **keep) {
    bool spread = false;
    for (int i = 0; i < n; i++) if (list[i]->type == N_SPREAD) { spread = true; break; }
    if (!spread && n <= MAXSTACKARGS) {
        for (int i = 0; i < n; i++) buf[i] = eval(J, list[i], e);
        *argc = n;
        return buf;
    }
    jsobj *a = js_mkarray(J, 0);
    *keep = a;
    for (int i = 0; i < n; i++) {
        if (list[i]->type == N_SPREAD) {
            jsv src = eval(J, list[i]->a, e);
            if (src.t == JS_OBJ && src.u.o->kind == O_ARRAY && js_getp(J, src, J->sym_iterator).u.o == J->array_values) {
                jsobj *s = src.u.o;
                for (int k = 0; k < s->len; k++) js_array_push(J, a, s->items[k]);
            } else {
                jsv it = js_iter_open(J, src), v;
                while (js_iter_step(J, it, &v)) js_array_push(J, a, v);
            }
        } else js_array_push(J, a, eval(J, list[i], e));
    }
    *argc = a->len;
    return a->items;
}

static void bind_ident(js *J, jsstr *k, jsv v, env_t *e, int mode, bool cnst) {
    if (mode == B_ASSIGN) assign_ident(J, e, k, v);
    else if (mode == B_INIT) init_ident(J, e, k, v, cnst);
    else env_declare(J, e, k, v, cnst ? 1 : 0);
}

static void bind(js *J, node *pat, jsv v, env_t *e, int mode, bool cnst) {
    switch (pat->type) {
    case N_IDENT: bind_ident(J, pat->str, v, e, mode, cnst); return;
    case N_MEMBER: {
        jsv o = pat->a->type == N_SUPER ? this_env(e)->thisv : eval(J, pat->a, e);
        js_setp(J, o, pat->str, v);
        return;
    }
    case N_INDEX: {
        jsv o = eval(J, pat->a, e);
        jsv k = eval(J, pat->b, e);
        js_setv(J, o, k, v);
        return;
    }
    case N_DEFAULT:
        if (v.t == JS_UNDEF) {
            v = eval(J, pat->b, e);
            if (pat->a->type == N_IDENT && anon_fn(pat->b)) js_setname(J, v, pat->a->str, NULL);
        }
        bind(J, pat->a, v, e, mode, cnst);
        return;
    case N_ARRPAT: {
        if (IS_NULLISH(v)) js_throwf(J, E_TYPE, "cannot destructure %s", v.t == JS_NULL ? "null" : "undefined");
        jsobj *volatile arr;
        if (v.t == JS_OBJ && v.u.o->kind == O_ARRAY && js_getp(J, v, J->sym_iterator).u.o == J->array_values) arr = v.u.o;
        else {

            bool rest = pat->n && pat->list[pat->n - 1]->type == N_REST;
            arr = js_mkarray(J, 0);
            jsv it = js_iter_open(J, v), x;
            int need = pat->n - (rest ? 1 : 0);
            while ((rest || arr->len < need) && js_iter_step(J, it, &x)) js_array_push(J, arr, x);
            if (!rest && arr->len >= need) js_iter_close(J, it);
        }
        for (int i = 0; i < pat->n; i++) {
            node *el = pat->list[i];
            if (el->type == N_HOLE) continue;
            if (el->type == N_REST) {
                jsobj *r = js_mkarray(J, 0);
                for (int k = i; k < arr->len; k++) js_array_push(J, r, arr->items[k]);
                bind(J, el->a, V_OBJ(r), e, mode, cnst);
                break;
            }
            bind(J, el, i < arr->len ? arr->items[i] : JSV_UNDEF, e, mode, cnst);
        }
        return;
    }
    case N_OBJPAT: {
        if (IS_NULLISH(v)) js_throwf(J, E_TYPE, "cannot destructure %s", v.t == JS_NULL ? "null" : "undefined");
        jsstr *used[64];
        int nused = 0;
        for (int i = 0; i < pat->n; i++) {
            node *pr = pat->list[i];
            if (pr->type == N_REST) {
                jsobj *src = js_toobject(J, v);
                jsobj *r = js_mkobj(J, O_PLAIN, J->ObjectProto);
                if (src->kind == O_ARRAY) for (int k = 0; k < src->len; k++) js_setv(J, V_OBJ(r), V_NUM(k), src->items[k]);
                for (int k = 0; k < src->nprops; k++) {
                    prop_t *p = &src->props[k];
                    if (p->flags & P_HIDDEN) continue;
                    bool skip = false;
                    for (int u = 0; u < nused; u++) if (used[u] == p->k) skip = true;
                    if (!skip) js_defprop(J, r, p->k, (p->flags & P_ACCESSOR) ? js_getp(J, v, p->k) : p->v, 0);
                }
                bind(J, pr->a, V_OBJ(r), e, mode, cnst);
                continue;
            }
            jsstr *k = pr->flag ? js_keystr(J, eval(J, pr->a, e)) : pr->a->str;
            if (nused < 64) used[nused++] = k;
            bind(J, pr->b, js_getp(J, v, k), e, mode, cnst);
        }
        return;
    }
    }
    js_throwf(J, E_SYNTAX, "invalid destructuring target");
}

static node *synth_ctor(js *J, node *cls) {
    node *f = js_arena(J, sizeof(node));
    f->type = N_FUNC;
    f->flag = FN_METHOD | FN_CTOR | (cls->b ? FN_DERIVED : 0);
    f->flag2 = 1;
    f->sc = js_arena(J, sizeof(scope_t));
    f->sc->file = cls->sc->file;
    node *body = js_arena(J, sizeof(node));
    body->type = N_BLOCK;
    f->b = body;
    if (cls->b) {
        node *args = js_arena(J, sizeof(node));
        args->type = N_IDENT;
        args->str = js_istr(J, "args");
        node *rest = js_arena(J, sizeof(node));
        rest->type = N_REST;
        rest->a = args;
        f->list = js_arena(J, sizeof(node *));
        f->list[0] = rest;
        f->n = 1;
        node *spread = js_arena(J, sizeof(node));
        spread->type = N_SPREAD;
        spread->a = args;
        node *sup = js_arena(J, sizeof(node));
        sup->type = N_SUPER;
        node *call = js_arena(J, sizeof(node));
        call->type = N_CALL;
        call->a = sup;
        call->list = js_arena(J, sizeof(node *));
        call->list[0] = spread;
        call->n = 1;
        node *st = js_arena(J, sizeof(node));
        st->type = N_EXPR;
        st->a = call;
        body->list = js_arena(J, sizeof(node *));
        body->list[0] = st;
        body->n = 1;
    }
    cls->c = f;
    return f;
}

static void init_fields(js *J, jsobj *ctor, jsobj *obj) {
    if (!ctor->classdef) return;
    node *fl = ctor->classdef->sc->fields;
    if (!fl || !fl->n) return;
    env_t *fe = js_mkenv(J, ctor->cenv);
    fe->has_this = 1;
    fe->thisv = V_OBJ(obj);
    fe->home = ctor->home;
    for (int i = 0; i < fl->n; i++) {
        node *m = fl->list[i];
        jsstr *k = (m->flag & 1) ? js_keystr(J, eval(J, m->a, fe)) : m->a->str;
        jsv v = m->b ? eval(J, m->b, fe) : JSV_UNDEF;
        if (m->b && anon_fn(m->b)) js_setname(J, v, k, NULL);
        js_defprop(J, obj, k, v, k->len && k->s[0] == '#' ? P_HIDDEN : 0);
    }
}

static jsobj *make_arguments(js *J, jsobj *f, int argc, jsv *argv) {
    jsobj *a = js_mkobj(J, O_ARGS, J->ObjectProto);
    if (argc) {
        a->items = js_alloc(J, argc * sizeof(jsv));
        memcpy(a->items, argv, argc * sizeof(jsv));
        a->len = a->icap2 = argc;
    }
    js_defprop(J, a, J->s_callee, V_OBJ(f), P_HIDDEN);
    js_defprop(J, a, J->sym_iterator, V_OBJ(J->array_values), P_HIDDEN);
    return a;
}

static int exec_list(js *J, node **list, int n, env_t *e);

static jsv run_fn(js *J, jsobj *f, jsv thisv, int argc, jsv *argv, jsv nt, env_t **envout) {
    node *fn = f->fn;
    env_t *fe = js_mkenv(J, f->scope);
    fe->is_func = 1;
    if (!(fn->flag & FN_ARROW)) {
        fe->has_this = 1;
        if (thisv.t != JS_OBJ && !fn->flag2 && !(fn->flag & FN_DERIVED)) thisv = V_OBJ(IS_NULLISH(thisv) ? J->global : js_toobject(J, thisv));
        fe->thisv = thisv;
        fe->func = f;
        fe->newtarget = nt;
        fe->home = f->home;
    }
    if (envout) *envout = fe;
    scope_t *sc = fn->sc;
    const char *sfile = J->file;
    int sline = J->line;
    if (sc->file) J->file = sc->file;
    for (int i = 0; i < sc->nvars; i++) if (!env_own(fe, sc->vars[i])) env_declare(J, fe, sc->vars[i], JSV_UNDEF, 0);
    for (int i = 0; i < fn->n; i++) {
        node *p = fn->list[i];
        if (p->type == N_IDENT) env_declare(J, fe, p->str, i < argc ? argv[i] : JSV_UNDEF, 0);
        else if (p->type == N_REST) {
            jsobj *r = js_mkarray(J, 0);
            for (int k = i; k < argc; k++) js_array_push(J, r, argv[k]);
            bind(J, p->a, V_OBJ(r), fe, B_DECL, false);
        } else bind(J, p, i < argc ? argv[i] : JSV_UNDEF, fe, B_DECL, false);
    }
    if (fn->flag & FN_ARGS) env_declare(J, fe, J->s_arguments, V_OBJ(make_arguments(J, f, argc, argv)), 0);
    jsv r = JSV_UNDEF;
    if (fn->flag & FN_EXPRBODY) r = eval(J, fn->b, fe);
    else {
        hoist(J, fn->b->sc, fe);
        if (exec_list(J, fn->b->list, fn->b->n, fe) == C_RETURN) { r = J->retval; J->retval = JSV_UNDEF; }
    }
    J->file = sfile;
    J->line = sline;
    return r;
}

static void gen_entry(void *arg) {
    jsobj *g = arg;
    gen_t *G = g->ext;
    js *J = G->co->J;
    jtry tr;
    js_try_push(J, &tr);
    if (!js_setjmp(&tr.buf)) {
        jsv r = run_fn(J, G->fn.u.o, G->thisv, G->nargs, G->args, JSV_UNDEF, NULL);
        js_try_pop(J, &tr);
        G->xfer = r;
        G->mode = 0;
    } else {
        js_try_pop(J, &tr);
        if (J->exc.t == JS_OBJ && J->exc.u.o == J->gen_return) G->mode = 0;
        else { G->xfer = J->exc; G->mode = 1; }
    }
    G->state = 3;
}

static jsobj *new_gen(js *J, jsobj *f, jsv thisv, int argc, jsv *argv, jsobj *proto) {
    jsobj *g = js_mkobj(J, O_GEN, proto);
    gen_t *G = js_alloc(J, sizeof(gen_t));
    g->ext = G;
    G->fn = V_OBJ(f);
    G->thisv = thisv;
    if (argc) { G->args = js_alloc(J, argc * sizeof(jsv)); memcpy(G->args, argv, argc * sizeof(jsv)); }
    G->nargs = argc;
    return g;
}

void js_gen_resume(js *J, jsobj *g, int mode, jsv v, jsv *out, bool *done) {
    gen_t *G = g->ext;
    if (G->state == 2) js_throwf(J, E_TYPE, "the generator is already running");
    if (G->state == 3 || (G->state == 0 && mode != 0)) {
        G->state = 3;
        if (mode == 1) js_throwv(J, v);
        *out = mode == 2 ? v : JSV_UNDEF;
        *done = true;
        return;
    }
    if (G->state == 0) {
        G->co = co_new(J, 128 * 1024, gen_entry, g);
        G->co->owner = g;
    }
    G->xfer = v;
    G->mode = mode;
    G->state = 2;
    co_resume(G->co);
    if (G->state == 3) {
        co_free(G->co);
        G->co = NULL;
        jsv x = G->xfer;
        G->xfer = JSV_UNDEF;
        if (G->mode == 1) js_throwv(J, x);
        *out = x;
        *done = true;
    } else {
        *out = G->xfer;
        *done = false;
    }
}

static int yield_value(js *J, jsv v, jsv *sent) {
    co_t *c = co_cur;
    if (!c || !c->owner) js_throwf(J, E_SYNTAX, "yield outside a generator");
    gen_t *G = c->owner->ext;
    G->xfer = v;
    G->state = 1;
    co_yield();
    *sent = G->xfer;
    G->xfer = JSV_UNDEF;
    return G->mode;
}
static void __attribute__((noreturn)) leave_generator(js *J, jsv result) {
    ((gen_t *)co_cur->owner->ext)->xfer = result;
    js_throwv(J, V_OBJ(J->gen_return));
}
static jsv do_yield(js *J, jsv v) {
    jsv sent;
    int mode = yield_value(J, v, &sent);
    if (mode == GEN_THROW) js_throwv(J, sent);
    if (mode == GEN_RETURN) leave_generator(J, sent);
    return sent;
}

static void async_after(js *J, jsobj *g) {
    gen_t *G = g->ext;
    if (G->state != 3) return;
    co_free(G->co);
    G->co = NULL;
    jsv x = G->xfer;
    G->xfer = JSV_UNDEF;
    if (G->mode == 1) js_promise_settle(J, G->promise.u.o, PR_ERR, x);
    else js_promise_resolve_with(J, G->promise.u.o, x);
}

static jsv start_async(js *J, jsobj *f, jsv thisv, int argc, jsv *argv) {
    jsobj *g = new_gen(J, f, thisv, argc, argv, J->ObjectProto);
    gen_t *G = g->ext;
    G->is_async = true;
    G->promise = js_promise_new(J);
    G->co = co_new(J, 128 * 1024, gen_entry, g);
    G->co->owner = g;
    G->state = 2;
    co_resume(G->co);
    jsv p = G->promise;
    async_after(J, g);
    return p;
}

jsv js_await(js *J, jsv v) {
    co_t *c = co_cur;
    if (!c || !c->owner || !((gen_t *)c->owner->ext)->is_async) js_throwf(J, E_SYNTAX, "await is only allowed in async functions");
    jsobj *g = c->owner;
    gen_t *G = g->ext;
    jsv p = js_promise_resolve(J, v);
    promise_t *P = p.u.o->ext;
    P->handled = true;
    if (P->state != PR_PENDING) js_enqueue(J, JOB_AWAIT, P->state, JSV_UNDEF, JSV_UNDEF, JSV_UNDEF, P->value, V_OBJ(g));
    else {
        if (P->nr == P->cr) { P->cr = P->cr * 2 + 2; P->r = js_realloc(J, P->r, P->cr * sizeof(reaction_t)); }
        reaction_t *r = &P->r[P->nr++];
        memset(r, 0, sizeof *r);
        r->res = V_OBJ(g);
        r->kind = 1;
    }
    G->state = 1;
    co_yield();
    jsv x = G->xfer;
    G->xfer = JSV_UNDEF;
    if (G->mode == 1) js_throwv(J, x);
    return x;
}

static void resume_async(js *J, jsobj *g, int state, jsv value) {
    gen_t *G = g->ext;
    if (G->state != 1 || !G->co) return;
    G->xfer = value;
    G->mode = state == PR_ERR ? 1 : 0;
    G->state = 2;
    co_resume(G->co);
    async_after(J, g);
}

static jsv call_fn(js *J, jsobj *f, jsv thisv, int argc, jsv *argv) {
    node *fn = f->fn;
    if (fn->flag & FN_CTOR) js_throwf(J, E_TYPE, "class constructors need 'new'");
    if (fn->flag & FN_GEN) {
        if (fn->flag & FN_ASYNC) js_throwf(J, E_SYNTAX, "async generators are not supported yet");
        jsv proto = js_getp(J, V_OBJ(f), J->s_prototype);
        return V_OBJ(new_gen(J, f, thisv, argc, argv, proto.t == JS_OBJ ? proto.u.o : J->GenProto));
    }
    if (fn->flag & FN_ASYNC) return start_async(J, f, thisv, argc, argv);
    return run_fn(J, f, thisv, argc, argv, JSV_UNDEF, NULL);
}

#define LONG_TEXT (1 << 20)
static void text_room(js *J, int argc, const jsv *argv) {
    u64 n = 0;
    for (int i = 0; i < argc; i++) if (js_isstr(argv[i])) n += argv[i].u.s->len;
    if (n > LONG_TEXT && !memory_spare(n * 4)) js_throwf(J, E_RANGE, "out of memory");
}

jsv js_callv(js *J, jsv fv, jsv thisv, int argc, jsv *argv) {
    if (!IS_CALLABLE(fv)) js_throwf(J, E_TYPE, "%s is not a function", fv.t == JS_UNDEF ? "undefined" : js_typeof(fv));
    jsobj *f = fv.u.o;
    js_stackcheck(J);
    switch (f->kind) {
    case O_NATIVE: {
        jsv sd = J->callee_data, snt = J->newtarget;
        J->callee_data = f->data;
        J->newtarget = JSV_UNDEF;
        text_room(J, argc, argv);
        jsv r = f->native(J, thisv, argc, argv);
        J->callee_data = sd;
        J->newtarget = snt;
        return r;
    }
    case O_BOUND: {
        int n = f->nbargs + argc;
        jsv buf[16];
        jsobj *volatile keep = NULL;
        jsv *all = buf;
        if (n > 16) { jsobj *a = js_mkarray(J, n); keep = a; all = a->items; }
        for (int i = 0; i < f->nbargs; i++) all[i] = f->bargs[i];
        for (int i = 0; i < argc; i++) all[f->nbargs + i] = argv[i];
        jsv r = js_callv(J, f->bfn, f->bthis, n, all);
        (void)keep;
        return r;
    }
    default:
        return call_fn(J, f, thisv, argc, argv);
    }
}

jsv js_construct(js *J, jsv fv, int argc, jsv *argv, jsv nt) {
    if (!IS_CALLABLE(fv)) js_throwf(J, E_TYPE, "%s is not a constructor", fv.t == JS_UNDEF ? "undefined" : js_typeof(fv));
    jsobj *f = fv.u.o;
    js_stackcheck(J);
    if (f->kind == O_NATIVE) {
        jsv sd = J->callee_data, snt = J->newtarget;
        J->callee_data = f->data;
        J->newtarget = nt;
        jsv r = f->native(J, JSV_UNDEF, argc, argv);
        J->callee_data = sd;
        J->newtarget = snt;
        if (r.t == JS_OBJ) return r;
        jsv proto = js_getp(J, nt, J->s_prototype);
        return V_OBJ(js_mkobj(J, O_PLAIN, proto.t == JS_OBJ ? proto.u.o : J->ObjectProto));
    }
    if (f->kind == O_BOUND) {
        int n = f->nbargs + argc;
        jsobj *volatile a = js_mkarray(J, n);
        for (int i = 0; i < f->nbargs; i++) a->items[i] = f->bargs[i];
        for (int i = 0; i < argc; i++) a->items[f->nbargs + i] = argv[i];
        if (nt.t == JS_OBJ && nt.u.o == f) nt = f->bfn;
        return js_construct(J, f->bfn, n, a->items, nt);
    }
    node *fn = f->fn;
    if ((fn->flag & (FN_ARROW | FN_GEN | FN_ASYNC)) || ((fn->flag & FN_METHOD) && !(fn->flag & FN_CTOR)))
        js_throwf(J, E_TYPE, "this function is not a constructor");
    if (fn->flag & FN_DERIVED) {
        env_t *fe;
        jsv r = run_fn(J, f, JSV_UNDEF, argc, argv, nt, &fe);
        if (r.t == JS_OBJ) return r;
        if (fe->thisv.t != JS_OBJ) js_throwf(J, E_REFERENCE, "a derived class must call super() in its constructor");
        return fe->thisv;
    }
    jsv proto = js_getp(J, nt, J->s_prototype);
    jsobj *obj = js_mkobj(J, O_PLAIN, proto.t == JS_OBJ ? proto.u.o : J->ObjectProto);
    init_fields(J, f, obj);
    jsv r = run_fn(J, f, V_OBJ(obj), argc, argv, nt, NULL);
    return r.t == JS_OBJ ? r : V_OBJ(obj);
}

static jsv super_call(js *J, env_t *e, int argc, jsv *argv) {
    env_t *fe = this_env(e);
    if (!fe || !fe->func) js_throwf(J, E_SYNTAX, "'super' call outside a constructor");
    jsobj *f = fe->func;
    jsobj *parent = f->proto;
    if (!parent || !IS_CALLABLE(V_OBJ(parent))) js_throwf(J, E_TYPE, "the parent class is not a constructor");
    jsv obj = js_construct(J, V_OBJ(parent), argc, argv, fe->newtarget.t == JS_OBJ ? fe->newtarget : V_OBJ(f));
    fe->thisv = obj;
    if (obj.t == JS_OBJ) init_fields(J, f, obj.u.o);
    return JSV_UNDEF;
}

static jsv eval_class(js *J, node *c, env_t *e) {
    jsobj *proto_parent = J->ObjectProto, *ctor_parent = J->FunctionProto;
    if (c->b) {
        jsv parent = eval(J, c->b, e);
        if (parent.t == JS_NULL) proto_parent = NULL;
        else {
            if (!IS_CALLABLE(parent)) js_throwf(J, E_TYPE, "class extends a value that is not a constructor");
            ctor_parent = parent.u.o;
            jsv pp = js_getp(J, parent, J->s_prototype);
            proto_parent = pp.t == JS_OBJ ? pp.u.o : NULL;
        }
    }
    env_t *ce = js_mkenv(J, e);
    if (c->a) env_declare(J, ce, c->a->str, JSV_UNDEF, 3);
    jsobj *proto = js_mkobj(J, O_PLAIN, proto_parent);
    node *cn = c->c ? c->c : synth_ctor(J, c);
    jsobj *ctor = js_make_closure(J, cn, ce);
    ctor->proto = ctor_parent;
    ctor->home = proto;
    ctor->classdef = c;
    ctor->cenv = ce;
    js_defprop(J, ctor, J->s_prototype, V_OBJ(proto), P_HIDDEN | P_RO);
    js_defprop(J, proto, J->s_constructor, V_OBJ(ctor), P_HIDDEN);
    if (c->a) js_defprop(J, ctor, J->s_name, V_STR(c->a->str), P_HIDDEN | P_RO);
    for (int i = 0; i < c->n; i++) {
        node *m = c->list[i];
        jsobj *target = m->flag2 ? ctor : proto;
        if (m->flag & 2) {
            jsobj *f = js_make_closure(J, m->b, ce);
            f->home = ctor;
            js_callv(J, V_OBJ(f), V_OBJ(ctor), 0, NULL);
            continue;
        }
        jsstr *k = (m->flag & 1) ? js_keystr(J, eval(J, m->a, ce)) : m->a->str;
        u8 hid = P_HIDDEN;
        if (m->op == PK_FIELD) {
            env_t *fe = js_mkenv(J, ce);
            fe->has_this = 1;
            fe->thisv = V_OBJ(ctor);
            fe->home = ctor;
            jsv v = m->b ? eval(J, m->b, fe) : JSV_UNDEF;
            if (m->b && anon_fn(m->b)) js_setname(J, v, k, NULL);
            js_defprop(J, ctor, k, v, k->s[0] == '#' ? P_HIDDEN : 0);
            continue;
        }
        jsobj *f = js_make_closure(J, m->b, ce);
        f->home = target;
        if (m->op == PK_METHOD) { js_defprop(J, target, k, V_OBJ(f), hid); js_setname(J, V_OBJ(f), k, NULL); }
        else if (m->op == PK_GET) { js_defaccessor(J, target, k, V_OBJ(f), JSV_UNDEF, hid); js_setname(J, V_OBJ(f), k, "get"); }
        else { js_defaccessor(J, target, k, JSV_UNDEF, V_OBJ(f), hid); js_setname(J, V_OBJ(f), k, "set"); }
    }
    if (c->a) { var_t *v = env_own(ce, c->a->str); v->v = V_OBJ(ctor); v->flags = 1; }
    return V_OBJ(ctor);
}

static int cmp(js *J, jsv a, jsv b) {
    a = js_toprimitive(J, a, 1);
    b = js_toprimitive(J, b, 1);
    if (a.t == JS_STR && b.t == JS_STR) {
        jsstr *x = a.u.s, *y = b.u.s;
        int n = x->len < y->len ? x->len : y->len;
        int c = memcmp(x->s, y->s, n);
        if (c) return c < 0 ? -1 : 1;
        return x->len < y->len ? -1 : x->len > y->len ? 1 : 0;
    }
    double p = js_tonumber(J, a), q = js_tonumber(J, b);
    if (jm_isnan(p) || jm_isnan(q)) return 2;
    return p < q ? -1 : p > q ? 1 : 0;
}

static jsv arith(js *J, int op, jsv a, jsv b) {
    if (op == OP_ADD) {
        if (a.t == JS_NUM && b.t == JS_NUM) return V_NUM(a.u.n + b.u.n);
        if (a.t == JS_STR && b.t == JS_STR) return V_STR(js_concat(J, a.u.s, b.u.s));
        a = js_toprimitive(J, a, 0);
        b = js_toprimitive(J, b, 0);
        if (a.t == JS_STR || b.t == JS_STR) return V_STR(js_concat(J, js_tostring(J, a), js_tostring(J, b)));
        return V_NUM(js_tonumber(J, a) + js_tonumber(J, b));
    }
    double x = a.t == JS_NUM ? a.u.n : js_tonumber(J, a);
    double y = b.t == JS_NUM ? b.u.n : js_tonumber(J, b);
    switch (op) {
    case OP_SUB: return V_NUM(x - y);
    case OP_MUL: return V_NUM(x * y);
    case OP_DIV: return V_NUM(x / y);
    case OP_MOD: return V_NUM(jm_fmod(x, y));
    case OP_EXP: return V_NUM(jm_pow(x, y));
    case OP_SHL: return V_NUM((double)(i32)((u32)js_toint32(x) << (js_touint32(y) & 31)));
    case OP_SHR: return V_NUM((double)(js_toint32(x) >> (js_touint32(y) & 31)));
    case OP_USHR: return V_NUM((double)(js_touint32(x) >> (js_touint32(y) & 31)));
    case OP_BAND: return V_NUM((double)(js_toint32(x) & js_toint32(y)));
    case OP_BOR: return V_NUM((double)(js_toint32(x) | js_toint32(y)));
    case OP_BXOR: return V_NUM((double)(js_toint32(x) ^ js_toint32(y)));
    }
    return JSV_UNDEF;
}

static jsv binop(js *J, int op, jsv a, jsv b) {
    switch (op) {
    case OP_EQ: return V_BOOL(js_loose_eq(J, a, b));
    case OP_NE: return V_BOOL(!js_loose_eq(J, a, b));
    case OP_SEQ: return V_BOOL(js_strict_eq(a, b));
    case OP_SNE: return V_BOOL(!js_strict_eq(a, b));
    case OP_LT: if (a.t == JS_NUM && b.t == JS_NUM) return V_BOOL(a.u.n < b.u.n); return V_BOOL(cmp(J, a, b) == -1);
    case OP_GT: if (a.t == JS_NUM && b.t == JS_NUM) return V_BOOL(a.u.n > b.u.n); return V_BOOL(cmp(J, a, b) == 1);
    case OP_LE: if (a.t == JS_NUM && b.t == JS_NUM) return V_BOOL(a.u.n <= b.u.n); { int c = cmp(J, a, b); return V_BOOL(c == -1 || c == 0); }
    case OP_GE: if (a.t == JS_NUM && b.t == JS_NUM) return V_BOOL(a.u.n >= b.u.n); { int c = cmp(J, a, b); return V_BOOL(c == 1 || c == 0); }
    case OP_INSTANCEOF: return V_BOOL(js_instanceof(J, a, b));
    case OP_IN:
        if (b.t != JS_OBJ) js_throwf(J, E_TYPE, "cannot use 'in' to search in a %s", js_typeof(b));
        return V_BOOL(js_hasprop(J, b.u.o, js_keystr(J, a)));
    }
    return arith(J, op, a, b);
}

typedef struct { int kind; jsv obj; jsstr *key; jsv keyv; } ref_t;

static void make_ref(js *J, node *n, env_t *e, ref_t *r) {
    if (n->type == N_IDENT) { r->kind = 0; r->key = n->str; return; }
    r->kind = 1;
    r->obj = n->a->type == N_SUPER ? this_env(e)->thisv : eval(J, n->a, e);
    if (n->type == N_MEMBER) { r->key = n->str; r->keyv = JSV_UNDEF; }
    else { r->keyv = eval(J, n->b, e); r->key = NULL; }
}
static jsv ref_get(js *J, ref_t *r, env_t *e) {
    if (!r->kind) return lookup(J, e, r->key);
    if (r->key) return js_getp(J, r->obj, r->key);
    return js_getv(J, r->obj, r->keyv);
}
static void ref_set(js *J, ref_t *r, env_t *e, jsv v) {
    if (!r->kind) { assign_ident(J, e, r->key, v); return; }
    if (r->key) js_setp(J, r->obj, r->key, v);
    else js_setv(J, r->obj, r->keyv, v);
}

static jsv eval_template(js *J, node *n, env_t *e) {
    if (n->n == 1) return V_STR(n->list[0]->str);
    sbuf b = {0, 0, 0, J};
    jtry tr;
    js_try_push(J, &tr);
    if (js_setjmp(&tr.buf)) { js_try_pop(J, &tr); sb_free(&b); js_throwv(J, J->exc); }
    for (int i = 0; i < n->n; i++) {
        node *p = n->list[i];
        if (i & 1) {
            jsv v = eval(J, p, e);
            jsstr *s = v.t == JS_STR ? v.u.s : js_tostring(J, v);
            sb_put(&b, s->s, s->len);
        } else sb_put(&b, p->str->s, p->str->len);
    }
    js_try_pop(J, &tr);
    return V_STR(sb_done(&b));
}

static jsv eval_object(js *J, node *n, env_t *e) {
    jsobj *o = js_mkobj(J, O_PLAIN, J->ObjectProto);
    jsv ov = V_OBJ(o);
    for (int i = 0; i < n->n; i++) {
        node *p = n->list[i];
        if (p->op == PK_SPREAD) {
            jsv src = eval(J, p->a, e);
            if (IS_NULLISH(src)) continue;
            if (src.t == JS_STR) { int ul = js_ulen(src.u.s); for (int k = 0; k < ul; k++) js_setv(J, ov, V_NUM(k), V_STR(js_usub(J, src.u.s, k, k + 1))); continue; }
            if (src.t != JS_OBJ) continue;
            jsobj *s = src.u.o;
            if (s->kind == O_ARRAY || s->kind == O_ARGS) for (int k = 0; k < s->len; k++) js_setv(J, ov, V_NUM(k), s->items[k]);
            for (int k = 0; k < s->nprops; k++) {
                prop_t *pp = &s->props[k];
                if (pp->flags & P_HIDDEN) continue;
                jsv v = (pp->flags & P_ACCESSOR) ? js_getp(J, src, pp->k) : pp->v;
                js_defprop(J, o, pp->k, v, 0);
            }
            continue;
        }
        jsstr *k = p->flag ? js_keystr(J, eval(J, p->a, e)) : p->a->str;
        if (p->op == PK_INIT) {
            jsv v = eval(J, p->b, e);
            if (!p->flag && k->len == 9 && !memcmp(k->s, "__proto__", 9) && p->b->type != N_IDENT) {
                if (v.t == JS_OBJ) o->proto = v.u.o;
                else if (v.t == JS_NULL) o->proto = NULL;
                continue;
            }
            if (anon_fn(p->b)) js_setname(J, v, k, NULL);
            js_defprop(J, o, k, v, 0);
        } else {
            jsobj *f = js_make_closure(J, p->b, e);
            f->home = o;
            if (p->op == PK_METHOD) { js_defprop(J, o, k, V_OBJ(f), 0); js_setname(J, V_OBJ(f), k, NULL); }
            else if (p->op == PK_GET) { js_defaccessor(J, o, k, V_OBJ(f), JSV_UNDEF, 0); js_setname(J, V_OBJ(f), k, "get"); }
            else { js_defaccessor(J, o, k, JSV_UNDEF, V_OBJ(f), 0); js_setname(J, V_OBJ(f), k, "set"); }
        }
    }
    return ov;
}

static jsv eval_call(js *J, node *n, env_t *e) {
    node *cal = n->a;
    jsv fn, thisv = JSV_UNDEF;
    jsv buf[MAXSTACKARGS];
    jsobj *volatile keep = NULL;
    jsobj *k2 = NULL;
    int argc;
    if (cal->type == N_SUPER) {
        jsv *argv = eval_args(J, n->list, n->n, e, buf, &argc, &k2);
        keep = k2;
        return super_call(J, e, argc, argv);
    }
    if (cal->type == N_MEMBER || cal->type == N_INDEX) {
        if (cal->a->type == N_SUPER) {
            thisv = this_env(e)->thisv;
            jsstr *k = cal->type == N_MEMBER ? cal->str : js_keystr(J, eval(J, cal->b, e));
            fn = get_from(J, super_base(J, e), k, thisv);
        } else {
            thisv = eval(J, cal->a, e);
            if (J->short_chain) return JSV_UNDEF;
            if (cal->flag && IS_NULLISH(thisv)) { J->short_chain = true; return JSV_UNDEF; }
            if (cal->type == N_MEMBER) {
                if (IS_NULLISH(thisv)) js_throwf(J, E_TYPE, "cannot read properties of %s (reading '%s')", thisv.t == JS_NULL ? "null" : "undefined", cal->str->s);
                fn = js_getp(J, thisv, cal->str);
            } else fn = js_getv(J, thisv, eval(J, cal->b, e));
        }
    } else {
        fn = eval(J, cal, e);
        if (J->short_chain) return JSV_UNDEF;
    }
    if (n->flag && IS_NULLISH(fn)) { J->short_chain = true; return JSV_UNDEF; }
    if (!IS_CALLABLE(fn)) {
        char b[120];
        js_throwf(J, E_TYPE, "%s is not a function", node_desc(cal, b, sizeof b));
    }
    jsv *argv = eval_args(J, n->list, n->n, e, buf, &argc, &k2);
    keep = k2;
    J->line = n->line;
    jsv r = js_callv(J, fn, thisv, argc, argv);
    (void)keep;
    return r;
}

static jsv eval_update(js *J, node *n, env_t *e) {
    ref_t r;
    make_ref(J, n->a, e, &r);
    if (r.kind && !r.key) r.key = js_keystr(J, r.keyv);
    jsv old = ref_get(J, &r, e);
    double v = old.t == JS_NUM ? old.u.n : js_tonumber(J, old);
    double nv = n->op == OP_INC ? v + 1 : v - 1;
    ref_set(J, &r, e, V_NUM(nv));
    return V_NUM(n->flag ? nv : v);
}

static jsv eval_assign(js *J, node *n, env_t *e) {
    node *t = n->a;
    if (n->op == OP_ASSIGN) {
        if (t->type == N_IDENT) {
            jsv v = eval(J, n->b, e);
            if (anon_fn(n->b)) js_setname(J, v, t->str, NULL);
            assign_ident(J, e, t->str, v);
            return v;
        }
        if (t->type == N_MEMBER) {
            jsv o = t->a->type == N_SUPER ? this_env(e)->thisv : eval(J, t->a, e);
            jsv v = eval(J, n->b, e);
            js_setp(J, o, t->str, v);
            return v;
        }
        if (t->type == N_INDEX) {
            jsv o = eval(J, t->a, e);
            jsv k = eval(J, t->b, e);
            jsv v = eval(J, n->b, e);
            js_setv(J, o, k, v);
            return v;
        }
        jsv v = eval(J, n->b, e);
        bind(J, t, v, e, B_ASSIGN, false);
        return v;
    }
    ref_t r;
    make_ref(J, t, e, &r);
    if (r.kind && !r.key) r.key = js_keystr(J, r.keyv);
    jsv cur = ref_get(J, &r, e);
    jsv v;
    if (n->op == OP_AND) { if (!js_truthy(cur)) return cur; v = eval(J, n->b, e); }
    else if (n->op == OP_OR) { if (js_truthy(cur)) return cur; v = eval(J, n->b, e); }
    else if (n->op == OP_NULLISH) { if (!IS_NULLISH(cur)) return cur; v = eval(J, n->b, e); }
    else v = arith(J, n->op, cur, eval(J, n->b, e));
    ref_set(J, &r, e, v);
    return v;
}

static jsv eval_unary(js *J, node *n, env_t *e) {
    switch (n->op) {
    case OP_TYPEOF:
        if (n->a->type == N_IDENT) {
            var_t *v = env_find(e, n->a->str);
            if (v) return V_STR(js_istr(J, js_typeof(v->v)));
            if (!js_hasprop(J, J->global, n->a->str)) return V_STR(js_istr(J, "undefined"));
        }
        return V_STR(js_istr(J, js_typeof(eval(J, n->a, e))));
    case OP_DELETE: {
        node *t = n->a;
        if (t->type == N_MEMBER || t->type == N_INDEX) {
            jsv o = eval(J, t->a, e);
            if (o.t != JS_OBJ) return V_BOOL(true);
            jsstr *k = t->type == N_MEMBER ? t->str : js_keystr(J, eval(J, t->b, e));
            jsobj *ob = o.u.o;
            int idx;
            if ((ob->kind == O_ARRAY || ob->kind == O_ARGS) && js_arrindex(k, &idx)) {
                if (idx < ob->len && !ob->frozen) ob->items[idx] = JSV_UNDEF;
                return V_BOOL(true);
            }
            return V_BOOL(js_delprop(J, ob, k));
        }
        if (t->type != N_IDENT) eval(J, t, e);
        return V_BOOL(t->type != N_IDENT);
    }
    }
    jsv v = eval(J, n->a, e);
    switch (n->op) {
    case OP_NOT: return V_BOOL(!js_truthy(v));
    case OP_NEG: return V_NUM(-(v.t == JS_NUM ? v.u.n : js_tonumber(J, v)));
    case OP_PLUS: return V_NUM(v.t == JS_NUM ? v.u.n : js_tonumber(J, v));
    case OP_BNOT: return V_NUM((double)~js_toint32(js_tonumber(J, v)));
    case OP_VOID: return JSV_UNDEF;
    }
    return JSV_UNDEF;
}

static jsv eval_yield_star(js *J, jsv src) {
    jsv it = js_iter_open(J, src), sent = JSV_UNDEF;
    jsstr *const method[] = {[GEN_NEXT] = J->s_next, [GEN_THROW] = J->s_throw, [GEN_RETURN] = J->s_return};
    int mode = GEN_NEXT;
    for (;;) {
        jsv f = js_getp(J, it, method[mode]);
        if (mode == GEN_RETURN && !IS_CALLABLE(f)) leave_generator(J, sent);
        if (mode == GEN_THROW && !IS_CALLABLE(f)) { js_iter_close(J, it); js_throwf(J, E_TYPE, "the iterator has no throw method"); }
        jsv r = js_callv(J, f, it, 1, &sent);
        if (r.t != JS_OBJ) js_throwf(J, E_TYPE, "the iterator result is not an object");
        jsv v = js_getp(J, r, J->s_value);
        if (js_truthy(js_getp(J, r, J->s_done))) {
            if (mode == GEN_RETURN) leave_generator(J, v);
            return v;
        }
        mode = yield_value(J, v, &sent);
    }
}

static jsv eval(js *J, node *n, env_t *e) {
    switch (n->type) {
    case N_NUM: return V_NUM(n->num);
    case N_STR: return V_STR(n->str);
    case N_TRUE: return V_BOOL(1);
    case N_FALSE: return V_BOOL(0);
    case N_NULL: return JSV_NULL;
    case N_IDENT: return lookup(J, e, n->str);
    case N_THIS: { env_t *t = this_env(e); return t ? t->thisv : V_OBJ(J->global); }
    case N_TEMPLATE: return eval_template(J, n, e);
    case N_REGEX: return js_regexp_make(J, n->str, n->b->str);
    case N_ARRAY: {
        jsobj *a = js_mkarray(J, 0);
        for (int i = 0; i < n->n; i++) {
            node *x = n->list[i];
            if (x->type == N_HOLE) js_array_push(J, a, JSV_UNDEF);
            else if (x->type == N_SPREAD) {
                jsv src = eval(J, x->a, e);
                if (src.t == JS_OBJ && src.u.o->kind == O_ARRAY && js_getp(J, src, J->sym_iterator).u.o == J->array_values) {
                    jsobj *s = src.u.o;
                    for (int k = 0; k < s->len; k++) js_array_push(J, a, s->items[k]);
                } else {
                    jsv it = js_iter_open(J, src), v;
                    while (js_iter_step(J, it, &v)) js_array_push(J, a, v);
                }
            } else js_array_push(J, a, eval(J, x, e));
        }
        return V_OBJ(a);
    }
    case N_OBJECT: return eval_object(J, n, e);
    case N_FUNC: {
        if (n->a && !(n->flag & FN_ARROW)) {
            env_t *ne = js_mkenv(J, e);
            jsobj *f = js_make_closure(J, n, ne);
            env_declare(J, ne, n->a->str, V_OBJ(f), 0);
            return V_OBJ(f);
        }
        return V_OBJ(js_make_closure(J, n, e));
    }
    case N_CLASS: return eval_class(J, n, e);
    case N_CALL: return eval_call(J, n, e);
    case N_NEW: {
        jsv ctor = eval(J, n->a, e);
        jsv buf[MAXSTACKARGS];
        jsobj *k2 = NULL;
        int argc;
        jsv *argv = eval_args(J, n->list, n->n, e, buf, &argc, &k2);
        jsobj *volatile keep = k2;
        if (!IS_CALLABLE(ctor)) { char b[120]; js_throwf(J, E_TYPE, "%s is not a constructor", node_desc(n->a, b, sizeof b)); }
        J->line = n->line;
        jsv r = js_construct(J, ctor, argc, argv, ctor);
        (void)keep;
        return r;
    }
    case N_MEMBER: {
        if (n->a->type == N_SUPER) return get_from(J, super_base(J, e), n->str, this_env(e)->thisv);
        jsv o = eval(J, n->a, e);
        if (J->short_chain) return JSV_UNDEF;
        if (IS_NULLISH(o)) {
            if (n->flag) { J->short_chain = true; return JSV_UNDEF; }
            js_throwf(J, E_TYPE, "cannot read properties of %s (reading '%s')", o.t == JS_NULL ? "null" : "undefined", n->str->s);
        }
        return js_getp(J, o, n->str);
    }
    case N_INDEX: {
        if (n->a->type == N_SUPER) return get_from(J, super_base(J, e), js_keystr(J, eval(J, n->b, e)), this_env(e)->thisv);
        jsv o = eval(J, n->a, e);
        if (J->short_chain) return JSV_UNDEF;
        if (n->flag && IS_NULLISH(o)) { J->short_chain = true; return JSV_UNDEF; }
        jsv k = eval(J, n->b, e);
        if (IS_NULLISH(o)) {
            jsstr *ks = js_tostring(J, k);
            js_throwf(J, E_TYPE, "cannot read properties of %s (reading '%s')", o.t == JS_NULL ? "null" : "undefined", ks->s);
        }
        return js_getv(J, o, k);
    }
    case N_OPTCHAIN: {
        J->short_chain = false;
        jsv v = eval(J, n->a, e);
        J->short_chain = false;
        return v;
    }
    case N_UNARY: return eval_unary(J, n, e);
    case N_UPDATE: return eval_update(J, n, e);
    case N_BINARY: {
        jsv a = eval(J, n->a, e);
        jsv b = eval(J, n->b, e);
        if (n->op == OP_ADD && a.t == JS_NUM && b.t == JS_NUM) return V_NUM(a.u.n + b.u.n);
        return binop(J, n->op, a, b);
    }
    case N_LOGICAL: {
        jsv a = eval(J, n->a, e);
        if (n->op == OP_AND) return js_truthy(a) ? eval(J, n->b, e) : a;
        if (n->op == OP_OR) return js_truthy(a) ? a : eval(J, n->b, e);
        return IS_NULLISH(a) ? eval(J, n->b, e) : a;
    }
    case N_ASSIGN: return eval_assign(J, n, e);
    case N_COND: return js_truthy(eval(J, n->a, e)) ? eval(J, n->b, e) : eval(J, n->c, e);
    case N_SEQ: {
        jsv v = JSV_UNDEF;
        for (int i = 0; i < n->n; i++) v = eval(J, n->list[i], e);
        return v;
    }
    case N_NEWTARGET: { env_t *t = this_env(e); return t ? t->newtarget : JSV_UNDEF; }
    case N_YIELD:
        if (n->flag) return eval_yield_star(J, eval(J, n->a, e));
        return do_yield(J, n->a ? eval(J, n->a, e) : JSV_UNDEF);
    case N_AWAIT: return js_await(J, eval(J, n->a, e));
    case N_TAGGED: {
        node *t = n->b;
        int parts = (t->n + 1) / 2;
        jsobj *strs = js_mkarray(J, parts), *raw = js_mkarray(J, parts);
        jsobj *volatile keep = strs;
        for (int i = 0; i < parts; i++) {
            strs->items[i] = V_STR(t->list[i * 2]->str);
            raw->items[i] = V_STR(t->list[i * 2]->a->str);
        }
        js_defprop(J, strs, js_istr(J, "raw"), V_OBJ(raw), P_HIDDEN);
        jsobj *args = js_mkarray(J, 0);
        js_array_push(J, args, V_OBJ(strs));
        jsobj *volatile keep2 = args;
        for (int i = 1; i < t->n; i += 2) js_array_push(J, args, eval(J, t->list[i], e));
        jsv thisv = JSV_UNDEF, fn;
        if (n->a->type == N_MEMBER) { thisv = eval(J, n->a->a, e); fn = js_getp(J, thisv, n->a->str); }
        else fn = eval(J, n->a, e);
        jsv r = js_callv(J, fn, thisv, args->len, args->items);
        (void)keep; (void)keep2;
        return r;
    }
    case N_SUPER: js_throwf(J, E_SYNTAX, "'super' keyword unexpected here");
    }
    js_throwf(J, E_SYNTAX, "this kind of expression is not supported (%d)", n->type);
}

#define LOOP_CTL(c, label)                                                                   \
    if (c == C_BREAK) { if (!J->label || J->label == label) { J->label = NULL; break; } return c; } \
    if (c == C_CONTINUE) { if (J->label && J->label != label) return c; J->label = NULL; }  \
    else if (c == C_RETURN) return c;

static int exec_list(js *J, node **list, int n, env_t *e) {
    for (int i = 0; i < n; i++) {
        int c = exec(J, list[i], e);
        if (c) return c;
    }
    return C_NONE;
}

static void collect_keys(js *J, jsobj *o, jsobj *out) {
    int first = 1;
    for (; o; o = o->proto) {
        int start = out->len;
        if (o->kind == O_ARRAY || o->kind == O_ARGS) for (int i = 0; i < o->len; i++) js_array_push(J, out, V_STR(js_keystr(J, V_NUM(i))));
        if (o->kind == O_BOXED && o->prim.t == JS_STR) { int ul = js_ulen(o->prim.u.s); for (int i = 0; i < ul; i++) js_array_push(J, out, V_STR(js_keystr(J, V_NUM(i)))); }
        for (int i = 0; i < o->nprops; i++) {
            prop_t *p = &o->props[i];
            if (p->k->sym) continue;
            if (p->flags & P_HIDDEN) continue;
            bool dup = false;
            if (!first) for (int k = 0; k < start; k++) if (out->items[k].u.s == p->k) { dup = true; break; }
            if (!dup) js_array_push(J, out, V_STR(p->k));
        }
        first = 0;
    }
}

static env_t *bind_iter(js *J, node *n, env_t *e, jsv v) {
    node *t = n->a;
    if (t->type == N_VAR) {
        node *pat = t->list[0]->a;
        if (t->op == V_VAR) { bind(J, pat, v, e, B_ASSIGN, false); return e; }
        env_t *ie = js_mkenv(J, e);
        bind(J, pat, v, ie, B_DECL, t->op == V_CONST);
        return ie;
    }
    bind(J, t, v, e, B_ASSIGN, false);
    return e;
}

static int exec_try(js *J, node *n, env_t *e) {
    volatile int ctl = C_NONE;
    volatile bool threw = false;
    volatile jsv exc = JSV_UNDEF;
    {
        jtry t;
        js_try_push(J, &t);
        if (!js_setjmp(&t.buf)) { ctl = exec(J, n->a, e); js_try_pop(J, &t); }
        else { js_try_pop(J, &t); threw = true; exc = J->exc; }
    }
    if (threw && J->ending) js_throwv(J, exc);
    bool is_ret = exc.t == JS_OBJ && exc.u.o == J->gen_return;
    if (threw && n->c && !is_ret) {
        threw = false;
        jsv ex = exc;
        if (n->d) {
            jtry t;
            js_try_push(J, &t);
            if (!js_setjmp(&t.buf)) {
                env_t *ce = js_mkenv(J, e);
                if (n->b) bind(J, n->b, ex, ce, B_DECL, false);
                ctl = exec(J, n->c, ce);
                js_try_pop(J, &t);
            } else { js_try_pop(J, &t); threw = true; exc = J->exc; }
        } else {
            env_t *ce = js_mkenv(J, e);
            if (n->b) bind(J, n->b, ex, ce, B_DECL, false);
            ctl = exec(J, n->c, ce);
        }
    }
    if (n->d) {
        jsv rv = J->retval;
        jsstr *lab = J->label;
        int c2 = exec(J, n->d, e);
        if (c2 != C_NONE) return c2;
        J->retval = rv;
        J->label = lab;
    }
    if (threw) js_throwv(J, exc);
    return ctl;
}

static int exec_for_of(js *J, node *n, env_t *e, jsstr *label) {
    jsv src = eval(J, n->b, e);
    int c;
    if (n->flag) {
        jsv am = IS_NULLISH(src) ? JSV_UNDEF : js_getp(J, src, J->sym_asyncIterator);
        if (IS_CALLABLE(am)) {
            jsv it = js_callv(J, am, src, 0, NULL);
            jsv next = js_getp(J, it, J->s_next);
            for (;;) {
                jsv r = js_await(J, js_callv(J, next, it, 0, NULL));
                if (js_truthy(js_getp(J, r, J->s_done))) break;
                env_t *ie = bind_iter(J, n, e, js_getp(J, r, J->s_value));
                c = exec(J, n->d, ie);
                LOOP_CTL(c, label)
            }
            return C_NONE;
        }
        jsv it = js_iter_open(J, src), v;
        while (js_iter_step(J, it, &v)) {
            env_t *ie = bind_iter(J, n, e, js_await(J, v));
            c = exec(J, n->d, ie);
            LOOP_CTL(c, label)
        }
        return C_NONE;
    }
    if (src.t == JS_OBJ && src.u.o->kind == O_ARRAY && js_getp(J, src, J->sym_iterator).u.o == J->array_values) {
        jsobj *a = src.u.o;
        for (int i = 0; i < a->len; i++) {
            env_t *ie = bind_iter(J, n, e, a->items[i]);
            c = exec(J, n->d, ie);
            tick(J);
            LOOP_CTL(c, label)
        }
        return C_NONE;
    }
    jsv it = js_iter_open(J, src), v;
    while (js_iter_step(J, it, &v)) {
        env_t *ie = bind_iter(J, n, e, v);
        c = exec(J, n->d, ie);
        tick(J);
        if (c == C_BREAK && (!J->label || J->label == label)) { J->label = NULL; js_iter_close(J, it); break; }
        if (c == C_BREAK || c == C_RETURN) { js_iter_close(J, it); return c; }
        if (c == C_CONTINUE) { if (J->label && J->label != label) { js_iter_close(J, it); return c; } J->label = NULL; }
    }
    return C_NONE;
}

static int exec_labeled(js *J, node *n, env_t *e, jsstr *label) {
    int c;
    switch (n->type) {
    case N_WHILE:
        while (js_truthy(eval(J, n->a, e))) {
            c = exec(J, n->d, e);
            tick(J);
            LOOP_CTL(c, label)
        }
        return C_NONE;
    case N_DOWHILE:
        do {
            c = exec(J, n->d, e);
            tick(J);
            LOOP_CTL(c, label)
        } while (js_truthy(eval(J, n->a, e)));
        return C_NONE;
    case N_FOR: {
        env_t *le = e;
        bool perit = n->sc && n->sc->nlex;
        if (perit) { le = js_mkenv(J, e); hoist(J, n->sc, le); }
        if (n->a) { if (n->a->type == N_VAR) exec(J, n->a, le); else eval(J, n->a, le); }
        if (perit) le = copy_env(J, le);
        for (;;) {
            if (n->b && !js_truthy(eval(J, n->b, le))) break;
            c = exec(J, n->d, le);
            tick(J);
            LOOP_CTL(c, label)
            if (perit) le = copy_env(J, le);
            if (n->c) eval(J, n->c, le);
        }
        return C_NONE;
    }
    case N_FORIN: {
        jsv o = eval(J, n->b, e);
        if (IS_NULLISH(o)) return C_NONE;
        jsobj *ob = js_toobject(J, o);
        jsobj *volatile keys = js_mkarray(J, 0);
        collect_keys(J, ob, keys);
        for (int i = 0; i < keys->len; i++) {
            jsv k = keys->items[i];
            if (i && !js_hasprop(J, ob, k.u.s)) continue;
            env_t *ie = bind_iter(J, n, e, k);
            c = exec(J, n->d, ie);
            tick(J);
            LOOP_CTL(c, label)
        }
        return C_NONE;
    }
    case N_FOROF: return exec_for_of(J, n, e, label);
    }
    return exec(J, n, e);
}

static int exec(js *J, node *n, env_t *e) {
    J->line = n->line;
    switch (n->type) {
    case N_EXPR: J->lastval = eval(J, n->a, e); return C_NONE;
    case N_VAR:
        for (int i = 0; i < n->n; i++) {
            node *d = n->list[i];
            if (n->op == V_VAR) {
                if (!d->b) continue;
                jsv v = eval(J, d->b, e);
                if (d->a->type == N_IDENT && anon_fn(d->b)) js_setname(J, v, d->a->str, NULL);
                bind(J, d->a, v, e, B_ASSIGN, false);
            } else {
                jsv v = d->b ? eval(J, d->b, e) : JSV_UNDEF;
                if (d->b && d->a->type == N_IDENT && anon_fn(d->b)) js_setname(J, v, d->a->str, NULL);
                bind(J, d->a, v, e, B_INIT, n->op == V_CONST);
            }
        }
        return C_NONE;
    case N_BLOCK: {
        env_t *be = e;
        if (n->sc && (n->sc->nlex || n->sc->nfuncs)) { be = js_mkenv(J, e); hoist(J, n->sc, be); }
        return exec_list(J, n->list, n->n, be);
    }
    case N_EMPTY: return C_NONE;
    case N_IF:
        if (js_truthy(eval(J, n->a, e))) return exec(J, n->b, e);
        if (n->c) return exec(J, n->c, e);
        return C_NONE;
    case N_WHILE: case N_DOWHILE: case N_FOR: case N_FORIN: case N_FOROF:
        return exec_labeled(J, n, e, NULL);
    case N_RETURN:
        J->retval = n->a ? eval(J, n->a, e) : JSV_UNDEF;
        return C_RETURN;
    case N_BREAK: J->label = n->str; return C_BREAK;
    case N_CONTINUE: J->label = n->str; return C_CONTINUE;
    case N_THROW: js_throwv(J, eval(J, n->a, e));
    case N_TRY: return exec_try(J, n, e);
    case N_SWITCH: {
        jsv d = eval(J, n->a, e);
        env_t *se = e;
        if (n->sc && (n->sc->nlex || n->sc->nfuncs)) { se = js_mkenv(J, e); hoist(J, n->sc, se); }
        int start = -1;
        for (int i = 0; i < n->n; i++) if (!n->list[i]->flag && js_strict_eq(d, eval(J, n->list[i]->a, se))) { start = i; break; }
        if (start < 0) for (int i = 0; i < n->n; i++) if (n->list[i]->flag) { start = i; break; }
        if (start < 0) return C_NONE;
        for (int i = start; i < n->n; i++) {
            int c = exec_list(J, n->list[i]->list, n->list[i]->n, se);
            if (c == C_BREAK && !J->label) return C_NONE;
            if (c) return c;
        }
        return C_NONE;
    }
    case N_LABEL: {
        int c = exec_labeled(J, n->a, e, n->str);
        if ((c == C_BREAK || c == C_CONTINUE) && J->label == n->str) { J->label = NULL; c = C_NONE; }
        return c;
    }
    case N_CLASS: {
        jsv c = eval_class(J, n, e);
        init_ident(J, e, n->a->str, c, false);
        return C_NONE;
    }
    }
    J->lastval = eval(J, n, e);
    return C_NONE;
}

jsv js_run_program(js *J, node *prog) {
    scope_t *sc = prog->sc;
    jsobj *g = J->global;
    for (int i = 0; i < sc->nvars; i++) if (!js_hasprop(J, g, sc->vars[i])) js_defprop(J, g, sc->vars[i], JSV_UNDEF, 0);
    for (int i = 0; i < sc->nlex; i++) env_declare(J, J->genv, sc->lex[i], JSV_UNDEF, 2 | (sc->lexc[i] ? 1 : 0));
    for (int i = 0; i < sc->nfuncs; i++) {
        node *fn = sc->funcs[i];
        js_setp(J, V_OBJ(g), fn->a->str, V_OBJ(js_make_closure(J, fn, J->genv)));
    }
    const char *sf = J->file;
    J->file = sc->file;
    J->lastval = JSV_UNDEF;
    exec_list(J, prog->list, prog->n, J->genv);
    J->file = sf;
    jsv r = J->lastval;
    J->lastval = JSV_UNDEF;
    return r;
}

jsv js_iter_open(js *J, jsv v) {
    if (IS_NULLISH(v)) js_throwf(J, E_TYPE, "%s is not iterable", v.t == JS_NULL ? "null" : "undefined");
    jsv m = js_getp(J, v, J->sym_iterator);
    if (!IS_CALLABLE(m)) js_throwf(J, E_TYPE, "%s is not iterable", v.t == JS_OBJ ? "object" : js_typeof(v));
    jsv it = js_callv(J, m, v, 0, NULL);
    if (it.t != JS_OBJ) js_throwf(J, E_TYPE, "the iterator is not an object");
    return it;
}
bool js_iter_step(js *J, jsv it, jsv *out) {
    jsobj *o = it.u.o;
    if (o->kind == O_GEN && !((gen_t *)o->ext)->is_async) {
        prop_t *p = js_findprop(o, J->s_next);
        if (p && p->v.t == JS_OBJ && p->v.u.o->kind == O_NATIVE && p->v.u.o->data.t == JS_NUM && p->v.u.o->data.u.n == 7001) {
            bool done;
            js_gen_resume(J, o, 0, JSV_UNDEF, out, &done);
            return !done;
        }
    }
    jsv next = js_getp(J, it, J->s_next);
    jsv r = js_callv(J, next, it, 0, NULL);
    if (r.t != JS_OBJ) js_throwf(J, E_TYPE, "the iterator result is not an object");
    if (js_truthy(js_getp(J, r, J->s_done))) return false;
    *out = js_getp(J, r, J->s_value);
    return true;
}
void js_iter_close(js *J, jsv it) {
    if (it.t != JS_OBJ) return;
    jsv r = js_getp(J, it, J->s_return);
    if (IS_CALLABLE(r)) js_callv(J, r, it, 0, NULL);
}
jsv js_collect(js *J, jsv v) {
    jsobj *a = js_mkarray(J, 0);
    jsobj *volatile keep = a;
    if (v.t == JS_OBJ && v.u.o->kind == O_ARRAY && js_getp(J, v, J->sym_iterator).u.o == J->array_values) {
        jsobj *s = v.u.o;
        for (int i = 0; i < s->len; i++) js_array_push(J, a, s->items[i]);
    } else {
        jsv it = js_iter_open(J, v), x;
        while (js_iter_step(J, it, &x)) js_array_push(J, a, x);
    }
    (void)keep;
    return V_OBJ(a);
}

jsv js_promise_new(js *J) {
    jsobj *p = js_mkobj(J, O_PROMISE, J->PromiseProto);
    p->ext = js_alloc(J, sizeof(promise_t));
    return V_OBJ(p);
}

void js_promise_settle(js *J, jsobj *p, int state, jsv v) {
    promise_t *P = p->ext;
    if (P->state != PR_PENDING) return;
    P->state = state;
    P->value = v;
    P->locked = true;
    for (int i = 0; i < P->nr; i++) {
        reaction_t *r = &P->r[i];
        if (r->kind == 1) js_enqueue(J, JOB_AWAIT, state, JSV_UNDEF, JSV_UNDEF, JSV_UNDEF, v, r->res);
        else js_enqueue(J, JOB_REACT, state, r->on_ok, r->on_err, r->res, v, JSV_UNDEF);
    }
    js_dealloc(P->r);
    P->r = NULL;
    P->nr = P->cr = 0;
    if (state == PR_ERR && !P->handled) {
        if (J->nunhandled == J->cunhandled) { J->unhandled = js_sysgrow(J, J->unhandled, (J->cunhandled * 2 + 8) * sizeof(jsobj *)); J->cunhandled = J->cunhandled * 2 + 8; }
        J->unhandled[J->nunhandled++] = p;
    }
}

static void add_reaction(js *J, jsobj *p, jsv ok, jsv err, jsv res) {
    promise_t *P = p->ext;
    P->handled = true;
    if (P->state != PR_PENDING) { js_enqueue(J, JOB_REACT, P->state, ok, err, res, P->value, JSV_UNDEF); return; }
    if (P->nr == P->cr) { P->cr = P->cr * 2 + 2; P->r = js_realloc(J, P->r, P->cr * sizeof(reaction_t)); }
    reaction_t *r = &P->r[P->nr++];
    memset(r, 0, sizeof *r);
    r->on_ok = ok;
    r->on_err = err;
    r->res = res;
}

jsv js_promise_resolve_fn(js *J, jsv thisv, int argc, jsv *argv);
jsv js_promise_reject_fn(js *J, jsv thisv, int argc, jsv *argv);

static bool is_plain_promise(js *J, jsv v) {
    if (v.t != JS_OBJ || v.u.o->kind != O_PROMISE) return false;
    prop_t *p = js_findprop(v.u.o, J->s_then);
    return p && p->v.t == JS_OBJ && p->v.u.o->kind == O_NATIVE && p->v.u.o->data.t == JS_NUM && p->v.u.o->data.u.n == 7002;
}

void js_promise_resolve_with(js *J, jsobj *p, jsv x) {
    if (x.t == JS_OBJ && x.u.o == p) { js_promise_settle(J, p, PR_ERR, js_mkerror(J, E_TYPE, "a promise cannot resolve to itself")); return; }
    if (x.t == JS_OBJ) {
        if (is_plain_promise(J, x)) { add_reaction(J, x.u.o, JSV_UNDEF, JSV_UNDEF, V_OBJ(p)); ((promise_t *)p->ext)->locked = true; return; }
        jsv then;
        jtry tr;
        js_try_push(J, &tr);
        if (!js_setjmp(&tr.buf)) { then = js_getp(J, x, J->s_then); js_try_pop(J, &tr); }
        else { js_try_pop(J, &tr); js_promise_settle(J, p, PR_ERR, J->exc); return; }
        if (IS_CALLABLE(then)) { ((promise_t *)p->ext)->locked = true; js_enqueue(J, JOB_THENABLE, 0, then, x, V_OBJ(p), JSV_UNDEF, JSV_UNDEF); return; }
    }
    js_promise_settle(J, p, PR_OK, x);
}

jsv js_promise_then(js *J, jsobj *p, jsv ok, jsv err) {
    jsv d = js_promise_new(J);
    add_reaction(J, p, IS_CALLABLE(ok) ? ok : JSV_UNDEF, IS_CALLABLE(err) ? err : JSV_UNDEF, d);
    return d;
}

jsv js_promise_resolve(js *J, jsv v) {
    if (is_plain_promise(J, v)) return v;
    jsv p = js_promise_new(J);
    js_promise_resolve_with(J, p.u.o, v);
    return p;
}

static jsv resolver(js *J, int argc, jsv *argv, bool reject) {
    jsv pv = J->callee_data;
    if (pv.t != JS_OBJ || pv.u.o->kind != O_PROMISE) return JSV_UNDEF;
    promise_t *P = pv.u.o->ext;
    if (P->locked || P->state != PR_PENDING) return JSV_UNDEF;
    jsv x = ARG(argc, argv, 0);
    if (reject) js_promise_settle(J, pv.u.o, PR_ERR, x);
    else js_promise_resolve_with(J, pv.u.o, x);
    return JSV_UNDEF;
}
jsv js_promise_resolve_fn(js *J, jsv thisv, int argc, jsv *argv) { (void)thisv; return resolver(J, argc, argv, false); }
jsv js_promise_reject_fn(js *J, jsv thisv, int argc, jsv *argv) { (void)thisv; return resolver(J, argc, argv, true); }

void js_run_job(js *J, job_t *j) {
    switch (j->kind) {
    case JOB_AWAIT:
        resume_async(J, j->v[4].u.o, j->state, j->v[3]);
        return;
    case JOB_CALL:
        js_callv(J, j->v[0], JSV_UNDEF, 0, NULL);
        return;
    case JOB_THENABLE: {
        jsobj *p = j->v[2].u.o;
        jsv res = js_mkfn(J, "resolve", js_promise_resolve_fn, 1), rej = js_mkfn(J, "reject", js_promise_reject_fn, 1);
        res.u.o->data = j->v[2];
        rej.u.o->data = j->v[2];
        ((promise_t *)p->ext)->locked = false;
        jsv args[2] = {res, rej};
        jtry tr;
        js_try_push(J, &tr);
        if (!js_setjmp(&tr.buf)) { js_callv(J, j->v[0], j->v[1], 2, args); js_try_pop(J, &tr); }
        else { js_try_pop(J, &tr); promise_t *P = p->ext; if (P->state == PR_PENDING) js_promise_settle(J, p, PR_ERR, J->exc); }
        return;
    }
    case JOB_REACT: {
        jsv handler = j->state == PR_OK ? j->v[0] : j->v[1];
        jsv d = j->v[2], val = j->v[3];
        if (!IS_CALLABLE(handler)) {
            if (d.t == JS_OBJ) {
                if (j->state == PR_OK) js_promise_resolve_with(J, d.u.o, val);
                else js_promise_settle(J, d.u.o, PR_ERR, val);
            }
            return;
        }
        jtry tr;
        js_try_push(J, &tr);
        if (!js_setjmp(&tr.buf)) {
            jsv r = js_callv(J, handler, JSV_UNDEF, 1, &val);
            js_try_pop(J, &tr);
            if (d.t == JS_OBJ) js_promise_resolve_with(J, d.u.o, r);
        } else {
            js_try_pop(J, &tr);
            if (d.t == JS_OBJ) js_promise_settle(J, d.u.o, PR_ERR, J->exc);
            else js_throwv(J, J->exc);
        }
        return;
    }
    }
}
