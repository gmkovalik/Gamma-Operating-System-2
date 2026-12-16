#include "install.h"
#include "vfs.h"
#include "accounts.h"

#define SECTOR 512
#define BOOT_SIGN 0x47414D4Du
#define BOOT_SIGN_AT 440
#define TABLE_AT 446
#define TABLE_SIZE 64
#define LOADER_SECTORS 5
#define COUNT_AT (SECTOR + 4)
#define PART_START 8192
#define PART_LEAST 131072
#define GPT_COPY 33
#define EFI_KIND 0xEF
#define EFI_FILE "EFI/BOOT/BOOTX64.EFI"
#define HOME "GAMMA"
#define RESERVED 32
#define FATS 2
#define CHUNK 128
#define PATH_LONG 200
#define COPY_MAX 600
#define DEPTH_MAX 4

typedef enum { IDLE, CLEAR, FORMAT, EFI, FILES, BOOT, TABLE } phase_t;
static const char *const doing[] = {"", "Preparing the disk", "Making the file system", "Copying the 64-bit edition", "Copying Documents and accounts", "Copying the 32-bit edition", "Finishing"};

typedef struct { char path[PATH_LONG]; } item_t;

static struct {
    phase_t phase;
    install_how_t how;
    disk_t *from, *to;
    u32 from_serial, to_serial;
    int from_part, to_part;
    part_t fresh;
    u32 spc, fat_size, at, boot_sectors;
    void *volume;
    item_t *items;
    int count, next;
    bool too_many;
    u8 *buf;
    const char *problem;
} job;

static bool read_start(disk_t *d, u8 *b, u32 *sectors) {
    if (d->sectors <= PART_START || !disk_read(d, 0, 2, b)) return false;
    *sectors = LOADER_SECTORS + *(u32 *)(b + COUNT_AT);
    return *(u32 *)(b + BOOT_SIGN_AT) == BOOT_SIGN && *(u16 *)(b + SECTOR - 2) == 0xAA55 && *sectors > LOADER_SECTORS && *sectors <= PART_START;
}

static int home_part(disk_t *d) {
    for (int i = 0; i < nparts; i++) if (parts[i].disk == d && parts[i].start == PART_START && !strcmp(storage_label(i), "GAMMA2")) return i;
    return -1;
}

bool install_has_gamma(disk_t *d) {
    static struct { u32 serial; bool has; } known[DISK_MAX];
    u8 b[SECTOR * 2];
    u32 sectors;
    int i = d - disks;
    if (!d->read || home_part(d) < 0) return false;
    if (known[i].serial != d->serial) { known[i].serial = d->serial; known[i].has = read_start(d, b, &sectors); }
    return known[i].has;
}

static disk_t *find_source(disk_t *to) {
    for (int usb = 1; usb >= 0; usb--)
        for (int i = 0; i < ndisks; i++)
            if (&disks[i] != to && disks[i].removable == usb && install_has_gamma(&disks[i])) return &disks[i];
    return NULL;
}

const char *install_refused(disk_t *d, install_how_t how) {
    if (job.phase != IDLE) return "Gamma is already being installed.";
    if (accounts_count() && !account_may_manage()) return "Only an administrator can install Gamma.";
    if (!d || !d->read) return "That disk is not there any more.";
    if (!d->write) return "Gamma cannot write to this disk.";
    if (!find_source(d)) return "This is the only disk with Gamma. Start Gamma from a USB stick to install it here.";
    if (how == INSTALL_UPDATE && !install_has_gamma(d)) return "There is no Gamma on this disk to update.";
    if (how == INSTALL_ERASE && d->sectors < PART_START + PART_LEAST) return "This disk is too small. Gamma needs 68 MB.";
    return NULL;
}

static bool still_there(void) { return job.from->serial == job.from_serial && job.to->serial == job.to_serial && job.from->read && job.to->read; }

static void stop(const char *why) {
    if (why) klog("install: stopped: %s", why);
    kfree(job.volume);
    kfree(job.items);
    kfree(job.buf);
    memset(&job, 0, sizeof job);
    job.problem = why;
}

static u32 cluster_size(u32 sectors) {
    u32 spc = 1;
    while (spc < 64 && sectors / spc > 4u << 20) spc *= 2;
    return spc;
}

static void plan_disk(void) {
    u64 most = MIN(job.to->sectors, (u64)0xFFFFFFFF);
    u32 sectors = (u32)most - PART_START;
    job.fresh = (part_t){.disk = job.to, .start = PART_START, .count = sectors};
    job.spc = cluster_size(sectors);
    u32 clusters = (sectors - RESERVED) / job.spc;
    job.fat_size = (u32)(((u64)(clusters + 2) * 4 + SECTOR - 1) / SECTOR);
}

const char *install_begin(disk_t *d, install_how_t how) {
    u8 b[SECTOR * 2];
    const char *why = install_refused(d, how);
    if (why) return why;
    stop(NULL);
    job.from = find_source(d);
    job.to = d;
    job.from_serial = job.from->serial;
    job.to_serial = d->serial;
    job.from_part = home_part(job.from);
    job.to_part = home_part(d);
    job.how = how;
    job.buf = kmalloc_try(CHUNK * SECTOR);
    job.items = kmalloc_try(COPY_MAX * sizeof *job.items);
    if (!job.buf || !job.items) { stop(NULL); return "There is not enough memory."; }
    if (!read_start(job.from, b, &job.boot_sectors)) { stop(NULL); return "The disk with Gamma could not be read."; }
    if (how == INSTALL_ERASE) plan_disk();
    job.phase = how == INSTALL_ERASE ? CLEAR : EFI;
    klog("install: %s %s from %s", how == INSTALL_ERASE ? "erasing and installing on" : "updating", d->name, job.from->name);
    return NULL;
}

static const char *clear_disk(void) {
    memset(job.buf, 0, CHUNK * SECTOR);
    storage_disk_gone(job.to);
    disk_forget_parts(job.to);
    bool ok = disk_write(job.to, 0, LOADER_SECTORS, job.buf) && disk_write(job.to, job.to->sectors - GPT_COPY, GPT_COPY, job.buf);
    job.phase = FORMAT;
    job.at = 0;
    return ok ? NULL : "The disk could not be written.";
}

static void boot_record(u8 *b) {
    memset(b, 0, SECTOR);
    memcpy(b, "\xEB\x58\x90GAMMA2  ", 11);
    *(u16 *)(b + 11) = SECTOR;
    b[13] = job.spc;
    *(u16 *)(b + 14) = RESERVED;
    b[16] = FATS;
    b[21] = 0xF8;
    *(u16 *)(b + 24) = 63;
    *(u16 *)(b + 26) = 255;
    *(u32 *)(b + 28) = PART_START;
    *(u32 *)(b + 32) = (u32)job.fresh.count;
    *(u32 *)(b + 36) = job.fat_size;
    *(u32 *)(b + 44) = 2;
    *(u16 *)(b + 48) = 1;
    *(u16 *)(b + 50) = 6;
    b[64] = 0x80;
    b[66] = 0x29;
    *(u32 *)(b + 67) = (u32)now_ms() ^ (u32)job.to->sectors;
    memcpy(b + 71, "GAMMA2     FAT32   ", 19);
    *(u16 *)(b + 510) = 0xAA55;
}

static void count_record(u8 *b) {
    memset(b, 0, SECTOR);
    *(u32 *)b = 0x41615252;
    *(u32 *)(b + 484) = 0x61417272;
    *(u32 *)(b + 488) = 0xFFFFFFFF;
    *(u32 *)(b + 492) = 0xFFFFFFFF;
    *(u16 *)(b + 510) = 0xAA55;
}

static bool first_sectors(void) {
    u8 *b = job.buf;
    memset(b, 0, CHUNK * SECTOR);
    for (int copy = 0; copy <= 6; copy += 6) { boot_record(b + copy * SECTOR); count_record(b + (copy + 1) * SECTOR); }
    if (!disk_write(job.to, PART_START, RESERVED, b)) return false;
    memset(b, 0, RESERVED * SECTOR);
    u32 *fat = (u32 *)b;
    fat[0] = 0x0FFFFFF8;
    fat[1] = fat[2] = 0x0FFFFFFF;
    for (int i = 0; i < FATS; i++) if (!disk_write(job.to, PART_START + RESERVED + (u64)i * job.fat_size, 1, b)) return false;
    memset(b, 0, SECTOR);
    memcpy(b, "GAMMA2     ", 11);
    b[11] = 0x08;
    return disk_write(job.to, PART_START + RESERVED + (u64)FATS * job.fat_size, 1, b);
}

static const char *format_disk(void) {
    u32 total = RESERVED + FATS * job.fat_size + job.spc;
    if (job.at < total) {
        u32 n = MIN(total - job.at, (u32)CHUNK);
        memset(job.buf, 0, n * SECTOR);
        if (!disk_write(job.to, PART_START + job.at, n, job.buf)) return "The disk could not be written.";
        job.at += n;
        return NULL;
    }
    if (!first_sectors()) return "The disk could not be written.";
    job.volume = fat_driver.mount(&job.fresh);
    job.phase = EFI;
    return job.volume ? NULL : "The new file system could not be read back.";
}

static void *target(void) { return job.how == INSTALL_ERASE ? job.volume : storage_volume(job.to_part); }

static const char *copy_file(const char *path) {
    u32 size, again;
    void *from = storage_volume(job.from_part), *to = target();
    if (!from || !to) return "A disk was unplugged.";
    char *data = fat_driver.load(from, path, &size);
    if (!data) { klog("install: %s could not be read", path); return "A file on the disk with Gamma could not be read."; }
    char *check = NULL;
    const char *why = fat_put(to, path, data, size) ? NULL : "A file could not be written. The disk may be full.";
    if (!why) {
        check = fat_driver.load(to, path, &again);
        if (!check || again != size || memcmp(check, data, size)) why = "The disk did not keep what was written to it.";
    }
    if (why) klog("install: %s: %s", path, why);
    kfree(check);
    kfree(data);
    return why;
}

typedef struct { const char *above; int depth; } level_t;

static void collect(void *ctx, const char *name, bool is_folder, u32 size) {
    (void)size;
    const level_t *l = ctx;
    if (job.count == COPY_MAX || strlen(l->above) + strlen(name) + 2 > PATH_LONG) { job.too_many = true; return; }
    item_t *at = &job.items[job.count];
    snprintf(at->path, sizeof at->path, "%s/%s", l->above, name);
    if (!is_folder) { job.count++; return; }
    char path[PATH_LONG];
    strlcpy(path, at->path, sizeof path);
    if (l->depth == DEPTH_MAX) { job.too_many = true; return; }
    fat_driver.list(storage_volume(job.from_part), path, collect, &(level_t){path, l->depth + 1});
}

static const char *copy_efi(void) {
    const char *why = copy_file(EFI_FILE);
    if (why) return why;
    job.at = 0;
    job.phase = job.how == INSTALL_ERASE ? FILES : BOOT;
    if (job.how == INSTALL_UPDATE) return NULL;
    fat_driver.list(storage_volume(job.from_part), HOME, collect, &(level_t){HOME, 0});
    return job.too_many ? "There are too many Documents to copy." : NULL;
}

static const char *copy_next(void) {
    if (job.next < job.count) return copy_file(job.items[job.next++].path);
    job.phase = BOOT;
    return NULL;
}

static const char *copy_boot(void) {
    if (!job.at) job.at = 1;
    u32 n = MIN(job.boot_sectors - job.at, (u32)CHUNK / 2);
    u8 *check = job.buf + CHUNK / 2 * SECTOR;
    if (!disk_read(job.from, job.at, n, job.buf)) return "The disk with Gamma could not be read.";
    if (!disk_write(job.to, job.at, n, job.buf)) return "The disk could not be written.";
    if (!disk_read(job.to, job.at, n, check) || memcmp(job.buf, check, n * SECTOR)) return "The disk did not keep what was written to it.";
    job.at += n;
    if (job.at == job.boot_sectors) job.phase = TABLE;
    return NULL;
}

static const char *write_table(void) {
    u8 *b = job.buf, old[SECTOR];
    if (!disk_read(job.from, 0, 1, b) || !disk_read(job.to, 0, 1, old)) return "A disk could not be read.";
    if (job.how == INSTALL_UPDATE) memcpy(b + TABLE_AT, old + TABLE_AT, TABLE_SIZE);
    else {
        u8 *row = b + TABLE_AT;
        memset(row, 0, TABLE_SIZE);
        memcpy(row, (u8[]){0x80, 0xFE, 0xFF, 0xFF, EFI_KIND, 0xFE, 0xFF, 0xFF}, 8);
        *(u32 *)(row + 8) = PART_START;
        *(u32 *)(row + 12) = (u32)job.fresh.count;
    }
    if (!disk_write(job.to, 0, 1, b)) return "The disk could not be written.";
    disk_t *to = job.to;
    bool erased = job.how == INSTALL_ERASE;
    klog("install: Gamma is on %s, %d files copied", to->name, job.count);
    stop(NULL);
    if (erased) { disk_renew(to); disk_scan_parts(to); storage_disk_new(to); }
    return NULL;
}

bool install_step(void) {
    static const char *(*const work[])(void) = {NULL, clear_disk, format_disk, copy_efi, copy_next, copy_boot, write_table};
    if (job.phase == IDLE) return false;
    const char *why = still_there() ? work[job.phase]() : "A disk was unplugged.";
    if (why) stop(why);
    return job.phase != IDLE;
}

void install_cancel(void) { if (job.phase != IDLE) stop("It was closed before it had finished."); }
bool install_running(void) { return job.phase != IDLE; }
const char *install_doing(void) { return doing[job.phase]; }
const char *install_problem(void) { return job.problem; }

int install_percent(void) {
    static const u8 from[] = {100, 0, 1, 40, 50, 70, 99}, span[] = {0, 1, 39, 10, 20, 29, 1};
    u32 part = 0, whole = 1;
    if (job.phase == FORMAT) { part = job.at; whole = RESERVED + FATS * job.fat_size + job.spc; }
    if (job.phase == FILES) { part = job.next; whole = MAX(job.count, 1); }
    if (job.phase == BOOT) { part = job.at; whole = job.boot_sectors; }
    return from[job.phase] + (int)((u64)span[job.phase] * MIN(part, whole) / whole);
}
