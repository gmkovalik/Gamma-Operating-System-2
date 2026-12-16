#include "store.h"
#include "gamma.h"
#include "accounts.h"
#include "service.h"
#include "vfs.h"
#include "proc.h"
#include "usb.h"
#include "acpi.h"
#include "sound.h"
#include "wifi.h"
#include "drivers.h"
#include "install.h"

typedef struct { char *s; int len, cap; } sb_t;
#define TEXT_LIMIT (16 << 20)
#define NAME_MAX_LOOK 300
static bool sb_put(sb_t *b, const char *s, int n) {
    if (n <= 0) return true;
    if (n > TEXT_LIMIT - b->len || !memory_spare(((u64)b->len + n) * 2)) return false;
    if (b->len + n + 1 > b->cap) { b->cap = (b->len + n + 1) * 2 + 64; b->s = krealloc(b->s, b->cap); }
    memcpy(b->s + b->len, s, n);
    b->len += n;
    b->s[b->len] = 0;
    return true;
}
static void sb_puts(sb_t *b, const char *s) { sb_put(b, s, strlen(s)); }
static void sb_putc(sb_t *b, char c) { sb_put(b, &c, 1); }
static const char *sb_str(sb_t *b) { return b->s ? b->s : ""; }
static void sb_free(sb_t *b) { kfree(b->s); b->s = NULL; b->len = b->cap = 0; }

#define T_LINES 600
#define C_TXT 0xC8C8C8
#define C_ERR 0xFF7070
#define C_PROMPT 0x8FB4FF
#define C_HI 0xFFFFFF

typedef struct sh sh_t;
typedef struct term {
    window_t *w;
    struct { char *s; u32 c; } lines[T_LINES];
    int n, scroll;
    lineedit_t in;
    char *hist[64];
    int nhist, hpos;
    sh_t *sh;
    int busy;
    bool stop;
} term_t;

static void term_add(term_t *t, const char *s, int len, u32 c) {
    int cols = 120;
    if (t->w) cols = MAX(20, (wm_content(t->w).w - 16) / font_glyph(&font_mono, 'm')->adv);
    do {
        int k = MIN(len, cols);
        if (t->n == T_LINES) { kfree(t->lines[0].s); memmove(t->lines, t->lines + 1, sizeof(t->lines[0]) * (T_LINES - 1)); t->n--; }
        t->lines[t->n].s = strndup(s, k);
        t->lines[t->n].c = c;
        t->n++;
        s += k; len -= k;
    } while (len > 0);
    t->scroll = 0;
}
static void term_write(term_t *t, const char *s, u32 c) {
    if (!t || !*s) return;
#ifdef TEST_COMMANDS
    serial_text(s);
#endif
    for (;;) {
        const char *nl = strchr(s, '\n');
        if (!nl) { term_add(t, s, strlen(s), c); break; }
        term_add(t, s, (int)(nl - s), c);
        s = nl + 1;
        if (!*s) break;
    }
    if (t->w) wm_invalidate_win(t->w);
}

#define MAXV 96
#define MAX_NESTING 60
#define MAX_RUNNING 600
#define MAX_FUNCTIONS 32
typedef struct gnode gnode;
typedef struct { char name[32]; char *val; } kv_t;
typedef struct { char name[32]; gnode *body; } fn_t;

struct sh {
    term_t *t;
    char cwd[16];
    kv_t vars[MAXV]; int nvars;
    kv_t alias[48]; int nalias;
    fn_t fns[MAX_FUNCTIONS]; int nfns;
    char *args[10]; int nargs;
    int status;
    int depth, running, sums;
    sb_t *errs;
    bool exit_req, brk, cont;
    sb_t *top;
};

static const char *getvar(sh_t *sh, const char *name) {
    for (int i = 0; i < sh->nvars; i++) if (!strcmp(sh->vars[i].name, name)) return sh->vars[i].val;
    return NULL;
}
static const char *var_text(sh_t *sh, const char *name) { const char *v = getvar(sh, name); return v ? v : ""; }
static void setvar(sh_t *sh, const char *name, const char *val) {
    for (int i = 0; i < sh->nvars; i++) if (!strcmp(sh->vars[i].name, name)) { kfree(sh->vars[i].val); sh->vars[i].val = strdup(val); return; }
    if (sh->nvars == MAXV) return;
    strlcpy(sh->vars[sh->nvars].name, name, 32);
    sh->vars[sh->nvars++].val = strdup(val);
}
static void unsetvar(sh_t *sh, const char *name) {
    for (int i = 0; i < sh->nvars; i++)
        if (!strcmp(sh->vars[i].name, name)) { kfree(sh->vars[i].val); sh->vars[i] = sh->vars[--sh->nvars]; return; }
}
static const char *getalias(sh_t *sh, const char *n) {
    for (int i = 0; i < sh->nalias; i++) if (!strcmp(sh->alias[i].name, n)) return sh->alias[i].val;
    return NULL;
}
static void setalias(sh_t *sh, const char *n, const char *v) {
    for (int i = 0; i < sh->nalias; i++) if (!strcmp(sh->alias[i].name, n)) { kfree(sh->alias[i].val); sh->alias[i].val = strdup(v); return; }
    if (sh->nalias == 48) return;
    strlcpy(sh->alias[sh->nalias].name, n, 32);
    sh->alias[sh->nalias++].val = strdup(v);
}

enum { P_NONE, P_ROOT, P_DIR, P_FILE };
static const char *const dirs[3] = {"docs", "system", "gplus"};

static int resolve(sh_t *sh, const char *path, char *dir, char *file) {
    char comp[4][64];
    int nc = 0;
    if (path[0] == '~') { strlcpy(comp[nc++], "docs", 64); path++; }
    else if (path[0] != '/' && sh->cwd[0]) strlcpy(comp[nc++], sh->cwd, 64);
    while (*path) {
        while (*path == '/') path++;
        if (!*path) break;
        char part[64];
        int k = 0;
        while (*path && *path != '/' && k < 63) part[k++] = *path++;
        part[k] = 0;
        if (!strcmp(part, ".")) continue;
        if (!strcmp(part, "..")) { if (nc) nc--; continue; }
        if (nc == 4) return P_NONE;
        strlcpy(comp[nc++], part, 64);
    }
    if (nc == 0) return P_ROOT;
    int d = -1;
    for (int i = 0; i < 3; i++) if (!strcmp(comp[0], dirs[i])) d = i;
    if (d < 0 || nc > 2) return P_NONE;
    strlcpy(dir, dirs[d], 16);
    if (nc == 1) return P_DIR;
    snprintf(file, 96, "%s/%s", dirs[d], comp[1]);
    return P_FILE;
}
static int folder_id(const char *dir) { return !strcmp(dir, "system") ? FS_SYSTEM : !strcmp(dir, "gplus") ? FS_GPLUS : FS_DOCS; }
static file_t *open_file(sh_t *sh, const char *path) {
    char d[16], f[96];
    if (resolve(sh, path, d, f) != P_FILE) return NULL;
    return fs_find(f);
}

static bool wild(const char *p, const char *s) {
    if (!*p) return !*s;
    if (*p == '*') { for (;;) { if (wild(p + 1, s)) return true; if (!*s++) return false; } }
    if (!*s) return false;
    if (*p == '?' || tolower(*p) == tolower(*s)) return wild(p + 1, s + 1);
    return false;
}

static bool re_here(const char *re, const char *s, bool ic);
static bool re_star(char c, const char *re, const char *s, bool ic) {
    do { if (re_here(re, s, ic)) return true; } while (*s && (*s++ == c || c == '.' || (ic && tolower(s[-1]) == tolower(c))));
    return false;
}
static bool re_here(const char *re, const char *s, bool ic) {
    if (!re[0]) return true;
    if (re[1] == '*') return re_star(re[0], re + 2, s, ic);
    if (re[0] == '$' && !re[1]) return !*s;
    if (*s && (re[0] == '.' || re[0] == *s || (ic && tolower(re[0]) == tolower(*s)))) return re_here(re + 1, s + 1, ic);
    return false;
}
static bool re_match(const char *re, const char *s, bool ic) {
    if (re[0] == '^') return re_here(re + 1, s, ic);
    do { if (re_here(re, s, ic)) return true; } while (*s++);
    return false;
}

enum { TK_WORD, TK_PIPE, TK_OR, TK_AND, TK_SEMI, TK_AMP, TK_GT, TK_GTGT, TK_LT, TK_ERR, TK_ERRADD, TK_ERROUT, TK_LP, TK_RP, TK_END };
typedef struct { int t; char *w; } tk_t;
typedef struct { tk_t *v; int n, cap, pos; } toks_t;

static void tk_add(toks_t *ts, int t, const char *w, int n) {
    if (ts->n + 1 >= ts->cap) { ts->cap = ts->cap ? ts->cap * 2 : 64; ts->v = krealloc(ts->v, sizeof(tk_t) * ts->cap); }
    ts->v[ts->n].t = t;
    ts->v[ts->n].w = w ? strndup(w, n) : NULL;
    ts->n++;
}
static void tk_free(toks_t *ts) { for (int i = 0; i < ts->n; i++) kfree(ts->v[i].w); kfree(ts->v); memset(ts, 0, sizeof *ts); }

static const char *tokenize(const char *s, toks_t *ts) {
    for (;;) {
        while (*s == ' ' || *s == '\t' || *s == '\r') s++;
        if (!*s) break;
        if (*s == '#') { while (*s && *s != '\n') s++; continue; }
        if (*s == '\n') { tk_add(ts, TK_SEMI, NULL, 0); s++; continue; }
        if (s[0] == '|' && s[1] == '|') { tk_add(ts, TK_OR, NULL, 0); s += 2; continue; }
        if (s[0] == '&' && s[1] == '&') { tk_add(ts, TK_AND, NULL, 0); s += 2; continue; }
        if (s[0] == '>' && s[1] == '>') { tk_add(ts, TK_GTGT, NULL, 0); s += 2; continue; }
        if (s[0] == '2' && s[1] == '>') {
            s += 2;
            if (s[0] == '&' && s[1] == '1') { tk_add(ts, TK_ERROUT, NULL, 0); s += 2; }
            else if (*s == '>') { tk_add(ts, TK_ERRADD, NULL, 0); s++; }
            else tk_add(ts, TK_ERR, NULL, 0);
            continue;
        }
        if (strchr("|;&><()", *s)) {
            int t = *s == '|' ? TK_PIPE : *s == ';' ? TK_SEMI : *s == '&' ? TK_AMP : *s == '>' ? TK_GT : *s == '<' ? TK_LT : *s == '(' ? TK_LP : TK_RP;
            tk_add(ts, t, NULL, 0);
            s++;
            continue;
        }
        const char *st = s;
        while (*s && !strchr(" \t\r\n|;&<>()", *s)) {
            if (*s == '\'') { s++; while (*s && *s != '\'') s++; if (!*s) return "a ' quote is not closed"; s++; }
            else if (*s == '"') { s++; while (*s && *s != '"') { if (*s == '\\' && s[1]) s++; s++; } if (!*s) return "a \" quote is not closed"; s++; }
            else if (*s == '\\' && s[1]) s += 2;
            else if (s[0] == '$' && s[1] == '(') {
                int depth = 0;
                s++;
                do { if (*s == '(') depth++; else if (*s == ')') depth--; s++; } while (*s && depth);
                if (depth) return "a $( is not closed";
            } else s++;
        }
        tk_add(ts, TK_WORD, st, (int)(s - st));
    }
    tk_add(ts, TK_END, NULL, 0);
    return NULL;
}

enum { G_SIMPLE, G_PIPE, G_AND, G_OR, G_SEQ, G_IF, G_FOR, G_WHILE, G_UNTIL, G_FUNC, G_GROUP };
typedef struct { int t; char *w; } redir_t;
struct gnode {
    int k;
    gnode *a, *b, *c;
    char **words; int nw;
    redir_t r[4]; int nr;
    char *name;
    int users;
};

static gnode *gn(int k) { gnode *n = kcalloc(sizeof(gnode)); n->k = k; return n; }
static void gfree(gnode *n) {
    while (n) {
        if (n->users) { n->users--; return; }
        gnode *next = n->k == G_SEQ ? n->b : NULL;
        if (!next) gfree(n->b);
        gfree(n->a); gfree(n->c);
        for (int i = 0; i < n->nw; i++) kfree(n->words[i]);
        kfree(n->words);
        for (int i = 0; i < n->nr; i++) kfree(n->r[i].w);
        kfree(n->name);
        kfree(n);
        n = next;
    }
}

typedef struct { sh_t *sh; toks_t *ts; char err[128]; int alias_depth, nesting; } ps_t;
static tk_t *pk(ps_t *p) { return &p->ts->v[p->ts->pos]; }
static bool is_word(ps_t *p, const char *w) { return pk(p)->t == TK_WORD && !strcmp(pk(p)->w, w); }
static void skip_semis(ps_t *p) { while (pk(p)->t == TK_SEMI) p->ts->pos++; }
static gnode *p_list(ps_t *p, const char *const *stop);

static bool expect_word(ps_t *p, const char *w) {
    skip_semis(p);
    if (is_word(p, w)) { p->ts->pos++; return true; }
    if (!p->err[0]) snprintf(p->err, sizeof p->err, "'%s' is missing", w);
    return false;
}

static gnode *p_command_inner(ps_t *p);
static gnode *p_command(ps_t *p) {
    if (++p->nesting > MAX_NESTING) strlcpy(p->err, "too many blocks inside each other", sizeof p->err);
    gnode *n = p_command_inner(p);
    p->nesting--;
    return n;
}
static gnode *p_command_inner(ps_t *p) {
    if (p->err[0]) return NULL;
    tk_t *t = pk(p);
    if (t->t == TK_WORD) {
        if (!strcmp(t->w, "if")) {
            p->ts->pos++;
            static const char *const s1[] = {"then", 0}, *const s2[] = {"elif", "else", "fi", 0};
            gnode *n = gn(G_IF), *cur = n;
            cur->a = p_list(p, s1);
            if (!expect_word(p, "then")) return n;
            cur->b = p_list(p, s2);
            while (is_word(p, "elif")) {
                p->ts->pos++;
                gnode *e = gn(G_IF);
                cur->c = e; cur = e;
                cur->a = p_list(p, s1);
                if (!expect_word(p, "then")) return n;
                cur->b = p_list(p, s2);
            }
            if (is_word(p, "else")) { p->ts->pos++; static const char *const s3[] = {"fi", 0}; cur->c = p_list(p, s3); }
            expect_word(p, "fi");
            return n;
        }
        if (!strcmp(t->w, "for")) {
            p->ts->pos++;
            gnode *n = gn(G_FOR);
            if (pk(p)->t != TK_WORD) { strlcpy(p->err, "for needs a name", sizeof p->err); return n; }
            n->name = strdup(pk(p)->w);
            p->ts->pos++;
            n->words = kcalloc(sizeof(char *) * 256);
            if (is_word(p, "in")) {
                p->ts->pos++;
                while (pk(p)->t == TK_WORD && n->nw < 255) n->words[n->nw++] = strdup(pk(p)->w), p->ts->pos++;
            } else n->words[n->nw++] = strdup("\"$@\"");
            static const char *const s[] = {"done", 0};
            if (!expect_word(p, "do")) return n;
            n->a = p_list(p, s);
            expect_word(p, "done");
            return n;
        }
        if (!strcmp(t->w, "while") || !strcmp(t->w, "until")) {
            gnode *n = gn(t->w[0] == 'w' ? G_WHILE : G_UNTIL);
            p->ts->pos++;
            static const char *const s1[] = {"do", 0}, *const s2[] = {"done", 0};
            n->a = p_list(p, s1);
            if (!expect_word(p, "do")) return n;
            n->b = p_list(p, s2);
            expect_word(p, "done");
            return n;
        }
        if (!strcmp(t->w, "{")) {
            p->ts->pos++;
            static const char *const s[] = {"}", 0};
            gnode *n = gn(G_GROUP);
            n->a = p_list(p, s);
            expect_word(p, "}");
            return n;
        }
        bool kwf = !strcmp(t->w, "function") && p->ts->v[p->ts->pos + 1].t == TK_WORD;
        if (kwf || (p->ts->v[p->ts->pos + 1].t == TK_LP && p->ts->v[p->ts->pos + 2].t == TK_RP)) {
            if (kwf) p->ts->pos++;
            gnode *n = gn(G_FUNC);
            n->name = strdup(pk(p)->w);
            p->ts->pos++;
            if (pk(p)->t == TK_LP) p->ts->pos += 2;
            skip_semis(p);
            if (!is_word(p, "{")) { strlcpy(p->err, "a function body starts with {", sizeof p->err); return n; }
            n->a = p_command(p);
            return n;
        }
        const char *al = getalias(p->sh, t->w);
        if (al && p->alias_depth < 8) {
            toks_t sub = {0};
            const char *e = tokenize(al, &sub);
            if (e || sub.n < 2) {
                snprintf(p->err, sizeof p->err, "the alias %s is not a command: %s", t->w, e ? e : "it is empty");
                tk_free(&sub);
                return NULL;
            }
            sub.n--;
            kfree(sub.v[sub.n].w);
            toks_t *ts = p->ts;
            int extra = sub.n - 1;
            if (ts->n + extra + 1 >= ts->cap) { ts->cap = ts->n + extra + 64; ts->v = krealloc(ts->v, sizeof(tk_t) * ts->cap); }
            kfree(ts->v[ts->pos].w);
            memmove(ts->v + ts->pos + sub.n, ts->v + ts->pos + 1, sizeof(tk_t) * (ts->n - ts->pos - 1));
            memcpy(ts->v + ts->pos, sub.v, sizeof(tk_t) * sub.n);
            ts->n += extra;
            kfree(sub.v);
            p->alias_depth++;
            gnode *r = p_command(p);
            p->alias_depth--;
            return r;
        }
    }
    gnode *n = gn(G_SIMPLE);
    n->words = kcalloc(sizeof(char *) * 64);
    for (;;) {
        t = pk(p);
        if (t->t == TK_WORD && n->nw < 63) { n->words[n->nw++] = strdup(t->w); p->ts->pos++; }
        else if ((t->t == TK_GT || t->t == TK_GTGT || t->t == TK_LT || t->t == TK_ERR || t->t == TK_ERRADD || t->t == TK_ERROUT) && n->nr < 4) {
            p->ts->pos++;
            if (t->t == TK_ERROUT) { n->r[n->nr++].t = TK_ERROUT; continue; }
            if (pk(p)->t != TK_WORD) { strlcpy(p->err, "a file name is missing after > or <", sizeof p->err); return n; }
            n->r[n->nr].t = t->t;
            n->r[n->nr++].w = strdup(pk(p)->w);
            p->ts->pos++;
        } else break;
    }
    if (!n->nw && !n->nr) {
        if (!p->err[0]) snprintf(p->err, sizeof p->err, "unexpected %s", t->t == TK_END ? "end of line" : t->t == TK_PIPE ? "|" : t->t == TK_RP ? ")" : "symbol");
    }
    return n;
}

static void p_redirs(ps_t *p, gnode *n) {
    if (!n || n->k == G_SIMPLE) return;
    while (!p->err[0] && n->nr < 4 && (pk(p)->t == TK_GT || pk(p)->t == TK_GTGT || pk(p)->t == TK_LT)) {
        int t = pk(p)->t;
        p->ts->pos++;
        if (pk(p)->t != TK_WORD) { strlcpy(p->err, "a file name is missing after > or <", sizeof p->err); return; }
        n->r[n->nr].t = t;
        n->r[n->nr++].w = strdup(pk(p)->w);
        p->ts->pos++;
    }
}
static gnode *p_cmd_r(ps_t *p) { gnode *n = p_command(p); p_redirs(p, n); return n; }
static gnode *p_pipeline(ps_t *p) {
    gnode *l = p_cmd_r(p);
    while (!p->err[0] && pk(p)->t == TK_PIPE) {
        p->ts->pos++;
        skip_semis(p);
        gnode *n = gn(G_PIPE);
        n->a = l; n->b = p_cmd_r(p);
        l = n;
    }
    return l;
}
static gnode *p_andor(ps_t *p) {
    gnode *l = p_pipeline(p);
    while (!p->err[0] && (pk(p)->t == TK_AND || pk(p)->t == TK_OR)) {
        int k = pk(p)->t == TK_AND ? G_AND : G_OR;
        p->ts->pos++;
        skip_semis(p);
        gnode *n = gn(k);
        n->a = l; n->b = p_pipeline(p);
        l = n;
    }
    return l;
}
static bool at_stop(ps_t *p, const char *const *stop) {
    if (pk(p)->t == TK_END) return true;
    if (stop && pk(p)->t == TK_WORD) for (int i = 0; stop[i]; i++) if (!strcmp(pk(p)->w, stop[i])) return true;
    return false;
}
static gnode *p_list(ps_t *p, const char *const *stop) {
    gnode *head = NULL, **last = &head;
    skip_semis(p);
    while (!p->err[0] && !at_stop(p, stop)) {
        gnode *c = p_andor(p);
        if (pk(p)->t == TK_AMP && !p->err[0]) strlcpy(p->err, "& does not work: commands cannot run in the background yet", sizeof p->err);
        if (*last) {
            gnode *s = gn(G_SEQ);
            s->a = *last;
            *last = s;
            last = &s->b;
        }
        *last = c;
        if (pk(p)->t == TK_SEMI) skip_semis(p);
        else if (!at_stop(p, stop) && !p->err[0]) { strlcpy(p->err, "unexpected symbol", sizeof p->err); break; }
    }
    if (stop && pk(p)->t == TK_END && !p->err[0]) snprintf(p->err, sizeof p->err, "'%s' is missing", stop[0]);
    return head;
}

static int run_line(sh_t *sh, const char *line, const char *in, sb_t *out);
static i64 arith(sh_t *sh, const char **s, bool *ok);

static void add_var(sh_t *sh, sb_t *b, const char *name) {
    char num[24];
    if (!strcmp(name, "?")) { snprintf(num, sizeof num, "%d", sh->status); sb_puts(b, num); return; }
    if (!strcmp(name, "#")) { snprintf(num, sizeof num, "%d", sh->nargs); sb_puts(b, num); return; }
    if (!strcmp(name, "RANDOM")) { snprintf(num, sizeof num, "%u", (u32)(rdtsc() >> 4) % 32768); sb_puts(b, num); return; }
    if (!strcmp(name, "@") || !strcmp(name, "*")) {
        for (int i = 1; i <= sh->nargs; i++) { if (i > 1) sb_putc(b, ' '); sb_puts(b, sh->args[i] ? sh->args[i] : ""); }
        return;
    }
    if (isdigit(name[0]) && !name[1]) { int i = name[0] - '0'; if (i <= sh->nargs && sh->args[i]) sb_puts(b, sh->args[i]); return; }
    const char *v = getvar(sh, name);
    if (v) sb_puts(b, v);
}

static const char *dollar(sh_t *sh, const char *s, sb_t *b);
static const char *dollar(sh_t *sh, const char *s, sb_t *b) {
    s++;
    if (s[0] == '(' && s[1] == '(') {
        const char *st = s + 2;
        int depth = 2;
        s += 2;
        while (*s && depth) { if (*s == '(') depth++; else if (*s == ')') depth--; s++; }
        char *expr = strndup(st, (int)(s - st) - 2);
        const char *e = expr;
        bool ok = true;
        i64 v = arith(sh, &e, &ok);
        char num[24];
        snprintf(num, sizeof num, "%lld", v);
        sb_puts(b, ok ? num : "0");
        kfree(expr);
        return s;
    }
    if (*s == '(') {
        const char *st = ++s;
        int depth = 1;
        while (*s && depth) { if (*s == '(') depth++; else if (*s == ')') depth--; s++; }
        char *cmd = strndup(st, (int)(s - st) - 1);
        sb_t o = {0};
        run_line(sh, cmd, "", &o);
        while (o.len && o.s[o.len - 1] == '\n') o.s[--o.len] = 0;
        sb_puts(b, sb_str(&o));
        sb_free(&o);
        kfree(cmd);
        return s;
    }
    char name[40];
    int k = 0;
    if (*s == '{') {
        s++;
        while (*s && *s != '}' && *s != ':' && k < 39) name[k++] = *s++;
        name[k] = 0;
        if (s[0] == ':' && (s[1] == '-' || s[1] == '=')) {
            bool assign = s[1] == '=';
            s += 2;
            sb_t def = {0};
            while (*s && *s != '}') { if (*s == '$') s = dollar(sh, s, &def); else sb_putc(&def, *s++); }
            if (*s == '}') s++;
            sb_t cur = {0};
            add_var(sh, &cur, name);
            if (cur.len) sb_puts(b, cur.s);
            else { sb_puts(b, sb_str(&def)); if (assign) setvar(sh, name, sb_str(&def)); }
            sb_free(&cur); sb_free(&def);
            return s;
        }
        while (*s && *s != '}') s++;
        if (*s == '}') s++;
    }
    else if (*s == '?' || *s == '#' || *s == '@' || *s == '*' || isdigit(*s)) name[k++] = *s++;
    else while ((isalnum(*s) || *s == '_') && k < 39) name[k++] = *s++;
    name[k] = 0;
    if (!k) { sb_putc(b, '$'); return s; }
    add_var(sh, b, name);
    return s;
}

static bool no_glob;
static void expand(sh_t *sh, const char *w, char **out, int *n, int max) {
    sb_t b = {0};
    bool quoted = false, split = false, glob = false;
    sb_put(&b, "", 0);
    const char *s = w;
    if (*s == '~' && (s[1] == '/' || !s[1])) { sb_puts(&b, "/docs"); s++; }
    while (*s) {
        if (*s == '\'') { quoted = true; s++; while (*s && *s != '\'') sb_putc(&b, *s++); if (*s) s++; }
        else if (*s == '"') {
            quoted = true; s++;
            while (*s && *s != '"') {
                if (*s == '\\' && (s[1] == '"' || s[1] == '\\' || s[1] == '$')) { sb_putc(&b, s[1]); s += 2; }
                else if (*s == '$') s = dollar(sh, s, &b);
                else sb_putc(&b, *s++);
            }
            if (*s) s++;
        } else if (*s == '\\' && s[1]) { sb_putc(&b, s[1]); s += 2; }
        else if (*s == '$') { s = dollar(sh, s, &b); split = true; }
        else { if (*s == '*' || *s == '?') glob = true; sb_putc(&b, *s++); }
    }
    const char *r = sb_str(&b);
    if (glob && !quoted && !no_glob) {
        const char *slash = strrchr(r, '/');
        char dirpart[64] = "", d[16], f[96];
        const char *pat = r;
        if (slash) { strlcpy(dirpart, r, MIN((int)(slash - r) + 2, 64)); pat = slash + 1; }
        int kind = resolve(sh, dirpart[0] ? dirpart : ".", d, f);
        int found = 0;
        if (kind == P_DIR) {
            int fo = folder_id(d);
            for (int i = 0; i < FS_MAX && *n < max; i++)
                if (fs_files[i].used && fs_files[i].folder == fo && wild(pat, fs_files[i].name)) {
                    char full[128];
                    snprintf(full, sizeof full, "%s%s", dirpart, fs_files[i].name);
                    out[(*n)++] = strdup(full);
                    found++;
                }
        }
        if (found) { sb_free(&b); return; }
    }
    if (split && !quoted) {
        const char *p = r;
        while (*p && *n < max) {
            while (*p == ' ' || *p == '\t' || *p == '\n') p++;
            if (!*p) break;
            const char *e = p;
            while (*e && *e != ' ' && *e != '\t' && *e != '\n') e++;
            out[(*n)++] = strndup(p, (int)(e - p));
            p = e;
        }
    } else if (*n < max && (quoted || b.len || !split)) out[(*n)++] = strdup(r);
    sb_free(&b);
}

static void sk(const char **s) { while (**s == ' ') (*s)++; }
static i64 a_atom(sh_t *sh, const char **s, bool *ok) {
    sk(s);
    if (sh->sums > MAX_NESTING) { *ok = false; return 0; }
    if (**s == '(') {
        (*s)++;
        sh->sums++;
        i64 v = arith(sh, s, ok);
        sh->sums--;
        sk(s);
        if (**s == ')') (*s)++;
        return v;
    }
    if (**s == '-') { (*s)++; sh->sums++; i64 v = (i64)(0 - (u64)a_atom(sh, s, ok)); sh->sums--; return v; }
    if (**s == '!') { (*s)++; sh->sums++; i64 v = !a_atom(sh, s, ok); sh->sums--; return v; }
    if (isdigit(**s)) { i64 v = 0; while (isdigit(**s)) v = v * 10 + *(*s)++ - '0'; return v; }
    if (**s == '$') (*s)++;
    if (isalpha(**s) || **s == '_') {
        char name[32]; int k = 0;
        while ((isalnum(**s) || **s == '_') && k < 31) name[k++] = *(*s)++;
        name[k] = 0;
        const char *v = getvar(sh, name);
        return v ? atoi64(v) : 0;
    }
    *ok = false;
    return 0;
}
static i64 a_mul(sh_t *sh, const char **s, bool *ok) {
    i64 v = a_atom(sh, s, ok);
    for (;;) {
        sk(s);
        char c = **s;
        if (c != '*' && c != '/' && c != '%') return v;
        (*s)++;
        i64 r = a_atom(sh, s, ok);
        if ((c == '/' || c == '%') && !r) { *ok = false; return 0; }
        if (c == '*') v = (i64)((u64)v * (u64)r);
        else if (r == -1) v = c == '/' ? (i64)(0 - (u64)v) : 0;
        else v = c == '/' ? v / r : v % r;
    }
}
static i64 a_add(sh_t *sh, const char **s, bool *ok) {
    i64 v = a_mul(sh, s, ok);
    for (;;) {
        sk(s);
        char c = **s;
        if (c != '+' && c != '-') return v;
        (*s)++;
        i64 r = a_mul(sh, s, ok);
        v = (i64)(c == '+' ? (u64)v + (u64)r : (u64)v - (u64)r);
    }
}
static i64 arith(sh_t *sh, const char **s, bool *ok) {
    i64 v = a_add(sh, s, ok);
    sk(s);
    const char *o = *s;
    int op = 0;
    if (o[0] == '=' && o[1] == '=') op = 1; else if (o[0] == '!' && o[1] == '=') op = 2;
    else if (o[0] == '<' && o[1] == '=') op = 3; else if (o[0] == '>' && o[1] == '=') op = 4;
    else if (o[0] == '<') op = 5; else if (o[0] == '>') op = 6;
    if (!op) return v;
    *s += op <= 4 ? 2 : 1;
    i64 r = a_add(sh, s, ok);
    switch (op) { case 1: return v == r; case 2: return v != r; case 3: return v <= r; case 4: return v >= r; case 5: return v < r; default: return v > r; }
}

typedef int (*cmd_fn)(sh_t *sh, int argc, char **argv, const char *in, sb_t *out);
static void err_out(sh_t *sh, const char *cmd, const char *msg) {
    char m[300];
    snprintf(m, sizeof m, "%s: %s\n", cmd, msg);
    if (sh->errs) sb_puts(sh->errs, m);
    else term_write(sh->t, m, C_ERR);
}

static void each_line(const char *s, void (*fn)(void *ctx, const char *l, int n), void *ctx) {
    while (*s) {
        const char *e = strchr(s, '\n');
        int n = e ? (int)(e - s) : (int)strlen(s);
        fn(ctx, s, n);
        if (!e) break;
        s = e + 1;
    }
}

static bool gather(sh_t *sh, const char *cmd, int argc, char **argv, int first, const char *in, sb_t *txt) {
    if (first >= argc) { sb_puts(txt, in); return true; }
    for (int i = first; i < argc; i++) {
        if (!strcmp(argv[i], "-")) { sb_puts(txt, in); continue; }
        file_t *f = open_file(sh, argv[i]);
        if (!f) { char m[120]; snprintf(m, sizeof m, "%s: no such file", argv[i]); err_out(sh, cmd, m); return false; }
        sb_put(txt, f->data, f->size);
        if (f->size && f->data[f->size - 1] != '\n') sb_putc(txt, '\n');
    }
    return true;
}

static int c_echo(sh_t *sh, int argc, char **argv, const char *in, sb_t *out) {
    (void)sh; (void)in;
    bool nl = true, esc = false;
    int i = 1;
    for (; i < argc && argv[i][0] == '-' && argv[i][1]; i++) {
        if (!strcmp(argv[i], "-n")) nl = false; else if (!strcmp(argv[i], "-e")) esc = true; else break;
    }
    for (int k = i; k < argc; k++) {
        if (k > i) sb_putc(out, ' ');
        if (!esc) { sb_puts(out, argv[k]); continue; }
        for (const char *p = argv[k]; *p; p++) {
            if (*p == '\\' && p[1]) { p++; sb_putc(out, *p == 'n' ? '\n' : *p == 't' ? '\t' : *p); }
            else sb_putc(out, *p);
        }
    }
    if (nl) sb_putc(out, '\n');
    return 0;
}
static int c_printf(sh_t *sh, int argc, char **argv, const char *in, sb_t *out) {
    (void)sh; (void)in;
    if (argc < 2) return 1;
    int ai = 2;
    for (const char *p = argv[1]; *p; p++) {
        if (*p == '\\' && p[1]) { p++; sb_putc(out, *p == 'n' ? '\n' : *p == 't' ? '\t' : *p); }
        else if (*p == '%' && (p[1] == 's' || p[1] == 'd')) { if (ai < argc) sb_puts(out, argv[ai++]); p++; }
        else if (*p == '%' && p[1] == '%') { sb_putc(out, '%'); p++; }
        else sb_putc(out, *p);
    }
    return 0;
}
static int c_cat(sh_t *sh, int argc, char **argv, const char *in, sb_t *out) {
    sb_t t = {0};
    bool ok = gather(sh, "cat", argc, argv, 1, in, &t);
    sb_puts(out, sb_str(&t));
    sb_free(&t);
    return ok ? 0 : 1;
}

static void list_dir(sh_t *sh, int folder, bool lng, sb_t *out) {
    bool one = out != sh->top;
    int idx[FS_MAX], n = 0;
    for (int i = 0; i < FS_MAX; i++) if (fs_files[i].used && fs_files[i].folder == folder) idx[n++] = i;
    for (int a = 1; a < n; a++)
        for (int b = a; b > 0 && strcasecmp(fs_files[idx[b - 1]].name, fs_files[idx[b]].name) > 0; b--) { int t = idx[b]; idx[b] = idx[b - 1]; idx[b - 1] = t; }
    int col = 0;
    for (int k = 0; k < n; k++) {
        file_t *f = &fs_files[idx[k]];
        if (lng) {
            char line[160];
            snprintf(line, sizeof line, "%s 1 gamma gamma %8u  %s\n", f->readonly ? "-r--r--r--" : "-rw-r--r--", f->size, f->name);
            sb_puts(out, line);
        } else {
            int len = strlen(f->name);
            if (col && (one || col + len > 76)) { sb_putc(out, '\n'); col = 0; }
            sb_puts(out, f->name);
            if (!one) sb_puts(out, "  ");
            col += len + 2;
        }
    }
    if (!lng && col) sb_putc(out, '\n');
}
static int c_ls(sh_t *sh, int argc, char **argv, const char *in, sb_t *out) {
    (void)in;
    bool lng = false;
    int first = 1, rc = 0;
    while (first < argc && argv[first][0] == '-') { if (strchr(argv[first], 'l')) lng = true; first++; }
    int npaths = argc - first;
    for (int i = first; i <= argc; i++) {
        if (i == argc && npaths) break;
        const char *p = i < argc ? argv[i] : ".";
        char d[16], f[96];
        int k = resolve(sh, p, d, f);
        if (npaths > 1 && k != P_FILE) { sb_puts(out, p); sb_puts(out, ":\n"); }
        if (k == P_ROOT && !lng && out != sh->top) sb_puts(out, "docs\ngplus\nsystem\n");
        else if (k == P_ROOT) sb_puts(out, lng ? "drwxr-xr-x 1 gamma gamma        0  docs\ndr-xr-xr-x 1 gamma gamma        0  gplus\ndr-xr-xr-x 1 gamma gamma        0  system\n" : "docs/  gplus/  system/\n");
        else if (k == P_DIR) list_dir(sh, folder_id(d), lng, out);
        else if (k == P_FILE && fs_find(f)) { sb_puts(out, p); sb_putc(out, '\n'); }
        else { char m[120]; snprintf(m, sizeof m, "cannot access '%s': no such file or folder", p); err_out(sh, "ls", m); rc = 1; }
    }
    return rc;
}
static int c_cd(sh_t *sh, int argc, char **argv, const char *in, sb_t *out) {
    (void)in; (void)out;
    char d[16], f[96];
    int k = resolve(sh, argc > 1 ? argv[1] : "~", d, f);
    if (k == P_ROOT) sh->cwd[0] = 0;
    else if (k == P_DIR) strlcpy(sh->cwd, d, sizeof sh->cwd);
    else { err_out(sh, "cd", "no such folder (there are /docs, /system and /gplus)"); return 1; }
    setvar(sh, "PWD", sh->cwd[0] ? (strcmp(sh->cwd, "docs") ? (sh->cwd[0] == 's' ? "/system" : "/gplus") : "/docs") : "/");
    return 0;
}
static int c_pwd(sh_t *sh, int argc, char **argv, const char *in, sb_t *out) {
    (void)argc; (void)argv; (void)in;
    sb_putc(out, '/');
    sb_puts(out, sh->cwd);
    sb_putc(out, '\n');
    return 0;
}
static int c_touch(sh_t *sh, int argc, char **argv, const char *in, sb_t *out) {
    (void)in; (void)out;
    for (int i = 1; i < argc; i++) {
        char d[16], f[96];
        if (resolve(sh, argv[i], d, f) != P_FILE) { err_out(sh, "touch", "not a file name"); return 1; }
        if (!fs_find(f) && !fs_write(f, "", 0)) { err_out(sh, "touch", fs_error()); return 1; }
    }
    wm_invalidate(R(0, 0, scr_w, scr_h));
    return 0;
}
static int c_rm(sh_t *sh, int argc, char **argv, const char *in, sb_t *out) {
    (void)in; (void)out;
    int rc = 0;
    bool force = false;
    for (int i = 1; i < argc; i++) {
        if (argv[i][0] == '-') { if (strchr(argv[i], 'f')) force = true; continue; }
        char d[16], f[96];
        file_t *fl = resolve(sh, argv[i], d, f) == P_FILE ? fs_find(f) : NULL;
        if (!fl) { if (!force) { err_out(sh, "rm", "no such file"); rc = 1; } continue; }
        if (fl->readonly) { err_out(sh, "rm", "that file is part of the system"); rc = 1; continue; }
        if (!fs_delete(f)) { err_out(sh, "rm", fs_error()); rc = 1; }
    }
    wm_invalidate(R(0, 0, scr_w, scr_h));
    return rc;
}
static int copy_move(sh_t *sh, int argc, char **argv, bool move) {
    const char *cmd = move ? "mv" : "cp";
    if (argc < 3) { err_out(sh, cmd, "needs a source and a destination"); return 1; }
    char d[16], f[96], d2[16], f2[96];
    if (resolve(sh, argv[1], d, f) != P_FILE || !fs_find(f)) { err_out(sh, cmd, "no such file"); return 1; }
    file_t *src = fs_find(f);
    int k = resolve(sh, argv[2], d2, f2);
    if (k == P_DIR) snprintf(f2, sizeof f2, "%s/%s", d2, src->name);
    else if (k != P_FILE) { err_out(sh, cmd, "bad destination"); return 1; }
    if (!starts_with(f2, "docs/")) { err_out(sh, cmd, "only /docs can be changed"); return 1; }
    if (!strcasecmp(f, f2)) return 0;
    char *copy = kmalloc(src->size + 1);
    memcpy(copy, src->data, src->size);
    u32 size = src->size;
    if (!fs_write(f2, copy, size)) { kfree(copy); err_out(sh, cmd, fs_error()); return 1; }
    kfree(copy);
    if (move) {
        file_t *s2 = fs_find(f);
        if (s2 && s2->readonly) err_out(sh, cmd, "copied; the original is part of the system and stays");
        else fs_delete(f);
    }
    wm_invalidate(R(0, 0, scr_w, scr_h));
    return 0;
}
static int c_cp(sh_t *sh, int argc, char **argv, const char *in, sb_t *out) { (void)in; (void)out; return copy_move(sh, argc, argv, false); }
static int c_mv(sh_t *sh, int argc, char **argv, const char *in, sb_t *out) { (void)in; (void)out; return copy_move(sh, argc, argv, true); }
static int c_mkdir(sh_t *sh, int argc, char **argv, const char *in, sb_t *out) {
    (void)argc; (void)argv; (void)in; (void)out;
    err_out(sh, "mkdir", "Gamma 2 has three fixed folders: /docs, /system and /gplus");
    return 1;
}

typedef struct { sb_t *out; const char *pat; bool ic, inv, num, count; int n, line, hits; } grep_t;
static void grep_line(void *ctx, const char *l, int n) {
    grep_t *g = ctx;
    g->line++;
    char *s = strndup(l, n);
    bool m = re_match(g->pat, s, g->ic) != g->inv;
    if (m) {
        g->hits++;
        if (!g->count) {
            if (g->num) { char b[16]; snprintf(b, sizeof b, "%d:", g->line); sb_puts(g->out, b); }
            sb_puts(g->out, s);
            sb_putc(g->out, '\n');
        }
    }
    kfree(s);
}
static int c_grep(sh_t *sh, int argc, char **argv, const char *in, sb_t *out) {
    grep_t g = {out, NULL, false, false, false, false, 0, 0, 0};
    int i = 1;
    for (; i < argc && argv[i][0] == '-' && argv[i][1]; i++)
        for (const char *p = argv[i] + 1; *p; p++) { if (*p == 'i') g.ic = true; else if (*p == 'v') g.inv = true; else if (*p == 'n') g.num = true; else if (*p == 'c') g.count = true; }
    if (i >= argc) { err_out(sh, "grep", "what should I look for? grep word file"); return 2; }
    g.pat = argv[i++];
    sb_t t = {0};
    if (!gather(sh, "grep", argc, argv, i, in, &t)) { sb_free(&t); return 2; }
    each_line(sb_str(&t), grep_line, &g);
    sb_free(&t);
    if (g.count) { char b[16]; snprintf(b, sizeof b, "%d\n", g.hits); sb_puts(out, b); }
    return g.hits ? 0 : 1;
}

typedef struct { char **l; int n, cap; } lines_t;
static void lines_add(void *ctx, const char *s, int n) {
    lines_t *L = ctx;
    if (L->n == L->cap) { L->cap = L->cap ? L->cap * 2 : 64; L->l = krealloc(L->l, sizeof(char *) * L->cap); }
    L->l[L->n++] = strndup(s, n);
}
static void lines_free(lines_t *L) { for (int i = 0; i < L->n; i++) kfree(L->l[i]); kfree(L->l); }
static int num_opt(int argc, char **argv, int *first, int def) {
    int n = def;
    while (*first < argc && argv[*first][0] == '-' && argv[*first][1]) {
        if (argv[*first][1] == 'n' && *first + 1 < argc) { n = atoi64(argv[*first + 1]); *first += 2; }
        else if (isdigit(argv[*first][1])) { n = atoi64(argv[*first] + 1); (*first)++; }
        else (*first)++;
    }
    return n;
}
static int head_tail(sh_t *sh, int argc, char **argv, const char *in, sb_t *out, bool head) {
    bool bytes = argc > 1 && starts_with(argv[1], "-c");
    int first = 1, n = 10;
    if (bytes) {
        const char *count = argv[1][2] ? argv[1] + 2 : argc > 2 ? argv[2] : "";
        if (!isdigit(*count)) { err_out(sh, argv[0], "-c needs a number of bytes"); return 1; }
        n = (int)CLAMP(atoi64(count), 0, 0x7FFFFFFF);
        first = argv[1][2] ? 2 : 3;
    } else n = num_opt(argc, argv, &first, 10);
    sb_t t = {0};
    if (!gather(sh, head ? "head" : "tail", argc, argv, first, in, &t)) { sb_free(&t); return 1; }
    if (bytes) {
        int from = head ? 0 : MAX(0, t.len - n), to = head ? MIN(n, t.len) : t.len;
        for (int i = from; i < to; i++) sb_putc(out, t.s[i]);
        sb_free(&t);
        return 0;
    }
    lines_t L = {0};
    each_line(sb_str(&t), lines_add, &L);
    if (L.n && !L.l[L.n - 1][0]) kfree(L.l[--L.n]);
    int a = head ? 0 : MAX(0, L.n - n), b = head ? MIN(n, L.n) : L.n;
    for (int i = a; i < b; i++) { sb_puts(out, L.l[i]); sb_putc(out, '\n'); }
    lines_free(&L);
    sb_free(&t);
    return 0;
}
static int c_head(sh_t *sh, int argc, char **argv, const char *in, sb_t *out) { return head_tail(sh, argc, argv, in, out, true); }
static int c_tail(sh_t *sh, int argc, char **argv, const char *in, sb_t *out) { return head_tail(sh, argc, argv, in, out, false); }
static int c_wc(sh_t *sh, int argc, char **argv, const char *in, sb_t *out) {
    bool l = false, w = false, c = false;
    int first = 1;
    for (; first < argc && argv[first][0] == '-'; first++) for (const char *p = argv[first] + 1; *p; p++) { if (*p == 'l') l = true; if (*p == 'w') w = true; if (*p == 'c') c = true; }
    if (!l && !w && !c) l = w = c = true;
    sb_t t = {0};
    if (!gather(sh, "wc", argc, argv, first, in, &t)) { sb_free(&t); return 1; }
    int nl = 0, nw = 0, inw = 0;
    for (int i = 0; i < t.len; i++) {
        if (t.s[i] == '\n') nl++;
        if (isspace(t.s[i])) inw = 0; else if (!inw) { inw = 1; nw++; }
    }
    char b[80] = "";
    if (l + w + c == 1 && first >= argc) { snprintf(b, sizeof b, "%d\n", l ? nl : w ? nw : t.len); sb_puts(out, b); sb_free(&t); return 0; }
    if (l) snprintf(b + strlen(b), 20, "%7d", nl);
    if (w) snprintf(b + strlen(b), 20, "%7d", nw);
    if (c) snprintf(b + strlen(b), 20, "%7d", t.len);
    sb_puts(out, b);
    sb_putc(out, '\n');
    sb_free(&t);
    return 0;
}
static bool num_less(const char *a, const char *b) { return atoi64(a) < atoi64(b); }
static bool comes_first(const char *a, const char *b, bool num, bool rev) {
    if (rev) { const char *x = a; a = b; b = x; }
    return num ? num_less(a, b) : strcmp(a, b) < 0;
}

static void sort_lines(char **l, int n, bool num, bool rev) {
    if (n < 2) return;
    char **from = l, **to = kmalloc(n * sizeof *l), **spare = to;
    for (int run = 1; run < n; run *= 2) {
        for (int at = 0; at < n; at += run * 2) {
            int a = at, mid = MIN(at + run, n), b = mid, end = MIN(at + run * 2, n);
            for (int i = at; i < end; i++)
                to[i] = b < end && (a == mid || comes_first(from[b], from[a], num, rev)) ? from[b++] : from[a++];
        }
        char **x = from; from = to; to = x;
    }
    if (from != l) memcpy(l, from, n * sizeof *l);
    kfree(spare);
}

static int c_sort(sh_t *sh, int argc, char **argv, const char *in, sb_t *out) {
    bool rev = false, num = false, uniq = false;
    int first = 1;
    for (; first < argc && argv[first][0] == '-'; first++) for (const char *p = argv[first] + 1; *p; p++) { if (*p == 'r') rev = true; if (*p == 'n') num = true; if (*p == 'u') uniq = true; }
    sb_t t = {0};
    if (!gather(sh, "sort", argc, argv, first, in, &t)) { sb_free(&t); return 1; }
    lines_t L = {0};
    each_line(sb_str(&t), lines_add, &L);
    if (L.n && !L.l[L.n - 1][0]) kfree(L.l[--L.n]);
    sort_lines(L.l, L.n, num, rev);
    for (int i = 0; i < L.n; i++) {
        if (uniq && i && !strcmp(L.l[i], L.l[i - 1])) continue;
        sb_puts(out, L.l[i]); sb_putc(out, '\n');
    }
    lines_free(&L);
    sb_free(&t);
    return 0;
}
static int c_uniq(sh_t *sh, int argc, char **argv, const char *in, sb_t *out) {
    bool cnt = argc > 1 && !strcmp(argv[1], "-c");
    sb_t t = {0};
    if (!gather(sh, "uniq", argc, argv, cnt ? 2 : 1, in, &t)) { sb_free(&t); return 1; }
    lines_t L = {0};
    each_line(sb_str(&t), lines_add, &L);
    if (L.n && !L.l[L.n - 1][0]) kfree(L.l[--L.n]);
    for (int i = 0; i < L.n; ) {
        int j = i;
        while (j < L.n && !strcmp(L.l[i], L.l[j])) j++;
        if (cnt) { char b[16]; snprintf(b, sizeof b, "%7d ", j - i); sb_puts(out, b); }
        sb_puts(out, L.l[i]); sb_putc(out, '\n');
        i = j;
    }
    lines_free(&L);
    sb_free(&t);
    return 0;
}
static int c_rev(sh_t *sh, int argc, char **argv, const char *in, sb_t *out) {
    sb_t t = {0};
    if (!gather(sh, "rev", argc, argv, 1, in, &t)) { sb_free(&t); return 1; }
    lines_t L = {0};
    each_line(sb_str(&t), lines_add, &L);
    if (L.n && !L.l[L.n - 1][0]) kfree(L.l[--L.n]);
    for (int i = 0; i < L.n; i++) { for (int k = strlen(L.l[i]) - 1; k >= 0; k--) sb_putc(out, L.l[i][k]); sb_putc(out, '\n'); }
    lines_free(&L);
    sb_free(&t);
    return 0;
}
static int c_tr(sh_t *sh, int argc, char **argv, const char *in, sb_t *out) {
    if (argc < 3) { err_out(sh, "tr", "use: tr abc xyz"); return 1; }
    const char *a = argv[1], *b = argv[2];
    bool up = !strcmp(a, "a-z") && !strcmp(b, "A-Z"), down = !strcmp(a, "A-Z") && !strcmp(b, "a-z");
    for (const char *p = in; *p; p++) {
        char c = *p;
        if (up) c = toupper(c);
        else if (down) c = tolower(c);
        else { const char *q = strchr(a, c); if (q && c) { int i = q - a; int bl = strlen(b); c = bl ? b[MIN(i, bl - 1)] : c; } }
        sb_putc(out, c);
    }
    return 0;
}
static int c_cut(sh_t *sh, int argc, char **argv, const char *in, sb_t *out) {
    char delim = '\t';
    int field = 1, first = 1;
    while (first < argc && argv[first][0] == '-') {
        if (argv[first][1] == 'd') { delim = argv[first][2] ? argv[first][2] : (first + 1 < argc ? argv[++first][0] : '\t'); }
        else if (argv[first][1] == 'f') { field = atoi64(argv[first][2] ? argv[first] + 2 : (first + 1 < argc ? argv[++first] : "1")); }
        first++;
    }
    sb_t t = {0};
    if (!gather(sh, "cut", argc, argv, first, in, &t)) { sb_free(&t); return 1; }
    lines_t L = {0};
    each_line(sb_str(&t), lines_add, &L);
    if (L.n && !L.l[L.n - 1][0]) kfree(L.l[--L.n]);
    for (int i = 0; i < L.n; i++) {
        const char *p = L.l[i];
        for (int f = 1; f < field && p; f++) { p = strchr(p, delim); if (p) p++; }
        if (p) { const char *e = strchr(p, delim); sb_put(out, p, e ? (int)(e - p) : (int)strlen(p)); }
        sb_putc(out, '\n');
    }
    lines_free(&L);
    sb_free(&t);
    return 0;
}
static int c_tee(sh_t *sh, int argc, char **argv, const char *in, sb_t *out) {
    int rc = 0;
    sb_puts(out, in);
    for (int i = 1; i < argc; i++) {
        if (argv[i][0] == '-') continue;
        char d[16], f[96];
        if (resolve(sh, argv[i], d, f) != P_FILE || !fs_write(f, in, strlen(in))) { err_out(sh, "tee", fs_error()); rc = 1; }
    }
    return rc;
}
static int c_seq(sh_t *sh, int argc, char **argv, const char *in, sb_t *out) {
    (void)sh; (void)in;
    i64 a = 1, b = 1, st = 1;
    if (argc == 2) b = atoi64(argv[1]);
    else if (argc == 3) { a = atoi64(argv[1]); b = atoi64(argv[2]); }
    else if (argc >= 4) { a = atoi64(argv[1]); st = atoi64(argv[2]); b = atoi64(argv[3]); }
    if (!st) return 1;
    for (i64 v = a, k = 0; (st > 0 ? v <= b : v >= b) && k < 100000; v += st, k++) { char n[24]; snprintf(n, sizeof n, "%lld\n", v); sb_puts(out, n); }
    return 0;
}
static int c_true(sh_t *sh, int argc, char **argv, const char *in, sb_t *out) { (void)sh; (void)argc; (void)argv; (void)in; (void)out; return 0; }
static int c_false(sh_t *sh, int argc, char **argv, const char *in, sb_t *out) { (void)sh; (void)argc; (void)argv; (void)in; (void)out; return 1; }

static int c_test(sh_t *sh, int argc, char **argv, const char *in, sb_t *out) {
    (void)in; (void)out;
    if (!strcmp(argv[0], "[")) { if (strcmp(argv[argc - 1], "]")) { err_out(sh, "[", "missing ]"); return 2; } argc--; }
    bool neg = false;
    int i = 1;
    if (i < argc && !strcmp(argv[i], "!")) { neg = true; i++; }
    int n = argc - i;
    bool r = false;
    if (n == 0) r = false;
    else if (n == 1) r = argv[i][0] != 0;
    else if (n == 2) {
        const char *op = argv[i], *a = argv[i + 1];
        if (!strcmp(op, "-z")) r = !a[0];
        else if (!strcmp(op, "-n")) r = a[0] != 0;
        else if (!strcmp(op, "-f") || !strcmp(op, "-e") || !strcmp(op, "-r")) {
            char d[16], f[96];
            int k = resolve(sh, a, d, f);
            r = (k == P_FILE && fs_find(f)) || (op[1] == 'e' && (k == P_DIR || k == P_ROOT));
        } else if (!strcmp(op, "-d")) { char d[16], f[96]; int k = resolve(sh, a, d, f); r = k == P_DIR || k == P_ROOT; }
    } else if (n == 3) {
        const char *a = argv[i], *op = argv[i + 1], *b = argv[i + 2];
        i64 x = atoi64(a), y = atoi64(b);
        if (!strcmp(op, "=") || !strcmp(op, "==")) r = !strcmp(a, b);
        else if (!strcmp(op, "!=")) r = strcmp(a, b) != 0;
        else if (!strcmp(op, "-eq")) r = x == y;
        else if (!strcmp(op, "-ne")) r = x != y;
        else if (!strcmp(op, "-lt")) r = x < y;
        else if (!strcmp(op, "-le")) r = x <= y;
        else if (!strcmp(op, "-gt")) r = x > y;
        else if (!strcmp(op, "-ge")) r = x >= y;
        else { err_out(sh, "test", "unknown comparison"); return 2; }
    }
    return (r != neg) ? 0 : 1;
}

static int c_sleep(sh_t *sh, int argc, char **argv, const char *in, sb_t *out) {
    (void)in; (void)out;
    if (argc < 2) return 1;
    const char *s = argv[1];
    i64 ms = 0;
    while (isdigit(*s)) ms = ms * 10 + (*s++ - '0');
    ms *= 1000;
    if (*s == '.') { s++; i64 u = 100; while (isdigit(*s) && u) { ms += (*s++ - '0') * u; u /= 10; } }
    u64 until = now_ms() + ms;
    while (now_ms() < until && !sh->t->stop) wm_pump(true);
    return 0;
}
static int month_days(int year, int month) {
    static const u8 days[12] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    return days[month - 1] + (month == 2 && year % 4 == 0 && (year % 100 || year % 400 == 0));
}

static bool number_then(const char **s, char after, int *out) {
    if (!isdigit(**s)) return false;
    for (*out = 0; isdigit(**s) && *out < 10000; ++*s) *out = *out * 10 + **s - '0';
    if (**s != after) return false;
    if (after) ++*s;
    return true;
}

static bool read_date(int argc, char **argv, datetime_t *d) {
    const char *day = argv[1], *clock = argc > 2 ? argv[2] : "";
    d->sec = 0;
    return argc == 3 && number_then(&day, '-', &d->year) && number_then(&day, '-', &d->month) && number_then(&day, 0, &d->day)
        && number_then(&clock, ':', &d->hour) && number_then(&clock, 0, &d->min)
        && d->year >= 2000 && d->year < 2100 && d->month >= 1 && d->month <= 12
        && d->day >= 1 && d->day <= month_days(d->year, d->month) && d->hour < 24 && d->min < 60;
}

static int c_date(sh_t *sh, int argc, char **argv, const char *in, sb_t *out) {
    (void)in;
    datetime_t d;
    if (argc > 1) {
        if (!read_date(argc, argv, &d)) { err_out(sh, "date", "to set the clock, type for example: date 2026-12-31 18:30"); return 1; }
        rtc_write(&d);
    }
    rtc_read(&d);
    static const char *mons[] = {"Jan", "Feb", "Mar", "Apr", "May", "Jun", "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"};
    static const char *days[] = {"Sun", "Mon", "Tue", "Wed", "Thu", "Fri", "Sat"};
    static const int tt[] = {0, 3, 2, 5, 0, 3, 5, 1, 4, 6, 2, 4};
    int y = d.year - (d.month < 3);
    int dow = (y + y / 4 - y / 100 + y / 400 + tt[(d.month + 11) % 12] + d.day) % 7;
    char b[64];
    snprintf(b, sizeof b, "%s %s %2d %02d:%02d:%02d %d\n", days[dow], mons[CLAMP(d.month - 1, 0, 11)], d.day, d.hour, d.min, d.sec, d.year);
    sb_puts(out, b);
    return 0;
}
static int c_uptime(sh_t *sh, int argc, char **argv, const char *in, sb_t *out) {
    (void)sh; (void)argc; (void)argv; (void)in;
    u64 s = now_ms() / 1000;
    char b[80];
    snprintf(b, sizeof b, "up %u:%02u:%02u, %d windows open\n", (u32)(s / 3600), (u32)(s / 60 % 60), (u32)(s % 60), wm_window_count());
    sb_puts(out, b);
    return 0;
}
static int c_whoami(sh_t *sh, int argc, char **argv, const char *in, sb_t *out) { (void)argc; (void)argv; (void)in; sb_puts(out, account_now()); sb_putc(out, '\n'); return 0; }
static int c_accounts(sh_t *sh, int argc, char **argv, const char *in, sb_t *out) {
    (void)sh; (void)argc; (void)argv; (void)in;
    if (!accounts_count()) sb_puts(out, "There are no accounts. Settings, Accounts makes one.\n");
    for (int i = 0; i < accounts_count(); i++) {
        sb_puts(out, account_name(i));
        sb_puts(out, account_rules(i) ? "  administrator" : "");
        sb_puts(out, i == account_number() ? "  (you)\n" : "\n");
    }
    return 0;
}
static int c_session(sh_t *sh, int argc, char **argv, const char *in, sb_t *out) {
    (void)argc; (void)in; (void)out;
    if (!accounts_count()) { err_out(sh, argv[0], "there are no accounts (see Settings, Accounts)"); return 1; }
    if (!strcmp(argv[0], "lock")) login_lock();
    else if (!strcmp(argv[0], "logout")) login_leave();
    else app_account(FORM_PASSWORD);
    return 0;
}
static int c_hostname(sh_t *sh, int argc, char **argv, const char *in, sb_t *out) { (void)argc; (void)argv; (void)in; sb_puts(out, var_text(sh, "HOSTNAME")); sb_putc(out, '\n'); return 0; }
static int c_uname(sh_t *sh, int argc, char **argv, const char *in, sb_t *out) {
    (void)sh; (void)in;
    char b[160];
    if (argc > 1 && !strcmp(argv[1], "-a"))
        snprintf(b, sizeof b, "Gamma2 %s %s %s-bit %s gsh\n", var_text(sh, "HOSTNAME"), GAMMA_VERSION, GAMMA_BITS == 64 ? "64" : "32", GAMMA_CPU);
    else snprintf(b, sizeof b, "Gamma2\n");
    sb_puts(out, b);
    return 0;
}
static int c_free(sh_t *sh, int argc, char **argv, const char *in, sb_t *out) {
    (void)sh; (void)argc; (void)argv; (void)in;
    char b[200];
    u64 t = heap_total() / 1024, u = heap_used() / 1024;
    snprintf(b, sizeof b, "          total       used       free\nMem: %10u %10u %10u   (KB)\n", (u32)t, (u32)u, (u32)(t - u));
    sb_puts(out, b);
    return 0;
}
static int c_df(sh_t *sh, int argc, char **argv, const char *in, sb_t *out) {
    (void)sh; (void)argc; (void)argv; (void)in;
    sb_puts(out, "Folder    Files    Bytes  Kind\n");
    for (int d = 0; d < 3; d++) {
        int folder = d == 0 ? FS_DOCS : d == 1 ? FS_SYSTEM : FS_GPLUS, n = 0;
        u32 bytes = 0;
        for (int i = 0; i < FS_MAX; i++) if (fs_files[i].used && fs_files[i].folder == folder) { n++; bytes += fs_files[i].size; }
        char b[100];
        snprintf(b, sizeof b, "/%-8s %5d %8u  %s\n", dirs[d], n, bytes, d ? "built in, read only" : storage_ready() ? "yours, on the disk" : "yours, in memory only");
        sb_puts(out, b);
    }
    return 0;
}
static int c_ps(sh_t *sh, int argc, char **argv, const char *in, sb_t *out) {
    (void)sh; (void)argc; (void)argv; (void)in;
    sb_puts(out, "  ID  PROGRAM\n     0  kernel (the desktop and the Gamma 2 kernel)\n");
    for (int i = 0; i < wm_window_count(); i++) {
        char b[120];
        snprintf(b, sizeof b, "%4d  %s\n", i + 1, wm_window(i)->title);
        sb_puts(out, b);
    }
    proc_info_t p;
    for (int i = 0; proc_info(i, &p); i++) {
        char b[120];
        snprintf(b, sizeof b, "%4d  %s (%u KB, %u.%u s of processor time, %s)\n", p.pid, p.name, p.pages * 4, (u32)(p.used_ms / 1000), (u32)(p.used_ms / 100 % 10), p.waiting ? "waiting" : "running");
        sb_puts(out, b);
    }
    return 0;
}
static int c_kill(sh_t *sh, int argc, char **argv, const char *in, sb_t *out) {
    (void)in; (void)out;
    for (int i = 1; i < argc; i++) {
        if (argv[i][0] == '-') continue;
        int id = atoi64(argv[i]);
        if (id == 0) { err_out(sh, "kill", "the kernel cannot be stopped; use shutdown"); return 1; }
        if (proc_stop(id)) continue;
        if (id < 1 || id > wm_window_count()) { err_out(sh, "kill", "no window with that ID (see ps)"); return 1; }
        wm_close_later(wm_window(id - 1));
    }
    return 0;
}
static int c_clear(sh_t *sh, int argc, char **argv, const char *in, sb_t *out) {
    (void)argc; (void)argv; (void)in; (void)out;
    term_t *t = sh->t;
    for (int i = 0; i < t->n; i++) kfree(t->lines[i].s);
    t->n = 0;
    if (t->w) wm_invalidate_win(t->w);
    return 0;
}
static int c_history(sh_t *sh, int argc, char **argv, const char *in, sb_t *out) {
    (void)argc; (void)argv; (void)in;
    for (int i = 0; i < sh->t->nhist; i++) { char b[300]; snprintf(b, sizeof b, "%5d  %s\n", i + 1, sh->t->hist[i]); sb_puts(out, b); }
    return 0;
}
static int c_alias(sh_t *sh, int argc, char **argv, const char *in, sb_t *out) {
    (void)in;
    if (argc == 1) { for (int i = 0; i < sh->nalias; i++) { char b[300]; snprintf(b, sizeof b, "alias %s='%s'\n", sh->alias[i].name, sh->alias[i].val); sb_puts(out, b); } return 0; }
    for (int i = 1; i < argc; i++) {
        char *eq = strchr(argv[i], '=');
        if (!eq) { const char *v = getalias(sh, argv[i]); if (v) { char b[300]; snprintf(b, sizeof b, "alias %s='%s'\n", argv[i], v); sb_puts(out, b); } continue; }
        *eq = 0;
        setalias(sh, argv[i], eq + 1);
    }
    return 0;
}
static int c_unalias(sh_t *sh, int argc, char **argv, const char *in, sb_t *out) {
    (void)in; (void)out;
    for (int i = 1; i < argc; i++)
        for (int k = 0; k < sh->nalias; k++) if (!strcmp(sh->alias[k].name, argv[i])) { kfree(sh->alias[k].val); sh->alias[k] = sh->alias[--sh->nalias]; break; }
    return 0;
}
static int c_export(sh_t *sh, int argc, char **argv, const char *in, sb_t *out) {
    (void)in;
    if (argc == 1 || !strcmp(argv[0], "env") || !strcmp(argv[0], "set")) {
        for (int i = 0; i < sh->nvars; i++) { char b[400]; snprintf(b, sizeof b, "%s%s=%s\n", argv[0][0] == 'e' && argv[0][1] == 'x' ? "export " : "", sh->vars[i].name, sh->vars[i].val); sb_puts(out, b); }
        return 0;
    }
    for (int i = 1; i < argc; i++) { char *eq = strchr(argv[i], '='); if (eq) { *eq = 0; setvar(sh, argv[i], eq + 1); } }
    return 0;
}
static int c_unset(sh_t *sh, int argc, char **argv, const char *in, sb_t *out) { (void)in; (void)out; for (int i = 1; i < argc; i++) unsetvar(sh, argv[i]); return 0; }
static int c_exit(sh_t *sh, int argc, char **argv, const char *in, sb_t *out) {
    (void)in; (void)out;
    sh->exit_req = true;
    return argc > 1 ? (int)atoi64(argv[1]) : sh->status;
}
static int c_break(sh_t *sh, int argc, char **argv, const char *in, sb_t *out) { (void)argc; (void)in; (void)out; if (argv[0][0] == 'b') sh->brk = true; else sh->cont = true; return 0; }
static int c_return(sh_t *sh, int argc, char **argv, const char *in, sb_t *out) { (void)in; (void)out; sh->brk = true; return argc > 1 ? (int)atoi64(argv[1]) : 0; }

static int run_script(sh_t *sh, const char *path, int argc, char **argv, const char *in, sb_t *out) {
    file_t *f = open_file(sh, path);
    if (!f) { err_out(sh, "sh", "no such script"); return 127; }
    if (sh->depth > 8) { err_out(sh, "sh", "scripts are calling each other too deeply"); return 1; }
    char *saved[10]; int sn = sh->nargs;
    memcpy(saved, sh->args, sizeof saved);
    sh->nargs = MIN(argc - 1, 9);
    for (int i = 1; i <= sh->nargs; i++) sh->args[i] = argv[i];
    char *src = strdup(f->data);
    sh->depth++;
    int rc = run_line(sh, src, in, out);
    sh->depth--;
    kfree(src);
    memcpy(sh->args, saved, sizeof saved);
    sh->nargs = sn;
    sh->exit_req = false;
    return rc;
}
static int c_source(sh_t *sh, int argc, char **argv, const char *in, sb_t *out) {
    if (argc < 2) { err_out(sh, argv[0], "which script?"); return 2; }
    return run_script(sh, argv[1], argc - 1, argv + 1, in, out);
}

extern void gp_run_inline(const char *code, void (*out)(void *ctx, const char *s), void *ctx, const bool *stop);
static void gp_out(void *ctx, const char *s) { sb_puts(ctx, s); sb_putc(ctx, '\n'); }
static int c_gplus(sh_t *sh, int argc, char **argv, const char *in, sb_t *out) {
    (void)sh;
    sb_t code = {0};
    if (argc > 1 && !strcmp(argv[1], "-f") && argc > 2) {
        file_t *f = open_file(sh, argv[2]);
        if (!f) { err_out(sh, "g+", "no such program"); return 1; }
        sb_puts(&code, f->data);
    } else if (argc > 1) {
        for (int i = 1; i < argc; i++) { if (i > 1) sb_putc(&code, ' '); sb_puts(&code, argv[i]); }
        bool q = false;
        for (int i = 0; i < code.len; i++) { if (code.s[i] == '"') q = !q; else if (code.s[i] == ';' && !q) code.s[i] = '\n'; }
        bool stmt = false;
        static const char *const starts[] = {"say", "if", "for", "repeat", "while", "function", "use", "try", "add", "remove", 0};
        for (int i = 0; starts[i]; i++) if (starts_with(code.s, starts[i])) stmt = true;
        if (!stmt && !strchr(code.s, '\n') && !strstr(code.s, " = ")) {
            sb_t e = {0};
            sb_puts(&e, "say ");
            sb_puts(&e, code.s);
            sb_free(&code);
            code = e;
        }
    } else sb_puts(&code, in);
    gp_run_inline(sb_str(&code), gp_out, out, &sh->t->stop);
    sb_free(&code);
    return 0;
}
typedef struct { sh_t *sh; sb_t *out; } script_output;
static void script_line(void *ctx, const char *text, bool error) {
    script_output *o = ctx;
    if (error) { term_write(o->sh->t, text, C_ERR); term_write(o->sh->t, "\n", C_ERR); return; }
    sb_puts(o->out, text);
    sb_putc(o->out, '\n');
}
static int c_js(sh_t *sh, int argc, char **argv, const char *in, sb_t *out) {
    script_output output = {sh, out};
    file_t *f = argc == 2 ? open_file(sh, argv[1]) : NULL;
    if (f) return js_run_script(f->data, argv[1], false, script_line, &output, &sh->t->stop) ? 0 : 1;
    if (argc == 2 && ends_with_ci(argv[1], ".js")) { err_out(sh, "js", "no such file"); return 1; }
    sb_t code = {0};
    for (int i = 1; i < argc; i++) { if (i > 1) sb_putc(&code, ' '); sb_puts(&code, argv[i]); }
    if (argc < 2) sb_puts(&code, in);
    bool ok = js_run_script(sb_str(&code), "command", argc > 1, script_line, &output, &sh->t->stop);
    sb_free(&code);
    return ok ? 0 : 1;
}
static int c_lsusb(sh_t *sh, int argc, char **argv, const char *in, sb_t *out) {
    (void)sh; (void)argc; (void)argv; (void)in;
    const usb_dev_t *d;
    int n = 0;
    for (int i = 0; (i = usb_list(i, &d)); n++) {
        char line[160];
        snprintf(line, sizeof line, "%s  %04x:%04x  %s%s (%s)\n", d->host->name, d->vendor, d->product, d->hub ? "behind a hub: " : "", d->name, usb_speed_name(d->speed));
        sb_puts(out, line);
    }
    if (!n) sb_puts(out, "No USB devices are plugged in.\n");
    return 0;
}

static int c_beep(sh_t *sh, int argc, char **argv, const char *in, sb_t *out) {
    (void)in; (void)out;
    if (sound_tone(argc > 1 ? (int)atoi64(argv[1]) : 880, argc > 2 ? (int)atoi64(argv[2]) : 200)) return 0;
    err_out(sh, "beep", sound_name() ? "use: beep 440 500 (a tone from 20 to 20000, up to 10000 ms)" : "there is no sound card");
    return 1;
}

static int c_play(sh_t *sh, int argc, char **argv, const char *in, sb_t *out) {
    (void)in; (void)out;
    if (argc < 2) { sound_stop(); return 0; }
    file_t *f = open_file(sh, argv[1]);
    const char *why = f ? sound_play((u8 *)f->data, f->size) : "there is no such file";
    if (why) err_out(sh, argv[1], why);
    return why != NULL;
}

static int c_volume(sh_t *sh, int argc, char **argv, const char *in, sb_t *out) {
    (void)in; (void)sh;
    char line[128];
    if (argc > 1 && !strcmp(argv[1], "off")) { if (!sound_muted()) sound_toggle_mute(); }
    else if (argc > 1) sound_set_volume((int)atoi64(argv[1]));
    snprintf(line, sizeof line, "%s, volume %d%%%s\n", sound_name() ? sound_name() : "No sound card", sound_volume(), sound_muted() ? " (off)" : "");
    sb_puts(out, line);
    return 0;
}

static int c_wifi(sh_t *sh, int argc, char **argv, const char *in, sb_t *out) {
    (void)in;
    const char *verb = argc > 1 ? argv[1] : "", *why = NULL;
    if (!strcmp(verb, "window")) { app_network(); return 0; }
    if (!strcmp(verb, "join") && argc > 2) why = wifi_join(argv[2], argc > 3 ? argv[3] : NULL);
    else if (!strcmp(verb, "leave")) wifi_leave();
    else if (!strcmp(verb, "forget") && argc > 2) { if (!wifi_forget(argv[2])) why = "this network is not saved"; }
    else if (!strcmp(verb, "search")) why = wifi_search();
    else if (verb[0]) why = "use: wifi, wifi search, wifi join NAME PASSWORD, wifi leave, wifi forget NAME, wifi window";
    if (why) { err_out(sh, "wifi", why); return 1; }
    const wifi_net_t *list;
    char line[128];
    snprintf(line, sizeof line, "%s\n", wifi_status());
    sb_puts(out, line);
    for (int i = 0, n = verb[0] ? 0 : wifi_networks(&list); i < n; i++) {
        snprintf(line, sizeof line, "  %-32s %4d dBm  channel %2d  %s\n", list[i].ssid, list[i].signal, list[i].channel, list[i].lock == WIFI_OPEN ? "open" : list[i].lock == WIFI_WPA2 ? "password" : "not supported");
        sb_puts(out, line);
    }
    return 0;
}

static int c_devices(sh_t *sh, int argc, char **argv, const char *in, sb_t *out) {
    (void)in;
    if (argc > 1 && !strcmp(argv[1], "window")) { app_devices(); return 0; }
    if (argc > 1) { err_out(sh, "devices", "use: devices, devices window"); return 1; }
    device_t *list = kmalloc_try(DEVICES_MAX * sizeof *list);
    if (!list) { err_out(sh, "devices", "there is not enough memory"); return 1; }
    for (int i = 0, n = devices_list(list, DEVICES_MAX); i < n; i++) {
        char line[400];
        snprintf(line, sizeof line, "%-13s %04x:%04x  %s: %s\n", device_state_name(list[i].state), list[i].vendor, list[i].product, list[i].name, list[i].about);
        sb_puts(out, line);
    }
    kfree(list);
    return 0;
}

static int c_battery(sh_t *sh, int argc, char **argv, const char *in, sb_t *out) {
    (void)sh; (void)argc; (void)argv; (void)in;
    const battery_t *b = battery_now();
    char line[128];
    if (!b->present) { sb_puts(out, b->known ? "The battery is not in the computer.\n" : "This computer has no battery that Gamma can read.\n"); return 1; }
    snprintf(line, sizeof line, "%d%%, %s", b->percent, b->charging ? "charging" : b->plugged ? "plugged in" : "running on the battery");
    sb_puts(out, line);
    if (b->minutes) { snprintf(line, sizeof line, ", %d:%02d %s", b->minutes / 60, b->minutes % 60, b->charging ? "until full" : "left"); sb_puts(out, line); }
    sb_puts(out, "\n");
    return 0;
}

static int c_rest(sh_t *sh, int argc, char **argv, const char *in, sb_t *out) {
    (void)sh; (void)argc; (void)argv; (void)in; (void)out;
    wm_rest();
    return 0;
}

static bool program_text(void *ctx, const char *text, int n) { return sb_put(ctx, text, n); }

static int run_program(sh_t *sh, file_t *f, int argc, char **argv, const char *in, sb_t *out) {
    char args[256] = "", why[128];
    for (int i = 1; i < argc; i++) { if (i > 1) strlcat(args, " ", sizeof args); strlcat(args, argv[i], sizeof args); }
    proc_start_t s = {.name = f->name, .args = args, .input = in, .image = (u8 *)f->data, .size = f->size, .write = program_text, .ctx = out};
    int pid = proc_start(&s, why, sizeof why);
    if (!pid) { err_out(sh, argv[0], why); return 126; }
    while (proc_alive(pid) && !sh->t->stop) wm_pump(true);
    proc_stop(pid);
    int result = proc_result(pid);
    proc_detach(pid);
    return result;
}

static int c_run(sh_t *sh, int argc, char **argv, const char *in, sb_t *out) {
    (void)in; (void)out;
    if (argc < 2) { err_out(sh, "run", "which G+ program? For example: run snake.gp"); return 1; }
    char d[16], f[96], p[96];
    snprintf(p, sizeof p, "%s%s", argv[1], ends_with_ci(argv[1], ".gp") ? "" : ".gp");
    if (resolve(sh, p, d, f) == P_FILE && fs_find(f)) { gp_run_file(f); return 0; }
    snprintf(f, sizeof f, "gplus/%s", p);
    if (fs_find(f)) { gp_run_file(f); return 0; }
    err_out(sh, "run", "there is no G+ program with that name (try: ls /gplus)");
    return 1;
}
static int c_open(sh_t *sh, int argc, char **argv, const char *in, sb_t *out) {
    (void)in; (void)out;
    if (argc < 2) { err_out(sh, argv[0], "which file?"); return 1; }
    char d[16], f[96];
    int k = resolve(sh, argv[1], d, f);
    if (k == P_DIR) { app_files(folder_id(d)); return 0; }
    if (k != P_FILE) { err_out(sh, argv[0], "no such file"); return 1; }
    if (!strcmp(argv[0], "edit")) {
        if (ends_with_ci(f, ".gp")) app_gplus(f);
        else { if (!fs_find(f)) fs_write(f, "", 0); app_notes(f); }
        return 0;
    }
    if (!fs_find(f)) { err_out(sh, argv[0], "no such file"); return 1; }
    open_path(f);
    return 0;
}
static int c_app(sh_t *sh, int argc, char **argv, const char *in, sb_t *out) {
    (void)sh; (void)in; (void)out;
    const char *a = argv[0];
    if (!strcmp(a, "browse") || !strcmp(a, "browser")) app_browser(argc > 1 ? argv[1] : "gamma:home");
    else if (!strcmp(a, "notes")) app_notes(NULL);
    else if (!strcmp(a, "calc")) app_calc();
    else if (!strcmp(a, "sounds")) app_player(NULL);
    else if (!strcmp(a, "paint")) app_paint();
    else if (!strcmp(a, "settings")) app_settings();
    else if (!strcmp(a, "about")) app_about();
    else if (!strcmp(a, "files")) app_files(FS_DOCS);
    else if (!strcmp(a, "gpe") || !strcmp(a, "g+edit")) app_gplus(argc > 1 ? argv[1] : NULL);
    else if (!strcmp(a, "terminal")) app_console();
    else if (!strcmp(a, "learn")) app_browser("gamma:gplus");
    return 0;
}
static int c_toast(sh_t *sh, int argc, char **argv, const char *in, sb_t *out) {
    (void)sh; (void)in; (void)out;
    char b[128] = "";
    for (int i = 1; i < argc; i++) { if (i > 1) strlcat(b, " ", sizeof b); strlcat(b, argv[i], sizeof b); }
    wm_toast(b);
    return 0;
}
static int c_apps(sh_t *sh, int argc, char **argv, const char *in, sb_t *out) {
    (void)in;
    const char *verb = argc > 1 ? argv[1] : "list";
    char why[200], line[200];
    bool wants_name = !strcmp(verb, "get") || !strcmp(verb, "remove") || !strcmp(verb, "open");
    if ((wants_name && argc < 3) || (!wants_name && strcmp(verb, "list") && strcmp(verb, "more") && strcmp(verb, "update"))) {
        err_out(sh, "apps", "use: apps, apps more, apps get NAME, apps update, apps open NAME, apps remove NAME");
        return 1;
    }
    apps_t *list = kmalloc_try(sizeof *list);
    if (!list) { err_out(sh, "apps", "there is not enough memory"); return 1; }
    int rc = 0;
    if (!strcmp(verb, "more") || !strcmp(verb, "get") || !strcmp(verb, "update")) {
        if (!apps_fetch(list, why, sizeof why, &sh->t->stop)) { err_out(sh, "apps", why); kfree(list); return 1; }
    } else apps_here(list);
    const app_t *app = wants_name ? app_named(list, argv[2]) : NULL;
    if (wants_name && !app) { err_out(sh, "apps", "there is no app with that name"); rc = 1; }
    else if (!strcmp(verb, "open")) rc = !app_open(app->file);
    else if (!strcmp(verb, "remove")) {
        rc = !app_remove(app->file);
        if (rc) err_out(sh, "apps", "only apps that you installed can be removed");
    }
    else for (int i = 0; i < list->count; i++) {
        const app_t *a = &list->items[i];
        static const char *const states[] = {"new", "update", "ready"};
        if (wants_name && a != app) continue;
        if (!strcmp(verb, "list") || !strcmp(verb, "more")) {
            if (app_hidden(a)) continue;
            snprintf(line, sizeof line, "%-8s %-20s %-6s %s\n", a->group, a->title, a->version, *verb == 'm' ? states[app_state(a)] : a->file);
            sb_puts(out, line);
            continue;
        }
        if (*verb == 'u' && app_state(a) != APP_OLD) continue;
        bool mine = app_changed_here(a->file);
        if (mine) strlcpy(why, "you changed your own copy in Documents; remove it first", sizeof why);
        if (mine || !app_install(list, a, why, sizeof why, &sh->t->stop)) { snprintf(line, sizeof line, "%s: %s", a->title, why); err_out(sh, "apps", line); rc = 1; }
        else { snprintf(line, sizeof line, "%s %s is ready\n", a->title, a->version); sb_puts(out, line); }
    }
    kfree(list);
    return rc;
}
static int c_wallpaper(sh_t *sh, int argc, char **argv, const char *in, sb_t *out) {
    (void)in;
    if (argc < 2) {
        for (int i = 0; wallpaper_name(i); i++) {
            sb_puts(out, strcmp(wallpaper_name(i), wallpaper_current()) ? "  " : "* ");
            sb_puts(out, wallpaper_name(i));
            sb_putc(out, '\n');
        }
        return 0;
    }
    char name[96] = "";
    for (int i = 1; i < argc; i++) { if (i > 1) strlcat(name, " ", sizeof name); strlcat(name, argv[i], sizeof name); }
    const char *why = wallpaper_set(name);
    if (!why) return 0;
    err_out(sh, "wallpaper", why);
    return 1;
}
static int c_power(sh_t *sh, int argc, char **argv, const char *in, sb_t *out) {
    (void)sh; (void)argc; (void)in; (void)out;
    if (!strcmp(argv[0], "reboot") || !strcmp(argv[0], "restart")) wm_restart(); else wm_turn_off();
    return 0;
}
static int c_ver(sh_t *sh, int argc, char **argv, const char *in, sb_t *out) {
    (void)sh; (void)argc; (void)argv; (void)in;
    char b[160];
    snprintf(b, sizeof b, "%s Version %s (%d-bit edition, started by %s), gsh 1.0\n", GAMMA_NAME, GAMMA_VERSION, GAMMA_BITS, boot.firmware);
    sb_puts(out, b);
    return 0;
}
static int c_gfetch(sh_t *sh, int argc, char **argv, const char *in, sb_t *out) {
    (void)argc; (void)argv; (void)in;
    static const char *const logo[] = {
        "     ________",
        "    /  _____/      /",
        "   /  /           /   ___",
        "  /  /           /   (_  )",
        " /  /           /     / /",
        "/__/           /     / /__",
        "              /     (____/",
        "",
        "",
    };
    char cpu[64], mem[24], used[24], info[9][96];
    cpu_brand(cpu, sizeof cpu);
    fmt_size(mem, sizeof mem, boot.total_mem);
    fmt_size(used, sizeof used, heap_used());
    u64 s = now_ms() / 1000;
    snprintf(info[0], 96, "%s@%s", var_text(sh, "USER"), var_text(sh, "HOSTNAME"));
    snprintf(info[1], 96, "--------------------");
    snprintf(info[2], 96, "OS:      %s %s (%d-bit)", GAMMA_NAME, GAMMA_VERSION, GAMMA_BITS);
    snprintf(info[3], 96, "Kernel:  Gamma kernel, %s boot", boot.firmware);
    snprintf(info[4], 96, "Shell:   gsh 1.0");
    snprintf(info[5], 96, "CPU:     %s", cpu);
    snprintf(info[6], 96, "Memory:  %s used of %s", used, mem);
    snprintf(info[7], 96, "Screen:  %ux%u", boot.fb_w, boot.fb_h);
    snprintf(info[8], 96, "Uptime:  %u min", (u32)(s / 60));
    for (int i = 0; i < 9; i++) {
        char line[160];
        int k = strlen(logo[i]);
        strlcpy(line, logo[i], sizeof line);
        while (k < 30) line[k++] = ' ';
        line[k] = 0;
        strlcat(line, info[i], sizeof line);
        strlcat(line, "\n", sizeof line);
        sb_puts(out, line);
    }
    return 0;
}

static int c_dmesg(sh_t *sh, int argc, char **argv, const char *in, sb_t *out) {
    (void)in;
    if (argc > 1) {
        char *old = !strcmp(argv[1], "before") ? journal_before() : NULL;
        if (!old) { err_out(sh, "dmesg", "there is no log of an earlier start"); return 1; }
        sb_puts(out, old);
        kfree(old);
        return 0;
    }
    sb_puts(out, klog_text());
    return 0;
}
static int c_lspci(sh_t *sh, int argc, char **argv, const char *in, sb_t *out) {
    (void)sh; (void)argc; (void)argv; (void)in;
    for (int i = 0; i < pci_count; i++) {
        pci_dev_t *d = &pci_devs[i];
        char b[160];
        snprintf(b, sizeof b, "%02x:%02x.%d  %04x:%04x  %s\n", d->bus, d->dev, d->fn, d->vendor, d->device, pci_class_name(d));
        sb_puts(out, b);
    }
    return 0;
}
static int c_disks(sh_t *sh, int argc, char **argv, const char *in, sb_t *out) {
    (void)sh; (void)argc; (void)argv; (void)in;
    if (!ndisks) sb_puts(out, "No disk drives were found.\n");
    for (int i = 0; i < ndisks; i++) {
        char b[200], sz[24];
        if (!disks[i].read) continue;
        fmt_size(sz, sizeof sz, disks[i].sectors * 512);
        snprintf(b, sizeof b, "%-6s %9s  %s\n", disks[i].name, sz, disks[i].model);
        sb_puts(out, b);
        for (int k = 0; k < nparts; k++) {
            if (parts[k].disk != &disks[i]) continue;
            fmt_size(sz, sizeof sz, parts[k].count * 512);
            snprintf(b, sizeof b, "  part%-2d %9s  %-12s %s\n", k, sz, parts[k].kind, storage_label(k));
            sb_puts(out, b);
        }
    }
    sb_puts(out, "Documents are kept on: ");
    sb_puts(out, storage_where);
    sb_putc(out, '\n');
    return 0;
}
static int part_number(const char *s) { return isdigit(*(starts_with(s, "part") ? s + 4 : s)) ? (int)atoi64(starts_with(s, "part") ? s + 4 : s) : -1; }

static void list_entry(void *ctx, const char *name, bool folder, u32 size) {
    char b[NAME_MAX_LOOK], sz[24];
    fmt_size(sz, sizeof sz, size);
    snprintf(b, sizeof b, "%9s  %s%s\n", folder ? "folder" : sz, name, folder ? "/" : "");
    sb_puts(ctx, b);
}

static int c_lookdisk(sh_t *sh, int argc, char **argv, const char *in, sb_t *out) {
    (void)in;
    if (argc < 2) { err_out(sh, "lookdisk", "which partition? For example: lookdisk 1 /Pictures (see disks)"); return 1; }
    const char *why = vfs_list(part_number(argv[1]), argc > 2 ? argv[2] : "", list_entry, out);
    if (why) err_out(sh, "lookdisk", why);
    return why ? 1 : 0;
}

static int c_fromdisk(sh_t *sh, int argc, char **argv, const char *in, sb_t *out) {
    (void)in; (void)out;
    if (argc < 3) { err_out(sh, "fromdisk", "use: fromdisk 1 /Pictures/cat.png (copies it into Documents)"); return 1; }
    const char *name = strrchr(argv[2], '/');
    char to[96], *data;
    u32 size;
    name = argc > 3 ? argv[3] : name ? name + 1 : argv[2];
    snprintf(to, sizeof to, "docs/%s", name);
    if (fs_find(to)) { err_out(sh, "fromdisk", "Documents already has a file with this name"); return 1; }
    const char *why = vfs_load(part_number(argv[1]), argv[2], &data, &size);
    if (!why) {
        if (!fs_write(to, data, size)) why = fs_error();
        kfree(data);
    }
    if (why) err_out(sh, "fromdisk", why);
    return why ? 1 : 0;
}

static int c_install(sh_t *sh, int argc, char **argv, const char *in, sb_t *out) {
    (void)in;
    if (argc == 1) { app_installer(); return 0; }
    disk_t *d = NULL;
    for (int i = 0; i < ndisks; i++) if (disks[i].read && !strcmp(disks[i].name, argv[1])) d = &disks[i];
    bool erase = argc == 3 && !strcmp(argv[2], "erase");
    const char *why = !d || argc != 3 || (!erase && strcmp(argv[2], "update")) ? "use: install, install DISK update or install DISK erase (see disks)" : install_begin(d, erase ? INSTALL_ERASE : INSTALL_UPDATE);
    if (!why) {
        while (install_step()) {
            wm_pump(false);
            if (sh->t->stop) install_cancel();
        }
        why = install_problem();
    }
    if (why) err_out(sh, "install", why);
    else sb_puts(out, "Gamma 2 is on the disk. Take the USB stick out and restart.\n");
    return why ? 1 : 0;
}

static int c_service(sh_t *sh, int argc, char **argv, const char *in, sb_t *out) {
    (void)in;
    char line[160];
    const char *why = NULL;
    if (argc == 3 && !strcmp(argv[1], "add")) why = service_add(argv[2]);
    else if (argc == 3 && !strcmp(argv[1], "remove")) why = service_remove(argv[2]) ? NULL : "there is no such service";
    else if (argc > 1) why = "use: service, service add NAME.app or service remove NAME.app";
    else if (!service_info(0, line, sizeof line)) sb_puts(out, "No services. service add NAME.app keeps a program running.\n");
    else for (int i = 0; service_info(i, line, sizeof line); i++) sb_puts(out, line);
    if (why) err_out(sh, "service", why);
    return why ? 1 : 0;
}

static int c_usedisk(sh_t *sh, int argc, char **argv, const char *in, sb_t *out) {
    (void)in;
    if (argc < 2) { err_out(sh, "usedisk", "which partition? For example: usedisk 1 (see disks)"); return 1; }
    const char *a = argv[1];
    if (starts_with(a, "part")) a += 4;
    const char *e = storage_use((int)atoi64(a));
    if (e) { err_out(sh, "usedisk", e); return 1; }
    sb_puts(out, "Documents are now kept on ");
    sb_puts(out, storage_where);
    sb_puts(out, ", in the folder GAMMA\\DOCS.\n");
    wm_invalidate(R(0, 0, scr_w, scr_h));
    return 0;
}

static int c_ifconfig(sh_t *sh, int argc, char **argv, const char *in, sb_t *out) {
    (void)sh; (void)argc; (void)argv; (void)in;
    nic_t *n = net_nic();
    if (!n) { sb_puts(out, "No network card with a driver (lspci shows the devices; dmesg tells why).\n"); return 1; }
    char a[16], m[16], g[16], d[16], b[400];
    ip_str(net.ip, a); ip_str(net.mask, m); ip_str(net.gw, g); ip_str(net.dns, d);
    snprintf(b, sizeof b, "%s: %s\n  cable    %s\n  hardware %02x:%02x:%02x:%02x:%02x:%02x\n  address  %s  mask %s\n  gateway  %s\n  DNS      %s\n  packets  %u in, %u out\n",
             n->name, n->model, net.link ? "connected" : "not connected", n->mac[0], n->mac[1], n->mac[2], n->mac[3], n->mac[4], n->mac[5],
             net.ip ? a : "(none yet: asking DHCP)", m, g, d, net.rx_packets, net.tx_packets);
    sb_puts(out, b);
    return 0;
}
static int c_dhcp(sh_t *sh, int argc, char **argv, const char *in, sb_t *out) {
    (void)argc; (void)argv; (void)in;
    if (!net_nic()) { err_out(sh, "dhcp", "no network card"); return 1; }
    net_dhcp_start();
    u64 end = now_ms() + 10000;
    while (!net.ip && now_ms() < end && !sh->t->stop) wm_pump(true);
    if (!net.ip) { err_out(sh, "dhcp", "no answer from a DHCP server"); return 1; }
    char a[16];
    ip_str(net.ip, a);
    sb_puts(out, "Address: "); sb_puts(out, a); sb_putc(out, '\n');
    return 0;
}
static bool host_ip(sh_t *sh, const char *cmd, const char *host, u32 *ip) {
    if (!net.ip) { err_out(sh, cmd, "no network address yet (see ifconfig)"); return false; }
    if (!net_resolve(host, ip)) { char m[160]; snprintf(m, sizeof m, "could not find %s", host); err_out(sh, cmd, m); return false; }
    return true;
}
static int c_ping(sh_t *sh, int argc, char **argv, const char *in, sb_t *out) {
    (void)in;
    if (argc < 2) { err_out(sh, "ping", "ping what? For example: ping 10.0.2.2 or ping example.com"); return 1; }
    int count = 4;
    const char *host = argv[argc - 1];
    for (int i = 1; i < argc - 1; i++) if (!strcmp(argv[i], "-c") && i + 1 < argc - 1) count = (int)atoi64(argv[++i]);
    u32 ip;
    if (!host_ip(sh, "ping", host, &ip)) return 1;
    char a[16], b[160];
    ip_str(ip, a);
    snprintf(b, sizeof b, "PING %s (%s)\n", host, a);
    term_write(sh->t, b, C_TXT);
    int ok = 0;
    for (int i = 0; i < count && !sh->t->stop; i++) {
        int ms = net_ping(ip, 2000);
        if (ms >= 0) { ok++; snprintf(b, sizeof b, "answer from %s: seq=%d time=%d ms\n", a, i + 1, ms); }
        else snprintf(b, sizeof b, "no answer (seq=%d)\n", i + 1);
        term_write(sh->t, b, ms >= 0 ? C_TXT : C_ERR);
        u64 next = now_ms() + 600;
        while (now_ms() < next && !sh->t->stop) wm_pump(true);
    }
    snprintf(b, sizeof b, "%d sent, %d answered\n", count, ok);
    sb_puts(out, b);
    return ok ? 0 : 1;
}
static int c_host(sh_t *sh, int argc, char **argv, const char *in, sb_t *out) {
    (void)in;
    if (argc < 2) { err_out(sh, argv[0], "which name?"); return 1; }
    u32 ip;
    if (!host_ip(sh, argv[0], argv[1], &ip)) return 1;
    char a[16], b[200];
    ip_str(ip, a);
    snprintf(b, sizeof b, "%s has address %s\n", argv[1], a);
    sb_puts(out, b);
    return 0;
}
static int c_fetch(sh_t *sh, int argc, char **argv, const char *in, sb_t *out) {
    (void)in;
    bool save = !strcmp(argv[0], "wget");
    const char *url = NULL, *name = NULL;
    for (int i = 1; i < argc; i++) {
        if ((!strcmp(argv[i], "-O") || !strcmp(argv[i], "-o")) && i + 1 < argc) { name = argv[++i]; save = true; }
        else if (argv[i][0] != '-') url = argv[i];
    }
    if (!url) { err_out(sh, argv[0], "which address? For example: curl http://example.com"); return 1; }
    char full[URL_MAX];
    if (!strstr(url, "://")) snprintf(full, sizeof full, "https://%s", url); else strlcpy(full, url, sizeof full);
    char *data, err[256];
    int len;
    int st = http_get(full, &data, &len, err, sizeof err, NULL, 0, &sh->t->stop);
    if (st < 0) { err_out(sh, argv[0], err); return 1; }
    int rc = st >= 400;
    if (save) {
        char nm[64], path[96];
        if (name) strlcpy(nm, name, sizeof nm);
        else {
            const char *sl = strrchr(full + 8, '/');
            strlcpy(nm, sl && sl[1] ? sl + 1 : "index.html", sizeof nm);
            char *q = strchr(nm, '?'); if (q) *q = 0;
        }
        snprintf(path, sizeof path, "docs/%s", nm);
        if (!fs_write(path, data, len)) { err_out(sh, "wget", fs_error()); rc = 1; }
        else { char b[200]; snprintf(b, sizeof b, "HTTP %d, %d bytes saved as ~/%s\n", st, len, nm); sb_puts(out, b); }
        wm_invalidate(R(0, 0, scr_w, scr_h));
    } else {
        sb_put(out, data, len);
        if (len && data[len - 1] != '\n') sb_putc(out, '\n');
    }
    kfree(data);
    return rc;
}

static int c_help(sh_t *sh, int argc, char **argv, const char *in, sb_t *out);
static int c_type(sh_t *sh, int argc, char **argv, const char *in, sb_t *out);

static const struct { const char *name; cmd_fn fn; const char *help; } cmds[] = {
    {"echo", c_echo, "show text (-n: no new line, -e: understand \\n)"},
    {"printf", c_printf, "show formatted text: printf \"%s is %d\\n\" a 1"},
    {"cat", c_cat, "show files, or join them"},
    {"ls", c_ls, "list files (-l: details)"},
    {"cd", c_cd, "change folder: cd /system, cd .., cd ~"},
    {"pwd", c_pwd, "show the current folder"},
    {"cp", c_cp, "copy a file"},
    {"mv", c_mv, "move or rename a file"},
    {"rm", c_rm, "delete files (-f: no complaint if missing)"},
    {"touch", c_touch, "make an empty file"},
    {"mkdir", c_mkdir, "(the folders of Gamma 2 are fixed)"},
    {"grep", c_grep, "find lines: grep [-i -v -n -c] pattern [files]"},
    {"head", c_head, "first lines (-n N)"},
    {"tail", c_tail, "last lines (-n N)"},
    {"wc", c_wc, "count lines, words and bytes"},
    {"sort", c_sort, "sort lines (-r reverse, -n numbers, -u unique)"},
    {"uniq", c_uniq, "drop repeated lines (-c: count them)"},
    {"cut", c_cut, "pick a column: cut -d, -f2"},
    {"tr", c_tr, "change letters: tr a-z A-Z"},
    {"rev", c_rev, "reverse each line"},
    {"tee", c_tee, "copy what passes through into a file"},
    {"seq", c_seq, "count: seq 5, seq 2 10, seq 10 -1 1"},
    {"test", c_test, "check something: test -f file, test 3 -lt 5"},
    {"[", c_test, "same as test: [ \"$a\" = yes ]"},
    {"true", c_true, "do nothing, successfully"},
    {"false", c_false, "do nothing, unsuccessfully"},
    {"sleep", c_sleep, "wait some seconds"},
    {"date", c_date, "the date and time"},
    {"uptime", c_uptime, "how long Gamma 2 has been running"},
    {"whoami", c_whoami, "your user name"},
    {"accounts", c_accounts, "who can log in here"},
    {"passwd", c_session, "change your password"},
    {"lock", c_session, "lock the screen"},
    {"logout", c_session, "close everything and log out"},
    {"hostname", c_hostname, "this computer's name"},
    {"uname", c_uname, "the system's name (-a: everything)"},
    {"free", c_free, "memory use"},
    {"df", c_df, "the folders and their sizes"},
    {"ps", c_ps, "running programs (windows)"},
    {"kill", c_kill, "close a program: kill ID (see ps)"},
    {"clear", c_clear, "clear the terminal (also Ctrl+L)"},
    {"history", c_history, "commands you typed"},
    {"alias", c_alias, "short names: alias ll='ls -l'"},
    {"unalias", c_unalias, "remove an alias"},
    {"export", c_export, "set a variable: export NAME=value"},
    {"env", c_export, "show the variables"},
    {"set", c_export, "show the variables"},
    {"unset", c_unset, "remove a variable"},
    {"source", c_source, "run a script in this shell"},
    {".", c_source, "same as source"},
    {"sh", c_source, "run a script: sh hello.sh"},
    {"bash", c_source, "same as sh"},
    {"exit", c_exit, "close the terminal"},
    {"break", c_break, "leave a loop"},
    {"continue", c_break, "next turn of a loop"},
    {"return", c_return, "leave a function"},
    {"help", c_help, "this list, or help <command>"},
    {"type", c_type, "what a command is"},
    {"which", c_type, "same as type"},
    {"g+", c_gplus, "run G+: g+ 2 * 21, g+ 'say upper(\"hi\")', g+ -f prog.gp"},
    {"gplus", c_gplus, "same as g+"},
    {"lsusb", c_lsusb, "USB devices that are plugged in"},
    {"beep", c_beep, "play a tone: beep 440 500"},
    {"play", c_play, "play a WAV sound; alone, stop all sound"},
    {"volume", c_volume, "show or set the volume: volume 40, volume off"},
    {"battery", c_battery, "how full the battery is"},
    {"rest", c_rest, "dark screen, programs paused, until a key is pressed"},
    {"js", c_js, "run JavaScript: js program.js, js 'Math.sqrt(2)'"},
    {"apps", c_apps, "your apps; more, get NAME, update, open NAME and remove NAME also work"},
    {"run", c_run, "run a G+ program in its own window: run snake"},
    {"open", c_open, "open a file with its program"},
    {"edit", c_open, "edit a file (G+ programs open in the G+ Editor)"},
    {"gpe", c_app, "open the G+ Editor"},
    {"learn", c_app, "open the G+ lessons"},
    {"browse", c_app, "open the Browser: browse gamma:guide"},
    {"notes", c_app, "open Notes"},
    {"calc", c_app, "open the Calculator"},
    {"sounds", c_app, "open the sound player"},
    {"paint", c_app, "open Paint"},
    {"files", c_app, "open the Documents folder"},
    {"settings", c_app, "open Settings"},
    {"about", c_app, "about Gamma 2"},
    {"terminal", c_app, "open another terminal"},
    {"toast", c_toast, "show a message at the bottom of the screen"},
    {"wallpaper", c_wallpaper, "change the desktop: wallpaper night, wallpaper photo.jpg; alone, list them"},
    {"gfetch", c_gfetch, "Gamma 2 and this computer, at a glance"},
    {"ver", c_ver, "the Gamma 2 version"},
    {"devices", c_devices, "The parts of this computer and whether they have a driver"},
    {"wifi", c_wifi, "Wi-Fi: wifi search, wifi join NAME PASSWORD, wifi leave"},
    {"ifconfig", c_ifconfig, "the network: address, cable, packets"},
    {"ip", c_ifconfig, "same as ifconfig"},
    {"dhcp", c_dhcp, "ask the network for an address again"},
    {"ping", c_ping, "is a computer reachable? ping example.com"},
    {"host", c_host, "look up a name: host example.com"},
    {"nslookup", c_host, "same as host"},
    {"curl", c_fetch, "show a web address: curl http://example.com"},
    {"wget", c_fetch, "save a web address in Documents: wget URL [-O name]"},
    {"dmesg", c_dmesg, "the log of Gamma 2 (dmesg before: of the last time)"},
    {"service", c_service, "programs that always run: service add NAME.app"},
    {"lookdisk", c_lookdisk, "look at another disk: lookdisk 1 /folder"},
    {"fromdisk", c_fromdisk, "copy a file from another disk: fromdisk 1 /folder/file"},
    {"lspci", c_lspci, "the devices inside the computer"},
    {"install", c_install, "put Gamma 2 on a disk: install, or install DISK update|erase"},
    {"disks", c_disks, "disk drives and partitions (also lsblk)"},
    {"lsblk", c_disks, "same as disks"},
    {"usedisk", c_usedisk, "keep Documents on a FAT partition: usedisk 1"},
    {"shutdown", c_power, "turn the computer off"},
    {"reboot", c_power, "restart the computer"},
};
#define NCMDS ((int)(sizeof cmds / sizeof cmds[0]))

static int c_help(sh_t *sh, int argc, char **argv, const char *in, sb_t *out) {
    (void)sh; (void)in;
    if (argc > 1) {
        for (int i = 0; i < NCMDS; i++) if (!strcmp(cmds[i].name, argv[1])) { sb_puts(out, cmds[i].name); sb_puts(out, " - "); sb_puts(out, cmds[i].help); sb_putc(out, '\n'); return 0; }
        sb_puts(out, "No such command.\n");
        return 1;
    }
    sb_puts(out, "gsh, the Gamma Shell. It works much like Bash:\n"
                 "  a | b   pipe     > file  write   >> file  append   < file  read\n"
                 "  a && b  if ok    a || b  if not  a ; b    then     $NAME  $(cmd)  $((1+2))\n"
                 "  if ...; then ...; else ...; fi    for x in a b; do ...; done    while ...; do ...; done\n"
                 "  name() { ...; }   'quotes'  \"quotes\"   *.txt   ~   Up/Down: history   Tab: complete\n"
                 "Commands (help <command> tells more):\n");
    int col = 0;
    for (int i = 0; i < NCMDS; i++) {
        int l = strlen(cmds[i].name);
        if (col + 11 > 88) { sb_putc(out, '\n'); col = 0; }
        sb_puts(out, "  ");
        sb_puts(out, cmds[i].name);
        for (int k = l; k < 9; k++) sb_putc(out, ' ');
        col += 11;
    }
    sb_puts(out, "\nGamma's own: g+ runs G+ code right here, run starts a G+ app, gfetch shows the system.\n");
    return 0;
}
static int c_type(sh_t *sh, int argc, char **argv, const char *in, sb_t *out) {
    (void)in;
    int rc = 0;
    for (int i = 1; i < argc; i++) {
        char b[200];
        const char *al = getalias(sh, argv[i]);
        bool fn = false, bi = false;
        for (int k = 0; k < sh->nfns; k++) if (!strcmp(sh->fns[k].name, argv[i])) fn = true;
        for (int k = 0; k < NCMDS; k++) if (!strcmp(cmds[k].name, argv[i])) bi = true;
        if (al) snprintf(b, sizeof b, "%s is an alias for '%s'\n", argv[i], al);
        else if (fn) snprintf(b, sizeof b, "%s is a shell function\n", argv[i]);
        else if (bi) snprintf(b, sizeof b, "%s is a gsh command\n", argv[i]);
        else { snprintf(b, sizeof b, "%s: not found\n", argv[i]); rc = 1; }
        sb_puts(out, b);
    }
    return rc;
}

static int exec(sh_t *sh, gnode *n, const char *in, sb_t *out);

static int call_function(sh_t *sh, gnode *body, const char *in, sb_t *out) {
    if (!body) return 0;
    body->users++;
    int rc = exec(sh, body, in, out);
    gfree(body);
    return rc;
}

static bool save_output(sh_t *sh, const char *path, const sb_t *text, bool append) {
    const file_t *old = append ? fs_find(path) : NULL;
    sb_t all = {0};
    if (old) sb_put(&all, old->data, old->size);
    sb_put(&all, text->s, text->len);
    bool ok = fs_write(path, sb_str(&all), all.len) != NULL;
    sb_free(&all);
    if (!ok) err_out(sh, "gsh", fs_error());
    wm_invalidate(R(0, 0, scr_w, scr_h));
    return ok;
}

static int exec_simple(sh_t *sh, gnode *n, const char *in, sb_t *out) {
    char *argv[128];
    int argc = 0;
    bool gp = n->nw && (!strcmp(n->words[0], "g+") || !strcmp(n->words[0], "gplus"));
    for (int i = 0; i < n->nw; i++) {
        no_glob = gp && i;
        expand(sh, n->words[i], argv, &argc, 127);
        no_glob = false;
    }
    argv[argc] = NULL;
    int first = 0;
    while (first < argc) {
        char *eq = strchr(argv[first], '=');
        if (!eq || eq == argv[first]) break;
        bool ok = true;
        for (char *p = argv[first]; p < eq; p++) if (!isalnum(*p) && *p != '_') ok = false;
        if (!ok) break;
        *eq = 0;
        setvar(sh, argv[first], eq + 1);
        first++;
    }
    int rc = 0;
    const char *inp = in;
    char *in_copy = NULL;
    sb_t file_out = {0};
    sb_t *o = out;
    const char *out_path = NULL;
    char pathbuf[96], err_path[96] = "";
    sb_t errors = {0}, *saved_errs = sh->errs;
    bool append = false, err_append = false;
    for (int i = 0; i < n->nr; i++) {
        char *fw[4]; int fn = 0;
        if (n->r[i].t == TK_ERROUT) { sh->errs = o; continue; }
        expand(sh, n->r[i].w, fw, &fn, 4);
        const char *name = fn ? fw[0] : "";
        char d[16], f[96];
        if (n->r[i].t == TK_LT) {
            file_t *fl = resolve(sh, name, d, f) == P_FILE ? fs_find(f) : NULL;
            if (!fl) { err_out(sh, "gsh", "cannot read that file"); rc = 1; }
            else { kfree(in_copy); in_copy = strdup(fl->data); inp = in_copy; }
        } else if (n->r[i].t == TK_ERR || n->r[i].t == TK_ERRADD) {
            if (!strcmp(name, "/dev/null")) sh->errs = &errors;
            else if (resolve(sh, name, d, f) != P_FILE) { err_out(sh, "gsh", "that is not a file name"); rc = 1; }
            else { strlcpy(err_path, f, sizeof err_path); err_append = n->r[i].t == TK_ERRADD; sh->errs = &errors; }
        }
        else {
            if (!strcmp(name, "/dev/null")) { o = &file_out; out_path = NULL; }
            else if (resolve(sh, name, d, f) != P_FILE) { err_out(sh, "gsh", "that is not a file name"); rc = 1; }
            else { strlcpy(pathbuf, f, sizeof pathbuf); out_path = pathbuf; append = n->r[i].t == TK_GTGT; o = &file_out; }
        }
        for (int k = 0; k < fn; k++) kfree(fw[k]);
    }
    if (rc) goto done;
    if (first >= argc) goto done;

    const char *cmd = argv[first];
    int cargc = argc - first;
    char **cargv = argv + first;
    for (int i = 0; i < sh->nfns; i++)
        if (!strcmp(sh->fns[i].name, cmd)) {
            char *saved[10]; int sn = sh->nargs;
            memcpy(saved, sh->args, sizeof saved);
            sh->nargs = MIN(cargc - 1, 9);
            for (int k = 1; k <= sh->nargs; k++) sh->args[k] = cargv[k];
            sh->depth++;
            rc = sh->depth > 40 ? (err_out(sh, cmd, "functions call each other too deeply"), 1) : call_function(sh, sh->fns[i].body, inp, o);
            sh->depth--;
            sh->brk = false;
            memcpy(sh->args, saved, sizeof saved);
            sh->nargs = sn;
            goto written;
        }
    for (int i = 0; i < NCMDS; i++)
        if (!strcmp(cmds[i].name, cmd)) { rc = cmds[i].fn(sh, cargc, cargv, inp, o); goto written; }
    {
        char d[16], f[96];
        const char *p = cmd;
        if (p[0] == '.' && p[1] == '/') p += 2;
        if (resolve(sh, p, d, f) == P_FILE && fs_find(f)) {
            if (ends_with_ci(f, ".gp")) { gp_run_file(f); rc = 0; goto written; }
            if (ends_with_ci(f, ".app")) { rc = run_program(sh, fs_find(f), cargc, cargv, inp, o); goto written; }
            rc = run_script(sh, p, cargc, cargv, inp, o);
            goto written;
        }
    }
    {
        char path[96];
        snprintf(path, sizeof path, "system/%s.app", cmd);
        file_t *program = fs_find(path);
        if (program) { rc = run_program(sh, program, cargc, cargv, inp, o); goto written; }
    }
    {
        char m[160];
        snprintf(m, sizeof m, "command not found (type help for the list)");
        err_out(sh, cmd, m);
        rc = 127;
    }
written:
    if (out_path && !save_output(sh, out_path, &file_out, append)) rc = 1;
done:
    sh->errs = saved_errs;
    if (err_path[0] && !save_output(sh, err_path, &errors, err_append)) rc = 1;
    sb_free(&errors);
    sb_free(&file_out);
    kfree(in_copy);
    for (int i = 0; i < argc; i++) kfree(argv[i]);
    return rc;
}

static int exec_node(sh_t *sh, gnode *n, const char *in, sb_t *out);
static int exec_with_files(sh_t *sh, gnode *n, const char *in, sb_t *out);
static int exec(sh_t *sh, gnode *n, const char *in, sb_t *out) {
    if (sh->running >= MAX_RUNNING) { err_out(sh, "gsh", "this command is nested too deeply"); sh->exit_req = true; return sh->status = 1; }
    sh->running++;
    int rc = exec_with_files(sh, n, in, out);
    sh->running--;
    return rc;
}
static int exec_with_files(sh_t *sh, gnode *n, const char *in, sb_t *out) {
    if (!n || n->k == G_SIMPLE || !n->nr) return exec_node(sh, n, in, out);
    char *in_copy = NULL;
    const char *out_path = NULL;
    char pathbuf[96];
    bool append = false;
    for (int i = 0; i < n->nr; i++) {
        char *fw[4]; int fn = 0;
        expand(sh, n->r[i].w, fw, &fn, 4);
        char d[16], f[96];
        if (fn && resolve(sh, fw[0], d, f) == P_FILE) {
            if (n->r[i].t == TK_LT) { file_t *fl = fs_find(f); if (fl) { kfree(in_copy); in_copy = strdup(fl->data); } }
            else { strlcpy(pathbuf, f, sizeof pathbuf); out_path = pathbuf; append = n->r[i].t == TK_GTGT; }
        }
        for (int k = 0; k < fn; k++) kfree(fw[k]);
    }
    sb_t o = {0};
    int rc = exec_node(sh, n, in_copy ? in_copy : in, out_path ? &o : out);
    if (out_path) {
        if (!save_output(sh, out_path, &o, append)) rc = 1;
    }
    sb_free(&o);
    kfree(in_copy);
    return rc;
}

static void show_now(sh_t *sh, sb_t *out) {
    if (out != sh->top || !out->len) return;
    term_write(sh->t, out->s, C_TXT);
    out->len = 0;
    out->s[0] = 0;
}

static int exec_node(sh_t *sh, gnode *n, const char *in, sb_t *out) {
    if (!n || sh->exit_req || sh->t->stop) return sh->status;
    int rc = 0;
    switch (n->k) {
    case G_SIMPLE: rc = exec_simple(sh, n, in, out); break;
    case G_PIPE: {
        sb_t mid = {0};
        exec(sh, n->a, in, &mid);
        rc = exec(sh, n->b, sb_str(&mid), out);
        sb_free(&mid);
        break;
    }
    case G_AND: rc = exec(sh, n->a, in, out); if (!rc && !sh->brk && !sh->cont) rc = exec(sh, n->b, in, out); break;
    case G_OR: rc = exec(sh, n->a, in, out); if (rc && !sh->brk && !sh->cont) rc = exec(sh, n->b, in, out); break;
    case G_SEQ:
        for (; n && n->k == G_SEQ; n = n->b) {
            exec(sh, n->a, in, out);
            if (sh->brk || sh->cont || sh->exit_req || sh->t->stop) return sh->status;
            show_now(sh, out);
            wm_pump(false);
        }
        rc = exec(sh, n, in, out);
        break;
    case G_GROUP: rc = exec(sh, n->a, in, out); break;
    case G_IF:
        if (!exec(sh, n->a, in, out)) rc = exec(sh, n->b, in, out);
        else if (n->c) rc = exec(sh, n->c, in, out);
        break;
    case G_FOR: {
        char *items[256];
        int ni = 0;
        for (int i = 0; i < n->nw; i++) expand(sh, n->words[i], items, &ni, 256);
        for (int i = 0; i < ni && !sh->exit_req; i++) {
            setvar(sh, n->name, items[i]);
            rc = exec(sh, n->a, in, out);
            show_now(sh, out);
            wm_pump(false);
            if (sh->brk) { sh->brk = false; break; }
            sh->cont = false;
            if (sh->t->stop) break;
        }
        for (int i = 0; i < ni; i++) kfree(items[i]);
        break;
    }
    case G_WHILE: case G_UNTIL: {
        for (int guard = 0; guard < 1000000 && !sh->exit_req; guard++) {
            int c = exec(sh, n->a, in, out);
            if ((c == 0) != (n->k == G_WHILE)) break;
            rc = exec(sh, n->b, in, out);
            show_now(sh, out);
            if (sh->brk) { sh->brk = false; break; }
            sh->cont = false;
            if (guard % 64 == 0) wm_pump(false);
            if (sh->t->stop) break;
        }
        break;
    }
    case G_FUNC: {
        int slot = -1;
        for (int i = 0; i < sh->nfns; i++) if (!strcmp(sh->fns[i].name, n->name)) slot = i;
        if (slot >= 0) gfree(sh->fns[slot].body);
        else if (sh->nfns < MAX_FUNCTIONS) slot = sh->nfns++;
        else { err_out(sh, "gsh", "there are too many functions"); rc = 1; break; }
        strlcpy(sh->fns[slot].name, n->name, sizeof sh->fns[slot].name);
        sh->fns[slot].body = n->a;
        if (n->a) n->a->users++;
        break;
    }
    }
    sh->status = rc;
    return rc;
}

static int run_line(sh_t *sh, const char *line, const char *in, sb_t *out) {
    toks_t ts = {0};
    const char *e = tokenize(line, &ts);
    if (e) { err_out(sh, "gsh", e); tk_free(&ts); sh->status = 2; return 2; }
    ps_t p = {sh, &ts, "", 0};
    gnode *n = p_list(&p, NULL);
    int rc;
    if (p.err[0]) { err_out(sh, "gsh", p.err); rc = sh->status = 2; }
    else rc = exec(sh, n, in, out);
    gfree(n);
    tk_free(&ts);
    return rc;
}

static void prompt_text(sh_t *sh, char *b, int n) {
    const char *dir = !sh->cwd[0] ? "/" : !strcmp(sh->cwd, "docs") ? "~" : !strcmp(sh->cwd, "system") ? "/system" : "/gplus";
    snprintf(b, n, "%s@%s:%s$ ", var_text(sh, "USER"), var_text(sh, "HOSTNAME"), dir);
}

static void term_paint(window_t *w, rect_t c) {
    term_t *t = w->st;
    gfx_fill(c.x, c.y, c.w, c.h, 0x000000);
    int lh = font_mono.height + 1, a = font_glyph(&font_mono, 'm')->adv;
    int vis = (c.h - 8) / lh;
    int total = t->n + 1;
    int first = MAX(0, total - vis - t->scroll);
    int y = c.y + 4;
    for (int i = first; i < t->n && y < c.y + c.h; i++, y += lh) gfx_text(&font_mono, c.x + 6, y, t->lines[i].s, t->lines[i].c);
    if (y < c.y + c.h && !t->busy) {
        char pr[96];
        prompt_text(t->sh, pr, sizeof pr);
        int x = gfx_text(&font_mono, c.x + 6, y, pr, C_PROMPT);
        gfx_text(&font_mono, x, y, t->in.buf, C_HI);
        if (caret_visible && wm_focused() == w) gfx_fill(x + t->in.cur * a, y + font_mono.height - 3, a, 2, C_HI);
    }
}

static void complete(term_t *t) {
    char *b = t->in.buf;
    int end = t->in.cur, st = end;
    while (st > 0 && b[st - 1] != ' ') st--;
    char word[96];
    int wl = MIN(end - st, 95);
    memcpy(word, b + st, wl);
    word[wl] = 0;
    bool first = true;
    for (int i = 0; i < st; i++) if (b[i] != ' ') first = false;
    char cands[48][72];
    int nc = 0;
    if (first) {
        for (int i = 0; i < NCMDS && nc < 48; i++) if (starts_with(cmds[i].name, word)) strlcpy(cands[nc++], cmds[i].name, 72);
        for (int i = 0; i < t->sh->nalias && nc < 48; i++) if (starts_with(t->sh->alias[i].name, word)) strlcpy(cands[nc++], t->sh->alias[i].name, 72);
    }
    const char *slash = strrchr(word, '/');
    char dirpart[80] = "", d[16], f[96];
    const char *pre = word;
    if (slash) { strlcpy(dirpart, word, MIN((int)(slash - word) + 2, 80)); pre = slash + 1; }
    int k = resolve(t->sh, dirpart[0] ? dirpart : ".", d, f);
    if (k == P_DIR) {
        int fo = folder_id(d);
        for (int i = 0; i < FS_MAX && nc < 48; i++)
            if (fs_files[i].used && fs_files[i].folder == fo && !strncasecmp(fs_files[i].name, pre, strlen(pre)))
                snprintf(cands[nc++], 72, "%s%s", dirpart, fs_files[i].name);
    } else if (k == P_ROOT) {
        for (int i = 0; i < 3 && nc < 48; i++) if (starts_with(dirs[i], pre)) snprintf(cands[nc++], 72, "%s%s/", dirpart, dirs[i]);
    }
    if (!nc) return;
    int common = strlen(cands[0]);
    for (int i = 1; i < nc; i++) { int j = 0; while (j < common && tolower(cands[i][j]) == tolower(cands[0][j])) j++; common = j; }
    if (common > wl) {
        char rest[256];
        strlcpy(rest, b + end, sizeof rest);
        char nb[256];
        snprintf(nb, sizeof nb, "%.*s%.*s%s%s", st, b, common, cands[0], (nc == 1 && cands[0][common - 1] != '/') ? " " : "", rest);
        le_set(&t->in, nb);
        t->in.cur = st + common + ((nc == 1 && cands[0][common - 1] != '/') ? 1 : 0);
    } else if (nc > 1) {
        char pr[96];
        prompt_text(t->sh, pr, sizeof pr);
        sb_t l = {0};
        sb_puts(&l, pr);
        sb_puts(&l, b);
        term_write(t, l.s, C_TXT);
        sb_free(&l);
        sb_t list = {0};
        for (int i = 0; i < nc; i++) { sb_puts(&list, cands[i]); sb_puts(&list, "  "); }
        term_write(t, list.s, C_PROMPT);
        sb_free(&list);
    }
}

static void term_free(term_t *t) {
    sh_t *sh = t->sh;
    for (int i = 0; i < sh->nvars; i++) kfree(sh->vars[i].val);
    for (int i = 0; i < sh->nalias; i++) kfree(sh->alias[i].val);
    for (int i = 0; i < sh->nfns; i++) gfree(sh->fns[i].body);
    kfree(sh);
    for (int i = 0; i < t->n; i++) kfree(t->lines[i].s);
    for (int i = 0; i < t->nhist; i++) kfree(t->hist[i]);
    kfree(t);
}

static void term_enter(window_t *w, term_t *t) {
    char line[256];
    strlcpy(line, t->in.buf, sizeof line);
    if (!strcmp(line, "!!") && t->nhist) strlcpy(line, t->hist[t->nhist - 1], sizeof line);
    char pr[96];
    prompt_text(t->sh, pr, sizeof pr);
    sb_t echo = {0};
    sb_puts(&echo, pr);
    term_write(t, echo.s, C_PROMPT);
    t->lines[t->n - 1].c = C_PROMPT;
    sb_free(&echo);
    {
        char *old = t->lines[t->n - 1].s;
        sb_t both = {0};
        sb_puts(&both, old);
        sb_puts(&both, line);
        kfree(old);
        t->lines[t->n - 1].s = strdup(both.s);
        sb_free(&both);
    }
    le_set(&t->in, "");
    const char *p = line;
    while (*p == ' ') p++;
    if (*p) {
        if (!t->nhist || strcmp(t->hist[t->nhist - 1], line)) {
            if (t->nhist == 64) { kfree(t->hist[0]); memmove(t->hist, t->hist + 1, sizeof(char *) * 63); t->nhist--; }
            t->hist[t->nhist++] = strdup(line);
        }
        t->hpos = t->nhist;
        t->stop = t->sh->brk = t->sh->cont = false;
        t->busy++;
        wm_invalidate_win(w);
        sb_t out = {0};
        t->sh->top = &out;
        run_line(t->sh, line, "", &out);
        t->sh->top = NULL;
        if (out.len) term_write(t, out.s, C_TXT);
        sb_free(&out);
        t->busy--;
        if (t->stop && !w->closing) term_write(t, "^C", C_ERR);
        if (t->sh->exit_req) { t->sh->exit_req = false; wm_close_later(w); return; }
    }
    t->scroll = 0;
    wm_invalidate_win(w);
}

static void term_key(window_t *w, key_t k) {
    term_t *t = w->st;
    bool ctrl = k.mods & MOD_CTRL;
    if (t->busy) {
        if (ctrl && (k.key == 'c' || k.key == 'C')) t->stop = true;
        return;
    }
    if (k.key == K_ENTER) { term_enter(w, t); return; }
    if (ctrl && (k.key == 'l' || k.key == 'L')) { c_clear(t->sh, 0, NULL, "", NULL); return; }
    if (ctrl && (k.key == 'c' || k.key == 'C')) {
        char pr[96];
        prompt_text(t->sh, pr, sizeof pr);
        sb_t l = {0};
        sb_puts(&l, pr); sb_puts(&l, t->in.buf); sb_puts(&l, "^C");
        term_write(t, l.s, C_PROMPT);
        sb_free(&l);
        le_set(&t->in, "");
        return;
    }
    if (k.key == K_TAB) { complete(t); wm_invalidate_win(w); return; }
    if (k.key == K_UP || k.key == K_DOWN) {
        if (!t->nhist) return;
        t->hpos = CLAMP(t->hpos + (k.key == K_UP ? -1 : 1), 0, t->nhist);
        le_set(&t->in, t->hpos < t->nhist ? t->hist[t->hpos] : "");
        wm_invalidate_win(w);
        return;
    }
    if (k.key == K_PGUP || k.key == K_PGDN) { t->scroll = CLAMP(t->scroll + (k.key == K_PGUP ? 10 : -10), 0, t->n); wm_invalidate_win(w); return; }
    if (le_key(&t->in, k)) wm_invalidate_win(w);
}
static void term_mouse(window_t *w, int ev, int x, int y, int b) {
    term_t *t = w->st;
    (void)x; (void)y;
    if (ev == EV_WHEEL) { t->scroll = CLAMP(t->scroll + b * 3, 0, t->n); wm_invalidate_win(w); }
}
static void term_tick(window_t *w, u64 now) { (void)now; wm_invalidate_win(w); }
static void term_close(window_t *w) { term_free(w->st); }
static void term_stop(window_t *w) { ((term_t *)w->st)->stop = true; }

static const char hello_sh[] =
    "#!/system/gsh\n"
    "# A gsh script. Run it with:  sh hello.sh  or  ./hello.sh Ada\n"
    "name=${1:-friend}\n"
    "echo \"Hello, $name! Today is $(date)\"\n"
    "for f in *.txt; do\n"
    "    echo \"$f has $(wc -l < $f) lines\"\n"
    "done\n"
    "if [ -f mypage.html ]; then echo 'Your web page is in ~/mypage.html'; fi\n"
    "g+ 'say \"G+ says: 6 x 7 is\", 6 * 7'\n";

void app_console(void) {
    window_t *w = wm_open("Terminal - gsh", &ic_console_16, 680, 420);
    if (!w) return;
    term_t *t = kcalloc(sizeof(term_t));
    sh_t *sh = kcalloc(sizeof(sh_t));
    t->w = w;
    t->sh = sh;
    sh->t = t;
    strlcpy(sh->cwd, "docs", sizeof sh->cwd);
    setvar(sh, "HOME", "/docs");
    setvar(sh, "PWD", "/docs");
    setvar(sh, "USER", account_now());
    setvar(sh, "HOSTNAME", GAMMA_BITS == 64 ? "gamma64" : "gamma32");
    setvar(sh, "SHELL", "/system/gsh");
    setvar(sh, "OS", "Gamma 2");
    setalias(sh, "ll", "ls -l");
    setalias(sh, "la", "ls -l");
    setalias(sh, "cls", "clear");
    setalias(sh, "dir", "ls -l");
    setalias(sh, "type", "cat");
    if (!fs_find("docs/hello.sh")) fs_write("docs/hello.sh", hello_sh, strlen(hello_sh));
    w->st = t;
    w->paint = term_paint;
    w->key = term_key;
    w->mouse = term_mouse;
    w->tick = term_tick;
    w->close = term_close;
    w->stop = term_stop;
    w->cursor = CUR_TEXT;
    term_write(t, "Gamma Shell (gsh) 1.0 on " GAMMA_NAME ". Type help for the commands, gfetch for a look at the system.", C_HI);
}

void gsh_feed(const char *line) {
    window_t *w = wm_focused();
    if (!w || w->key != term_key) return;
    term_t *t = w->st;
    le_set(&t->in, line);
    wm_key((key_t){.key = K_ENTER});
}
