#include "jsint.h"

#define SCRIPT_MEMORY (64u << 20)

typedef struct { js_write_fn write; void *ctx; } console_t;

static void console_line(void *u, int level, const char *text) {
    console_t *c = u;
    c->write(c->ctx, text, level > 0);
}

static double wall_clock(void *u) {
    (void)u;
    static double started;
    if (!started) {
        datetime_t d;
        rtc_read(&d);
        started = js_make_time(d.year, d.month - 1, d.day, d.hour, d.min, d.sec, 0) - (double)now_ms();
    }
    return started + (double)now_ms();
}

bool js_run_script(const char *src, const char *name, bool show_value, js_write_fn write, void *ctx, const bool *cancel) {
    console_t console = {write, ctx};
    u64 spare = (heap_total() - heap_used()) / 2;
    js_host host = {.u = &console, .print = console_line, .now = wall_clock, .stack_base = __builtin_frame_address(0),
                    .mem_limit = spare < SCRIPT_MEMORY ? (usize)spare : SCRIPT_MEMORY};
    js *J = js_new(&host);
    if (!J) { write(ctx, "not enough memory to run JavaScript", true); return false; }

    jsv value = js_undef();
    bool ok = js_eval_value(J, src, name, &value) == 0;
    if (ok && show_value && value.t != JS_UNDEF) js_call(J, js_get(J, js_get(J, js_global(J), "console"), "log"), js_undef(), 1, &value, NULL);
    while (!*cancel && js_next_timer(J) >= 0) {
        wm_pump(true);
        js_run_jobs(J);
    }
    js_free(J);
    return ok;
}
