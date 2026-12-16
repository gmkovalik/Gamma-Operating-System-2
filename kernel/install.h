#pragma once
#include "gamma.h"

typedef enum { INSTALL_UPDATE, INSTALL_ERASE } install_how_t;

bool install_has_gamma(disk_t *d);
const char *install_refused(disk_t *d, install_how_t how);
const char *install_begin(disk_t *d, install_how_t how);
bool install_step(void);
void install_cancel(void);
bool install_running(void);
int install_percent(void);
const char *install_doing(void);
const char *install_problem(void);
void app_installer(void);
