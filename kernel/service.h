#pragma once
#include "gamma.h"

void services_start(void);
void services_stop(void);
void services_tick(void);
const char *service_add(const char *name);
bool service_remove(const char *name);
bool service_info(int i, char *out, int size);

void journal_start(void);
void journal_tick(void);
void journal_save(void);
char *journal_before(void);
