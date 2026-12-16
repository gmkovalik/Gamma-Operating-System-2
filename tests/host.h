#pragma once
#include "../kernel/gamma.h"
int printf(const char *f, ...);
void *malloc(usize n);
void *realloc(void *p, usize n);
void free(void *p);
void exit(int code);
extern int test_failures;
#define CHECK(what, ok) do { bool good_ = (ok); if (!good_) test_failures++; printf("%-58s %s\n", what, good_ ? "ok" : "FAIL"); } while (0)
