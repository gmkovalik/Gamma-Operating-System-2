#include "sound.h"

#define PIECES_MAX 6
#define STRENGTH 5200
#define ATTACK (SOUND_RATE / 250)
#define VOLUME "volume"
#define QUIET "systemsounds"
#define SETTLE_MS 1500
#define SAME_GAP_MS 250

typedef struct { int hertz, at_ms, ring_ms; } note_t;
typedef struct { note_t notes[PIECES_MAX]; int count; } tune_t;

static const tune_t tunes[] = {
    [TUNE_HELLO] = {{{196, 0, 1500}, {294, 130, 1400}, {392, 260, 1300}, {494, 390, 1300}, {740, 560, 1500}}, 5},
    [TUNE_BYE] = {{{740, 0, 700}, {494, 140, 700}, {392, 280, 800}, {196, 420, 1000}}, 4},
    [TUNE_ASK] = {{{587, 0, 350}, {880, 110, 450}}, 2},
    [TUNE_NOTE] = {{{784, 0, 350}}, 1},
    [TUNE_WRONG] = {{{220, 0, 300}, {156, 140, 450}}, 2},
};

static bool quiet;
static int saved = -1;
static bool saved_mute;

bool sounds_on(void) { return !quiet; }

void sounds_toggle(void) {
    quiet = !quiet;
    if (!setting_set(QUIET, quiet ? "off" : NULL)) wm_toast("The choice could not be saved.");
    tune(TUNE_NOTE);
}

static void add_note(i32 *mixed, int frames, const note_t *n) {
    int from = SOUND_RATE / 1000 * n->at_ms, len = MIN(SOUND_RATE / 1000 * n->ring_ms, frames - from);
    for (int part = 1; part <= 3; part++) {
        i64 x = (i64)(STRENGTH / (part * part)) << 24, y = 0, turn = ((i64)n->hertz * part << 24) * 6283185 / 1000000 / SOUND_RATE;
        for (int i = 0; i < len; i++) {
            i64 left = (i64)(len - i) * 1024 / len, shape = left * left >> 10;
            if (i < ATTACK) shape = shape * i / ATTACK;
            mixed[from + i] += (i32)((y >> 24) * shape >> 10);
            y += (x >> 24) * turn;
            x -= (y >> 24) * turn;
        }
    }
}

void tune(int which) {
    static u64 last[ARRAY_LEN(tunes)];
    const tune_t *t = &tunes[which];
    if (quiet || !sound_name() || (last[which] && now_ms() - last[which] < SAME_GAP_MS)) return;
    last[which] = now_ms();
    int ms = 0;
    for (int i = 0; i < t->count; i++) ms = MAX(ms, t->notes[i].at_ms + t->notes[i].ring_ms);
    int frames = SOUND_RATE / 1000 * ms;
    i32 *mixed = kmalloc_try((usize)frames * sizeof *mixed);
    i16 *out = mixed ? kmalloc_try((usize)frames * 2 * sizeof *out) : NULL;
    if (out) {
        memset(mixed, 0, (usize)frames * sizeof *mixed);
        for (int i = 0; i < t->count; i++) add_note(mixed, frames, &t->notes[i]);
        for (int i = 0; i < frames; i++) out[i * 2] = out[i * 2 + 1] = (i16)CLAMP(mixed[i], -32768, 32767);
        sound_frames(out, frames);
    }
    kfree(mixed);
}

void sounds_load(void) {
    char value[16];
    quiet = setting_get(QUIET, value, sizeof value);
    if (setting_get(VOLUME, value, sizeof value)) {
        sound_set_volume((int)atoi64(value));
        if (strstr(value, "off")) sound_toggle_mute();
    }
    saved = sound_volume();
    saved_mute = sound_muted();
}

static void save_volume(void) {
    char value[16];
    saved = sound_volume();
    saved_mute = sound_muted();
    snprintf(value, sizeof value, "%d%s", saved, saved_mute ? " off" : "");
    setting_set(VOLUME, value);
}

void sounds_tick(void) {
    static u64 since;
    static int seen = -1;
    static bool seen_mute;
    if (saved < 0) return;
    if (sound_volume() != seen || sound_muted() != seen_mute) { seen = sound_volume(); seen_mute = sound_muted(); since = now_ms(); }
    if ((seen == saved && seen_mute == saved_mute) || now_ms() - since < SETTLE_MS) return;
    save_volume();
}

void sounds_save(void) { if (saved >= 0 && (saved != sound_volume() || saved_mute != sound_muted())) save_volume(); }

void sounds_forget(void) {
    sounds_save();
    saved = -1;
    quiet = false;
}
