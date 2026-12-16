#pragma once
typedef struct tls {
    void *io;
    int (*send)(void *io, const u8 *d, int n);
    int (*recv)(void *io, u8 *d, int n);
    void (*idle)(void *io);
    u64 (*now_ms)(void);
    u64 date;
    char host[256];
    bool insecure;
    char err[160];
    bool ready, closed, clean, enc_r, enc_w;
    sha256_t th;
    aesgcm_t rkey, wkey;
    u8 riv[12], wiv[12];
    u64 rseq, wseq;
    u8 rsecret[32], wsecret[32];
    u8 *rbuf, *rec, *hs, *msg, *app;
    int rlen, rcap, hslen, hscap, msgl, applen, appcap, apppos;
} tls_t;
int tls_connect(tls_t *t);
int tls_write(tls_t *t, const void *d, int n);
int tls_read(tls_t *t, void *buf, int max);
void tls_free(tls_t *t);
