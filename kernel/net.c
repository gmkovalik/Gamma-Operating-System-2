#include "gamma.h"
#include "wifi.h"
#include "crypto.h"

netcfg_t net;
static nic_t *nif;
static int rx_depth;

static u16 g16(const u8 *p) { return p[0] << 8 | p[1]; }
static u32 g32(const u8 *p) { return (u32)p[0] << 24 | p[1] << 16 | p[2] << 8 | p[3]; }
static void p16(u8 *p, u16 v) { p[0] = v >> 8; p[1] = v; }
static void p32(u8 *p, u32 v) { p[0] = v >> 24; p[1] = v >> 16; p[2] = v >> 8; p[3] = v; }

void ip_str(u32 ip, char *out) { snprintf(out, 16, "%u.%u.%u.%u", ip >> 24, (ip >> 16) & 255, (ip >> 8) & 255, ip & 255); }
bool ip_parse(const char *s, u32 *ip) {
    u32 v = 0;
    for (int i = 0; i < 4; i++) {
        if (!isdigit(*s)) return false;
        u32 b = 0;
        while (isdigit(*s)) b = b * 10 + (*s++ - '0');
        if (b > 255) return false;
        v = v << 8 | b;
        if (i < 3 && *s++ != '.') return false;
    }
    if (*s) return false;
    *ip = v;
    return true;
}

static u32 csum_add(u32 sum, const u8 *p, int n) {
    for (int i = 0; i + 1 < n; i += 2) sum += g16(p + i);
    if (n & 1) sum += p[n - 1] << 8;
    return sum;
}
static u16 csum_end(u32 sum) { while (sum >> 16) sum = (sum & 0xFFFF) + (sum >> 16); return ~sum; }

static const u8 BCAST[6] = {255, 255, 255, 255, 255, 255};
typedef struct { u32 ip; u8 mac[6]; u64 when; } arp_t;
static arp_t arpc[16];

static void arp_learn(u32 ip, const u8 *mac) {
    int slot = 0;
    for (int i = 0; i < 16; i++) {
        if (arpc[i].ip == ip) { slot = i; break; }
        if (arpc[i].when < arpc[slot].when) slot = i;
    }
    arpc[slot].ip = ip;
    memcpy(arpc[slot].mac, mac, 6);
    arpc[slot].when = now_ms() | 1;
}
static bool arp_find(u32 ip, u8 *mac) {
    for (int i = 0; i < 16; i++) if (arpc[i].when && arpc[i].ip == ip) { memcpy(mac, arpc[i].mac, 6); return true; }
    return false;
}

static bool eth_send(const u8 *dst, u16 type, const u8 *payload, int len) {
    if (!nif || len > 1500) return false;
    u8 f[1514];
    memcpy(f, dst, 6);
    memcpy(f + 6, nif->mac, 6);
    p16(f + 12, type);
    memcpy(f + 14, payload, len);
    net.tx_packets++;
    return nif->send(nif, f, 14 + len);
}

static void arp_send(u16 op, const u8 *tmac, u32 tip) {
    u8 a[28];
    p16(a, 1); p16(a + 2, 0x0800); a[4] = 6; a[5] = 4; p16(a + 6, op);
    memcpy(a + 8, nif->mac, 6); p32(a + 14, net.ip);
    memcpy(a + 18, op == 1 ? (const u8 *)"\0\0\0\0\0\0" : tmac, 6); p32(a + 24, tip);
    eth_send(op == 1 ? BCAST : tmac, 0x0806, a, 28);
}

static void arp_rx(const u8 *a, int len) {
    if (len < 28 || g16(a) != 1 || g16(a + 2) != 0x0800) return;
    u32 sip = g32(a + 14), tip = g32(a + 24);
    if (sip) arp_learn(sip, a + 8);
    if (g16(a + 6) == 1 && net.ip && tip == net.ip) arp_send(2, a + 8, sip);
}

static u16 ip_id;
static void net_rx_one(void);

static bool route_mac(u32 dst, u8 *mac) {
    if (dst == 0xFFFFFFFF || !net.ip) { memcpy(mac, BCAST, 6); return true; }
    u32 hop = (net.mask && (dst & net.mask) == (net.ip & net.mask)) ? dst : net.gw;
    if (!hop) return false;
    if (arp_find(hop, mac)) return true;
    if (rx_depth) { arp_send(1, NULL, hop); return false; }
    for (int tries = 0; tries < 3; tries++) {
        arp_send(1, NULL, hop);
        u64 end = now_ms() + 400;
        while (now_ms() < end) { net_rx_one(); if (arp_find(hop, mac)) return true; }
    }
    return false;
}

bool ip_send(u32 dst, u8 proto, const u8 *payload, int len) {
    if (!nif || len > 1480) return false;
    u8 mac[6];
    if (!route_mac(dst, mac)) return false;
    u8 p[1500];
    memset(p, 0, 20);
    p[0] = 0x45;
    p16(p + 2, 20 + len);
    p16(p + 4, ++ip_id);
    p16(p + 6, 0x4000);
    p[8] = 64;
    p[9] = proto;
    p32(p + 12, net.ip);
    p32(p + 16, dst);
    p16(p + 10, csum_end(csum_add(0, p, 20)));
    memcpy(p + 20, payload, len);
    return eth_send(mac, 0x0800, p, 20 + len);
}

static u16 ping_seq;
static u64 ping_reply_at;
static u32 ping_from;

static void icmp_rx(u32 src, const u8 *m, int len) {
    if (len < 8) return;
    if (m[0] == 8) {
        u8 r[1480];
        len = MIN(len, 1480);
        memcpy(r, m, len);
        r[0] = 0; r[2] = r[3] = 0;
        p16(r + 2, csum_end(csum_add(0, r, len)));
        ip_send(src, 1, r, len);
    } else if (m[0] == 0 && g16(m + 4) == 0x6A6A && g16(m + 6) == ping_seq) {
        ping_reply_at = now_ms();
        ping_from = src;
    }
}

typedef void (*udp_fn)(u32 src, u16 sport, const u8 *data, int len);
static struct { u16 port; udp_fn fn; } udp_socks[8];

static bool udp_send(u32 dst, u16 sport, u16 dport, const u8 *data, int len) {
    u8 u[1480];
    if (len > 1472) return false;
    p16(u, sport); p16(u + 2, dport); p16(u + 4, 8 + len); p16(u + 6, 0);
    memcpy(u + 8, data, len);
    u8 ph[12];
    p32(ph, net.ip); p32(ph + 4, dst); ph[8] = 0; ph[9] = 17; p16(ph + 10, 8 + len);
    u16 c = csum_end(csum_add(csum_add(0, ph, 12), u, 8 + len));
    p16(u + 6, c ? c : 0xFFFF);
    return ip_send(dst, 17, u, 8 + len);
}
static bool dns_rx(u32 src, u16 port, const u8 *m, int len);
static void udp_listen(u16 port, udp_fn fn) {
    for (int i = 0; i < 8; i++) if (!udp_socks[i].port || udp_socks[i].port == port) { udp_socks[i].port = port; udp_socks[i].fn = fn; return; }
}
static void udp_rx(u32 src, const u8 *u, int len) {
    if (len < 8) return;
    u16 dport = g16(u + 2);
    int ul = g16(u + 4);
    if (ul < 8 || ul > len) return;
    if (g16(u) == 53 && dns_rx(src, dport, u + 8, ul - 8)) return;
    for (int i = 0; i < 8; i++) if (udp_socks[i].port == dport) { udp_socks[i].fn(src, g16(u), u + 8, ul - 8); return; }
}

enum { DH_OFF, DH_DISCOVER, DH_REQUEST, DH_BOUND };
static int dh_state;
static u32 dh_xid, dh_offer, dh_server;
static u64 dh_next, dh_renew_at;
static int dh_tries;

static void dhcp_send(int type) {
    u8 m[300];
    memset(m, 0, sizeof m);
    m[0] = 1; m[1] = 1; m[2] = 6;
    p32(m + 4, dh_xid);
    p16(m + 10, 0x8000);
    memcpy(m + 28, nif->mac, 6);
    p32(m + 236, 0x63825363);
    int o = 240;
    m[o++] = 53; m[o++] = 1; m[o++] = type;
    if (type == 3) {
        m[o++] = 50; m[o++] = 4; p32(m + o, dh_offer); o += 4;
        m[o++] = 54; m[o++] = 4; p32(m + o, dh_server); o += 4;
    }
    m[o++] = 12; m[o++] = 6; memcpy(m + o, "gamma2", 6); o += 6;
    m[o++] = 55; m[o++] = 3; m[o++] = 1; m[o++] = 3; m[o++] = 6;
    m[o++] = 255;
    u32 saved = net.ip;
    net.ip = 0;
    udp_send(0xFFFFFFFF, 68, 67, m, MAX(o, 300));
    net.ip = saved;
}

static void dhcp_rx(u32 src, u16 sport, const u8 *m, int len) {
    (void)src; (void)sport;
    if (len < 240 || m[0] != 2 || g32(m + 4) != dh_xid || g32(m + 236) != 0x63825363) return;
    if (memcmp(m + 28, nif->mac, 6)) return;
    int type = 0;
    u32 mask = 0, router = 0, dns = 0, server = 0, lease = 3600;
    for (int o = 240; o < len && m[o] != 255;) {
        if (m[o] == 0) { o++; continue; }
        if (o + 2 > len) break;
        int code = m[o], l = m[o + 1];
        const u8 *v = m + o + 2;
        if (o + 2 + l > len) break;
        if (code == 53 && l >= 1) type = v[0];
        else if (code == 1 && l >= 4) mask = g32(v);
        else if (code == 3 && l >= 4) router = g32(v);
        else if (code == 6 && l >= 4) dns = g32(v);
        else if (code == 54 && l >= 4) server = g32(v);
        else if (code == 51 && l >= 4) lease = g32(v);
        o += 2 + l;
    }
    if (type == 2 && dh_state == DH_DISCOVER) {
        dh_offer = g32(m + 16);
        dh_server = server;
        dh_state = DH_REQUEST;
        dh_tries = 0;
        dh_next = 0;
    } else if (type == 5 && dh_state == DH_REQUEST) {
        net.ip = g32(m + 16);
        net.mask = mask ? mask : 0xFFFFFF00;
        net.gw = router;
        if (dns) net.dns = dns;
        dh_state = DH_BOUND;
        dh_renew_at = now_ms() + (u64)MIN(lease, 86400u) * 500;
        char a[16], g[16], d[16];
        ip_str(net.ip, a); ip_str(net.gw, g); ip_str(net.dns, d);
        klog("dhcp: address %s, gateway %s, DNS %s", a, g, d);
    } else if (type == 6 && dh_state == DH_REQUEST) {
        dh_state = DH_DISCOVER;
        dh_next = 0;
    }
}

static void dhcp_tick(void) {
    u64 t = now_ms();
    if (dh_state == DH_BOUND) {
        if (t >= dh_renew_at) { dh_state = DH_DISCOVER; dh_tries = 0; dh_next = 0; }
        return;
    }
    if (dh_state == DH_OFF || t < dh_next) return;
    if (dh_state == DH_DISCOVER) { if (!dh_tries) rng_bytes((u8 *)&dh_xid, 4); dhcp_send(1); }
    else if (dh_state == DH_REQUEST) { if (dh_tries >= 4) { dh_state = DH_DISCOVER; dh_tries = 0; } else dhcp_send(3); }
    dh_tries++;
    dh_next = t + MIN(2000u * dh_tries, 16000u);
}

void net_dhcp_start(void) { if (nif) { dh_state = DH_DISCOVER; dh_tries = 0; dh_next = 0; net.ip = 0; } }

#define DNS_CACHE 16
#define DNS_MAX_TTL 3600
typedef struct query { struct query *next; u16 id, port; const u8 *ask; int asklen; u32 ip, ttl; bool done; } query_t;
static query_t *queries;
static struct { char name[256]; u32 ip; u64 until; } dns_cache[DNS_CACHE];

static int skip_name(const u8 *m, int len, int o) {
    while (o < len) {
        if (m[o] == 0) return o + 1;
        if ((m[o] & 0xC0) == 0xC0) return o + 2;
        o += m[o] + 1;
    }
    return len;
}

static bool dns_rx(u32 src, u16 port, const u8 *m, int len) {
    if (src != net.dns || len < 12) return false;
    query_t *q = queries;
    while (q && (q->port != port || q->id != g16(m))) q = q->next;
    if (!q || q->done || !(m[2] & 0x80)) return q != NULL;
    if (len < q->asklen || memcmp(m + 12, q->ask + 12, q->asklen - 12)) return true;
    q->done = true;
    if (m[3] & 0x0F) return true;
    int count = g16(m + 6), o = q->asklen;
    for (int i = 0; i < count && o < len; i++) {
        o = skip_name(m, len, o);
        if (o + 10 > len) break;
        u16 type = g16(m + o), size = g16(m + o + 8);
        if (type == 1 && size == 4 && o + 14 <= len) { q->ip = g32(m + o + 10); q->ttl = g32(m + o + 4); break; }
        o += 10 + size;
    }
    return true;
}

static void wait_some(void) { wm_pump(false); }

static int dns_question(const char *host, u16 id, u8 *q, int max) {
    int o = 12;
    memset(q, 0, 12);
    p16(q, id);
    q[2] = 1;
    p16(q + 4, 1);
    while (*host) {
        const char *dot = strchr(host, '.');
        int l = dot ? (int)(dot - host) : (int)strlen(host);
        if (l == 0 || l > 63 || o + l + 6 > max) return 0;
        q[o++] = l;
        memcpy(q + o, host, l);
        o += l;
        host += l;
        if (*host == '.') host++;
    }
    q[o++] = 0;
    p16(q + o, 1);
    p16(q + o + 2, 1);
    return o + 4;
}

static void dns_remember(const char *host, u32 ip, u32 ttl) {
    int slot = 0;
    for (int i = 1; i < DNS_CACHE; i++) if (dns_cache[i].until < dns_cache[slot].until) slot = i;
    strlcpy(dns_cache[slot].name, host, sizeof dns_cache[slot].name);
    dns_cache[slot].ip = ip;
    dns_cache[slot].until = now_ms() + (u64)MIN(ttl, (u32)DNS_MAX_TTL) * 1000;
}

bool net_resolve(const char *host, u32 *ip) {
    if (ip_parse(host, ip)) return true;
    if (!strcasecmp(host, "localhost")) { *ip = 0x7F000001; return true; }
    for (int i = 0; i < DNS_CACHE; i++)
        if (dns_cache[i].until > now_ms() && !strcasecmp(dns_cache[i].name, host)) { *ip = dns_cache[i].ip; return true; }
    if (!net.ip || !net.dns || strlen(host) > 253) return false;
    u8 ask[300];
    u16 rnd[2];
    rng_bytes((u8 *)rnd, sizeof rnd);
    query_t q = {.next = queries, .id = rnd[0], .port = 20000 + rnd[1] % 25000, .ask = ask};
    q.asklen = dns_question(host, q.id, ask, sizeof ask);
    if (!q.asklen) return false;
    queries = &q;
    for (int tries = 0; tries < 3 && !q.done; tries++) {
        udp_send(net.dns, q.port, 53, ask, q.asklen);
        u64 end = now_ms() + 2000;
        while (!q.done && now_ms() < end) wait_some();
    }
    query_t **at = &queries;
    while (*at != &q) at = &(*at)->next;
    *at = q.next;
    if (!q.ip) return false;
    dns_remember(host, q.ip, q.ttl);
    *ip = q.ip;
    return true;
}

int net_ping(u32 ip, int timeout_ms) {
    u8 m[64];
    memset(m, 0, sizeof m);
    m[0] = 8;
    p16(m + 4, 0x6A6A);
    p16(m + 6, ++ping_seq);
    for (int i = 8; i < 64; i++) m[i] = 'a' + i % 26;
    p16(m + 2, csum_end(csum_add(0, m, 64)));
    ping_reply_at = 0;
    u64 t0 = now_ms();
    if (!ip_send(ip, 1, m, 64)) return -2;
    while (!ping_reply_at && now_ms() - t0 < (u64)timeout_ms) wait_some();
    return ping_reply_at ? (int)(ping_reply_at - t0) : -1;
}

enum { T_FREE, T_SYN, T_EST, T_FINWAIT, T_CLOSED };
#define TCP_MAX 8
#define MSS 1400
#define TCP_WINDOW 65535
typedef struct {
    int state;
    u32 rip;
    u16 rport, lport;
    u32 snd_una, snd_nxt, rcv_nxt, iss;
    u16 peer_win;
    u8 *tx; int txlen, txcap;
    u8 *rx; int rxlen, rxcap;
    bool peer_fin, fin_sent, want_fin, reset;
    u64 rto_at; int rto, tries;
} tcb_t;
static tcb_t tcbs[TCP_MAX];
static u16 next_port = 49152;

static void tcp_out(tcb_t *t, u8 flags, u32 seq, const u8 *data, int len) {
    u8 s[20 + 4 + MSS];
    int hl = (flags & 0x02) ? 24 : 20;
    memset(s, 0, hl);
    p16(s, t->lport); p16(s + 2, t->rport);
    p32(s + 4, seq); p32(s + 8, (flags & 0x10) ? t->rcv_nxt : 0);
    s[12] = (hl / 4) << 4;
    s[13] = flags;
    int room = t->rxcap - t->rxlen;
    p16(s + 14, (u16)CLAMP(room, 0, 65535));
    if (hl == 24) { s[20] = 2; s[21] = 4; p16(s + 22, MSS); }
    memcpy(s + hl, data, len);
    u8 ph[12];
    p32(ph, net.ip); p32(ph + 4, t->rip); ph[8] = 0; ph[9] = 6; p16(ph + 10, hl + len);
    p16(s + 16, csum_end(csum_add(csum_add(0, ph, 12), s, hl + len)));
    ip_send(t->rip, 6, s, hl + len);
}

static void tcp_push(tcb_t *t) {
    if (t->state != T_EST && t->state != T_FINWAIT) return;
    u32 inflight = t->snd_nxt - t->snd_una;
    int win = MAX((int)t->peer_win, MSS);
    while ((int)inflight < t->txlen && (int)inflight < win) {
        int k = MIN(MSS, t->txlen - (int)inflight);
        k = MIN(k, win - (int)inflight);
        if (k <= 0) break;
        tcp_out(t, 0x18, t->snd_nxt, t->tx + inflight, k);
        t->snd_nxt += k;
        inflight += k;
        if (!t->rto_at) t->rto_at = now_ms() + t->rto;
    }
    if (t->want_fin && !t->fin_sent && (int)inflight == t->txlen) {
        tcp_out(t, 0x11, t->snd_nxt, NULL, 0);
        t->snd_nxt++;
        t->fin_sent = true;
        t->state = T_FINWAIT;
        if (!t->rto_at) t->rto_at = now_ms() + t->rto;
    }
}

static void tcp_timers(void) {
    u64 now = now_ms();
    for (int i = 0; i < TCP_MAX; i++) {
        tcb_t *t = &tcbs[i];
        if (t->state == T_FREE || t->state == T_CLOSED || !t->rto_at || now < t->rto_at) continue;
        if (++t->tries > 8) { t->state = T_CLOSED; t->reset = true; continue; }
        t->rto = MIN(t->rto * 2, 8000);
        t->rto_at = now + t->rto;
        if (t->state == T_SYN) { tcp_out(t, 0x02, t->iss, NULL, 0); continue; }
        t->snd_nxt = t->snd_una;
        t->fin_sent = false;
        tcp_push(t);
    }
}

static void tcp_rx(u32 src, const u8 *s, int len) {
    if (len < 20) return;
    u16 sport = g16(s), dport = g16(s + 2);
    u32 seq = g32(s + 4), ack = g32(s + 8);
    int hl = (s[12] >> 4) * 4;
    u8 fl = s[13];
    if (hl < 20 || hl > len) return;
    tcb_t *t = NULL;
    for (int i = 0; i < TCP_MAX; i++)
        if (tcbs[i].state != T_FREE && tcbs[i].lport == dport && tcbs[i].rport == sport && tcbs[i].rip == src) t = &tcbs[i];
    if (!t || t->state == T_CLOSED) return;
    const u8 *data = s + hl;
    int dl = len - hl;
    if (fl & 0x04) {
        bool real = t->state == T_SYN ? (fl & 0x10) && ack == t->iss + 1 : seq - t->rcv_nxt < TCP_WINDOW;
        if (real) { t->state = T_CLOSED; t->reset = true; }
        return;
    }
    t->peer_win = g16(s + 14);
    if (t->state == T_SYN) {
        if ((fl & 0x12) == 0x12 && ack == t->iss + 1) {
            t->rcv_nxt = seq + 1;
            t->snd_una = t->snd_nxt = ack;
            t->state = T_EST;
            t->rto_at = 0; t->tries = 0; t->rto = 1000;
            tcp_out(t, 0x10, t->snd_nxt, NULL, 0);
            tcp_push(t);
        }
        return;
    }
    if (fl & 0x10) {
        u32 acked = ack - t->snd_una;
        if (acked && acked <= t->snd_nxt - t->snd_una) {
            int drop = MIN((int)acked, t->txlen);
            memmove(t->tx, t->tx + drop, t->txlen - drop);
            t->txlen -= drop;
            t->snd_una = ack;
            t->tries = 0;
            t->rto = 1000;
            t->rto_at = (t->snd_nxt != t->snd_una) ? now_ms() + t->rto : 0;
            if (t->fin_sent && t->snd_una == t->snd_nxt && t->peer_fin) t->state = T_CLOSED;
        }
    }
    bool need_ack = false;
    u32 seen = t->rcv_nxt - seq;
    if (seen && seen < (u32)dl) { data += seen; dl -= seen; seq += seen; }
    if (dl > 0) {
        need_ack = true;
        if (seq == t->rcv_nxt && t->rxlen + dl <= t->rxcap) {
            memcpy(t->rx + t->rxlen, data, dl);
            t->rxlen += dl;
            t->rcv_nxt += dl;
        }
    }
    if ((fl & 0x01) && seq + dl == t->rcv_nxt && !t->peer_fin) {
        t->rcv_nxt++;
        t->peer_fin = true;
        need_ack = true;
        if (t->fin_sent && t->snd_una == t->snd_nxt) t->state = T_CLOSED;
    }
    if (need_ack) tcp_out(t, 0x10, t->snd_nxt, NULL, 0);
    tcp_push(t);
}

int tcp_open(u32 ip, u16 port, int timeout_ms) {
    if (!net.ip) return -1;
    int id = -1;
    for (int i = 0; i < TCP_MAX; i++) if (tcbs[i].state == T_FREE) { id = i; break; }
    if (id < 0) return -1;
    tcb_t *t = &tcbs[id];
    memset(t, 0, sizeof *t);
    t->rip = ip;
    t->rport = port;
    t->lport = next_port++;
    if (next_port < 49152) next_port = 49152;
    rng_bytes((u8 *)&t->iss, 4);
    t->snd_una = t->snd_nxt = t->iss;
    t->rxcap = TCP_WINDOW;
    t->rx = kmalloc(t->rxcap);
    t->txcap = 8192;
    t->tx = kmalloc(t->txcap);
    t->rto = 1000;
    t->state = T_SYN;
    t->rto_at = now_ms() + t->rto;
    tcp_out(t, 0x02, t->iss, NULL, 0);
    u64 end = now_ms() + timeout_ms;
    while (t->state == T_SYN && now_ms() < end) wait_some();
    if (t->state != T_EST) { tcp_close(id); return -1; }
    return id;
}
int tcp_write(int id, const void *data, int len) {
    if (id < 0 || id >= TCP_MAX) return -1;
    tcb_t *t = &tcbs[id];
    if (t->state != T_EST) return -1;
    if (t->txlen + len > t->txcap) { t->txcap = (t->txlen + len) * 2; t->tx = krealloc(t->tx, t->txcap); }
    memcpy(t->tx + t->txlen, data, len);
    t->txlen += len;
    tcp_push(t);
    return len;
}
int tcp_read(int id, void *buf, int max) {
    if (id < 0 || id >= TCP_MAX) return -1;
    tcb_t *t = &tcbs[id];
    if (t->rxlen) {
        int k = MIN(max, t->rxlen);
        memcpy(buf, t->rx, k);
        memmove(t->rx, t->rx + k, t->rxlen - k);
        bool was_full = t->rxcap - t->rxlen < MSS;
        t->rxlen -= k;
        if (was_full && t->state != T_CLOSED) tcp_out(t, 0x10, t->snd_nxt, NULL, 0);
        return k;
    }
    return (t->peer_fin || t->state == T_CLOSED || t->state == T_FREE) ? -1 : 0;
}
void tcp_close(int id) {
    if (id < 0 || id >= TCP_MAX) return;
    tcb_t *t = &tcbs[id];
    if (t->state == T_EST) {
        t->want_fin = true;
        tcp_push(t);
        tcp_out(t, 0x14, t->snd_nxt, NULL, 0);
    }
    kfree(t->rx);
    kfree(t->tx);
    memset(t, 0, sizeof *t);
}

static bool transport_ok(u32 src, u32 dst, u8 proto, const u8 *d, int len) {
    u8 ph[12];
    p32(ph, src); p32(ph + 4, dst);
    ph[8] = 0; ph[9] = proto;
    p16(ph + 10, len);
    return !csum_end(csum_add(csum_add(0, ph, 12), d, len));
}

static u8 frame[1600];
static void ip_rx(const u8 *p, int len) {
    if (len < 20 || (p[0] >> 4) != 4) return;
    int hl = (p[0] & 15) * 4, tl = g16(p + 2);
    if (hl < 20 || tl > len || tl < hl || csum_end(csum_add(0, p, hl))) return;
    if (g16(p + 6) & 0x3FFF) return;
    u32 src = g32(p + 12), dst = g32(p + 16);
    if (net.ip && dst != net.ip && dst != 0xFFFFFFFF && (dst | net.mask) != 0xFFFFFFFF) return;
    const u8 *d = p + hl;
    int dl = tl - hl;
    bool unsummed = p[9] == 17 && dl >= 8 && !g16(d + 6);
    if (p[9] == 1 ? csum_end(csum_add(0, d, dl)) != 0 : !unsummed && !transport_ok(src, dst, p[9], d, dl)) { net.rx_damaged++; return; }
    switch (p[9]) {
    case 1: icmp_rx(src, d, dl); break;
    case 6: tcp_rx(src, d, dl); break;
    case 17: udp_rx(src, d, dl); break;
    }
}
static void net_rx_one(void) {
    if (!nif) return;
    rx_depth++;
    for (int k = 0; k < 8; k++) {
        int n = nif->recv(nif, frame, sizeof frame);
        if (n == 0) break;
        if (n < 14) continue;
        net.rx_packets++;
        if ((net.rx_packets & 7) == 0) { u64 t = rdtsc(); rng_seed(&t, 8); }
        u16 type = g16(frame + 12);
        if (type == 0x0806) arp_rx(frame + 14, n - 14);
        else if (type == 0x0800) ip_rx(frame + 14, n - 14);
    }
    rx_depth--;
}

static nic_t *chosen;
void net_choose(nic_t *n) { chosen = n; }

static void use_first(void) {
    nif = &nics[0];
    strlcpy(net.ifname, nif->name, sizeof net.ifname);
    net.link = nif->link(nif);
    net_dhcp_start();
    klog("net: %s, cable %s, asking for an address (DHCP)", nif->name, net.link ? "connected" : "not connected");
}

void net_poll(void) {
    wifi_poll();
    if (!nif && nnics) use_first();
    if (!nif || rx_depth) return;
    net_rx_one();
    bool link = nif->link(nif);
    nic_t *better = chosen && chosen != nif && chosen->link(chosen) ? chosen : NULL;
    for (int i = 0; !link && !better && i < nnics; i++) if (&nics[i] != nif && nics[i].link(&nics[i])) better = &nics[i];
    if (better) {
        nif = better;
        strlcpy(net.ifname, nif->name, sizeof net.ifname);
        memset(arpc, 0, sizeof arpc);
        net.link = false;
        link = true;
    }
    if (link != net.link) {
        net.link = link;
        klog("%s: link %s", nif->name, link ? "connected" : "disconnected");
        if (link) net_dhcp_start();
    }
    dhcp_tick();
    tcp_timers();
}

void net_init(void) {
    struct { u64 t; datetime_t d; u64 t2; } seed;
    seed.t = rdtsc();
    rtc_read(&seed.d);
    seed.t2 = rdtsc();
    rng_seed(&seed, sizeof seed);
    nic_init();
    udp_listen(68, dhcp_rx);
    if (nnics) use_first();
}
nic_t *net_nic(void) { return nif; }

