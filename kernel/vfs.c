#include "vfs.h"

static const vfs_driver_t *const drivers[] = {&fat_driver, &iso_driver};

static const char *open_part(int part, const vfs_driver_t **how, void **volume) {
    if (part < 0 || part >= nparts || !parts[part].disk) return "there is no partition with that number (see disks)";
    for (int i = 0; i < ARRAY_LEN(drivers); i++) {
        *how = drivers[i];
        *volume = drivers[i]->mount(&parts[part]);
        if (*volume) return NULL;
    }
    return "Gamma cannot read that kind of partition";
}

const char *vfs_list(int part, const char *folder, vfs_entry_fn each, void *ctx) {
    const vfs_driver_t *how;
    void *volume;
    const char *why = open_part(part, &how, &volume);
    if (why) return why;
    if (!how->list(volume, folder, each, ctx)) why = "that folder is not there or cannot be read";
    kfree(volume);
    return why;
}

const char *vfs_load(int part, const char *path, char **data, u32 *size) {
    const vfs_driver_t *how;
    void *volume;
    const char *why = open_part(part, &how, &volume);
    if (why) return why;
    *data = how->load(volume, path, size);
    kfree(volume);
    return *data ? NULL : "that file is not there, is too large or cannot be read";
}
