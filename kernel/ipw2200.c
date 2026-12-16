#include "wifi.h"
#include "crypto.h"

#define FIRMWARE "ipw2200-bss.fw"
#define STATUS 0x08
#define STATUS_MASK 0x0C
#define FAR_ADDRESS 0x10
#define FAR_DATA 0x14
#define FILL_ADDRESS 0x18
#define FILL_DATA 0x1C
#define RESET 0x20
#define CLOCK 0x24
#define SWITCH 0x30
#define FLUSH 0x90
#define PLL 0xFF4
#define SHARED 0x200
#define DIRECT_END 0x1000
#define SRAM_END 0x30000
#define RX_TABLE 0x500
#define RX_READ 0x2A0
#define RX_WRITE 0xFA0
#define EEPROM_SKIP (SHARED + 0x81C)
#define EEPROM_COPY (SHARED + 0x820)
#define F_BASEBAND 0x200000
#define F_BASEBAND_FIFO 0x200004
#define F_BASEBAND_CODE 0x200010
#define F_EVENT 0x300004
#define F_EEPROM 0x300040
#define F_DMA_BASE 0x3000A0
#define F_DMA_CONTROL 0x3000A4
#define F_DMA_NOW 0x3000D0
#define F_HALT 0x3000E0
#define DMA_LIST 0x27000
#define DMA_ITEMS 64
#define DMA_PIECE 0x1FFF
#define DMA_GO 0x00540100
#define DMA_STOP 0x00540C00
#define DMA_WORD 0x8CEA0000
#define MAX_RESTARTS 5
#define RX_COUNT 32
#define RX_BUFFER 4096
#define RX_LIMIT 3000
#define RX_HEADER 28
#define TX_COUNT 64
#define TX_BUFFER 2048
#define COMMANDS 8
#define TX_QUEUES 4
#define TFD 128
#define CHANNELS 11
#define POWER_DBM 20
#define SIGNAL_ZERO 112
#define BEACONS_LOST 24
#define SCAN_STUCK_MS 10000

enum { R_ARC = 1, R_SOFT = 1 << 7, R_MASTER_OFF = 1 << 8, R_STOP_MASTER = 1 << 9 };
enum { C_READY = 1, C_STANDBY = 2, C_DONE = 4 };
enum { S_READY = 0x01000000, S_FATAL = 0x40000000, S_PARITY = (int)0x80000000 };
enum { CMD_DONE = 2, CMD_SYSTEM = 6, CMD_SSID = 8, CMD_ADDRESS = 11, CMD_RTS = 15, CMD_ASSOCIATE = 21, CMD_RATES = 22, CMD_SCAN = 26, CMD_RULES = 31, CMD_SEED = 34, CMD_POWER = 35, CMD_SENSE = 42 };
enum { MODE_B = 1, MODE_G = 2 };
enum { NOTE_JOIN = 10, NOTE_LOGIN = 11, NOTE_SCAN_DONE = 13, NOTE_BEACON = 17 };
enum { AT_START = 0, AT_LOGGED_IN = 9, AT_JOINED = 12 };
enum { JOIN = 0, LEAVE = 2 };

typedef struct { u32 control, from, to, check; } dma_item_t;
typedef struct { u32 write_reg, read_reg; int count, at; u8 *ring; } queue_t;

typedef struct {
    u8 channel, login, kind, unused;
    u16 policy;
    u8 preamble, mode, bssid[6];
    u32 clock_high, clock_low;
    u16 capability, listen, interval;
    u8 to[6];
    u16 window;
    u8 smr, unused1;
    u16 unused2;
} __attribute__((packed)) associate_t;

typedef struct { u8 mode, count, purpose, unused, rate[WIFI_RATES]; } rates_t;

static u64 regs;
static wifi_card_t me;
static queue_t commands, data[TX_QUEUES];
static u8 *rx, *tx;
static int rx_at, restarts;
static bool running, gave_up, was_off, linked, scanning, no_firmware = true;
static u64 look_again, scan_began;
static u32 scans;
static associate_t request;
static u8 eeprom[256];
static const char *failure;

static u8 settings[20] = {[4] = 1, [6] = 1, [8] = 1, [15] = 0x1E, [18] = 1};

static u32 rd(u32 r) { return mmio_r32(regs + r); }
static void wr(u32 r, u32 v) { mmio_w32(regs + r, v); }
static void on(u32 r, u32 bits) { wr(r, rd(r) | bits); }
static void off(u32 r, u32 bits) { wr(r, rd(r) & ~bits); }
static u32 far_read(u32 a) { wr(FAR_ADDRESS, a); return rd(FAR_DATA); }
static void far_write(u32 a, u32 v) { wr(FAR_ADDRESS, a); wr(FAR_DATA, v); }
static void far_write8(u32 a, u8 v) { wr(FAR_ADDRESS, a); mmio_w8(regs + FAR_DATA, v); }

static bool wait_for(u32 r, u32 bits, int ms) {
    u64 end = now_ms() + ms;
    while ((rd(r) & bits) != bits) if (now_ms() > end) return false;
    return true;
}

static void fill(u32 from, u32 to) {
    wr(FILL_ADDRESS, from);
    for (; from < to; from += 4) wr(FILL_DATA, 0);
}

static u32 eeprom_step(u32 v) { far_write(F_EEPROM, v); io_wait(); return v; }

static u16 eeprom_word(int at) {
    enum { SK = 1, CS = 2, DI = 4, DO = 16 };
    u32 ask = 0x600 | at;
    u16 v = 0;
    eeprom_step(0); eeprom_step(CS); eeprom_step(CS | SK); eeprom_step(CS);
    for (int i = 10; i >= 0; i--) {
        u32 bit = ask >> i & 1 ? DI : 0;
        eeprom_step(CS | bit);
        eeprom_step(CS | bit | SK);
    }
    eeprom_step(CS);
    for (int i = 0; i < 16; i++) {
        eeprom_step(CS | SK);
        eeprom_step(CS);
        v = v << 1 | (far_read(F_EEPROM) & DO ? 1 : 0);
    }
    eeprom_step(0); eeprom_step(CS); eeprom_step(0); eeprom_step(SK);
    return v;
}

static bool stop_chip(void) {
    wr(RESET, R_STOP_MASTER);
    bool ok = wait_for(RESET, R_MASTER_OFF, 500);
    on(RESET, R_ARC);
    return ok;
}

static void reset_chip(void) {
    on(CLOCK, C_DONE);
    wr(PLL, 1u << 29);
    if (!wait_for(CLOCK, C_READY, 250)) klog("wifi0: the clock of the card is not steady");
    on(RESET, R_SOFT);
    sleep_ms(1);
    on(CLOCK, C_DONE);
}

static void start_chip(void) {
    off(RESET, R_MASTER_OFF | R_STOP_MASTER | R_ARC);
    on(CLOCK, C_STANDBY);
}

static bool load_image(const u8 *image, u32 size) {
    dma_item_t items[DMA_ITEMS];
    int n = 0;
    u8 *raw = kmalloc_try(size + 16 * DMA_ITEMS + 16), *to = (u8 *)(((uptr)raw + 15) & ~(uptr)15);
    if (!raw) return false;
    bool ok = !((phys(raw) + size + 16 * DMA_ITEMS + 16) >> 32);
    for (u32 at = 0; ok && at < size;) {
        u32 address, len;
        if (size - at < 8) { ok = false; break; }
        memcpy(&address, image + at, 4);
        memcpy(&len, image + at + 4, 4);
        at += 8;
        if (len > size - at) { ok = false; break; }
        while (len) {
            u32 k = MIN(len, DMA_PIECE);
            if (n == DMA_ITEMS) { ok = false; break; }
            memcpy(to, image + at, k);
            dma_item_t *i = &items[n++];
            i->control = DMA_WORD | k;
            i->from = (u32)phys(to);
            i->to = address;
            i->check = i->control ^ i->from ^ i->to;
            to += (k + 15) & ~15u;
            at += k; address += k; len -= k;
        }
    }
    if (ok && n) {
        fill(DMA_LIST, DMA_LIST + sizeof items);
        far_write(F_DMA_BASE, DMA_LIST);
        wr(FILL_ADDRESS, DMA_LIST);
        for (int i = 0; i < n * 4; i++) wr(FILL_DATA, ((u32 *)items)[i]);
        off(RESET, R_MASTER_OFF | R_STOP_MASTER);
        far_write(F_DMA_CONTROL, DMA_GO);
        u64 end = now_ms() + 1000;
        while ((far_read(F_DMA_NOW) - DMA_LIST) / sizeof(dma_item_t) < (u32)n) if (now_ms() > end) { ok = false; break; }
        far_write(F_DMA_CONTROL, DMA_STOP);
        on(RESET, R_MASTER_OFF | R_STOP_MASTER);
    }
    kfree(raw);
    return ok;
}

static bool load_microcode(const u8 *code, u32 size) {
    enum { SYSTEM_ON = 0x80, LOADING = 0x40, HAS_DATA = 1 };
    u32 alive[7];
    on(RESET, R_STOP_MASTER);
    if (!wait_for(RESET, R_MASTER_OFF, 100)) return false;
    for (u32 a = SHARED; a < DIRECT_END; a += 4) wr(a, 0);
    far_write(F_HALT, 0x80000000);
    sleep_ms(5);
    off(RESET, R_ARC);
    sleep_ms(5);
    far_write(F_HALT, 0);
    sleep_ms(1);
    far_write(F_EVENT, 1);
    sleep_ms(1);
    far_write(F_EVENT, 0);
    sleep_ms(1);
    far_write8(F_BASEBAND, 0);
    far_write8(F_BASEBAND, LOADING);
    sleep_ms(1);
    for (u32 i = 0; i + 1 < size; i += 2) {
        wr(FAR_ADDRESS, F_BASEBAND_CODE);
        mmio_w16(regs + FAR_DATA, code[i] | code[i + 1] << 8);
    }
    far_write8(F_BASEBAND, 0);
    far_write8(F_BASEBAND, SYSTEM_ON);
    u64 end = now_ms() + 200;
    while (!(far_read(F_BASEBAND) & HAS_DATA)) if (now_ms() > end) return false;
    for (int i = 0; i < ARRAY_LEN(alive); i++) alive[i] = far_read(F_BASEBAND_FIFO);
    far_write8(F_BASEBAND, 0);
    const u8 *a = (u8 *)alive;
    return a[0] == 1 && a[25] == 1;
}

static void start_queue(queue_t *q, int count, u32 base, u32 read_reg, u32 write_reg) {
    if (!q->ring) q->ring = kmalloc_aligned(count * TFD, 4096);
    memset(q->ring, 0, count * TFD);
    q->count = count;
    q->at = 0;
    q->read_reg = read_reg;
    q->write_reg = write_reg;
    wr(base, (u32)phys(q->ring));
    wr(base + 4, count);
    wr(read_reg, 0);
    wr(write_reg, 0);
    rd(FLUSH);
}

static bool full(queue_t *q) {
    u32 read = rd(q->read_reg);
    return read >= (u32)q->count || (q->at + 2) % q->count == (int)read;
}

static u8 *next_slot(queue_t *q) { return memset(q->ring + q->at * TFD, 0, TFD); }

static void post(queue_t *q) {
    __asm__ volatile("" ::: "memory");
    q->at = (q->at + 1) % q->count;
    wr(q->write_reg, q->at);
    rd(FLUSH);
}

static bool command(int which, const void *with, int len) {
    if (len > TFD - 8 || full(&commands)) return false;
    u8 *t = next_slot(&commands);
    t[0] = 1;
    t[2] = 4;
    t[4] = which;
    t[5] = len;
    if (len) memcpy(t + 8, with, len);
    post(&commands);
    u64 end = now_ms() + 1000;
    while (rd(commands.read_reg) != (u32)commands.at) {
        if (rd(STATUS) & (S_FATAL | S_PARITY)) return false;
        if (now_ms() > end) { klog("wifi0: the card did not take command %d", which); return false; }
    }
    return true;
}

static bool send_rates(const wifi_net_t *net) {
    static const u8 all[WIFI_RATES] = {0x82, 0x84, 11, 22, 12, 18, 24, 36, 48, 72, 96, 108};
    rates_t r = {.mode = !net || net->fast ? MODE_G : MODE_B, .count = net ? net->nrates : WIFI_RATES, .purpose = !net};
    memcpy(r.rate, net ? net->rates : all, r.count);
    return command(CMD_RATES, &r, sizeof r);
}

static bool configure(void) {
    struct { u8 count, mode, list[37][2]; } power = {.count = CHANNELS};
    u16 rts[2] = {2304, 0};
    u32 seed;
    for (int i = 0; i < CHANNELS; i++) { power.list[i][0] = i + 1; power.list[i][1] = POWER_DBM; }
    power.mode = MODE_G;
    if (!command(CMD_POWER, &power, sizeof power)) return false;
    power.mode = MODE_B;
    rng_bytes((u8 *)&seed, sizeof seed);
    settings[11] = 0;
    return command(CMD_POWER, &power, sizeof power) && command(CMD_ADDRESS, me.mac, 6) && command(CMD_SYSTEM, settings, sizeof settings)
        && send_rates(NULL) && command(CMD_RTS, rts, sizeof rts) && command(CMD_SEED, &seed, sizeof seed) && command(CMD_DONE, NULL, 0);
}

static void give_buffers(void) { wr(RX_WRITE, (rx_at + RX_COUNT - 2) % RX_COUNT); }

static const char *boot_chip(const u8 *file, u32 size) {
    static const u32 base[TX_QUEUES] = {0x208, 0x210, 0x218, 0x220};
    u32 part[4];
    if (size < 16) return "the firmware file is damaged";
    memcpy(part, file, 16);
    u64 want = 16 + (u64)part[1] + part[2] + part[3];
    if (want > size || !part[1] || !part[2] || !part[3]) return "the firmware file is damaged";
    const u8 *starter = file + 16, *microcode = starter + part[1], *program = microcode + part[2];
    wr(STATUS_MASK, 0);
    wr(STATUS, 0xFFFFFFFF);
    stop_chip();
    reset_chip();
    fill(0, SRAM_END);
    if (!load_image(starter, part[1])) return "the starter program could not be loaded";
    start_chip();
    if (!wait_for(STATUS, S_READY, 500)) return "the starter program did not run";
    wr(STATUS, S_READY);
    if (!load_microcode(microcode, part[2])) return "the radio code did not start";
    stop_chip();
    if (!load_image(program, part[3])) return "the main program could not be loaded";
    wr(EEPROM_SKIP, 0);
    start_queue(&commands, COMMANDS, 0x200, 0x280, 0xF80);
    for (int i = 0; i < TX_QUEUES; i++) start_queue(&data[i], TX_COUNT, base[i], 0x284 + i * 4, 0xF84 + i * 4);
    wr(STATUS_MASK, 0);
    wr(STATUS, 0xFFFFFFFF);
    start_chip();
    if (!wait_for(STATUS, S_READY, 500)) return "the main program did not run";
    if (rd(STATUS) & S_PARITY) return "the memory of the card has errors";
    wr(STATUS, S_READY);
    for (int i = 0; i < 128; i++) { u16 v = eeprom_word(i); eeprom[i * 2] = v; eeprom[i * 2 + 1] = v >> 8; }
    bool good = eeprom[0x49] != 0;
    for (int i = 0; good && i < (int)sizeof eeprom; i++) mmio_w8(regs + EEPROM_COPY + i, eeprom[i]);
    wr(EEPROM_SKIP, !good);
    rx_at = 0;
    for (int i = 0; i < RX_COUNT; i++) wr(RX_TABLE + i * 4, (u32)phys(rx + i * RX_BUFFER));
    give_buffers();
    wr(RX_READ, 0);
    wr(STATUS, 0xFFFFFFFF);
    memcpy(me.mac, eeprom + 0x42, 6);
    linked = scanning = false;
    return NULL;
}

static bool radio_off(void) { return !(rd(SWITCH) & 0x10000); }

static const char *trouble(void) {
    if (failure) return failure;
    if (no_firmware) return "Intel's file " FIRMWARE " is needed in Documents";
    if (running && radio_off()) return "The wireless switch of the computer is off";
    return running ? NULL : "The Wi-Fi card is not running";
}

static void fail(const char *why) {
    running = false;
    static char text[128];
    if (++restarts <= MAX_RESTARTS) { klog("wifi0: %s; trying again", why); return; }
    snprintf(text, sizeof text, "The Wi-Fi card stopped: %s", why);
    failure = text;
    klog("wifi0: %s", text);
    gave_up = true;
}

static void try_start(void) {
    if (gave_up || now_ms() < look_again) return;
    look_again = now_ms() + 3000;
    file_t *f = fs_find(FIRMWARE);
    no_firmware = !f;
    if (!f) return;
    const char *why = boot_chip((u8 *)f->data, f->size);
    if (!why && !radio_off() && !configure()) why = "it did not accept its settings";
    if (why) { fail(why); return; }
    running = true;
}

static bool scan(void) {
    enum { PASSIVE = 1, ACTIVE = 3, BOTH = 4, DIRECT = 2 };
    struct { u32 count; u8 channels[54], how[27], unused; u16 stay[5]; } __attribute__((packed)) ask = {.count = ++scans};
    if (!running || scanning) return false;
    int n = 0;
    for (int c = 1; c <= CHANNELS; c++) {
        if (linked && c == request.channel) continue;
        n++;
        ask.channels[n] = c;
        ask.how[n / 2] |= ACTIVE << (n & 1 ? 0 : 4);
    }
    ask.channels[0] = MODE_B << 6 | n;
    ask.stay[PASSIVE] = 120;
    ask.stay[DIRECT] = ask.stay[ACTIVE] = ask.stay[BOTH] = 20;
    scanning = command(CMD_SCAN, &ask, sizeof ask);
    scan_began = now_ms();
    return scanning;
}

static bool join(const wifi_net_t *net, const u8 *rules, int rules_len) {
    enum { SHORT_PREAMBLE = 0x20 };
    if (!running || scanning) return false;
    request = (associate_t){.channel = net->channel, .kind = JOIN, .policy = rules ? 2 : 0, .mode = net->fast ? MODE_G : MODE_B, .clock_low = net->clock[0], .clock_high = net->clock[1],
                            .capability = net->capability, .listen = 10, .interval = net->interval};
    if (net->capability & SHORT_PREAMBLE) request.preamble = 4;
    memcpy(request.bssid, net->bssid, 6);
    memcpy(request.to, net->bssid, 6);
    u16 sense[2] = {net->signal + SIGNAL_ZERO, 0};
    settings[11] = net->fast;
    return (!rules || command(CMD_RULES, rules, rules_len)) && command(CMD_SSID, net->ssid, strlen(net->ssid)) && send_rates(net)
        && command(CMD_SYSTEM, settings, sizeof settings) && command(CMD_SENSE, sense, sizeof sense) && command(CMD_ASSOCIATE, &request, sizeof request);
}

static bool send(const u8 *header, const u8 *body, int len, int plain_len) {
    enum { ACK = 0x80, SEALED_HERE = 0x20, OLD_RATES = 1 };
    queue_t *q = &data[0];
    if (!running || !linked || len > TX_BUFFER || full(q)) return false;
    u8 *buffer = tx + q->at * TX_BUFFER, *t = next_slot(q);
    u32 one = 1, at = (u32)phys(buffer);
    memcpy(buffer, body, len);
    t[2] = 4;
    t[12] = 11;
    t[14] = plain_len; t[15] = plain_len >> 8;
    t[17] = SEALED_HERE | request.preamble | (header[16] & 1 ? 0 : ACK);
    t[18] = request.mode == MODE_B ? OLD_RATES : 0;
    memcpy(t + 48, header, 24);
    memcpy(t + 88, &one, 4);
    memcpy(t + 92, &at, 4);
    t[116] = len; t[117] = len >> 8;
    post(q);
    return true;
}

static void lost(void) { linked = false; wifi_lost(); }

static void note(const u8 *p, int size) {
    const u8 *d = p + 16;
    u32 beacon[2];
    switch (p[12]) {
    case NOTE_SCAN_DONE:
        scanning = false;
        wifi_scan_ended();
        break;
    case NOTE_LOGIN:
        if (size && d[0] == AT_START) lost();
        break;
    case NOTE_JOIN:
        if (!size) break;
        if (d[0] == AT_JOINED) {
            linked = true;
            if (!command(CMD_SYSTEM, settings, sizeof settings)) klog("wifi0: the settings were not taken after joining");
            wifi_joined();
        }
        else if (d[0] == AT_START || (d[0] == AT_LOGGED_IN && linked)) lost();
        break;
    case NOTE_BEACON:
        if (size < 8) break;
        memcpy(beacon, d, 8);
        if (beacon[0] == 1 && beacon[1] > BEACONS_LOST && linked) {
            request.kind = LEAVE;
            command(CMD_ASSOCIATE, &request, sizeof request);
            lost();
        }
        break;
    }
}

static void receive(void) {
    enum { FRAME = 9, NOTE = 3 };
    u32 end = rd(RX_READ);
    if (end >= RX_COUNT) return;
    while (rx_at != (int)end) {
        const u8 *p = rx + rx_at * RX_BUFFER;
        int slot = rx_at, size = p[14] | p[15] << 8, len = p[26] | p[27] << 8;
        if (p[0] == FRAME && len <= RX_LIMIT - RX_HEADER) wifi_got_frame(p + RX_HEADER, len, p[17] - SIGNAL_ZERO);
        else if (p[0] == NOTE && size <= RX_LIMIT - 16) note(p, size);
        rx_at = (rx_at + 1) % RX_COUNT;
        wr(RX_TABLE + slot * 4, (u32)phys(p));
        give_buffers();
    }
}

static void leave(void) {
    if (!running) return;
    request.kind = LEAVE;
    if (!command(CMD_ASSOCIATE, &request, sizeof request)) return;
    u64 end = now_ms() + 500;
    while (linked && now_ms() < end) receive();
    linked = false;
}

static void poll(void) {
    if (!running) { try_start(); return; }
    if (radio_off()) {
        if (linked) lost();
        was_off = true;
        return;
    }
    if (was_off) { was_off = running = false; look_again = 0; return; }
    u32 s = rd(STATUS);
    if (s == 0xFFFFFFFF || s & (S_FATAL | S_PARITY)) {
        if (linked) lost();
        fail("its program stopped");
        return;
    }
    wr(STATUS, s);
    receive();
    if (scanning && now_ms() > scan_began + SCAN_STUCK_MS) fail("a search did not end");
}

void ipw_start(pci_dev_t *p) {
    regs = pci_bar_mem(p, 0);
    if (!regs) return;
    pci_cfg_write(p, 0x40, pci_cfg(p, 0x40) & 0xFFFF00FF);
    pci_enable(p);
    rx = kmalloc_aligned(RX_COUNT * RX_BUFFER, 4096);
    tx = kmalloc_aligned(TX_COUNT * TX_BUFFER, 4096);
    if ((phys(rx) | phys(tx)) >> 32) { klog("wifi0: the card cannot reach the memory that Gamma has"); return; }
    p->needs_file = FIRMWARE;
    bool abg = p->device == 0x4223 || p->device == 0x4224;
    me = (wifi_card_t){.model = abg ? "Intel PRO/Wireless 2915ABG" : "Intel PRO/Wireless 2200BG", .trouble = trouble, .scan = scan, .join = join, .leave = leave, .send = send, .poll = poll};
    wifi_add(&me);
}
