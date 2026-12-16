#pragma once

#ifdef GP_HOST
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include <stdint.h>
#include <stdbool.h>
typedef uint8_t u8;
typedef uint32_t u32;
typedef int64_t i64;
typedef uint64_t u64;
typedef uintptr_t uptr;
#define gp_malloc malloc
#define gp_realloc realloc
#define gp_mfree free
#define memory_spare(n) true
#else
#include "gamma.h"
#define gp_malloc kmalloc
#define gp_realloc krealloc
#define gp_mfree kfree
#endif

enum { GD_CLEAR, GD_BOX, GD_OUTLINE, GD_CIRCLE, GD_LINE, GD_TEXT, GD_BUTTON, GD_DOT, GD_PANEL, GD_FIELD };
enum { GE_CLICK, GE_KEY, GE_TICK, GE_DRAG, GE_COUNT };

typedef struct gp_host {
    void *u;
    void (*say)(void *u, const char *text);
    int (*ask)(void *u, const char *prompt, char *out, int n);
    int (*poll)(void *u);
    int (*wait)(void *u, int ms);
    int (*window)(void *u, const char *title, int w, int h);
    void (*draw)(void *u, int op, const int *a, int na, const char *s, u32 color);
    int (*text_width)(void *u, const char *s, int size);
    void (*timer)(void *u, int ms);
    void (*quit)(void *u);
    u64 (*millis)(void *u);
    void (*date)(void *u, int *ymdhms);
    char *(*load)(void *u, const char *name);
    int (*save)(void *u, const char *name, const char *data, int len);
    char *(*files)(void *u);
} gp_host;

typedef struct gp gp;
gp *gp_new(const char *source, gp_host *host);
const char *gp_error(gp *g);
int gp_error_line(gp *g);
int gp_run(gp *g);
bool gp_handles(gp *g, int event);
int gp_event(gp *g, int event, int x, int y, const char *key);
void gp_stop(gp *g);
bool gp_stopped(gp *g);
void gp_free(gp *g);
