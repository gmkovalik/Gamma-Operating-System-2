#include "gamma.h"

/* post.app listen       waits for letters and shows them
   post.app NAME words   sends words to a running program
   As a service (service add post.app) it listens too. The letter stop ends it,
   and the letter crash makes it fail, so you can watch Gamma start it again. */

static int same(const char *a, const char *b) { while (*a && *a == *b) a++, b++; return *a == *b; }

static void listen(void) {
    char from[NAME_ROOM], text[LETTER_ROOM + 1];
    say("Waiting for letters.\n");
    for (;;) {
        int n = receive(from, text, LETTER_ROOM);
        if (n < 0) continue;
        text[n] = 0;
        char line[NAME_ROOM + LETTER_ROOM + 16];
        usize k = 0;
        for (const char *s = from; *s; s++) line[k++] = *s;
        for (const char *s = " says: "; *s; s++) line[k++] = *s;
        for (const char *s = text; *s; s++) line[k++] = *s;
        line[k++] = '\n';
        line[k] = 0;
        say(line);
        if (same(text, "stop")) return;
        if (same(text, "crash")) leave(1);
    }
}

void program(const char *args) {
    char to[NAME_ROOM];
    u32 n = 0;
    if (!*args || same(args, "listen")) { listen(); return; }
    while (args[n] && args[n] != ' ' && n < sizeof to - 1) { to[n] = args[n]; n++; }
    to[n] = 0;
    while (args[n] == ' ') n++;
    if (send_to(to, args + n, (u32)length(args + n))) { say("No program of that name takes letters now.\n"); leave(1); }
    tone(660, 120);
    say("Sent.\n");
}
