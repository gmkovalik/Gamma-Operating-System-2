#include "host.h"
#include "../kernel/page.h"
#include "../kernel/js.h"

void *fopen(const char *n, const char *m);
usize fread(void *p, usize s, usize n, void *f);
usize fwrite(const void *p, usize s, usize n, void *f);
int fclose(void *f);

static page_t *page;
static window_t window;
static int entries = 1, page_scroll;
static char state[256];
static trip_t asked;
static char asked_url[URL_MAX], asked_body[4096];
static int fetches;
char last_headers[512];
bool last_no_cookies;

static void on_go(window_t *w, const trip_t *t) {
    strlcpy(asked_url, t->url, sizeof asked_url);
    strlcpy(asked_body, t->body ? t->body : "", sizeof asked_body);
    asked = *t;
    printf("GO %s %s%s%s\n", t->method, asked_url, t->body ? " BODY " : "", asked_body);
}
static void on_moved(window_t *w, const char *s, bool replace) {
    strlcpy(state, s ? s : "", sizeof state);
    if (!replace) entries++;
    printf("MOVED %s state %s %s\n", page->doc->url, state, replace ? "replace" : "push");
}
static void on_back(window_t *w, int steps) { printf("BACK %d\n", steps); }
static void on_scroll(window_t *w, int y) { page_scroll = y; page->scroll = y; printf("SCROLL %d\n", y); }
static void on_tell(window_t *w, const char *s) { printf("TELL %s\n", s); }
static void on_status(window_t *w, const char *s) { if (s) printf("STATUS %s\n", s); }
static void on_draw(window_t *w) {}
static int on_entries(window_t *w) { return entries; }
static const char *on_state(window_t *w) { return state[0] ? state : NULL; }
static const page_calls_t calls = {on_go, on_moved, on_back, on_scroll, on_tell, on_status, on_draw, on_entries, on_state};

static char folder[200];

static char *read_file(const char *name, int *len) {
    char path[400];
    snprintf(path, sizeof path, "%s/%s", folder, name);
    void *f = fopen(path, "rb");
    if (!f) return NULL;
    char *data = kmalloc(8 << 20);
    *len = (int)fread(data, 1, (8 << 20) - 1, f);
    data[*len] = 0;
    fclose(f);
    return data;
}

int http_fetch(const http_ask_t *ask, http_reply_t *r) {
    fetches++;
    printf("FETCH %s %s\n", ask->method, ask->url);
    memset(r, 0, sizeof *r);
    strlcpy(r->url, ask->url, sizeof r->url);
    strlcpy(last_headers, ask->headers ? ask->headers : "", sizeof last_headers);
    last_no_cookies = ask->no_cookies;
    url_t u;
    if (!url_split(ask->url, &u)) { strlcpy(r->err, "bad address", sizeof r->err); return -1; }
    char name[200];
    strlcpy(name, u.path + 1, sizeof name);
    char *q = strchr(name, '?');
    if (q) *q = 0;
    if (!strcmp(name, "echo")) {
        r->body = kmalloc(8192);
        snprintf(r->body, 8192, "{\"method\":\"%s\",\"type\":\"%s\",\"body\":%s,\"cookies\":%s}", ask->method, ask->type ? ask->type : "", ask->body && *ask->body ? ask->body : "null", ask->no_cookies ? "false" : "true");
        r->len = strlen(r->body);
        strlcpy(r->type, "application/json", sizeof r->type);
        if (!strcmp(u.host, "open.test")) strlcpy(r->allow, "*", sizeof r->allow);
        return r->status = 200;
    }
    r->body = read_file(name, &r->len);
    return r->status = r->body ? 200 : 404;
}

__declspec(dllimport) void __stdcall Sleep(unsigned ms);
void sleep_ms(u32 ms) { Sleep(ms); }
u64 heap_total(void) { return 512u << 20; }
u64 heap_used(void) { return 0; }
file_t *fs_find(const char *path) { return NULL; }
void rng_bytes(u8 *out, usize n) { static u32 v = 1; while (n--) { v = v * 1103515245 + 12345; *out++ = v >> 16; } }
int wm_mouse_x(void) { return 0; }
int wm_mouse_y(void) { return 0; }
static void (*popup_choice)(int i, void *ctx);
static void *popup_ctx;
void wm_popup(window_t *owner, int x, int y, const char *const *labels, int n, void (*cb)(int i, void *ctx), void *ctx) {
    printf("POPUP");
    for (int i = 0; i < n; i++) printf(" [%s]", labels[i]);
    printf("\n");
    popup_choice = cb;
    popup_ctx = ctx;
}

static void settle(int turns) { for (int i = 0; i < turns; i++) { page_work(page); sleep_ms(5); } }

static dnode_t *by(const char *id) {
    dnode_t *n = doc_by_id(page->doc, id);
    if (!n) { printf("FAIL no element %s\n", id); exit(1); }
    return n;
}

static void click(const char *id) {
    page_layout(page);
    dnode_t *n = by(id);
    int x = n->x + MIN(6, n->w / 2), y = n->y + n->h / 2 - page->scroll;
    page_move(page, x, y);
    page_down(page, x, y, 0, 0);
    page_up(page, x, y, 0, 0);
}

static void type(const char *s) {
    for (; *s; s++) { key_t k = {0}; k.key = *s == '\n' ? K_ENTER : *s; page_key(page, k); }
}

static void save(const char *out, int w, int h) {
    u32 *px = kcalloc((usize)w * h * 4);
    page_layout(page);
    gfx_target(px, w, h);
    paint_page(page->doc, R(0, 0, w, h), page->scroll, false);
    gfx_target(NULL, 0, 0);
    void *f = fopen(out, "wb");
    int head[2] = {w, h};
    fwrite(head, 4, 2, f);
    fwrite(px, 4, (usize)w * h, f);
    fclose(f);
}

int main(int argc, char **argv) {
    int w = 900, h = 700, len;
    strlcpy(folder, argv[1], sizeof folder);
    char *html = read_file(argv[2], &len), url[300];
    if (!html) { printf("FAIL cannot read %s\n", argv[2]); return 1; }
    snprintf(url, sizeof url, "http://site.test/%s", argv[2]);
    page = page_new(&calls, &window, w, h);
    page_show(page, url, html, len);
    settle(30);
    for (int i = 4; i < argc; i++) {
        if (starts_with(argv[i], "click:")) click(argv[i] + 6);
        else if (starts_with(argv[i], "type:")) type(argv[i] + 5);
        else if (starts_with(argv[i], "pick:")) popup_choice((int)atoi64(argv[i] + 5), popup_ctx);
        else if (!strcmp(argv[i], "enter")) type("\n");
        else if (!strcmp(argv[i], "tab")) page_key(page, (key_t){.key = K_TAB});
        else if (starts_with(argv[i], "js:")) script_run(page, NULL, argv[i] + 3, "test");
        else if (starts_with(argv[i], "wait:")) settle((int)atoi64(argv[i] + 5) / 5);
        settle(3);
    }
    dnode_t *report = doc_by_id(page->doc, "report");
    if (report) { textbuf_t b = {0}; node_text(report, &b); printf("%s\n", b.s ? b.s : ""); }
    save(argv[3], w, h);
    printf("%d fetches, %d nodes\n", fetches, page->doc->nnodes);
    script_sweep(page);
    page_free(page);
    return 0;
}
