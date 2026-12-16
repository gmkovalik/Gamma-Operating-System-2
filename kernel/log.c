#include "gamma.h"
#include <stdarg.h>

#if defined(SERIAL_LOG) && !defined(__aarch64__)
void serial_text(const char *s) {
    for (; *s; s++) {
        while (!(inb(0x3FD) & 0x20)) {}
        outb(0x3F8, *s);
    }
}
#endif

static char logbuf[16384];
static int loglen;
static u32 lines;

void klog(const char *fmt, ...) {
    char line[200];
    u64 t = now_ms();
    int k = snprintf(line, sizeof line, "[%5u.%03u] ", (u32)(t / 1000), (u32)(t % 1000));
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(line + k, sizeof line - k, fmt, ap);
    va_end(ap);
    int n = strlen(line);
    serial_text(line);
    serial_text("\n");
    if (loglen + n + 2 > (int)sizeof logbuf) {
        int cut = sizeof logbuf / 2;
        while (cut < loglen && logbuf[cut - 1] != '\n') cut++;
        memmove(logbuf, logbuf + cut, loglen - cut);
        loglen -= cut;
    }
    memcpy(logbuf + loglen, line, n);
    loglen += n;
    logbuf[loglen++] = '\n';
    logbuf[loglen] = 0;
    lines++;
}
const char *klog_text(void) { return logbuf; }
u32 klog_lines(void) { return lines; }
