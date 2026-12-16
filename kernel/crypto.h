#pragma once
#ifdef CRYPTO_HOST
#include <stdint.h>
#include <string.h>
#include <stdlib.h>
#include <stdbool.h>
typedef uint8_t u8; typedef uint16_t u16; typedef uint32_t u32; typedef uint64_t u64;
typedef int64_t i64; typedef int32_t i32; typedef size_t usize; typedef uintptr_t uptr;
#define kmalloc malloc
#define kfree free
u64 rdtsc(void);
#define krealloc realloc
#ifndef MIN
#define MIN(a, b) ((a) < (b) ? (a) : (b))
#define MAX(a, b) ((a) > (b) ? (a) : (b))
#endif
#else
#include "gamma.h"
#endif

typedef struct { u32 h[8]; u8 buf[64]; u64 len; int n; } sha256_t;
typedef struct { u64 h[8]; u8 buf[128]; u64 len; int n; int out; } sha512_t;
void sha256_init(sha256_t *c);
void sha256_update(sha256_t *c, const void *d, usize n);
void sha256_final(sha256_t *c, u8 *out);
void sha256(const void *d, usize n, u8 *out);
void sha512_init(sha512_t *c, int outlen);
void sha512_update(sha512_t *c, const void *d, usize n);
void sha512_final(sha512_t *c, u8 *out);
void hash_any(int alg, const void *d, usize n, u8 *out);

void hmac_sha256(const u8 *key, usize kl, const void *d, usize n, u8 *out);
void hkdf_extract(const u8 *salt, usize sl, const u8 *ikm, usize il, u8 *prk);
void hkdf_expand_label(const u8 *secret, const char *label, const u8 *ctx, usize cl, u8 *out, usize ol);

typedef struct { u32 rk[60]; int rounds; u8 h[16]; } aesgcm_t;
void aesgcm_init(aesgcm_t *g, const u8 *key, int keylen);
void aes_encrypt_block(const aesgcm_t *g, const u8 *in, u8 *out);
void aesgcm_seal(const aesgcm_t *g, const u8 *iv12, const u8 *aad, usize al, const u8 *pt, usize n, u8 *ct, u8 *tag);
bool aesgcm_open(const aesgcm_t *g, const u8 *iv12, const u8 *aad, usize al, const u8 *ct, usize n, const u8 *tag, u8 *pt);

void x25519(u8 *out, const u8 *scalar, const u8 *point);
void x25519_base(u8 *out, const u8 *scalar);

bool rsa_verify_pkcs1(const u8 *n, usize nl, const u8 *e, usize el, int hash, const u8 *digest, const u8 *sig, usize sl);
bool rsa_verify_pss(const u8 *n, usize nl, const u8 *e, usize el, int hash, const u8 *digest, const u8 *sig, usize sl);
bool ecdsa_verify(int curve, const u8 *pub, usize pl, const u8 *digest, usize dl, const u8 *r, usize rl, const u8 *s, usize sl);

void rng_bytes(u8 *out, usize n);
void rng_seed(const void *d, usize n);
void rng_mix(const void *d, usize n);
