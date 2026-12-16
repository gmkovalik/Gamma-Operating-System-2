#include "aml.h"

#define CHUNK 16384
#define DEPTH_MAX 48
#define STEPS_MAX 2000000
#define LOOP_MS 1500
#define SIZE_MAX_AML (1u << 20)
#define PATH_MAX 32

enum { FLOW_ON, FLOW_BREAK, FLOW_CONTINUE, FLOW_RETURN };
enum { TO_NODE = 1, TO_SLOT, TO_BYTE, TO_NOTHING };
enum { PART_OF_BUFFER, PART_OF_REGION, PART_INDEXED, PART_BANKED };

typedef struct chunk { struct chunk *next; u32 used; u8 data[]; } chunk_t;
typedef struct {
    const u8 *p, *end;
    aml_node_t *scope;
    aml_obj_t *locals[8], *args[7], *result;
    int flow, depth;
} run_t;

static aml_node_t root = {.name = "\\"};
static chunk_t *chunks;
static const char *error;
static int steps;
static bool wide = true, loading;
static int skipped;
static aml_obj_t *trash;

static aml_obj_t *term(run_t *r);
static void block(run_t *r, const u8 *end);

static void *fail(const char *why) { if (!error) error = why; return NULL; }
const char *aml_error(void) { return error; }
aml_node_t *aml_root(void) { return &root; }

static void *room(u32 n) {
    n = (n + 15) & ~15u;
    if (n > SIZE_MAX_AML) return fail("an object is too large");
    if (!chunks || chunks->used + n > CHUNK) {
        chunk_t *c = kmalloc_try(sizeof *c + MAX(n, (u32)CHUNK));
        if (!c) return fail("out of memory");
        c->next = chunks;
        c->used = 0;
        chunks = c;
    }
    void *p = chunks->data + chunks->used;
    chunks->used += n;
    memset(p, 0, n);
    return p;
}

static void drop(aml_obj_t *o) {
    if (!o || !o->kept) return;
    if (o->type == A_PACKAGE) for (u32 i = 0; i < o->len; i++) drop(o->items[i]);
    if (o->type != A_METHOD) kfree(o->data);
    kfree(o->items);
    kfree(o);
}

static void discard(aml_obj_t *o) {
    if (!o || !o->kept) return;
    if (o->type == A_FIELD) { kfree(o); return; }
    o->b = trash;
    trash = o;
}

void aml_release(void) {
    while (trash) { aml_obj_t *o = trash; trash = o->b; drop(o); }
    while (chunks) { chunk_t *c = chunks; chunks = c->next; kfree(c); }
    error = NULL;
}

static aml_obj_t nothing = {.type = A_INT};

static void *get(u32 n, bool kept) {
    void *p = kept ? kmalloc_try(n) : room(n);
    if (!p) return fail("out of memory");
    memset(p, 0, n);
    return p;
}

static aml_obj_t *make(int type, bool kept) {
    aml_obj_t *o = get(sizeof *o, kept);
    if (!o) return &nothing;
    o->type = type;
    o->kept = kept;
    return o;
}

static aml_obj_t *number(u64 v) {
    aml_obj_t *o = make(A_INT, false);
    if (o != &nothing) o->n = wide ? v : (u32)v;
    return o;
}

static aml_obj_t *bytes(int type, const void *from, u32 len, bool kept) {
    aml_obj_t *o = make(type, kept);
    o->data = len < SIZE_MAX_AML ? get(len + 1, kept) : fail("an object is too large");
    if (!o->data) return &nothing;
    if (from) memcpy(o->data, from, len);
    o->len = len;
    return o;
}

static aml_obj_t *copy(const aml_obj_t *o, bool kept, int depth) {
    if (!o) return NULL;
    if (depth > 8) return fail("packages are nested too deeply");
    if (o->type == A_TEXT || o->type == A_BUFFER) return bytes(o->type, o->data, o->len, kept);
    aml_obj_t *c = make(o->type, kept);
    if (c == &nothing) return c;
    bool k = c->kept;
    *c = *o;
    c->kept = k;
    if (o->type != A_PACKAGE) return c;
    c->items = get((o->len + 1) * sizeof *c->items, kept);
    if (!c->items) return &nothing;
    for (u32 i = 0; i < o->len; i++) c->items[i] = copy(o->items[i], kept, depth + 1);
    return c;
}

static u64 as_number(const aml_obj_t *o) {
    u64 v = 0;
    if (!o) return 0;
    if (o->type == A_INT) return o->n;
    if (o->type == A_BUFFER) { memcpy(&v, o->data, MIN(o->len, wide ? 8u : 4u)); return v; }
    if (o->type != A_TEXT) return 0;
    const char *s = (const char *)o->data;
    if (s[0] == '0' && (s[1] == 'x' || s[1] == 'X')) s += 2;
    for (; *s; s++) {
        int c = tolower(*s);
        if (isdigit(c)) v = v << 4 | (u32)(c - '0');
        else if (c >= 'a' && c <= 'f') v = v << 4 | (u32)(c - 'a' + 10);
        else break;
    }
    return v;
}

static aml_obj_t *as_buffer(const aml_obj_t *o) {
    if (o->type == A_BUFFER) return (aml_obj_t *)o;
    if (o->type == A_TEXT) return bytes(A_BUFFER, o->data, o->len + 1, false);
    u64 v = as_number(o);
    return bytes(A_BUFFER, &v, wide ? 8 : 4, false);
}

static aml_obj_t *as_text(const aml_obj_t *o, bool decimal) {
    char s[32];
    if (o->type == A_TEXT) return (aml_obj_t *)o;
    if (o->type == A_INT) {
        snprintf(s, sizeof s, decimal ? "%llu" : wide ? "%016llX" : "%08llX", o->n);
        return bytes(A_TEXT, s, strlen(s), false);
    }
    if (o->type != A_BUFFER) return bytes(A_TEXT, "", 0, false);
    aml_obj_t *t = bytes(A_TEXT, NULL, o->len * 5, false);
    if (t == &nothing) return t;
    u32 k = 0;
    for (u32 i = 0; i < o->len; i++) k += snprintf((char *)t->data + k, 6, decimal ? "%s%u" : "%s0x%02X", i ? "," : "", o->data[i]);
    t->len = k;
    return t;
}

static aml_node_t *child(aml_node_t *n, const char *name) {
    for (aml_node_t *c = n->child; c; c = c->next) if (!memcmp(c->name, name, 4)) return c;
    return NULL;
}

static aml_node_t *add(aml_node_t *up, const char *name) {
    aml_node_t *n = child(up, name);
    if (n) return n;
    n = kmalloc_try(sizeof *n);
    if (!n) return fail("out of memory");
    memset(n, 0, sizeof *n);
    memcpy(n->name, name, 4);
    n->up = up;
    aml_node_t **at = &up->child;
    while (*at) at = &(*at)->next;
    *at = n;
    return n;
}

static bool need(run_t *r, int n) { if (r->end - r->p >= n) return true; fail("the code ends too early"); return false; }
static int byte(run_t *r) { return need(r, 1) ? *r->p++ : 0; }

static u64 little(run_t *r, int n) {
    u64 v = 0;
    if (!need(r, n)) return 0;
    memcpy(&v, r->p, n);
    r->p += n;
    return v;
}

static u32 length(run_t *r) {
    int first = byte(r), more = first >> 6;
    u32 len = more ? first & 15 : first & 63;
    for (int i = 0; i < more; i++) len |= (u32)byte(r) << (4 + 8 * i);
    return len;
}

static const u8 *package_end(run_t *r) {
    const u8 *from = r->p;
    u32 len = length(r);
    if (len > (u32)(r->end - from)) { fail("a block is longer than its surroundings"); return r->end; }
    return from + len;
}

typedef struct { bool top; int up, count; char seg[PATH_MAX][4]; } path_t;

static void read_path(run_t *r, path_t *t) {
    memset(t, 0, sizeof *t);
    while (r->p < r->end && (*r->p == '\\' || *r->p == '^')) { if (*r->p++ == '\\') t->top = true; else t->up++; }
    int c = byte(r), n = 1;
    if (!c) return;
    if (c == 0x2E) n = 2;
    else if (c == 0x2F) n = byte(r);
    else r->p--;
    if (n > PATH_MAX || !need(r, n * 4)) { fail("a name is too long"); return; }
    memcpy(t->seg, r->p, n * 4);
    r->p += n * 4;
    t->count = n;
}

static aml_node_t *start_of(run_t *r, const path_t *t) {
    aml_node_t *n = t->top ? &root : r->scope;
    for (int i = 0; i < t->up && n->up; i++) n = n->up;
    return n;
}

static aml_node_t *follow(aml_node_t *n) {
    for (int i = 0; n && n->value && n->value->type == A_REF && n->value->flags == 0xFF && i < 8; i++) n = n->value->node;
    return n;
}

static aml_node_t *look_up(run_t *r, const path_t *t) {
    aml_node_t *n = start_of(r, t);
    if (!t->count) return n;
    if (t->count == 1 && !t->top && !t->up) {
        for (; n; n = n->up) { aml_node_t *c = child(n, t->seg[0]); if (c) return follow(c); }
        return NULL;
    }
    for (int i = 0; n && i < t->count; i++) n = follow(child(n, t->seg[i]));
    return n;
}

static aml_node_t *define(run_t *r) {
    path_t t;
    read_path(r, &t);
    aml_node_t *n = start_of(r, &t);
    for (int i = 0; n && i < t.count; i++) n = add(n, t.seg[i]);
    return n ? n : &root;
}

static void set_value(aml_node_t *n, aml_obj_t *o) { if (n != &root) n->value = o; }

static bool starts_bus(aml_node_t *n) { return child(n, "_HID") || child(n, "_BBN"); }

static u64 pci_place(aml_node_t *n, u64 at) {
    u64 address = 0, bus = 0;
    while (n && n->value && n->value->type != A_DEVICE) n = n->up;
    if (!n || n == &root) return at;
    aml_number(n, "_ADR", 0, &address);
    aml_node_t *up = n->up;
    if (starts_bus(n)) aml_number(n, "_BBN", 0, &bus);
    else if (!up || up == &root || starts_bus(up) || !child(up, "_ADR")) aml_number(up, "_BBN", 0, &bus);
    else {
        u64 bridge = pci_place(up, 0x18);
        aml_hardware(IN_PCI, bridge, 4, false, &bus);
        bus = bus >> 8 & 255;
    }
    return bus << 24 | (address >> 16 & 31) << 19 | (address & 7) << 16 | (at & 0xFFF);
}

static bool unit(aml_obj_t *f, u64 index, int width, bool write, u64 *v);

static bool region_unit(aml_obj_t *region, u64 at, int width, bool write, u64 *v) {
    if (!region || region->type != A_REGION) { fail("a field has no region"); return false; }
    if (at + width > region->n && region->n) { fail("a field reaches past its region"); return false; }
    u64 where = region->base + at;
    if (region->flags == IN_PCI) where = pci_place(region->node, where);
    if (aml_hardware(region->flags, where, width, write, v)) return true;
    fail("the hardware could not be reached");
    return false;
}

static int width_of(const aml_obj_t *f) {
    int kind = f->width & 15;
    if (f->flags == PART_OF_BUFFER) return 1;
    if (kind >= 1 && kind <= 4) return 1 << (kind - 1);
    if (f->flags == PART_OF_REGION && f->a && (f->a->flags == IN_EC || f->a->flags == IN_CMOS)) return 1;
    if (!(f->base % 32) && f->len >= 32) return 4;
    if (!(f->base % 16) && f->len == 16) return 2;
    return 1;
}

static void put_bits(aml_obj_t *f, const u8 *from, u32 have);
static aml_obj_t *get_bits(aml_obj_t *f);

static void put_number(aml_obj_t *f, u64 v) { put_bits(f, (const u8 *)&v, 8); }

static bool unit(aml_obj_t *f, u64 index, int width, bool write, u64 *v) {
    if (f->flags == PART_OF_BUFFER) {
        aml_obj_t *b = f->a;
        if (index + width > b->len) { fail("a field reaches past its buffer"); return false; }
        if (write) memcpy(b->data + index, v, width);
        else { *v = 0; memcpy(v, b->data + index, width); }
        return true;
    }
    if (f->flags == PART_INDEXED) {
        put_number(f->a, index);
        if (write) put_number(f->b, *v);
        else *v = as_number(get_bits(f->b));
        return !error;
    }
    if (f->flags == PART_BANKED) put_number(f->b, f->n);
    return region_unit(f->a, index, width, write, v);
}

static aml_obj_t *get_bits(aml_obj_t *f) {
    int width = width_of(f), bits = width * 8;
    u32 total = (f->len + 7) / 8;
    aml_obj_t *o = bytes(A_BUFFER, NULL, MAX(total, 8u), false);
    if (o == &nothing) return o;
    for (u32 done = 0; done < f->len && !error;) {
        u64 at = f->base + done, v = 0;
        int skip = at % bits, take = MIN((u32)(bits - skip), f->len - done);
        if (!unit(f, at / bits * width, width, false, &v)) break;
        v >>= skip;
        for (int i = 0; i < take; i++) if (v >> i & 1) o->data[(done + i) / 8] |= 1 << ((done + i) % 8);
        done += take;
    }
    o->len = total;
    if (f->len > (wide ? 64u : 32u)) return o;
    u64 v;
    memcpy(&v, o->data, 8);
    return number(v);
}

static void put_bits(aml_obj_t *f, const u8 *from, u32 have) {
    int width = width_of(f), bits = width * 8, rule = f->width >> 5 & 3;
    for (u32 done = 0; done < f->len && !error;) {
        u64 at = f->base + done, v = 0, new = 0, mask;
        int skip = at % bits, take = MIN((u32)(bits - skip), f->len - done);
        for (int i = 0; i < take; i++) { u32 k = done + i; if (k / 8 < have && from[k / 8] >> (k % 8) & 1) new |= 1ull << i; }
        mask = (take == 64 ? ~0ull : (1ull << take) - 1) << skip;
        if (take < bits) {
            if (rule == 1) v = ~0ull;
            else if (rule == 0 && !unit(f, at / bits * width, width, false, &v)) return;
        }
        v = (v & ~mask) | (new << skip & mask);
        if (!unit(f, at / bits * width, width, true, &v)) return;
        done += take;
    }
}

static aml_obj_t *value_of(aml_obj_t *o) {
    if (!o) return &nothing;
    if (o->type == A_FIELD) return get_bits(o);
    return o;
}

static void write_into(aml_obj_t *f, const aml_obj_t *v) {
    if (v->type == A_BUFFER || v->type == A_TEXT) put_bits(f, v->data, v->len);
    else put_number(f, as_number(v));
}

static void store(aml_obj_t *to, aml_obj_t *v) {
    if (!to || to->type != A_REF || to->flags == TO_NOTHING || error) return;
    if (to->flags == TO_BYTE) { to->a->data[to->n] = (u8)as_number(v); return; }
    aml_obj_t **slot = to->flags == TO_NODE ? &to->node->value : to->items;
    aml_obj_t *old = *slot;
    if (old && old->type == A_FIELD) { write_into(old, v); return; }
    if (to->flags == TO_SLOT) { *slot = copy(v, to->kept, 0); discard(old); return; }
    if (old && old->type == A_BUFFER && v->type != A_PACKAGE) {
        aml_obj_t *b = as_buffer(v);
        if (old->len) { memset(old->data, 0, old->len); memcpy(old->data, b->data, MIN(b->len, old->len)); return; }
        v = b;
    }
    else if (old && old->type == A_INT && v->type != A_PACKAGE) {
        old->n = wide ? as_number(v) : (u32)as_number(v);
        return;
    }
    else if (old && old->type == A_TEXT && v->type != A_PACKAGE) v = as_text(v, false);
    *slot = copy(v, true, 0);
    discard(old);
}

static aml_obj_t *ref(int flags) { aml_obj_t *o = make(A_REF, false); o->flags = flags; return o; }

static aml_obj_t *ref_slot(aml_obj_t **slot, bool kept) {
    aml_obj_t *o = ref(TO_SLOT);
    if (o == &nothing) return o;
    o->items = slot;
    o->kept = kept;
    return o;
}

static aml_obj_t *through(aml_obj_t *o) {
    if (!o || o->type != A_REF) return o ? value_of(o) : &nothing;
    if (o->flags == TO_NODE) return value_of(o->node->value);
    if (o->flags == TO_SLOT) return value_of(*o->items);
    if (o->flags == TO_BYTE) return number(o->a->data[o->n]);
    return &nothing;
}

static aml_obj_t *index_of(run_t *r) {
    aml_obj_t *o = through(term(r));
    u64 i = as_number(term(r));
    if (error) return &nothing;
    if (i >= o->len || (o->type != A_PACKAGE && o->type != A_BUFFER && o->type != A_TEXT)) { fail("an index is out of range"); return &nothing; }
    if (o->type == A_PACKAGE) return ref_slot(&o->items[i], o->kept);
    aml_obj_t *t = ref(TO_BYTE);
    if (t == &nothing) return t;
    t->a = o;
    t->n = i;
    return t;
}

static aml_obj_t *target(run_t *r) {
    if (!need(r, 1)) return &nothing;
    int c = *r->p;
    if (c >= 0x60 && c <= 0x67) { r->p++; return ref_slot(&r->locals[c - 0x60], false); }
    if (c >= 0x68 && c <= 0x6E) {
        r->p++;
        aml_obj_t *a = r->args[c - 0x68];
        return a && a->type == A_REF ? a : ref_slot(&r->args[c - 0x68], false);
    }
    if (c == 0) { r->p++; return ref(TO_NOTHING); }
    if (c == 0x88) {
        r->p++;
        aml_obj_t *o = index_of(r);
        store(target(r), o);
        return o;
    }
    if (c == 0x83 || c == 0x71) { r->p++; return c == 0x71 ? target(r) : term(r); }
    if (c == 0x5B && need(r, 2) && r->p[1] == 0x31) { r->p += 2; return ref(TO_NOTHING); }
    path_t t;
    read_path(r, &t);
    aml_node_t *n = error ? NULL : look_up(r, &t);
    if (!n) { fail("a name was not found"); return &nothing; }
    aml_obj_t *o = ref(TO_NODE);
    if (o != &nothing) o->node = n;
    return o;
}

static aml_obj_t *invoke(aml_node_t *n, aml_obj_t **args, int nargs, int depth) {
    aml_obj_t *m = n->value;
    if (depth > DEPTH_MAX) { fail("methods call each other too deeply"); return &nothing; }
    run_t r = {.p = m->data, .end = m->data + m->len, .scope = n, .depth = depth};
    for (int i = 0; i < nargs && i < 7; i++) r.args[i] = args[i];
    block(&r, r.end);
    while (n->child) {
        aml_node_t *c = n->child;
        n->child = c->next;
        discard(c->value);
        kfree(c);
    }
    return r.result ? r.result : &nothing;
}

static aml_obj_t *os_interface(const aml_obj_t *asked) {
    static const char *const known[] = {"Windows 2000", "Windows 2001", "Windows 2001 SP1", "Windows 2001 SP2", "Windows 2001.1", "Windows 2006", "Windows 2006.1", "Windows 2006 SP1", "Windows 2009", "Windows 2012", "Windows 2013", "Windows 2015", "Windows 2020"};
    for (int i = 0; asked->type == A_TEXT && i < (int)(sizeof known / sizeof known[0]); i++) if (!strcmp(known[i], (char *)asked->data)) return number(~0ull);
    return number(0);
}

static aml_obj_t *named(run_t *r) {
    path_t t;
    read_path(r, &t);
    if (error) return &nothing;
    if (t.count == 1 && !memcmp(t.seg[0], "_OSI", 4)) return os_interface(through(term(r)));
    aml_node_t *n = look_up(r, &t);
    if (!n) { fail("a name was not found"); return &nothing; }
    if (!n->value) return &nothing;
    if (n->value->type != A_METHOD) {
        if (n->value->type != A_DEVICE) return value_of(n->value);
        aml_obj_t *o = ref(TO_NODE);
        if (o != &nothing) o->node = n;
        return o;
    }
    aml_obj_t *args[7] = {0};
    int count = n->value->flags & 7;
    for (int i = 0; i < count && !error; i++) {
        aml_obj_t *a = term(r);
        bool shared = a && (a->type == A_REF || a->type == A_PACKAGE || a->type == A_BUFFER);
        args[i] = shared ? a : copy(a, false, 0);
    }
    return error ? &nothing : invoke(n, args, count, r->depth + 1);
}

static bool same(const aml_obj_t *a, const aml_obj_t *b, int *order) {
    if (a->type == A_INT) { u64 x = a->n, y = as_number(b); *order = x < y ? -1 : x > y; return true; }
    const aml_obj_t *c = a->type == A_TEXT ? as_text(b, false) : as_buffer(b);
    *order = memcmp(a->data, c->data, MIN(a->len, c->len));
    if (!*order) *order = a->len < c->len ? -1 : a->len > c->len;
    return true;
}

static aml_obj_t *math(run_t *r, int op) {
    u64 a = as_number(term(r)), b = as_number(term(r)), v = 0;
    switch (op) {
    case 0x72: v = a + b; break;
    case 0x74: v = a - b; break;
    case 0x77: v = a * b; break;
    case 0x79: v = b < 64 ? a << b : 0; break;
    case 0x7A: v = b < 64 ? a >> b : 0; break;
    case 0x7B: v = a & b; break;
    case 0x7C: v = ~(a & b); break;
    case 0x7D: v = a | b; break;
    case 0x7E: v = ~(a | b); break;
    case 0x7F: v = a ^ b; break;
    case 0x85: if (!b) { fail("a division by zero"); return &nothing; } v = a % b; break;
    }
    aml_obj_t *o = number(v);
    store(target(r), o);
    return o;
}

static aml_obj_t *divide(run_t *r) {
    u64 a = as_number(term(r)), b = as_number(term(r));
    if (!b) { fail("a division by zero"); return &nothing; }
    store(target(r), number(a % b));
    aml_obj_t *o = number(a / b);
    store(target(r), o);
    return o;
}

static aml_obj_t *join(run_t *r, bool resources) {
    aml_obj_t *a = through(term(r)), *b = through(term(r));
    if (error) return &nothing;
    bool text = a->type == A_TEXT && !resources;
    if (text) b = as_text(b, false);
    else { a = as_buffer(a); b = as_buffer(b); }
    u32 la = resources && a->len >= 2 ? a->len - 2 : a->len;
    aml_obj_t *o = bytes(text ? A_TEXT : A_BUFFER, NULL, la + b->len, false);
    if (o != &nothing) { memcpy(o->data, a->data, la); memcpy(o->data + la, b->data, b->len); }
    store(target(r), o);
    return o;
}

static aml_obj_t *middle(run_t *r) {
    aml_obj_t *o = through(term(r));
    u64 at = as_number(term(r)), n = as_number(term(r));
    if (error) return &nothing;
    if (o->type != A_TEXT) o = as_buffer(o);
    if (at > o->len) at = o->len;
    o = bytes(o->type, o->data + at, (u32)MIN(n, o->len - at), false);
    store(target(r), o);
    return o;
}

static aml_obj_t *convert(run_t *r, int op) {
    aml_obj_t *o = through(term(r));
    if (error) return &nothing;
    if (op == 0x96) o = as_buffer(o);
    else if (op == 0x97) o = as_text(o, true);
    else if (op == 0x98) o = as_text(o, false);
    else if (op == 0x99) o = number(as_number(o));
    else {
        u64 n = as_number(term(r));
        o = as_buffer(o);
        u32 len = 0;
        while (len < o->len && len < n && o->data[len]) len++;
        o = bytes(A_TEXT, o->data, len, false);
    }
    store(target(r), o);
    return o;
}

static aml_obj_t *match(run_t *r) {
    aml_obj_t *o = through(term(r));
    int how1 = byte(r);
    u64 a = as_number(term(r));
    int how2 = byte(r);
    u64 b = as_number(term(r)), from = as_number(term(r));
    if (error || o->type != A_PACKAGE) return number(~0ull);
    for (u64 i = from; i < o->len; i++) {
        u64 v = as_number(through(o->items[i]));
        bool ok = true;
        for (int k = 0; k < 2; k++) {
            int how = k ? how2 : how1;
            u64 w = k ? b : a;
            ok = ok && (how == 0 || (how == 1 && v == w) || (how == 2 && v <= w) || (how == 3 && v < w) || (how == 4 && v >= w) || (how == 5 && v > w));
        }
        if (ok) return number(i);
    }
    return number(~0ull);
}

static aml_obj_t *package(run_t *r, bool variable) {
    const u8 *end = package_end(r);
    u64 count = variable ? as_number(term(r)) : (u64)byte(r);
    aml_obj_t *o = make(A_PACKAGE, false);
    if (error || count > 4096 || o == &nothing) { fail("a package is too large"); return &nothing; }
    o->items = room((u32)(count + 1) * sizeof *o->items);
    if (!o->items) return &nothing;
    o->len = (u32)count;
    for (u32 i = 0; i < count && r->p < end && !error; i++) {
        int c = *r->p;
        bool name = c == '\\' || c == '^' || c == '_' || c == 0x2E || c == 0x2F || (c >= 'A' && c <= 'Z');
        if (!name) { o->items[i] = copy(term(r), false, 0); continue; }
        path_t t;
        read_path(r, &t);
        aml_node_t *n = look_up(r, &t);
        o->items[i] = n ? ref(TO_NODE) : number(0);
        if (n && o->items[i] != &nothing) o->items[i]->node = n;
    }
    r->p = end;
    return o;
}

static aml_obj_t *buffer(run_t *r) {
    const u8 *end = package_end(r);
    u64 size = as_number(term(r));
    u32 have = end > r->p ? (u32)(end - r->p) : 0;
    if (error || size > SIZE_MAX_AML / 2) { fail("a buffer is too large"); return &nothing; }
    aml_obj_t *o = bytes(A_BUFFER, NULL, MAX((u32)size, have), false);
    if (o != &nothing) memcpy(o->data, r->p, have);
    r->p = end;
    return o;
}

static void make_part(run_t *r, int op) {
    aml_obj_t *b = through(term(r));
    u64 at = as_number(term(r)), len = op == 0x13 ? as_number(term(r)) : op == 0x8D ? 1 : op == 0x8C ? 8 : op == 0x8B ? 16 : op == 0x8A ? 32 : 64;
    aml_node_t *n = define(r);
    if (error) return;
    if (b->type != A_BUFFER) { fail("a buffer field is not in a buffer"); return; }
    aml_obj_t *f = make(A_FIELD, true);
    f->flags = PART_OF_BUFFER;
    f->a = b;
    f->base = op == 0x13 || op == 0x8D ? at : at * 8;
    f->len = (u32)len;
    set_value(n, f);
}

static void make_fields(run_t *r, int op) {
    const u8 *end = package_end(r);
    path_t t;
    read_path(r, &t);
    aml_node_t *a = look_up(r, &t), *b = NULL;
    u64 bank = 0;
    if (op != 0x81) { read_path(r, &t); b = look_up(r, &t); }
    if (op == 0x87) bank = as_number(term(r));
    int flags = byte(r);
    u64 at = 0;
    bool usable = a && a->value && (op == 0x81 || (b && b->value));
    while (r->p < end && !error) {
        int c = *r->p;
        if (c == 0) { r->p++; at += length(r); continue; }
        if (c == 1) { r->p++; flags = (flags & 0xF0) | (byte(r) & 15); byte(r); continue; }
        if (c == 3) { r->p++; flags = (flags & 0xF0) | (byte(r) & 15); byte(r); byte(r); continue; }
        if (c == 2) { r->p++; if (r->p < end && *r->p == 0x11) { r->p++; r->p = package_end(r); } else read_path(r, &t); continue; }
        if (!need(r, 5)) break;
        char name[5] = {0};
        memcpy(name, r->p, 4);
        r->p += 4;
        u32 len = length(r);
        aml_node_t *n = add(r->scope, name);
        if (usable && n && len) {
            aml_obj_t *f = make(A_FIELD, true);
            f->flags = op == 0x81 ? PART_OF_REGION : op == 0x86 ? PART_INDEXED : PART_BANKED;
            f->a = a->value;
            f->b = b ? b->value : NULL;
            f->n = bank;
            f->base = at;
            f->len = len;
            f->width = flags;
            set_value(n, f);
        }
        at += len;
    }
    r->p = end;
}

static void make_region(run_t *r) {
    aml_node_t *n = define(r);
    int space = byte(r);
    u64 at = as_number(term(r)), len = as_number(term(r));
    if (error) return;
    aml_obj_t *o = make(A_REGION, true);
    o->flags = space;
    o->base = at;
    o->n = len;
    o->node = n->up;
    set_value(n, o);
}

static void make_method(run_t *r) {
    const u8 *end = package_end(r);
    aml_node_t *n = define(r);
    int flags = byte(r);
    if (error) return;
    aml_obj_t *m = make(A_METHOD, true);
    m->flags = flags;
    m->data = (u8 *)r->p;
    m->len = (u32)(end - r->p);
    set_value(n, m);
    r->p = end;
}

static void forgive(void) {
    if (!loading || !error) return;
    skipped++;
    error = NULL;
}

static void make_scope(run_t *r, int skip, bool device) {
    const u8 *end = package_end(r);
    aml_node_t *n, *old = r->scope;
    if (device) n = define(r);
    else {
        path_t t;
        read_path(r, &t);
        n = look_up(r, &t);
        if (!n) { r->p = end; return; }
    }
    r->p += skip;
    if (device && n != &root && !n->value) n->value = make(A_DEVICE, true);
    r->scope = n;
    if (!error) block(r, end);
    forgive();
    r->scope = old;
    r->p = end;
}

static void branch(run_t *r) {
    const u8 *end = package_end(r);
    bool yes = as_number(term(r));
    if (yes && !error) block(r, end);
    if (!r->depth) forgive();
    r->p = end;
    if (r->p >= r->end || *r->p != 0xA1) return;
    r->p++;
    end = package_end(r);
    if (!yes && !error && r->flow == FLOW_ON) block(r, end);
    r->p = end;
}

static void loop(run_t *r) {
    const u8 *end = package_end(r), *from = r->p;
    u64 last = now_ms() + LOOP_MS;
    while (!error) {
        if (now_ms() > last) { fail("a loop does not end"); break; }
        r->p = from;
        if (!as_number(term(r)) || error) break;
        block(r, end);
        if (r->flow == FLOW_RETURN) break;
        bool stop = r->flow == FLOW_BREAK;
        r->flow = FLOW_ON;
        if (stop) break;
    }
    r->p = end;
}

static void alias(run_t *r) {
    path_t t;
    read_path(r, &t);
    aml_node_t *from = look_up(r, &t), *n = define(r);
    if (!from || error) return;
    aml_obj_t *o = make(A_REF, true);
    o->flags = 0xFF;
    o->node = from;
    set_value(n, o);
}

static aml_obj_t *kind_of(const aml_obj_t *o) {
    static const u8 codes[] = {0, 1, 2, 3, 4, 5, 14, 8, 10, 6, 9, 0, 0};
    return number(codes[o->type]);
}

static aml_obj_t *compare(run_t *r, int op) {
    int order = 0;
    aml_obj_t *a = through(term(r)), *b = through(term(r));
    if (error) return &nothing;
    same(a, b, &order);
    return number(op == 0x93 ? order ? 0 : ~0ull : op == 0x94 ? order > 0 ? ~0ull : 0 : order < 0 ? ~0ull : 0);
}

static aml_obj_t *step_by(run_t *r, int by) {
    aml_obj_t *t = target(r), *o = number(as_number(through(t)) + by);
    store(t, o);
    return o;
}

static aml_obj_t *bit_number(run_t *r, bool left) {
    u64 v = as_number(term(r));
    int n = 0;
    for (int i = 0; i < 64; i++) if (v >> i & 1) { n = i + 1; if (!left) break; }
    aml_obj_t *o = number(n);
    store(target(r), o);
    return o;
}

static aml_obj_t *decimal(run_t *r, bool to) {
    u64 v = as_number(term(r)), out = 0, place = 1;
    for (int i = 0; i < 16; i++) {
        if (to) { out |= v % 10 << (4 * i); v /= 10; }
        else { out += (v & 15) * place; v >>= 4; place *= 10; }
    }
    aml_obj_t *o = number(out);
    store(target(r), o);
    return o;
}

static aml_obj_t *extended(run_t *r) {
    int op = byte(r);
    switch (op) {
    case 0x01: { aml_node_t *n = define(r); byte(r); set_value(n, make(A_MUTEX, true)); return NULL; }
    case 0x02: set_value(define(r), make(A_OTHER, true)); return NULL;
    case 0x12: {
        path_t t;
        aml_node_t *n = NULL;
        bool found = true;
        if (need(r, 1) && *r->p >= 0x60 && *r->p <= 0x6E) target(r);
        else { read_path(r, &t); n = look_up(r, &t); found = n || (t.count == 1 && !memcmp(t.seg[0], "_OSI", 4)); }
        aml_obj_t *to = target(r);
        if (n) { aml_obj_t *o = ref(TO_NODE); if (o != &nothing) o->node = n; store(to, o); }
        return number(found ? ~0ull : 0);
    }
    case 0x13: make_part(r, op); return NULL;
    case 0x1F: for (int i = 0; i < 6; i++) term(r); return number(0);
    case 0x20: { path_t t; read_path(r, &t); target(r); return number(0); }
    case 0x21: case 0x22: sleep_ms((u32)MIN(op == 0x21 ? 1 : as_number(term(r)), 2000)); if (op == 0x21) term(r); return NULL;
    case 0x23: target(r); little(r, 2); return number(0);
    case 0x25: target(r); term(r); return number(0);
    case 0x24: case 0x26: case 0x27: case 0x2A: target(r); return NULL;
    case 0x28: return decimal(r, false);
    case 0x29: return decimal(r, true);
    case 0x30: return number(2);
    case 0x31: return &nothing;
    case 0x32: byte(r); little(r, 4); term(r); return NULL;
    case 0x33: return number(now_ms() * 10000);
    case 0x80: make_region(r); return NULL;
    case 0x81: case 0x86: case 0x87: make_fields(r, op); return NULL;
    case 0x82: case 0x85: make_scope(r, 0, true); return NULL;
    case 0x83: make_scope(r, 6, true); return NULL;
    case 0x84: make_scope(r, 3, true); return NULL;
    }
    fail("an instruction is not known");
    return &nothing;
}

static aml_obj_t *operation(run_t *r, int op) {
    switch (op) {
    case 0x00: return number(0);
    case 0x01: return number(1);
    case 0xFF: return number(~0ull);
    case 0x0A: return number(byte(r));
    case 0x0B: return number(little(r, 2));
    case 0x0C: return number(little(r, 4));
    case 0x0E: return number(little(r, 8));
    case 0x0D: {
        const u8 *s = r->p;
        while (r->p < r->end && *r->p) r->p++;
        aml_obj_t *o = bytes(A_TEXT, s, (u32)(r->p - s), false);
        byte(r);
        return o;
    }
    case 0x06: alias(r); return NULL;
    case 0x08: { aml_node_t *n = define(r); aml_obj_t *v = term(r); if (!error) set_value(n, copy(v ? v : &nothing, true, 0)); return NULL; }
    case 0x10: make_scope(r, 0, false); return NULL;
    case 0x11: return buffer(r);
    case 0x12: case 0x13: return package(r, op == 0x13);
    case 0x14: make_method(r); return NULL;
    case 0x15: { path_t t; read_path(r, &t); byte(r); byte(r); return NULL; }
    case 0x70: case 0x9D: { aml_obj_t *v = term(r); if (v && v->type != A_REF) v = value_of(v); store(target(r), v ? v : &nothing); return v; }
    case 0x71: return target(r);
    case 0x73: return join(r, false);
    case 0x84: return join(r, true);
    case 0x75: return step_by(r, 1);
    case 0x76: return step_by(r, -1);
    case 0x78: return divide(r);
    case 0x80: { aml_obj_t *o = number(~as_number(term(r))); store(target(r), o); return o; }
    case 0x81: case 0x82: return bit_number(r, op == 0x81);
    case 0x83: {
        aml_obj_t *o = term(r);
        if (!o || o->type != A_TEXT) return through(o);
        aml_node_t *n = aml_find(r->scope, (char *)o->data);
        return n ? value_of(n->value) : &nothing;
    }
    case 0x86: target(r); term(r); return NULL;
    case 0x87: return number(through(target(r))->len);
    case 0x88: { aml_obj_t *o = index_of(r); store(target(r), o); return o; }
    case 0x89: return match(r);
    case 0x8A: case 0x8B: case 0x8C: case 0x8D: case 0x8F: make_part(r, op); return NULL;
    case 0x8E: { aml_obj_t *t = target(r); return kind_of(t->flags == TO_NODE && t->node->value ? t->node->value : through(t)); }
    case 0x90: { u64 a = as_number(term(r)), b = as_number(term(r)); return number(a && b ? ~0ull : 0); }
    case 0x91: { u64 a = as_number(term(r)), b = as_number(term(r)); return number(a || b ? ~0ull : 0); }
    case 0x92: return number(as_number(term(r)) ? 0 : ~0ull);
    case 0x93: case 0x94: case 0x95: return compare(r, op);
    case 0x96: case 0x97: case 0x98: case 0x99: case 0x9C: return convert(r, op);
    case 0x9E: return middle(r);
    case 0x9F: r->flow = FLOW_CONTINUE; return NULL;
    case 0xA0: branch(r); return NULL;
    case 0xA1: r->p = package_end(r); return NULL;
    case 0xA2: loop(r); return NULL;
    case 0xA3: case 0xCC: return NULL;
    case 0xA4: { aml_obj_t *v = term(r); r->result = v && v->type != A_REF ? copy(v, false, 0) : v; r->flow = FLOW_RETURN; return NULL; }
    case 0xA5: r->flow = FLOW_BREAK; return NULL;
    case 0x5B: return extended(r);
    }
    if (op >= 0x72 && op <= 0x85) return math(r, op);
    if (op >= 0x60 && op <= 0x67) return r->locals[op - 0x60] ? r->locals[op - 0x60] : &nothing;
    if (op >= 0x68 && op <= 0x6E) return r->args[op - 0x68] ? r->args[op - 0x68] : &nothing;
    if (op == '\\' || op == '^' || op == '_' || op == 0x2E || op == 0x2F || (op >= 'A' && op <= 'Z')) { r->p--; return named(r); }
    fail("an instruction is not known");
    return &nothing;
}

static aml_obj_t *term(run_t *r) {
    static int nesting;
    if (error) return &nothing;
    if (++steps > STEPS_MAX) { fail("the code runs too long"); return &nothing; }
    if (nesting > 400) { fail("the code is nested too deeply"); return &nothing; }
    nesting++;
    aml_obj_t *o = operation(r, byte(r));
    nesting--;
    return error ? &nothing : o;
}

static void block(run_t *r, const u8 *end) {
    const u8 *old = r->end;
    r->end = end;
    while (r->p < end && r->flow == FLOW_ON && !error) term(r);
    r->end = old;
}

bool aml_load(const u8 *code, u32 len, bool is_wide) {
    static const char *const scopes[] = {"_SB_", "_GPE", "_PR_", "_SI_", "_TZ_"};
    for (int i = 0; i < 5; i++) {
        aml_node_t *n = add(&root, scopes[i]);
        if (n && !n->value) n->value = make(A_OTHER, true);
    }
    aml_node_t *lock = add(&root, "_GL_"), *os = add(&root, "_OS_"), *rev = add(&root, "_REV");
    if (!lock || !os || !rev) return false;
    if (!lock->value) lock->value = make(A_MUTEX, true);
    if (!os->value) os->value = bytes(A_TEXT, "Microsoft Windows NT", 20, true);
    if (!rev->value) { rev->value = make(A_INT, true); rev->value->n = 2; }
    wide = is_wide;
    steps = 0;
    error = NULL;
    skipped = 0;
    loading = true;
    run_t r = {.p = code, .end = code + len, .scope = &root};
    block(&r, r.end);
    loading = false;
    if (error) klog("acpi: the rest of a table was skipped: %s", error);
    else if (skipped) klog("acpi: %d parts of a table were skipped", skipped);
    bool ok = !error;
    error = NULL;
    return ok;
}

aml_node_t *aml_find(aml_node_t *from, const char *path) {
    aml_node_t *n = from ? from : &root;
    if (*path == '\\') { n = &root; path++; }
    while (n && *path) {
        char name[4] = {'_', '_', '_', '_'};
        for (int i = 0; i < 4 && *path && *path != '.'; i++) name[i] = *path++;
        if (*path == '.') path++;
        n = follow(child(n, name));
    }
    return n;
}

aml_obj_t *aml_call(aml_node_t *from, const char *path, int nargs, const u64 *args) {
    aml_node_t *n = aml_find(from, path);
    aml_obj_t *a[7] = {0};
    if (!n || !n->value) return NULL;
    error = NULL;
    steps = 0;
    for (int i = 0; i < nargs && i < 7; i++) a[i] = number(args[i]);
    aml_obj_t *o = n->value->type == A_METHOD ? invoke(n, a, nargs, 0) : value_of(n->value);
    if (!error) return o;
    return NULL;
}

bool aml_number(aml_node_t *from, const char *path, u64 fallback, u64 *out) {
    const char *old_error = error;
    int old_steps = steps;
    aml_node_t *n = aml_find(from, path);
    *out = fallback;
    if (!n || !n->value || old_error) return false;
    aml_obj_t *o = n->value->type == A_METHOD ? invoke(n, NULL, 0, 0) : value_of(n->value);
    bool ok = !error && (o->type == A_INT || o->type == A_BUFFER);
    if (ok) *out = as_number(o);
    error = NULL;
    steps = old_steps;
    return ok;
}
