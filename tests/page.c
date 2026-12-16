#include "host.h"
#include "../kernel/web.h"
extern const char web_sheet[];
void *fopen(const char *n, const char *m);
usize fread(void *p, usize s, usize n, void *f);
usize fwrite(const void *p, usize s, usize n, void *f);
int fclose(void *f);
int clock(void);
static char file[8 << 20];

int main(int argc, char **argv) {
    int w = argc > 3 ? (int)atoi64(argv[3]) : 900, h = argc > 4 ? (int)atoi64(argv[4]) : 700;
    void *f = fopen(argv[1], "rb");
    int n = (int)fread(file, 1, sizeof file - 1, f);
    fclose(f);
    int t0 = clock();
    document_t *d = doc_new("http://test/");
    d->view_w = w;
    d->view_h = h;
    css_add(d, web_sheet, "", FROM_BROWSER);
    parser_t p;
    parse_start(&p, d, d->root, file, n, false);
    while (parse_run(&p)) {}
    parse_end(&p);
    int t1 = clock();
    for (dnode_t *k = d->root; k; k = node_after(k, d->root)) if (k->tag == TAG_style) {
        textbuf_t b = {0};
        node_text(k, &b);
        if (b.s) css_add(d, b.s, d->base, FROM_PAGE);
        kfree(b.s);
    }
    doc_refresh(d);
    int t2 = clock();
    h = MIN(d->page_h, 4000);
    u32 *px = kcalloc((usize)w * h * 4);
    gfx_target(px, w, h);
    paint_page(d, R(0, 0, w, h), 0, false);
    int t3 = clock();
    f = fopen(argv[2], "wb");
    int head[2] = {w, h};
    fwrite(head, 4, 2, f);
    fwrite(px, 4, (usize)w * h, f);
    fclose(f);
    printf("%d nodes, %d items, %dx%d; read %d ms, layout %d ms, paint %d ms\n", d->nnodes, d->nitems, d->page_w, d->page_h, t1 - t0, t2 - t1, t3 - t2);
    doc_free(d);
    return 0;
}
