#include "proc.h"
#include "crypto.h"
#include "sound.h"
#include "../programs/calls.h"

#define SLICE_MS 10
#define MEMORY_LIMIT (256u << 20)
#define WRITE_LIMIT (64u << 10)
#define FILE_LIMIT (16u << 20)
#define EVENTS 32
#define WINDOW_MAX 2048
#define TEXT_MAX 128
#define GRANTS 8
#define REFUSALS 3
#define LETTERS 16
#define ANY_LETTER_MS 1000
#define SEGMENTS_MAX 16
#define CODE_STEP (64u << 10)
#define CODE_STEPS 4096
#define HEAP_STEPS 1024
#define STACK_STEPS 4096

enum { RUNNING, SLEEPING, WAITING, ASKING, ENDED };
enum { READ, WRITE, LOAD };

typedef struct letter { struct letter *next; char from[NAME_ROOM]; u32 len; u8 data[]; } letter_t;

typedef struct proc {
    struct proc *next;
    frame_t regs;
    u8 fpu[FPU_STATE] __attribute__((aligned(16)));
    void *raw;
    uptr root, heap_end, code_end;
    int pid, state, result;
    bool detached;
    char name[32], args[256], may_open[GRANTS][64], asked[64];
    int refused;
    u32 pages;
    u64 used_tsc, wake;
    proc_write_fn write;
    void *ctx;
    char *input;
    u32 input_at;
    window_t *window;
    u32 *pixels;
    int width, height;
    gamma_event events[EVENTS];
    int first, count, waiting_letters;
    letter_t *letters;
} proc_t;

static proc_t *procs;
static int last_pid = 99;

static proc_t *find(int pid) {
    for (proc_t *p = procs; p; p = p->next) if (p->pid == pid) return p;
    return NULL;
}

static bool copy(proc_t *p, uptr at, void *data, usize n, int how) {
    u8 *d = data;
    while (n) {
        u8 *here = space_page(p->root, at);
        usize k = MIN(n, PAGE - (at & (PAGE - 1)));
        if (!here || (how == WRITE && !space_writable(p->root, at))) return false;
        if (how != READ) memcpy(here, d, k);
        else memcpy(d, here, k);
        at += k;
        d += k;
        n -= k;
    }
    return true;
}

static bool copy_text(proc_t *p, uptr at, char *out, int size) {
    for (int i = 0; i < size; i++) {
        if (!copy(p, at + i, &out[i], 1, READ)) return false;
        if (!out[i]) return true;
    }
    return false;
}

static void say(proc_t *p, const char *text) { if (p->write) p->write(p->ctx, text, strlen(text)); else klog("%s", text); }

static void end(proc_t *p, int result) {
    if (p->state == ENDED) return;
    p->state = ENDED;
    p->result = result;
    if (p->window) { window_t *w = p->window; p->window = NULL; w->st = NULL; wm_close_later(w); }
    space_free(p->root);
    p->root = 0;
    kfree(p->pixels);
    p->pixels = NULL;
    kfree(p->input);
    p->input = NULL;
    while (p->letters) { letter_t *l = p->letters; p->letters = l->next; kfree(l); }
}

static void stop_bad(proc_t *p) {
    char line[200];
    const char *why = "it did something the processor does not allow";
    uptr at = frame_bad_address(&p->regs);
    if (p->regs.vec == 14) why = "it used memory that does not belong to it";
    else if (p->regs.vec == 0) why = "it divided by zero";
    else if (p->regs.vec == 6) why = "it ran something that is not an instruction";
    snprintf(line, sizeof line, "%s was stopped: %s", p->name, why);
    if (p->regs.vec == 14) snprintf(line + strlen(line), sizeof line - strlen(line), " (address %llx)", (u64)at);
    strlcat(line, "\n", sizeof line);
    say(p, line);
    if (p->detached) wm_toast(line);
    end(p, 128 + (int)p->regs.vec);
}

static bool add_memory(proc_t *p, uptr from, uptr to, int flags) {
    for (uptr at = from & ~(uptr)(PAGE - 1); at < to; at += PAGE) {
        if (space_page(p->root, at)) { space_add(p->root, at, flags); continue; }
        if ((u64)(p->pages + 1) * PAGE > MEMORY_LIMIT || !memory_spare(PAGE) || !space_add(p->root, at, flags)) return false;
        p->pages++;
    }
    return true;
}

static void event_add(proc_t *p, int kind, int x, int y, int key) {
    if (p->count && kind == EVENT_MOVE) {
        gamma_event *last = &p->events[(p->first + p->count - 1) % EVENTS];
        if (last->kind == EVENT_MOVE) { last->x = x; last->y = y; return; }
    }
    if (p->count == EVENTS) return;
    p->events[(p->first + p->count++) % EVENTS] = (gamma_event){kind, x, y, key};
    if (p->state == WAITING) p->state = RUNNING;
}

static void window_paint(window_t *w, rect_t c) {
    proc_t *p = w->st;
    if (!p || !p->pixels) { gfx_fill(c.x, c.y, c.w, c.h, C_BLACK); return; }
    gfx_fill(c.x, c.y, c.w, c.h, C_FACE);
    gfx_blit(p->pixels, p->width, 0, 0, c.x, c.y, MIN(c.w, p->width), MIN(c.h, p->height));
}

static void window_mouse(window_t *w, int ev, int x, int y, int b) {
    proc_t *p = w->st;
    if (!p) return;
    if (ev == EV_DOWN || ev == EV_DBL) event_add(p, EVENT_DOWN, x, y, b);
    else if (ev == EV_UP) event_add(p, EVENT_UP, x, y, b);
    else if (ev == EV_MOVE || ev == EV_DRAG) event_add(p, EVENT_MOVE, x, y, 0);
}

static void window_key(window_t *w, key_t k) { if (w->st) event_add(w->st, EVENT_KEY, 0, 0, k.key); }

static void window_close(window_t *w) {
    proc_t *p = w->st;
    if (!p) return;
    p->window = NULL;
    end(p, 0);
}

static long open_window(proc_t *p, int w, int h, uptr title) {
    char name[64];
    if (p->window || w < 16 || h < 16 || w > WINDOW_MAX || h > WINDOW_MAX || !copy_text(p, title, name, sizeof name)) return -1;
    p->pixels = memory_spare((u64)w * h * 4) ? kmalloc_try((usize)w * h * 4) : NULL;
    if (!p->pixels) return -1;
    memset(p->pixels, 0, (usize)w * h * 4);
    p->window = wm_open(name, &ic_gplus_16, w + 2 * BORDER, h + 2 * BORDER + TITLE_H);
    if (!p->window) { kfree(p->pixels); p->pixels = NULL; return -1; }
    p->width = w;
    p->height = h;
    p->window->st = p;
    p->window->flags |= WF_FIXED;
    p->window->paint = window_paint;
    p->window->mouse = window_mouse;
    p->window->key = window_key;
    p->window->close = window_close;
    return 0;
}

static bool in_words(const char *list, const char *name) {
    int n = strlen(name);
    for (const char *at = list; *at;) {
        int k = strcspn(at, " ");
        if (k == n && !strncasecmp(at, name, n)) return true;
        while (at[k] == ' ') k++;
        at += k;
    }
    return false;
}

static bool owns(const proc_t *p, const char *name) {
    int n = strcspn(p->name, ".");
    return n && !strncasecmp(name, p->name, n) && (name[n] == '.' || name[n] == '-');
}

static bool may_open(const proc_t *p, const char *path, bool change) {
    if (!starts_with(path, "docs/")) return !change && (starts_with(path, "system/") || starts_with(path, "gplus/"));
    const char *name = path + 5;
    if (fs_private(path) || (change && fs_runs(path))) return false;
    if (owns(p, name) || in_words(p->args, name)) return true;
    for (int i = 0; i < GRANTS; i++) if (p->may_open[i][0] && !strcasecmp(p->may_open[i], name)) return true;
    return false;
}

static void permit_answer(void *ctx, bool yes) {
    proc_t *p = find((int)(uptr)ctx);
    if (!p || p->state != ASKING) return;
    p->state = RUNNING;
    if (yes) {
        memmove(p->may_open[1], p->may_open[0], sizeof p->may_open - sizeof p->may_open[0]);
        strlcpy(p->may_open[0], p->asked, sizeof p->may_open[0]);
    }
    else p->refused++;
    frame_answer(&p->regs, yes);
}

static long permit(proc_t *p, uptr path) {
    char name[96], line[TEXT_MAX];
    if (!copy_text(p, path, name, sizeof name) || !starts_with(name, "docs/") || fs_private(name) || fs_runs(name) || strlen(name) > 63) return 0;
    if (may_open(p, name, true)) return 1;
    if (p->refused >= REFUSALS) return 0;
    for (const char *s = name; *s; s++) if ((u8)*s < ' ') return 0;
    strlcpy(p->asked, name + 5, sizeof p->asked);
    snprintf(line, sizeof line, "%s wants to open \"%s\".", p->name, p->asked);
    p->state = ASKING;
    ask_first(&(question_t){.title = "Permission", .question = "May this program use your document?", .line1 = line,
        .line2 = "It could read and change it until it ends.", .yes = "Allow", .answer = permit_answer, .ctx = (void *)(uptr)p->pid});
    return 0;
}

static long load_file(proc_t *p, uptr path, uptr to, u32 max) {
    char name[96];
    if (!copy_text(p, path, name, sizeof name) || !may_open(p, name, false)) return -1;
    file_t *f = fs_find(name);
    if (!f) return -1;
    return copy(p, to, f->data, MIN(max, f->size), WRITE) ? (long)f->size : -1;
}

static long save_file(proc_t *p, uptr path, uptr from, u32 size) {
    char name[96];
    if (!copy_text(p, path, name, sizeof name) || !may_open(p, name, true) || size > FILE_LIMIT) return -1;
    char *data = memory_spare(size) ? kmalloc_try(size + 1) : NULL;
    if (!data) return -1;
    bool ok = copy(p, from, data, size, READ) && fs_write(name, data, size);
    kfree(data);
    return ok ? 0 : -1;
}

static long write_text(proc_t *p, uptr from, u32 n) {
    char part[512];
    n = MIN(n, WRITE_LIMIT);
    for (u32 done = 0; done < n;) {
        int k = MIN(n - done, sizeof part);
        if (!copy(p, from + done, part, k, READ)) return -1;
        if (p->write && !p->write(p->ctx, part, k)) return -1;
        done += k;
    }
    return n;
}

static long read_input(proc_t *p, uptr to, u32 max) {
    u32 left = p->input ? strlen(p->input + p->input_at) : 0, n = MIN(left, max);
    if (n && !copy(p, to, p->input + p->input_at, n, WRITE)) return -1;
    p->input_at += n;
    return n;
}

static long more_memory(proc_t *p, u32 n) {
    uptr from = p->heap_end, limit = USER_HIGH - STACK_ROOM;
    n = (n + PAGE - 1) & ~(PAGE - 1);
    if (!n || from >= limit || n > limit - from || !add_memory(p, from, from + n, MAP_WRITE)) return 0;
    p->heap_end = from + n;
    return (long)(p->heap_end - n - USER_LOW);
}

static long draw(proc_t *p, uptr from) {
    if (!p->window || !copy(p, from, p->pixels, (usize)p->width * p->height * 4, READ)) return -1;
    wm_invalidate(wm_content(p->window));
    return 0;
}

static long next_event(proc_t *p, uptr to, u32 wait_ms) {
    if (!p->count) {
        if (wait_ms) { p->state = WAITING; p->wake = wait_ms == WAIT_FOREVER ? 0 : now_ms() + wait_ms; }
        return 0;
    }
    gamma_event e = p->events[p->first];
    p->first = (p->first + 1) % EVENTS;
    p->count--;
    return copy(p, to, &e, sizeof e, WRITE) ? 1 : -1;
}

static long give_random(proc_t *p, uptr to, u32 n) {
    u8 bytes[64];
    if (n > sizeof bytes) return -1;
    rng_bytes(bytes, n);
    return copy(p, to, bytes, n, WRITE) ? (long)n : -1;
}

static long send_letter(proc_t *p, uptr to, uptr from, u32 n) {
    char name[NAME_ROOM];
    proc_t *t = procs;
    if (n > LETTER_ROOM || !copy_text(p, to, name, sizeof name)) return -1;
    while (t && (t->state == ENDED || strcasecmp(t->name, name))) t = t->next;
    if (!t || t->waiting_letters == LETTERS || !memory_spare(sizeof(letter_t) + n)) return -1;
    letter_t *l = kmalloc_try(sizeof *l + n), **last = &t->letters;
    if (!l) return -1;
    if (!copy(p, from, l->data, n, READ)) { kfree(l); return -1; }
    l->next = NULL;
    l->len = n;
    strlcpy(l->from, p->name, sizeof l->from);
    while (*last) last = &(*last)->next;
    *last = l;
    t->waiting_letters++;
    if (t->state == WAITING) t->state = RUNNING;
    return 0;
}

static long take_letter(proc_t *p, uptr from, uptr to, u32 room) {
    letter_t *l = p->letters;
    if (!l) { p->state = WAITING; p->wake = now_ms() + ANY_LETTER_MS; return -1; }
    u32 n = MIN(l->len, room);
    bool ok = copy(p, from, l->from, sizeof l->from, WRITE) && copy(p, to, l->data, n, WRITE);
    p->letters = l->next;
    p->waiting_letters--;
    kfree(l);
    return ok ? (long)n : -1;
}

static long call(proc_t *p, int what, uptr a, uptr b, uptr c) {
    switch (what) {
    case CALL_EXIT: end(p, (int)a); return 0;
    case CALL_WRITE: return write_text(p, a, (u32)b);
    case CALL_READ: return read_input(p, a, (u32)b);
    case CALL_TIME: return (long)(now_ms() & 0x7FFFFFFF);
    case CALL_SLEEP: p->state = SLEEPING; p->wake = now_ms() + (u32)a; return 0;
    case CALL_MEMORY: return more_memory(p, (u32)a);
    case CALL_LOAD: return load_file(p, a, b, (u32)c);
    case CALL_SAVE: return save_file(p, a, b, (u32)c);
    case CALL_WINDOW: return open_window(p, (int)a, (int)b, c);
    case CALL_DRAW: return draw(p, a);
    case CALL_EVENT: return next_event(p, a, (u32)b);
    case CALL_PERMIT: return permit(p, a);
    case CALL_SEND: return send_letter(p, a, b, (u32)c);
    case CALL_RECEIVE: return take_letter(p, a, b, (u32)c);
    case CALL_TONE: return sound_tone((int)a, (int)b) ? 0 : -1;
    case CALL_RANDOM: return give_random(p, a, (u32)b);
    case CALL_ARGS: return copy(p, a, p->args, MIN((u32)b, strlen(p->args) + 1), WRITE) ? (long)strlen(p->args) : -1;
    }
    return -1;
}

static void run(proc_t *p) {
    u64 began = now_ms();
    while (p->state == RUNNING && now_ms() - began < SLICE_MS) {
        u64 t = rdtsc();
        cpu_user_run(&p->regs, p->root, p->fpu, p->code_end);
        p->used_tsc += rdtsc() - t;
        if (p->regs.vec < 32) { stop_bad(p); return; }
        if (p->regs.vec != VEC_CALL) return;
        uptr a[3];
        int what = frame_call(&p->regs, a);
        frame_answer(&p->regs, call(p, what, a[0], a[1], a[2]));
    }
}

static void sweep(void) {
    for (proc_t **at = &procs; *at;) {
        proc_t *p = *at;
        if (p->state != ENDED || !p->detached) { at = &p->next; continue; }
        *at = p->next;
        kfree(p->raw);
    }
}

void proc_turn(void) {
    static bool inside;
    if (inside || !procs) return;
    inside = true;
    u64 now = now_ms();
    for (proc_t *p = procs; p; p = p->next) {
        if ((p->state == SLEEPING || p->state == WAITING) && p->wake && now >= p->wake) p->state = RUNNING;
        if (p->state == RUNNING) run(p);
    }
    sweep();
    inside = false;
}

bool proc_busy(void) {
    u64 now = now_ms();
    for (proc_t *p = procs; p; p = p->next) if (p->state == RUNNING || ((p->state == SLEEPING || p->state == WAITING) && p->wake && now + 5 >= p->wake)) return true;
    return false;
}

typedef struct __attribute__((packed)) {
    u8 magic[4], bits, order, version, abi[9];
    u16 type, machine;
    u32 version2;
    uptr entry, headers, sections;
    u32 flags;
    u16 size, header_size, header_count;
} elf_t;

#if GAMMA_BITS == 64
typedef struct { u32 kind, flags; u64 offset, at, unused, in_file, in_memory, align; } segment_t;
#define ELF_BITS 2
#else
typedef struct { u32 kind, offset, at, unused, in_file, in_memory, flags, align; } segment_t;
#define ELF_BITS 1
#endif
#define SEGMENT_LOAD 1
#define SEGMENT_MOVES 2
#define FIXED_PROGRAM 2
#define MOVABLE_PROGRAM 3
#define MOVES_AT (GAMMA_BITS == 64 ? 7 : 17)
#define MOVES_SIZE (MOVES_AT + 1)
#define SEGMENT_RUN 1
#define SEGMENT_WRITE 2

typedef struct { uptr at, info; } move_t;
typedef struct { uptr kind, value; } note_t;
#define MOVE_SIZE (GAMMA_BITS == 64 ? 24 : 8)

static u32 chance(u32 below) {
    u32 r;
    rng_bytes((u8 *)&r, sizeof r);
    return r % below;
}

static bool move_addresses(proc_t *p, const segment_t *s, uptr by) {
    uptr list = 0, size = 0;
    for (uptr i = 0; i + sizeof(note_t) <= s->in_file; i += sizeof(note_t)) {
        note_t note;
        if (!copy(p, by + s->at + i, &note, sizeof note, READ)) return false;
        if (note.kind == MOVES_AT) list = note.value;
        if (note.kind == MOVES_SIZE) size = note.value;
    }
    for (uptr i = 0; i + MOVE_SIZE <= size; i += MOVE_SIZE) {
        move_t m;
        uptr value;
        if (!copy(p, by + list + i, &m, sizeof m, READ) || (GAMMA_BITS == 64 ? (u32)m.info : m.info & 255) != MOVE_KIND) return false;
        if (!copy(p, GAMMA_BITS == 64 ? by + list + i + sizeof m : by + m.at, &value, sizeof value, READ)) return false;
        value += by;
        if (!copy(p, by + m.at, &value, sizeof value, LOAD)) return false;
    }
    return true;
}

static bool pages_meet(const segment_t *a, const segment_t *b) {
    return a->at / PAGE <= (b->at + b->in_memory - 1) / PAGE && b->at / PAGE <= (a->at + a->in_memory - 1) / PAGE;
}

static const char *load_image(proc_t *p, const u8 *image, u32 size) {
    const elf_t *e = (const elf_t *)image;
    if (size < sizeof *e || memcmp(e->magic, "\x7F" "ELF", 4) || e->bits != ELF_BITS || e->machine != PROGRAM_MACHINE || (e->type != FIXED_PROGRAM && e->type != MOVABLE_PROGRAM) || e->header_size != sizeof(segment_t))
        return "this is not a program for this edition of Gamma 2";
    if (e->headers > size || e->header_count > SEGMENTS_MAX || (size - e->headers) / sizeof(segment_t) < e->header_count) return "the program file is damaged";
    const segment_t *first = (const segment_t *)(image + e->headers), *moves = NULL;
    uptr by = e->type == MOVABLE_PROGRAM ? (uptr)(USER_LOW + (u64)chance(CODE_STEPS) * CODE_STEP) : 0, last = USER_HIGH - STACK_ROOM;
    for (const segment_t *s = first; s < first + e->header_count; s++) {
        if (s->kind == SEGMENT_MOVES) moves = s;
        if (s->kind != SEGMENT_LOAD || !s->in_memory) continue;
        uptr at = by + s->at;
        if (s->offset > size || s->in_file > size - s->offset || s->in_file > s->in_memory) return "the program file is damaged";
        if (s->at > USER_HIGH || at < USER_LOW || at >= last || s->in_memory > MEMORY_LIMIT || s->in_memory > last - at) return "the program wants memory it cannot have";
        int flags = (s->flags & SEGMENT_RUN ? MAP_RUN : 0) | (s->flags & SEGMENT_WRITE ? MAP_WRITE : 0);
        if (flags == (MAP_RUN | MAP_WRITE)) return "it has code that could change itself";
        for (const segment_t *o = first; o < s; o++)
            if (o->kind == SEGMENT_LOAD && o->in_memory && ((o->flags ^ s->flags) & (SEGMENT_RUN | SEGMENT_WRITE)) && pages_meet(o, s)) return "it mixes code and data in one place";
        if (!add_memory(p, at, at + s->in_memory, flags)) return "there is not enough memory";
        if (!copy(p, at, (void *)(image + s->offset), s->in_file, LOAD)) return "the program file is damaged";
        if (flags & MAP_RUN) {
            for (uptr page = at & ~(uptr)(PAGE - 1); page < at + s->in_memory; page += PAGE) code_ready(space_page(p->root, page));
            p->code_end = MAX(p->code_end, at + s->in_memory);
        }
        p->heap_end = MAX(p->heap_end, (at + s->in_memory + PAGE - 1) & ~(uptr)(PAGE - 1));
    }
    uptr entry = by + e->entry;
    if (entry < USER_LOW || entry >= p->code_end) return "the program file is damaged";
    if (by && moves && !move_addresses(p, moves, by)) return "the program file is damaged";
    for (const segment_t *s = first; GAMMA_BITS == 32 && s < first + e->header_count; s++)
        if (s->kind == SEGMENT_LOAD && s->in_memory && s->flags & SEGMENT_WRITE && by + s->at < p->code_end) return "its data lies before its code";
    p->heap_end += PAGE * (1 + chance(HEAP_STEPS));
    uptr top = USER_HIGH - PAGE * chance(STACK_STEPS);
    if (!add_memory(p, top - USER_STACK, top, MAP_WRITE)) return "there is not enough memory";
    frame_start(&p->regs, p->fpu, entry, top - 64);
    return NULL;
}

int proc_start(const proc_start_t *s, char *why, int n) {
    if (!paging_ready()) { strlcpy(why, "this processor cannot run programs safely", n); return 0; }
    void *raw = kmalloc_try(sizeof(proc_t) + 16);
    if (!raw) { strlcpy(why, "there is not enough memory", n); return 0; }
    proc_t *p = (proc_t *)(((uptr)raw + 15) & ~(uptr)15);
    memset(p, 0, sizeof *p);
    p->raw = raw;
    p->root = space_new();
    const char *bad = p->root ? load_image(p, s->image, s->size) : "there is not enough memory";
    if (bad) {
        strlcpy(why, bad, n);
        space_free(p->root);
        kfree(raw);
        return 0;
    }
    strlcpy(p->name, s->name, sizeof p->name);
    strlcpy(p->args, s->args ? s->args : "", sizeof p->args);
    p->input = s->input ? strdup(s->input) : NULL;
    p->write = s->write;
    p->ctx = s->ctx;
    p->pid = ++last_pid;
    p->next = procs;
    procs = p;
    return p->pid;
}

void proc_forget(int pid) {
    proc_t *p = find(pid);
    if (p) p->detached = true;
}

bool proc_alive(int pid) { proc_t *p = find(pid); return p && p->state != ENDED; }
int proc_result(int pid) { proc_t *p = find(pid); return p ? p->result : -1; }

void proc_detach(int pid) {
    proc_t *p = find(pid);
    if (!p) return;
    p->detached = true;
    p->write = NULL;
    p->ctx = NULL;
}

bool proc_stop(int pid) {
    proc_t *p = find(pid);
    if (!p || p->state == ENDED) return false;
    end(p, 130);
    return true;
}

bool proc_info(int i, proc_info_t *out) {
    for (proc_t *p = procs; p; p = p->next) {
        if (p->state == ENDED || i--) continue;
        out->pid = p->pid;
        out->pages = p->pages;
        out->used_ms = p->used_tsc / boot.tsc_per_ms;
        out->waiting = p->state != RUNNING;
        strlcpy(out->name, p->name, sizeof out->name);
        return true;
    }
    return false;
}

void proc_open(const char *path) {
    char why[TEXT_MAX], line[TEXT_MAX * 2];
    file_t *f = fs_find(path);
    if (!f) return;
    proc_start_t s = {.name = f->name, .image = (u8 *)f->data, .size = f->size};
    int pid = proc_start(&s, why, sizeof why);
    if (pid) { proc_detach(pid); return; }
    snprintf(line, sizeof line, "%s cannot start: %s", f->name, why);
    wm_toast(line);
}
