#include "host.h"
#include "../kernel/http.c"

void *fopen(const char *n, const char *m);
usize fread(void *p, usize a, usize b, void *f);
int fclose(void *f);

static const char *feed;
static int feed_len, feed_at, feed_step;
static char sent[8192];
netcfg_t net = {.ip = 1, .link = true};
void clock_from_net(void) {}
nic_t *net_nic(void) { static nic_t n; return &n; }
bool net_resolve(const char *h, u32 *ip) { (void)h; *ip = 1; return true; }
int tcp_open(u32 ip, u16 p, int t) { (void)ip; (void)p; (void)t; return 0; }
int tcp_write(int id, const void *d, int n) { (void)id; memcpy(sent, d, MIN(n, 8191)); sent[MIN(n, 8191)] = 0; return n; }
int tcp_read(int id, void *b, int max) {
    (void)id;
    int k = MIN(MIN(max, feed_step), feed_len - feed_at);
    if (!k) return -1;
    memcpy(b, feed + feed_at, k);
    feed_at += k;
    return k;
}
void tcp_close(int id) { (void)id; }

static http_reply_t r;
static int ask(const char *answer, int step) {
    feed = answer; feed_len = strlen(answer); feed_at = 0; feed_step = step;
    http_ask_t a = {.method = "GET", .url = "http://test.example/a/b.html?x=1#part"};
    return http_fetch(&a, &r);
}
static bool body_is(const char *s) { bool ok = r.body && r.len == (int)strlen(s) && !strcmp(r.body, s); kfree(r.body); r.body = NULL; return ok; }
static bool joins(const char *base, const char *link, const char *want) {
    char out[URL_MAX];
    url_join(base, link, out, sizeof out);
    if (strcmp(out, want)) printf("   %s + %s = %s\n", base, link, out);
    return !strcmp(out, want);
}

static void addresses(void) {
    const char *b = "https://a.example/x/y/z.html?q=1#f";
    CHECK("relative", joins(b, "n.png", "https://a.example/x/y/n.png"));
    CHECK("parent", joins(b, "../../n.png", "https://a.example/n.png"));
    CHECK("too many parents", joins(b, "../../../../n.png", "https://a.example/n.png"));
    CHECK("root", joins(b, "/n.png?a=../b", "https://a.example/n.png?a=../b"));
    CHECK("query only", joins(b, "?p=2", "https://a.example/x/y/z.html?p=2"));
    CHECK("fragment", joins(b, "#top", "https://a.example/x/y/z.html?q=1#top"));
    CHECK("other host", joins(b, "//c.example/i", "https://c.example/i"));
    CHECK("absolute", joins(b, "http://d.example/i", "http://d.example/i"));
    CHECK("bare host", joins("https://a.example", "n.png", "https://a.example/n.png"));
    CHECK("dot", joins(b, "./n", "https://a.example/x/y/n"));
    CHECK("port kept", joins("http://a.example:8080/x", "y", "http://a.example:8080/y"));
    url_t u;
    CHECK("port read", url_split("http://h:81/z", &u) && u.port == 81 && !strcmp(u.path, "/z"));
    CHECK("bad port refused", !url_split("http://h:99999/", &u) && !url_split("http://h:x/", &u));
    CHECK("user@host refused", !url_split("http://good.example@evil.example/", &u));
    CHECK("line break in host refused", !url_split("http://a\r\nb/", &u));
}

static void answers(void) {
    for (int step = 1; step < 40; step += 13) {
        CHECK("plain with length", ask("HTTP/1.1 200 OK\r\nContent-Length: 5\r\n\r\nhelloEXTRA", step) == 200 && body_is("hello"));
        CHECK("chunked", ask("HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n5\r\nhello\r\n6;x=1\r\n world\r\n0\r\n\r\n", step) == 200 && body_is("hello world"));
        CHECK("header words in the body are ignored", ask("HTTP/1.1 200 OK\r\nContent-Length: 28\r\n\r\nTransfer-Encoding: chunked\r\n", step) == 200 && body_is("Transfer-Encoding: chunked\r\n"));
        CHECK("until the end", ask("HTTP/1.1 200 OK\r\n\r\nabc", step) == 200 && body_is("abc"));
    }
    CHECK("request line has no fragment", !strncmp(sent, "GET /a/b.html?x=1 HTTP/1.1\r\nHost: test.example\r\n", 47));
    CHECK("huge chunk refused", ask("HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n7fffffff\r\nhello", 100) == -1);
    CHECK("overflowing chunk refused", ask("HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n100000005\r\nhello", 100) == -1);
    CHECK("cut chunk refused", ask("HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n9\r\nhello", 100) == -1);
    CHECK("short body refused", ask("HTTP/1.1 200 OK\r\nContent-Length: 50\r\n\r\nhello", 100) == -1);
    CHECK("negative length refused", ask("HTTP/1.1 200 OK\r\nContent-Length: -5\r\n\r\nhello", 100) == -1);
    CHECK("huge length refused", ask("HTTP/1.1 200 OK\r\nContent-Length: 99999999999\r\n\r\nhello", 100) == -1);
    CHECK("garbage refused", ask("nonsense\r\n\r\n", 100) == -1);
    CHECK("empty refused", ask("", 100) == -1);
    CHECK("redirect loop ends", ask("HTTP/1.1 302 Found\r\nLocation: /again\r\n\r\n", 100) == -1);
}

static void cookies(void) {
    url_t s, o;
    char c[200];
    url_split("https://www.shop.example/a", &s);
    url_split("https://evil.example/", &o);
    cookie_set(&s, "id=42; Path=/; HttpOnly; Secure", false);
    cookie_set(&s, "all=1; Domain=shop.example", false);
    cookie_set(&s, "bad=1; Domain=other.example", false);
    cookie_set(&s, "bad=1; Domain=example", false);
    cookie_get(&s, false, FROM_HERE, c, sizeof c);
    CHECK("cookies sent back", !strcmp(c, "id=42; all=1"));
    cookie_get(&s, true, FROM_HERE, c, sizeof c);
    CHECK("HttpOnly hidden from scripts", !strcmp(c, "all=1"));
    cookie_get(&o, false, FROM_HERE, c, sizeof c);
    CHECK("other sites get nothing", !c[0]);
    cookie_set(&s, "id=0; Max-Age=0; Path=/", false);
    cookie_get(&s, false, FROM_HERE, c, sizeof c);
    CHECK("expired cookie removed", !strcmp(c, "all=1"));
    cookie_set(&s, "strict=1; Path=/; SameSite=Strict", false);
    cookie_set(&s, "open=1; Path=/; SameSite=None; Secure", false);
    cookie_get(&s, false, FROM_LINK, c, sizeof c);
    CHECK("a link from another site sends no strict cookie", !strcmp(c, "all=1; open=1"));
    cookie_get(&s, false, FROM_ELSEWHERE, c, sizeof c);
    CHECK("a request from another site sends only open cookies", !strcmp(c, "open=1"));
}

static void unzip(const char *dir) {
    char name[200];
    static u8 in[1 << 20], want[4 << 20];
    for (int i = 0; i < 6; i++) {
        snprintf(name, sizeof name, "%s/z%d.gz", dir, i);
        void *f = fopen(name, "rb");
        if (!f) { CHECK("unzip test files", false); return; }
        int n = fread(in, 1, sizeof in, f);
        fclose(f);
        snprintf(name, sizeof name, "%s/z%d.raw", dir, i);
        f = fopen(name, "rb");
        int w = fread(want, 1, sizeof want, f), got = 0;
        fclose(f);
        u8 *out = inflate_gzip(in, n, 8 << 20, &got);
        CHECK("unzip", out && got == w && !memcmp(out, want, w));
        kfree(out);
        CHECK("unzip respects its limit", w < 10 || !inflate_gzip(in, n, w - 1, &got));
        u32 seed = 7;
        for (int k = 0; k < 3000; k++) {
            seed = seed * 1103515245 + 12345;
            int at = 10 + (seed >> 8) % MAX(1, n - 10);
            u8 old = in[at];
            in[at] ^= 1 << (seed % 8);
            kfree(inflate_gzip(in, at % 5 ? n : at, 1 << 20, &got));
            in[at] = old;
        }
    }
    CHECK("18,000 damaged zip inputs survived", true);
}

int main(int argc, char **argv) {
    addresses();
    answers();
    cookies();
    unzip(argc > 1 ? argv[1] : "build/zip");
    printf("%d failed\n", test_failures);
    return test_failures;
}
