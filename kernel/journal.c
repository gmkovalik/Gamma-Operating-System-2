#include "service.h"

#define LOG_NOW "LOG.TXT"
#define LOG_BEFORE "LOG.OLD"
#define SAVE_EVERY_MS 60000

static bool started;
static u32 saved;

void journal_save(void) {
    if (!started || !storage_ready() || saved == klog_lines()) return;
    const char *text = klog_text();
    saved = klog_lines();
    if (!storage_note_write(LOG_NOW, text, strlen(text))) started = false;
}

void journal_start(void) {
    u32 size;
    char *old = storage_note_read(LOG_NOW, &size);
    if (old) storage_note_write(LOG_BEFORE, old, size);
    kfree(old);
    started = storage_ready();
    journal_save();
}

void journal_tick(void) {
    static u64 next;
    if (now_ms() < next) return;
    next = now_ms() + SAVE_EVERY_MS;
    if (!started && storage_ready()) journal_start();
    journal_save();
}

char *journal_before(void) {
    u32 size;
    return storage_note_read(LOG_BEFORE, &size);
}
