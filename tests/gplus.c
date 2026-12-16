#include "host.h"
#include "../kernel/gplus.h"

static char said[8192];
static void say(void *u, const char *s) { strlcpy(said + strlen(said), s, sizeof said - strlen(said)); }

static void try_code(const char *what, const char *code, const char *want) {
    gp_host h = {0};
    h.say = say;
    said[0] = 0;
    gp *g = gp_new(code, &h);
    if (!gp_error(g)) gp_run(g);
    const char *e = gp_error(g);
    if (e) say(NULL, e);
    bool good = strstr(said, want) != NULL;
    CHECK(what, good);
    if (!good) printf("    got [%.300s]\n", said);
    gp_free(g);
}

static char *repeated(const char *start, const char *part, int times, const char *end) {
    usize n = strlen(part), at = strlen(start);
    char *s = malloc(at + n * times + strlen(end) + 1);
    memcpy(s, start, at);
    for (int i = 0; i < times; i++, at += n) memcpy(s + at, part, n);
    strlcpy(s + at, end, strlen(end) + 1);
    return s;
}

int main(void) {
    try_code("sums", "say 2 + 3 * 4", "14");
    try_code("40 brackets", repeated(repeated("say ", "(", 40, "7"), ")", 40, ""), "7");
    try_code("5,000 brackets", repeated("say ", "(", 5000, "7"), "too many brackets");
    try_code("5,000 lists", repeated("say ", "[", 5000, "7"), "too many brackets");
    try_code("5,000 minus signs", repeated("say ", "- ", 5000, "7"), "too many brackets");
    try_code("5,000 times not", repeated("say ", "not ", 5000, "true"), "too many brackets");
    try_code("5,000 times if", repeated("", "if true\n", 5000, "say 1\n"), "too many brackets");
    try_code("1,000 plus signs", repeated("say 1", "+1", 1000, ""), "1001");
    try_code("5,000 plus signs", repeated("say 1", "+1", 5000, ""), "too many things at once");
    try_code("a list that holds itself", "a = [1]\nadd a to a\nsay a", "...");
    try_code("comparing lists that hold themselves", "a = [1]\nadd a to a\nb = [1]\nadd b to b\nsay a = b, a = a", "true");
    try_code("a list 200,000 levels deep", "a = []\nrepeat 200000 times\nb = [a]\na = b\nend\nsay \"made it\"", "made it");
    try_code("a function that calls itself", "function f(n)\nreturn f(n + 1)\nend\nsay f(1)", "too deeply");
    try_code("records and lists", "p = {name: \"Ada\", nums: [1, 2]}\nsay p", "Ada");
    printf("%d failed\n", test_failures);
    return test_failures != 0;
}
