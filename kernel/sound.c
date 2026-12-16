#include "sound.h"

#define VOICES 8
#define SONG VOICES
#define FRAME 4
#define LEAD (SOUND_RATE / 4 * FRAME)
#define FADE (SOUND_RATE / 200)
#define TONE_LEVEL 9000
#define TEND_MS 500
#define WAV_PCM 1
#define WAV_EXTENDED 0xFFFE

typedef struct {
    bool on;
    i16 *data;
    u32 frames, rate;
    u64 at, step;
    bool held;
} voice_t;

static const sound_card_t *card;
static voice_t voices[VOICES + 1];
static int volume = 60;
static bool muted, running;
static u32 last, ahead;

const char *sound_name(void) { return card ? card->name : NULL; }
int sound_volume(void) { return volume; }
bool sound_muted(void) { return muted; }
void sound_set_volume(int percent) { volume = CLAMP(percent, 0, 100); muted = false; }
void sound_toggle_mute(void) { muted = !muted; }

bool sound_playing(void) {
    for (int i = 0; i <= SONG; i++) if (voices[i].on && !voices[i].held) return true;
    return false;
}

static void end_voice(voice_t *v) { kfree(v->data); memset(v, 0, sizeof *v); }

void sound_stop(void) {
    for (int i = 0; i <= SONG; i++) end_voice(&voices[i]);
    if (card) memset(card->ring, 0, SOUND_RING);
}

void sound_finish(int most_ms) {
    u64 end = now_ms() + most_ms, quiet = 0;
    if (!card) return;
    while (now_ms() < end && (!quiet || now_ms() < quiet)) {
        sound_poll();
        if (!sound_playing() && !quiet) quiet = now_ms() + LEAD / FRAME * 1000 / SOUND_RATE;
        cpu_relax();
    }
}

static void start_voice(voice_t *v, i16 *data, u32 frames, u32 rate) {
    *v = (voice_t){.on = true, .data = data, .frames = frames, .rate = rate, .step = ((u64)rate << 32) / SOUND_RATE};
    sound_poll();
}

static bool add_voice(i16 *data, u32 frames, u32 rate) {
    for (int i = 0; i < VOICES; i++) {
        if (voices[i].on) continue;
        start_voice(&voices[i], data, frames, rate);
        return true;
    }
    kfree(data);
    return false;
}

static void mix(i16 *out, int frames) {
    int level = muted ? 0 : volume * volume * 256 / 10000;
    for (int i = 0; i < frames; i++) {
        int left = 0, right = 0;
        for (int k = 0; k <= SONG; k++) {
            voice_t *v = &voices[k];
            if (!v->on || v->held) continue;
            u32 n = (u32)(v->at >> 32), part = (u32)v->at >> 17;
            if (n >= v->frames) { end_voice(v); continue; }
            const i16 *a = v->data + n * 2, *b = n + 1 < v->frames ? a + 2 : a;
            left += a[0] + (b[0] - a[0]) * (int)part / 32768;
            right += a[1] + (b[1] - a[1]) * (int)part / 32768;
            v->at += v->step;
        }
        out[i * 2] = (i16)(CLAMP(left, -32768, 32767) * level / 256);
        out[i * 2 + 1] = (i16)(CLAMP(right, -32768, 32767) * level / 256);
    }
}

static void fill(void) {
    while (ahead < LEAD) {
        u32 at = (last + ahead) % SOUND_RING, n = MIN(LEAD - ahead, SOUND_RING - at);
        if (sound_playing()) mix((i16 *)(card->ring + at), n / FRAME);
        else memset(card->ring + at, 0, n);
        ahead += n;
    }
}

void sound_poll(void) {
    static u64 tended, quiet;
    if (!card) return;
    if (!running && !sound_playing()) return;
    if (!running) {
        memset(card->ring, 0, SOUND_RING);
        last = ahead = 0;
        fill();
        card->run(true);
        running = true;
        quiet = 0;
        return;
    }
    u32 now = card->position() % SOUND_RING & ~(FRAME - 1u), moved = (now + SOUND_RING - last) % SOUND_RING;
    ahead = moved < ahead ? ahead - moved : 0;
    last = now;
    fill();
    if (now_ms() >= tended) { if (card->tend) card->tend(); tended = now_ms() + TEND_MS; }
    if (sound_playing()) quiet = 0;
    else if (!quiet) quiet = now_ms() + 2 * TEND_MS;
    else if (now_ms() > quiet) { card->run(false); running = false; }
}

bool sound_tone(int hertz, int ms) {
    if (!card || hertz < 20 || hertz > 20000 || ms < 1 || ms > 10000) return false;
    int frames = SOUND_RATE / 1000 * ms;
    i16 *data = kmalloc_try((usize)frames * FRAME);
    if (!data) return false;
    i64 x = (i64)TONE_LEVEL << 24, y = 0, turn = ((i64)hertz << 24) * 6283185 / 1000000 / SOUND_RATE;
    for (int i = 0; i < frames; i++) {
        int fade = MIN(MIN(i, frames - i), FADE);
        data[i * 2] = data[i * 2 + 1] = (i16)((int)(y >> 24) * fade / FADE);
        y += (x >> 24) * turn;
        x -= (y >> 24) * turn;
    }
    return add_voice(data, frames, SOUND_RATE);
}

static u32 get(const u8 *p, int n) { u32 v = 0; for (int i = 0; i < n; i++) v |= (u32)p[i] << (8 * i); return v; }

static const char *read_wav(const u8 *wav, u32 size, i16 **sound, u32 *length, u32 *speed) {
    const u8 *format = NULL, *data = NULL;
    u32 len = 0;
    if (!card) return "this computer has no sound card that Gamma can use";
    if (size < 44 || memcmp(wav, "RIFF", 4) || memcmp(wav + 8, "WAVE", 4)) return "it is not a WAV sound";
    for (u32 at = 12; at + 8 <= size && !data;) {
        u32 n = get(wav + at + 4, 4);
        if (!memcmp(wav + at, "data", 4)) { data = wav + at + 8; len = MIN(n, size - at - 8); }
        if (n > size - at - 8) break;
        if (!memcmp(wav + at, "fmt ", 4) && n >= 16) format = wav + at + 8;
        at += 8 + n + (n & 1);
    }
    if (!format || !data) return "the sound is damaged";
    u32 kind = get(format, 2), channels = get(format + 2, 2), rate = get(format + 4, 4), bits = get(format + 14, 2);
    if ((kind != WAV_PCM && kind != WAV_EXTENDED) || channels < 1 || channels > 8 || rate < 4000 || rate > 192000 || (bits != 8 && bits != 16 && bits != 24)) return "this kind of WAV sound is not supported";
    u32 width = bits / 8, frames = len / (width * channels);
    if (!frames) return "the sound is empty";
    i16 *out = memory_spare((u64)frames * FRAME) ? kmalloc_try((usize)frames * FRAME) : NULL;
    if (!out) return "there is not enough memory";
    for (u32 i = 0; i < frames; i++)
        for (u32 c = 0; c < 2; c++) {
            const u8 *s = data + (i * channels + (c < channels ? c : 0)) * width;
            out[i * 2 + c] = bits == 8 ? (i16)((s[0] - 128) * 256) : (i16)get(s + width - 2, 2);
        }
    *sound = out;
    *length = frames;
    *speed = rate;
    return NULL;
}

const char *sound_play(const u8 *wav, u32 size) {
    i16 *data;
    u32 frames, rate;
    const char *why = read_wav(wav, size, &data, &frames, &rate);
    if (why) return why;
    return add_voice(data, frames, rate) ? NULL : "too many sounds are playing";
}

bool sound_frames(i16 *data, u32 frames) {
    if (card) return add_voice(data, frames, SOUND_RATE);
    kfree(data);
    return false;
}

const char *sound_song(const u8 *wav, u32 size) {
    i16 *data;
    u32 frames, rate;
    sound_song_end();
    const char *why = read_wav(wav, size, &data, &frames, &rate);
    if (!why) start_voice(&voices[SONG], data, frames, rate);
    return why;
}

bool sound_song_where(int *at_ms, int *total_ms, bool *held) {
    const voice_t *v = &voices[SONG];
    *at_ms = v->on ? (int)((v->at >> 32) * 1000 / v->rate) : 0;
    *total_ms = v->on ? (int)((u64)v->frames * 1000 / v->rate) : 0;
    *held = v->held;
    return v->on;
}

void sound_song_hold(bool hold) { if (voices[SONG].on) voices[SONG].held = hold; }
void sound_song_seek(int permille) { voices[SONG].at = (u64)voices[SONG].frames * CLAMP(permille, 0, 999) / 1000 << 32; }
void sound_song_end(void) { end_voice(&voices[SONG]); }

void sound_init(void) {
    for (int i = 0; i < pci_count && !card; i++) {
        pci_dev_t *p = &pci_devs[i];
        if (p->cls != 4) continue;
        if (p->sub == 3 || (p->sub == 1 && pci_bar_mem(p, 0) && !pci_bar_io(p, 1))) card = hda_start(p);
        else if (p->sub == 1) card = ac97_start(p);
        if (card) p->works = "Ready to use";
    }
    if (card) klog("sound: %s", card->name);
    else klog("sound: no sound card that Gamma can use");
}
