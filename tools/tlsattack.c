#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "../kernel/tls.c"

static u8 wire[65536];
static int wlen, wpos;
static aesgcm_t sk;
static u8 siv[12];
static u64 sseq;
static int plain_alert;

static void enc(u8 type, const u8 *d, int n) {
    u8 *r = wire + wlen, in[16384], nn[12];
    memcpy(in, d, n); in[n] = type;
    r[0] = 23; r[1] = 3; r[2] = 3; put16(r + 3, n + 17);
    nonce(siv, sseq++, nn);
    aesgcm_seal(&sk, nn, r, 5, in, n + 1, r + 5, r + 5 + n + 1);
    wlen += 5 + n + 17;
}

static int on_send(void *io, const u8 *d, int n) {
    (void)io;
    if (wlen) return n;
    const u8 *ch = d + 5;
    int cl = n - 5;
    u8 priv[32], pub[32], sh[200], shared[32];
    memset(priv, 7, 32);
    x25519_base(pub, priv);
    x25519(shared, priv, ch + cl - 32);
    sha256_t th;
    sha256_init(&th);
    sha256_update(&th, ch, cl);
    int o = 4;
    put16(sh + o, 0x0303); o += 2;
    memset(sh + o, 9, 32); o += 32;
    sh[o++] = 32;
    memcpy(sh + o, ch + 39, 32); o += 32;
    put16(sh + o, 0x1301); o += 2;
    sh[o++] = 0;
    put16(sh + o, 46); o += 2;
    put16(sh + o, 0x2b); put16(sh + o + 2, 2); put16(sh + o + 4, 0x0304); o += 6;
    put16(sh + o, 0x33); put16(sh + o + 2, 36); put16(sh + o + 4, 0x1d); put16(sh + o + 6, 32); memcpy(sh + o + 8, pub, 32); o += 40;
    sh[0] = 2; put24(sh + 1, o - 4);
    sha256_update(&th, sh, o);
    wire[0] = 22; wire[1] = 3; wire[2] = 3; put16(wire + 3, o);
    memcpy(wire + 5, sh, o);
    wlen = 5 + o;

    u8 zero[32] = {0}, empty[32], early[32], der[32], hs[32], h[32], ss[32], fk[32];
    sha256(NULL, 0, empty);
    hkdf_extract(NULL, 0, zero, 32, early);
    hkdf_expand_label(early, "derived", empty, 32, der, 32);
    hkdf_extract(der, 32, shared, 32, hs);
    sha256_t t = th; sha256_final(&t, h);
    hkdf_expand_label(hs, "s hs traffic", h, 32, ss, 32);
    set_keys(ss, &sk, siv);

    if (plain_alert) { u8 bye[7] = {21, 3, 3, 0, 2, 1, 0}; memcpy(wire + wlen, bye, 7); wlen += 7; return n; }
    u8 ee[6] = {8, 0, 0, 2, 0, 0};
    enc(22, ee, 6); sha256_update(&th, ee, 6);
    static u8 cert[16000];
    FILE *f = fopen("tools/example_chain.bin", "rb");
    int k = (int)fread(cert + 8, 1, 15000, f);
    fclose(f);
    cert[0] = 11; put24(cert + 1, k + 4); cert[4] = 0; put24(cert + 5, k);
    enc(22, cert, k + 8); sha256_update(&th, cert, k + 8);
    u8 fin[36] = {20, 0, 0, 32};
    hkdf_expand_label(ss, "finished", NULL, 0, fk, 32);
    t = th; sha256_final(&t, h);
    hmac_sha256(fk, 32, h, 32, fin + 4);
    enc(22, fin, 36);
    return n;
}
static int on_recv(void *io, u8 *d, int n) { (void)io; int k = wlen - wpos; if (k > n) k = n; if (!k) return -1; memcpy(d, wire + wpos, k); wpos += k; return k; }
static void on_idle(void *io) { (void)io; }
static u64 on_now(void) { return (u64)clock(); }

static int attempt(const char *what, const char *expect) {
    static tls_t t;
    memset(&t, 0, sizeof t);
    wlen = wpos = 0;
    sseq = 0;
    time_t now = time(NULL); struct tm *g = gmtime(&now);
    t.send = on_send; t.recv = on_recv; t.idle = on_idle; t.now_ms = on_now;
    t.date = (u64)(g->tm_year + 1900) * 10000000000ULL + (u64)(g->tm_mon + 1) * 100000000ULL + (u64)g->tm_mday * 1000000ULL;
    strcpy(t.host, "example.com");
    int r = tls_connect(&t);
    bool good = r && strstr(t.err, expect);
    printf("%-36s %s (%s)\n", what, good ? "ok" : "FAIL", r ? t.err : "ACCEPTED");
    return !good;
}

int main(void) {
    int bad = attempt("no proof of owning the certificate", "left out a required");
    plain_alert = 1;
    bad += attempt("unencrypted goodbye", "not encrypted");
    return bad;
}
