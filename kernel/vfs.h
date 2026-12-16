#pragma once
#include "gamma.h"

typedef void (*vfs_entry_fn)(void *ctx, const char *name, bool folder, u32 size);
typedef struct {
    const char *name;
    void *(*mount)(part_t *p);
    bool (*list)(void *volume, const char *folder, vfs_entry_fn each, void *ctx);
    char *(*load)(void *volume, const char *path, u32 *size);
} vfs_driver_t;

extern const vfs_driver_t fat_driver, iso_driver;
bool fat_put(void *volume, const char *path, const char *data, u32 size);

const char *vfs_list(int part, const char *folder, vfs_entry_fn each, void *ctx);
const char *vfs_load(int part, const char *path, char **data, u32 *size);
