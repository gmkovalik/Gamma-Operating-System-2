#include "wifi.h"
#include "wpa.h"

#define SAVED_FILE "wifi-networks.txt"
#define SAVED_MAX 16
#define QUEUE 16
#define FORGET_MS 60000
#define SCAN_EVERY_MS 20000
#define SCAN_LIMIT_MS 12000
#define JOIN_LIMIT_MS 8000
#define KEYS_LIMIT_MS 8000
#define HEADER 24
#define SNAP 8
#define TYPE_EAPOL 0x888E

enum { FC_DATA = 0x08, FC_QOS = 0x80, FC_BEACON = 0x80, FC_PROBE_ANSWER = 0x50, FC_TO_AP = 1, FC_FROM_AP = 2, FC_MORE = 4, FC_LOCKED = 0x40 };
enum { TAG_SSID, TAG_RATES, TAG_CHANNEL = 3, TAG_RULES = 48, TAG_MORE_RATES = 50, TAG_VENDOR = 221 };

typedef enum { IDLE, JOINING, KEYS, ONLINE } phase_t;
typedef struct { char ssid[33]; bool open; u8 pmk[32]; } saved_t;

static const wifi_card_t *card;
static nic_t *nic;
static wifi_net_t nets[WIFI_NETS], current;
static int nnets, nsaved;
static saved_t saved[SAVED_MAX], trying;
static bool scanning, keep_off, new_try, saved_read;
static phase_t phase;
static u64 since, scan_at, scan_began;
static wpa_t wpa;
static char status[160] = "No Wi-Fi card that Gamma can use";
static u8 queue[QUEUE][WIFI_BODY_MAX];
static int queue_len[QUEUE], head, tail;

const char *wifi_status(void) {
    const char *t = card && card->trouble ? card->trouble() : NULL;
    return t ? t : status;
}
bool wifi_usable(void) { return card && !(card->trouble && card->trouble()); }
const char *wifi_now(void) { return phase == ONLINE ? current.ssid : NULL; }
int wifi_signal(void) {
    for (int i = 0; i < nnets; i++) if (!memcmp(nets[i].bssid, current.bssid, 6)) return nets[i].signal;
    return current.signal;
}
int wifi_networks(const wifi_net_t **list) { *list = nets; return nnets; }

static void say(const char *format, const char *what) {
    snprintf(status, sizeof status, format, what);
    klog("wifi: %s", status);
}

static int hex(char c) { return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1; }

static void read_saved(void) {
    file_t *f = fs_find(SAVED_FILE);
    nsaved = 0;
    saved_read = true;
    for (u32 at = 0; f && at < f->size && nsaved < SAVED_MAX;) {
        u32 end = at;
        while (end < f->size && f->data[end] != '\n') end++;
        const char *line = f->data + at;
        int n = end - at;
        saved_t s = {0};
        if (n && line[n - 1] == '\r') n--;
        at = end + 1;
        if (n > 5 && n <= 37 && !memcmp(line, "open ", 5)) { s.open = true; memcpy(s.ssid, line + 5, n - 5); saved[nsaved++] = s; continue; }
        if (n < 66 || n > 97 || line[64] != ' ') continue;
        bool good = true;
        for (int i = 0; i < 32; i++) {
            int hi = hex(line[i * 2]), lo = hex(line[i * 2 + 1]);
            if (hi < 0 || lo < 0) good = false;
            else s.pmk[i] = hi << 4 | lo;
        }
        memcpy(s.ssid, line + 65, n - 65);
        if (good) saved[nsaved++] = s;
    }
}

void wifi_forget_all(void) {
    wifi_leave();
    memset(saved, 0, sizeof saved);
    nsaved = 0;
    saved_read = false;
}

static saved_t *find_saved(const char *ssid) {
    if (!saved_read) read_saved();
    for (int i = 0; i < nsaved; i++) if (!strcmp(saved[i].ssid, ssid)) return &saved[i];
    return NULL;
}

bool wifi_known(const char *ssid) { return find_saved(ssid) != NULL; }

static void write_saved(void) {
    static char text[SAVED_MAX * 100];
    int n = 0;
    for (int i = 0; i < nsaved; i++) {
        if (saved[i].open) n += snprintf(text + n, sizeof text - n, "open");
        else for (int k = 0; k < 32; k++) n += snprintf(text + n, sizeof text - n, "%02x", saved[i].pmk[k]);
        n += snprintf(text + n, sizeof text - n, " %s\n", saved[i].ssid);
    }
    if (!fs_write(SAVED_FILE, text, n)) klog("wifi: the network could not be remembered: %s", fs_error());
}

static void remember(const saved_t *s) {
    saved_t *old = find_saved(s->ssid);
    if (old) *old = *s;
    else {
        if (nsaved == SAVED_MAX) memmove(saved, saved + 1, --nsaved * sizeof *saved);
        saved[nsaved++] = *s;
    }
    write_saved();
}

static void go_idle(void) {
    phase = IDLE;
    scan_at = now_ms();
    head = tail = 0;
    memset(&wpa, 0, sizeof wpa);
}

bool wifi_forget(const char *ssid) {
    saved_t *s = find_saved(ssid);
    if (!s) return false;
    *s = saved[--nsaved];
    write_saved();
    if (phase != IDLE && !strcmp(current.ssid, ssid)) wifi_leave();
    return true;
}

static bool same_kind(const u8 *p, int kind) { return !memcmp(p, "\x00\x0F\xAC", 3) && p[3] == kind; }

static bool rules_ok(const u8 *e, int n) {
    if (n < 10 || e[2] != 1 || e[3] || !same_kind(e + 4, 4)) return false;
    int at = 8, count = e[at] | e[at + 1] << 8;
    bool cipher = false, password = false;
    for (at += 2; count > 0 && at + 4 <= n; count--, at += 4) if (same_kind(e + at, 4)) cipher = true;
    if (at + 2 > n) return false;
    count = e[at] | e[at + 1] << 8;
    for (at += 2; count > 0 && at + 4 <= n; count--, at += 4) if (same_kind(e + at, 2)) password = true;
    bool signed_only = at + 2 <= n && e[at] & 0x40;
    return cipher && password && !signed_only;
}

static void add_rates(wifi_net_t *w, const u8 *d, int n) {
    for (int i = 0; i < n && w->nrates < WIFI_RATES; i++) {
        int half = d[i] & 127;
        if (half == 12 || half == 18 || (half >= 24 && half != 44)) w->fast = true;
        w->rates[w->nrates++] = d[i];
    }
}

static void got_beacon(const u8 *f, int len, int signal) {
    wifi_net_t w = {.signal = signal, .seen = now_ms()};
    bool vendor_wpa = false;
    if (len < HEADER + 12) return;
    memcpy(w.bssid, f + 16, 6);
    memcpy(w.clock, f + HEADER, 8);
    w.interval = f[HEADER + 8] | f[HEADER + 9] << 8;
    w.capability = f[HEADER + 10] | f[HEADER + 11] << 8;
    for (int at = HEADER + 12; at + 2 <= len;) {
        const u8 *d = f + at + 2;
        int tag = f[at], n = f[at + 1];
        if (at + 2 + n > len) break;
        if (tag == TAG_SSID && n <= 32) { memcpy(w.ssid, d, n); if ((int)strlen(w.ssid) != n) return; }
        else if (tag == TAG_RATES || tag == TAG_MORE_RATES) add_rates(&w, d, n);
        else if (tag == TAG_CHANNEL && n == 1) w.channel = d[0];
        else if (tag == TAG_RULES && n + 2 <= (int)sizeof w.rules) { memcpy(w.rules, f + at, n + 2); w.rules_len = n + 2; }
        else if (tag == TAG_VENDOR && n >= 4 && !memcmp(d, "\x00\x50\xF2\x01", 4)) vendor_wpa = true;
        at += 2 + n;
    }
    if (!w.ssid[0] || !(w.capability & 1) || !w.channel || !w.nrates) return;
    bool locked = w.capability & 0x10 || vendor_wpa;
    w.lock = w.rules_len ? rules_ok(w.rules, w.rules_len) ? WIFI_WPA2 : WIFI_OTHER : locked ? WIFI_OTHER : WIFI_OPEN;
    int at = 0;
    while (at < nnets && memcmp(nets[at].bssid, w.bssid, 6)) at++;
    if (at == nnets) {
        if (nnets < WIFI_NETS) nnets++;
        else {
            at = 0;
            for (int i = 1; i < nnets; i++) if (nets[i].signal < nets[at].signal) at = i;
            if (nets[at].signal >= w.signal) return;
        }
    }
    nets[at] = w;
}

static bool send_data(const u8 *to, const u8 *from, u16 type, const u8 *data, int n, bool locked) {
    u8 header[HEADER] = {FC_DATA, FC_TO_AP}, body[WIFI_BODY_MAX + CCMP_EXTRA] = {0xAA, 0xAA, 3, 0, 0, 0, type >> 8, type};
    if (n < 0 || n > WIFI_BODY_MAX - SNAP) return false;
    memcpy(header + 4, current.bssid, 6);
    memcpy(header + 10, from, 6);
    memcpy(header + 16, to, 6);
    memcpy(body + SNAP, data, n);
    n += SNAP;
    int total = n;
    if (locked) { header[1] |= FC_LOCKED; total = ccmp_seal(&wpa, header, body, n, body); }
    return card->send(header, body, total, n);
}

static bool nic_send(nic_t *n, const void *frame, int len) {
    const u8 *f = frame;
    if (phase != ONLINE || len < 14) return false;
    return send_data(f, n->mac, f[12] << 8 | f[13], f + 14, len - 14, current.lock == WIFI_WPA2);
}

static int nic_receive(nic_t *n, void *out, int max) {
    if (head == tail) return 0;
    int len = MIN(queue_len[head], max);
    memcpy(out, queue[head], len);
    head = (head + 1) % QUEUE;
    return len;
}

static bool nic_link(nic_t *n) { return phase == ONLINE; }

static void online(void) {
    phase = ONLINE;
    say("Connected to %s", current.ssid);
    if (new_try) remember(&trying);
    new_try = false;
}

static void got_keys(const u8 *d, int n) {
    u8 reply[WPA_REPLY_MAX];
    bool locked = wpa.ready;
    int len = wpa_message(&wpa, d, n, reply);
    if (!len) return;
    if (!send_data(current.bssid, card->mac, TYPE_EAPOL, reply, len, locked)) klog("wifi: an answer to the access point could not be sent");
    wpa_commit(&wpa);
    if (wpa.ready && phase == KEYS) online();
}

static void got_data(const u8 *f, int len) {
    static u8 plain[WIFI_BODY_MAX];
    int header = f[0] & FC_QOS ? HEADER + 2 : HEADER, n = len - header;
    if (phase < KEYS || (f[1] & 3) != FC_FROM_AP || memcmp(f + 10, current.bssid, 6)) return;
    if (f[0] & 0x40 || f[1] & FC_MORE || f[22] & 15 || n < SNAP || n > WIFI_BODY_MAX) return;
    if (memcmp(f + 4, card->mac, 6) && !(f[4] & 1)) return;
    if (!memcmp(f + 16, card->mac, 6)) return;
    const u8 *d = f + header;
    bool locked = f[1] & FC_LOCKED;
    if (locked) {
        n = ccmp_open(&wpa, f, header, d, n, plain);
        d = plain;
        if (n < SNAP) return;
    }
    if (memcmp(d, "\xAA\xAA\x03\x00\x00", 5)) return;
    u16 type = d[6] << 8 | d[7];
    if (type == TYPE_EAPOL) { if (current.lock == WIFI_WPA2) got_keys(d + SNAP, n - SNAP); return; }
    if (phase != ONLINE || (current.lock == WIFI_WPA2 && !locked)) return;
    int next = (tail + 1) % QUEUE;
    if (next == head || n - SNAP + 14 > WIFI_BODY_MAX) return;
    memcpy(queue[tail], f + 4, 6);
    memcpy(queue[tail] + 6, f + 16, 6);
    memcpy(queue[tail] + 12, d + 6, 2);
    memcpy(queue[tail] + 14, d + SNAP, n - SNAP);
    queue_len[tail] = n - SNAP + 14;
    tail = next;
}

void wifi_got_frame(const u8 *frame, int len, int signal) {
    if (len < HEADER) return;
    if (frame[0] == FC_BEACON || frame[0] == FC_PROBE_ANSWER) got_beacon(frame, len, signal);
    else if ((frame[0] & 0x0F) == FC_DATA) got_data(frame, len);
}

void wifi_scan_ended(void) { scanning = false; scan_at = now_ms() + SCAN_EVERY_MS; }

void wifi_joined(void) {
    if (phase != JOINING) return;
    since = now_ms();
    if (current.lock == WIFI_OPEN) { online(); return; }
    phase = KEYS;
    say("Checking the password with %s", current.ssid);
}

static void give_up(void) {
    if (phase == KEYS && wpa.asked && !wpa.agreed) say("%s did not accept the password", trying.ssid);
    else say(phase == ONLINE ? "The connection to %s was lost" : "%s did not answer", trying.ssid);
    if (phase != ONLINE && new_try) keep_off = true;
    u64 pause = wpa.asked ? SCAN_EVERY_MS : 0;
    go_idle();
    scan_at += pause;
}

void wifi_lost(void) { if (phase != IDLE) give_up(); }

static const char *begin(const wifi_net_t *net) {
    current = *net;
    wpa_start(&wpa, card->mac, current.bssid, trying.pmk, current.rules, current.rules_len);
    phase = JOINING;
    since = now_ms();
    say("Connecting to %s", current.ssid);
    bool secure = current.lock == WIFI_WPA2;
    if (card->join(&current, secure ? wpa_our_rules : NULL, secure ? WPA_OUR_RULES_LEN : 0)) return NULL;
    go_idle();
    return "the Wi-Fi card refused";
}

static const wifi_net_t *best(const char *ssid) {
    const wifi_net_t *found = NULL;
    for (int i = 0; i < nnets; i++) if (!strcmp(nets[i].ssid, ssid) && (!found || nets[i].signal > found->signal)) found = &nets[i];
    return found;
}

static void drop(void) {
    if (phase == IDLE) return;
    phase_t was = phase;
    phase = IDLE;
    if (was != IDLE) card->leave();
    go_idle();
}

const char *wifi_join(const char *ssid, const char *password) {
    if (!wifi_usable()) return wifi_status();
    const wifi_net_t *net = best(ssid);
    if (!net) return "no such network was found (search again)";
    if (net->lock == WIFI_OTHER) return "this security is not supported; use WPA2 with AES, or an open network";
    saved_t *old = find_saved(ssid), s = {.open = net->lock == WIFI_OPEN};
    strlcpy(s.ssid, ssid, sizeof s.ssid);
    if (!s.open && password && password[0]) {
        int n = strlen(password);
        if (n < 8 || n > 63) return "a Wi-Fi password has 8 to 63 characters";
        wpa_password(password, ssid, strlen(ssid), s.pmk);
    }
    else if (!s.open) {
        if (!old || old->open) return "this network needs a password";
        s = *old;
    }
    wifi_net_t chosen = *net;
    drop();
    trying = s;
    new_try = true;
    keep_off = false;
    return begin(&chosen);
}

void wifi_leave(void) {
    if (phase != IDLE) say("Disconnected from %s", current.ssid);
    keep_off = true;
    drop();
}

const char *wifi_search(void) {
    if (!wifi_usable()) return wifi_status();
    if (scanning) return NULL;
    if (phase == JOINING || phase == KEYS) return "Gamma is connecting; search again afterwards";
    if (!card->scan()) return "the Wi-Fi card refused to search";
    scanning = true;
    scan_began = now_ms();
    return NULL;
}

static void join_known(void) {
    const wifi_net_t *choice = NULL;
    const saved_t *with = NULL;
    for (int i = 0; i < nnets; i++) {
        const saved_t *s = find_saved(nets[i].ssid);
        if (!s || nets[i].lock == WIFI_OTHER || s->open != (nets[i].lock == WIFI_OPEN)) continue;
        if (!choice || nets[i].signal > choice->signal) { choice = &nets[i]; with = s; }
    }
    if (!choice) return;
    wifi_net_t net = *choice;
    trying = *with;
    new_try = false;
    const char *why = begin(&net);
    if (why) klog("wifi: %s", why);
}

void wifi_poll(void) {
    static bool busy;
    static bool searched;
    if (!card || busy) return;
    busy = true;
    card->poll();
    u64 now = now_ms();
    if (wifi_usable()) {
        if (memcmp(nic->mac, card->mac, 6)) {
            memcpy(nic->mac, card->mac, 6);
            klog("wifi0: running, address %02x:%02x:%02x:%02x:%02x:%02x", nic->mac[0], nic->mac[1], nic->mac[2], nic->mac[3], nic->mac[4], nic->mac[5]);
        }
        for (int i = 0; i < nnets; i++) if (now > nets[i].seen + FORGET_MS && !(phase != IDLE && !memcmp(nets[i].bssid, current.bssid, 6))) nets[i--] = nets[--nnets];
        if (scanning && now > scan_began + SCAN_LIMIT_MS) { klog("wifi: the search did not end"); wifi_scan_ended(); }
        if ((phase == JOINING && now > since + JOIN_LIMIT_MS) || (phase == KEYS && now > since + KEYS_LIMIT_MS)) {
            give_up();
            card->leave();
        }
        if (phase == IDLE && !scanning) {
            if (searched && !keep_off) join_known();
            searched = false;
            if (phase == IDLE && now >= scan_at) { if (!wifi_search()) searched = true; else scan_at = now + SCAN_EVERY_MS; }
        }
    }
    else if (phase != IDLE) go_idle();
    busy = false;
}

bool wifi_add(const wifi_card_t *c) {
    nic = nic_add();
    if (!nic) { klog("wifi: too many network cards"); return false; }
    card = c;
    strlcpy(nic->name, "wifi0", sizeof nic->name);
    strlcpy(nic->model, c->model, sizeof nic->model);
    memcpy(nic->mac, c->mac, 6);
    nic->send = nic_send;
    nic->recv = nic_receive;
    nic->link = nic_link;
    strlcpy(status, "Not connected", sizeof status);
    klog("wifi0: %s", c->model);
    return true;
}
