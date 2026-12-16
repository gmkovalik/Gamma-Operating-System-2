#include "gamma.h"

#define TIME_PAGE "https://www.cloudflare.com/cdn-cgi/trace"
#define LAST_YEAR 2099
#define TRY_AGAIN_MS 60000

bool clock_is_set(void) {
    datetime_t d;
    rtc_read(&d);
    return d.year >= RELEASE_YEAR;
}

static int two(const char *s) { return isdigit(s[0]) && isdigit(s[1]) ? (s[0] - '0') * 10 + s[1] - '0' : -1; }

static bool read_date(const char *s, datetime_t *d) {
    static const char months[] = "JanFebMarAprMayJunJulAugSepOctNovDec";
    if (strlen(s) != 29 || strcmp(s + 26, "GMT")) return false;
    int month = 0;
    while (month < 12 && strncmp(months + month * 3, s + 8, 3)) month++;
    *d = (datetime_t){two(s + 12) * 100 + two(s + 14), month + 1, two(s + 5), two(s + 17), two(s + 20), two(s + 23)};
    return month < 12 && d->year >= RELEASE_YEAR && d->year <= LAST_YEAR && d->day >= 1 && d->day <= 31
        && d->hour >= 0 && d->hour < 24 && d->min >= 0 && d->min < 60 && d->sec >= 0 && d->sec <= 60;
}

void clock_from_net(void) {
    if (clock_is_set()) return;
    http_ask_t ask = {.method = "GET", .url = TIME_PAGE, .no_cookies = true, .any_date = true};
    http_reply_t *r = kmalloc(sizeof *r);
    datetime_t d;
    int status = http_fetch(&ask, r);
    if (status == 200 && read_date(r->date, &d) && !clock_is_set()) {
        rtc_write(&d);
        klog("clock: set from %s (UTC)", TIME_PAGE);
        wm_toast("The clock was not set, so Gamma asked the internet. It shows UTC time.");
    }
    kfree(r->body);
    kfree(r);
}

void clock_tick(void) {
    static u64 next;
    if (!net.ip || now_ms() < next) return;
    next = now_ms() + TRY_AGAIN_MS;
    clock_from_net();
}
