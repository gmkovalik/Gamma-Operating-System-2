/* G+ test tool for Windows: runs a .gp file without Gamma 2.
   gptest file.gp [-i "answer1|answer2"] [-e "click 10 20;key a;tick;drag 5 5"] [-o picture.ppm]
   'say' prints to stdout, 'ask' takes the next answer, drawing goes into a picture
   (text is shown as gray bars - the real fonts live in Gamma 2). */

#include "../kernel/gplus.h"
#include <time.h>

static char *answers[64];
static int nans, ians;
static unsigned *px;
static int W, H, draws, timer_ms, quitted;

static void h_say(void *u, const char *s) { (void)u; printf("%s\n", s); }
static int h_ask(void *u, const char *p, char *out, int n) {
    (void)u;
    if (ians >= nans) { printf("%s [no more answers]\n", p); return 0; }
    printf("%s > %s\n", p, answers[ians]);
    strncpy(out, answers[ians++], n - 1);
    out[n - 1] = 0;
    return 1;
}
static int h_poll(void *u) { (void)u; return 1; }
static int h_wait(void *u, int ms) { (void)u; (void)ms; return 1; }
static int h_window(void *u, const char *t, int w, int h) {
    (void)u;
    printf("[window \"%s\" %dx%d]\n", t, w, h);
    free(px);
    W = w; H = h;
    px = malloc(4 * w * h);
    for (int i = 0; i < w * h; i++) px[i] = 0xCCCCCC;
    return 1;
}
static int scale(int size) { return size == 2 || size == 3 ? size : 1; }
static void put(int x, int y, unsigned c) { if (px && x >= 0 && y >= 0 && x < W && y < H) px[y * W + x] = c; }
static void fill(int x, int y, int w, int h, unsigned c) { for (int j = 0; j < h; j++) for (int i = 0; i < w; i++) put(x + i, y + j, c); }
static void h_draw(void *u, int op, const int *a, int na, const char *s, u32 c) {
    (void)u; (void)na;
    draws++;
    switch (op) {
    case GD_CLEAR: fill(0, 0, W, H, c); break;
    case GD_BOX: fill(a[0], a[1], a[2], a[3], c); break;
    case GD_OUTLINE: fill(a[0], a[1], a[2], 1, c); fill(a[0], a[1] + a[3] - 1, a[2], 1, c); fill(a[0], a[1], 1, a[3], c); fill(a[0] + a[2] - 1, a[1], 1, a[3], c); break;
    case GD_CIRCLE: for (int j = -a[2]; j <= a[2]; j++) for (int i = -a[2]; i <= a[2]; i++) if (i * i + j * j <= a[2] * a[2]) put(a[0] + i, a[1] + j, c); break;
    case GD_DOT: put(a[0], a[1], c); break;
    case GD_LINE: {
        int dx = abs(a[2] - a[0]), dy = abs(a[3] - a[1]), n = dx > dy ? dx : dy;
        for (int i = 0; i <= n; i++) put(a[0] + (n ? (a[2] - a[0]) * i / n : 0), a[1] + (n ? (a[3] - a[1]) * i / n : 0), c);
        break;
    }
    case GD_TEXT: fill(a[0], a[1] + 3 * scale(a[2]), (int)strlen(s) * 7 * scale(a[2]), 8 * scale(a[2]), 0x909090); break;
    case GD_PANEL: case GD_FIELD: {
        unsigned tl = op == GD_PANEL ? 0xFFFFFF : 0x808080, br = op == GD_PANEL ? 0x404040 : 0xFFFFFF;
        fill(a[0], a[1], a[2], a[3], c);
        fill(a[0], a[1], a[2], 2, tl); fill(a[0], a[1], 2, a[3], tl);
        fill(a[0], a[1] + a[3] - 2, a[2], 2, br); fill(a[0] + a[2] - 2, a[1], 2, a[3], br);
        break;
    }
    case GD_BUTTON: fill(a[0], a[1], a[2], a[3], 0xCCCCCC); fill(a[0], a[1], a[2], 2, 0xFFFFFF); fill(a[0], a[1], 2, a[3], 0xFFFFFF); fill(a[0], a[1] + a[3] - 2, a[2], 2, 0x404040); fill(a[0] + a[2] - 2, a[1], 2, a[3], 0x404040); fill(a[0] + a[2] / 4, a[1] + a[3] / 2 - 3, a[2] / 2, 6, 0x404040); break;
    }
}
static int h_tw(void *u, const char *s, int size) { (void)u; return (int)strlen(s) * 7 * scale(size); }
static void h_timer(void *u, int ms) { (void)u; timer_ms = ms; printf("[timer %d ms]\n", ms); }
static void h_quit(void *u) { (void)u; quitted = 1; printf("[quit]\n"); }
static u64 h_millis(void *u) { (void)u; return (u64)clock() * 1000 / CLOCKS_PER_SEC; }
static void h_date(void *u, int *d) {
    (void)u;
    time_t t = time(NULL);
    struct tm *m = localtime(&t);
    d[0] = m->tm_year + 1900; d[1] = m->tm_mon + 1; d[2] = m->tm_mday; d[3] = m->tm_hour; d[4] = m->tm_min; d[5] = m->tm_sec;
}

static char base_dir[512];
static char *h_load(void *u, const char *name) {
    (void)u;
    char path[800];
    snprintf(path, sizeof path, "%s/%s", base_dir, name);
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    char *b = malloc(1 << 20);
    size_t n = fread(b, 1, (1 << 20) - 1, f);
    b[n] = 0;
    fclose(f);
    return b;
}
static int h_save(void *u, const char *name, const char *data, int len) {
    (void)u;
    char path[800];
    snprintf(path, sizeof path, "%s/out_%s", base_dir, name);
    FILE *f = fopen(path, "wb");
    if (!f) return 0;
    fwrite(data, 1, len, f);
    fclose(f);
    printf("[saved %s, %d bytes]\n", name, len);
    return 1;
}
static char *h_files(void *u) { (void)u; return strdup("hello.gp\nnotes.txt\n"); }

int main(int argc, char **argv) {
    const char *file = 0, *events = 0, *out = 0;
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "-i") && i + 1 < argc) {
            char *s = strdup(argv[++i]);
            for (char *t = strtok(s, "|"); t && nans < 64; t = strtok(0, "|")) answers[nans++] = t;
        } else if (!strcmp(argv[i], "-e") && i + 1 < argc) events = argv[++i];
        else if (!strcmp(argv[i], "-o") && i + 1 < argc) out = argv[++i];
        else file = argv[i];
    }
    if (!file) { fprintf(stderr, "usage: gptest file.gp [-i answers] [-e events] [-o out.ppm]\n"); return 2; }
    FILE *f = fopen(file, "rb");
    if (!f) { fprintf(stderr, "cannot open %s\n", file); return 2; }
    static char src[200000];
    size_t n = fread(src, 1, sizeof src - 1, f);
    src[n] = 0;
    fclose(f);
    strncpy(base_dir, file, sizeof base_dir - 1);
    char *slash = strrchr(base_dir, '/');
    if (!slash) slash = strrchr(base_dir, '\\');
    if (slash) *slash = 0; else strcpy(base_dir, ".");
    gp_host h = {0, h_say, h_ask, h_poll, h_wait, h_window, h_draw, h_tw, h_timer, h_quit, h_millis, h_date, h_load, h_save, h_files};
    gp *g = gp_new(src, &h);
    int ok = 1;
    if (gp_error(g)) { printf("ERROR %s\n", gp_error(g)); ok = 0; }
    else if (!gp_run(g) && gp_error(g)) { printf("ERROR %s\n", gp_error(g)); ok = 0; }
    if (ok && events) {
        char *s = strdup(events);
        for (char *t = strtok(s, ";"); t && ok && !quitted; t = strtok(0, ";")) {
            int x = 0, y = 0;
            char k[32] = "";
            if (sscanf(t, "click %d %d", &x, &y) == 2) gp_event(g, GE_CLICK, x, y, 0);
            else if (sscanf(t, "drag %d %d", &x, &y) == 2) gp_event(g, GE_DRAG, x, y, 0);
            else if (sscanf(t, "key %31s", k) == 1) gp_event(g, GE_KEY, 0, 0, k);
            else if (!strncmp(t, "tick", 4)) {
                int times = 1;
                sscanf(t, "tick %d", &times);
                for (int i = 0; i < times && !gp_stopped(g); i++) gp_event(g, GE_TICK, 0, 0, 0);
            }
            if (gp_error(g)) { printf("ERROR %s\n", gp_error(g)); ok = 0; }
        }
    }
    if (px) printf("[%d drawing commands]\n", draws);
    if (out && px) {
        FILE *o = fopen(out, "wb");
        fprintf(o, "P6 %d %d 255\n", W, H);
        for (int i = 0; i < W * H; i++) { unsigned char c[3] = {px[i] >> 16, px[i] >> 8, px[i]}; fwrite(c, 1, 3, o); }
        fclose(o);
    }
    gp_free(g);
    return ok ? 0 : 1;
}
