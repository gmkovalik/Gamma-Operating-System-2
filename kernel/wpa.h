#pragma once
#include "crypto.h"

#define WPA_REPLY_MAX 160
#define WPA_OUR_RULES_LEN 22
#define CCMP_EXTRA 16

typedef struct { aesgcm_t aes; u64 seen; u8 raw[16]; bool on; } wpa_key_t;

typedef struct {
    u8 me[6], ap[6], pmk[32];
    u8 rules[64];
    int rules_len;
    u8 my_nonce[32], ap_nonce[32], ptk[48], old_ptk[48];
    u64 replay;
    bool asked, agreed, ready, replayed;
    wpa_key_t pair, group[4], next_pair, next_group[4];
    u64 sent;
} wpa_t;

extern const u8 wpa_our_rules[WPA_OUR_RULES_LEN];

void sha1(const void *data, usize n, u8 *out);
void hmac_sha1(const u8 *key, usize key_len, const void *data, usize n, u8 *out);
void wpa_password(const char *password, const char *ssid, int ssid_len, u8 *pmk);
void wpa_start(wpa_t *w, const u8 *me, const u8 *ap, const u8 *pmk, const u8 *rules, int rules_len);
int wpa_message(wpa_t *w, const u8 *in, int n, u8 *reply);
void wpa_commit(wpa_t *w);
bool aes_unwrap(const u8 *key, const u8 *in, int n, u8 *out);
int ccmp_seal(wpa_t *w, const u8 *header, const u8 *in, int n, u8 *out);
int ccmp_open(wpa_t *w, const u8 *header, int header_len, const u8 *in, int n, u8 *out);
