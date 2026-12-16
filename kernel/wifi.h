#pragma once
void wifi_forget_all(void);
#include "gamma.h"

#define WIFI_NETS 32
#define WIFI_RATES 12
#define WIFI_BODY_MAX 1600

typedef enum { WIFI_OPEN, WIFI_WPA2, WIFI_OTHER } wifi_lock_t;

typedef struct {
    char ssid[33];
    u8 bssid[6], rates[WIFI_RATES], rules[64];
    int nrates, rules_len, channel, signal;
    u16 capability, interval;
    u32 clock[2];
    wifi_lock_t lock;
    bool fast;
    u64 seen;
} wifi_net_t;

typedef struct {
    const char *model;
    u8 mac[6];
    const char *(*trouble)(void);
    bool (*scan)(void);
    bool (*join)(const wifi_net_t *net, const u8 *rules, int rules_len);
    void (*leave)(void);
    bool (*send)(const u8 *header, const u8 *body, int len, int plain_len);
    void (*poll)(void);
} wifi_card_t;

bool wifi_add(const wifi_card_t *card);
void wifi_got_frame(const u8 *frame, int len, int signal);
void wifi_scan_ended(void);
void wifi_joined(void);
void wifi_lost(void);

void wifi_poll(void);
const char *wifi_status(void);
bool wifi_usable(void);
const char *wifi_search(void);
int wifi_networks(const wifi_net_t **list);
const char *wifi_join(const char *ssid, const char *password);
void wifi_leave(void);
bool wifi_forget(const char *ssid);
bool wifi_known(const char *ssid);
const char *wifi_now(void);
int wifi_signal(void);

void ipw_start(pci_dev_t *p);
