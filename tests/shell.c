#include "host.h"
#include "../kernel/gsh.c"

static sh_t *shell;
static datetime_t clock_set;
bool storage_save(const char *name, const char *data, u32 size) { return true; }
bool storage_remove(const char *name) { return true; }
const char *account_now(void) { return "gamma"; }
int accounts_count(void) { return 0; }
void rtc_write(const datetime_t *d) { clock_set = *d; }

static void try_line(const char *line, const char *want) {
    sb_t out = {0}, errors = {0};
    shell->t->stop = shell->brk = shell->cont = false;
    shell->errs = &errors;
    run_line(shell, line, "", &out);
    shell->errs = NULL;
    sb_puts(&out, sb_str(&errors));
    bool good = want ? !strcmp(sb_str(&out), want) : true;
    CHECK(line, good);
    if (!good) printf("    got  [%s]\n    want [%s]\n", sb_str(&out), want);
    sb_free(&out);
    sb_free(&errors);
}

static char *repeated(const char *start, const char *part, int times, const char *end) {
    sb_t b = {0};
    sb_puts(&b, start);
    for (int i = 0; i < times; i++) sb_puts(&b, part);
    sb_puts(&b, end);
    return b.s;
}

static void survives(const char *what, char *line) {
    sb_t out = {0}, errors = {0};
    shell->exit_req = false;
    shell->errs = &errors;
    run_line(shell, line, "", &out);
    shell->errs = NULL;
    shell->exit_req = false;
    CHECK(what, true);
    printf("    said: %.90s\n", errors.len ? errors.s : sb_str(&out));
    sb_free(&out);
    sb_free(&errors);
    kfree(line);
}

int main(void) {
    term_t *t = kcalloc(sizeof *t);
    shell = kcalloc(sizeof *shell);
    t->sh = shell;
    shell->t = t;
    strlcpy(shell->cwd, "docs", sizeof shell->cwd);
    try_line("echo hello", "hello\n");
    try_line("echo a b > f1; cat f1", "a b\n");
    try_line("echo $(echo in > f2) out > f3; cat f2 f3", "in\nout\n");
    try_line("echo more >> f1; wc -l < f1 | tr -d ' '", NULL);
    try_line("cat missing 2>/dev/null; echo $?", "1\n");
    try_line("cat missing 2> why; cat why", "cat: missing: no such file\n");
    try_line("cat missing 2>&1 | wc -l | tr -d ' '", NULL);
    try_line("alias x=\"don't\"; x", NULL);
    try_line("alias y=''; y", NULL);
    try_line("alias x='echo fine'", "");
    try_line("x", "fine\n");
    try_line("for a in $(echo 1 2 3); do echo \"<$a>\"; done | tail -1", "<3>\n");
    try_line("break; echo after", NULL);
    try_line("unset USER; whoami", "gamma\n");
    try_line("echo $(( -9223372036854775807 - 1 ))", "-9223372036854775808\n");
    try_line("echo $(( (-9223372036854775807 - 1) / -1 ))", "-9223372036854775808\n");
    try_line("echo $(( (-9223372036854775807 - 1) % -1 ))", "0\n");
    try_line("f() { echo one; }; f; f() { echo two; }; f", "one\ntwo\n");
    try_line("f() { echo a; f() { echo b; }; echo c; }; f; f", "a\nc\nb\n");
    try_line("sleep 1 & echo no", NULL);
    try_line("for i in 1 2 3; do [ $i = 2 ] && continue; echo $i; done", "1\n3\n");
    try_line("if false; then echo a; elif true; then echo b; fi", "b\n");
    try_line("date 2027-02-29 10:00 2>&1", NULL);
    try_line("date 2026-12-31 18:30 > /dev/null", "");
    CHECK("the clock was set", clock_set.month == 12 && clock_set.day == 31 && clock_set.hour == 18 && clock_set.min == 30);
    try_line("rm f1 f2 f3 why; ls *.zzz", NULL);
    survives("2,000 nested $((", repeated("echo $((", "(", 2000, "1"));
    survives("5,000 minus signs", repeated("echo $((", "-", 5000, "1))"));
    survives("3,000 nested {", repeated("", "{ ", 3000, "echo a"));
    survives("3,000 nested $(", repeated("echo ", "$(echo ", 3000, ""));
    survives("a function that calls itself", strdup("r() { r; }; r"));
    survives("an alias that calls itself", strdup("alias q='q q'; q"));
    survives("a long chain of &&", repeated("true", " && true", 5000, ""));
    try_line("echo \"b 2\" > s; echo \"a 2\" >> s; echo \"c 1\" >> s; echo \"a 2\" >> s; sort s", "a 2\na 2\nb 2\nc 1\n");
    try_line("echo abcdef | head -c 3", "abc");
    try_line("echo abcdef | tail -c4", "def\n");
    try_line("sort -ru s", "c 1\nb 2\na 2\n");
    try_line("seq 12 | sort -n | head -3", "1\n2\n3\n");
    try_line("seq 12 | sort -rn | head -2", "12\n11\n");
    survives("a long list", repeated("true", "; true", 5000, ""));
    u32 seed = 7;
    static const char *const bits[] = {"if", "then", "fi", "for x in", "do", "done", "{", "}", "(", ")", "$(", "$((", "))", "'", "\"", "|", "&&", ";", ">", "2>", "<", "a", "$x", "${x:-", "echo", "f()", "while", "*", "&", "1", "\\"};
    for (int round = 0; round < 60000; round++) {
        sb_t line = {0}, out = {0}, errors = {0};
        for (int n = 1 + (seed >> 8) % 12; n > 0; n--) {
            seed = seed * 1103515245 + 12345;
            sb_puts(&line, bits[(seed >> 16) % ARRAY_LEN(bits)]);
            if (seed & 0x4000) sb_putc(&line, ' ');
        }
        if (strstr(line.s, "while")) { sb_free(&line); continue; }
        shell->errs = &errors;
        shell->exit_req = false;
        run_line(shell, line.s, "", &out);
        shell->errs = NULL;
        sb_free(&line); sb_free(&out); sb_free(&errors);
    }
    CHECK("60,000 random command lines", true);
    printf("%d failed\n", test_failures);
    return test_failures != 0;
}
