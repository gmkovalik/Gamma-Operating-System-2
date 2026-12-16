#include "host.h"
#include "../kernel/web.h"
void *fopen(const char *n, const char *m);
usize fread(void *p, usize s, usize n, void *f);
usize fwrite(const void *p, usize s, usize n, void *f);
int fclose(void *f);

static u8 file[8 << 20];

static int load(const char *name) {
    void *f = fopen(name, "rb");
    if (!f) return -1;
    int n = (int)fread(file, 1, sizeof file, f);
    fclose(f);
    return n;
}

int main(int argc, char **argv) {
    u32 seed = 7;
    for (int i = 1; i + 1 < argc; i += 2) {
        picture_t p = {0};
        int n = load(argv[i]);
        bool ok = n > 0 && picture_decode(file, n, &p);
        void *f = fopen(argv[i + 1], "wb");
        int head[2] = {p.w, p.h};
        fwrite(head, 4, 2, f);
        if (ok) fwrite(p.pixels, 4, (usize)p.w * p.h, f);
        fclose(f);
        kfree(p.pixels);

        u8 *copy = malloc(n);
        for (int round = 0; round < 300; round++) {
            memcpy(copy, file, n);
            for (int k = 0; k < 1 + round % 12; k++) { seed = seed * 1103515245 + 12345; copy[(seed >> 8) % n] = seed >> 20; }
            seed = seed * 1103515245 + 12345;
            int cut = round % 3 ? n : (int)((seed >> 8) % n);
            u8 *exact = malloc(cut + 1);
            memcpy(exact, copy, cut);
            p.pixels = NULL;
            if (picture_decode(exact, cut, &p)) kfree(p.pixels);
            free(exact);
        }
        free(copy);
    }
    printf("damaged pictures: no crash\n");
    return 0;
}
