#include "drivers.h"

static void tell(driver_job_t *job, const char *text) {
    strlcpy(job->status, text, sizeof job->status);
    wm_invalidate_win(job->window);
}

static void finish(driver_job_t *job, bool good, const char *why) {
    char text[sizeof job->status];
    job->busy = false;
    if (good) snprintf(text, sizeof text, "The driver file is installed. It starts in a few seconds.");
    else snprintf(text, sizeof text, "Not installed: %s.", why);
    tell(job, text);
}

static void agreed(window_t *w) {
    driver_job_t *job = w->st;
    char why[160];
    if (job->busy) return;
    job->busy = true;
    job->cancel = false;
    tell(job, "Downloading the driver file...");
    bool good = driver_install(&job->found, why, sizeof why, &job->cancel);
    finish(job, good, why);
}

void driver_get(driver_job_t *job, const device_t *d) {
    char why[200];
    if (job->busy) return;
    job->busy = true;
    job->cancel = false;
    tell(job, "Looking for a driver...");
    if (d->state == DEVICE_NEEDS_FILE && driver_from_disk(d, why, sizeof why)) { finish(job, true, NULL); return; }
    if (!driver_find(d, &job->found, why, sizeof why, &job->cancel)) { finish(job, false, why); return; }
    job->busy = false;
    tell(job, "A driver was found.");
    snprintf(job->line, sizeof job->line, "%s, %u KB", job->found.title, (job->found.size + 1023) / 1024);
    ask_first(&(question_t){.title = "Install driver", .question = "Download and install this driver?", .line1 = job->line, .line2 = job->found.terms,
        .yes = "Install", .about = job->window, .then = agreed});
}
