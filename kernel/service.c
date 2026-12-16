#include "service.h"
#include "proc.h"

#define SERVICES 8
#define FIRST_WAIT_MS 1000
#define LAST_WAIT_MS 64000
#define STEADY_MS 60000
#define TRIES 8
#define STOPPED_BY_HAND 130

typedef struct { char name[64]; int pid, crashes; bool given_up; u64 began, again; } service_t;
static service_t list[SERVICES];
static int count;

static void key_of(int i, char *key, int size) { snprintf(key, size, "service%d", i + 1); }

static bool save(void) {
    bool ok = true;
    for (int i = 0; i < SERVICES; i++) {
        char key[16], old[64];
        key_of(i, key, sizeof key);
        if (i < count) ok &= setting_set(key, list[i].name);
        else if (setting_get(key, old, sizeof old)) ok &= setting_set(key, NULL);
    }
    return ok;
}

static bool to_log(void *ctx, const char *text, int n) {
    const service_t *s = ctx;
    while (n > 0 && text[n - 1] == '\n') n--;
    if (n) klog("%s: %.*s", s->name, n, text);
    return true;
}

static const char *start(service_t *s) {
    static char why[128];
    file_t *f = fs_find(s->name);
    if (!f) return "there is no such file";
    proc_start_t wanted = {.name = f->name, .image = (u8 *)f->data, .size = f->size, .write = to_log, .ctx = s};
    s->pid = proc_start(&wanted, why, sizeof why);
    s->began = now_ms();
    return s->pid ? NULL : why;
}

static void run(service_t *s) {
    const char *why = start(s);
    if (!why) { klog("service: %s is running", s->name); return; }
    s->given_up = true;
    klog("service: %s cannot start: %s", s->name, why);
}

void services_start(void) {
    char key[16];
    for (count = 0; count < SERVICES; count++) {
        service_t *s = &list[count];
        memset(s, 0, sizeof *s);
        key_of(count, key, sizeof key);
        if (!setting_get(key, s->name, sizeof s->name) || !s->name[0]) break;
        run(s);
    }
}

void services_stop(void) {
    for (int i = 0; i < count; i++) if (list[i].pid) { proc_stop(list[i].pid); proc_forget(list[i].pid); }
    count = 0;
}

static void ended(service_t *s) {
    int result = proc_result(s->pid);
    proc_forget(s->pid);
    s->pid = 0;
    if (!result || result == STOPPED_BY_HAND) {
        s->given_up = true;
        klog("service: %s %s", s->name, result ? "was stopped by hand" : "has finished");
        return;
    }
    s->crashes = now_ms() - s->began > STEADY_MS ? 1 : s->crashes + 1;
    if (s->crashes >= TRIES) {
        s->given_up = true;
        klog("service: %s failed %d times in a row and stays off", s->name, TRIES);
        wm_toast("A service keeps failing and was switched off (see dmesg).");
        return;
    }
    u32 wait = MIN(FIRST_WAIT_MS << (s->crashes - 1), LAST_WAIT_MS);
    s->again = now_ms() + wait;
    klog("service: %s failed (%d), starting it again in %u s", s->name, result, wait / 1000);
}

void services_tick(void) {
    for (int i = 0; i < count; i++) {
        service_t *s = &list[i];
        if (s->pid && !proc_alive(s->pid)) ended(s);
        else if (!s->pid && !s->given_up && now_ms() >= s->again) run(s);
    }
}

const char *service_add(const char *name) {
    if (count == SERVICES) return "Gamma can keep 8 services running";
    if (!ends_with_ci(name, ".app") || strlen(name) >= sizeof list[0].name) return "a service is a program file that ends in .app";
    for (int i = 0; i < count; i++) if (!strcasecmp(list[i].name, name)) return "that is a service already";
    service_t *s = &list[count];
    memset(s, 0, sizeof *s);
    strlcpy(s->name, name, sizeof s->name);
    const char *why = start(s);
    if (why) return why;
    count++;
    return save() ? NULL : "it runs now, but the choice could not be saved";
}

bool service_remove(const char *name) {
    int i = 0;
    while (i < count && strcasecmp(list[i].name, name)) i++;
    if (i == count) return false;
    if (list[i].pid) { proc_stop(list[i].pid); proc_forget(list[i].pid); }
    for (count--; i < count; i++) list[i] = list[i + 1];
    return save();
}

bool service_info(int i, char *out, int size) {
    if (i >= count) return false;
    const service_t *s = &list[i];
    if (s->pid) snprintf(out, size, "%-24s running, ID %d, failed %d times\n", s->name, s->pid, s->crashes);
    else snprintf(out, size, "%-24s %s\n", s->name, s->given_up ? "off" : "failed, waits to start again");
    return true;
}
