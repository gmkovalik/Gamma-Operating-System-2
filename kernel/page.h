#pragma once
#include "web.h"

#define PAGE_TITLE 96

typedef struct js js;
typedef struct page page_t;

typedef struct {
    char *url, *type, *body, *headers;
    const char *method;
    int len;
    bool replace, new_window;
} trip_t;

typedef struct {
    void (*go)(window_t *w, const trip_t *t);
    void (*moved)(window_t *w, const char *state, bool replace);
    void (*back)(window_t *w, int steps);
    void (*scroll)(window_t *w, int y);
    void (*tell)(window_t *w, const char *text);
    void (*status)(window_t *w, const char *text);
    void (*draw)(window_t *w);
    int (*entries)(window_t *w);
    const char *(*state)(window_t *w);
} page_calls_t;

typedef struct job { struct job *next; int id; trip_t trip; } job_t;
typedef struct text_file { struct text_file *next; char *url, *text; } text_file_t;
typedef struct script { struct script *next; dnode_t *node; } script_t;

struct page {
    document_t *doc;
    js *J;
    void *native;
    const page_calls_t *calls;
    window_t *w;
    int scroll;
    bool cancel, parsing, loaded, waiting_sheets;
    parser_t parser;
    dnode_t *script;
    text_file_t *files;
    script_t *late, *written;
    job_t *jobs, **last_job;
    u32 sheets_sum;
    int swept;
};

page_t *page_new(const page_calls_t *calls, window_t *w, int view_w, int view_h);
void page_free(page_t *p);
void page_show(page_t *p, const char *url, const char *html, int len);
void page_work(page_t *p);
void page_resize(page_t *p, int w, int h);
void page_title(page_t *p, char *out, int n);
void page_styles(page_t *p, bool may_load);
void page_layout(page_t *p);
void page_scrolled(page_t *p);
void page_queue(page_t *p, int id, const trip_t *t);
void page_go(page_t *p, const char *link, bool replace, bool new_window);
void page_write(page_t *p, const char *html);

void page_click(page_t *p, dnode_t *n);
void page_down(page_t *p, int x, int y, int button, int mods);
void page_up(page_t *p, int x, int y, int button, int mods);
void page_move(page_t *p, int x, int y);
bool page_key(page_t *p, key_t k);
void page_forget(const page_t *p, bool closing);
void page_focus(page_t *p, dnode_t *n);
const char *page_link(dnode_t *n);

void form_submit(page_t *p, dnode_t *form, dnode_t *by);
void form_reset(dnode_t *form);
dnode_t *form_of(dnode_t *n);
typedef void (*field_fn)(void *ctx, const char *name, const char *value);
void form_fields(dnode_t *form, dnode_t *by, field_fn add, void *ctx);

typedef struct { int x, y, button, mods; const key_t *key; } input_t;
bool script_start(page_t *p);
void script_end(page_t *p);
void script_run(page_t *p, dnode_t *n, const char *src, const char *name);
bool script_fire(page_t *p, dnode_t *n, const char *type, const char *kind, const input_t *in);
void script_tell(page_t *p, const char *what, const char *a, const char *b);
void script_done(page_t *p, int id, int status, const char *url, const char *type, const char *body, int len);
void script_turn(page_t *p);
void script_sweep(page_t *p);
