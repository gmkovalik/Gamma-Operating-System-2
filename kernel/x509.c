#include "crypto.h"
#include "x509.h"

typedef struct { const u8 *p, *end; } der_t;
typedef struct { int tag; const u8 *v; usize n; const u8 *all; usize alln; } tlv_t;

static bool der_get(der_t *d, tlv_t *t) {
    if (d->p + 2 > d->end) return false;
    t->all = d->p;
    t->tag = *d->p++;
    usize len = *d->p++;
    if (len & 0x80) {
        int k = len & 0x7F;
        if (k < 1 || k > 4 || d->p + k > d->end) return false;
        len = 0;
        while (k--) len = len << 8 | *d->p++;
    }
    if (len > (usize)(d->end - d->p)) return false;
    t->v = d->p;
    t->n = len;
    d->p += len;
    t->alln = (usize)(d->p - t->all);
    return true;
}
static der_t der_in(const tlv_t *t) { der_t d = {t->v, t->v + t->n}; return d; }
static bool oid_is(const tlv_t *t, const u8 *oid, usize n) { return t->tag == 0x06 && t->n == n && !memcmp(t->v, oid, n); }

static const u8 OID_RSA[] = {0x2a, 0x86, 0x48, 0x86, 0xf7, 0x0d, 0x01, 0x01, 0x01};
static const u8 OID_RSA256[] = {0x2a, 0x86, 0x48, 0x86, 0xf7, 0x0d, 0x01, 0x01, 0x0b};
static const u8 OID_RSA384[] = {0x2a, 0x86, 0x48, 0x86, 0xf7, 0x0d, 0x01, 0x01, 0x0c};
static const u8 OID_RSA512[] = {0x2a, 0x86, 0x48, 0x86, 0xf7, 0x0d, 0x01, 0x01, 0x0d};
static const u8 OID_EC[] = {0x2a, 0x86, 0x48, 0xce, 0x3d, 0x02, 0x01};
static const u8 OID_P256[] = {0x2a, 0x86, 0x48, 0xce, 0x3d, 0x03, 0x01, 0x07};
static const u8 OID_P384[] = {0x2b, 0x81, 0x04, 0x00, 0x22};
static const u8 OID_ECDSA256[] = {0x2a, 0x86, 0x48, 0xce, 0x3d, 0x04, 0x03, 0x02};
static const u8 OID_ECDSA384[] = {0x2a, 0x86, 0x48, 0xce, 0x3d, 0x04, 0x03, 0x03};
static const u8 OID_ECDSA512[] = {0x2a, 0x86, 0x48, 0xce, 0x3d, 0x04, 0x03, 0x04};
static const u8 OID_SAN[] = {0x55, 0x1d, 0x11};
static const u8 OID_BC[] = {0x55, 0x1d, 0x13};
static const u8 OID_KU[] = {0x55, 0x1d, 0x0f};
static const u8 OID_EKU[] = {0x55, 0x1d, 0x25};
static const u8 OID_LIMITS[] = {0x55, 0x1d, 0x1e};
static const u8 OID_POLICIES[] = {0x55, 0x1d, 0x20};
static const u8 OID_ANY_PURPOSE[] = {0x55, 0x1d, 0x25, 0x00};
static const u8 OID_SERVER[] = {0x2b, 0x06, 0x01, 0x05, 0x05, 0x07, 0x03, 0x01};
static const u8 OID_CN[] = {0x55, 0x04, 0x03};

bool x509_parse_spki(const u8 *p, usize n, x509_key_t *k) {
    memset(k, 0, sizeof *k);
    der_t d = {p, p + n};
    tlv_t spki, alg, oid, param, bits;
    if (!der_get(&d, &spki) || spki.tag != 0x30) return false;
    der_t s = der_in(&spki);
    if (!der_get(&s, &alg) || !der_get(&s, &bits) || bits.tag != 0x03 || bits.n < 2) return false;
    der_t a = der_in(&alg);
    if (!der_get(&a, &oid)) return false;
    if (oid_is(&oid, OID_RSA, sizeof OID_RSA)) {
        der_t b = {bits.v + 1, bits.v + bits.n};
        tlv_t seq, nn, e;
        if (!der_get(&b, &seq) || seq.tag != 0x30) return false;
        der_t q = der_in(&seq);
        if (!der_get(&q, &nn) || !der_get(&q, &e) || nn.tag != 2 || e.tag != 2) return false;
        k->type = KEY_RSA;
        k->n = nn.v; k->nl = nn.n;
        k->e = e.v; k->el = e.n;
        return true;
    }
    if (oid_is(&oid, OID_EC, sizeof OID_EC) && der_get(&a, &param)) {
        if (oid_is(&param, OID_P256, sizeof OID_P256)) k->type = KEY_EC256;
        else if (oid_is(&param, OID_P384, sizeof OID_P384)) k->type = KEY_EC384;
        else return false;
        k->n = bits.v + 1;
        k->nl = bits.n - 1;
        return true;
    }
    return false;
}

static u64 der_time(const tlv_t *t) {
    char s[16];
    usize n = t->n;
    if (t->tag == 0x17 && n >= 12) {
        int yy = (t->v[0] - '0') * 10 + (t->v[1] - '0');
        s[0] = yy < 50 ? '2' : '1'; s[1] = yy < 50 ? '0' : '9';
        memcpy(s + 2, t->v, 12);
    } else if (t->tag == 0x18 && n >= 14) memcpy(s, t->v, 14);
    else return 0;
    u64 v = 0;
    for (int i = 0; i < 14; i++) { if (s[i] < '0' || s[i] > '9') return 0; v = v * 10 + (u64)(s[i] - '0'); }
    return v;
}

static void read_basic(const tlv_t *ev, x509_t *c) {
    der_t b = der_in(ev);
    tlv_t seq, t;
    if (!der_get(&b, &seq)) return;
    der_t q = der_in(&seq);
    if (!der_get(&q, &t) || t.tag != 0x01) return;
    c->is_ca = t.n == 1 && t.v[0];
    if (!der_get(&q, &t) || t.tag != 0x02) return;
    c->path_len = t.n == 1 && t.v[0] < 0x80 ? t.v[0] : 0;
}

static void read_purpose(const tlv_t *ev, x509_t *c) {
    c->has_purpose = true;
    der_t b = der_in(ev);
    tlv_t seq, oid;
    if (!der_get(&b, &seq)) return;
    der_t q = der_in(&seq);
    while (der_get(&q, &oid))
        if (oid_is(&oid, OID_SERVER, sizeof OID_SERVER) || oid_is(&oid, OID_ANY_PURPOSE, sizeof OID_ANY_PURPOSE)) c->for_servers = true;
}

static void read_extension(const tlv_t *oid, const tlv_t *ev, bool critical, x509_t *c) {
    if (oid_is(oid, OID_SAN, 3)) { c->san = ev->v; c->sanl = ev->n; }
    else if (oid_is(oid, OID_BC, 3)) read_basic(ev, c);
    else if (oid_is(oid, OID_EKU, 3)) read_purpose(ev, c);
    else if (oid_is(oid, OID_LIMITS, 3)) { c->limits = ev->v; c->limitsl = ev->n; }
    else if (oid_is(oid, OID_KU, 3)) {
        der_t b = der_in(ev);
        tlv_t bits;
        c->has_usage = true;
        c->can_sign = der_get(&b, &bits) && bits.tag == 0x03 && bits.n >= 2 && (bits.v[1] & 0x04);
    }
    else if (critical && !oid_is(oid, OID_POLICIES, 3)) c->unknown_critical = true;
}

bool x509_parse(const u8 *der, usize len, x509_t *c) {
    memset(c, 0, sizeof *c);
    c->path_len = -1;
    der_t d = {der, der + len};
    tlv_t cert, tbs, salg, sig, t;
    if (!der_get(&d, &cert) || cert.tag != 0x30) return false;
    der_t cd = der_in(&cert);
    if (!der_get(&cd, &tbs) || !der_get(&cd, &salg) || !der_get(&cd, &sig) || sig.tag != 0x03 || sig.n < 2) return false;
    c->tbs = tbs.all; c->tbsl = tbs.alln;
    c->sig = sig.v + 1; c->sigl = sig.n - 1;
    der_t ad = der_in(&salg);
    tlv_t oid;
    if (!der_get(&ad, &oid)) return false;
    if (oid_is(&oid, OID_RSA256, 9)) { c->sigtype = SIG_RSA; c->sighash = 256; }
    else if (oid_is(&oid, OID_RSA384, 9)) { c->sigtype = SIG_RSA; c->sighash = 384; }
    else if (oid_is(&oid, OID_RSA512, 9)) { c->sigtype = SIG_RSA; c->sighash = 512; }
    else if (oid_is(&oid, OID_ECDSA256, 8)) { c->sigtype = SIG_ECDSA; c->sighash = 256; }
    else if (oid_is(&oid, OID_ECDSA384, 8)) { c->sigtype = SIG_ECDSA; c->sighash = 384; }
    else if (oid_is(&oid, OID_ECDSA512, 8)) { c->sigtype = SIG_ECDSA; c->sighash = 512; }
    der_t td = der_in(&tbs);
    if (!der_get(&td, &t)) return false;
    if (t.tag == 0xA0 && !der_get(&td, &t)) return false;
    if (!der_get(&td, &t)) return false;
    tlv_t issuer, validity, subject, spki;
    if (!der_get(&td, &issuer) || !der_get(&td, &validity) || !der_get(&td, &subject) || !der_get(&td, &spki)) return false;
    c->issuer = issuer.all; c->issuerl = issuer.alln;
    c->subject = subject.all; c->subjectl = subject.alln;
    c->spki = spki.all; c->spkil = spki.alln;
    der_t vd = der_in(&validity);
    tlv_t nb, na;
    if (!der_get(&vd, &nb) || !der_get(&vd, &na)) return false;
    c->not_before = der_time(&nb);
    c->not_after = der_time(&na);
    if (!c->not_before || !c->not_after) return false;
    if (!x509_parse_spki(spki.all, spki.alln, &c->key)) c->key.type = KEY_NONE;
    der_t sd = der_in(&subject);
    tlv_t set;
    while (der_get(&sd, &set)) {
        der_t sv = der_in(&set);
        tlv_t atv;
        while (der_get(&sv, &atv)) {
            der_t av = der_in(&atv);
            tlv_t o, val;
            if (der_get(&av, &o) && der_get(&av, &val) && oid_is(&o, OID_CN, 3)) { c->cn = val.v; c->cnl = val.n; }
        }
    }
    while (der_get(&td, &t)) {
        if (t.tag != 0xA3) continue;
        der_t ed = der_in(&t);
        tlv_t exts, ext;
        if (!der_get(&ed, &exts)) break;
        der_t xd = der_in(&exts);
        while (der_get(&xd, &ext)) {
            der_t e = der_in(&ext);
            tlv_t eo, ev;
            if (!der_get(&e, &eo) || !der_get(&e, &ev)) continue;
            bool critical = ev.tag == 0x01 && ev.n == 1 && ev.v[0];
            if (ev.tag == 0x01 && !der_get(&e, &ev)) return false;
            if (ev.tag != 0x04) return false;
            read_extension(&eo, &ev, critical, c);
        }
    }
    return true;
}

bool x509_check(const x509_key_t *k, int sigtype, int hash, const u8 *data, usize dl, const u8 *sig, usize sl, bool pss) {
    u8 h[64];
    hash_any(hash, data, dl, h);
    if (k->type == KEY_RSA && sigtype == SIG_RSA)
        return pss ? rsa_verify_pss(k->n, k->nl, k->e, k->el, hash, h, sig, sl) : rsa_verify_pkcs1(k->n, k->nl, k->e, k->el, hash, h, sig, sl);
    if ((k->type == KEY_EC256 || k->type == KEY_EC384) && sigtype == SIG_ECDSA) {
        der_t d = {sig, sig + sl};
        tlv_t seq, r, s;
        if (!der_get(&d, &seq) || seq.tag != 0x30) return false;
        der_t q = der_in(&seq);
        if (!der_get(&q, &r) || !der_get(&q, &s) || r.tag != 2 || s.tag != 2) return false;
        return ecdsa_verify(k->type == KEY_EC256 ? 256 : 384, k->n, k->nl, h, hash / 8, r.v, r.n, s.v, s.n);
    }
    return false;
}

static bool name_match(const char *pat, usize pl, const char *host) {
    usize hl = strlen(host);
    if (pl == hl) {
        usize i = 0;
        while (i < pl && (pat[i] | 32) == (host[i] | 32)) i++;
        if (i == pl) return true;
    }
    if (pl > 2 && pat[0] == '*' && pat[1] == '.') {
        const char *dot = strchr(host, '.');
        if (!dot || dot == host) return false;
        usize rest = strlen(dot);
        if (rest != pl - 1) return false;
        for (usize i = 0; i < rest; i++) if ((dot[i] | 32) != (pat[1 + i] | 32)) return false;
        return true;
    }
    return false;
}
static bool host_ok(const x509_t *c, const char *host) {
    if (c->san) {
        der_t d = {c->san, c->san + c->sanl};
        tlv_t seq, n;
        if (!der_get(&d, &seq)) return false;
        der_t q = der_in(&seq);
        while (der_get(&q, &n)) if (n.tag == 0x82 && name_match((const char *)n.v, n.n, host)) return true;
        return false;
    }
    return c->cn && name_match((const char *)c->cn, c->cnl, host);
}

static bool same(const u8 *a, usize al, const u8 *b, usize bl) { return al == bl && !memcmp(a, b, al); }

static bool under(const char *host, const u8 *base, usize bl) {
    if (bl && base[0] == '.') { base++; bl--; }
    usize hl = strlen(host);
    if (!bl) return true;
    if (hl < bl || (hl > bl && host[hl - bl - 1] != '.')) return false;
    for (usize i = 0; i < bl; i++) if ((host[hl - bl + i] | 32) != (base[i] | 32)) return false;
    return true;
}

static bool within_limits(const x509_t *ca, const char *host) {
    if (!ca->limits) return true;
    der_t d = {ca->limits, ca->limits + ca->limitsl};
    tlv_t seq, side, tree, base;
    if (!der_get(&d, &seq)) return false;
    der_t s = der_in(&seq);
    while (der_get(&s, &side)) {
        bool allow = side.tag == 0xA0, named = false, hit = false;
        der_t trees = der_in(&side);
        while (der_get(&trees, &tree)) {
            der_t in = der_in(&tree);
            if (!der_get(&in, &base)) return false;
            if (base.tag != 0x82) continue;
            named = true;
            if (under(host, base.v, base.n)) hit = true;
        }
        if (allow ? (named && !hit) : hit) return false;
    }
    return true;
}

static bool may_issue(const x509_t *ca, int below, const char *host) {
    if (!ca->is_ca || (ca->has_usage && !ca->can_sign)) return false;
    if (ca->has_purpose && !ca->for_servers) return false;
    if (ca->path_len >= 0 && below > ca->path_len) return false;
    return within_limits(ca, host);
}

const char *x509_verify(const x509_t *certs, int n, const char *host, u64 now) {
    if (n < 1) return "the server sent no certificate";
    if (!host_ok(&certs[0], host)) return "the certificate is for another site";
    if (certs[0].has_purpose && !certs[0].for_servers) return "the certificate is not meant for web servers";
    const x509_t *c = &certs[0];
    for (int depth = 0; depth < 10; depth++) {
        if (c->unknown_critical) return "a certificate has a rule that Gamma 2 does not know";
        if (now && c->not_before && now + 1000000 < c->not_before) return "a certificate is not valid yet (is the clock right?)";
        if (now && c->not_after && now > c->not_after + 1000000) return "a certificate has expired (or the clock is wrong)";
        for (int r = 0; r < x509_nroots; r++) {
            const u8 *rs; usize rsl; const u8 *rk; usize rkl;
            x509_root(r, &rs, &rsl, &rk, &rkl);
            if (same(rs, rsl, c->subject, c->subjectl) && same(rk, rkl, c->spki, c->spkil)) return NULL;
            if (!same(rs, rsl, c->issuer, c->issuerl)) continue;
            x509_key_t key;
            if (x509_parse_spki(rk, rkl, &key) && x509_check(&key, c->sigtype, c->sighash, c->tbs, c->tbsl, c->sig, c->sigl, false)) return NULL;
        }
        const x509_t *up = NULL;
        for (int i = 0; i < n; i++)
            if (&certs[i] != c && may_issue(&certs[i], depth, host) && same(certs[i].subject, certs[i].subjectl, c->issuer, c->issuerl)) { up = &certs[i]; break; }
        if (!up) return "the certificate is not signed by an authority Gamma 2 trusts";
        if (!x509_check(&up->key, c->sigtype, c->sighash, c->tbs, c->tbsl, c->sig, c->sigl, false)) return "a certificate signature is wrong";
        c = up;
    }
    return "the certificate chain is too long";
}
