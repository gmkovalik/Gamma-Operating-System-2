#pragma once
#include "gamma.h"

#define SOUND_RATE 48000
#define SOUND_PIECES 32
#define SOUND_PIECE 4096
#define SOUND_RING (SOUND_PIECES * SOUND_PIECE)

typedef struct {
    const char *name;
    u8 *ring;
    void (*run)(bool on);
    u32 (*position)(void);
    void (*tend)(void);
} sound_card_t;

void sound_init(void);
void sound_poll(void);
const char *sound_name(void);
int sound_volume(void);
void sound_set_volume(int percent);
void sound_toggle_mute(void);
bool sound_muted(void);
bool sound_tone(int hertz, int ms);
const char *sound_play(const u8 *wav, u32 size);
bool sound_playing(void);
void sound_stop(void);
void sound_finish(int most_ms);
bool sound_frames(i16 *data, u32 frames);
const char *sound_song(const u8 *wav, u32 size);
bool sound_song_where(int *at_ms, int *total_ms, bool *held);
void sound_song_hold(bool hold);
void sound_song_seek(int permille);
void sound_song_end(void);

enum { TUNE_HELLO, TUNE_BYE, TUNE_ASK, TUNE_NOTE, TUNE_WRONG };
void tune(int which);
bool sounds_on(void);
void sounds_toggle(void);
void sounds_load(void);
void sounds_tick(void);
void sounds_save(void);
void sounds_forget(void);
void app_player(const char *path);

const sound_card_t *hda_start(pci_dev_t *p);
const sound_card_t *ac97_start(pci_dev_t *p);
