#pragma once
#include "gamma.h"

enum { A_NONE, A_INT, A_TEXT, A_BUFFER, A_PACKAGE, A_FIELD, A_METHOD, A_REGION, A_DEVICE, A_MUTEX, A_REF, A_OTHER };
enum { IN_MEMORY, IN_PORTS, IN_PCI, IN_EC, IN_SMBUS, IN_CMOS };

typedef struct aml_node aml_node_t;
typedef struct aml_obj {
    u8 type, flags;
    bool kept;
    u32 len;
    u64 n;
    u8 *data;
    struct aml_obj **items;
    struct aml_obj *a, *b;
    aml_node_t *node;
    u64 base;
    u32 width;
} aml_obj_t;

struct aml_node {
    char name[5];
    aml_node_t *up, *child, *next;
    aml_obj_t *value;
};

bool aml_load(const u8 *code, u32 len, bool wide);
aml_node_t *aml_root(void);
aml_node_t *aml_find(aml_node_t *from, const char *path);
aml_obj_t *aml_call(aml_node_t *from, const char *path, int nargs, const u64 *args);
bool aml_number(aml_node_t *from, const char *path, u64 fallback, u64 *out);
void aml_release(void);
const char *aml_error(void);

bool aml_hardware(int space, u64 at, int bytes, bool write, u64 *value);
