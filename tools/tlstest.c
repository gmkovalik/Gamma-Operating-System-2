/* Gamma's own TLS 1.3 + certificate code, tried against real HTTPS servers from Windows */
#define WIN32_LEAN_AND_MEAN
#include <winsock2.h>
#include <ws2tcpip.h>
#include <stdio.h>
#include <time.h>
#include "../kernel/crypto.h"
#include "../kernel/x509.h"
#include "../kernel/tls.h"

static int s_send(void *io, const u8 *d, int n) { int k = send((SOCKET)(uintptr_t)io, (const char *)d, n, 0); return k < 0 ? -1 : k; }
static int s_recv(void *io, u8 *d, int n) {
    u_long avail = 0;
    ioctlsocket((SOCKET)(uintptr_t)io, FIONREAD, &avail);
    fd_set f; FD_ZERO(&f); FD_SET((SOCKET)(uintptr_t)io, &f);
    struct timeval tv = {0, 0};
    if (!avail && select(0, &f, NULL, NULL, &tv) <= 0) return 0;
    int k = recv((SOCKET)(uintptr_t)io, (char *)d, n, 0);
    return k > 0 ? k : -1;
}
static void s_idle(void *io) { (void)io; Sleep(2); }
static u64 s_now(void) { return GetTickCount64(); }

static u64 force_date; static const char *force_name;
static int fetch(const char *host, const char *path, int show) {
    struct addrinfo hints = {0}, *ai;
    hints.ai_family = AF_INET; hints.ai_socktype = SOCK_STREAM;
    if (getaddrinfo(host, "443", &hints, &ai)) { printf("%-28s DNS failed\n", host); return 1; }
    SOCKET s = socket(AF_INET, SOCK_STREAM, 0);
    if (connect(s, ai->ai_addr, (int)ai->ai_addrlen)) { printf("%-28s connect failed\n", host); return 1; }
    freeaddrinfo(ai);
    tls_t t; memset(&t, 0, sizeof t);
    t.io = (void *)(uintptr_t)s; t.send = s_send; t.recv = s_recv; t.idle = s_idle; t.now_ms = s_now;
    time_t now = time(NULL); struct tm *g = gmtime(&now);
    t.date = (u64)(g->tm_year + 1900) * 10000000000ULL + (u64)(g->tm_mon + 1) * 100000000ULL + (u64)g->tm_mday * 1000000ULL + g->tm_hour * 10000 + g->tm_min * 100 + g->tm_sec;
    strcpy(t.host, force_name ? force_name : host);
    if (force_date) t.date = force_date;
    u64 t0 = GetTickCount64();
    if (tls_connect(&t)) { printf("%-28s FAIL: %s\n", host, t.err); closesocket(s); tls_free(&t); return 1; }
    u64 t1 = GetTickCount64();
    char req[512];
    int rl = snprintf(req, sizeof req, "GET %s HTTP/1.1\r\nHost: %s\r\nUser-Agent: Gamma2/1.0\r\nConnection: close\r\n\r\n", path, host);
    tls_write(&t, req, rl);
    static char buf[1 << 22];
    int len = 0;
    u64 idle = GetTickCount64();
    for (;;) {
        int k = tls_read(&t, buf + len, (int)sizeof buf - 1 - len);
        if (k > 0) { len += k; idle = GetTickCount64(); continue; }
        if (k < 0 || GetTickCount64() - idle > 10000) break;
        Sleep(2);
    }
    buf[len] = 0;
    char *nl = strstr(buf, "\r\n");
    if (nl) *nl = 0;
    printf("%-28s ok  handshake %4u ms  %7d bytes  %s\n", host, (unsigned)(t1 - t0), len, buf);
    if (show && nl) printf("%.300s\n", nl + 2);
    tls_free(&t);
    closesocket(s);
    return 0;
}

int main(int argc, char **argv) {
    WSADATA w; WSAStartup(MAKEWORD(2, 2), &w);
    u8 seed[16]; u64 c = GetTickCount64(); memcpy(seed, &c, 8); rng_seed(seed, 16);
    if (argc > 1) return fetch(argv[1], argc > 2 ? argv[2] : "/", 1);
    static const char *sites[] = {"example.com", "github.com", "raw.githubusercontent.com", "api.github.com", "www.google.com",
                                  "en.wikipedia.org", "www.cloudflare.com", "letsencrypt.org", "www.mozilla.org", "news.ycombinator.com", 0};
    int fails = 0;
    for (int i = 0; sites[i]; i++) fails += fetch(sites[i], "/", 0);
    printf(fails ? "%d sites failed\n" : "ALL SITES OK\n", fails);
    /* a bad certificate must be refused */
    printf("\nThese must be refused:\n");
    force_date = 20400101000000ULL; printf("date 2040: "); fetch("github.com", "/", 0); force_date = 0;
    force_date = 19990101000000ULL; printf("date 1999: "); fetch("github.com", "/", 0); force_date = 0;
    force_name = "gamma-not-github.example"; printf("wrong name: "); fetch("github.com", "/", 0); force_name = 0;
    printf("expired.badssl.com (must fail): "); fflush(stdout); fetch("expired.badssl.com", "/", 0);
    printf("wrong.host.badssl.com (must fail): "); fflush(stdout); fetch("wrong.host.badssl.com", "/", 0);
    printf("untrusted-root.badssl.com (must fail): "); fflush(stdout); fetch("untrusted-root.badssl.com", "/", 0);
    return fails;
}
