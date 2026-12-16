#include "sound.h"

#define CAPS 0x00
#define CONTROL 0x08
#define CODECS 0x0E
#define INTERRUPTS 0x20
#define CORB 0x40
#define CORB_WRITE 0x48
#define CORB_READ 0x4A
#define CORB_CONTROL 0x4C
#define CORB_SIZE 0x4E
#define RIRB 0x50
#define RIRB_WRITE 0x58
#define RIRB_COUNT 0x5A
#define RIRB_CONTROL 0x5C
#define RIRB_STATUS 0x5D
#define RIRB_SIZE 0x5E
#define STREAMS 0x80
#define S_CONTROL 0x00
#define S_POSITION 0x04
#define S_LENGTH 0x08
#define S_LAST 0x0C
#define S_FORMAT 0x12
#define S_LIST 0x18
#define RING_SIZE 256
#define STREAM_TAG 1
#define FORMAT_48K_16_STEREO 0x0011

enum { GET_PARAM = 0xF00, GET_LINKS = 0xF02, SET_SELECT = 0x701, SET_POWER = 0x705, SET_STREAM = 0x706, SET_PIN = 0x707, GET_SENSE = 0xF09, SET_EAPD = 0x70C, GET_DEFAULT = 0xF1C };
enum { PARAM_ID = 0, PARAM_NODES = 4, PARAM_GROUP = 5, PARAM_WIDGET = 9, PARAM_PIN = 12, PARAM_AMP_IN = 13, PARAM_LINKS = 14, PARAM_AMP_OUT = 18 };
enum { KIND_OUTPUT, KIND_INPUT, KIND_MIXER, KIND_SELECTOR, KIND_PIN };
enum { IS_LINE, IS_SPEAKER, IS_PHONES };
#define NODES 128
#define PATHS 8
#define LINKS 32
#define WALK_DEPTH 6

typedef struct { u64 at; u32 len, flags; } piece_t;
typedef struct { int pin, device; bool senses; } output_t;

static u64 regs, stream;
static u32 *corb;
static u64 *rirb;
static int rirb_at, codec, first_node, nnodes;
static u32 amp_default_out;
static output_t outputs[PATHS];
static int noutputs;
static bool phones_in;
static sound_card_t card;

static bool ask(u32 verb, u32 *answer) {
    int at = (mmio_r16(regs + CORB_WRITE) + 1) % RING_SIZE;
    corb[at] = verb;
    barrier();
    mmio_w16(regs + CORB_WRITE, at);
    u64 end = now_ms() + 50;
    while ((mmio_r16(regs + RIRB_WRITE) & 255) == rirb_at) if (now_ms() > end) return false;
    rirb_at = (rirb_at + 1) % RING_SIZE;
    mmio_w8(regs + RIRB_STATUS, 5);
    *answer = (u32)((volatile u64 *)rirb)[rirb_at];
    return true;
}

static u32 say(int node, int verb, int value) { u32 v = 0; ask((u32)codec << 28 | (u32)node << 20 | (u32)verb << 8 | (u32)value, &v); return v; }
static u32 say_long(int node, int verb, int value) { u32 v = 0; ask((u32)codec << 28 | (u32)node << 20 | (u32)verb << 16 | (u32)value, &v); return v; }
static u32 param(int node, int which) { return say(node, GET_PARAM, which); }
static int kind(int node) { return param(node, PARAM_WIDGET) >> 20 & 15; }

static int links_of(int node, int *out) {
    u32 info = param(node, PARAM_LINKS);
    bool wide = info & 128;
    int count = info & 127, n = 0, each = wide ? 2 : 4, bits = wide ? 16 : 8;
    for (int i = 0; i < count; i += each) {
        u32 v = say(node, GET_LINKS, i);
        for (int k = 0; k < each && i + k < count && n < LINKS; k++) {
            int e = v >> (k * bits) & (wide ? 0xFFFF : 0xFF), range = wide ? 0x8000 : 0x80, to = e & (range - 1);
            if (e & range && n) for (int j = out[n - 1] + 1; j < to && n < LINKS; j++) out[n++] = j;
            if (n < LINKS) out[n++] = to;
        }
    }
    return n;
}

static void open_amp(int node, bool in, int index) {
    u32 widget = param(node, PARAM_WIDGET);
    if (!(widget & (in ? 2 : 4))) return;
    u32 amp = widget & 8 ? param(node, in ? PARAM_AMP_IN : PARAM_AMP_OUT) : in ? 0 : amp_default_out;
    say_long(node, 3, (in ? 0x4000 : 0x8000) | 0x3000 | (index & 15) << 8 | (amp & 127));
}

static bool walk(int node, int depth) {
    int links[LINKS];
    if (depth > WALK_DEPTH || node < first_node || node >= first_node + nnodes) return false;
    int what = kind(node);
    if (what == KIND_OUTPUT) {
        say(node, SET_POWER, 0);
        open_amp(node, false, 0);
        say(node, SET_STREAM, STREAM_TAG << 4);
        say_long(node, 2, FORMAT_48K_16_STEREO);
        return true;
    }
    if (what == KIND_INPUT || what > KIND_PIN || (what == KIND_PIN && depth)) return false;
    int n = links_of(node, links);
    for (int i = 0; i < n; i++) {
        if (!walk(links[i], depth + 1)) continue;
        say(node, SET_POWER, 0);
        if (n > 1 && what != KIND_MIXER) say(node, SET_SELECT, i);
        open_amp(node, true, i);
        open_amp(node, false, 0);
        return true;
    }
    return false;
}

static void add_output(int pin) {
    u32 can = param(pin, PARAM_PIN), setup = say(pin, GET_DEFAULT, 0);
    int device = setup >> 20 & 15, place = setup >> 30;
    if (!(can & 16) || place == 1 || device > IS_PHONES || noutputs == PATHS || !walk(pin, 0)) return;
    say(pin, SET_PIN, device == IS_PHONES ? 0xC0 : 0x40);
    if (can & 1u << 16) say(pin, SET_EAPD, 2);
    outputs[noutputs++] = (output_t){pin, device, can & 4 && !(setup & 0x100) && place == 0};
}

static void tend(void) {
    bool in = false;
    for (int i = 0; i < noutputs; i++) if (outputs[i].device == IS_PHONES && outputs[i].senses && say(outputs[i].pin, GET_SENSE, 0) >> 31) in = true;
    if (in == phones_in) return;
    phones_in = in;
    for (int i = 0; i < noutputs; i++) if (outputs[i].device == IS_SPEAKER) say(outputs[i].pin, SET_PIN, in ? 0 : 0x40);
}

static bool setup_codec(void) {
    u32 groups = param(0, PARAM_NODES);
    for (int g = groups >> 16 & 255, end = g + (groups & 255); g < end; g++) {
        if ((param(g, PARAM_GROUP) & 255) != 1) continue;
        say(g, SET_POWER, 0);
        sleep_ms(10);
        amp_default_out = param(g, PARAM_AMP_OUT);
        u32 nodes = param(g, PARAM_NODES);
        first_node = nodes >> 16 & 255;
        nnodes = MIN(nodes & 255, (u32)NODES);
        for (int n = first_node; n < first_node + nnodes; n++) if (kind(n) == KIND_PIN) add_output(n);
        if (noutputs) return true;
    }
    return false;
}

static bool wait8(u64 at, u8 mask, u8 want) {
    u64 end = now_ms() + 100;
    while ((mmio_r8(at) & mask) != want) if (now_ms() > end) return false;
    return true;
}

static bool start_rings(void) {
    u8 *page = kmalloc_aligned(4096, 4096);
    corb = (u32 *)page;
    rirb = (u64 *)(page + 2048);
    mmio_w8(regs + CORB_CONTROL, 0);
    mmio_w8(regs + RIRB_CONTROL, 0);
    if (!wait8(regs + CORB_CONTROL, 2, 0) || !wait8(regs + RIRB_CONTROL, 2, 0)) return false;
    mmio_w64(regs + CORB, phys(corb));
    mmio_w64(regs + RIRB, phys(rirb));
    mmio_w8(regs + CORB_SIZE, 2);
    mmio_w8(regs + RIRB_SIZE, 2);
    mmio_w16(regs + CORB_WRITE, 0);
    mmio_w16(regs + CORB_READ, 0x8000);
    sleep_ms(1);
    mmio_w16(regs + CORB_READ, 0);
    mmio_w16(regs + RIRB_WRITE, 0x8000);
    mmio_w16(regs + RIRB_COUNT, 1);
    rirb_at = 0;
    mmio_w8(regs + CORB_CONTROL, 2);
    mmio_w8(regs + RIRB_CONTROL, 3);
    return true;
}

static void run(bool on) {
    mmio_w8(stream + S_CONTROL, on ? 2 : 0);
    if (!on) wait8(stream + S_CONTROL, 2, 0);
}

static u32 position(void) { return mmio_r32(stream + S_POSITION); }

static bool setup_stream(void) {
    int inputs = mmio_r16(regs + CAPS) >> 8 & 15, outs = mmio_r16(regs + CAPS) >> 12;
    if (!outs) return false;
    stream = regs + STREAMS + inputs * 0x20;
    mmio_w8(stream + S_CONTROL, 0);
    wait8(stream + S_CONTROL, 2, 0);
    mmio_w8(stream + S_CONTROL, 1);
    wait8(stream + S_CONTROL, 1, 1);
    mmio_w8(stream + S_CONTROL, 0);
    if (!wait8(stream + S_CONTROL, 1, 0)) return false;
    card.ring = kmalloc_aligned(SOUND_RING, SOUND_PIECE);
    piece_t *list = kmalloc_aligned(SOUND_PIECES * sizeof *list, 128);
    for (int i = 0; i < SOUND_PIECES; i++) list[i] = (piece_t){phys(card.ring + i * SOUND_PIECE), SOUND_PIECE, 0};
    mmio_w8(stream + S_CONTROL + 2, STREAM_TAG << 4);
    mmio_w32(stream + S_LENGTH, SOUND_RING);
    mmio_w16(stream + S_LAST, SOUND_PIECES - 1);
    mmio_w16(stream + S_FORMAT, FORMAT_48K_16_STEREO);
    mmio_w64(stream + S_LIST, phys(list));
    return true;
}

const sound_card_t *hda_start(pci_dev_t *p) {
    static char name[48];
    regs = pci_bar_mem(p, 0);
    if (!regs || (uptr)regs != regs) return NULL;
    pci_enable(p);
    mmio_w32(regs + CONTROL, 0);
    wait8(regs + CONTROL, 1, 0);
    sleep_ms(1);
    mmio_w32(regs + CONTROL, 1);
    if (!wait8(regs + CONTROL, 1, 1)) { klog("sound: the HD Audio controller did not start"); return NULL; }
    sleep_ms(5);
    if (!(mmio_r16(regs + CAPS) & 1) && (boot.heap_base + boot.heap_size) >> 32) { klog("sound: this controller cannot reach all of the memory"); return NULL; }
    mmio_w32(regs + INTERRUPTS, 0);
    u16 found = mmio_r16(regs + CODECS);
    if (!start_rings()) return NULL;
    for (codec = 0; codec < 15; codec++) {
        if (!(found >> codec & 1)) continue;
        u32 id = param(0, PARAM_ID);
        if (!setup_codec()) continue;
        if (!setup_stream()) return NULL;
        snprintf(name, sizeof name, "HD Audio (%04x:%04x), %d outputs", id >> 16, id & 0xFFFF, noutputs);
        card.name = name;
        card.run = run;
        card.position = position;
        card.tend = tend;
        return &card;
    }
    klog("sound: no usable codec behind the HD Audio controller");
    return NULL;
}
