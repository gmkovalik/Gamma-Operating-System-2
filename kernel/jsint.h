#pragma once
#include "js.h"

#ifdef JS_HOST
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include <stdarg.h>
#define jmalloc malloc
#define jfatal(msg) (fputs(msg, stderr), abort())
#define jfree free
#define jrealloc realloc
#define jsnprintf snprintf
#define jvsnprintf vsnprintf
typedef va_list jva_list;
#define jva_start va_start
#define jva_end va_end
#define memory_spare(n) ((void)(n), true)
#else
#define jmalloc kmalloc_try
#define jfatal panic
#define jfree kfree
#define jrealloc krealloc_try
#define jsnprintf snprintf
#define jvsnprintf vsnprintf
typedef __builtin_va_list jva_list;
#define jva_start __builtin_va_start
#define jva_end __builtin_va_end
#endif

#if defined(__aarch64__)
typedef struct { u64 r[21]; } jsjmp_t;
#elif defined(__x86_64__)
typedef struct { u64 r[10]; u8 x[160]; } jsjmp_t;
#else
typedef struct { u32 r[6]; } jsjmp_t;
#endif
int js_setjmp(jsjmp_t *b) __attribute__((returns_twice));
void js_longjmp(jsjmp_t *b, int v) __attribute__((noreturn));

enum { G_STR = 1, G_OBJ, G_ENV };
typedef struct gch { struct gch *next; u8 kind, mark; u16 pad; u32 size; } gch;

struct jsstr {
    gch h;
    int len;
    int ulen;
    u32 hash;
    u8 interned, pinned, sym, ascii;
    int cu, cb;
    char s[];
};

enum { O_PLAIN, O_ARRAY, O_FUNC, O_NATIVE, O_BOUND, O_ERROR, O_DATE, O_REGEXP, O_HOST, O_PROMISE, O_BOXED,
       O_ARGS, O_MAP, O_SET, O_GEN, O_ITER };
#define P_ACCESSOR 1
#define P_HIDDEN 2
#define P_RO 4
typedef struct { jsstr *k; jsv v; jsv set; u8 flags; } prop_t;

struct node;
struct env;
typedef struct rx rx_t;
typedef struct co co_t;

typedef struct { jsv k, v; bool dead; } mapent_t;
typedef struct { mapent_t *e; int n, cap, live; int *idx; int icap; } map_t;

typedef struct { jsv on_ok, on_err, res, rej; co_t *co; int kind; } reaction_t;
typedef struct { int state; jsv value; reaction_t *r; int nr, cr; bool handled, locked; } promise_t;
enum { PR_PENDING, PR_OK, PR_ERR };

typedef struct {
    co_t *co;
    int state;
    jsv fn, thisv, *args; int nargs;
    jsv xfer; int mode;
    bool is_async;
    jsv promise, resolve, reject;
} gen_t;

typedef struct { int kind; jsv target; int pos; int map_pos; } iter_t;

struct jsobj {
    gch h;
    u8 kind, frozen, noext, sealed;
    jsobj *proto;
    prop_t *props; int nprops, cap;
    int *idx; int icap;

    jsv *items; int len, icap2;

    struct node *fn; struct env *scope; jsobj *home;
    js_native native; int nargs; jsv data;
    jsv bfn, bthis; jsv *bargs; int nbargs;
    struct node *classdef; struct env *cenv;

    double num; jsv prim;
    rx_t *rx;
    const js_class *cls; void *ptr;
    void *ext;
};

typedef struct { jsstr *k; jsv v; u8 flags; } var_t;
typedef struct env {
    gch h;
    struct env *parent;
    var_t *vars; int n, cap;
    u8 is_func, has_this;
    jsv thisv, newtarget;
    jsobj *func, *home;
    jsobj *with;
} env_t;

enum {
    N_NUM = 1, N_STR, N_TEMPLATE, N_REGEX, N_IDENT, N_THIS, N_SUPER, N_ARRAY, N_OBJECT, N_FUNC, N_CLASS, N_CALL, N_NEW,
    N_MEMBER, N_INDEX, N_UNARY, N_UPDATE, N_BINARY, N_LOGICAL, N_ASSIGN, N_COND, N_SEQ, N_SPREAD, N_HOLE,
    N_ARRPAT, N_OBJPAT, N_DEFAULT, N_REST, N_PROP, N_TRUE, N_FALSE, N_NULL, N_NEWTARGET, N_YIELD, N_AWAIT, N_OPTCHAIN,
    N_TAGGED,
    N_VAR, N_DECLR, N_BLOCK, N_EXPR, N_IF, N_FOR, N_FORIN, N_FOROF, N_WHILE, N_DOWHILE, N_RETURN, N_BREAK, N_CONTINUE,
    N_THROW, N_TRY, N_SWITCH, N_CASE, N_EMPTY, N_LABEL, N_PROGRAM, N_DEBUGGER
};

#define FN_ARROW 1
#define FN_ASYNC 2
#define FN_GEN 4
#define FN_EXPRBODY 8
#define FN_ARGS 16
#define FN_METHOD 32
#define FN_CTOR 64
#define FN_DERIVED 128

enum { PK_INIT, PK_GET, PK_SET, PK_SPREAD, PK_METHOD, PK_FIELD };

typedef struct scope {
    jsstr **lex; u8 *lexc; int nlex;
    struct node **funcs; int nfuncs;
    jsstr **vars; int nvars;
    const char *src; int srclen;
    const char *file;
    struct node *fields;
} scope_t;

typedef struct node {
    u8 type, op, flag, flag2;
    int line;
    struct node *a, *b, *c, *d;
    struct node **list; int n;
    union { double num; scope_t *sc; };
    jsstr *str;
} node;

enum {
    OP_ADD = 1, OP_SUB, OP_MUL, OP_DIV, OP_MOD, OP_EXP, OP_SHL, OP_SHR, OP_USHR, OP_BAND, OP_BOR, OP_BXOR,
    OP_EQ, OP_NE, OP_SEQ, OP_SNE, OP_LT, OP_GT, OP_LE, OP_GE, OP_INSTANCEOF, OP_IN, OP_AND, OP_OR, OP_NULLISH,
    OP_NOT, OP_BNOT, OP_NEG, OP_PLUS, OP_TYPEOF, OP_VOID, OP_DELETE, OP_INC, OP_DEC, OP_ASSIGN
};
enum { V_VAR = 1, V_LET, V_CONST };

struct co {
    void *sp;
    u8 *lo, *hi;
    co_t *caller;
    void (*fn)(void *);
    void *arg;
    bool done, started;
    void *tryp;
    js *J;
    co_t *next;
    jsobj *owner;
    bool scanned;
};

typedef struct jtry { jsjmp_t buf; struct jtry *prev; int depth; } jtry;

typedef struct arena { struct arena *next; usize used, cap; char data[]; } arena_t;
typedef struct { jsv fn; jsv args; double at, every; int id; jsstr *code; } jtimer_t;
typedef struct { int kind, state; jsv v[5]; } job_t;
enum { JOB_REACT = 1, JOB_THENABLE, JOB_CALL, JOB_AWAIT };

enum { C_NONE, C_BREAK, C_CONTINUE, C_RETURN };

struct js {
    js_host host;
    gch *heap;
    usize allocated, threshold, limit;
    jsstr **intern; int nintern, capintern, tombstones;
    arena_t *arenas;
    env_t *genv;
    jsobj *global;
    jsobj *ObjectProto, *FunctionProto, *ArrayProto, *StringProto, *NumberProto, *BooleanProto, *SymbolProto,
        *ErrorProto, *RegExpProto, *DateProto, *PromiseProto, *IteratorProto, *MapProto, *SetProto, *GenProto,
        *ArrayIterProto;
    jsobj *Promise, *Array, *Object;
    jsobj *errctor[8];
    jtry *tryp;
    jsv exc;
    jsv retval;
    jsstr *label;
    int depth;
    bool short_chain;
    jtimer_t *timers; int ntimers, ctimers, timer_id;
    job_t *jobs; int njobs, cjobs, jobhead;
    co_t *main, *cos;
    jsv newtarget;
    jsobj *array_values, *gen_return;
    jsobj **unhandled; int nunhandled, cunhandled;
    jsv lastval;
    double deadline;
    int entry;
    bool in_timers;
    void *freel[64];
    u8 **chunks; int nchunks, cchunks;
    void **regions; int nregions, cregions;
    u8 *carve; int carve_left;
    struct large *large;
    usize in_use, next_gc;
    u32 symcount;
    jsv callee_data;
    char err[400];
    volatile bool ending, overran;
    u32 steps;
    const char *file; int line;
    int gc_lock;

    jsstr *s_length, *s_prototype, *s_constructor, *s_name, *s_message, *s_arguments, *s_toString,
        *s_valueOf, *s_value, *s_done, *s_next, *s_get, *s_set, *s_then, *s_stack, *s_lastIndex,
        *s_index, *s_input, *s_callee, *s_empty, *s_writable, *s_enumerable, *s_configurable, *s_toJSON,
        *s_groups, *s_return, *s_throw, *s_default, *s_cause, *s_errors, *s_status, *s_reason;
    jsstr *sym_iterator, *sym_asyncIterator, *sym_hasInstance, *sym_toPrimitive, *sym_toStringTag, *sym_species;
};

enum { E_ERROR, E_TYPE, E_RANGE, E_SYNTAX, E_REFERENCE, E_EVAL, E_URI, E_AGGREGATE };

enum { RX_NO_MATCH = -1, RX_TOO_COMPLEX = -2 };
void *js_sysgrow(js *J, void *p, usize n);
void *js_alloc(js *J, usize n);
void js_dealloc(void *p);
void *js_realloc(js *J, void *p, usize n);
jsv js_newtarget_proto(js *J, jsobj *dflt, jsobj **proto);
jsv js_run_program(js *J, node *prog);
jsobj *js_make_closure(js *J, node *fn, env_t *scope);
extern u8 *js_stack_lo;
jsstr *js_intern(js *J, const char *s, int n);
jsstr *js_intern_pin(js *J, const char *s, int n);
jsstr *js_istr(js *J, const char *s);
jsstr *js_mkstr(js *J, const char *s, int n);
jsstr *js_concat(js *J, jsstr *a, jsstr *b);
jsobj *js_mkobj(js *J, int kind, jsobj *proto);
jsobj *js_mkarray(js *J, int n);
env_t *js_mkenv(js *J, env_t *parent);
void js_array_push(js *J, jsobj *a, jsv v);
void js_array_setlen(js *J, jsobj *a, int n);
prop_t *js_ownprop(jsobj *o, jsstr *k);
prop_t *js_findprop(jsobj *o, jsstr *k);
void js_defprop(js *J, jsobj *o, jsstr *k, jsv v, u8 flags);
void js_defaccessor(js *J, jsobj *o, jsstr *k, jsv get, jsv set, u8 flags);
bool js_delprop(js *J, jsobj *o, jsstr *k);
jsv js_getp(js *J, jsv o, jsstr *k);
void js_setp(js *J, jsv o, jsstr *k, jsv v);
jsv js_getv(js *J, jsv o, jsv key);
void js_setv(js *J, jsv o, jsv key, jsv v);
bool js_hasprop(js *J, jsobj *o, jsstr *k);
jsstr *js_keystr(js *J, jsv key);
bool js_arrindex(jsstr *k, int *out);
jsv js_callv(js *J, jsv fn, jsv thisv, int argc, jsv *argv);
jsv js_construct(js *J, jsv fn, int argc, jsv *argv, jsv newtarget);
void js_throwv(js *J, jsv v) __attribute__((noreturn));
void js_throwf(js *J, int etype, const char *fmt, ...) __attribute__((noreturn));
jsv js_mkerror(js *J, int etype, const char *msg);
jsstr *js_tostring(js *J, jsv v);
double js_tonumber(js *J, jsv v);
jsv js_toprimitive(js *J, jsv v, int hint);
jsobj *js_toobject(js *J, jsv v);
bool js_strict_eq(jsv a, jsv b);
bool js_loose_eq(js *J, jsv a, jsv b);
bool js_samevalue(jsv a, jsv b, bool zero);
const char *js_typeof(jsv v);
bool js_instanceof(js *J, jsv v, jsv ctor);
jsv js_mkfn(js *J, const char *name, js_native f, int nargs);
jsobj *js_method(js *J, jsobj *o, const char *name, js_native f, int nargs);
void js_getter(js *J, jsobj *o, const char *name, js_native f);
jsv js_iter_open(js *J, jsv iterable);
bool js_iter_step(js *J, jsv it, jsv *out);
void js_iter_close(js *J, jsv it);
jsv js_collect(js *J, jsv iterable);
void js_enqueue(js *J, int kind, int state, jsv v0, jsv v1, jsv v2, jsv v3, jsv v4);
void js_try_push(js *J, jtry *t);
void js_try_pop(js *J, jtry *t);
void js_stackcheck(js *J);
jsv js_fnname(js *J, jsobj *f);
void js_setname(js *J, jsv f, jsstr *name, const char *prefix);
int js_ulen(jsstr *s);
int js_uoff(jsstr *s, int ui);
int js_uidx(jsstr *s, int boff);
u32 js_uat(jsstr *s, int ui);
jsstr *js_usub(js *J, jsstr *s, int ua, int ub);
int js_utf8(u32 cp, char *out);
u32 js_utf8_dec(const char *s, int len, int *used);
typedef struct { char *s; int n, cap; js *J; } sbuf;
void sb_put(sbuf *b, const char *s, int n);
void sb_puts(sbuf *b, const char *s);
void sb_putc(sbuf *b, char c);
jsstr *sb_done(sbuf *b);
void sb_free(sbuf *b);
co_t *co_new(js *J, usize stack, void (*fn)(void *), void *arg);
void co_resume(co_t *c);
void co_yield(void);
void co_free(co_t *c);
extern co_t *co_cur;
enum { GEN_NEXT, GEN_THROW, GEN_RETURN };
void js_gen_resume(js *J, jsobj *g, int mode, jsv v, jsv *out, bool *done);
jsv js_promise_new(js *J);
void js_promise_settle(js *J, jsobj *p, int state, jsv v);
void js_promise_resolve_with(js *J, jsobj *p, jsv v);
jsv js_promise_then(js *J, jsobj *p, jsv ok, jsv err);
jsv js_promise_resolve(js *J, jsv v);
jsv js_await(js *J, jsv v);
#define JSV_UNDEF ((jsv){JS_UNDEF, {0}})
#define JSV_NULL ((jsv){JS_NULL, {0}})
static inline jsv V_NUM(double n) { jsv v; v.t = JS_NUM; v.u.n = n; return v; }
static inline jsv V_BOOL(int b) { jsv v; v.t = JS_BOOL; v.u.b = b != 0; return v; }
static inline jsv V_STR(jsstr *s) { jsv v; v.t = s->sym ? JS_SYM : JS_STR; v.u.s = s; return v; }
static inline jsv V_OBJ(jsobj *o) { jsv v; v.t = JS_OBJ; v.u.o = o; return v; }
static inline bool IS_OBJ(jsv v) { return v.t == JS_OBJ; }
static inline bool IS_CALLABLE(jsv v) { return v.t == JS_OBJ && (v.u.o->kind == O_FUNC || v.u.o->kind == O_NATIVE || v.u.o->kind == O_BOUND); }
static inline bool IS_NULLISH(jsv v) { return v.t <= JS_NULL; }
static inline jsv ARG(int argc, jsv *argv, int i) { return i < argc ? argv[i] : JSV_UNDEF; }

node *js_parse(js *J, const char *src, int len, const char *file, bool as_function_body, char *err, int errn);
void *js_arena(js *J, usize n);

double js_strtod(const char *s, int n, int *used);
double js_parse_number(const char *s, int n);
int js_numfmt(double d, char *out);
int js_numfmt_radix(double d, int radix, char *out);
int js_fixed(double d, int digits, char *out);
int js_exponential(double d, int digits, char *out);
int js_precision(double d, int p, char *out);
double jm_floor(double x);
double jm_ceil(double x);
double jm_trunc(double x);
double jm_fmod(double x, double y);
double jm_pow(double x, double y);
double jm_sqrt(double x);
double jm_exp(double x);
double jm_log(double x);
double jm_sin(double x);
double jm_cos(double x);
double jm_tan(double x);
double jm_atan(double x);
double jm_atan2(double y, double x);
bool jm_isnan(double x);
bool jm_isinf(double x);
i32 js_toint32(double d);
u32 js_touint32(double d);
double js_tointeger(double d);
extern const double JS_NAN, JS_INF;
void js_init_math(js *J);
void js_init_date(js *J);
void js_init_number(js *J);

rx_t *rx_compile(js *J, const char *src, int n, const char *flags, char *err, int errn);
int rx_exec(rx_t *r, const char *s, int len, int start, int *caps);
void rx_free(rx_t *r);
jsv js_regexp_make(js *J, jsstr *src, jsstr *flags);
void js_init_regexp(js *J);
jsv js_str_replace(js *J, jsstr *s, jsv pat, jsv rep, bool all);
jsv js_str_split(js *J, jsstr *s, jsv sep, u32 limit);
jsv js_str_match(js *J, jsstr *s, jsv pat, bool all);
jsv js_str_search(js *J, jsstr *s, jsv pat);

#define NATIVE(name) static jsv name(js *J, jsv t, int argc, jsv *argv)

double js_lengthof(js *J, jsv o);
jsv js_getindex(js *J, jsv o, double i);
double js_relindex(js *J, jsv v, double len, double dflt);
void js_init_array(js *J);
void js_init_string(js *J);

void js_init_lib(js *J);
jsstr *js_fn_source(js *J, jsobj *f);
jsv js_iter_result(js *J, jsv v, bool done);
jsv js_make_iter(js *J, int kind, jsv target);
jsobj *js_ownkeys(js *J, jsobj *o, int want);
jsv js_make_ctor(js *J, const char *name, js_native f, int nargs, jsobj *proto);
enum { KEYS_HIDDEN = 1, KEYS_STRINGS = 2, KEYS_SYMBOLS = 4 };
enum { IT_KEYS, IT_VALUES, IT_ENTRIES, IT_MAP_KEYS, IT_MAP_VALUES, IT_MAP_ENTRIES, IT_STRING = 8 };
typedef struct { const char *name; js_native fn; int nargs; } method_t;
void js_methods(js *J, jsobj *o, const method_t *list);

void js_init_json(js *J);
jsv js_json_stringify(js *J, jsv v, jsv replacer, jsv indent);
jsv js_json_parse_str(js *J, jsstr *s, jsv reviver);

void js_init_collections(js *J);
void js_map_mark(js *J, map_t *m);
void js_map_free(map_t *m);

void js_init_promise(js *J);
jsv js_promise_resolve_fn(js *J, jsv thisv, int argc, jsv *argv);
jsv js_promise_reject_fn(js *J, jsv thisv, int argc, jsv *argv);

void js_init_console(js *J);
void js_init_uri(js *J);
