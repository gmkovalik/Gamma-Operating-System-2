#pragma once
#ifdef JS_HOST
#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>
typedef uint8_t u8; typedef uint16_t u16; typedef uint32_t u32; typedef uint64_t u64;
typedef int32_t i32; typedef int64_t i64; typedef size_t usize; typedef uintptr_t uptr;
#else
#include "gamma.h"
#endif

typedef struct js js;
typedef struct jsstr jsstr;
typedef struct jsobj jsobj;
enum { JS_UNDEF, JS_NULL, JS_BOOL, JS_NUM, JS_STR, JS_SYM, JS_OBJ };
typedef struct { u8 t; union { double n; int b; jsstr *s; jsobj *o; } u; } jsv;

typedef jsv (*js_native)(js *J, jsv thisv, int argc, jsv *argv);

typedef struct js_class {
    const char *name;
    bool (*get)(js *J, jsv self, void *ptr, const char *key, jsv *out);
    bool (*set)(js *J, jsv self, void *ptr, const char *key, jsv v);
    void (*mark)(js *J, void *ptr);
    void (*finalize)(void *ptr);
} js_class;

typedef struct js_host {
    void *u;
    void (*print)(void *u, int level, const char *text);
    double (*now)(void *u);
    void (*mark_roots)(js *J, void *u);
    bool (*missing)(js *J, void *u, const char *name, jsv *out);
    void *stack_base;
    usize mem_limit;
    bool one_chance;
} js_host;

js *js_new(js_host *h);
void js_free(js *J);
int js_eval(js *J, const char *src, const char *name);
int js_eval_value(js *J, const char *src, const char *name, jsv *out);
int js_do(js *J, void (*fn)(js *J, void *ctx), void *ctx);
int js_room(js *J);
void js_run_jobs(js *J);
double js_make_time(double y, double mo, double d, double h, double mi, double s, double ms);
double js_next_timer(js *J);
void js_gc(js *J);
const char *js_last_error(js *J);
void *js_user(js *J);

jsv js_undef(void);
jsv js_null(void);
jsv js_bool(bool b);
jsv js_num(double n);
jsv js_str(js *J, const char *s);
jsv js_strn(js *J, const char *s, int n);
jsv js_newobject(js *J);
jsv js_newarray(js *J);
jsv js_func(js *J, const char *name, js_native f, int nargs);
jsv js_newhost(js *J, const js_class *cls, void *ptr, jsv proto);
void *js_hostptr(jsv v, const js_class *cls);
bool js_isobj(jsv v);
bool js_isstr(jsv v);
bool js_truthy(jsv v);
double js_tonum(js *J, jsv v);
const char *js_tostr(js *J, jsv v);
jsv js_get(js *J, jsv obj, const char *key);
void js_set(js *J, jsv obj, const char *key, jsv v);
jsv js_index(js *J, jsv arr, int i);
int js_length(js *J, jsv arr);
void js_push(js *J, jsv arr, jsv v);
jsv js_global(js *J);
int js_call(js *J, jsv fn, jsv thisv, int argc, jsv *argv, jsv *out);
void js_mark(js *J, jsv v);
jsv js_throw_error(js *J, const char *type, const char *msg);
