#include "host.h"
#include "../kernel/drivers.h"

#define LARGEST (1 << 20)
int sprintf(char *out, const char *f, ...);
void *fopen(const char *n, const char *m);
usize fread(void *p, usize size, usize n, void *f);
int fclose(void *f);

static char *package, *list;
static int package_len, server_says = 200;
static char saved[64];
static u32 saved_len, saved_sum;

int http_get(const char *url, char **body, int *blen, char *err, int errn, char *final_url, int fun, const bool *cancel) {
    if (server_says < 0) { strlcpy(err, "no answer", errn); return server_says; }
    *body = kmalloc(package_len + 1);
    memcpy(*body, package, package_len);
    *blen = package_len;
    return server_says;
}
char *store_signed(const char *name, int limit, int *len, char *why, int size, const bool *cancel) {
    if (!list) { strlcpy(why, "not signed", size); return NULL; }
    *len = strlen(list);
    char *copy = kmalloc(*len + 1);
    memcpy(copy, list, *len + 1);
    return copy;
}
bool keep_file(const char *path, const void *data, u32 n) {
    strlcpy(saved, path, sizeof saved);
    saved_len = n;
    saved_sum = 0;
    for (u32 i = 0; i < n; i++) saved_sum = saved_sum * 31 + ((const u8 *)data)[i];
    return true;
}
#define fs_write keep_file
#define fs_error() "full"
#include "../kernel/drivers.c"

static int failed, count;
static void check(const char *what, bool ok) { count++; if (!ok) { failed++; printf("FAIL %s\n", what); } }

static char *whole(const char *path, int *len) {
    void *f = fopen(path, "rb");
    if (!f) return NULL;
    char *data = malloc(LARGEST + 1);
    *len = fread(data, 1, LARGEST, f);
    data[*len] = 0;
    fclose(f);
    return data;
}

int main(int argc, char **argv) {
    int len;
    char why[200], row[1200];
    bool cancel = false;
    driver_t d;
    device_t card = {.vendor = 0x8086, .product = 0x4220}, other = {.vendor = 0x8086, .product = 0x51f0};
    net.ip = 1;
    list = whole("gamma-apps/drivers.txt", &len);
    check("the published list names the 2200BG", list && driver_find(&card, &d, why, sizeof why, &cancel));
    check("its fields", !strcmp(d.file, "ipw2200-bss.fw") && d.size == 270042 && !strcmp(d.member, "ipw2200-fw-3.1/ipw2200-bss.fw") && d.terms[0]);
    check("no driver for another card", !driver_find(&other, &d, why, sizeof why, &cancel) && strstr(why, "no driver"));
    net.ip = 0;
    check("without a network", !driver_find(&card, &d, why, sizeof why, &cancel) && strstr(why, "cable"));
    net.ip = 1;
    list = NULL;
    check("a list without a signature", !driver_find(&card, &d, why, sizeof why, &cancel) && strstr(why, "signed"));
    static const char *const bad[] = {
        "8086:4220|t|f.fw|http://a/b|5|%s|m|t\n", "8086:4220|t|../f.fw|https://a/b|5|%s|m|t\n", "8086:4220|t|f.fw|https://a/b|0|%s|m|t\n",
        "8086:4220|t|f.fw|https://a/b|99999999|%s|m|t\n", "8086:4220|t|f.fw|https://a/b|5|12%.0s|m|t\n", "8086:4220|t|f.fw\n", "8086:4220|t||https://a/b|5|%s|m|t\n"};
    for (int i = 0; i < ARRAY_LEN(bad); i++) {
        strlcpy(row, "gamma-drivers 1\n", sizeof row);
        sprintf(row + strlen(row), bad[i], argv[2]);
        list = row;
        check(bad[i], !driver_find(&card, &d, why, sizeof why, &cancel));
    }
    package = whole(argv[1], &package_len);
    sprintf(row, "gamma-drivers 1\n8086:4220|t|f.fw|https://a/b|%d|%s|pack/wanted.fw|t\n", package_len, argv[2]);
    check("a good row", driver_find(&card, &d, why, sizeof why, &cancel));
    check("install", driver_install(&d, why, sizeof why, &cancel));
    check("the right file", !strcmp(saved, "docs/f.fw") && saved_len == atoi64(argv[3]) && saved_sum == atoi64(argv[4]));
    saved[0] = 0;
    package[package_len / 2] ^= 1;
    check("a changed download", !driver_install(&d, why, sizeof why, &cancel) && strstr(why, "changed") && !saved[0]);
    package[package_len / 2] ^= 1;
    strlcpy(d.member, "pack/missing.fw", sizeof d.member);
    check("a missing file", !driver_install(&d, why, sizeof why, &cancel) && strstr(why, "does not have") && !saved[0]);
    server_says = 404;
    check("a server that says 404", !driver_install(&d, why, sizeof why, &cancel) && strstr(why, "404"));
    server_says = -1;
    check("no server", !driver_install(&d, why, sizeof why, &cancel) && strstr(why, "no answer"));
    u8 tar[1024] = "x";
    u32 n;
    memcpy(tar + 124, "77777777777", 11);
    check("a package that ends early", !tar_member(tar, sizeof tar, "y", &n));
    check("a package of half a block", !tar_member(tar, 100, "x", &n));
    printf("%d checks, %d failed\n", count, failed);
    return failed != 0;
}
