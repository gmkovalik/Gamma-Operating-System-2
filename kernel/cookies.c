#include "gamma.h"

#define COOKIE_MAX 64
#define VALUE_MAX 4096

typedef struct { char host[128], name[64], path[64], *value; bool subdomains, secure, hidden; int same; u64 used; } cookie_t;
static cookie_t jar[COOKIE_MAX];

enum { SAME_LAX, SAME_STRICT, SAME_NONE };

static const char *until(const char *s, char c) { while (*s && *s != c) s++; return s; }

static bool host_under(const char *host, const char *domain) {
    int h = strlen(host), d = strlen(domain);
    if (h == d) return !strcmp(host, domain);
    return h > d && host[h - d - 1] == '.' && !strcmp(host + h - d, domain);
}

static bool path_under(const char *path, const char *scope) {
    int n = strlen(scope);
    if (!*path) path = "/";
    if (strncmp(path, scope, n)) return false;
    return scope[n - 1] == '/' || !path[n] || strchr("/?#", path[n]);
}

static void trimmed(char *out, int n, const char *s, const char *end) {
    while (s < end && isspace(*s)) s++;
    while (end > s && isspace(end[-1])) end--;
    int k = MIN((int)(end - s), n - 1);
    memcpy(out, s, k);
    out[k] = 0;
}

static bool read_options(cookie_t *c, const url_t *site, const char *end, bool *expired) {
    while (*end) {
        const char *s = end + 1, *stop = until(s, ';');
        const char *e = memchr(s, '=', stop - s);
        char key[24], val[160] = "";
        trimmed(key, sizeof key, s, e ? e : stop);
        if (e) trimmed(val, sizeof val, e + 1, stop);
        end = stop;
        if (!strcasecmp(key, "secure")) c->secure = true;
        else if (!strcasecmp(key, "httponly")) c->hidden = true;
        else if (!strcasecmp(key, "samesite")) c->same = !strcasecmp(val, "strict") ? SAME_STRICT : !strcasecmp(val, "none") ? SAME_NONE : SAME_LAX;
        else if (!strcasecmp(key, "max-age")) *expired = val[0] == '-' || !strcmp(val, "0");
        else if (!strcasecmp(key, "expires")) *expired |= strstr(val, "1970") != NULL;
        else if (!strcasecmp(key, "path") && val[0] == '/') strlcpy(c->path, val, sizeof c->path);
        else if (!strcasecmp(key, "domain") && val[0]) {
            char *d = val[0] == '.' ? val + 1 : val;
            for (char *p = d; *p; p++) *p = tolower(*p);
            if (!strchr(d, '.') || !host_under(site->host, d)) return false;
            strlcpy(c->host, d, sizeof c->host);
            c->subdomains = true;
        }
    }
    return true;
}

void cookie_set(const url_t *site, const char *line, bool from_script) {
    cookie_t c = {0};
    if (strlen(site->host) >= sizeof c.host) return;
    strlcpy(c.host, site->host, sizeof c.host);
    strlcpy(c.path, "/", sizeof c.path);
    const char *end = until(line, ';');
    const char *eq = memchr(line, '=', end - line);
    if (!eq || end - eq > VALUE_MAX || eq - line >= (int)sizeof c.name) return;
    trimmed(c.name, sizeof c.name, line, eq);
    char value[VALUE_MAX + 1];
    trimmed(value, sizeof value, eq + 1, end);
    bool expired = false;
    if (!read_options(&c, site, end, &expired)) return;
    if ((c.secure && !site->secure) || (c.same == SAME_NONE && !c.secure) || (c.hidden && from_script)) return;

    int slot = -1, oldest = 0;
    for (int i = 0; i < COOKIE_MAX; i++) {
        if (jar[i].value && !strcmp(jar[i].host, c.host) && !strcmp(jar[i].name, c.name) && !strcmp(jar[i].path, c.path)) slot = i;
        if (jar[i].used < jar[oldest].used) oldest = i;
    }
    if (slot >= 0 && jar[slot].hidden && from_script) return;
    if (expired) {
        if (slot < 0) return;
        kfree(jar[slot].value);
        memset(&jar[slot], 0, sizeof jar[slot]);
        return;
    }
    if (slot < 0) slot = oldest;
    kfree(jar[slot].value);
    c.value = strdup(value);
    c.used = now_ms() + 1;
    jar[slot] = c;
}

void cookies_forget(void) {
    for (int i = 0; i < COOKIE_MAX; i++) kfree(jar[i].value);
    memset(jar, 0, sizeof jar);
}

int cookie_reach(const http_ask_t *ask, const url_t *to) {
    url_t from;
    if (!ask->from || !ask->from[0]) return FROM_HERE;
    if (url_split(ask->from, &from) && from.secure == to->secure && (host_under(from.host, to->host) || host_under(to->host, from.host))) return FROM_HERE;
    return ask->opens_page && !strcmp(ask->method, "GET") ? FROM_LINK : FROM_ELSEWHERE;
}

void cookie_get(const url_t *site, bool for_script, int reach, char *out, int n) {
    out[0] = 0;
    for (int i = 0; i < COOKIE_MAX; i++) {
        cookie_t *c = &jar[i];
        if (!c->value || (c->secure && !site->secure) || (c->hidden && for_script)) continue;
        if ((reach == FROM_LINK && c->same == SAME_STRICT) || (reach == FROM_ELSEWHERE && c->same != SAME_NONE)) continue;
        if (c->subdomains ? !host_under(site->host, c->host) : strcmp(site->host, c->host) != 0) continue;
        if (!path_under(site->path, c->path)) continue;
        if ((int)(strlen(out) + strlen(c->name) + strlen(c->value) + 4) > n) break;
        if (*out) strlcat(out, "; ", n);
        strlcat(out, c->name, n);
        strlcat(out, "=", n);
        strlcat(out, c->value, n);
        c->used = now_ms() + 1;
    }
}
