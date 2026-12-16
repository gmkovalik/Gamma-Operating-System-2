/* checks Gamma's crypto against published test vectors */
#include <stdio.h>
#include "../kernel/crypto.h"

static int fails;
u64 rdtsc(void) { return 1; }
static void unhex(const char *h, u8 *o) { for (int i = 0; h[i * 2]; i++) { unsigned v; sscanf(h + i * 2, "%2x", &v); o[i] = (u8)v; } }
static void check(const char *name, const u8 *got, const char *want) {
    u8 w[128]; int n = (int)strlen(want) / 2;
    unhex(want, w);
    int ok = !memcmp(got, w, n);
    printf("%-14s %s\n", name, ok ? "ok" : "FAIL");
    if (!ok) { fails++; printf("  got  "); for (int i = 0; i < n; i++) printf("%02x", got[i]); printf("\n  want %s\n", want); }
}
int main(void) {
    u8 out[64], k[64], p[64], iv[12] = {0}, tag[16];
    sha256("abc", 3, out); check("SHA-256", out, "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
    hash_any(384, "abc", 3, out); check("SHA-384", out, "cb00753f45a35e8bb5a03d699ac65007272c32ab0eded1631a8b605a43ff5bed8086072ba1e7cc2358baeca134c825a7");
    hash_any(512, "abc", 3, out); check("SHA-512", out, "ddaf35a193617abacc417349ae20413112e6fa4e89a97ea20a9eeee64b55d39a2192992a274fc1a836ba3c23a3feebbd454d4423643ce80e2a9ac94fa54ca49f");
    { static u8 big[1000000]; memset(big, 'a', sizeof big); sha256(big, sizeof big, out); check("SHA-256 1M a", out, "cdc76e5c9914fb9281a1c7e284d73e67f1809a48a497200e046d39ccc7112cd0"); }
    hmac_sha256((const u8 *)"Jefe", 4, "what do ya want for nothing?", 28, out); check("HMAC-SHA256", out, "5bdcc146bf60754e6a042426089575c75a003f089d2739839dec58b964ec3843");
    aesgcm_t g;
    unhex("000102030405060708090a0b0c0d0e0f", k); unhex("00112233445566778899aabbccddeeff", p);
    aesgcm_init(&g, k, 16); aes_encrypt_block(&g, p, out); check("AES-128", out, "69c4e0d86a7b0430d8cdb78070b4c55a");
    unhex("000102030405060708090a0b0c0d0e0f101112131415161718191a1b1c1d1e1f", k);
    aesgcm_init(&g, k, 32); aes_encrypt_block(&g, p, out); check("AES-256", out, "8ea2b7ca516745bfeafc49904b496089");
    memset(k, 0, 16); memset(p, 0, 16);
    aesgcm_init(&g, k, 16); aesgcm_seal(&g, iv, NULL, 0, p, 16, out, tag);
    check("GCM ct", out, "0388dace60b6a392f328c2b971b2fe78"); check("GCM tag", tag, "ab6e47d42cec13bdf53a67b21257bddf");
    u8 back[16]; printf("%-14s %s\n", "GCM open", aesgcm_open(&g, iv, NULL, 0, out, 16, tag, back) && !memcmp(back, p, 16) ? "ok" : (fails++, "FAIL"));
    tag[0] ^= 1; printf("%-14s %s\n", "GCM bad tag", !aesgcm_open(&g, iv, NULL, 0, out, 16, tag, back) ? "ok" : (fails++, "FAIL"));
    /* GCM test case 4 (with AAD, 60-byte text) */
    {
        u8 K[16], IV[12], P[60], A[20], C[60], T[16];
        unhex("feffe9928665731c6d6a8f9467308308", K); unhex("cafebabefacedbaddecaf888", IV);
        unhex("d9313225f88406e5a55909c5aff5269a86a7a9531534f7da2e4c303d8a318a721c3c0c95956809532fcf0e2449a6b525b16aedf5aa0de657ba637b39", P);
        unhex("feedfacedeadbeeffeedfacedeadbeefabaddad2", A);
        aesgcm_init(&g, K, 16); aesgcm_seal(&g, IV, A, 20, P, 60, C, T);
        check("GCM case 4", C, "42831ec2217774244b7221b784d0d49ce3aa212f2c02a4e035c17e2329aca12e21d514b25466931c7d8f6a5aac84aa051ba30b396a0aac973d58e091");
        check("GCM case 4 tag", T, "5bc94fbc3221a5db94fae95ae7121a47");
    }
    u8 sc[32], u[32];
    unhex("a546e36bf0527c9d3b16154b82465edd62144c0ac1fc5a18506a2244ba449ac4", sc);
    unhex("e6db6867583030db3594c1a424b15f7c726624ec26b3353b10a903a6d0ab1c4c", u);
    x25519(out, sc, u); check("X25519", out, "c3da55379de9c6908e94ea4df28d084f32eccf03491c71f754b4075577a28552");
    unhex("77076d0a7318a57d3c16c17251b26645df4c2f87ebc0992ab177fba51db92c2a", sc);
    x25519_base(out, sc); check("X25519 base", out, "8520f0098930a754748b7ddcb43ef75a0dbf3a0d26381af4eba4a98eaa9b4e6a");
    printf(fails ? "%d FAILED\n" : "ALL CRYPTO TESTS PASS\n", fails);
    return fails != 0;
}
