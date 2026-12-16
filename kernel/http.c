#include "gamma.h"
#include "crypto.h"
#include "x509.h"
#include "tls.h"

#define BODY_LIMIT (24 << 20)
#define HEADER_LIMIT (64 << 10)
#define MAX_REDIRECTS 8
#define MAX_AT_ONCE 4
#define CONNECT_MS 8000
#define IDLE_MS 20000

static int running;

typedef struct { int id; tls_t *tls; } conn_t;

static int tls_io_send(void *io, const u8 *d, int n) { return tcp_write((int)(uptr)io - 1, d, n); }
static int tls_io_recv(void *io, u8 *d, int n) { return tcp_read((int)(uptr)io - 1, d, n); }
static void tls_io_idle(void *io) { (void)io; wm_pump(false); }

static u64 clock_digits(void) {
    datetime_t d;
    rtc_read(&d);
    if (d.year < RELEASE_YEAR) return 0;
    return (u64)d.year * 10000000000ULL + (u64)d.month * 100000000ULL + (u64)d.day * 1000000ULL + d.hour * 10000 + d.min * 100 + d.sec;
}

static int conn_write(conn_t *c, const void *d, int n) { return c->tls ? tls_write(c->tls, d, n) : tcp_write(c->id, d, n); }
static int conn_read(conn_t *c, void *d, int n) { return c->tls ? tls_read(c->tls, d, n) : tcp_read(c->id, d, n); }
static void conn_close(conn_t *c) {
    if (c->tls) { tls_free(c->tls); kfree(c->tls); }
    tcp_close(c->id);
}

static bool conn_open(conn_t *c, const url_t *u, bool any_date, char *err, int errn) {
    u32 ip;
    if (!net_nic()) { strlcpy(err, "there is no network card with a driver", errn); return false; }
    if (!net.link) { strlcpy(err, "the network is not connected", errn); return false; }
    if (!net.ip) { strlcpy(err, "no network address yet (DHCP is still asking)", errn); return false; }
    if (!any_date) clock_from_net();
    u64 date = any_date ? 0 : clock_digits();
    if (u->secure && !date && !any_date) {
        strlcpy(err, "the computer's clock is not set, so the site's certificate cannot be checked. "
                     "Set it in the Terminal, for example: date 2026-12-31 18:30", errn);
        return false;
    }
    if (!net_resolve(u->host, &ip)) { snprintf(err, errn, "could not find the server %s (DNS)", u->host); return false; }
    c->tls = NULL;
    c->id = tcp_open(ip, u->port, CONNECT_MS);
    if (c->id < 0) { snprintf(err, errn, "could not connect to %s", u->host); return false; }
    if (!u->secure) return true;

    u64 seed = rdtsc();
    rng_seed(&seed, sizeof seed);
    c->tls = kcalloc(sizeof(tls_t));
    c->tls->io = (void *)(uptr)(c->id + 1);
    c->tls->send = tls_io_send;
    c->tls->recv = tls_io_recv;
    c->tls->idle = tls_io_idle;
    c->tls->now_ms = now_ms;
    c->tls->date = date;
    strlcpy(c->tls->host, u->host, sizeof c->tls->host);
    if (!tls_connect(c->tls)) return true;
    snprintf(err, errn, "the secure connection to %s failed: %s", u->host, c->tls->err);
    conn_close(c);
    return false;
}

static bool header(const char *head, int len, const char *name, int nth, char *out, int n) {
    int nl = strlen(name);
    const char *p = head, *end = head + len;
    while (p < end) {
        const char *e = p;
        while (e < end && *e != '\n') e++;
        if (e - p > nl && p[nl] == ':' && !strncasecmp(p, name, nl) && !nth--) {
            const char *v = p + nl + 1, *stop = e;
            while (v < stop && isspace(*v)) v++;
            while (stop > v && isspace(stop[-1])) stop--;
            int k = MIN((int)(stop - v), n - 1);
            memcpy(out, v, k);
            out[k] = 0;
            return true;
        }
        p = e + 1;
    }
    return false;
}

static int hex_digit(char c) { return isdigit(c) ? c - '0' : (tolower(c) >= 'a' && tolower(c) <= 'f') ? tolower(c) - 'a' + 10 : -1; }

enum { CHUNKS_MORE, CHUNKS_DONE, CHUNKS_BAD };
typedef struct { int in, out, left; bool tail; } chunks_t;

static int join_chunks(chunks_t *c, char *b, int len) {
    for (;;) {
        if (c->left) {
            int k = MIN(c->left, len - c->in);
            memmove(b + c->out, b + c->in, k);
            c->in += k;
            c->out += k;
            c->left -= k;
            if (c->left) return CHUNKS_MORE;
            c->tail = true;
        }
        if (c->tail) {
            if (len - c->in < 2) return CHUNKS_MORE;
            if (b[c->in] != '\r' || b[c->in + 1] != '\n') return CHUNKS_BAD;
            c->in += 2;
            c->tail = false;
        }
        const char *nl = memchr(b + c->in, '\n', len - c->in);
        if (!nl) return len - c->in > 1024 ? CHUNKS_BAD : CHUNKS_MORE;
        int size = 0, digits = 0, d;
        while ((d = hex_digit(b[c->in + digits])) >= 0) {
            if (size > BODY_LIMIT / 16) return CHUNKS_BAD;
            size = size * 16 + d;
            digits++;
        }
        if (!digits) return CHUNKS_BAD;
        c->in = nl - b + 1;
        if (!size) return CHUNKS_DONE;
        c->left = size;
    }
}

typedef struct { char *buf; int len, cap, head, want; bool chunked, finished; chunks_t chunks; } answer_t;

static const char *start_body(answer_t *a, const char *method) {
    char v[64];
    a->want = -1;
    if (a->head < 16 || strncmp(a->buf, "HTTP/1.", 7)) return "the server did not send a proper answer";
    int status = (int)atoi64(a->buf + 9);
    if (status >= 100 && status < 200) {
        a->len -= a->head;
        memmove(a->buf, a->buf + a->head, a->len + 1);
        a->head = 0;
        return NULL;
    }
    if (status == 204 || status == 304 || !strcmp(method, "HEAD")) { a->want = 0; return NULL; }
    if (header(a->buf, a->head, "Transfer-Encoding", 0, v, sizeof v) && !strncasecmp(v, "chunked", 7)) { a->chunked = true; return NULL; }
    if (header(a->buf, a->head, "Content-Length", 0, v, sizeof v)) {
        i64 n = isdigit(v[0]) && strlen(v) < 18 ? atoi64(v) : -1;
        if (n < 0) return "the server sent a wrong length";
        if (n > BODY_LIMIT) return "the file is too large to download";
        a->want = (int)n;
    }
    return NULL;
}

static const char *take_data(answer_t *a, const char *method) {
    while (!a->head) {
        const char *e = strstr(a->buf, "\r\n\r\n");
        if (!e) return a->len > HEADER_LIMIT ? "the server sent headers that are too long" : NULL;
        a->head = (int)(e - a->buf) + 4;
        const char *why = start_body(a, method);
        if (why) return why;
    }
    int body = a->len - a->head;
    if (a->chunked) {
        char *b = a->buf + a->head;
        int r = join_chunks(&a->chunks, b, body);
        if (r == CHUNKS_BAD) return "the server sent damaged data";
        a->finished = r == CHUNKS_DONE;
        int rest = a->finished ? 0 : body - a->chunks.in;
        memmove(b + a->chunks.out, b + a->chunks.in, rest);
        a->chunks.in = a->chunks.out;
        a->len = a->head + a->chunks.out + rest;
    }
    else if (a->want >= 0 && body >= a->want) { a->len = a->head + a->want; a->finished = true; }
    return NULL;
}

static const char *receive(conn_t *c, answer_t *a, const http_ask_t *ask) {
    u64 last = now_ms();
    while (!a->finished) {
        if (ask->cancel && *ask->cancel) return "stopped";
        if (a->len + 16384 > a->cap) {
            int cap = a->cap ? a->cap * 2 : 65536;
            if (cap > 2 * (BODY_LIMIT + HEADER_LIMIT)) return "the file is too large to download";
            char *bigger = krealloc_try(a->buf, (usize)cap + 1);
            if (!bigger) return "there is not enough memory for this download";
            a->buf = bigger;
            a->cap = cap;
        }
        int k = conn_read(c, a->buf + a->len, a->cap - a->len);
        if (k > 0) {
            a->len += k;
            a->buf[a->len] = 0;
            last = now_ms();
            const char *why = take_data(a, ask->method);
            if (why) return why;
        }
        else if (k < 0) {
            if (!a->head) return "the server closed the connection without an answer";
            if (a->chunked || a->want >= 0 || (c->tls && !c->tls->clean)) return "the connection was lost before everything arrived";
            a->finished = true;
        }
        else if (now_ms() - last > IDLE_MS) return "the server stopped answering";
        else wm_pump(false);
    }
    return NULL;
}

static char *make_request(const http_ask_t *ask, const url_t *u, int *len) {
    char cookies[4096] = "", port[8] = "";
    if (!ask->no_cookies) cookie_get(u, false, cookie_reach(ask, u), cookies, sizeof cookies);
    if (u->port != (u->secure ? 443 : 80)) snprintf(port, sizeof port, ":%u", u->port);
    int plen = 0;
    while (u->path[plen] && u->path[plen] != '#') plen++;
    usize cap = plen * 3 + strlen(cookies) + ask->len + (ask->headers ? strlen(ask->headers) : 0) + 1024;
    char *r = kmalloc(cap);
    int n = snprintf(r, cap, "%s %s", ask->method, u->path[0] == '/' ? "" : "/");
    for (int i = 0; i < plen; i++) {
        u8 ch = u->path[i];
        if (ch <= ' ' || ch >= 127 || ch == '"' || ch == '<' || ch == '>') n += snprintf(r + n, cap - n, "%%%02X", ch);
        else r[n++] = ch;
    }
    n += snprintf(r + n, cap - n, " HTTP/1.1\r\nHost: %s%s\r\nUser-Agent: Gamma2/%s\r\nAccept: */*\r\n"
                  "Accept-Encoding: gzip\r\nConnection: close\r\n", u->host, port, GAMMA_VERSION);
    if (*cookies) n += snprintf(r + n, cap - n, "Cookie: %s\r\n", cookies);
    if (ask->headers) n += snprintf(r + n, cap - n, "%s", ask->headers);
    if (ask->body) n += snprintf(r + n, cap - n, "Content-Type: %s\r\nContent-Length: %d\r\n",
                                 ask->type ? ask->type : "application/x-www-form-urlencoded", ask->len);
    n += snprintf(r + n, cap - n, "\r\n");
    if (ask->body) { memcpy(r + n, ask->body, ask->len); n += ask->len; }
    *len = n;
    return r;
}

static bool exchange(const http_ask_t *ask, const url_t *u, answer_t *a, char *err, int errn) {
    conn_t c;
    if (!conn_open(&c, u, ask->any_date, err, errn)) return false;
    int len;
    char *request = make_request(ask, u, &len);
    const char *why = conn_write(&c, request, len) < 0 ? "the connection was lost" : receive(&c, a, ask);
    kfree(request);
    conn_close(&c);
    if (why) snprintf(err, errn, "%s: %s", u->host, why);
    return !why;
}

static bool unpack(answer_t *a, http_reply_t *r) {
    char coding[32] = "";
    header(a->buf, a->head, "Content-Type", 0, r->type, sizeof r->type);
    header(a->buf, a->head, "Date", 0, r->date, sizeof r->date);
    header(a->buf, a->head, "Content-Encoding", 0, coding, sizeof coding);
    header(a->buf, a->head, "Access-Control-Allow-Origin", 0, r->allow, sizeof r->allow);
    r->len = a->len - a->head;
    if (r->len && !strcasecmp(coding, "gzip")) {
        r->body = (char *)inflate_gzip((u8 *)a->buf + a->head, r->len, BODY_LIMIT, &r->len);
        if (!r->body) strlcpy(r->err, "the compressed page could not be unpacked", sizeof r->err);
        return r->body != NULL;
    }
    if (r->len && *coding && strcasecmp(coding, "identity")) {
        snprintf(r->err, sizeof r->err, "the server used an unknown compression (%s)", coding);
        return false;
    }
    memmove(a->buf, a->buf + a->head, r->len);
    a->buf[r->len] = 0;
    r->body = a->buf;
    a->buf = NULL;
    return true;
}

static bool is_redirect(int status) { return (status >= 301 && status <= 303) || status == 307 || status == 308; }

static int follow(http_ask_t ask, http_reply_t *r) {
    bool was_secure = false;
    char line[4400];
    for (int hop = 0; hop < MAX_REDIRECTS; hop++) {
        url_t u;
        if (!url_split(r->url, &u)) { strlcpy(r->err, "this is not a proper http:// or https:// address", sizeof r->err); return -1; }
        if (was_secure && !u.secure) {
            strlcpy(r->err, "the secure site tried to send you to an address without encryption. Type that address yourself if you trust it.", sizeof r->err);
            return -1;
        }
        was_secure = u.secure;
        answer_t a = {0};
        if (!exchange(&ask, &u, &a, r->err, sizeof r->err)) { kfree(a.buf); return -1; }
        for (int i = 0; header(a.buf, a.head, "Set-Cookie", i, line, sizeof line); i++) if (!ask.no_cookies && cookie_reach(&ask, &u) != FROM_ELSEWHERE) cookie_set(&u, line, false);
        r->status = (int)atoi64(a.buf + 9);
        if (is_redirect(r->status) && header(a.buf, a.head, "Location", 0, line, sizeof line)) {
            char next[URL_MAX];
            url_join(r->url, line, next, sizeof next);
            strlcpy(r->url, next, sizeof r->url);
            if (r->status < 307) { ask.method = "GET"; ask.body = NULL; ask.len = 0; }
            kfree(a.buf);
            continue;
        }
        bool ok = unpack(&a, r);
        kfree(a.buf);
        return ok ? r->status : -1;
    }
    strlcpy(r->err, "too many redirects", sizeof r->err);
    return -1;
}

int http_fetch(const http_ask_t *ask, http_reply_t *reply) {
    memset(reply, 0, sizeof *reply);
    if (strlen(ask->url) >= sizeof reply->url) { strlcpy(reply->err, "the address is too long", sizeof reply->err); return -1; }
    if (running >= MAX_AT_ONCE) { strlcpy(reply->err, "too many downloads at the same time", sizeof reply->err); return -1; }
    strlcpy(reply->url, ask->url, sizeof reply->url);
    running++;
    int status = follow(*ask, reply);
    running--;
    return status;
}

int http_get(const char *url, char **body, int *blen, char *err, int errn, char *final_url, int fun, const bool *cancel) {
    http_ask_t ask = {.method = "GET", .url = url, .cancel = cancel};
    http_reply_t *r = kmalloc(sizeof *r);
    int status = http_fetch(&ask, r);
    *body = r->body;
    *blen = r->len;
    if (status < 0) strlcpy(err, r->err, errn);
    if (final_url) strlcpy(final_url, r->url, fun);
    kfree(r);
    return status;
}
