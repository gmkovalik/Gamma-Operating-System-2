#include "../kernel/js.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <windows.h>

static void print(void *u, int level, const char *text) {
    (void)u;
    fprintf(level == 2 ? stderr : stdout, "%s\n", text);
}

static double now(void *u) {
    (void)u;
    FILETIME ft;
    GetSystemTimeAsFileTime(&ft);
    u64 ticks = (u64)ft.dwHighDateTime << 32 | ft.dwLowDateTime;
    return (double)(ticks / 10000) - 11644473600000.0;
}

static char *read_file(const char *path) {
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    rewind(f);
    char *text = malloc(n + 1);
    if (text) text[fread(text, 1, n, f)] = 0;
    fclose(f);
    return text;
}

int main(int argc, char **argv) {
    int base, failed = 0;
    setvbuf(stdout, NULL, _IONBF, 0);
    for (int i = 1; i < argc; i++) {
        char *src = read_file(argv[i]);
        if (!src) { fprintf(stderr, "cannot read %s\n", argv[i]); return 2; }
        js_host host = {.print = print, .now = now, .stack_base = &base + 64};
        js *J = js_new(&host);
        if (js_eval(J, src, argv[i])) failed = 1;
        double wait;
        while ((wait = js_next_timer(J)) >= 0) { Sleep((DWORD)wait + 1); js_run_jobs(J); }
        js_free(J);
        free(src);
    }
    return failed;
}
