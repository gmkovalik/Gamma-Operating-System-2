#include "gamma.h"

#define SETTINGS "docs/settings.txt"
#define LINE_MAX 400

static const char *value_in(const char *line, int len, const char *key) {
    int n = strlen(key);
    return len > n && !strncmp(line, key, n) && line[n] == ' ' ? line + n + 1 : NULL;
}

bool setting_get(const char *key, char *out, int size) {
    file_t *f = fs_find(SETTINGS);
    out[0] = 0;
    if (!f) return false;
    for (u32 at = 0; at < f->size;) {
        const char *line = f->data + at;
        u32 len = 0;
        while (at + len < f->size && line[len] != '\n') len++;
        const char *value = value_in(line, len, key);
        at += len + 1;
        if (!value) continue;
        int n = MIN((int)(line + len - value), size - 1);
        memcpy(out, value, n);
        out[n] = 0;
        out[strcspn(out, "\r")] = 0;
        return true;
    }
    return false;
}

bool setting_set(const char *key, const char *value) {
    file_t *f = fs_find(SETTINGS);
    u32 size = f ? f->size : 0;
    char *text = kmalloc_try(size + LINE_MAX + 1);
    if (!text) return false;
    u32 n = 0;
    for (u32 at = 0; at < size;) {
        const char *line = f->data + at;
        u32 len = 0;
        while (at + len < size && line[len] != '\n') len++;
        at += len + 1;
        if (!len || value_in(line, len, key)) continue;
        memcpy(text + n, line, len);
        n += len;
        text[n++] = '\n';
    }
    if (value) n += snprintf(text + n, LINE_MAX, "%s %s\n", key, value);
    bool saved = fs_write(SETTINGS, text, n) != NULL;
    kfree(text);
    return saved;
}
