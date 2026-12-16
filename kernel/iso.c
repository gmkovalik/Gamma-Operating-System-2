#include "vfs.h"

#define BLOCK 2048
#define RATIO (BLOCK / 512)
#define FIRST_LABEL 16
#define LAST_LABEL 32
#define FOLDER_LIMIT (4u << 20)
#define FILE_LIMIT (64u << 20)
#define RECORD 33
#define NAME_LIMIT 256

enum { LABEL_PLAIN = 1, LABEL_UNICODE = 2, LABEL_END = 255 };
enum { IS_FOLDER = 2, HAS_MORE = 0x80 };

typedef struct { part_t *part; bool unicode; u32 root, root_size; } iso_t;
typedef struct { u32 at, size; int flags; char name[NAME_LIMIT]; } entry_t;

static u32 word(const u8 *p) { return p[0] | p[1] << 8 | p[2] << 16 | (u32)p[3] << 24; }

static bool blocks(iso_t *v, u32 at, u32 n, void *to) {
    u64 from = (u64)at * RATIO, count = (u64)n * RATIO;
    return from + count <= v->part->count && disk_read(v->part->disk, v->part->start + from, (u32)count, to);
}

static void *iso_mount(part_t *p) {
    iso_t *v = kcalloc(sizeof *v);
    u8 *b = kmalloc(BLOCK);
    v->part = p;
    for (u32 i = FIRST_LABEL; i < LAST_LABEL && blocks(v, i, 1, b) && !memcmp(b + 1, "CD001", 5) && b[0] != LABEL_END; i++) {
        bool unicode = b[0] == LABEL_UNICODE && b[88] == '%' && b[89] == '/';
        if (b[0] != LABEL_PLAIN && !unicode) continue;
        v->unicode = unicode;
        v->root = word(b + 156 + 2);
        v->root_size = word(b + 156 + 10);
    }
    kfree(b);
    if (v->root_size) { strlcpy(p->kind, "CD image", sizeof p->kind); return v; }
    kfree(v);
    return NULL;
}

static char *load_at(iso_t *v, u32 at, u32 size, u32 limit) {
    u32 n = size / BLOCK + (size % BLOCK != 0);
    if (size > limit || !memory_spare((u64)n * BLOCK)) return NULL;
    char *data = kmalloc_try((usize)n * BLOCK + 1);
    if (!data || (n && !blocks(v, at, n, data))) { kfree(data); return NULL; }
    data[size] = 0;
    return data;
}

static u32 next_entry(iso_t *v, const u8 *folder, u32 size, u32 at, entry_t *e) {
    while (at < size && !folder[at]) at = (at / BLOCK + 1) * BLOCK;
    if (at >= size || size - at < RECORD) return 0;
    const u8 *r = folder + at;
    int n = r[32], k = 0;
    if (r[0] < RECORD + n || r[0] > size - at) return 0;
    e->at = word(r + 2);
    e->size = word(r + 10);
    e->flags = r[25];
    if (n == 1 && r[33] < 2) e->name[0] = 0;
    else {
        for (int i = 0; i < n && k < NAME_LIMIT - 4; i += v->unicode ? 2 : 1) {
            u32 c = v->unicode && i + 1 < n ? r[33 + i] << 8 | r[34 + i] : r[33 + i];
            if (c == ';') break;
            k += utf8_put(e->name + k, c);
        }
        if (k && e->name[k - 1] == '.') k--;
        e->name[k] = 0;
    }
    return at + r[0];
}

static bool find(iso_t *v, const char *path, entry_t *found) {
    *found = (entry_t){.at = v->root, .size = v->root_size, .flags = IS_FOLDER};
    while (*path == '/') path++;
    while (*path) {
        int n = strcspn(path, "/");
        char *folder = found->flags & IS_FOLDER ? load_at(v, found->at, found->size, FOLDER_LIMIT) : NULL;
        entry_t e;
        bool hit = false;
        if (!folder) return false;
        for (u32 at = 0; !hit && (at = next_entry(v, (u8 *)folder, found->size, at, &e));) hit = (int)strlen(e.name) == n && !strncasecmp(e.name, path, n);
        kfree(folder);
        if (!hit) return false;
        *found = e;
        path += n;
        while (*path == '/') path++;
    }
    return true;
}

static bool iso_list(void *volume, const char *path, vfs_entry_fn each, void *ctx) {
    entry_t e, in;
    char *folder = find(volume, path, &in) && in.flags & IS_FOLDER ? load_at(volume, in.at, in.size, FOLDER_LIMIT) : NULL;
    if (!folder) return false;
    for (u32 at = 0; (at = next_entry(volume, (u8 *)folder, in.size, at, &e));) if (e.name[0]) each(ctx, e.name, e.flags & IS_FOLDER, e.size);
    kfree(folder);
    return true;
}

static char *iso_load(void *volume, const char *path, u32 *size) {
    entry_t e;
    if (!find(volume, path, &e) || e.flags & (IS_FOLDER | HAS_MORE)) return NULL;
    *size = e.size;
    return load_at(volume, e.at, e.size, FILE_LIMIT);
}

const vfs_driver_t iso_driver = {"ISO 9660", iso_mount, iso_list, iso_load};
