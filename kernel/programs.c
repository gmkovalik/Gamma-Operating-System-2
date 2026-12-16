#include "gamma.h"

#if defined(__aarch64__)
static const u8 primes[] = {
#embed "../build/primesarm.app"
};
static const u8 plasma[] = {
#embed "../build/plasmaarm.app"
};
static const u8 faulty[] = {
#embed "../build/faultyarm.app"
};
#elif defined(__x86_64__)
static const u8 primes[] = {
#embed "../build/primes64.app"
};
static const u8 plasma[] = {
#embed "../build/plasma64.app"
};
static const u8 faulty[] = {
#embed "../build/faulty64.app"
};
#else
static const u8 primes[] = {
#embed "../build/primes32.app"
};
static const u8 plasma[] = {
#embed "../build/plasma32.app"
};
static const u8 faulty[] = {
#embed "../build/faulty32.app"
};
#endif

const program_t programs[] = {{"system/primes.app", primes, sizeof primes}, {"system/plasma.app", plasma, sizeof plasma}, {"system/faulty.app", faulty, sizeof faulty}, {0}};
