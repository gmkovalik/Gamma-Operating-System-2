#include "host.h"
#include "../kernel/aml.h"

void *fopen(const char *, const char *);
usize fread(void *, usize, usize, void *);
int fclose(void *);

static u8 ec[256];
static struct { u64 at; u8 v; } cells[65536];
static int reads, writes, space_used[16];
static u64 clock_ms;
static bool trace;
#ifndef EC_TRACE
#define EC_TRACE 0
#endif
bootinfo_t boot;
void panic(const char *m) { printf("PANIC: %s\n", m); exit(99); }

void klog(const char *f, ...) { __builtin_va_list a; __builtin_va_start(a, f); char s[256]; vsnprintf(s, sizeof s, f, a); __builtin_va_end(a); printf("log: %s\n", s); }
void sleep_ms(u32 ms) { clock_ms += ms; }
u64 now_ms(void) { return clock_ms++; }

static u8 *cell(u64 at) {
    u32 i = (u32)(at * 2654435761u >> 7) & 65535;
    while (cells[i].at && cells[i].at != at + 1) i = (i + 1) & 65535;
    cells[i].at = at + 1;
    return &cells[i].v;
}

bool aml_hardware(int space, u64 at, int n, bool write, u64 *v) {
    u8 *b = (u8 *)v;
    if (space > 5) return false;
    space_used[space]++;
    if (write) writes++;
    else { reads++; *v = 0; }
    if (trace && space == IN_EC) printf("    ec %s %02llx\n", write ? "write" : "read", at);
    for (int i = 0; i < n; i++) {
        u8 *c = space == IN_EC ? &ec[(at + i) & 255] : cell((u64)space << 56 | (at + i));
        if (write) *c = b[i]; else b[i] = *c;
    }
    return true;
}

static int count(aml_node_t *n, int type) { int k = 0; for (; n; n = n->next) k += (type < 0 || (n->value && n->value->type == type)) + count(n->child, type); return k; }

static void show(const aml_obj_t *o, int depth) {
    if (!o) { printf("none"); return; }
    if (o->type == A_INT) printf("0x%llx", o->n);
    else if (o->type == A_TEXT) printf("\"%s\"", (char *)o->data);
    else if (o->type == A_BUFFER) printf("buffer(%u)", o->len);
    else if (o->type == A_PACKAGE && depth < 3) { printf("{"); for (u32 i = 0; i < o->len; i++) { if (i) printf(", "); show(o->items[i], depth + 1); } printf("}"); }
    else printf("<%d>", o->type);
}

static int tried, failed;
static void path_of(aml_node_t *n, char *out) { if (n->up) { path_of(n->up, out); strlcat(out, ".", 200); } strlcat(out, n->name, 200); }

static void call_all(aml_node_t *n, const char *name, bool print) {
    for (aml_node_t *next; n; n = next) {
        next = n->next;
        if (!memcmp(n->name, name, 4)) {
            char path[200] = "";
            path_of(n, path);
            u64 args[2] = {3, 1};
            aml_obj_t *o = aml_call(n->up, name, n->value && n->value->type == A_METHOD ? n->value->flags & 7 : 0, args);
            tried++;
            if (aml_error()) { failed++; printf("  %s FAILED: %s\n", path, aml_error()); }
            else if (print) { printf("  %s = ", path); show(o, 0); printf("\n"); }
            aml_release();
        }
        call_all(n->child, name, print);
    }
}

int main(int argc, char **argv) {
    heap_init((uptr)malloc(64u << 20), 64u << 20);
    for (int i = 1; i < argc; i++) {
        u8 *t = malloc(1 << 20);
        void *f = fopen(argv[i], "rb");
        int n = (int)fread(t, 1, 1 << 20, f);
        fclose(f);
        bool ok = aml_load(t + 36, n - 36, t[8] >= 2 || i > 1);
        aml_release();
        if (!ok) printf("%s was not fully read\n", argv[i]);
    }
    aml_node_t *top = aml_root()->child;
    printf("%d names, %d devices, %d methods, %d fields\n", count(top, -1), count(top, A_DEVICE), count(top, A_METHOD), count(top, A_FIELD));
    memset(ec, 0xFF, sizeof ec);
    for (int i = 0; i < 256; i++) ec[i] = (u8)(i * 7);
    ec[0x38] = 0x84;
    if (EC_TRACE) trace = true;
    call_all(top, "_S5_", true);
    call_all(top, "_HID", false);
    u64 before = heap_used();
    call_all(top, "_STA", false);
    call_all(top, "_REG", false);
    call_all(top, "_INI", false);
    call_all(top, "_CRS", false);
    call_all(top, "_PSR", true);
    call_all(top, "_BIF", true);
    call_all(top, "_BIX", true);
    call_all(top, "_BST", true);
    printf("%d calls, %d failed, %d reads, %d writes, heap grew %lld\n", tried, failed, reads, writes, (long long)(heap_used() - before));
    before = heap_used();
    for (int i = 0; i < 50; i++) { call_all(top, "_BIX", false); call_all(top, "_BST", false); }
    printf("heap after 50 more battery checks: %+lld\n", (long long)(heap_used() - before));
    return 0;
}
