#pragma once
#include "gamma.h"

typedef struct { bool known, present, charging, plugged; int percent, minutes; } battery_t;

void acpi_find(void);
void acpi_init(void);
void acpi_poll(void);
void acpi_off(void);
const battery_t *battery_now(void);
