#pragma once
#include "gamma.h"

#define DEVICES_MAX 96
#define DRIVERS_MAX 64

typedef enum { DEVICE_WORKS, DEVICE_PLAIN, DEVICE_NEEDS_FILE, DEVICE_NO_DRIVER } device_state_t;

typedef struct {
    char name[96], about[200];
    device_state_t state;
    u16 vendor, product;
    bool network;
} device_t;

typedef struct {
    char ids[160], title[96], file[40], url[200], hash[129], member[80], terms[160];
    u32 size;
} driver_t;

typedef struct {
    window_t *window;
    driver_t found;
    char line[160], status[260];
    bool busy, cancel;
} driver_job_t;

int devices_list(device_t *out, int max);
const char *device_state_name(device_state_t s);
bool driver_find(const device_t *d, driver_t *out, char *why, int size, const bool *cancel);
bool driver_from_disk(const device_t *d, char *why, int size);
bool driver_install(const driver_t *r, char *why, int size, const bool *cancel);

void driver_get(driver_job_t *job, const device_t *d);

void app_devices(void);
void app_network(void);
