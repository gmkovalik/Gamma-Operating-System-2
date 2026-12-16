#include "crypto.h"
#include "x509.h"
#include "tls.h"

static void put16(u8 *p, u32 v) { p[0] = v >> 8; p[1] = v; }
static void put24(u8 *p, u32 v) { p[0] = v >> 16; p[1] = v >> 8; p[2] = v; }
static u32 get16(const u8 *p) { return p[0] << 8 | p[1]; }
static u32 get24(const u8 *p) { return (u32)p[0] << 16 | p[1] << 8 | p[2]; }

#define TLS_HS_MAX (128 * 1024)
#define TLS_CERTS 8
enum { HS_SERVER_HELLO = 2, HS_TICKET = 4, HS_EXTENSIONS = 8, HS_CERTIFICATE = 11, HS_CERT_REQUEST = 13, HS_CERT_VERIFY = 15, HS_FINISHED = 20, HS_KEY_UPDATE = 24 };

static int fail(tls_t *t, const char *m) {
    if (!t->err[0]) { usize n = strlen(m); if (n > sizeof t->err - 1) n = sizeof t->err - 1; memcpy(t->err, m, n); t->err[n] = 0; }
    t->closed = true;
    return -1;
}

static bool send_all(tls_t *t, const u8 *d, int n) {
    while (n > 0) {
        int k = t->send(t->io, d, n);
        if (k < 0) return false;
        d += k; n -= k;
        if (!k) t->idle(t->io);
    }
    return true;
}

static void set_keys(const u8 *secret, aesgcm_t *k, u8 *iv) {
    u8 key[16];
    hkdf_expand_label(secret, "key", NULL, 0, key, 16);
    hkdf_expand_label(secret, "iv", NULL, 0, iv, 12);
    aesgcm_init(k, key, 16);
}
static void nonce(const u8 *iv, u64 seq, u8 *out) {
    memcpy(out, iv, 12);
    for (int i = 0; i < 8; i++) out[11 - i] ^= (u8)(seq >> (8 * i));
}

static bool write_record(tls_t *t, u8 type, const u8 *data, int n) {
    u8 *rec = kmalloc(5 + n + 1 + 16);
    if (!t->enc_w) {
        rec[0] = type; rec[1] = 3; rec[2] = 1; put16(rec + 3, n);
        memcpy(rec + 5, data, n);
        bool ok = send_all(t, rec, 5 + n);
        kfree(rec);
        return ok;
    }
    int il = n + 1;
    u8 *inner = kmalloc(il);
    memcpy(inner, data, n);
    inner[n] = type;
    rec[0] = 23; rec[1] = 3; rec[2] = 3; put16(rec + 3, il + 16);
    u8 nn[12];
    nonce(t->wiv, t->wseq++, nn);
    aesgcm_seal(&t->wkey, nn, rec, 5, inner, il, rec + 5, rec + 5 + il);
    kfree(inner);
    bool ok = send_all(t, rec, 5 + il + 16);
    kfree(rec);
    return ok;
}

static int fill(tls_t *t, bool wait) {
    if (t->rcap - t->rlen < 4096) { t->rcap = t->rcap * 2 + 8192; t->rbuf = krealloc(t->rbuf, t->rcap); }
    u64 start = t->now_ms();
    for (;;) {
        int k = t->recv(t->io, t->rbuf + t->rlen, t->rcap - t->rlen);
        if (k > 0) { t->rlen += k; return 1; }
        if (k < 0) return -1;
        if (!wait) return 0;
        if (t->now_ms() - start > 20000) return -1;
        t->idle(t->io);
    }
}

static int read_record(tls_t *t, bool wait, u8 **out, int *len) {
    for (;;) {
        if (t->rlen >= 5) {
            int rl = get16(t->rbuf + 3);
            if (rl > 16384 + 256) return fail(t, "the server sent a record that is too long");
            if (t->rlen >= 5 + rl) {
                int type = t->rbuf[0];
                bool sealed = type == 23 && t->enc_r;
                bool compat_ccs = type == 20 && rl == 1 && t->rbuf[5] == 1 && !t->ready;
                if (t->enc_r && !sealed && !compat_ccs) return fail(t, "the server sent data that is not encrypted");
                kfree(t->rec);
                t->rec = kmalloc(rl + 1);
                int n = rl;
                if (sealed) {
                    if (rl < 17) return fail(t, "bad encrypted record");
                    u8 nn[12];
                    nonce(t->riv, t->rseq++, nn);
                    if (!aesgcm_open(&t->rkey, nn, t->rbuf, 5, t->rbuf + 5, rl - 16, t->rbuf + 5 + rl - 16, t->rec))
                        return fail(t, "a record could not be decrypted (wrong key or damaged data)");
                    n = rl - 16;
                    while (n > 0 && !t->rec[n - 1]) n--;
                    if (!n) return fail(t, "empty record");
                    type = t->rec[--n];
                } else memcpy(t->rec, t->rbuf + 5, rl);
                memmove(t->rbuf, t->rbuf + 5 + rl, t->rlen - 5 - rl);
                t->rlen -= 5 + rl;
                if (type == 21) {
                    if (n >= 2 && t->rec[1] == 0) { t->closed = t->clean = true; return -2; }
                    static char m[64];
                    const char *what = n >= 2 && t->rec[1] == 40 ? "handshake failure" : n >= 2 && t->rec[1] == 70 ? "protocol version" :
                                       n >= 2 && t->rec[1] == 112 ? "unrecognized name" : n >= 2 && t->rec[1] == 42 ? "bad certificate" : "alert";
                    m[0] = 0;
                    const char *pre = "the server refused: ";
                    usize a = strlen(pre), b = strlen(what);
                    memcpy(m, pre, a); memcpy(m + a, what, b); m[a + b] = 0;
                    return fail(t, m);
                }
                if (compat_ccs) continue;
                *out = t->rec;
                *len = n;
                return type;
            }
        }
        int f = fill(t, wait);
        if (f < 0) { t->closed = true; return -2; }
        if (!f) return 0;
    }
}

static int next_hs(tls_t *t, const u8 **body, int *blen) {
    for (;;) {
        if (t->hslen >= 4) {
            int l = (int)get24(t->hs + 1);
            if (l > TLS_HS_MAX) return fail(t, "the server sent a handshake message that is too long");
            if (t->hslen >= 4 + l) {
                kfree(t->msg);
                t->msg = kmalloc(4 + l);
                memcpy(t->msg, t->hs, 4 + l);
                t->msgl = 4 + l;
                memmove(t->hs, t->hs + 4 + l, t->hslen - 4 - l);
                t->hslen -= 4 + l;
                *body = t->msg + 4;
                *blen = l;
                return t->msg[0];
            }
        }
        u8 *p;
        int n, type = read_record(t, true, &p, &n);
        if (type == -2) return fail(t, "the server closed the connection during the handshake");
        if (type < 0) return -1;
        if (type != 22) return fail(t, "unexpected data during the handshake");
        if (t->hslen + n > t->hscap) { t->hscap = (t->hslen + n) * 2; t->hs = krealloc(t->hs, t->hscap); }
        memcpy(t->hs + t->hslen, p, n);
        t->hslen += n;
    }
}
static void transcript(tls_t *t, const u8 *m, int n) { sha256_update(&t->th, m, n); }
static void th_now(tls_t *t, u8 *out) { sha256_t c = t->th; sha256_final(&c, out); }

static const char *read_certs(const u8 *c, int cl, x509_t *certs, int *count) {
    if (cl < 4) return "bad certificate message";
    int q = 1 + c[0];
    if (q + 3 > cl) return "bad certificate message";
    int end = q + 3 + (int)get24(c + q);
    q += 3;
    if (end != cl) return "bad certificate message";
    while (q < end && *count < TLS_CERTS) {
        if (end - q < 5) return "bad certificate message";
        int len = (int)get24(c + q);
        q += 3;
        if (len > end - q - 2) return "bad certificate message";
        if (!x509_parse(c + q, len, &certs[*count])) return "a certificate could not be read";
        ++*count;
        q += len;
        q += 2 + get16(c + q);
    }
    return *count ? NULL : "the server sent no certificate";
}

static const char *check_proof(tls_t *t, const x509_key_t *key, const u8 *b, int bl) {
    if (bl < 4) return "bad CertificateVerify";
    int alg = get16(b), sl = get16(b + 2);
    if (4 + sl != bl) return "bad CertificateVerify";
    u8 content[64 + 34 + 32];
    memset(content, 0x20, 64);
    memcpy(content + 64, "TLS 1.3, server CertificateVerify", 34);
    th_now(t, content + 98);
    static const struct { u16 alg; u8 type; u16 hash; } known[] = {
        {0x0403, SIG_ECDSA, 256}, {0x0503, SIG_ECDSA, 384},
        {0x0804, SIG_RSA, 256}, {0x0805, SIG_RSA, 384}, {0x0806, SIG_RSA, 512}};
    for (usize i = 0; i < sizeof known / sizeof known[0]; i++)
        if (known[i].alg == alg && x509_check(key, known[i].type, known[i].hash, content, sizeof content, b + 4, sl, known[i].type == SIG_RSA)) return NULL;
    return "the server could not prove it owns its certificate";
}

int tls_connect(tls_t *t) {
    u8 priv[32], pub[32], rnd[32], sid[32];
    rng_bytes(priv, 32);
    rng_bytes(rnd, 32);
    rng_bytes(sid, 32);
    x25519_base(pub, priv);
    sha256_init(&t->th);

    u8 ch[600];
    int o = 4;
    put16(ch + o, 0x0303); o += 2;
    memcpy(ch + o, rnd, 32); o += 32;
    ch[o++] = 32; memcpy(ch + o, sid, 32); o += 32;
    put16(ch + o, 2); put16(ch + o + 2, 0x1301); o += 4;
    ch[o++] = 1; ch[o++] = 0;
    int ext = o; o += 2;
    int hl = (int)strlen(t->host);
    put16(ch + o, 0x0000); put16(ch + o + 2, hl + 5); put16(ch + o + 4, hl + 3); ch[o + 6] = 0; put16(ch + o + 7, hl);
    memcpy(ch + o + 9, t->host, hl); o += 9 + hl;
    static const u8 groups[] = {0x00, 0x0a, 0x00, 0x04, 0x00, 0x02, 0x00, 0x1d};
    memcpy(ch + o, groups, sizeof groups); o += sizeof groups;
    static const u8 sigalgs[] = {0x00, 0x0d, 0x00, 0x12, 0x00, 0x10, 0x04, 0x03, 0x05, 0x03, 0x08, 0x04, 0x08, 0x05, 0x08, 0x06,
                                 0x04, 0x01, 0x05, 0x01, 0x06, 0x01};
    memcpy(ch + o, sigalgs, sizeof sigalgs); o += sizeof sigalgs;
    static const u8 versions[] = {0x00, 0x2b, 0x00, 0x03, 0x02, 0x03, 0x04};
    memcpy(ch + o, versions, sizeof versions); o += sizeof versions;
    static const u8 alpn[] = {0x00, 0x10, 0x00, 0x0b, 0x00, 0x09, 0x08, 'h', 't', 't', 'p', '/', '1', '.', '1'};
    memcpy(ch + o, alpn, sizeof alpn); o += sizeof alpn;
    put16(ch + o, 0x0033); put16(ch + o + 2, 38); put16(ch + o + 4, 36); put16(ch + o + 6, 0x001d); put16(ch + o + 8, 32);
    memcpy(ch + o + 10, pub, 32); o += 42;
    put16(ch + ext, o - ext - 2);
    ch[0] = 1;
    put24(ch + 1, o - 4);
    transcript(t, ch, o);
    if (!write_record(t, 22, ch, o)) return fail(t, "could not send to the server");

    const u8 *b;
    int bl, type = next_hs(t, &b, &bl);
    if (type < 0) return -1;
    if (type != 2 || bl < 38) return fail(t, "the server did not answer with a ServerHello");
    static const u8 hrr[32] = {0xCF, 0x21, 0xAD, 0x74, 0xE5, 0x9A, 0x61, 0x11, 0xBE, 0x1D, 0x8C, 0x02, 0x1E, 0x65, 0xB8, 0x91,
                               0xC2, 0xA2, 0x11, 0x16, 0x7A, 0xBB, 0x8C, 0x5E, 0x07, 0x9E, 0x09, 0xE2, 0xC8, 0xA8, 0x33, 0x9C};
    if (!memcmp(b + 2, hrr, 32)) return fail(t, "the server wants a key exchange Gamma 2 does not offer (only X25519 so far)");
    int p = 34;
    if (b[p] != 32 || p + 33 > bl || memcmp(b + p + 1, sid, 32)) return fail(t, "the server answered with a wrong session number");
    p += 33;
    if (p + 5 > bl) return fail(t, "short ServerHello");
    if (get16(b + p) != 0x1301) return fail(t, "the server chose an unsupported cipher");
    p += 3;
    int el = get16(b + p);
    p += 2;
    if (p + el != bl) return fail(t, "damaged ServerHello");
    const u8 *spub = NULL;
    bool v13 = false;
    for (int e = p; e + 4 <= bl;) {
        int et = get16(b + e), elen = get16(b + e + 2);
        if (e + 4 + elen > bl) return fail(t, "damaged ServerHello");
        if (et == 0x002b && elen == 2 && get16(b + e + 4) == 0x0304) v13 = true;
        if (et == 0x0033 && elen >= 36 && get16(b + e + 4) == 0x001d && get16(b + e + 6) == 32) spub = b + e + 8;
        e += 4 + elen;
    }
    if (!v13) return fail(t, "the server only speaks an older TLS version (Gamma 2 needs TLS 1.3)");
    if (!spub) return fail(t, "the server sent no key share");
    if (t->hslen) return fail(t, "unexpected data after the ServerHello");
    transcript(t, t->msg, t->msgl);

    u8 shared[32], zero[32] = {0}, empty[32], early[32], derived[32], hs[32], c_hs[32], s_hs[32], th[32];
    x25519(shared, priv, spub);
    if (!memcmp(shared, zero, 32)) return fail(t, "the server sent an unsafe key");
    sha256(NULL, 0, empty);
    hkdf_extract(NULL, 0, zero, 32, early);
    hkdf_expand_label(early, "derived", empty, 32, derived, 32);
    hkdf_extract(derived, 32, shared, 32, hs);
    th_now(t, th);
    hkdf_expand_label(hs, "c hs traffic", th, 32, c_hs, 32);
    hkdf_expand_label(hs, "s hs traffic", th, 32, s_hs, 32);
    set_keys(s_hs, &t->rkey, t->riv);
    t->enc_r = true;
    t->rseq = 0;

    x509_t certs[TLS_CERTS];
    int ncerts = 0;
    u8 *certmsg = NULL;
    static const u8 order[] = {HS_EXTENSIONS, HS_CERTIFICATE, HS_CERT_VERIFY, HS_FINISHED};
    for (int step = 0; step < 4; step++) {
        const char *why = NULL;
        type = next_hs(t, &b, &bl);
        if (type < 0) { kfree(certmsg); return -1; }
        if (type == HS_CERT_REQUEST) why = "the server asks for a client certificate";
        else if (type != order[step]) why = "the server left out a required security step";
        else if (type == HS_CERTIFICATE) {
            certmsg = kmalloc(t->msgl);
            memcpy(certmsg, t->msg, t->msgl);
            why = read_certs(certmsg + 4, t->msgl - 4, certs, &ncerts);
            if (!why && !t->insecure) why = x509_verify(certs, ncerts, t->host, t->date);
        }
        else if (type == HS_CERT_VERIFY) why = check_proof(t, &certs[0].key, b, bl);
        else if (type == HS_FINISHED) {
            u8 fk[32], want[32];
            hkdf_expand_label(s_hs, "finished", NULL, 0, fk, 32);
            th_now(t, th);
            hmac_sha256(fk, 32, th, 32, want);
            if (bl != 32 || memcmp(want, b, 32)) why = "the server's Finished message is wrong";
            else if (t->hslen) why = "unexpected data after the handshake";
        }
        if (why) { kfree(certmsg); return fail(t, why); }
        transcript(t, t->msg, t->msgl);
    }
    kfree(certmsg);

    u8 master[32], c_ap[32], s_ap[32], th2[32];
    hkdf_expand_label(hs, "derived", empty, 32, derived, 32);
    hkdf_extract(derived, 32, zero, 32, master);
    th_now(t, th2);
    hkdf_expand_label(master, "c ap traffic", th2, 32, c_ap, 32);
    hkdf_expand_label(master, "s ap traffic", th2, 32, s_ap, 32);

    static const u8 ccs[] = {0x14, 0x03, 0x03, 0x00, 0x01, 0x01};
    send_all(t, ccs, sizeof ccs);
    set_keys(c_hs, &t->wkey, t->wiv);
    t->enc_w = true;
    t->wseq = 0;
    u8 fk[32], fin[4 + 32];
    hkdf_expand_label(c_hs, "finished", NULL, 0, fk, 32);
    fin[0] = 20; put24(fin + 1, 32);
    hmac_sha256(fk, 32, th2, 32, fin + 4);
    if (!write_record(t, 22, fin, sizeof fin)) return fail(t, "could not send to the server");
    set_keys(c_ap, &t->wkey, t->wiv);
    t->wseq = 0;
    set_keys(s_ap, &t->rkey, t->riv);
    t->rseq = 0;
    memcpy(t->wsecret, c_ap, 32);
    memcpy(t->rsecret, s_ap, 32);
    t->ready = true;
    return 0;
}

int tls_write(tls_t *t, const void *d, int n) {
    if (!t->ready || t->closed) return -1;
    const u8 *p = d;
    int left = n;
    while (left > 0) {
        int k = left > 16384 ? 16384 : left;
        if (!write_record(t, 23, p, k)) return fail(t, "the connection was lost");
        p += k; left -= k;
    }
    return n;
}

static void next_key(u8 *secret, aesgcm_t *key, u8 *iv, u64 *seq) {
    u8 next[32];
    hkdf_expand_label(secret, "traffic upd", NULL, 0, next, 32);
    memcpy(secret, next, 32);
    set_keys(secret, key, iv);
    *seq = 0;
}

static int late_handshake(tls_t *t, const u8 *d, int n) {
    if (t->hslen + n > TLS_HS_MAX) return fail(t, "the server sent a handshake message that is too long");
    if (t->hslen + n > t->hscap) { t->hscap = (t->hslen + n) * 2; t->hs = krealloc(t->hs, t->hscap); }
    memcpy(t->hs + t->hslen, d, n);
    t->hslen += n;
    while (t->hslen >= 4) {
        int total = 4 + (int)get24(t->hs + 1);
        if (total > TLS_HS_MAX) return fail(t, "the server sent a handshake message that is too long");
        if (t->hslen < total) break;
        int type = t->hs[0];
        bool reply = t->hs[4] == 1;
        if (type == HS_KEY_UPDATE && (total != 5 || t->hs[4] > 1 || t->hslen != total)) return fail(t, "bad key update");
        if (type != HS_KEY_UPDATE && type != HS_TICKET) return fail(t, "unexpected handshake message");
        memmove(t->hs, t->hs + total, t->hslen - total);
        t->hslen -= total;
        if (type == HS_TICKET) continue;
        next_key(t->rsecret, &t->rkey, t->riv, &t->rseq);
        if (reply) {
            static const u8 answer[5] = {HS_KEY_UPDATE, 0, 0, 1, 0};
            if (!write_record(t, 22, answer, sizeof answer)) return fail(t, "the connection was lost");
            next_key(t->wsecret, &t->wkey, t->wiv, &t->wseq);
        }
    }
    return 0;
}

int tls_read(tls_t *t, void *buf, int max) {
    if (!t->ready) return -1;
    for (;;) {
        if (t->applen > t->apppos) {
            int k = t->applen - t->apppos;
            if (k > max) k = max;
            memcpy(buf, t->app + t->apppos, k);
            t->apppos += k;
            return k;
        }
        if (t->closed) return -1;
        u8 *p;
        int n, type = read_record(t, false, &p, &n);
        if (type == 0) return 0;
        if (type < 0) return -1;
        if (type == 22) { if (late_handshake(t, p, n)) return -1; continue; }
        if (type != 23) return fail(t, "unexpected data from the server");
        if (n > t->appcap) { t->appcap = n; t->app = krealloc(t->app, n); }
        memcpy(t->app, p, n);
        t->applen = n;
        t->apppos = 0;
    }
}

void tls_free(tls_t *t) {
    if (t->ready && !t->closed) { static const u8 bye[2] = {1, 0}; write_record(t, 21, bye, 2); }
    kfree(t->rbuf); kfree(t->rec); kfree(t->hs); kfree(t->msg); kfree(t->app);
    t->rbuf = t->rec = t->hs = t->msg = t->app = NULL;
}
