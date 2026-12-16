#pragma once
#include "gamma.h"

#define VAULT_KEY 32
#define VAULT_SALT 16
#define VAULT_NONCE 12
#define VAULT_TAG 16

void vault_use(const u8 *key);
bool vault_ready(void);
bool vault_sealed(const void *data, u32 size);
char *vault_seal(const char *name, const char *data, u32 size, u32 *total);
bool vault_open(const char *name, char *data, u32 *size);
void vault_stretch(const char *password, const u8 *salt, u32 rounds, u8 *key);
void vault_wipe(void *p, usize n);
