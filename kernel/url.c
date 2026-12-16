#include "gamma.h"

static int scheme_len(const char *s) {
    int n = 0;
    while (isalnum(s[n]) || s[n] == '+' || s[n] == '-' || s[n] == '.') n++;
    return n && isalpha(s[0]) && s[n] == ':' ? n : 0;
}

bool url_split(const char *url, url_t *out) {
    memset(out, 0, sizeof *out);
    out->secure = !strncasecmp(url, "https://", 8);
    if (!out->secure && strncasecmp(url, "http://", 7)) return false;
    const char *h = url + (out->secure ? 8 : 7);
    int n = 0;
    while (h[n] && !strchr("/?#", h[n])) n++;
    out->path = h + n;

    int hn = 0;
    while (hn < n && h[hn] != ':') hn++;
    if (!hn || hn >= (int)sizeof out->host) return false;
    for (int i = 0; i < hn; i++) {
        if (!isalnum(h[i]) && h[i] != '-' && h[i] != '.' && h[i] != '_') return false;
        out->host[i] = tolower(h[i]);
    }
    out->port = out->secure ? 443 : 80;
    if (hn + 1 < n) {
        u32 port = 0;
        for (int i = hn + 1; i < n; i++) {
            if (!isdigit(h[i])) return false;
            port = port * 10 + (h[i] - '0');
            if (port > 65535) return false;
        }
        if (!port) return false;
        out->port = port;
    }
    return true;
}

static void tidy_path(char *path) {
    char *end = path;
    while (*end && *end != '?' && *end != '#') end++;
    char *in = path, *o = path;
    while (in < end) {
        char *next = in + 1;
        while (next < end && *next != '/') next++;
        int n = next - in;
        bool last = next == end;
        if (n == 2 && in[1] == '.') { if (last) *o++ = '/'; }
        else if (n == 3 && in[1] == '.' && in[2] == '.') {
            while (o > path && *--o != '/') {}
            if (last) *o++ = '/';
        }
        else { memmove(o, in, n); o += n; }
        in = next;
    }
    if (o == path) *o++ = '/';
    memmove(o, end, strlen(end) + 1);
}

static void drop_breaks(char *s) {
    char *o = s;
    for (; *s; s++) if (*s != '\n' && *s != '\r' && *s != '\t') *o++ = *s;
    while (o[-1] == ' ') o--;
    *o = 0;
}

void url_join(const char *base, const char *link, char *out, int n) {
    while (isspace(*link)) link++;
    url_t b;
    bool web = url_split(base, &b);
    if (scheme_len(link) || (!web && link[0] != '#')) strlcpy(out, link, n);
    else if (!web) strlcpy(out, base, n);
    else if (link[0] == '/' && link[1] == '/') snprintf(out, n, "%s:%s", b.secure ? "https" : "http", link);
    else {
        int root = b.path - base, dir = root, whole = root, query = root;
        while (base[whole] && base[whole] != '#') whole++;
        while (query < whole && base[query] != '?') query++;
        for (int i = root; i < query; i++) if (base[i] == '/') dir = i + 1;
        int keep = !*link || link[0] == '#' ? whole : link[0] == '?' ? query : link[0] == '/' ? root : dir;
        bool slash = keep == root && *link && !strchr("/#", link[0]);
        snprintf(out, n, "%.*s%s%s", keep, base, slash ? "/" : "", link);
    }
    if (*out) drop_breaks(out);
    url_t r;
    if (url_split(out, &r) && r.path[0] == '/') tidy_path(out + (r.path - out));
}
