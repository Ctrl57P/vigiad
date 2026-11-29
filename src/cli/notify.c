/* notify.c - "vigia status" and "vigia notify".
 *
 * Both read only the status file written by the daemon: no password,
 * because it holds only aggregates (state, index, totals).
 */
#define _POSIX_C_SOURCE 200809L
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "baseline.h"
#include "cli.h"
#include "record.h"

#define STALE_SECONDS 600          /* status older than this = daemon down */

/* A statistical alert (index >= threshold) is recorded in the history,
 * but it is not always worth interrupting the user. A desktop
 * notification needs all three: */
#define NOTIFY_MIN_RATIO 2.0       /* index at least twice the threshold */
#define NOTIFY_CHECKS    2         /* seen in this many checks in a row  */
#define NOTIFY_COOLDOWN  1800      /* seconds between two notifications  */

/* The daemon's status file. False if there is none yet. */
static bool load_status(struct status *s)
{
    char path[PATH_LEN];
    state_path(path, STATUS_FILE);
    if (!status_read(path, s) || s->time <= 0)
        return false;
    if (s->threshold <= 0.0)         /* older daemons did not write it */
        s->threshold = ALERT_THRESHOLD;
    return true;
}

static bool is_state(const struct status *s, const char *state)
{
    return strcmp(s->state, state) == 0;
}

/* ------------------------------------------------------------------ */
/* status                                                              */
/* ------------------------------------------------------------------ */

int cmd_status(void)
{
    struct status s;
    if (!load_status(&s)) {
        fprintf(stderr, "vigia: no status in %s (is vigiad running?)\n",
                state_dir);
        return EXIT_FAILURE;
    }
    char when[32], since[32];
    format_time((double)s.time, when, sizeof when);
    format_time((double)s.since, since, sizeof since);

    bool stale = (long long)time(NULL) - s.time > STALE_SECONDS;
    bool calibrating = is_state(&s, "calibrating");
    const char *color = GREEN;
    const char *words = s.state;
    if (stale || calibrating)
        color = DIM;
    else if (is_state(&s, "alert"))
        color = color_of_index(s.index, s.threshold);
    else if (is_state(&s, "better"))
        color = CYAN;
    if (is_state(&s, "alert"))
        words = "slower than normal";
    else if (is_state(&s, "better"))
        words = "better than normal";

    printf("\n  %s●%s %s%s%s", color, RESET, BOLD, words, RESET);
    if (stale)
        printf("  %s(old data: the daemon is not running)%s", RED, RESET);
    printf("   %supdated %s%s\n", DIM, when, RESET);

    if (!calibrating) {
        printf("  Index   ");
        bar(s.index / (2.0 * s.threshold), 24,
            color_of_index(s.index, s.threshold));
        printf("  %.2f  %s(alert at %.2f)%s\n", s.index, DIM, s.threshold,
               RESET);
        if (s.index >= s.threshold)
            printf("  Worst metric: %s\n", s.cause);
    }
    if (s.samples > 0)
        printf("  %sSince %s: slower than normal %.1f%% of the time, "
               "%lld episode%s%s\n", DIM, since,
               100.0 * (double)s.alert_samples / (double)s.samples, s.alerts,
               s.alerts == 1 ? "" : "s", RESET);
    printf("  %sDetails: vigia report (asks for your password)%s\n\n", DIM,
           RESET);
    return EXIT_SUCCESS;
}

/* ------------------------------------------------------------------ */
/* notify                                                              */
/* ------------------------------------------------------------------ */

/* What notify_change remembers between two calls ("notified" file). */
struct memory {
    int announced;             /* an alert notification was sent     */
    int pending;               /* checks in a row with a clear alert */
    long long last;            /* time of the last notification      */
};

static void memory_load(const char *path, struct memory *m)
{
    memset(m, 0, sizeof *m);
    FILE *f = fopen(path, "r");
    if (!f)
        return;
    if (fscanf(f, "%d %d %lld", &m->announced, &m->pending, &m->last) != 3)
        memset(m, 0, sizeof *m);
    fclose(f);
}

static void memory_save(const char *path, const struct memory *m)
{
    FILE *f;
    if (make_dirs(user_dir) && (f = fopen(path, "w")) != NULL) {
        fprintf(f, "%d %d %lld\n", m->announced, m->pending, m->last);
        fclose(f);
    }
}

/* Immediate alert: called every minute by a user timer.
 *
 * Quiet unless the degradation is clear (NOTIFY_MIN_RATIO), seen in
 * several checks in a row (NOTIFY_CHECKS) and the previous notification
 * is not recent (NOTIFY_COOLDOWN). "Back to normal" is only said after an
 * alert that was announced. Improvements are never announced. */
static int notify_change(bool print_only)
{
    struct status s;
    if (!load_status(&s))
        return EXIT_FAILURE;
    long long now = (long long)time(NULL);
    if (now - s.time > STALE_SECONDS)
        return EXIT_SUCCESS;         /* daemon stopped: say nothing */

    char path[PATH_LEN];
    struct memory m;
    user_path(path, "notified");
    memory_load(path, &m);

    bool alert = is_state(&s, "alert");
    if (alert && s.index >= NOTIFY_MIN_RATIO * s.threshold) {
        m.pending++;
        if (!m.announced && m.pending >= NOTIFY_CHECKS &&
            now - m.last >= NOTIFY_COOLDOWN) {
            char body[256];
            snprintf(body, sizeof body, "Degradation index %.1f, worst "
                     "metric: %s.\nRun 'vigia report' to see the cause.",
                     s.index, s.cause);
            send_notification("critical", "Your system is slower than normal",
                              body, print_only);
            m.announced = 1;
            m.last = now;
        }
    } else {
        m.pending = 0;
        if (m.announced && !alert) {
            send_notification("normal", "Your system is back to normal",
                              "The degradation ended.", print_only);
            m.announced = 0;
        }
    }
    memory_save(path, &m);
    return EXIT_SUCCESS;
}

/* Periodic summary: called by a weekly user timer. Reports how the
 * daemon's totals changed since the previous summary ("summary" file). */
static int notify_summary(bool print_only)
{
    struct status s;
    if (!load_status(&s))
        return EXIT_FAILURE;

    /* Totals at the previous summary (all zero the first time). */
    long long p_time = s.since, p_samples = 0, p_alert = 0, p_alerts = 0;
    double p_sum = 0.0;
    char path[PATH_LEN];
    user_path(path, "summary");
    FILE *f = fopen(path, "r");
    if (f) {
        if (fscanf(f, "%lld %lld %lld %lld %lf", &p_time, &p_samples,
                   &p_alert, &p_alerts, &p_sum) != 5 ||
            p_samples > s.samples) {         /* the totals were reset */
            p_time = s.since;
            p_samples = p_alert = p_alerts = 0;
            p_sum = 0.0;
        }
        fclose(f);
    }

    long long samples = s.samples - p_samples;
    char body[320], span[32];
    format_duration((double)(s.time - p_time), span, sizeof span);
    if (samples <= 0)
        snprintf(body, sizeof body, "No measurements in the last %s.", span);
    else
        snprintf(body, sizeof body,
                 "Last %s: slower than its baseline %.1f%% of the time, "
                 "%lld degradation episodes, mean index %.2f.\n"
                 "Run 'vigia report' for the details.", span,
                 100.0 * (double)(s.alert_samples - p_alert) / (double)samples,
                 s.alerts - p_alerts,
                 (s.index_sum - p_sum) / (double)samples);
    send_notification("normal", "Vigia summary", body, print_only);

    if (make_dirs(user_dir) && (f = fopen(path, "w")) != NULL) {
        fprintf(f, "%lld %lld %lld %lld %.3f\n", s.time, s.samples,
                s.alert_samples, s.alerts, s.index_sum);
        fclose(f);
    }
    return EXIT_SUCCESS;
}

int cmd_notify(int argc, char **argv)
{
    bool summary = false, print_only = false;
    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--summary") == 0)
            summary = true;
        else if (strcmp(argv[i], "--print") == 0)
            print_only = true;
    }
    return summary ? notify_summary(print_only) : notify_change(print_only);
}
