#include "host.h"
#include "../kernel/fat.c"

static u64 fake_ms;
static u64 fake_clock(void) { return fake_ms += 100; }
#define now_ms fake_clock
#include "../kernel/accounts.c"
#undef now_ms

void *fopen(const char *n, const char *m);
usize fread(void *p, usize a, usize b, void *f);
usize fwrite(const void *p, usize a, usize b, void *f);
int fclose(void *f);

static u8 *image;
static u64 sectors;
static int writes_left = -1, reads_left = -1;
static u64 part_start, part_end;
static int outside;
disk_t disks[DISK_MAX];
part_t parts[PART_MAX];
int nparts;

bool disk_read(disk_t *d, u64 lba, u32 n, void *buf) {
    (void)d;
    if (lba + n > sectors || reads_left == 0) return false;
    if (reads_left > 0) reads_left--;
    memcpy(buf, image + lba * 512, n * 512);
    return true;
}
bool disk_write(disk_t *d, u64 lba, u32 n, const void *buf) {
    (void)d;
    if (lba < part_start || lba + n > part_end) { outside++; return false; }
    if (writes_left == 0) return false;
    if (writes_left > 0) writes_left--;
    memcpy(image + lba * 512, buf, n * 512);
    return true;
}
u64 heap_total(void) { return 1ull << 30; }
u64 heap_used(void) { return 0; }
void wm_toast(const char *m) { (void)m; }
const char *const gp_builtin_files[][2] = {{0, 0}};

static void load_image(const char *name) {
    void *f = fopen(name, "rb");
    if (!f) { printf("missing %s\n", name); exit(2); }
    free(image);
    image = malloc(80 << 20);
    sectors = fread(image, 512, (80 << 20) / 512, f);
    fclose(f);
    strlcpy(disks[0].name, "test0", 16);
    disks[0].sectors = sectors;
    parts[0] = (part_t){.disk = &disks[0], .start = 64, .count = sectors - 128};
    part_start = 64;
    part_end = sectors - 64;
    nparts = 1;
}
static void save_image(const char *name) {
    void *f = fopen(name, "wb");
    fwrite(image, 512, sectors, f);
    fclose(f);
}
static void forget_mounts(void) {
    store = NULL;
    started = false;
    nskipped = 0;
    for (int i = 0; i < PART_MAX; i++) { kfree(vols[i]); vols[i] = NULL; }
}

static void restart(void) {
    forget_docs();
    memset(fs_files, 0, sizeof fs_files);
    forget_mounts();
    fs_init();
    storage_init();
}
static bool holds(const char *path, const char *text) { file_t *f = fs_find(path); return f && f->size == strlen(text) && !memcmp(f->data, text, f->size); }

static void ordinary_use(const char *label) {
    printf("-- %s\n", label);
    u8 *before = malloc(sectors * 512);
    memcpy(before, image, sectors * 512);
    strlcpy(parts[0].kind, "", 2);
    vol_t *v = fat_mount(&parts[0]);
    CHECK("mounting writes nothing", v && !memcmp(before, image, sectors * 512));
    free(before);
    restart();
    CHECK("no folder: memory only", !storage_ready());
    CHECK("usedisk makes the folder", !storage_use(0) && storage_ready());
    CHECK("save", fs_write("docs/one.txt", "first", 5));
    CHECK("accents in names", fs_write("docs/caf\xC3\xA9 \xCE\x93.txt", "x", 1));
    CHECK("another accent is another file", fs_write("docs/caf\xC3\xA8 \xCE\x93.txt", "y", 1));
    restart();
    CHECK("back after a restart", holds("docs/one.txt", "first"));
    CHECK("accented names come back", holds("docs/caf\xC3\xA9 \xCE\x93.txt", "x") && holds("docs/caf\xC3\xA8 \xCE\x93.txt", "y"));
    CHECK("delete", fs_delete("docs/readme.txt"));
    CHECK("empty file", fs_write("docs/empty.txt", "", 0));
    restart();
    CHECK("deleted starter file stays deleted", !fs_find("docs/readme.txt"));
    CHECK("empty file comes back", holds("docs/empty.txt", ""));
}

static void failing_disk(void) {
    char *big = malloc(300000);
    memset(big, 'b', 300000);
    int lost = 0, finished = 0;
    u8 *good = malloc(sectors * 512);
    memcpy(good, image, sectors * 512);
    for (int n = 0; n < 120; n++) {
        memcpy(image, good, sectors * 512);
        restart();
        if (!holds("docs/one.txt", "first")) { lost++; break; }
        writes_left = n;
        bool ok = fs_write("docs/one.txt", big, 300000) != NULL;
        writes_left = -1;
        restart();
        file_t *f = fs_find("docs/one.txt");
        bool is_new = f && f->size == 300000 && !memcmp(f->data, big, 300000);
        if (!is_new && !holds("docs/one.txt", "first")) lost++;
        if (ok && !is_new) lost++;
        finished += ok;
    }
    memcpy(image, good, sectors * 512);
    free(good);
    CHECK("some saves finished and some were cut off", finished > 3 && finished < 118);
    CHECK("disk failing after any number of writes never loses a file", !lost);

    restart();
    int n = 0;
    char name[40];
    for (; n < 600; n++) { snprintf(name, sizeof name, "docs/fill%d.bin", n); if (!fs_write(name, big, 300000)) break; }
    char *other = malloc(300000);
    memset(other, 'c', 300000);
    fs_write("docs/fill0.bin", other, 300000);
    restart();
    file_t *f = fs_find("docs/fill0.bin");
    CHECK("the disk really was full", n > 5 && n < 600);
    CHECK("full disk keeps the old version", f && f->size == 300000 && (f->data[5] == 'b' || f->data[5] == 'c'));
    for (int i = 0; i <= n; i++) { snprintf(name, sizeof name, "docs/fill%d.bin", i); fs_delete(name); }
    free(big);
    free(other);

    for (int k = 0; k < 60; k++) {
        reads_left = k;
        memset(fs_files, 0, sizeof fs_files);
        forget_mounts();
        fs_init();
        storage_init();
        fs_write("docs/one.txt", "replaced", 8);
        reads_left = -1;
        restart();
        if (!holds("docs/one.txt", "first") && !holds("docs/one.txt", "replaced")) { CHECK("read errors never lose files", false); return; }
        fs_write("docs/one.txt", "first", 5);
    }
    CHECK("read errors never lose files", true);
}

static void hostile_disk(void) {
    u8 *good = malloc(sectors * 512);
    memcpy(good, image, sectors * 512);
    u32 seed = 99;
    for (int k = 0; k < 4000; k++) {
        memcpy(image + 64 * 512, good + 64 * 512, 512 * 4000);
        for (int j = 0; j < 12; j++) {
            seed = seed * 1103515245 + 12345;
            u32 area = j < 4 ? 64 : 4000;
            u32 at = 64 * 512 + (seed >> 4) % (area == 64 ? 100 : 512 * 2400);
            image[at] = seed >> 24;
        }
        restart();
        if (storage_ready()) { fs_write("docs/new.txt", "hello", 5); fs_delete("docs/one.txt"); }
    }
    memcpy(image, good, sectors * 512);
    free(good);
    CHECK("4,000 damaged disks survived", true);
    CHECK("nothing written outside the partition", !outside);
}

static bool on_disk(const char *text) {
    int n = strlen(text);
    for (u64 at = 0; at + n < sectors * 512; at++) if (image[at] == (u8)text[0] && !memcmp(image + at, text, n)) return true;
    return false;
}

static void nobody(void) { count = 0; me = -1; wrong = 0; wait_until = 0; vault_use(NULL); shut = carry = false; strlcpy(docs_place, "DOCS", sizeof docs_place); }
static void turn_on(void) { nobody(); restart(); }

#define ADA "secret of ada, 1815"
#define BOB "secret of bob, 1990"
static void two_people(void) {
    u8 key[32], salt[16] = "0123456789abcde";
    vault_stretch("password", salt, 2, key);
    u8 again[32];
    vault_stretch("passwore", salt, 2, again);
    CHECK("another password gives another key", memcmp(key, again, 32));

    turn_on();
    fs_write("docs/diary.txt", ADA, strlen(ADA));
    CHECK("before: the diary is readable on the disk", on_disk(ADA));
    CHECK("short passwords are refused", account_add("ada", "short", true));
    CHECK("bad names are refused", account_add("../ada", "long enough", true) && account_add("a|b", "long enough", true) && account_add("", "long enough", true));
    CHECK("ada gets an account", !account_add("ada", "correct horse", false) && account_may_manage());
    CHECK("the diary is not readable on the disk any more", !on_disk(ADA));
    CHECK("ada still reads it", holds("docs/diary.txt", ADA));
    CHECK("the password is not on the disk", !on_disk("correct horse"));

    turn_on();
    CHECK("after a start nobody is logged in and nothing is shown", accounts_count() == 1 && me < 0 && !fs_find("docs/diary.txt"));
    CHECK("nothing can be saved then", !fs_write("docs/x.txt", "x", 1));
    CHECK("a wrong password is refused", account_enter(0, "correct horsf") && !fs_find("docs/diary.txt"));
    CHECK("the right one works", !account_enter(0, "correct horse") && holds("docs/diary.txt", ADA));

    CHECK("bob gets an account", !account_add("bob", "battery staple", false));
    CHECK("the same name twice is refused", account_add("BOB", "battery staple", false));
    account_leave();
    CHECK("logging out takes the files away", !fs_find("docs/diary.txt"));
    CHECK("bob cannot use ada's password", account_enter(1, "correct horse"));
    CHECK("bob logs in and sees none of it", !account_enter(1, "battery staple") && !fs_find("docs/diary.txt"));
    CHECK("bob writes a diary too", fs_write("docs/diary.txt", BOB, strlen(BOB)) && !on_disk(BOB));
    CHECK("bob may not add or remove accounts", account_add("eve", "long enough", true) && account_remove("ada", "battery staple"));
    CHECK("bob cannot move the Documents", storage_use(0));
    account_leave();
    CHECK("ada finds only her own", !account_enter(0, "correct horse") && holds("docs/diary.txt", ADA));

    CHECK("a new password needs the old one", account_password("wrong wrong", "new password"));
    CHECK("ada changes her password", !account_password("correct horse", "new password"));
    turn_on();
    CHECK("the old one is dead", account_enter(0, "correct horse"));
    CHECK("the new one works", !account_enter(0, "new password") && holds("docs/diary.txt", ADA));

    for (int i = 0; i < FREE_TRIES; i++) account_enter(0, "guess guess");
    CHECK("after three wrong passwords even the right one has to wait", starts_with(account_enter(0, "new password"), "Too many"));
    fake_ms += WAIT_MS << WAIT_DOUBLINGS;
    CHECK("then it works again", !account_enter(0, "new password"));

    u8 *good = malloc(sectors * 512);
    memcpy(good, image, sectors * 512);
    bool found = false;
    for (u64 at = 0; at + 8 < sectors * 512; at += 512) if (!memcmp(image + at, "GAMMALCK", 8)) { image[at + 45] ^= 1; found = true; }
    turn_on();
    account_enter(0, "new password");
    CHECK("a changed locked file is noticed and not loaded", found && !fs_find("docs/diary.txt"));
    CHECK("and it is not replaced", !fs_write("docs/diary.txt", "x", 1));
    memcpy(image, good, sectors * 512);
    for (u64 at = 0; at + 40 < sectors * 512; at++) if (!memcmp(image + at, "bob|0|", 6)) image[at + 4] = '1';
    turn_on();
    CHECK("making bob an administrator on the disk locks him out", account_enter(1, "battery staple"));
    memcpy(image, good, sectors * 512);
    free(good);
    fake_ms += WAIT_MS << WAIT_DOUBLINGS;

    turn_on();
    account_enter(0, "new password");
    CHECK("bob is removed", !account_remove("bob", "new password") && accounts_count() == 1);
    CHECK("ada switches accounts off", !account_remove("ada", "new password") && !accounts_count());
    turn_on();
    CHECK("then the diary opens without a password", holds("docs/diary.txt", ADA) && !accounts_count());
}

static void power_cuts(void) {
    u8 *good = malloc(sectors * 512);
    int lost = 0, made = 0, not_made = 0;
    memcpy(good, image, sectors * 512);
    for (int n = 0; n < 140; n += 3) {
        memcpy(image, good, sectors * 512);
        turn_on();
        writes_left = n;
        account_add("ada", "correct horse", true);
        writes_left = -1;
        turn_on();
        if (accounts_count()) { made++; if (account_enter(0, "correct horse")) lost++; }
        else not_made++;
        if (!holds("docs/diary.txt", ADA)) lost++;
    }
    CHECK("power cuts came before and after the account existed", made > 3 && not_made > 0);
    CHECK("power cuts while an account is made never lose a file", !lost);

    memcpy(image, good, sectors * 512);
    turn_on();
    account_add("ada", "correct horse", true);
    u8 *with = malloc(sectors * 512);
    memcpy(with, image, sectors * 512);
    for (int n = lost = 0; n < 60; n += 2) {
        memcpy(image, with, sectors * 512);
        turn_on();
        account_enter(0, "correct horse");
        writes_left = n;
        bool changed = !account_password("correct horse", "new password");
        writes_left = -1;
        turn_on();
        bool old = !account_enter(0, "correct horse"), fresh = !old && !account_enter(0, "new password");
        if ((!old && !fresh) || (changed && !fresh) || !holds("docs/diary.txt", ADA)) lost++;
    }
    CHECK("power cuts while the password changes never lock ada out", !lost);
    for (int n = lost = 0; n < 140; n += 3) {
        memcpy(image, with, sectors * 512);
        turn_on();
        account_enter(0, "correct horse");
        writes_left = n;
        account_remove("ada", "correct horse");
        writes_left = -1;
        turn_on();
        if (accounts_count()) account_enter(0, "correct horse");
        if (!holds("docs/diary.txt", ADA)) lost++;
    }
    CHECK("power cuts while accounts are switched off never lose a file", !lost);
    memcpy(image, good, sectors * 512);
    free(good);
    free(with);
    turn_on();
    fs_delete("docs/diary.txt");
}

int main(int argc, char **argv) {
    for (int i = 1; i < argc; i++) {
        load_image(argv[i]);
        ordinary_use(argv[i]);
        failing_disk();
        two_people();
        power_cuts();
        char out[200];
        snprintf(out, sizeof out, "%s.after", argv[i]);
        save_image(out);
        hostile_disk();
    }
    printf("%d failed\n", test_failures);
    return test_failures;
}
