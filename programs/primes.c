#include "gamma.h"

void program(const char *args) {
    long top = read_number(args);
    if (!top) top = 2000000;
    u8 *struck = get_memory((usize)top + 1);
    if (!struck) { say("There is not enough memory for that many numbers.\n"); leave(1); }

    long count = 0, last = 0, began = now();
    for (long n = 2; n <= top; n++) {
        if (struck[n]) continue;
        count++;
        last = n;
        for (long k = n; k <= top / n; k++) struck[n * k] = 1;
    }
    say_number(count);
    say(" primes up to ");
    say_number(top);
    say(". The largest is ");
    say_number(last);
    say(". It took ");
    say_number(now() - began);
    say(" ms.\n");
}
