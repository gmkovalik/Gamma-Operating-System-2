#include "gamma.h"
#include "vault.h"
#include "accounts.h"
#include "vfs.h"

#define SECTOR 512
#define MAX_CLUSTERS_PER_DIR 4096
#define FILE_LIMIT (64u << 20)
#define LONG_NAME 255
#define SKIPPED_MAX 64

typedef struct vol {
    part_t *part;
    u32 spc, rsv, nfat, fatsz, rootents;
    u64 root_lba, data_lba;
    u32 clusters, root_clus, total;
    u16 info_sector;
    bool info_stale;
    bool fat32;
    char label[12];
    u32 hint;
    u8 fsec[512];
    u64 fsec_lba;
    bool fsec_ok, fsec_dirty;
} vol_t;

static bool inside(vol_t *v, u64 lba, u32 n) { return lba < v->total && n <= v->total - lba; }
static bool rd(vol_t *v, u64 lba, u32 n, void *b) { return inside(v, lba, n) && disk_read(v->part->disk, v->part->start + lba, n, b); }
static bool wr(vol_t *v, u64 lba, u32 n, const void *b) { return inside(v, lba, n) && disk_write(v->part->disk, v->part->start + lba, n, b); }
static u64 clus_lba(vol_t *v, u32 c) { return v->data_lba + (u64)(c - 2) * v->spc; }
static bool is_cluster(vol_t *v, u32 c) { return c >= 2 && c < v->clusters + 2; }

static bool fat_flush(vol_t *v) {
    if (!v->fsec_dirty) return true;
    bool ok = true;
    for (u32 k = 0; k < v->nfat; k++) ok &= wr(v, v->fsec_lba + (u64)k * v->fatsz, 1, v->fsec);
    v->fsec_dirty = false;
    if (!ok) v->fsec_ok = false;
    return ok;
}

static bool fat_sector(vol_t *v, u64 lba) {
    if (v->fsec_ok && v->fsec_lba == lba) return true;
    if (!fat_flush(v)) return false;
    v->fsec_ok = rd(v, lba, 1, v->fsec);
    v->fsec_lba = lba;
    return v->fsec_ok;
}
static bool fat_get(vol_t *v, u32 c, u32 *next) {
    u32 off = c * (v->fat32 ? 4 : 2);
    if (!is_cluster(v, c) || !fat_sector(v, v->rsv + off / SECTOR)) return false;
    *next = v->fat32 ? (*(u32 *)(v->fsec + off % SECTOR) & 0x0FFFFFFF) : *(u16 *)(v->fsec + off % SECTOR);
    return true;
}

static bool forget_free_count(vol_t *v) {
    u8 b[SECTOR];
    if (!v->info_sector || v->info_stale) return true;
    if (!rd(v, v->info_sector, 1, b)) return false;
    if (*(u32 *)b == 0x41615252) {
        *(u32 *)(b + 488) = 0xFFFFFFFF;
        if (!wr(v, v->info_sector, 1, b)) return false;
    }
    v->info_stale = true;
    return true;
}

static bool fat_set(vol_t *v, u32 c, u32 val) {
    u32 off = c * (v->fat32 ? 4 : 2);
    u64 lba = v->rsv + off / SECTOR;
    if (!is_cluster(v, c) || !forget_free_count(v) || !fat_sector(v, lba)) return false;
    if (v->fat32) { u32 *p = (u32 *)(v->fsec + off % SECTOR); *p = (*p & 0xF0000000) | (val & 0x0FFFFFFF); }
    else *(u16 *)(v->fsec + off % SECTOR) = (u16)val;
    v->fsec_dirty = true;
    return true;
}

static bool free_chain(vol_t *v, u32 c) {
    for (u32 left = v->clusters; is_cluster(v, c) && left; left--) {
        u32 next;
        if (!fat_get(v, c, &next) || !fat_set(v, c, 0)) return false;
        if (c < v->hint) v->hint = c;
        c = next;
    }
    return fat_flush(v);
}

static u32 alloc_chain(vol_t *v, u32 n) {
    u32 first = 0, prev = 0, got = 0, used;
    bool ok = true;
    for (u32 c = MAX(v->hint, 2u); ok && is_cluster(v, c) && got < n; c++) {
        if (!fat_get(v, c, &used)) { ok = false; break; }
        if (used) continue;
        ok = fat_set(v, c, 0x0FFFFFFF) && (!prev || fat_set(v, prev, c));
        if (!prev) first = c;
        prev = c;
        got++;
        v->hint = c + 1;
    }
    if (ok && got == n && fat_flush(v)) return first;
    if (first) free_chain(v, first);
    if (ok) v->hint = 2;
    return 0;
}

typedef struct { vol_t *v; u32 clus; u8 *e; int n; } dir_t;

static bool dir_load(vol_t *v, u32 clus, dir_t *d) {
    d->v = v; d->clus = clus; d->e = NULL; d->n = 0;
    if (!clus) {
        d->n = v->rootents;
        d->e = kmalloc(d->n * 32);
        if (rd(v, v->root_lba, d->n * 32 / SECTOR, d->e)) return true;
        kfree(d->e);
        d->e = NULL;
        return false;
    }
    u32 cs = v->spc * SECTOR, count = 0;
    for (u32 c = clus; is_cluster(v, c); count++) if (count == MAX_CLUSTERS_PER_DIR || !fat_get(v, c, &c)) return false;
    d->e = count ? kmalloc_try((usize)count * cs) : NULL;
    if (!d->e) return false;
    for (u32 c = clus, i = 0; i < count; i++) {
        if (!rd(v, clus_lba(v, c), v->spc, d->e + i * cs) || !fat_get(v, c, &c)) { kfree(d->e); d->e = NULL; return false; }
    }
    d->n = count * cs / 32;
    return true;
}
static bool dir_save(dir_t *d) {
    vol_t *v = d->v;
    if (!d->clus) return wr(v, v->root_lba, d->n * 32 / 512, d->e);
    u32 cs = v->spc * SECTOR, c = d->clus;
    for (u32 i = 0; i * cs < (u32)d->n * 32; i++) {
        if (!is_cluster(v, c) || !wr(v, clus_lba(v, c), v->spc, d->e + i * cs) || !fat_get(v, c, &c)) return false;
    }
    return true;
}
static bool dir_grow(dir_t *d) {
    vol_t *v = d->v;
    if (!d->clus) return false;
    u32 cs = v->spc * SECTOR, last = d->clus, next;
    if (d->n * 32 / cs >= MAX_CLUSTERS_PER_DIR) return false;
    for (u32 i = 1; i < d->n * 32 / cs; i++) if (!fat_get(v, last, &last)) return false;
    u32 c = alloc_chain(v, 1);
    if (!c) return false;
    u8 *z = kcalloc(cs);
    bool ok = wr(v, clus_lba(v, c), v->spc, z) && fat_get(v, last, &next) && !is_cluster(v, next) && fat_set(v, last, c) && fat_flush(v);
    kfree(z);
    if (!ok) { free_chain(v, c); return false; }
    d->e = krealloc(d->e, d->n * 32 + cs);
    memset(d->e + d->n * 32, 0, cs);
    d->n += cs / 32;
    return true;
}

static u32 ent_clus(vol_t *v, u8 *e) { return *(u16 *)(e + 26) | (v->fat32 ? (u32)*(u16 *)(e + 20) << 16 : 0); }
static void set_clus(u8 *e, u32 c) { *(u16 *)(e + 26) = c & 0xFFFF; *(u16 *)(e + 20) = c >> 16; }

typedef bool (*dir_fn)(void *ctx, dir_t *d, const char *name, int idx, int first);
static void dir_walk(dir_t *d, dir_fn fn, void *ctx) {
    u16 lfn[260];
    int lfn_first = -1;
    lfn[0] = 0;
    for (int i = 0; i < d->n; i++) {
        u8 *e = d->e + i * 32;
        if (e[0] == 0) break;
        if (e[0] == 0xE5) { lfn_first = -1; lfn[0] = 0; continue; }
        if (e[11] == 0x0F) {
            int seq = e[0] & 0x1F;
            if (e[0] & 0x40) { lfn_first = i; memset(lfn, 0, sizeof lfn); }
            static const int pos[13] = {1, 3, 5, 7, 9, 14, 16, 18, 20, 22, 24, 28, 30};
            for (int k = 0; k < 13; k++) {
                u16 ch = *(u16 *)(e + pos[k]);
                int at = (seq - 1) * 13 + k;
                if (at >= 0 && at < LONG_NAME && ch != 0xFFFF) lfn[at] = ch;
            }
            continue;
        }
        if (e[11] & 0x08) { lfn_first = -1; lfn[0] = 0; continue; }
        char name[LONG_NAME * 3 + 1];
        if (lfn[0] && lfn_first >= 0) {
            int k = 0;
            for (int j = 0; lfn[j]; j++) k += utf8_put(name + k, lfn[j]);
            name[k] = 0;
        }
        else {
            int k = 0;
            for (int j = 0; j < 8 && e[j] != ' '; j++) name[k++] = (e[12] & 0x08) ? tolower(e[j]) : e[j];
            if (e[8] != ' ') { name[k++] = '.'; for (int j = 8; j < 11 && e[j] != ' '; j++) name[k++] = (e[12] & 0x10) ? tolower(e[j]) : e[j]; }
            name[k] = 0;
            lfn_first = i;
        }
        if (fn(ctx, d, name, i, lfn_first)) return;
        lfn_first = -1;
        lfn[0] = 0;
    }
}

typedef struct { const char *want; int idx, first; } find_t;
static bool find_cb(void *ctx, dir_t *d, const char *name, int idx, int first) {
    (void)d;
    find_t *f = ctx;
    if (strcasecmp(name, f->want)) return false;
    f->idx = idx; f->first = first;
    return true;
}
static int dir_find(dir_t *d, const char *name, int *first) {
    find_t f = {name, -1, -1};
    dir_walk(d, find_cb, &f);
    if (first) *first = f.first;
    return f.idx;
}

static u8 sfn_sum(const u8 *s) { u8 sum = 0; for (int i = 0; i < 11; i++) sum = ((sum & 1) << 7) + (sum >> 1) + s[i]; return sum; }

typedef struct { const u8 *sfn; bool hit; } sfn_t;
static bool sfn_cb(void *ctx, dir_t *d, const char *name, int idx, int first) {
    (void)name; (void)first;
    sfn_t *s = ctx;
    if (!memcmp(d->e + idx * 32, s->sfn, 11)) { s->hit = true; return true; }
    return false;
}

static bool make_sfn(dir_t *d, const char *name, u8 *out) {
    memset(out, ' ', 11);
    const char *dot = strrchr(name, '.');
    int b = 0;
    for (const char *p = name; *p && p != dot && b < 6; p++) {
        char c = toupper(*p);
        if (isalnum(c) || strchr("$%'-_@~`!(){}^#&", c)) out[b++] = c;
    }
    if (!b) out[b++] = 'G';
    int x = 8;
    if (dot) for (const char *p = dot + 1; *p && x < 11; p++) { char c = toupper(*p); if (isalnum(c)) out[x++] = c; }
    for (int n = 1; n < 1000; n++) {
        char tail[8];
        snprintf(tail, sizeof tail, "~%d", n);
        int tl = strlen(tail), at = MIN(b, 8 - tl);
        memcpy(out + at, tail, tl);
        for (int k = at + tl; k < 8; k++) out[k] = ' ';
        sfn_t s = {out, false};
        dir_walk(d, sfn_cb, &s);
        if (!s.hit) return true;
    }
    return false;
}

static bool plain_name(dir_t *d, const char *name, u8 *out) {
    const char *dot = strrchr(name, '.');
    int stem = dot ? (int)(dot - name) : (int)strlen(name), kind = dot ? (int)strlen(dot + 1) : 0;
    if (!stem || stem > 8 || kind > 3 || (dot && !kind)) return false;
    memset(out, ' ', 11);
    for (int i = 0; name[i]; i++) {
        if (i == stem) continue;
        if (!(name[i] >= 'A' && name[i] <= 'Z') && !isdigit(name[i])) return false;
        out[i < stem ? i : 8 + i - stem - 1] = name[i];
    }
    sfn_t s = {out, false};
    dir_walk(d, sfn_cb, &s);
    return !s.hit;
}

static void stamp(u8 *e) {
    datetime_t t;
    rtc_read(&t);
    u16 time = (t.hour << 11) | (t.min << 5) | (t.sec / 2);
    u16 date = ((MAX(t.year, 1980) - 1980) << 9) | (t.month << 5) | t.day;
    *(u16 *)(e + 14) = time; *(u16 *)(e + 16) = date; *(u16 *)(e + 18) = date;
    *(u16 *)(e + 22) = time; *(u16 *)(e + 24) = date;
}

static int dir_create(dir_t *d, const char *name, u8 attr) {
    const char *given = name;
    u16 wide[LONG_NAME];
    int len = 0;
    while (*name && len < LONG_NAME) wide[len++] = utf8_next(&name);
    if (*name || !len) return -1;
    u8 sfn[11];
    bool plain = plain_name(d, given, sfn);
    int nl = plain ? 0 : (len + 12) / 13, need = nl + 1;
    int run = 0, at = -1;
    for (int tries = 0; at < 0 && tries < 2; tries++) {
        run = 0;
        for (int i = 0; i < d->n; i++) {
            u8 c = d->e[i * 32];
            if (c == 0 || c == 0xE5) { if (++run == need) { at = i - need + 1; break; } }
            else run = 0;
        }
        if (at < 0 && !dir_grow(d)) return -1;
    }
    if (at < 0) return -1;
    if (!plain && !make_sfn(d, given, sfn)) return -1;
    u8 sum = sfn_sum(sfn);
    static const int pos[13] = {1, 3, 5, 7, 9, 14, 16, 18, 20, 22, 24, 28, 30};
    for (int k = 0; k < nl; k++) {
        int seq = nl - k;
        u8 *e = d->e + (at + k) * 32;
        memset(e, 0, 32);
        e[0] = seq | (k == 0 ? 0x40 : 0);
        e[11] = 0x0F;
        e[13] = sum;
        for (int j = 0; j < 13; j++) {
            int ci = (seq - 1) * 13 + j;
            u16 ch = ci < len ? wide[ci] : ci == len ? 0 : 0xFFFF;
            *(u16 *)(e + pos[j]) = ch;
        }
    }
    u8 *e = d->e + (at + nl) * 32;
    memset(e, 0, 32);
    memcpy(e, sfn, 11);
    e[11] = attr;
    stamp(e);
    return at + nl;
}

static vol_t *fat_mount(part_t *p) {
    u8 *b = kmalloc(512);
    if (!disk_read(p->disk, p->start, 1, b) || b[510] != 0x55 || b[511] != 0xAA || *(u16 *)(b + 11) != 512) { kfree(b); return NULL; }
    vol_t *v = kcalloc(sizeof(vol_t));
    v->part = p;
    v->spc = b[13];
    v->rsv = *(u16 *)(b + 14);
    v->nfat = b[16];
    v->rootents = *(u16 *)(b + 17);
    u32 total = *(u16 *)(b + 19) ? *(u16 *)(b + 19) : *(u32 *)(b + 32);
    v->fatsz = *(u16 *)(b + 22) ? *(u16 *)(b + 22) : *(u32 *)(b + 36);
    u64 data = v->rsv + (u64)v->nfat * v->fatsz + (v->rootents * 32 + SECTOR - 1) / SECTOR;
    bool sane = v->spc && !(v->spc & (v->spc - 1)) && v->nfat && v->nfat <= 4 && v->fatsz && v->rsv && v->rootents % 16 == 0;
    if (!sane || total > p->count || data >= total) { kfree(b); kfree(v); return NULL; }
    v->root_lba = v->rsv + (u64)v->nfat * v->fatsz;
    v->data_lba = v->root_lba + (v->rootents * 32 + 511) / 512;
    v->clusters = (total - (u32)v->data_lba) / v->spc;
    v->total = total;
    if (v->clusters < 4085) { kfree(b); kfree(v); return NULL; }
    v->fat32 = v->clusters >= 65525;
    u64 listed = (u64)v->fatsz * SECTOR / (v->fat32 ? 4 : 2) - 2;
    if (v->clusters > listed) v->clusters = (u32)listed;
    v->root_clus = v->fat32 ? *(u32 *)(b + 44) : 0;
    memcpy(v->label, b + (v->fat32 ? 71 : 43), 11);
    v->label[11] = 0;
    for (int i = 10; i >= 0 && v->label[i] == ' '; i--) v->label[i] = 0;
    v->hint = 2;
    if (v->fat32 && *(u16 *)(b + 48) < v->rsv) v->info_sector = *(u16 *)(b + 48);
    if (v->fat32 && !is_cluster(v, v->root_clus)) { kfree(b); kfree(v); return NULL; }
    kfree(b);
    strlcpy(p->kind, v->fat32 ? "FAT32" : "FAT16", sizeof p->kind);
    return v;
}

static i64 folder(vol_t *v, const char *path, bool create, bool *made) {
    u32 cur = v->root_clus;
    while (*path) {
        char part[64];
        int k = 0;
        while (*path && *path != '/' && k < 63) part[k++] = *path++;
        part[k] = 0;
        if (*path == '/') path++;
        dir_t d;
        if (!dir_load(v, cur, &d)) return -1;
        int i = dir_find(&d, part, NULL);
        if (i >= 0 && (d.e[i * 32 + 11] & 0x10)) { cur = ent_clus(v, d.e + i * 32); kfree(d.e); continue; }
        if (i >= 0 || !create) { kfree(d.e); return -1; }
        u32 c = alloc_chain(v, 1);
        int e = c ? dir_create(&d, part, 0x10) : -1;
        if (e < 0) { if (c) free_chain(v, c); kfree(d.e); return -1; }
        set_clus(d.e + e * 32, c);
        u32 cs = v->spc * SECTOR;
        u8 *z = kcalloc(cs);
        memset(z, ' ', 11); z[0] = '.'; z[11] = 0x10; set_clus(z, c); stamp(z);
        memset(z + 32, ' ', 11); z[32] = '.'; z[33] = '.'; z[43] = 0x10; set_clus(z + 32, cur == v->root_clus ? 0 : cur); stamp(z + 32);
        bool ok = wr(v, clus_lba(v, c), v->spc, z) && dir_save(&d);
        kfree(z);
        kfree(d.e);
        if (!ok) return -1;
        *made = true;
        cur = c;
    }
    return cur;
}

static bool next_run(vol_t *v, u32 *c, u32 max, u32 *first, u32 *count) {
    *first = *c;
    for (*count = 0; *count < max && *c == *first + *count; ++*count) if (!fat_get(v, *c, c)) return false;
    return *count > 0;
}

static bool write_data(vol_t *v, u32 c, const char *data, u32 size) {
    u32 cs = v->spc * SECTOR, whole = size / cs, rest = size % cs, first, count;
    for (u32 done = 0; done < whole; done += count)
        if (!next_run(v, &c, whole - done, &first, &count) || !wr(v, clus_lba(v, first), count * v->spc, data + done * cs)) return false;
    if (!rest) return true;
    u8 *buf = kcalloc(cs);
    memcpy(buf, data + whole * cs, rest);
    bool ok = is_cluster(v, c) && wr(v, clus_lba(v, c), v->spc, buf);
    kfree(buf);
    return ok;
}

static bool wipe_open_text(vol_t *v, u32 c) {
    u8 first[SECTOR];
    if (!vault_ready() || !rd(v, clus_lba(v, c), 1, first) || vault_sealed(first, sizeof first)) return true;
    u8 *zero = kcalloc(v->spc * SECTOR);
    bool ok = true;
    for (u32 left = v->clusters; ok && is_cluster(v, c) && left; left--) ok = wr(v, clus_lba(v, c), v->spc, zero) && fat_get(v, c, &c);
    kfree(zero);
    return ok;
}

static bool file_write(vol_t *v, u32 dclus, const char *name, const char *data, u32 size) {
    dir_t d;
    if (!dir_load(v, dclus, &d)) return false;
    int i = dir_find(&d, name, NULL);
    u32 cs = v->spc * SECTOR, n = size / cs + (size % cs != 0), old = 0;
    if (i >= 0 && (d.e[i * 32 + 11] & 0x10)) { kfree(d.e); return false; }
    if (i >= 0) old = ent_clus(v, d.e + i * 32);
    else if ((i = dir_create(&d, name, 0x20)) < 0) { kfree(d.e); return false; }

    u32 first = n ? alloc_chain(v, n) : 0;
    bool ok = !n || first;
    if (ok && n) ok = write_data(v, first, data, size);
    if (ok) {
        u8 *e = d.e + i * 32;
        set_clus(e, first);
        *(u32 *)(e + 28) = size;
        e[11] = 0x20;
        stamp(e);
        ok = dir_save(&d);
    }
    else if (first) free_chain(v, first);
    if (ok && old) {
        if (!wipe_open_text(v, old)) klog("storage: the old text of %s could not be wiped", name);
        free_chain(v, old);
    }
    kfree(d.e);
    return ok;
}

static bool file_delete(vol_t *v, u32 dclus, const char *name) {
    dir_t d;
    if (!dir_load(v, dclus, &d)) return false;
    int first, i = dir_find(&d, name, &first);
    if (i < 0) { kfree(d.e); return true; }
    u32 chain = ent_clus(v, d.e + i * 32);
    for (int k = first < 0 ? i : first; k <= i; k++) d.e[k * 32] = 0xE5;
    bool ok = dir_save(&d);
    if (ok && chain) {
        if (!wipe_open_text(v, chain)) klog("storage: the old text of %s could not be wiped", name);
        free_chain(v, chain);
    }
    kfree(d.e);
    return ok;
}

static char *file_read(vol_t *v, u8 *e, u32 *size) {
    u32 sz = *(u32 *)(e + 28), cs = v->spc * SECTOR, done = 0;
    if (sz > FILE_LIMIT || sz > (heap_total() - heap_used()) / 4) return NULL;
    char *data = kmalloc_try((usize)sz + cs);
    if (!data) return NULL;
    u32 total = sz / cs + (sz % cs != 0), first, count;
    for (u32 c = ent_clus(v, e); done < total; done += count) {
        if (next_run(v, &c, total - done, &first, &count) && rd(v, clus_lba(v, first), count * v->spc, data + done * cs)) continue;
        kfree(data);
        return NULL;
    }
    data[sz] = 0;
    *size = sz;
    return data;
}

static bool doc_write(vol_t *v, u32 dclus, const char *name, const char *data, u32 size) {
    if (!vault_ready()) return file_write(v, dclus, name, data, size);
    u32 total;
    char *sealed = vault_seal(name, data, size, &total);
    bool ok = sealed && file_write(v, dclus, name, sealed, total);
    kfree(sealed);
    return ok;
}

static char *doc_read(vol_t *v, u8 *e, const char *name, u32 *size) {
    char *data = file_read(v, e, size);
    if (!data || !vault_sealed(data, *size) || vault_open(name, data, size)) return data;
    kfree(data);
    return NULL;
}

#define BASE "GAMMA"
static vol_t *store;
static u32 docs_clus;
static char docs_place[64] = "DOCS";
static bool loading, shut, carry;
char storage_where[64] = "memory only";

static char skipped[SKIPPED_MAX][64];
static int nskipped;

static void skip_file(const char *name, const char *why) {
    klog("storage: %s was not loaded: %s", name, why);
    if (nskipped < SKIPPED_MAX) strlcpy(skipped[nskipped++], name, sizeof skipped[0]);
}

typedef struct { vol_t *v; int n; } load_t;
static bool load_cb(void *ctx, dir_t *d, const char *name, int idx, int first) {
    (void)first;
    load_t *l = ctx;
    u8 *e = d->e + idx * 32;
    if (e[11] & 0x18 || name[0] == '.') return false;
    if (strlen(name) >= sizeof skipped[0]) { skip_file(name, "its name is too long"); return false; }
    u32 size;
    char *data = doc_read(l->v, e, name, &size);
    if (!data) { skip_file(name, "it is damaged, too large or locked"); return false; }
    char path[96];
    snprintf(path, sizeof path, "docs/%s", name);
    if (fs_write(path, data, size)) l->n++;
    else skip_file(name, "there are too many files");
    kfree(data);
    return false;
}

static bool use_volume(vol_t *v, bool create, bool *made) {
    *made = false;
    char path[sizeof docs_place + sizeof BASE];
    snprintf(path, sizeof path, BASE "/%s", docs_place);
    i64 c = folder(v, path, create, made);
    if (c < 0) return false;
    store = v;
    docs_clus = (u32)c;
    snprintf(storage_where, sizeof storage_where, "%s, part%d (%s %s)", v->part->disk->name, v->part->index, v->fat32 ? "FAT32" : "FAT16", v->label);
    return true;
}

static void forget_docs(void) {
    for (int i = 0; i < FS_MAX; i++) {
        if (!fs_files[i].used || fs_files[i].folder != FS_DOCS) continue;
        vault_wipe(fs_files[i].data, fs_files[i].size);
        kfree(fs_files[i].data);
        memset(&fs_files[i], 0, sizeof fs_files[i]);
    }
}

static bool load_docs(int *count) {
    dir_t d;
    if (!dir_load(store, docs_clus, &d)) return false;
    load_t l = {store, 0};
    nskipped = 0;
    loading = true;
    forget_docs();
    dir_walk(&d, load_cb, &l);
    loading = false;
    kfree(d.e);
    *count = l.n;
    return true;
}

static vol_t *vols[PART_MAX];
static bool started;

static void stay_in_memory(void) {
    store = NULL;
    strlcpy(storage_where, "memory only", sizeof storage_where);
}

static bool ask_who(void) {
    if (!accounts_load()) return false;
    shut = true;
    klog("storage: the Documents on %s belong to %d account%s", storage_where, accounts_count(), accounts_count() == 1 ? "" : "s");
    return true;
}

static void find_home(void) {
    bool made = false;
    for (int i = 0; i < nparts && !store; i++) if (vols[i]) use_volume(vols[i], false, &made);
    for (int i = 0; i < nparts && !store; i++) if (vols[i] && !strcmp(vols[i]->label, "GAMMA2")) use_volume(vols[i], true, &made);
    if (!store) { klog("storage: no Gamma folder on any disk; Documents stay in memory (use 'usedisk' to pick one)"); return; }
    if (ask_who()) { forget_docs(); return; }
    if (made) {
        for (int i = 0; i < FS_MAX; i++) if (fs_files[i].used && fs_files[i].folder == FS_DOCS) doc_write(store, docs_clus, fs_files[i].name, fs_files[i].data, fs_files[i].size);
        klog("storage: made the Documents folder on %s", storage_where);
        return;
    }
    int n;
    if (load_docs(&n)) klog("storage: Documents on %s, %d files loaded, %d skipped", storage_where, n, nskipped);
    else { klog("storage: the folder on %s could not be read; it was left alone", storage_where); stay_in_memory(); }
}

void storage_init(void) {
    started = true;
    for (int i = 0; i < nparts; i++) if (!vols[i]) vols[i] = fat_mount(&parts[i]);
    find_home();
}

void storage_disk_new(disk_t *d) {
    if (!started) return;
    for (int i = 0; i < nparts; i++) if (parts[i].disk == d) vols[i] = fat_mount(&parts[i]);
    if (store) return;
    for (int i = 0; i < nparts; i++) {
        bool made;
        if (parts[i].disk != d || !vols[i] || !use_volume(vols[i], false, &made)) continue;
        bool mine = accounts_same_disk();
        if (!mine && account_number() >= 0) { stay_in_memory(); continue; }
        if (!mine && ask_who()) { carry = true; login_lock(); return; }
        if (!mine && shut) { stay_in_memory(); continue; }
        if (mine) {
            carry = true;
            wm_toast(storage_open(docs_place) ? "Your Documents are on the disk again." : "Your Documents could not be read from the disk.");
            return;
        }
        stay_in_memory();
        const char *why = storage_use(i);
        if (why) klog("storage: Documents stay in memory: %s", why);
        else wm_toast("Your Documents are now on the USB disk.");
        return;
    }
}

void storage_disk_gone(disk_t *d) {
    for (int i = 0; i < nparts; i++) {
        if (parts[i].disk != d || !vols[i]) continue;
        if (vols[i] == store) {
            stay_in_memory();
            klog("storage: the disk with the Documents was unplugged");
            wm_toast("The disk with your Documents was unplugged. Changes are kept in memory only.");
        }
        kfree(vols[i]);
        vols[i] = NULL;
    }
}

bool storage_ready(void) { return store != NULL; }

char *storage_note_read(const char *name, u32 *size) {
    bool made;
    dir_t d;
    i64 c = store ? folder(store, BASE, false, &made) : -1;
    if (c < 0 || !dir_load(store, (u32)c, &d)) return NULL;
    int i = dir_find(&d, name, NULL);
    char *data = i >= 0 && !(d.e[i * 32 + 11] & 0x10) ? file_read(store, d.e + i * 32, size) : NULL;
    kfree(d.e);
    return data;
}

bool storage_note_write(const char *name, const char *data, u32 size) {
    bool made;
    i64 c = store ? folder(store, BASE, true, &made) : -1;
    return c >= 0 && (data ? file_write(store, (u32)c, name, data, size) : file_delete(store, (u32)c, name));
}

static bool copy_keeping_both(const file_t *f);

bool storage_open(const char *place) {
    bool made;
    int n;
    if (!store) return false;
    strlcpy(docs_place, place, sizeof docs_place);
    if (!use_volume(store, true, &made)) return false;
    shut = false;
    for (int i = 0; carry && i < FS_MAX; i++) if (fs_files[i].used && fs_files[i].folder == FS_DOCS) copy_keeping_both(&fs_files[i]);
    carry = false;
    if (!load_docs(&n)) { shut = true; return false; }
    klog("storage: %d files loaded, %d skipped", n, nskipped);
    return true;
}

void storage_shut(void) {
    shut = true;
    strlcpy(docs_place, "DOCS", sizeof docs_place);
    forget_docs();
}

int storage_rewrite(void) {
    int failed = nskipped;
    for (int i = 0; i < FS_MAX; i++)
        if (fs_files[i].used && fs_files[i].folder == FS_DOCS && !doc_write(store, docs_clus, fs_files[i].name, fs_files[i].data, fs_files[i].size)) failed++;
    return failed;
}

static bool first_file(void *ctx, dir_t *d, const char *name, int idx, int first) {
    (void)first;
    if (d->e[idx * 32 + 11] & 0x18) return false;
    strlcpy(ctx, name, LONG_NAME);
    return true;
}

bool storage_empty(const char *place) {
    char path[sizeof docs_place + sizeof BASE], name[LONG_NAME];
    bool made, ok = true;
    snprintf(path, sizeof path, BASE "/%s", place);
    i64 c = store ? folder(store, path, false, &made) : -1;
    while (c >= 0 && ok) {
        dir_t d;
        if (!dir_load(store, (u32)c, &d)) return false;
        name[0] = 0;
        dir_walk(&d, first_file, name);
        kfree(d.e);
        if (!name[0]) break;
        ok = file_delete(store, (u32)c, name);
    }
    return ok;
}

bool storage_save(const char *name, const char *data, u32 size) {
    if (!store || loading) return true;
    if (shut) { klog("storage: %s was not saved: nobody is logged in", name); return false; }
    for (int i = 0; i < nskipped; i++) if (!strcasecmp(skipped[i], name)) { klog("storage: %s is already on the disk but could not be loaded, so it was not replaced", name); return false; }
    bool ok = doc_write(store, docs_clus, name, data, size);
    if (!ok) klog("storage: could not save %s", name);
    return ok;
}
bool storage_remove(const char *name) {
    if (!store) return true;
    return !shut && file_delete(store, docs_clus, name);
}

static bool same_on_disk(dir_t *d, int i, const file_t *f) {
    u32 size;
    char *old = doc_read(store, d->e + i * 32, f->name, &size);
    bool same = old && size == f->size && !memcmp(old, f->data, size);
    kfree(old);
    return same;
}

static bool copy_keeping_both(const file_t *f) {
    char name[80];
    strlcpy(name, f->name, sizeof name);
    const char *dot = strrchr(f->name, '.');
    int stem = dot ? (int)(dot - f->name) : (int)strlen(f->name);
    for (int n = 2; n < 100; n++) {
        dir_t d;
        if (!dir_load(store, docs_clus, &d)) return false;
        int i = dir_find(&d, name, NULL);
        bool same = i >= 0 && same_on_disk(&d, i, f);
        kfree(d.e);
        if (same) return true;
        if (i < 0) return strlen(name) < sizeof f->name && doc_write(store, docs_clus, name, f->data, f->size);
        snprintf(name, sizeof name, "%.*s-%d%s", stem, f->name, n, dot ? dot : "");
    }
    return false;
}

const char *storage_use(int part) {
    if (part < 0 || part >= nparts) return "there is no partition with that number (see disks)";
    if (!vols[part]) return "that partition is not FAT16 or FAT32";
    if (shut || accounts_count()) return "Documents that belong to an account stay on their disk";
    vol_t *old = store;
    u32 old_clus = docs_clus;
    char old_where[sizeof storage_where];
    strlcpy(old_where, storage_where, sizeof old_where);
    bool made, ok = use_volume(vols[part], true, &made);
    const char *why = ok ? NULL : "could not make the GAMMA\\DOCS folder there";
    for (int i = 0; ok && i < FS_MAX; i++)
        if (fs_files[i].used && fs_files[i].folder == FS_DOCS && !copy_keeping_both(&fs_files[i])) { ok = false; why = "not every file could be copied there, so nothing was changed"; }
    int n;
    if (ok && !load_docs(&n)) { ok = false; why = "the files there could not be read back"; }
    if (!ok) {
        store = old;
        docs_clus = old_clus;
        strlcpy(storage_where, old_where, sizeof storage_where);
        return why;
    }
    klog("storage: Documents moved to %s", storage_where);
    return NULL;
}

const char *storage_label(int part) { return part >= 0 && part < nparts && vols[part] ? vols[part]->label : ""; }

static void *look_mount(part_t *p) { return fat_mount(p); }
void *storage_volume(int part) { return part >= 0 && part < nparts ? vols[part] : NULL; }

typedef struct { vfs_entry_fn each; void *ctx; } look_t;
static bool look_cb(void *ctx, dir_t *d, const char *name, int idx, int first) {
    (void)first;
    look_t *l = ctx;
    const u8 *e = d->e + idx * 32;
    if (!(e[11] & 0x08) && strcmp(name, ".") && strcmp(name, "..")) l->each(l->ctx, name, e[11] & 0x10, *(u32 *)(e + 28));
    return false;
}

static bool look_list(void *volume, const char *path, vfs_entry_fn each, void *ctx) {
    bool made;
    dir_t d;
    while (*path == '/') path++;
    i64 c = folder(volume, path, false, &made);
    if (c < 0 || !dir_load(volume, (u32)c, &d)) return false;
    dir_walk(&d, look_cb, &(look_t){each, ctx});
    kfree(d.e);
    return true;
}

#define PLACE_MAX 200
static const char *split_path(const char *path, char *place) {
    while (*path == '/') path++;
    const char *name = strrchr(path, '/');
    if (strlen(path) >= PLACE_MAX) return NULL;
    strlcpy(place, name ? path : "", name ? (int)(name - path) + 1 : 1);
    return name ? name + 1 : path;
}

bool fat_put(void *volume, const char *path, const char *data, u32 size) {
    char place[PLACE_MAX];
    bool made;
    const char *name = split_path(path, place);
    i64 c = name ? folder(volume, place, true, &made) : -1;
    return c >= 0 && file_write(volume, (u32)c, name, data, size);
}

static char *look_load(void *volume, const char *path, u32 *size) {
    char place[PLACE_MAX];
    bool made;
    dir_t d;
    const char *name = split_path(path, place);
    if (!name) return NULL;
    i64 c = folder(volume, place, false, &made);
    if (c < 0 || !dir_load(volume, (u32)c, &d)) return NULL;
    int i = dir_find(&d, name, NULL);
    char *data = i >= 0 && !(d.e[i * 32 + 11] & 0x10) ? file_read(volume, d.e + i * 32, size) : NULL;
    kfree(d.e);
    return data;
}

const vfs_driver_t fat_driver = {"FAT", look_mount, look_list, look_load};
