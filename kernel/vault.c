#include "crypto.h"
#include "vault.h"

#define MARK "GAMMALCK"
#define SHA_BLOCK 64

typedef struct { char mark[8]; u8 nonce[VAULT_NONCE], tag[VAULT_TAG]; } seal_t;

static aesgcm_t files_key;
static bool ready;

void vault_wipe(void *p, usize n) {
    volatile u8 *b = p;
    while (n--) *b++ = 0;
}

void vault_use(const u8 *key) {
    ready = key != NULL;
    if (key) aesgcm_init(&files_key, key, VAULT_KEY);
    else vault_wipe(&files_key, sizeof files_key);
}

bool vault_ready(void) { return ready; }
bool vault_sealed(const void *data, u32 size) { return size >= sizeof(seal_t) && !memcmp(data, MARK, sizeof MARK - 1); }

static int same_name(const char *name, u8 *out, int size) {
    int n = 0;
    for (; name[n] && n < size; n++) out[n] = tolower(name[n]);
    return n;
}

char *vault_seal(const char *name, const char *data, u32 size, u32 *total) {
    u8 known[256];
    if (size > 0xFFFFFFFFu - sizeof(seal_t)) return NULL;
    seal_t *s = kmalloc_try((usize)size + sizeof *s);
    if (!s) return NULL;
    memcpy(s->mark, MARK, sizeof s->mark);
    rng_bytes(s->nonce, sizeof s->nonce);
    aesgcm_seal(&files_key, s->nonce, known, same_name(name, known, sizeof known), (const u8 *)data, size, (u8 *)(s + 1), s->tag);
    *total = size + sizeof *s;
    return (char *)s;
}

bool vault_open(const char *name, char *data, u32 *size) {
    u8 known[256];
    seal_t s;
    if (!ready || !vault_sealed(data, *size)) return false;
    memcpy(&s, data, sizeof s);
    u32 n = *size - sizeof s;
    u8 *text = (u8 *)data + sizeof s;
    if (!aesgcm_open(&files_key, s.nonce, known, same_name(name, known, sizeof known), text, n, s.tag, text)) return false;
    memmove(data, text, n);
    data[n] = 0;
    *size = n;
    return true;
}

static void hmac_start(sha256_t *c, const u8 *block, u8 with) {
    u8 pad[SHA_BLOCK];
    for (int i = 0; i < SHA_BLOCK; i++) pad[i] = block[i] ^ with;
    sha256_init(c);
    sha256_update(c, pad, sizeof pad);
}

static void hmac(const sha256_t *inner, const sha256_t *outer, const void *data, usize n, u8 *out) {
    sha256_t c = *inner;
    sha256_update(&c, data, n);
    sha256_final(&c, out);
    c = *outer;
    sha256_update(&c, out, 32);
    sha256_final(&c, out);
}

void vault_stretch(const char *password, const u8 *salt, u32 rounds, u8 *key) {
    u8 block[SHA_BLOCK] = {0}, first[VAULT_SALT + 4] = {0}, u[32];
    sha256_t inner, outer;
    usize n = strlen(password);
    if (n > sizeof block) sha256(password, n, block);
    else memcpy(block, password, n);
    hmac_start(&inner, block, 0x36);
    hmac_start(&outer, block, 0x5C);
    memcpy(first, salt, VAULT_SALT);
    first[VAULT_SALT + 3] = 1;
    hmac(&inner, &outer, first, sizeof first, u);
    memcpy(key, u, VAULT_KEY);
    for (u32 r = 1; r < rounds; r++) {
        hmac(&inner, &outer, u, sizeof u, u);
        for (int i = 0; i < VAULT_KEY; i++) key[i] ^= u[i];
    }
    vault_wipe(block, sizeof block);
    vault_wipe(&inner, sizeof inner);
    vault_wipe(&outer, sizeof outer);
}
