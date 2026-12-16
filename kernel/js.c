#include "jsint.h"

#if defined(__aarch64__)
__asm__(
    ".text\n"
    ".globl js_setjmp\n"
    "js_setjmp:\n"
    "  stp x19, x20, [x0]\n  stp x21, x22, [x0, #16]\n  stp x23, x24, [x0, #32]\n  stp x25, x26, [x0, #48]\n"
    "  stp x27, x28, [x0, #64]\n  stp x29, x30, [x0, #80]\n  mov x9, sp\n  str x9, [x0, #96]\n"
    "  stp d8, d9, [x0, #104]\n  stp d10, d11, [x0, #120]\n  stp d12, d13, [x0, #136]\n  stp d14, d15, [x0, #152]\n"
    "  mov w0, #0\n  ret\n"
    ".globl js_longjmp\n"
    "js_longjmp:\n"
    "  ldp x19, x20, [x0]\n  ldp x21, x22, [x0, #16]\n  ldp x23, x24, [x0, #32]\n  ldp x25, x26, [x0, #48]\n"
    "  ldp x27, x28, [x0, #64]\n  ldp x29, x30, [x0, #80]\n  ldr x9, [x0, #96]\n  mov sp, x9\n"
    "  ldp d8, d9, [x0, #104]\n  ldp d10, d11, [x0, #120]\n  ldp d12, d13, [x0, #136]\n  ldp d14, d15, [x0, #152]\n"
    "  cmp w1, #0\n  csinc w0, w1, wzr, ne\n  ret\n"
    ".globl js_ctx_switch\n"
    "js_ctx_switch:\n"
    "  sub sp, sp, #160\n"
    "  stp x19, x20, [sp]\n  stp x21, x22, [sp, #16]\n  stp x23, x24, [sp, #32]\n  stp x25, x26, [sp, #48]\n"
    "  stp x27, x28, [sp, #64]\n  stp x29, x30, [sp, #80]\n"
    "  stp d8, d9, [sp, #96]\n  stp d10, d11, [sp, #112]\n  stp d12, d13, [sp, #128]\n  stp d14, d15, [sp, #144]\n"
    "  mov x9, sp\n  str x9, [x0]\n  mov sp, x1\n"
    "  ldp x19, x20, [sp]\n  ldp x21, x22, [sp, #16]\n  ldp x23, x24, [sp, #32]\n  ldp x25, x26, [sp, #48]\n"
    "  ldp x27, x28, [sp, #64]\n  ldp x29, x30, [sp, #80]\n"
    "  ldp d8, d9, [sp, #96]\n  ldp d10, d11, [sp, #112]\n  ldp d12, d13, [sp, #128]\n  ldp d14, d15, [sp, #144]\n"
    "  add sp, sp, #160\n  ret\n");
#elif defined(__x86_64__)
__asm__(
    ".text\n"
    ".globl js_setjmp\n"
    "js_setjmp:\n"
    "  mov %rbx, 0(%rcx)\n  mov %rbp, 8(%rcx)\n  mov %rdi, 16(%rcx)\n  mov %rsi, 24(%rcx)\n"
    "  mov %r12, 32(%rcx)\n  mov %r13, 40(%rcx)\n  mov %r14, 48(%rcx)\n  mov %r15, 56(%rcx)\n"
    "  lea 8(%rsp), %rdx\n  mov %rdx, 64(%rcx)\n  mov (%rsp), %rdx\n  mov %rdx, 72(%rcx)\n"
    "  movdqu %xmm6, 80(%rcx)\n  movdqu %xmm7, 96(%rcx)\n  movdqu %xmm8, 112(%rcx)\n  movdqu %xmm9, 128(%rcx)\n"
    "  movdqu %xmm10, 144(%rcx)\n  movdqu %xmm11, 160(%rcx)\n  movdqu %xmm12, 176(%rcx)\n  movdqu %xmm13, 192(%rcx)\n"
    "  movdqu %xmm14, 208(%rcx)\n  movdqu %xmm15, 224(%rcx)\n"
    "  xor %eax, %eax\n  ret\n"
    ".globl js_longjmp\n"
    "js_longjmp:\n"
    "  mov %edx, %eax\n  test %eax, %eax\n  jnz 1f\n  inc %eax\n1:\n"
    "  mov 0(%rcx), %rbx\n  mov 8(%rcx), %rbp\n  mov 16(%rcx), %rdi\n  mov 24(%rcx), %rsi\n"
    "  mov 32(%rcx), %r12\n  mov 40(%rcx), %r13\n  mov 48(%rcx), %r14\n  mov 56(%rcx), %r15\n"
    "  movdqu 80(%rcx), %xmm6\n  movdqu 96(%rcx), %xmm7\n  movdqu 112(%rcx), %xmm8\n  movdqu 128(%rcx), %xmm9\n"
    "  movdqu 144(%rcx), %xmm10\n  movdqu 160(%rcx), %xmm11\n  movdqu 176(%rcx), %xmm12\n  movdqu 192(%rcx), %xmm13\n"
    "  movdqu 208(%rcx), %xmm14\n  movdqu 224(%rcx), %xmm15\n"
    "  mov 64(%rcx), %rsp\n  jmp *72(%rcx)\n"
    ".globl js_ctx_switch\n"
    "js_ctx_switch:\n"
    "  push %rbp\n  push %rbx\n  push %rdi\n  push %rsi\n  push %r12\n  push %r13\n  push %r14\n  push %r15\n"
    "  sub $168, %rsp\n"
    "  movdqu %xmm6, 0(%rsp)\n  movdqu %xmm7, 16(%rsp)\n  movdqu %xmm8, 32(%rsp)\n  movdqu %xmm9, 48(%rsp)\n"
    "  movdqu %xmm10, 64(%rsp)\n  movdqu %xmm11, 80(%rsp)\n  movdqu %xmm12, 96(%rsp)\n  movdqu %xmm13, 112(%rsp)\n"
    "  movdqu %xmm14, 128(%rsp)\n  movdqu %xmm15, 144(%rsp)\n"
    "  mov %rsp, (%rcx)\n  mov %rdx, %rsp\n"
    "  movdqu 0(%rsp), %xmm6\n  movdqu 16(%rsp), %xmm7\n  movdqu 32(%rsp), %xmm8\n  movdqu 48(%rsp), %xmm9\n"
    "  movdqu 64(%rsp), %xmm10\n  movdqu 80(%rsp), %xmm11\n  movdqu 96(%rsp), %xmm12\n  movdqu 112(%rsp), %xmm13\n"
    "  movdqu 128(%rsp), %xmm14\n  movdqu 144(%rsp), %xmm15\n"
    "  add $168, %rsp\n"
    "  pop %r15\n  pop %r14\n  pop %r13\n  pop %r12\n  pop %rsi\n  pop %rdi\n  pop %rbx\n  pop %rbp\n"
    "  ret\n");
#else
__asm__(
    ".text\n"
    ".globl js_setjmp\n"
    "js_setjmp:\n"
    "  mov 4(%esp), %eax\n"
    "  mov %ebx, 0(%eax)\n  mov %esi, 4(%eax)\n  mov %edi, 8(%eax)\n  mov %ebp, 12(%eax)\n"
    "  lea 4(%esp), %ecx\n  mov %ecx, 16(%eax)\n  mov (%esp), %ecx\n  mov %ecx, 20(%eax)\n"
    "  xor %eax, %eax\n  ret\n"
    ".globl js_longjmp\n"
    "js_longjmp:\n"
    "  mov 4(%esp), %edx\n  mov 8(%esp), %eax\n  test %eax, %eax\n  jnz 1f\n  inc %eax\n1:\n"
    "  mov 0(%edx), %ebx\n  mov 4(%edx), %esi\n  mov 8(%edx), %edi\n  mov 12(%edx), %ebp\n"
    "  mov 16(%edx), %esp\n  jmp *20(%edx)\n"
    ".globl js_ctx_switch\n"
    "js_ctx_switch:\n"
    "  mov 4(%esp), %eax\n  mov 8(%esp), %edx\n"
    "  push %ebp\n  push %ebx\n  push %esi\n  push %edi\n"
    "  mov %esp, (%eax)\n  mov %edx, %esp\n"
    "  pop %edi\n  pop %esi\n  pop %ebx\n  pop %ebp\n"
    "  ret\n");
#endif
void js_ctx_switch(void **save, void *to);

#define CHUNK (64 * 1024)
#define REGION_CHUNKS 16
#define CHUNK_MAGIC 0x4A53434Bu
typedef struct { u32 size; u16 flags; u16 cls; } slot_t;
typedef struct { u32 magic, slot, nslots, pad; js *J; } chunk_t;
#define CHUNK_HDR 64
typedef struct large { struct large *next, *prev; usize size; js *J; slot_t s; } large_t;
#define F_USED 1
#define F_GC 2

void *js_sysgrow(js *J, void *p, usize n) {
    void *q = !memory_spare(n) ? NULL : p ? jrealloc(p, n) : jmalloc(n);
    if (!q) js_throwf(J, E_RANGE, "out of memory");
    return q;
}

static u8 *new_chunk(js *J) {
    if (J->nchunks == J->cchunks) { J->chunks = js_sysgrow(J, J->chunks, (J->cchunks * 2 + 16) * sizeof(u8 *)); J->cchunks = J->cchunks * 2 + 16; }
    if (!J->carve_left) {
        if (J->nregions == J->cregions) { J->regions = js_sysgrow(J, J->regions, (J->cregions * 2 + 8) * sizeof(void *)); J->cregions = J->cregions * 2 + 8; }
        u8 *raw = js_sysgrow(J, NULL, CHUNK * (REGION_CHUNKS + 1));
        J->regions[J->nregions++] = raw;
        J->carve = (u8 *)(((uptr)raw + CHUNK - 1) & ~(uptr)(CHUNK - 1));
        J->carve_left = REGION_CHUNKS;
    }
    u8 *c = J->carve;
    J->carve += CHUNK;
    J->carve_left--;

    int i = J->nchunks;
    while (i > 0 && J->chunks[i - 1] > c) { J->chunks[i] = J->chunks[i - 1]; i--; }
    J->chunks[i] = c;
    J->nchunks++;
    return c;
}

static void gc_maybe(js *J);

static void *pool_alloc(js *J, usize n, u16 flags) {
    void *r;
    if (n > 1024) {
        large_t *l = js_sysgrow(J, NULL, sizeof(large_t) + n);
        l->size = n;
        l->J = J;
        l->prev = NULL;
        l->next = J->large;
        if (J->large) J->large->prev = l;
        J->large = l;
        l->s.size = (u32)n;
        l->s.flags = flags;
        l->s.cls = 0xFFFF;
        r = l + 1;
    } else {
        int cls = (int)((n + 15) / 16) - 1;
        if (cls < 0) cls = 0;
        if (!J->freel[cls]) {
            u8 *c = new_chunk(J);
            chunk_t *h = (chunk_t *)c;
            u32 slot = (u32)((cls + 1) * 16 + sizeof(slot_t));
            h->magic = CHUNK_MAGIC;
            h->slot = slot;
            h->nslots = (CHUNK - CHUNK_HDR) / slot;
            h->J = J;
            for (int i = (int)h->nslots - 1; i >= 0; i--) {
                slot_t *s = (slot_t *)(c + CHUNK_HDR + i * slot);
                s->flags = 0;
                s->cls = (u16)cls;
                s->size = 0;
                *(void **)(s + 1) = J->freel[cls];
                J->freel[cls] = s + 1;
            }
        }
        r = J->freel[cls];
        J->freel[cls] = *(void **)r;
        slot_t *s = (slot_t *)r - 1;
        s->flags = flags;
        s->size = (u32)n;
        n = (cls + 1) * 16;
    }
    J->in_use += n;
    memset(r, 0, n);
    return r;
}

static void pool_free(void *p) {
    slot_t *s = (slot_t *)p - 1;
    if (s->cls == 0xFFFF) {
        large_t *l = (large_t *)s - 0;
        l = (large_t *)((u8 *)p - sizeof(large_t));
        js *J = l->J;
        J->in_use -= l->size;
        if (l->prev) l->prev->next = l->next; else J->large = l->next;
        if (l->next) l->next->prev = l->prev;
        jfree(l);
        return;
    }
    chunk_t *c = (chunk_t *)((uptr)p & ~(uptr)(CHUNK - 1));
    js *J = c->J;
    J->in_use -= (s->cls + 1) * 16;
    s->flags = 0;
    *(void **)p = J->freel[s->cls];
    J->freel[s->cls] = p;
}

#define BIG_PIECE 65536
#define BYTES_PER_STEP 256
#define TEXT_MOST (512 << 20)
static void big_piece(js *J, usize n) {
    if (n < BIG_PIECE) return;
    J->steps += (u32)(n / BYTES_PER_STEP);
    if (!J->tryp || (n <= J->limit && J->in_use <= J->limit - n && memory_spare(n))) return;
    if (!J->gc_lock) js_gc(J);
    if (n > J->limit || J->in_use > J->limit - n || !memory_spare(n)) js_throwf(J, E_RANGE, "out of memory");
}

void *js_alloc(js *J, usize n) { gc_maybe(J); big_piece(J, n); return pool_alloc(J, n, F_USED); }
void js_dealloc(void *p) { if (p) pool_free(p); }
void *js_realloc(js *J, void *p, usize n) {
    if (!p) return js_alloc(J, n);
    slot_t *s = (slot_t *)p - 1;
    usize have = s->cls == 0xFFFF ? ((large_t *)((u8 *)p - sizeof(large_t)))->size : (usize)(s->cls + 1) * 16;
    if (n <= have) return p;
    void *q = js_alloc(J, n);
    memcpy(q, p, have);
    pool_free(p);
    return q;
}

static gch *gc_new(js *J, int kind, usize n) {
    gc_maybe(J);
    big_piece(J, n);
    gch *h = pool_alloc(J, n, F_USED | F_GC);
    h->kind = (u8)kind;
    h->size = (u32)n;
    h->next = J->heap;
    J->heap = h;
    return h;
}

static u32 hash_bytes(const char *s, int n) {
    u32 h = 2166136261u;
    for (int i = 0; i < n; i++) { h ^= (u8)s[i]; h *= 16777619u; }
    return h ? h : 1;
}

jsstr *js_mkstr(js *J, const char *s, int n) {
    jsstr *r = (jsstr *)gc_new(J, G_STR, sizeof(jsstr) + n + 1);
    if (n) memcpy(r->s, s, n);
    r->s[n] = 0;
    r->len = n;
    bool ascii = true;
    for (int i = 0; i < n; i++) if ((u8)s[i] >= 0x80) { ascii = false; break; }
    r->ascii = ascii;
    r->ulen = ascii ? n : -1;
    return r;
}

static void intern_grow(js *J) {
    int nc = J->capintern ? J->capintern * 2 : 1024;
    jsstr **t = js_sysgrow(J, NULL, nc * sizeof(jsstr *));
    memset(t, 0, nc * sizeof(jsstr *));
    for (int i = 0; i < J->capintern; i++) {
        jsstr *s = J->intern[i];
        if (!s || s == (jsstr *)1) continue;
        u32 h = s->hash & (nc - 1);
        while (t[h]) h = (h + 1) & (nc - 1);
        t[h] = s;
    }
    jfree(J->intern);
    J->intern = t;
    J->capintern = nc;
}
jsstr *js_intern(js *J, const char *s, int n) {
    if ((J->nintern + J->tombstones + 1) * 2 > J->capintern) { intern_grow(J); J->tombstones = 0; }
    u32 h = hash_bytes(s, n), m = J->capintern - 1, i = h & m;
    int tomb = -1;
    for (;;) {
        jsstr *x = J->intern[i];
        if (!x) break;
        if (x == (jsstr *)1) { if (tomb < 0) tomb = (int)i; }
        else if (x->hash == h && x->len == n && !memcmp(x->s, s, n)) return x;
        i = (i + 1) & m;
    }
    jsstr *r = js_mkstr(J, s, n);
    r->hash = h;
    r->interned = 1;

    m = J->capintern - 1;
    i = h & m;
    while (J->intern[i] && J->intern[i] != (jsstr *)1) i = (i + 1) & m;
    if (J->intern[i] == (jsstr *)1) J->tombstones--;
    J->intern[i] = r;
    J->nintern++;
    (void)tomb;
    return r;
}
static void intern_remove(js *J, jsstr *s) {
    u32 m = J->capintern - 1, i = s->hash & m;
    while (J->intern[i]) {
        if (J->intern[i] == s) { J->intern[i] = (jsstr *)1; J->nintern--; J->tombstones++; return; }
        i = (i + 1) & m;
    }
}
jsstr *js_intern_pin(js *J, const char *s, int n) { jsstr *r = js_intern(J, s, n); r->pinned = 1; return r; }
jsstr *js_istr(js *J, const char *s) { return js_intern_pin(J, s, (int)strlen(s)); }

jsstr *js_concat(js *J, jsstr *a, jsstr *b) {
    if (!a->len) return b;
    if (!b->len) return a;
    jsstr *r = (jsstr *)gc_new(J, G_STR, sizeof(jsstr) + a->len + b->len + 1);
    memcpy(r->s, a->s, a->len);
    memcpy(r->s + a->len, b->s, b->len);
    r->len = a->len + b->len;
    r->s[r->len] = 0;
    r->ascii = a->ascii && b->ascii;
    r->ulen = r->ascii ? r->len : -1;
    return r;
}

int js_utf8(u32 cp, char *o) {
    if (cp < 0x80) { o[0] = (char)cp; return 1; }
    if (cp < 0x800) { o[0] = (char)(0xC0 | cp >> 6); o[1] = (char)(0x80 | (cp & 63)); return 2; }
    if (cp < 0x10000) { o[0] = (char)(0xE0 | cp >> 12); o[1] = (char)(0x80 | ((cp >> 6) & 63)); o[2] = (char)(0x80 | (cp & 63)); return 3; }
    o[0] = (char)(0xF0 | cp >> 18); o[1] = (char)(0x80 | ((cp >> 12) & 63)); o[2] = (char)(0x80 | ((cp >> 6) & 63)); o[3] = (char)(0x80 | (cp & 63));
    return 4;
}
u32 js_utf8_dec(const char *s, int len, int *used) {
    u8 c = (u8)s[0];
    if (c < 0x80 || len < 2) { *used = 1; return c; }
    if (c < 0xE0) { *used = 2; return (u32)(c & 31) << 6 | (s[1] & 63); }
    if (c < 0xF0 || len < 4) { if (len < 3) { *used = 1; return c; } *used = 3; return (u32)(c & 15) << 12 | (u32)(s[1] & 63) << 6 | (s[2] & 63); }
    *used = 4;
    return (u32)(c & 7) << 18 | (u32)(s[1] & 63) << 12 | (u32)(s[2] & 63) << 6 | (s[3] & 63);
}
int js_ulen(jsstr *s) {
    if (s->ulen >= 0) return s->ulen;
    int n = 0;
    for (int i = 0; i < s->len;) { int u; u32 cp = js_utf8_dec(s->s + i, s->len - i, &u); i += u; n += cp >= 0x10000 ? 2 : 1; }
    s->ulen = n;
    return n;
}

int js_uoff(jsstr *s, int ui) {
    if (s->ascii) return ui < 0 ? 0 : ui > s->len ? s->len : ui;
    int u = 0, b = 0;
    if (s->cu > 0 && s->cu <= ui) { u = s->cu; b = s->cb; }
    while (b < s->len) {
        int n;
        u32 cp = js_utf8_dec(s->s + b, s->len - b, &n);
        int w = cp >= 0x10000 ? 2 : 1;
        if (u + w > ui) break;
        u += w;
        b += n;
    }
    s->cu = u;
    s->cb = b;
    return b;
}
int js_uidx(jsstr *s, int boff) {
    if (s->ascii) return boff;
    int u = 0, b = 0;
    if (s->cu > 0 && s->cb <= boff) { u = s->cu; b = s->cb; }
    while (b < boff && b < s->len) { int n; u32 cp = js_utf8_dec(s->s + b, s->len - b, &n); b += n; u += cp >= 0x10000 ? 2 : 1; }
    return u;
}
u32 js_uat(jsstr *s, int ui) {
    if (s->ascii) return (u8)s->s[ui];
    int b = js_uoff(s, ui), n;
    if (b >= s->len) return 0;
    u32 cp = js_utf8_dec(s->s + b, s->len - b, &n);
    if (cp < 0x10000) return cp;
    int u = js_uidx(s, b);
    cp -= 0x10000;
    return ui == u ? 0xD800 + (cp >> 10) : 0xDC00 + (cp & 0x3FF);
}
jsstr *js_usub(js *J, jsstr *s, int a, int b) {
    int ul = js_ulen(s);
    if (a < 0) a = 0;
    if (b > ul) b = ul;
    if (a >= b) return J->s_empty;
    if (s->ascii) return js_mkstr(J, s->s + a, b - a);
    sbuf o = {0, 0, 0, J};
    int ba = js_uoff(s, a);
    int ua = js_uidx(s, ba);
    if (ua < a) {
        char t[4];
        sb_put(&o, t, js_utf8(js_uat(s, a), t));
        int n;
        js_utf8_dec(s->s + ba, s->len - ba, &n);
        ba += n;
        a++;
    }
    int bb = js_uoff(s, b);
    int ub = js_uidx(s, bb);
    if (ba < bb) sb_put(&o, s->s + ba, bb - ba);
    if (ub < b) { char t[4]; sb_put(&o, t, js_utf8(js_uat(s, b - 1), t)); }
    return sb_done(&o);
}

void sb_put(sbuf *b, const char *s, int n) {
    if (n <= 0) return;
    if (b->n + n + 1 > b->cap) {
        if (n > TEXT_MOST - b->n) js_throwf(b->J, E_RANGE, "out of memory");
        int nc = b->cap ? b->cap * 2 : 64;
        while (nc < b->n + n + 1) nc *= 2;
        b->s = js_sysgrow(b->J, b->s, nc);
        b->cap = nc;
    }
    memcpy(b->s + b->n, s, n);
    b->n += n;
    b->s[b->n] = 0;
}
void sb_puts(sbuf *b, const char *s) { sb_put(b, s, (int)strlen(s)); }
void sb_putc(sbuf *b, char c) { sb_put(b, &c, 1); }
jsstr *sb_done(sbuf *b) {
    jsstr *r = js_mkstr(b->J, b->s ? b->s : "", b->n);
    sb_free(b);
    return r;
}
void sb_free(sbuf *b) { jfree(b->s); b->s = NULL; b->n = b->cap = 0; }

jsobj *js_mkobj(js *J, int kind, jsobj *proto) {
    jsobj *o = (jsobj *)gc_new(J, G_OBJ, sizeof(jsobj));
    o->kind = (u8)kind;
    o->proto = proto;
    return o;
}
jsobj *js_mkarray(js *J, int n) {
    jsobj *a = js_mkobj(J, O_ARRAY, J->ArrayProto);
    if (n > 0) {
        a->items = js_alloc(J, n * sizeof(jsv));
        a->icap2 = n;
        a->len = n;
    }
    return a;
}
void js_array_setlen(js *J, jsobj *a, int n) {
    if (n > a->icap2) {
        int nc = a->icap2 * 2 > n ? a->icap2 * 2 : n < 8 ? 8 : n;
        a->items = js_realloc(J, a->items, nc * sizeof(jsv));
        for (int i = a->icap2; i < nc; i++) a->items[i] = JSV_UNDEF;
        a->icap2 = nc;
    }
    for (int i = a->len; i < n; i++) a->items[i] = JSV_UNDEF;
    a->len = n;
}
void js_array_push(js *J, jsobj *a, jsv v) {
    if (a->len == a->icap2) js_array_setlen(J, a, a->len + 1); else a->len++;
    a->items[a->len - 1] = v;
}
env_t *js_mkenv(js *J, env_t *parent) {
    env_t *e = (env_t *)gc_new(J, G_ENV, sizeof(env_t));
    e->parent = parent;
    return e;
}

static void reindex(js *J, jsobj *o) {
    if (o->nprops <= 8) { js_dealloc(o->idx); o->idx = NULL; o->icap = 0; return; }
    int cap = 16;
    while (cap < o->nprops * 2) cap *= 2;
    if (cap != o->icap) { js_dealloc(o->idx); o->idx = js_alloc(J, cap * sizeof(int)); o->icap = cap; }
    else memset(o->idx, 0, cap * sizeof(int));
    for (int i = 0; i < o->nprops; i++) {
        u32 h = o->props[i].k->hash & (cap - 1);
        while (o->idx[h]) h = (h + 1) & (cap - 1);
        o->idx[h] = i + 1;
    }
}
prop_t *js_ownprop(jsobj *o, jsstr *k) {
    if (o->idx) {
        u32 m = o->icap - 1, h = k->hash & m;
        for (;;) {
            int i = o->idx[h];
            if (!i) return NULL;
            if (o->props[i - 1].k == k) return &o->props[i - 1];
            h = (h + 1) & m;
        }
    }
    prop_t *p = o->props;
    for (int i = 0, n = o->nprops; i < n; i++) if (p[i].k == k) return &p[i];
    return NULL;
}
prop_t *js_findprop(jsobj *o, jsstr *k) {
    for (; o; o = o->proto) { prop_t *p = js_ownprop(o, k); if (p) return p; }
    return NULL;
}
static prop_t *addprop(js *J, jsobj *o, jsstr *k) {
    if (o->nprops == o->cap) {
        int nc = o->cap ? o->cap * 2 : 4;
        o->props = js_realloc(J, o->props, nc * sizeof(prop_t));
        o->cap = nc;
    }
    prop_t *p = &o->props[o->nprops++];
    p->k = k;
    p->v = JSV_UNDEF;
    p->set = JSV_UNDEF;
    p->flags = 0;
    if (o->idx && o->nprops * 2 <= o->icap) {
        u32 m = o->icap - 1, h = k->hash & m;
        while (o->idx[h]) h = (h + 1) & m;
        o->idx[h] = o->nprops;
    } else if (o->nprops > 8) reindex(J, o);
    return p;
}
void js_defprop(js *J, jsobj *o, jsstr *k, jsv v, u8 flags) {
    prop_t *p = js_ownprop(o, k);
    if (!p) p = addprop(J, o, k);
    p->v = v;
    p->set = JSV_UNDEF;
    p->flags = flags;
}
void js_defaccessor(js *J, jsobj *o, jsstr *k, jsv get, jsv set, u8 flags) {
    prop_t *p = js_ownprop(o, k);
    if (!p) { p = addprop(J, o, k); p->v = JSV_UNDEF; p->set = JSV_UNDEF; }
    else if (!(p->flags & P_ACCESSOR)) { p->v = JSV_UNDEF; p->set = JSV_UNDEF; }
    if (get.t != JS_UNDEF) p->v = get;
    if (set.t != JS_UNDEF) p->set = set;
    p->flags = flags | P_ACCESSOR;
}
bool js_delprop(js *J, jsobj *o, jsstr *k) {
    if (o->frozen || o->sealed) return false;
    prop_t *p = js_ownprop(o, k);
    if (!p) return true;
    int i = (int)(p - o->props);
    memmove(&o->props[i], &o->props[i + 1], (o->nprops - i - 1) * sizeof(prop_t));
    o->nprops--;
    if (o->idx) reindex(J, o);
    return true;
}

bool js_arrindex(jsstr *k, int *out) {
    if (k->sym || !k->len || k->len > 9) return false;
    const char *s = k->s;
    if (s[0] < '0' || s[0] > '9' || (s[0] == '0' && k->len > 1)) return false;
    int v = 0;
    for (int i = 0; i < k->len; i++) { if (s[i] < '0' || s[i] > '9') return false; v = v * 10 + (s[i] - '0'); }
    *out = v;
    return true;
}

jsstr *js_keystr(js *J, jsv key) {
    switch (key.t) {
    case JS_STR: return key.u.s->interned ? key.u.s : js_intern(J, key.u.s->s, key.u.s->len);
    case JS_SYM: return key.u.s;
    case JS_NUM: {
        double d = key.u.n;
        char b[40];
        int n;
        if (d >= 0 && d < 1e9 && d == (double)(int)d) {
            int v = (int)d;
            n = 0;
            char t[12];
            do { t[n++] = (char)('0' + v % 10); v /= 10; } while (v);
            for (int i = 0; i < n; i++) b[i] = t[n - 1 - i];
        } else n = js_numfmt(d, b);
        return js_intern(J, b, n);
    }
    default: {
        jsstr *s = js_tostring(J, key);
        return js_intern(J, s->s, s->len);
    }
    }
}

static jsv lazy_prototype(js *J, jsobj *f) {
    jsobj *p = js_mkobj(J, O_PLAIN, (f->fn->flag & FN_GEN) ? J->GenProto : J->ObjectProto);
    if (!(f->fn->flag & FN_GEN)) js_defprop(J, p, J->s_constructor, V_OBJ(f), P_HIDDEN);
    js_defprop(J, f, J->s_prototype, V_OBJ(p), P_HIDDEN);
    return V_OBJ(p);
}

static int fn_length(jsobj *f) {
    if (f->kind == O_NATIVE) return f->nargs;
    if (f->kind == O_BOUND) return 0;
    int n = 0;
    for (int i = 0; i < f->fn->n; i++) { int t = f->fn->list[i]->type; if (t == N_DEFAULT || t == N_REST) break; n++; }
    return n;
}

static jsv get_special(js *J, jsobj *o, jsstr *k, jsv self, bool *found) {
    *found = true;
    int idx;
    switch (o->kind) {
    case O_ARRAY: case O_ARGS:
        if (k == J->s_length) return V_NUM(o->len);
        if (js_arrindex(k, &idx)) { if (idx < o->len) return o->items[idx]; break; }
        break;
    case O_BOXED:
        if (o->prim.t == JS_STR) {
            jsstr *s = o->prim.u.s;
            if (k == J->s_length) return V_NUM(js_ulen(s));
            if (js_arrindex(k, &idx) && idx < js_ulen(s)) return V_STR(js_usub(J, s, idx, idx + 1));
        }
        break;
    case O_FUNC:
        if (k == J->s_prototype && !(o->fn->flag & (FN_ARROW | FN_METHOD)) && !js_ownprop(o, k)) return lazy_prototype(J, o);
        if (k == J->s_prototype && (o->fn->flag & FN_CTOR) && !js_ownprop(o, k)) return lazy_prototype(J, o);

    case O_NATIVE: case O_BOUND:
        if (k == J->s_length && !js_ownprop(o, k)) return V_NUM(fn_length(o));
        if (k == J->s_name && !js_ownprop(o, k)) return js_fnname(J, o);
        break;
    case O_HOST:
        if (o->cls->get && !k->sym) { jsv out; if (o->cls->get(J, self, o->ptr, k->s, &out)) return out; }
        break;
    }
    *found = false;
    return JSV_UNDEF;
}

jsv js_getp(js *J, jsv ov, jsstr *k) {
    jsobj *o;
    switch (ov.t) {
    case JS_OBJ: o = ov.u.o; break;
    case JS_STR: {
        jsstr *s = ov.u.s;
        if (k == J->s_length) return V_NUM(js_ulen(s));
        int idx;
        if (js_arrindex(k, &idx)) { if (idx < js_ulen(s)) return V_STR(js_usub(J, s, idx, idx + 1)); return JSV_UNDEF; }
        o = J->StringProto;
        break;
    }
    case JS_NUM: o = J->NumberProto; break;
    case JS_BOOL: o = J->BooleanProto; break;
    case JS_SYM: o = J->SymbolProto; break;
    default:
        js_throwf(J, E_TYPE, "cannot read property '%s' of %s", k->sym ? "symbol" : k->s, ov.t == JS_NULL ? "null" : "undefined");
    }
    for (; o; o = o->proto) {
        if (o->kind != O_PLAIN) {
            bool found;
            jsv r = get_special(J, o, k, ov, &found);
            if (found) return r;
        }
        prop_t *p = js_ownprop(o, k);
        if (p) {
            if (p->flags & P_ACCESSOR) return IS_CALLABLE(p->v) ? js_callv(J, p->v, ov, 0, NULL) : JSV_UNDEF;
            return p->v;
        }
    }
    return JSV_UNDEF;
}

bool js_hasprop(js *J, jsobj *o, jsstr *k) {
    jsv self = V_OBJ(o);
    for (; o; o = o->proto) {
        if (o->kind != O_PLAIN && o->kind != O_HOST) { bool f; get_special(J, o, k, self, &f); if (f) return true; }
        if (o->kind == O_HOST && o->cls->get && !k->sym) { jsv out; if (o->cls->get(J, self, o->ptr, k->s, &out)) return true; }
        if (js_ownprop(o, k)) return true;
    }
    return false;
}

static void set_array_index(js *J, jsobj *a, int idx, jsv v) {
    if (idx < a->len) { a->items[idx] = v; return; }
    if (a->frozen || a->noext) return;
    js_array_setlen(J, a, idx + 1);
    a->items[idx] = v;
}

void js_setp(js *J, jsv ov, jsstr *k, jsv v) {
    if (ov.t != JS_OBJ) {
        if (IS_NULLISH(ov)) js_throwf(J, E_TYPE, "cannot set property '%s' of %s", k->sym ? "symbol" : k->s, ov.t == JS_NULL ? "null" : "undefined");
        return;
    }
    jsobj *o = ov.u.o;
    if (o->frozen) return;
    int idx;
    switch (o->kind) {
    case O_ARRAY: case O_ARGS:
        if (k == J->s_length) {
            double d = js_tonumber(J, v);
            if (d < 0 || d != (double)(u32)d || d > 1e8) js_throwf(J, E_RANGE, "invalid array length");
            if (!o->sealed) js_array_setlen(J, o, (int)d);
            return;
        }
        if (js_arrindex(k, &idx) && idx < (1 << 26) && idx <= o->len + 100000) { set_array_index(J, o, idx, v); return; }
        break;
    case O_HOST:
        if (o->cls->set && !k->sym && o->cls->set(J, ov, o->ptr, k->s, v)) return;
        break;
    }
    prop_t *p = js_ownprop(o, k);
    if (p && !(p->flags & P_ACCESSOR)) {
        if (!(p->flags & P_RO)) p->v = v;
        return;
    }
    if (!p) for (jsobj *q = o->proto; q; q = q->proto) {
        if (q->kind == O_HOST && q->cls->set && !k->sym && q->cls->set(J, ov, q->ptr, k->s, v)) return;
        p = js_ownprop(q, k);
        if (p) { if (!(p->flags & P_ACCESSOR) && !(p->flags & P_RO)) p = NULL; break; }
    }
    if (p) {
        if (p->flags & P_ACCESSOR) { if (IS_CALLABLE(p->set)) js_callv(J, p->set, ov, 1, &v); }
        return;
    }
    if (o->noext) return;
    p = addprop(J, o, k);
    p->v = v;
    if (k->len && k->s[0] == '#') p->flags = P_HIDDEN;
}

jsv js_getv(js *J, jsv o, jsv key) {
    if (key.t == JS_NUM && o.t == JS_OBJ) {
        jsobj *a = o.u.o;
        if (a->kind == O_ARRAY || a->kind == O_ARGS) {
            double d = key.u.n;
            int i = (int)d;
            if (i >= 0 && (double)i == d) return i < a->len ? a->items[i] : js_getp(J, o, js_keystr(J, key));
        }
    } else if (key.t == JS_NUM && o.t == JS_STR) {
        double d = key.u.n;
        int i = (int)d;
        if (i >= 0 && (double)i == d) {
            jsstr *s = o.u.s;
            if (s->ascii) return i < s->len ? V_STR(js_mkstr(J, s->s + i, 1)) : JSV_UNDEF;
        }
    }
    return js_getp(J, o, js_keystr(J, key));
}
void js_setv(js *J, jsv o, jsv key, jsv v) {
    if (key.t == JS_NUM && o.t == JS_OBJ && o.u.o->kind == O_ARRAY && !o.u.o->frozen) {
        double d = key.u.n;
        int i = (int)d;
        if (i >= 0 && (double)i == d && i <= o.u.o->len + 100000 && i < (1 << 26)) { set_array_index(J, o.u.o, i, v); return; }
    }
    js_setp(J, o, js_keystr(J, key), v);
}

const char *js_typeof(jsv v) {
    switch (v.t) {
    case JS_UNDEF: return "undefined";
    case JS_NULL: return "object";
    case JS_BOOL: return "boolean";
    case JS_NUM: return "number";
    case JS_STR: return "string";
    case JS_SYM: return "symbol";
    }
    return IS_CALLABLE(v) ? "function" : "object";
}

jsv js_toprimitive(js *J, jsv v, int hint) {
    if (v.t != JS_OBJ) return v;
    jsv ex = js_getp(J, v, J->sym_toPrimitive);
    if (IS_CALLABLE(ex)) {
        jsv h = V_STR(js_istr(J, hint == 1 ? "number" : hint == 2 ? "string" : "default"));
        jsv r = js_callv(J, ex, v, 1, &h);
        if (r.t == JS_OBJ) js_throwf(J, E_TYPE, "cannot convert object to primitive value");
        return r;
    }
    if (hint == 0 && v.u.o->kind == O_DATE) hint = 2;
    jsstr *order[2] = {hint == 2 ? J->s_toString : J->s_valueOf, hint == 2 ? J->s_valueOf : J->s_toString};
    for (int i = 0; i < 2; i++) {
        jsv f = js_getp(J, v, order[i]);
        if (IS_CALLABLE(f)) {
            jsv r = js_callv(J, f, v, 0, NULL);
            if (r.t != JS_OBJ) return r;
        }
    }
    js_throwf(J, E_TYPE, "cannot convert object to primitive value");
}

jsstr *js_tostring(js *J, jsv v) {
    char b[64];
    switch (v.t) {
    case JS_UNDEF: return js_istr(J, "undefined");
    case JS_NULL: return js_istr(J, "null");
    case JS_BOOL: return js_istr(J, v.u.b ? "true" : "false");
    case JS_NUM: {
        double d = v.u.n;
        if (d >= 0 && d < 1e9 && d == (double)(int)d) {
            int x = (int)d, n = 0;
            char t[12];
            do { t[n++] = (char)('0' + x % 10); x /= 10; } while (x);
            for (int i = 0; i < n; i++) b[i] = t[n - 1 - i];
            return js_mkstr(J, b, n);
        }
        return js_mkstr(J, b, js_numfmt(d, b));
    }
    case JS_STR: return v.u.s;
    case JS_SYM: js_throwf(J, E_TYPE, "cannot convert a Symbol value to a string");
    }
    return js_tostring(J, js_toprimitive(J, v, 2));
}

double js_tonumber(js *J, jsv v) {
    switch (v.t) {
    case JS_UNDEF: return JS_NAN;
    case JS_NULL: return 0;
    case JS_BOOL: return v.u.b;
    case JS_NUM: return v.u.n;
    case JS_STR: return js_parse_number(v.u.s->s, v.u.s->len);
    case JS_SYM: js_throwf(J, E_TYPE, "cannot convert a Symbol value to a number");
    }
    return js_tonumber(J, js_toprimitive(J, v, 1));
}

jsobj *js_toobject(js *J, jsv v) {
    if (v.t == JS_OBJ) return v.u.o;
    if (IS_NULLISH(v)) js_throwf(J, E_TYPE, "cannot convert %s to object", v.t == JS_NULL ? "null" : "undefined");
    jsobj *proto = v.t == JS_STR ? J->StringProto : v.t == JS_NUM ? J->NumberProto : v.t == JS_BOOL ? J->BooleanProto : J->SymbolProto;
    jsobj *o = js_mkobj(J, O_BOXED, proto);
    o->prim = v;
    return o;
}

bool js_strict_eq(jsv a, jsv b) {
    if (a.t != b.t) return false;
    switch (a.t) {
    case JS_UNDEF: case JS_NULL: return true;
    case JS_BOOL: return a.u.b == b.u.b;
    case JS_NUM: return a.u.n == b.u.n;
    case JS_STR: return a.u.s == b.u.s || (a.u.s->len == b.u.s->len && !memcmp(a.u.s->s, b.u.s->s, a.u.s->len));
    default: return a.u.s == b.u.s;
    }
}
bool js_samevalue(jsv a, jsv b, bool zero) {
    if (a.t == JS_NUM && b.t == JS_NUM) {
        if (jm_isnan(a.u.n) && jm_isnan(b.u.n)) return true;
        if (!zero && a.u.n == 0 && b.u.n == 0) return (1 / a.u.n > 0) == (1 / b.u.n > 0);
    }
    return js_strict_eq(a, b);
}
bool js_loose_eq(js *J, jsv a, jsv b) {
    for (;;) {
        if (a.t == b.t) return js_strict_eq(a, b);
        if (IS_NULLISH(a) && IS_NULLISH(b)) return true;
        if (IS_NULLISH(a) || IS_NULLISH(b)) return false;
        if (a.t == JS_NUM && b.t == JS_STR) return a.u.n == js_tonumber(J, b);
        if (a.t == JS_STR && b.t == JS_NUM) return js_tonumber(J, a) == b.u.n;
        if (a.t == JS_BOOL) { a = V_NUM(a.u.b); continue; }
        if (b.t == JS_BOOL) { b = V_NUM(b.u.b); continue; }
        if (a.t == JS_OBJ && b.t != JS_OBJ) { a = js_toprimitive(J, a, 0); continue; }
        if (b.t == JS_OBJ && a.t != JS_OBJ) { b = js_toprimitive(J, b, 0); continue; }
        return false;
    }
}
bool js_instanceof(js *J, jsv v, jsv ctor) {
    if (ctor.t != JS_OBJ) js_throwf(J, E_TYPE, "right side of 'instanceof' is not an object");
    jsv h = js_getp(J, ctor, J->sym_hasInstance);
    if (IS_CALLABLE(h) && h.u.o->kind != O_NATIVE) return js_truthy(js_callv(J, h, ctor, 1, &v));
    if (!IS_CALLABLE(ctor)) js_throwf(J, E_TYPE, "right side of 'instanceof' is not callable");
    if (ctor.u.o->kind == O_BOUND) return js_instanceof(J, v, ctor.u.o->bfn);
    if (v.t != JS_OBJ) return false;
    jsv proto = js_getp(J, ctor, J->s_prototype);
    if (proto.t != JS_OBJ) return false;
    for (jsobj *o = v.u.o->proto; o; o = o->proto) if (o == proto.u.o) return true;
    return false;
}

jsv js_mkfn(js *J, const char *name, js_native f, int nargs) {
    jsobj *o = js_mkobj(J, O_NATIVE, J->FunctionProto);
    o->native = f;
    o->nargs = nargs;
    if (name) js_defprop(J, o, J->s_name, V_STR(js_istr(J, name)), P_HIDDEN | P_RO);
    return V_OBJ(o);
}
jsobj *js_method(js *J, jsobj *o, const char *name, js_native f, int nargs) {
    jsv fn = js_mkfn(J, name, f, nargs);
    js_defprop(J, o, js_istr(J, name), fn, P_HIDDEN);
    return fn.u.o;
}
void js_getter(js *J, jsobj *o, const char *name, js_native f) {
    char n[64];
    jsnprintf(n, sizeof n, "get %s", name);
    js_defaccessor(J, o, js_istr(J, name), js_mkfn(J, n, f, 0), JSV_UNDEF, P_HIDDEN);
}
jsv js_fnname(js *J, jsobj *f) {
    prop_t *p = js_ownprop(f, J->s_name);
    if (p) return p->v;
    if (f->kind == O_FUNC && f->fn->a && f->fn->a->type == N_IDENT) return V_STR(f->fn->a->str);
    if (f->kind == O_FUNC && f->fn->type == N_CLASS && f->fn->a) return V_STR(f->fn->a->str);
    return V_STR(J->s_empty);
}
void js_setname(js *J, jsv f, jsstr *name, const char *prefix) {
    if (f.t != JS_OBJ || js_ownprop(f.u.o, J->s_name)) return;
    if (f.u.o->kind == O_FUNC && f.u.o->fn->a) return;
    jsstr *n = name;
    if (name->sym) {
        char b[200];
        jsnprintf(b, sizeof b, "[%s]", name->s);
        n = js_istr(J, b);
    }
    if (prefix) {
        char b[300];
        jsnprintf(b, sizeof b, "%s %s", prefix, n->s);
        n = js_istr(J, b);
    }
    js_defprop(J, f.u.o, J->s_name, V_STR(n), P_HIDDEN | P_RO);
}

void js_try_push(js *J, jtry *t) { t->prev = J->tryp; t->depth = J->depth; J->tryp = t; }
void js_try_pop(js *J, jtry *t) { J->tryp = t->prev; J->depth = t->depth; }

void js_throwv(js *J, jsv v) {
    J->exc = v;
    if (!J->tryp) jfatal("JavaScript: error outside any handler");
    js_longjmp(&J->tryp->buf, 1);
}

jsv js_mkerror(js *J, int etype, const char *msg) {
    jsobj *ctor = J->errctor[etype];
    jsv proto = js_getp(J, V_OBJ(ctor), J->s_prototype);
    jsobj *e = js_mkobj(J, O_ERROR, proto.t == JS_OBJ ? proto.u.o : J->ErrorProto);
    js_defprop(J, e, J->s_message, V_STR(js_mkstr(J, msg, (int)strlen(msg))), P_HIDDEN);
    char at[300];
    jsv nm = js_getp(J, V_OBJ(e), J->s_name);
    int used = jsnprintf(at, sizeof at, "%s: %s", nm.t == JS_STR ? nm.u.s->s : "Error", msg);
    if (J->line && used < (int)sizeof at) jsnprintf(at + used, sizeof at - used, "\n    at %s:%d", J->file ? J->file : "script", J->line);
    js_defprop(J, e, J->s_stack, V_STR(js_mkstr(J, at, (int)strlen(at))), P_HIDDEN);
    return V_OBJ(e);
}

void js_throwf(js *J, int etype, const char *fmt, ...) {
    char m[300];
    jva_list ap;
    jva_start(ap, fmt);
    jvsnprintf(m, sizeof m, fmt, ap);
    jva_end(ap);
    js_throwv(J, js_mkerror(J, etype, m));
}

jsv js_newtarget_proto(js *J, jsobj *dflt, jsobj **proto) {
    *proto = dflt;
    if (J->newtarget.t == JS_OBJ) {
        jsv p = js_getp(J, J->newtarget, J->s_prototype);
        if (p.t == JS_OBJ) *proto = p.u.o;
    }
    return J->newtarget;
}

co_t *co_cur;
static void *os_sp;
static u8 *os_base;
static co_t *co_starting;
u8 *js_stack_lo;

static void co_trampoline(void) {
    co_t *c = co_starting;
    c->fn(c->arg);
    c->done = true;
    co_t *to = c->caller;
    c->J->tryp = NULL;
    void *dummy;
    js_ctx_switch(&dummy, to ? to->sp : os_sp);
    for (;;) {}
}

#if defined(__aarch64__)
#define SWITCH_FRAME 160
#define SWITCH_RETURN 11
#endif

static void co_setup(co_t *c) {
    uptr top = (uptr)c->hi & ~(uptr)15;
    memset((void *)(top - 512), 0, 512);
#if defined(__aarch64__)
    uptr slot = top - 64 - SWITCH_FRAME;
    ((void **)slot)[SWITCH_RETURN] = (void *)co_trampoline;
    c->sp = (void *)slot;
#elif defined(__x86_64__)
    uptr slot = top - 64;
    ((void **)slot)[0] = (void *)co_trampoline;
    ((void **)slot)[1] = 0;
    c->sp = (void *)(slot - 64 - 168);
#else
    uptr slot = top - 24;
    ((void **)slot)[0] = (void *)co_trampoline;
    ((void **)slot)[1] = 0;
    c->sp = (void *)(slot - 16);
#endif
    c->done = false;
    c->started = false;
    c->tryp = NULL;
}

co_t *co_new(js *J, usize stack, void (*fn)(void *), void *arg) {
    u8 *room = jmalloc(stack);
    co_t *c = jmalloc(sizeof(co_t));
    if (!room || !c) { jfree(room); jfree(c); if (!J->tryp) return NULL; js_throwf(J, E_RANGE, "out of memory"); }
    memset(c, 0, sizeof *c);
    c->lo = room;
    c->hi = c->lo + stack;
    c->fn = fn;
    c->arg = arg;
    c->J = J;
    c->next = J->cos;
    J->cos = c;
    co_setup(c);
    return c;
}
void co_free(co_t *c) {
    js *J = c->J;
    for (co_t **pp = &J->cos; *pp; pp = &(*pp)->next) if (*pp == c) { *pp = c->next; break; }
    jfree(c->lo);
    jfree(c);
}
void co_resume(co_t *c) {
    co_t *prev = co_cur;
    js *J = c->J;
    jtry *saved = J->tryp;
    u8 *saved_lo = js_stack_lo;
    c->caller = prev;
    J->tryp = c->tryp;
    co_cur = c;
    js_stack_lo = c->lo;
    if (!c->started) { c->started = true; co_starting = c; }
    js_ctx_switch(prev ? &prev->sp : &os_sp, c->sp);
    co_cur = prev;
    js_stack_lo = saved_lo;
    J->tryp = saved;
}
void co_yield(void) {
    co_t *c = co_cur;
    c->tryp = c->J->tryp;
    co_t *to = c->caller;
    js_ctx_switch(&c->sp, to ? to->sp : os_sp);
}

void js_stackcheck(js *J) {
    u8 *here = (u8 *)__builtin_frame_address(0);
    if (js_stack_lo && here - js_stack_lo < (co_cur == J->main ? 96 * 1024 : 40 * 1024)) {
        js_stack_lo = NULL;
        jsv e = js_mkerror(J, E_RANGE, "Maximum call stack size exceeded");
        js_stack_lo = co_cur ? co_cur->lo : NULL;
        js_throwv(J, e);
    }
}

typedef struct { gch **s; int n, cap; bool full; } markstack;
static markstack MS;

static void mark_gc(gch *h) {
    if (!h || h->mark) return;
    h->mark = 1;
    if (h->kind == G_STR) return;
    if (MS.n == MS.cap) {
        gch **grown = jrealloc(MS.s, (MS.cap * 2 + 1024) * sizeof(gch *));
        if (!grown) { MS.full = true; return; }
        MS.s = grown;
        MS.cap = MS.cap * 2 + 1024;
    }
    MS.s[MS.n++] = h;
}
static inline void mark_v(jsv v) { if (v.t >= JS_STR) mark_gc(&v.u.s->h); }
void js_mark(js *J, jsv v) { (void)J; mark_v(v); }

static void mark_promise(promise_t *p) {
    mark_v(p->value);
    for (int i = 0; i < p->nr; i++) { reaction_t *r = &p->r[i]; mark_v(r->on_ok); mark_v(r->on_err); mark_v(r->res); mark_v(r->rej); }
}

static void trace(js *J, gch *h) {
    if (h->kind == G_ENV) {
        env_t *e = (env_t *)h;
        mark_gc(&e->parent->h);
        for (int i = 0; i < e->n; i++) { mark_gc(&e->vars[i].k->h); mark_v(e->vars[i].v); }
        mark_v(e->thisv);
        mark_v(e->newtarget);
        if (e->func) mark_gc(&e->func->h);
        if (e->home) mark_gc(&e->home->h);
        if (e->with) mark_gc(&e->with->h);
        return;
    }
    jsobj *o = (jsobj *)h;
    if (o->proto) mark_gc(&o->proto->h);
    for (int i = 0; i < o->nprops; i++) { mark_gc(&o->props[i].k->h); mark_v(o->props[i].v); mark_v(o->props[i].set); }
    for (int i = 0; i < o->len; i++) mark_v(o->items[i]);
    if (o->scope) mark_gc(&o->scope->h);
    if (o->cenv) mark_gc(&o->cenv->h);
    if (o->home) mark_gc(&o->home->h);
    mark_v(o->data);
    mark_v(o->bfn);
    mark_v(o->bthis);
    for (int i = 0; i < o->nbargs; i++) mark_v(o->bargs[i]);
    mark_v(o->prim);
    if (o->kind == O_HOST && o->cls->mark) o->cls->mark(J, o->ptr);
    if (o->ext) {
        switch (o->kind) {
        case O_MAP: case O_SET: js_map_mark(J, o->ext); break;
        case O_PROMISE: mark_promise(o->ext); break;
        case O_GEN: {
            gen_t *g = o->ext;
            mark_v(g->fn); mark_v(g->thisv); mark_v(g->xfer); mark_v(g->promise); mark_v(g->resolve); mark_v(g->reject);
            for (int i = 0; i < g->nargs; i++) mark_v(g->args[i]);
            break;
        }
        case O_ITER: mark_v(((iter_t *)o->ext)->target); break;
        }
    }
}

static int chunk_find(js *J, uptr w) {
    int lo = 0, hi = J->nchunks - 1;
    while (lo <= hi) {
        int m = (lo + hi) / 2;
        uptr c = (uptr)J->chunks[m];
        if (w < c) hi = m - 1;
        else if (w >= c + CHUNK) lo = m + 1;
        else return m;
    }
    return -1;
}
static void scan_range(js *J, u8 *lo, u8 *hi) {
    lo = (u8 *)(((uptr)lo + sizeof(void *) - 1) & ~(uptr)(sizeof(void *) - 1));
    if (!J->nchunks) return;
    uptr cmin = (uptr)J->chunks[0], cmax = (uptr)J->chunks[J->nchunks - 1] + CHUNK;
    for (u8 *p = lo; p + sizeof(void *) <= hi; p += sizeof(void *)) {
        uptr w = *(uptr *)p;
        if (w >= cmin && w < cmax) {
            int ci = chunk_find(J, w);
            if (ci < 0) continue;
            u8 *c = J->chunks[ci];
            chunk_t *ch = (chunk_t *)c;
            if (w < (uptr)c + CHUNK_HDR) continue;
            u32 i = (u32)((w - (uptr)c - CHUNK_HDR) / ch->slot);
            if (i >= ch->nslots) continue;
            slot_t *s = (slot_t *)(c + CHUNK_HDR + i * ch->slot);
            if ((s->flags & (F_USED | F_GC)) == (F_USED | F_GC)) mark_gc((gch *)(s + 1));
        } else if (J->large) {
            for (large_t *l = J->large; l; l = l->next) {
                if (w >= (uptr)(l + 1) && w < (uptr)(l + 1) + l->size) { if (l->s.flags & F_GC) mark_gc((gch *)(l + 1)); break; }
            }
        }
    }
}

__attribute__((noinline)) static void scan_stacks(js *J) {
    u8 *here = (u8 *)__builtin_frame_address(0);
    u8 *cur_sp = here - 256;
    co_t *c = co_cur;
    if (c) scan_range(J, cur_sp, c->hi);
    else if (os_base) scan_range(J, cur_sp, os_base);
    for (co_t *a = c ? c->caller : NULL; ; a = a->caller) {
        if (!c) break;
        if (!a) { if (os_base && os_sp) scan_range(J, os_sp, os_base); break; }
        scan_range(J, a->sp, a->hi);
    }
    for (co_t *s = J->cos; s; s = s->next) s->scanned = false;
    for (co_t *a = co_cur; a; a = a->caller) { a->scanned = true; if (a->owner) mark_gc(&a->owner->h); }
}

static bool scan_suspended(js *J) {
    bool any = false;
    for (co_t *s = J->cos; s; s = s->next) {
        if (s->scanned || s->done || !s->started) continue;
        if (s->owner && !s->owner->h.mark) continue;
        s->scanned = true;
        scan_range(J, s->sp, s->hi);
        any = true;
    }
    return any;
}

static void trace_all(js *J) {
    do {
        while (MS.n) trace(J, MS.s[--MS.n]);
        if (!MS.full) continue;
        MS.full = false;
        for (gch *h = J->heap; h; h = h->next)
            if (h->mark && h->kind != G_STR) { trace(J, h); while (MS.n) trace(J, MS.s[--MS.n]); }
    } while (MS.full || scan_suspended(J));
}

static void free_obj(js *J, jsobj *o) {
    js_dealloc(o->props);
    js_dealloc(o->idx);
    js_dealloc(o->items);
    js_dealloc(o->bargs);
    if (o->rx) rx_free(o->rx);
    if (o->kind == O_HOST && o->cls->finalize) o->cls->finalize(o->ptr);
    if (o->ext) {
        switch (o->kind) {
        case O_MAP: case O_SET: js_map_free(o->ext); break;
        case O_PROMISE: { promise_t *p = o->ext; js_dealloc(p->r); break; }
        case O_GEN: { gen_t *g = o->ext; if (g->co) co_free(g->co); js_dealloc(g->args); break; }
        }
        js_dealloc(o->ext);
    }
}

void js_gc(js *J) {
    if (J->gc_lock) return;
    J->gc_lock++;
#if defined(__aarch64__)
    u64 xs[8];
    __asm__ volatile("stp d8, d9, [%0]\n stp d10, d11, [%0, #16]\n stp d12, d13, [%0, #32]\n stp d14, d15, [%0, #48]\n" :: "r"(xs) : "memory");
#elif defined(__x86_64__)
    u8 xs[160] __attribute__((aligned(16)));
    __asm__ volatile("movdqu %%xmm6, 0(%0)\n movdqu %%xmm7, 16(%0)\n movdqu %%xmm8, 32(%0)\n movdqu %%xmm9, 48(%0)\n"
                     "movdqu %%xmm10, 64(%0)\n movdqu %%xmm11, 80(%0)\n movdqu %%xmm12, 96(%0)\n movdqu %%xmm13, 112(%0)\n"
                     "movdqu %%xmm14, 128(%0)\n movdqu %%xmm15, 144(%0)\n" ::"r"(xs) : "memory");
#endif
    __builtin_unwind_init();

    mark_gc(&J->global->h);
    mark_gc(&J->genv->h);
    jsobj *protos[] = {J->ObjectProto, J->FunctionProto, J->ArrayProto, J->StringProto, J->NumberProto, J->BooleanProto,
                       J->SymbolProto, J->ErrorProto, J->RegExpProto, J->DateProto, J->PromiseProto, J->IteratorProto,
                       J->MapProto, J->SetProto, J->GenProto, J->ArrayIterProto, J->Promise, J->Array, J->Object,
                       J->array_values, J->gen_return};
    for (usize i = 0; i < sizeof protos / sizeof protos[0]; i++) if (protos[i]) mark_gc(&protos[i]->h);
    for (int i = 0; i < 8; i++) if (J->errctor[i]) mark_gc(&J->errctor[i]->h);
    mark_v(J->exc); mark_v(J->retval); mark_v(J->callee_data); mark_v(J->newtarget); mark_v(J->lastval);
    for (int i = 0; i < J->ntimers; i++) { mark_v(J->timers[i].fn); mark_v(J->timers[i].args); if (J->timers[i].code) mark_gc(&J->timers[i].code->h); }
    for (int i = J->jobhead; i < J->njobs; i++) for (int k = 0; k < 5; k++) mark_v(J->jobs[i].v[k]);
    for (int i = 0; i < J->nunhandled; i++) mark_gc(&J->unhandled[i]->h);
    jsstr *names[] = {J->s_length, J->s_prototype, J->s_constructor, J->s_name, J->s_message, J->s_arguments, J->s_toString,
                      J->s_valueOf, J->s_value, J->s_done, J->s_next, J->s_get, J->s_set, J->s_then, J->s_stack, J->s_lastIndex,
                      J->s_index, J->s_input, J->s_callee, J->s_empty, J->s_writable, J->s_enumerable, J->s_configurable,
                      J->s_toJSON, J->s_groups, J->s_return, J->s_throw, J->s_default, J->s_cause, J->s_errors, J->s_status,
                      J->s_reason, J->sym_iterator, J->sym_asyncIterator, J->sym_hasInstance, J->sym_toPrimitive,
                      J->sym_toStringTag, J->sym_species};
    for (usize i = 0; i < sizeof names / sizeof names[0]; i++) if (names[i]) mark_gc(&names[i]->h);
    if (J->host.mark_roots) J->host.mark_roots(J, J->host.u);
    scan_stacks(J);
    trace_all(J);

    gch **pp = &J->heap;
    while (*pp) {
        gch *h = *pp;
        if (h->mark || (h->kind == G_STR && ((jsstr *)h)->pinned)) { h->mark = 0; pp = &h->next; continue; }
        *pp = h->next;
        if (h->kind == G_OBJ) free_obj(J, (jsobj *)h);
        else if (h->kind == G_ENV) js_dealloc(((env_t *)h)->vars);
        else if (((jsstr *)h)->interned) intern_remove(J, (jsstr *)h);
        pool_free(h);
    }
    usize lim = J->limit;
    J->next_gc = J->in_use * 2 > 8u << 20 ? J->in_use * 2 : 8u << 20;
    if (J->next_gc > lim + (lim >> 2)) J->next_gc = lim + (lim >> 2);
    J->gc_lock--;
#if GAMMA_BITS == 64
    (void)xs;
#endif
}

static void gc_maybe(js *J) {
    bool spare = memory_spare(0);
    if ((J->in_use < J->next_gc && spare) || J->gc_lock) return;
    js_gc(J);
    if ((J->in_use > J->limit || (!spare && !memory_spare(0))) && J->tryp) {
        J->next_gc = J->in_use + (4u << 20);
        js_throwf(J, E_RANGE, "out of memory (the page uses more than %d MB)", (int)(J->limit >> 20));
    }
}

jsv js_undef(void) { return JSV_UNDEF; }
jsv js_null(void) { return JSV_NULL; }
jsv js_bool(bool b) { return V_BOOL(b); }
jsv js_num(double n) { return V_NUM(n); }
jsv js_str(js *J, const char *s) { return V_STR(js_mkstr(J, s, (int)strlen(s))); }
jsv js_strn(js *J, const char *s, int n) { return V_STR(js_mkstr(J, s, n)); }
jsv js_newobject(js *J) { return V_OBJ(js_mkobj(J, O_PLAIN, J->ObjectProto)); }
jsv js_newarray(js *J) { return V_OBJ(js_mkarray(J, 0)); }
jsv js_func(js *J, const char *name, js_native f, int nargs) { return js_mkfn(J, name, f, nargs); }
jsv js_newhost(js *J, const js_class *cls, void *ptr, jsv proto) {
    jsobj *o = js_mkobj(J, O_HOST, proto.t == JS_OBJ ? proto.u.o : J->ObjectProto);
    o->cls = cls;
    o->ptr = ptr;
    return V_OBJ(o);
}
void *js_hostptr(jsv v, const js_class *cls) {
    if (v.t != JS_OBJ || v.u.o->kind != O_HOST || (cls && v.u.o->cls != cls)) return NULL;
    return v.u.o->ptr;
}
bool js_isobj(jsv v) { return v.t == JS_OBJ; }
bool js_isstr(jsv v) { return v.t == JS_STR; }
bool js_truthy(jsv v) {
    switch (v.t) {
    case JS_UNDEF: case JS_NULL: return false;
    case JS_BOOL: return v.u.b;
    case JS_NUM: return v.u.n != 0 && !jm_isnan(v.u.n);
    case JS_STR: return v.u.s->len > 0;
    }
    return true;
}
jsv js_global(js *J) { return V_OBJ(J->global); }
const char *js_last_error(js *J) { return J->err; }
void *js_user(js *J) { return J->host.u; }

typedef struct { js *J; void (*fn)(js *, void *); void *arg; int status; } task_t;

static void report_exc(js *J, jsv v);

static void task_body(js *J, task_t *t) {
    jtry tr;
    js_try_push(J, &tr);
    if (!js_setjmp(&tr.buf)) {
        t->fn(J, t->arg);
        js_try_pop(J, &tr);
        t->status = 0;
    } else {
        js_try_pop(J, &tr);
        t->status = -1;
        report_exc(J, J->exc);
    }
}
static void task_entry(void *a) { task_t *t = a; task_body(t->J, t); }

#define LIMIT_MS 15000
#define AFTER_LIMIT_MS 500

static int run_task(js *J, void (*fn)(js *, void *), void *arg) {
    task_t t = {J, fn, arg, 0};
    if (!os_base || (!co_cur && (u8 *)__builtin_frame_address(0) > os_base)) {
        if (J->host.stack_base) os_base = J->host.stack_base;
        else os_base = (u8 *)__builtin_frame_address(0) + 4096;
    }
    bool outer = J->entry == 0;
    if (outer) {
        J->ending = false;
        J->deadline = J->host.now ? J->host.now(J->host.u) + (J->host.one_chance && J->overran ? AFTER_LIMIT_MS : LIMIT_MS) : 0;
    }
    J->entry++;
    if (co_cur) {
        task_body(J, &t);
    } else {
        if (!J->main) J->main = co_new(J, 1024 * 1024, task_entry, &t);
        else { co_setup(J->main); J->main->arg = &t; }
        if (J->main) co_resume(J->main);
        else { t.status = -1; jsnprintf(J->err, sizeof J->err, "not enough memory to run JavaScript"); }
    }
    J->entry--;
    return t.status;
}

static void report_exc(js *J, jsv v) {
    char buf[600];
    if (v.t == JS_OBJ && v.u.o == J->gen_return) return;
    J->gc_lock++;
    jtry tr;
    js_try_push(J, &tr);
    if (!js_setjmp(&tr.buf)) {
        if (v.t == JS_OBJ && v.u.o->kind == O_ERROR) {
            jsv st = js_getp(J, v, J->s_stack);
            jsv nm = js_getp(J, v, J->s_name), msg = js_getp(J, v, J->s_message);
            const char *where = st.t == JS_STR ? strstr(st.u.s->s, "\n    at ") : NULL;
            jsnprintf(buf, sizeof buf, "Uncaught %s: %s%s%s", nm.t == JS_STR ? nm.u.s->s : "Error", msg.t == JS_STR ? msg.u.s->s : "",
                      where ? " (" : "", where ? where + 8 : "");
            if (where) { usize n = strlen(buf); if (n + 2 < sizeof buf) { buf[n] = ')'; buf[n + 1] = 0; } }
        } else {
            jsstr *s = js_tostring(J, v);
            jsnprintf(buf, sizeof buf, "Uncaught %s (%s line %d)", s->s, J->file ? J->file : "script", J->line);
        }
        js_try_pop(J, &tr);
    } else {
        js_try_pop(J, &tr);
        jsnprintf(buf, sizeof buf, "Uncaught exception");
    }
    J->gc_lock--;
    usize n = strlen(buf);
    if (n >= sizeof J->err) n = sizeof J->err - 1;
    memcpy(J->err, buf, n);
    J->err[n] = 0;
    if (J->host.print) J->host.print(J->host.u, 2, buf);
}

typedef struct { const char *src; const char *name; jsv *out; } eval_t;
static void eval_task(js *J, void *a) {
    eval_t *e = a;
    int n = (int)strlen(e->src);
    char *copy = js_arena(J, n + 1);
    memcpy(copy, e->src, n + 1);
    char err[300];
    const char *name = NULL;
    if (e->name) { int k = (int)strlen(e->name); char *nm = js_arena(J, k + 1); memcpy(nm, e->name, k + 1); name = nm; }
    node *prog = js_parse(J, copy, n, name, false, err, sizeof err);
    if (!prog) js_throwv(J, js_mkerror(J, E_SYNTAX, strchr(err, ':') ? strchr(err, ':') + 2 : err));
    jsv r = js_run_program(J, prog);
    if (e->out) *e->out = r;
}
int js_eval_value(js *J, const char *src, const char *name, jsv *out) {
    eval_t e = {src, name, out};
    J->err[0] = 0;
    int r = run_task(J, eval_task, &e);
    js_run_jobs(J);
    return r;
}
int js_eval(js *J, const char *src, const char *name) { return js_eval_value(J, src, name, NULL); }

typedef struct { jsv fn, thisv; int argc; jsv *argv; jsv out; } call_t;
static void call_task(js *J, void *a) { call_t *c = a; c->out = js_callv(J, c->fn, c->thisv, c->argc, c->argv); }
int js_call(js *J, jsv fn, jsv thisv, int argc, jsv *argv, jsv *out) {
    call_t c = {fn, thisv, argc, argv, JSV_UNDEF};
    int r = run_task(J, call_task, &c);
    if (out) *out = c.out;
    if (J->entry == 0) js_run_jobs(J);
    return r;
}

int js_do(js *J, void (*fn)(js *J, void *ctx), void *ctx) {
    int r = run_task(J, fn, ctx);
    if (J->entry == 0) js_run_jobs(J);
    return r;
}

int js_room(js *J) {
    if (!co_cur) return 1 << 30;
    return (int)((u8 *)__builtin_frame_address(0) - js_stack_lo);
}

void js_enqueue(js *J, int kind, int state, jsv v0, jsv v1, jsv v2, jsv v3, jsv v4) {
    if (J->jobhead > 0 && J->jobhead == J->njobs) J->jobhead = J->njobs = 0;
    if (J->njobs == J->cjobs) {
        if (J->jobhead > J->cjobs / 2) {
            memmove(J->jobs, J->jobs + J->jobhead, (J->njobs - J->jobhead) * sizeof(job_t));
            J->njobs -= J->jobhead;
            J->jobhead = 0;
        } else {
            J->jobs = js_sysgrow(J, J->jobs, (J->cjobs * 2 + 64) * sizeof(job_t));
            J->cjobs = J->cjobs * 2 + 64;
        }
    }
    job_t *j = &J->jobs[J->njobs++];
    j->kind = kind;
    j->state = state;
    j->v[0] = v0; j->v[1] = v1; j->v[2] = v2; j->v[3] = v3; j->v[4] = v4;
}

void js_run_job(js *J, job_t *j);
static void jobs_task(js *J, void *a) {
    (void)a;
    while (J->jobhead < J->njobs) {
        job_t j = J->jobs[J->jobhead++];
        jtry tr;
        js_try_push(J, &tr);
        if (!js_setjmp(&tr.buf)) { js_run_job(J, &j); js_try_pop(J, &tr); }
        else { js_try_pop(J, &tr); report_exc(J, J->exc); }
    }

    for (int i = 0; i < J->nunhandled; i++) {
        promise_t *p = J->unhandled[i]->ext;
        if (p && !p->handled) {
            jsv v = p->value;
            if (v.t == JS_OBJ && v.u.o->kind == O_ERROR) report_exc(J, v);
            else {
                jtry tr;
                js_try_push(J, &tr);
                if (!js_setjmp(&tr.buf)) {
                    jsstr *s = js_tostring(J, v);
                    char b[300];
                    jsnprintf(b, sizeof b, "Uncaught (in promise) %s", s->s);
                    if (J->host.print) J->host.print(J->host.u, 2, b);
                    js_try_pop(J, &tr);
                } else js_try_pop(J, &tr);
            }
        }
    }
    J->nunhandled = 0;
}
#define TIMERS_PER_TURN 1000
#define TURN_MS 20

static void run_waiting(js *J) {
    if (J->jobhead < J->njobs || J->nunhandled) run_task(J, jobs_task, NULL);
}

static void run_timer(js *J, jtimer_t *t) {
    if (t->code) { js_eval(J, t->code->s, "timer"); return; }
    jsv args = t->args;
    int n = args.t == JS_OBJ ? args.u.o->len : 0;
    js_call(J, t->fn, JSV_UNDEF, n, n ? args.u.o->items : NULL, NULL);
}

void js_run_jobs(js *J) {
    if (J->entry) return;
    if (J->host.one_chance && J->overran) { J->ntimers = J->njobs = J->jobhead = J->nunhandled = 0; return; }
    run_waiting(J);
    if (J->in_timers) return;
    J->in_timers = true;
    double began = J->host.now ? J->host.now(J->host.u) : 0, now = began;
    for (int round = 0; round < TIMERS_PER_TURN && now - began <= TURN_MS; round++) {
        int best = -1;
        for (int i = 0; i < J->ntimers; i++) if (J->timers[i].at <= now && (best < 0 || J->timers[i].at < J->timers[best].at)) best = i;
        if (best < 0) break;
        jtimer_t t = J->timers[best];
        if (t.every > 0) J->timers[best].at = now + (t.every < 4 ? 4 : t.every);
        else J->timers[best] = J->timers[--J->ntimers];
        run_timer(J, &t);
        run_waiting(J);
        if (J->host.now) now = J->host.now(J->host.u);
    }
    J->in_timers = false;
}

double js_next_timer(js *J) {
    if (!J->ntimers) return -1;
    double now = J->host.now ? J->host.now(J->host.u) : 0, best = 1e300;
    for (int i = 0; i < J->ntimers; i++) if (J->timers[i].at < best) best = J->timers[i].at;
    return best <= now ? 0 : best - now;
}

js *js_new(js_host *h) {
    js *J = jmalloc(sizeof(js));
    if (!J) return NULL;
    memset(J, 0, sizeof *J);
    J->host = *h;
    J->limit = h->mem_limit ? h->mem_limit : 64u << 20;
    J->next_gc = 8u << 20;
    J->gc_lock = 1;
    if (h->stack_base) os_base = h->stack_base;
    jtry guard;
    js_try_push(J, &guard);
    if (js_setjmp(&guard.buf)) { js_free(J); return NULL; }
#define S(f, s) J->f = js_istr(J, s)
    S(s_length, "length"); S(s_prototype, "prototype"); S(s_constructor, "constructor"); S(s_name, "name");
    S(s_message, "message"); S(s_arguments, "arguments"); S(s_toString, "toString"); S(s_valueOf, "valueOf");
    S(s_value, "value"); S(s_done, "done"); S(s_next, "next"); S(s_get, "get"); S(s_set, "set"); S(s_then, "then");
    S(s_stack, "stack"); S(s_lastIndex, "lastIndex"); S(s_index, "index"); S(s_input, "input"); S(s_callee, "callee");
    S(s_empty, ""); S(s_writable, "writable"); S(s_enumerable, "enumerable"); S(s_configurable, "configurable");
    S(s_toJSON, "toJSON"); S(s_groups, "groups"); S(s_return, "return"); S(s_throw, "throw"); S(s_default, "default");
    S(s_cause, "cause"); S(s_errors, "errors"); S(s_status, "status"); S(s_reason, "reason");
#undef S
    js_init_lib(J);
    js_try_pop(J, &guard);
    J->gc_lock = 0;
    return J;
}

void js_free(js *J) {
    if (!J) return;
    J->gc_lock++;
    for (gch *h = J->heap, *n; h; h = n) {
        n = h->next;
        if (h->kind == G_OBJ) free_obj(J, (jsobj *)h);
    }
    while (J->cos) co_free(J->cos);
    for (large_t *l = J->large, *n; l; l = n) { n = l->next; jfree(l); }
    for (int i = 0; i < J->nregions; i++) jfree(J->regions[i]);
    for (arena_t *a = J->arenas, *n; a; a = n) { n = a->next; jfree(a); }
    jfree(J->regions);
    jfree(J->chunks);
    jfree(J->intern);
    jfree(J->timers);
    jfree(J->jobs);
    jfree(J->unhandled);
    jfree(J);
}

jsv js_get(js *J, jsv obj, const char *key) {
    if (obj.t != JS_OBJ && obj.t != JS_STR) return JSV_UNDEF;
    J->gc_lock++;
    jsv r = JSV_UNDEF;
    jtry tr;
    js_try_push(J, &tr);
    if (!js_setjmp(&tr.buf)) { r = js_getp(J, obj, js_intern(J, key, (int)strlen(key))); js_try_pop(J, &tr); }
    else js_try_pop(J, &tr);
    J->gc_lock--;
    return r;
}
void js_set(js *J, jsv obj, const char *key, jsv v) {
    if (obj.t != JS_OBJ) return;
    jtry tr;
    js_try_push(J, &tr);
    if (!js_setjmp(&tr.buf)) { js_setp(J, obj, js_intern(J, key, (int)strlen(key)), v); js_try_pop(J, &tr); }
    else js_try_pop(J, &tr);
}
jsv js_index(js *J, jsv arr, int i) {
    if (arr.t == JS_OBJ && (arr.u.o->kind == O_ARRAY || arr.u.o->kind == O_ARGS)) return i >= 0 && i < arr.u.o->len ? arr.u.o->items[i] : JSV_UNDEF;
    char b[16];
    jsnprintf(b, sizeof b, "%d", i);
    return js_get(J, arr, b);
}
int js_length(js *J, jsv arr) {
    if (arr.t == JS_OBJ && (arr.u.o->kind == O_ARRAY || arr.u.o->kind == O_ARGS)) return arr.u.o->len;
    jsv l = js_get(J, arr, "length");
    return l.t == JS_NUM ? (int)l.u.n : 0;
}
void js_push(js *J, jsv arr, jsv v) { if (arr.t == JS_OBJ && arr.u.o->kind == O_ARRAY) js_array_push(J, arr.u.o, v); }
double js_tonum(js *J, jsv v) {
    if (v.t == JS_NUM) return v.u.n;
    double r = JS_NAN;
    jtry tr;
    js_try_push(J, &tr);
    if (!js_setjmp(&tr.buf)) { r = js_tonumber(J, v); js_try_pop(J, &tr); }
    else js_try_pop(J, &tr);
    return r;
}
const char *js_tostr(js *J, jsv v) {
    if (v.t == JS_STR) return v.u.s->s;
    const char *r = "";
    jtry tr;
    js_try_push(J, &tr);
    if (!js_setjmp(&tr.buf)) { r = js_tostring(J, v)->s; js_try_pop(J, &tr); }
    else js_try_pop(J, &tr);
    return r;
}
jsv js_throw_error(js *J, const char *type, const char *msg) {
    static const char *names[] = {"Error", "TypeError", "RangeError", "SyntaxError", "ReferenceError", "EvalError", "URIError"};
    int t = 0;
    for (int i = 0; i < 7; i++) if (type && !strcmp(type, names[i])) t = i;
    js_throwv(J, js_mkerror(J, t, msg));
}
