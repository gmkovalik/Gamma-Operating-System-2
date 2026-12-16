#pragma once
#include "gamma.h"

#define APPS_MAX 160

typedef struct { char file[40], title[32], about[112], group[16], version[12], needs[80], hash[65]; u32 size; int place; } app_t;
typedef struct { app_t items[APPS_MAX]; int count; } apps_t;
enum { APP_NEW, APP_OLD, APP_READY };

void apps_here(apps_t *list);
char *store_signed(const char *list, int limit, int *len, char *why, int size, const bool *cancel);
bool apps_fetch(apps_t *list, char *why, int size, const bool *cancel);
const app_t *app_named(const apps_t *list, const char *name);
int app_state(const app_t *app);
bool app_hidden(const app_t *app);
bool app_changed_here(const char *name);
bool app_in_documents(const char *name);
bool app_install(const apps_t *list, const app_t *app, char *why, int size, const bool *cancel);
bool app_remove(const char *name);
