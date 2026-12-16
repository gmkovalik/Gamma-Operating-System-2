#pragma once
enum { KEY_NONE, KEY_RSA, KEY_EC256, KEY_EC384 };
enum { SIG_NONE, SIG_RSA, SIG_ECDSA };
typedef struct { int type; const u8 *n, *e; usize nl, el; } x509_key_t;
typedef struct {
    const u8 *tbs, *sig, *issuer, *subject, *spki, *san, *cn;
    usize tbsl, sigl, issuerl, subjectl, spkil, sanl, cnl;
    int sigtype, sighash;
    u64 not_before, not_after;
    bool is_ca, unknown_critical, has_usage, can_sign, has_purpose, for_servers;
    int path_len;
    const u8 *limits;
    usize limitsl;
    x509_key_t key;
} x509_t;
bool x509_parse(const u8 *der, usize len, x509_t *c);
bool x509_parse_spki(const u8 *p, usize n, x509_key_t *k);
bool x509_check(const x509_key_t *k, int sigtype, int hash, const u8 *data, usize dl, const u8 *sig, usize sl, bool pss);
const char *x509_verify(const x509_t *certs, int n, const char *host, u64 now);
extern const int x509_nroots;
void x509_root(int i, const u8 **s, usize *sl, const u8 **k, usize *kl);
