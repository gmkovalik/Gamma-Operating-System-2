#include "crypto.h"
#include "store.h"

#define HOME_URL "https://raw.githubusercontent.com/gmkovalik/Gamma-Operating-System-2/main/gamma-apps/"
#define INDEX_SIGN "gamma-apps 1\n"
#define INDEX_LIMIT (256 << 10)
#define APP_LIMIT (512 << 10)
#define HEADER_LINES 4
#define PARTS "Parts"
#define SIGN_HALF 32

static bool take(char *out, int size, const char *from, int len) {
    while (len && isspace(from[len - 1])) len--;
    while (len && isspace(*from)) { from++; len--; }
    if (len >= size) return false;
    memcpy(out, from, len);
    out[len] = 0;
    return true;
}

static int compare_versions(const char *a, const char *b) {
    while (*a || *b) {
        int x = 0, y = 0;
        while (isdigit(*a)) x = MIN(x, 100000) * 10 + *a++ - '0';
        while (isdigit(*b)) y = MIN(y, 100000) * 10 + *b++ - '0';
        if (x != y) return x < y ? -1 : 1;
        if (*a) a++;
        if (*b) b++;
    }
    return 0;
}

static bool good_version(const char *v) {
    for (const char *p = v; *p; p++) if (!isdigit(*p) && *p != '.') return false;
    return *v != 0;
}

static bool good_name(const char *name) {
    int n = strlen(name);
    if (n < 4 || strcmp(name + n - 3, ".gp")) return false;
    for (int i = 0; i < n - 3; i++) if (!isalnum(name[i]) && name[i] != '-' && name[i] != '_') return false;
    return true;
}

static bool read_header(const char *name, const char *data, u32 size, app_t *app) {
    const char *end = data + size;
    memset(app, 0, sizeof *app);
    strlcpy(app->file, name, sizeof app->file);
    bool found = false;
    for (int i = 0; i < HEADER_LINES && data < end && *data == '#'; i++) {
        const char *stop = data;
        while (stop < end && *stop != '\n') stop++;
        const char *dash = data;
        while (dash + 3 < stop && strncmp(dash, " - ", 3)) dash++;
        if (!i && dash + 3 < stop) {
            if (!take(app->title, sizeof app->title, data + 1, (int)(dash - data) - 1)) return false;
            take(app->about, sizeof app->about, dash + 3, MIN((int)(stop - dash) - 3, (int)sizeof app->about - 1));
            app->about[0] = toupper(app->about[0]);
        }
        else if (stop - data > 7 && !strncmp(data, "# App: ", 7)) {
            const char *gap = data + 7;
            while (gap < stop && *gap != ' ') gap++;
            found = take(app->group, sizeof app->group, data + 7, (int)(gap - data) - 7) && take(app->version, sizeof app->version, gap, (int)(stop - gap)) && good_version(app->version);
        }
        data = MIN(stop + 1, end);
    }
    app->size = size;
    return found && app->title[0];
}

static bool find_local(const char *name, app_t *app, char *path, int size) {
    static const char *const places[] = {"docs", "gplus"};
    for (int i = 0; i < ARRAY_LEN(places); i++) {
        char p[64];
        snprintf(p, sizeof p, "%s/%s", places[i], name);
        file_t *f = fs_find(p);
        if (!f || !read_header(name, f->data, f->size, app)) continue;
        if (path) strlcpy(path, p, size);
        return true;
    }
    return false;
}

static int rank(const char *group) {
    static const char *const first[] = {"Office", "Tools", "Games"};
    int i = 0;
    while (i < ARRAY_LEN(first) && strcmp(group, first[i])) i++;
    return i;
}

static bool comes_before(const app_t *a, const app_t *b) {
    if (a->place != b->place) return a->place < b->place;
    int x = rank(a->group), y = rank(b->group);
    if (x != y) return x < y;
    int c = strcasecmp(a->group, b->group);
    return c ? c < 0 : strcasecmp(a->title, b->title) < 0;
}

static void add_sorted(apps_t *list, const app_t *app) {
    if (list->count == APPS_MAX) return;
    int i = list->count++;
    for (; i > 0 && comes_before(app, &list->items[i - 1]); i--) list->items[i] = list->items[i - 1];
    list->items[i] = *app;
}

bool app_hidden(const app_t *app) { return !strcmp(app->group, PARTS); }

void apps_here(apps_t *list) {
    list->count = 0;
    for (int i = 0; i < FS_MAX; i++) {
        const file_t *f = &fs_files[i];
        char twin[80];
        app_t app;
        if (!f->used || f->folder == FS_SYSTEM || !ends_with_ci(f->name, ".gp") || strlen(f->name) >= sizeof app.file) continue;
        if (!read_header(f->name, f->data, f->size, &app) || app_hidden(&app)) continue;
        snprintf(twin, sizeof twin, "docs/%s", f->name);
        file_t *other = f->folder == FS_GPLUS ? fs_find(twin) : NULL;
        app_t mine;
        if (other && read_header(f->name, other->data, other->size, &mine)) continue;
        add_sorted(list, &app);
    }
}

static void base_url(char *out, int size) {
    if (!setting_get("apps", out, size) || !out[0]) strlcpy(out, HOME_URL, size);
    int n = strlen(out);
    if (n && out[n - 1] != '/' && n + 1 < size) { out[n] = '/'; out[n + 1] = 0; }
}

static bool read_row(char *row, app_t *app) {
    char *parts[8];
    int n = 0;
    for (char *p = row; n < 8; n++) {
        parts[n] = p;
        p += strcspn(p, "|");
        if (!*p) { n++; break; }
        *p++ = 0;
    }
    if (n != 8) return false;
    memset(app, 0, sizeof *app);
    const struct { char *to; int size, from; } fields[] = {{app->file, sizeof app->file, 0}, {app->version, sizeof app->version, 1}, {app->group, sizeof app->group, 2},
        {app->title, sizeof app->title, 3}, {app->hash, sizeof app->hash, 5}, {app->needs, sizeof app->needs, 6}};
    for (int i = 0; i < ARRAY_LEN(fields); i++) if (!take(fields[i].to, fields[i].size, parts[fields[i].from], strlen(parts[fields[i].from]))) return false;
    strlcpy(app->about, parts[7], sizeof app->about);
    app->about[0] = toupper(app->about[0]);
    app->size = (u32)CLAMP(atoi64(parts[4]), 0, APP_LIMIT + 1);
    return good_name(app->file) && good_version(app->version) && app->title[0] && strlen(app->hash) == 64 && app->size > 0 && app->size <= APP_LIMIT;
}

static char *download(const char *name, int limit, int *len, char *why, int size, const bool *cancel) {
    char url[URL_MAX], *data = NULL;
    base_url(url, sizeof url);
    strlcat(url, name, sizeof url);
    int status = http_get(url, &data, len, why, size, NULL, 0, cancel);
    if (status == 200 && *len <= limit) return data;
    if (status == 200) strlcpy(why, "it is larger than expected", size);
    else if (status >= 0) snprintf(why, size, "the server answered %d", status);
    kfree(data);
    return NULL;
}

static const u8 signer[] = {
#include "appkey.h"
};

static bool signed_by_us(const char *list, const char *text, int len, const bool *cancel, char *why, int size) {
    char url[URL_MAX], file[32];
    base_url(url, sizeof url);
    if (strcmp(url, HOME_URL)) { klog("apps: %s is your own address, so its list is not checked for Gamma's signature", url); return true; }
    int n;
    snprintf(file, sizeof file, "%s.sig", list);
    char *hex = download(file, SIGN_HALF * 4 + 2, &n, why, size, cancel);
    if (!hex) return false;
    u8 sign[SIGN_HALF * 2], sum[32];
    bool good = n >= SIGN_HALF * 4;
    for (int i = 0; good && i < SIGN_HALF * 4; i++) {
        int v = isdigit(hex[i]) ? hex[i] - '0' : hex[i] >= 'a' && hex[i] <= 'f' ? hex[i] - 'a' + 10 : -1;
        if (v < 0) good = false;
        else sign[i / 2] = (u8)(i & 1 ? sign[i / 2] | v : v << 4);
    }
    kfree(hex);
    sha256(text, len, sum);
    good = good && ecdsa_verify(256, signer, sizeof signer, sum, sizeof sum, sign, SIGN_HALF, sign + SIGN_HALF, SIGN_HALF);
    if (!good) strlcpy(why, "the list is not signed by the makers of Gamma; nothing was installed", size);
    return good;
}

char *store_signed(const char *list, int limit, int *len, char *why, int size, const bool *cancel) {
    char file[32];
    snprintf(file, sizeof file, "%s.txt", list);
    char *text = download(file, limit, len, why, size, cancel);
    if (!text || signed_by_us(list, text, *len, cancel, why, size)) return text;
    kfree(text);
    return NULL;
}

bool apps_fetch(apps_t *list, char *why, int size, const bool *cancel) {
    int len;
    char *text = store_signed("index", INDEX_LIMIT, &len, why, size, cancel);
    if (!text) return false;
    list->count = 0;
    int sign = strlen(INDEX_SIGN);
    bool good = len >= sign && !strncmp(text, INDEX_SIGN, sign);
    for (int at = sign; good && at < len;) {
        char row[512];
        int n = 0;
        while (at + n < len && text[at + n] != '\n') n++;
        app_t app;
        if (take(row, sizeof row, text + at, n) && row[0] && read_row(row, &app)) {
            app.place = app_state(&app);
            add_sorted(list, &app);
        }
        at += n + 1;
    }
    kfree(text);
    if (!good) strlcpy(why, "that address has no list of Gamma apps", size);
    return good;
}

static void hash_text(const void *data, u32 size, char *out) {
    u8 sum[32];
    sha256(data, size, sum);
    for (int i = 0; i < 32; i++) snprintf(out + i * 2, 3, "%02x", sum[i]);
}

static void record_key(const char *file, char *out, int size) { snprintf(out, size, "app %s", file); }

bool app_changed_here(const char *name) {
    char path[64], key[64], known[65], now[65];
    snprintf(path, sizeof path, "docs/%s", name);
    file_t *f = fs_find(path);
    if (!f) return false;
    record_key(name, key, sizeof key);
    hash_text(f->data, f->size, now);
    return !setting_get(key, known, sizeof known) || strcmp(known, now);
}

int app_state(const app_t *app) {
    app_t here;
    if (!find_local(app->file, &here, NULL, 0)) return APP_NEW;
    return compare_versions(here.version, app->version) < 0 ? APP_OLD : APP_READY;
}

static bool install_file(const app_t *app, char *why, int size, const bool *cancel) {
    char name[64], hash[65], path[64], key[64];
    int len;
    app_t inside;
    snprintf(name, sizeof name, "apps/%s", app->file);
    char *data = download(name, APP_LIMIT, &len, why, size, cancel);
    if (!data) return false;
    hash_text(data, len, hash);
    bool good = len == (int)app->size && !strcmp(hash, app->hash) && read_header(app->file, data, len, &inside) && !strcmp(inside.version, app->version);
    if (!good) strlcpy(why, "the download is damaged or was changed on the way", size);
    snprintf(path, sizeof path, "docs/%s", app->file);
    if (good && !fs_write(path, data, len)) { strlcpy(why, fs_error(), size); good = false; }
    kfree(data);
    if (!good) return false;
    record_key(app->file, key, sizeof key);
    if (setting_set(key, hash)) return true;
    strlcpy(why, "settings.txt could not be saved", size);
    return false;
}

const app_t *app_named(const apps_t *list, const char *name) {
    for (int i = 0; i < list->count; i++) {
        const app_t *a = &list->items[i];
        int n = strlen(a->file) - 3;
        if (!strcasecmp(a->file, name) || !strcasecmp(a->title, name) || ((int)strlen(name) == n && !strncasecmp(a->file, name, n))) return a;
    }
    return NULL;
}

bool app_install(const apps_t *list, const app_t *app, char *why, int size, const bool *cancel) {
    const char *p = app->needs;
    while (*p) {
        char name[sizeof app->file];
        int n = strcspn(p, ",");
        if (!take(name, sizeof name, p, n)) { strlcpy(why, "the list has a mistake in it", size); return false; }
        p += n + (p[n] == ',');
        const app_t *part = app_named(list, name);
        if (!part) { snprintf(why, size, "it needs %s, which is not in the list", name); return false; }
        if (app_state(part) == APP_READY) continue;
        if (app_changed_here(part->file)) { snprintf(why, size, "it needs a newer %s, but you changed yours in Documents", part->file); return false; }
        if (!install_file(part, why, size, cancel)) return false;
    }
    return install_file(app, why, size, cancel);
}

bool app_remove(const char *name) {
    char path[64], key[64];
    snprintf(path, sizeof path, "docs/%s", name);
    if (!fs_delete(path)) return false;
    record_key(name, key, sizeof key);
    setting_set(key, NULL);
    if (!find_local(name, &(app_t){0}, NULL, 0)) shortcut_remove(name);
    return true;
}

bool app_open(const char *name) {
    char path[64];
    app_t app;
    if (!find_local(name, &app, path, sizeof path)) return false;
    gp_run_file(path);
    return true;
}

bool app_title(const char *name, char *out, int size) {
    app_t app;
    if (!ends_with_ci(name, ".gp") || !find_local(name, &app, NULL, 0)) return false;
    strlcpy(out, app.title, size);
    return true;
}

bool app_in_documents(const char *name) {
    char path[64];
    snprintf(path, sizeof path, "docs/%s", name);
    return fs_find(path) != NULL;
}
