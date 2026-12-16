#include "accounts.h"
#include "crypto.h"
#include "vault.h"

#define FILE_NOW "ACCOUNTS"
#define FILE_COPY "ACCOUNTS.OLD"
#define HEAD "gamma-accounts 1\n"
#define LINE_MAX 400
#define ROUNDS_MIN 100000u
#define ROUNDS_MAX 5000000u
#define ROUNDS_TRIAL 10000u
#define STRETCH_MS 500
#define FREE_TRIES 3
#define WAIT_MS 5000
#define WAIT_DOUBLINGS 6
#define SECRETS (VAULT_NONCE + VAULT_TAG + VAULT_KEY)

typedef struct {
    char name[NAME_SIZE], place[48];
    bool manager;
    u32 rounds;
    u8 salt[VAULT_SALT], box[SECRETS];
} account_t;

static account_t list[ACCOUNTS_MAX];
static int count, me = -1, wrong;
static u64 wait_until;

int accounts_count(void) { return count; }
const char *account_name(int i) { return i >= 0 && i < count ? list[i].name : ""; }
bool account_rules(int i) { return i >= 0 && i < count && list[i].manager; }
int account_number(void) { return me; }
const char *account_now(void) { return me >= 0 ? list[me].name : "gamma"; }
bool account_may_manage(void) { return !count || account_rules(me); }

static int digit(char c) { return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1; }

static bool from_hex(const char *s, int len, u8 *out, int n) {
    if (len != n * 2) return false;
    for (int i = 0; i < n; i++) {
        int hi = digit(s[i * 2]), lo = digit(s[i * 2 + 1]);
        if (hi < 0 || lo < 0) return false;
        out[i] = hi << 4 | lo;
    }
    return true;
}

static void to_hex(const u8 *in, int n, char *out) { for (int i = 0; i < n; i++) snprintf(out + i * 2, 3, "%02x", in[i]); }

static bool name_fits(const char *s) {
    int n = strlen(s);
    for (int i = 0; i < n; i++) if (!isalnum(s[i]) || (u8)s[i] > 126) return false;
    return n > 0 && n < NAME_SIZE;
}

static bool place_fits(const char *s) { return !strcmp(s, "DOCS") || (starts_with(s, "HOME/") && name_fits(s + 5)); }

static bool read_line(const char *line, int len, account_t *a) {
    enum { NAME, MANAGER, PLACE, ROUNDS, SALT, BOX, PARTS };
    char part[PARTS][SECRETS * 2 + 1];
    for (int i = 0; i < PARTS; i++) {
        int n = 0;
        while (n < len && line[n] != '|') n++;
        if (n >= (int)sizeof part[0] || (n == len) != (i == PARTS - 1)) return false;
        memcpy(part[i], line, n);
        part[i][n] = 0;
        line += n + 1;
        len -= n + 1;
    }
    i64 rounds = atoi64(part[ROUNDS]);
    if (!name_fits(part[NAME]) || !place_fits(part[PLACE]) || rounds < ROUNDS_MIN || rounds > ROUNDS_MAX) return false;
    memset(a, 0, sizeof *a);
    strlcpy(a->name, part[NAME], sizeof a->name);
    strlcpy(a->place, part[PLACE], sizeof a->place);
    a->manager = !strcmp(part[MANAGER], "1");
    a->rounds = (u32)rounds;
    return from_hex(part[SALT], strlen(part[SALT]), a->salt, sizeof a->salt) && from_hex(part[BOX], strlen(part[BOX]), a->box, sizeof a->box);
}

static bool read_list(const char *file) {
    u32 size, bad = 0;
    char *text = storage_note_read(file, &size);
    count = 0;
    if (!text) return false;
    bool good = starts_with(text, HEAD);
    for (u32 at = sizeof HEAD - 1; good && at < size;) {
        u32 len = 0;
        while (at + len < size && text[at + len] != '\n') len++;
        if (count < ACCOUNTS_MAX && read_line(text + at, len, &list[count])) count++;
        else bad++;
        at += len + 1;
    }
    kfree(text);
    if (bad || !good) klog("accounts: %s is damaged", file);
    return count && !bad;
}

bool accounts_load(void) {
    account_t *before = kmalloc(sizeof list);
    int had = count;
    memcpy(before, list, sizeof list);
    bool found = read_list(FILE_NOW) || read_list(FILE_COPY) || (read_list(FILE_NOW), count > 0);
    if (found) { me = -1; vault_use(NULL); }
    else { memcpy(list, before, sizeof list); count = had; }
    kfree(before);
    return found;
}

bool accounts_same_disk(void) {
    u32 size;
    char box[SECRETS * 2 + 1], *text = storage_note_read(FILE_NOW, &size);
    to_hex(list[MAX(me, 0)].box, SECRETS, box);
    bool same = me >= 0 && text && strstr(text, box);
    kfree(text);
    return same;
}

static bool save_list(void) {
    if (!count) return storage_note_write(FILE_NOW, NULL, 0) && storage_note_write(FILE_COPY, NULL, 0);
    char *text = kmalloc(sizeof HEAD + count * LINE_MAX);
    int n = snprintf(text, sizeof HEAD, "%s", HEAD);
    for (int i = 0; i < count; i++) {
        char salt[VAULT_SALT * 2 + 1], box[SECRETS * 2 + 1];
        to_hex(list[i].salt, VAULT_SALT, salt);
        to_hex(list[i].box, SECRETS, box);
        n += snprintf(text + n, LINE_MAX, "%s|%d|%s|%u|%s|%s\n", list[i].name, list[i].manager, list[i].place, list[i].rounds, salt, box);
    }
    bool ok = storage_note_write(FILE_NOW, text, n) && storage_note_write(FILE_COPY, text, n);
    kfree(text);
    return ok;
}

static u32 rounds_here(void) {
    u8 salt[VAULT_SALT] = {0}, key[VAULT_KEY];
    u64 began = now_ms();
    vault_stretch("", salt, ROUNDS_TRIAL, key);
    u32 took = MAX((u32)(now_ms() - began), 1u);
    return CLAMP(ROUNDS_TRIAL / took * STRETCH_MS, ROUNDS_MIN, ROUNDS_MAX);
}

static int known_part(const account_t *a, u8 *out, int size) { return snprintf((char *)out, size, "%s|%d|%s", a->name, a->manager, a->place); }

static void lock_key(account_t *a, const char *password, const u8 *key) {
    u8 known[96], door[VAULT_KEY];
    aesgcm_t g;
    a->rounds = rounds_here();
    rng_bytes(a->salt, sizeof a->salt);
    rng_bytes(a->box, VAULT_NONCE);
    vault_stretch(password, a->salt, a->rounds, door);
    aesgcm_init(&g, door, sizeof door);
    aesgcm_seal(&g, a->box, known, known_part(a, known, sizeof known), key, VAULT_KEY, a->box + VAULT_NONCE + VAULT_TAG, a->box + VAULT_NONCE);
    vault_wipe(door, sizeof door);
    vault_wipe(&g, sizeof g);
}

static const char *open_key(const account_t *a, const char *password, u8 *key) {
    static char why[80];
    u8 known[96], door[VAULT_KEY];
    aesgcm_t g;
    u64 now = now_ms();
    if (now < wait_until) { snprintf(why, sizeof why, "Too many wrong passwords. Wait %u seconds.", (u32)((wait_until - now + 999) / 1000)); return why; }
    vault_stretch(password, a->salt, a->rounds, door);
    aesgcm_init(&g, door, sizeof door);
    bool ok = aesgcm_open(&g, a->box, known, known_part(a, known, sizeof known), a->box + VAULT_NONCE + VAULT_TAG, VAULT_KEY, a->box + VAULT_NONCE, key);
    vault_wipe(door, sizeof door);
    vault_wipe(&g, sizeof g);
    if (ok) { wrong = 0; return NULL; }
    if (++wrong >= FREE_TRIES) wait_until = now_ms() + (WAIT_MS << MIN(wrong - FREE_TRIES, WAIT_DOUBLINGS));
    klog("accounts: wrong password for %s", a->name);
    return "That password is not right.";
}

const char *account_enter(int i, const char *password) {
    u8 key[VAULT_KEY];
    if (i < 0 || i >= count) return "Choose an account first.";
    const char *why = open_key(&list[i], password, key);
    if (!why && me != i) {
        vault_use(key);
        if (storage_open(list[i].place)) { me = i; klog("accounts: %s logged in", list[i].name); }
        else { vault_use(NULL); why = "The Documents could not be read from the disk."; }
    }
    vault_wipe(key, sizeof key);
    return why;
}

static const char *password_fits(const char *p) { return strlen(p) < PASSWORD_MIN ? "The password needs at least 8 characters." : NULL; }

static const char *free_place(const char *name) {
    static char place[48];
    strlcpy(place, "DOCS", sizeof place);
    for (int i = 0; i < count; i++) if (!strcmp(list[i].place, "DOCS")) snprintf(place, sizeof place, "HOME/%s", name);
    return place;
}

const char *account_add(const char *name, const char *password, bool manager) {
    u8 key[VAULT_KEY];
    bool first = !count;
    if (!storage_ready()) return "Accounts need a disk where Gamma keeps your Documents.";
    if (!account_may_manage()) return "Only an administrator can add accounts.";
    if (!name_fits(name)) return "A name has 1 to 24 letters and digits (A-Z, 0-9).";
    for (int i = 0; i < count; i++) if (!strcasecmp(list[i].name, name)) return "That name is already used.";
    if (count == ACCOUNTS_MAX) return "Gamma can have 8 accounts.";
    const char *why = password_fits(password);
    if (why) return why;
    account_t *a = &list[count];
    memset(a, 0, sizeof *a);
    strlcpy(a->name, name, sizeof a->name);
    strlcpy(a->place, free_place(name), sizeof a->place);
    a->manager = manager || first;
    rng_bytes(key, sizeof key);
    lock_key(a, password, key);
    count++;
    if (!save_list()) {
        count--;
        why = "The disk could not be written. Nothing was changed.";
    }
    else if (first) {
        me = 0;
        vault_use(key);
        int left = storage_rewrite();
        if (left) { klog("accounts: %d files could not be encrypted", left); why = "The account works, but some files could not be encrypted."; }
    }
    if (!why) klog("accounts: added %s", name);
    vault_wipe(key, sizeof key);
    return why;
}

const char *account_password(const char *old, const char *fresh) {
    u8 key[VAULT_KEY];
    if (me < 0) return "Nobody is logged in.";
    const char *why = password_fits(fresh);
    if (!why) why = open_key(&list[me], old, key);
    if (why) return why;
    account_t before = list[me];
    lock_key(&list[me], fresh, key);
    vault_wipe(key, sizeof key);
    if (save_list()) { klog("accounts: %s has a new password", list[me].name); return NULL; }
    list[me] = before;
    return "The disk could not be written. Your old password stays.";
}

const char *account_remove(const char *name, const char *password) {
    u8 key[VAULT_KEY];
    int i = 0;
    while (i < count && strcasecmp(list[i].name, name)) i++;
    if (me < 0 || !account_may_manage()) return "Only an administrator can remove accounts.";
    if (i == count) return "There is no account with that name.";
    if (i == me && count > 1) return "You cannot remove yourself while there are other accounts.";
    const char *why = open_key(&list[me], password, key);
    if (why) return why;
    if (i == me) {
        vault_use(NULL);
        if (storage_rewrite()) {
            vault_use(key);
            storage_rewrite();
            why = "Some files could not be written again, so the account stays.";
        }
    }
    vault_wipe(key, sizeof key);
    if (why) return why;
    if (i == me) {
        count = 0;
        me = -1;
        return save_list() ? NULL : "The disk could not be written.";
    }
    account_t gone = list[i];
    for (int k = i; k < count - 1; k++) list[k] = list[k + 1];
    count--;
    if (me > i) me--;
    if (!save_list()) return "The disk could not be written.";
    klog("accounts: removed %s", gone.name);
    return storage_empty(gone.place) ? NULL : "The account is gone, but some of its locked files are still on the disk.";
}

void account_leave(void) {
    if (me < 0) return;
    klog("accounts: %s logged out", list[me].name);
    me = -1;
    storage_shut();
    vault_use(NULL);
}
