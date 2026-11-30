/* vigiad - Vigia daemon.
 *
 * Samples system metrics at a fixed interval, learns a baseline during a
 * calibration period and then reports how far the system drifts from it
 * and why. No network access of any kind.
 *
 * Two outputs, either or both:
 *   -o file   plain CSV, one row per sample (experiments)
 *   -d dir    state directory: encrypted history + baseline + status
 *
 * Reading guide: main() at the bottom tells the whole story; every step
 * is one function above it.
 */
#define _POSIX_C_SOURCE 200809L
#include <errno.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include "attribution.h"
#include "baseline.h"
#include "collect.h"
#include "procs.h"
#include "record.h"
#include "storage.h"
#include "util.h"

#define ROW_LEN 1000

/* What the user asked for on the command line. */
struct options {
    long interval_ms;          /* -i */
    long calibration;          /* -c */
    long limit;                /* -n, 0 = forever */
    const char *csv_path;      /* -o */
    const char *state_dir;     /* -d */
    const char *pubkey_path;   /* -k */
    bool recalibrate;          /* -r */
    struct model cfg;          /* -m -t -a -w */
};

/* Everything the daemon keeps between two samples. */
struct daemon {
    struct options opt;
    struct baseline base;
    struct status status;              /* also the running totals    */
    FILE *csv;                         /* NULL when there is no -o   */
    char base_cols[ROW_LEN];           /* "mu,sigma,..." of the CSV  */
    long programs_left;                /* samples to learn programs  */
    long n;                            /* samples taken so far       */
    struct timespec next;              /* when to take the next one  */
    bool was_alert, was_improved;
    struct verdict v;                  /* of the last sample         */
    struct explanation why;
};

/* Set to 0 by SIGINT/SIGTERM (Ctrl+C, systemctl stop) to end cleanly.
 * volatile sig_atomic_t: the only type safe to change from a signal. */
static volatile sig_atomic_t running = 1;

static void on_signal(int sig)
{
    (void)sig;
    running = 0;
}

/* ------------------------------------------------------------------ */
/* Options                                                             */
/* ------------------------------------------------------------------ */

static void usage(const char *prog)
{
    fprintf(stderr,
        "Usage: %s [options]\n"
        "  -i  sampling interval in milliseconds (default 5000)\n"
        "  -c  samples used to build the baseline (default 720): the first\n"
        "      half learns every metric, the second half the weighted index\n"
        "  -n  stop after this many samples (default 0 = run forever)\n"
        "  -o  plain CSV output file\n"
        "  -d  state directory: encrypted history, baseline and status\n"
        "  -k  public key used to encrypt (default " DEFAULT_PUBKEY ")\n"
        "  -r  ignore the saved baseline and calibrate again\n"
        MODEL_USAGE
        "Without -o and -d the CSV goes to standard output.\n", prog);
}

static struct options parse_options(int argc, char **argv)
{
    struct options o = {
        .interval_ms = 5000, .calibration = 720, .limit = 0,
        .pubkey_path = DEFAULT_PUBKEY,
    };
    model_defaults(&o.cfg);

    int c;
    while ((c = getopt(argc, argv, "i:c:n:o:d:k:rh" MODEL_OPTIONS)) != -1) {
        switch (c) {
        case 'i': o.interval_ms = parse_whole(optarg, 100, 3600000, "interval", "vigiad"); break;
        case 'c': o.calibration = parse_whole(optarg, 4, 10000000, "calibration", "vigiad"); break;
        case 'n': o.limit = parse_whole(optarg, 0, 100000000, "sample count", "vigiad"); break;
        case 'o': o.csv_path = optarg; break;
        case 'd': o.state_dir = optarg; break;
        case 'k': o.pubkey_path = optarg; break;
        case 'r': o.recalibrate = true; break;
        case 'm': case 't': case 'a': case 'w':
            if (!model_option(&o.cfg, c, optarg)) {
                fprintf(stderr, "vigiad: invalid value for -%c: %s\n", c,
                        optarg);
                exit(EXIT_FAILURE);
            }
            break;
        default:
            usage(argv[0]);
            exit(c == 'h' ? EXIT_SUCCESS : EXIT_FAILURE);
        }
    }
    return o;
}

/* ------------------------------------------------------------------ */
/* CSV rows                                                            */
/* ------------------------------------------------------------------ */

/* The baseline columns: "mu,sigma" for every metric, then mu_I,sigma_I.
 * Empty until the baseline is ready. */
static void format_baseline(char *buf, size_t size, const struct baseline *b)
{
    buf[0] = '\0';
    for (int m = 0; m < M_COUNT; m++) {
        if (b->ready && b->count[m] > 0)
            append(buf, size, "%s%.3f,%.3f", m ? "," : "", b->mean[m],
                   b->sigma[m]);
        else
            append(buf, size, "%s,", m ? "," : "");
    }
    if (b->ready)
        append(buf, size, ",%.3f,%.3f", b->index_mean, b->index_sigma);
    else
        append(buf, size, ",,");
}

/* One CSV row, without the baseline columns (see record.h). */
static void format_row(char *buf, size_t size, bool calibrating,
                       const struct sample *s, const struct verdict *v,
                       const struct explanation *e)
{
    struct timespec now;
    clock_gettime(CLOCK_REALTIME, &now);
    snprintf(buf, size, "%lld.%03ld,%s", (long long)now.tv_sec,
             now.tv_nsec / 1000000L, calibrating ? "calibrate" : "monitor");

    /* The raw value of every metric (empty if not measured). */
    for (int m = 0; m < M_COUNT; m++) {
        if (s->valid[m])
            append(buf, size, ",%.3f", s->value[m]);
        else
            append(buf, size, ",");
    }

    /* While calibrating there is no judgement: empty columns. */
    if (calibrating) {
        for (int c = COL_INDEX; c < COL_COUNT; c++)
            append(buf, size, ",");
        return;
    }

    append(buf, size, ",%.3f,%s,%d,%d,%s,%s,%.1f", v->index,
           metric_name_or_empty(v->cause), v->alert, v->improved,
           reason_name(e->reason), e->process, e->amount);

    /* Contributors: "cpu;name=amount;name=amount" (or "mem;..."). */
    append(buf, size, ",%s", e->n_top == 0 ? "" :
                             e->top_is_memory ? "mem" : "cpu");
    for (int i = 0; i < e->n_top; i++)
        append(buf, size, ";%s=%.1f", e->top[i].name, e->top[i].excess);

    /* Both indexes, to compare the methods, and the threshold in use. */
    append(buf, size, ",%.3f,%s,%.3f,%s,%.3f", v->index_max,
           metric_name_or_empty(v->cause_max), v->index_w,
           metric_name_or_empty(v->cause_w), v->threshold);
}

/* ------------------------------------------------------------------ */
/* Messages on standard error (the journal, under systemd)             */
/* ------------------------------------------------------------------ */

static void print_baseline(const struct baseline *b)
{
    for (int m = 0; m < M_COUNT; m++) {
        if (b->count[m] > 0)
            fprintf(stderr, "vigiad:   %-16s mu=%.2f sigma=%.2f\n",
                    metric_name(m), b->mean[m], b->sigma[m]);
        else
            fprintf(stderr, "vigiad:   %-16s unavailable\n", metric_name(m));
    }
    fprintf(stderr, "vigiad:   %-16s mu=%.2f sigma=%.2f  (method %s, "
            "threshold %.2f)\n", "weighted index", b->index_mean,
            b->index_sigma, method_name(b->cfg.method),
            baseline_threshold(b));
}

/* Say when the alert starts or ends, and when the system gets better. */
static void report_changes(struct daemon *d)
{
    const struct verdict *v = &d->v;

    if (v->alert && !d->was_alert) {
        char text[160];
        explanation_text(d->why.reason, d->why.process, d->why.amount, text,
                         sizeof text);
        fprintf(stderr, "vigiad: ALERT system slower than baseline "
                "(index %.1f, worst metric: %s)\n", v->index,
                v->cause >= 0 ? metric_label(v->cause) : "unknown");
        fprintf(stderr, "vigiad:   probable cause: %s\n", text);
    } else if (!v->alert && d->was_alert) {
        fprintf(stderr, "vigiad: system back to normal\n");
    }
    if (v->improved && !d->was_improved)
        fprintf(stderr, "vigiad: system better than baseline "
                "(%s %.1f sigma below normal)\n",
                v->best >= 0 ? metric_label(v->best) : "unknown", v->gain);

    d->was_alert    = v->alert;
    d->was_improved = v->improved;
}

/* ------------------------------------------------------------------ */
/* The steps of main()                                                 */
/* ------------------------------------------------------------------ */

/* Open the outputs, load a saved baseline and take the first readings. */
static bool start(struct daemon *d)
{
    const struct options *o = &d->opt;

    if (o->csv_path) {
        d->csv = fopen(o->csv_path, "w");
        if (!d->csv) {
            perror(o->csv_path);
            return false;
        }
    } else if (!o->state_dir) {
        d->csv = stdout;
    }
    if (d->csv)
        record_header(d->csv);

    struct sigaction sa;
    memset(&sa, 0, sizeof sa);
    sa.sa_handler = on_signal;
    sigaction(SIGINT, &sa, NULL);
    sigaction(SIGTERM, &sa, NULL);

    baseline_init(&d->base, &o->cfg);
    if (o->state_dir) {
        if (!storage_open(o->state_dir, o->pubkey_path))
            return false;
        status_load(&d->status);
        if (!o->recalibrate && baseline_load(&d->base)) {
            fprintf(stderr, "vigiad: baseline loaded from %s\n",
                    o->state_dir);
            print_baseline(&d->base);
            /* A state directory from an older version has no program
             * baselines: learn them now, while already monitoring. */
            if (!programs_load()) {
                d->programs_left = o->calibration;
                fprintf(stderr, "vigiad: learning the normal use of each "
                        "program for %ld samples\n", d->programs_left);
            }
        }
    }
    if (d->status.since <= 0)
        d->status.since = (long long)time(NULL);

    format_baseline(d->base_cols, sizeof d->base_cols, &d->base);
    if (o->state_dir && d->base.ready)
        storage_append(REC_BASELINE, d->base_cols);

    collect_init();
    procs_scan(false);
    fprintf(stderr, "vigiad: sampling every %ld ms%s\n", o->interval_ms,
            d->base.ready ? "" : ", calibrating");
    clock_gettime(CLOCK_MONOTONIC, &d->next);
    return true;
}

/* Sleep until the next sample is due. Absolute deadlines (next += interval)
 * keep the period exact: a slow sample does not delay all the others. */
static void wait_next_tick(struct daemon *d)
{
    long ms = d->opt.interval_ms;
    d->next.tv_sec  += ms / 1000;
    d->next.tv_nsec += (ms % 1000) * 1000000L;
    if (d->next.tv_nsec >= 1000000000L) {
        d->next.tv_sec++;
        d->next.tv_nsec -= 1000000000L;
    }
    while (running &&
           clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, &d->next, NULL)
               == EINTR)
        ;                            /* woken by a signal: sleep again */
}

/* Update the status file data after one sample. */
static void update_status(struct daemon *d, bool calibrating)
{
    struct status *st = &d->status;
    const struct verdict *v = &d->v;

    st->time      = (long long)time(NULL);
    st->index     = v->index;
    st->threshold = v->threshold;
    st->gain      = v->gain;
    snprintf(st->method, sizeof st->method, "%s",
             method_name(d->base.cfg.method));
    snprintf(st->cause, sizeof st->cause, "%s",
             v->cause >= 0 ? metric_label(v->cause) : "");
    snprintf(st->best, sizeof st->best, "%s",
             v->best >= 0 ? metric_label(v->best) : "");

    if (calibrating) {
        snprintf(st->state, sizeof st->state, "calibrating");
        return;
    }
    snprintf(st->state, sizeof st->state, "%s",
             v->alert ? "alert" : v->improved ? "better" : "normal");
    st->samples++;
    st->index_sum += v->index;
    if (v->alert)
        st->alert_samples++;
    if (v->alert && !d->was_alert)
        st->alerts++;
}

/* Calibration has just ended: show the baseline and save it. */
static void baseline_ready(struct daemon *d)
{
    format_baseline(d->base_cols, sizeof d->base_cols, &d->base);
    fprintf(stderr, "vigiad: baseline ready\n");
    print_baseline(&d->base);
    if (d->opt.state_dir) {
        if (!baseline_save(&d->base) || !programs_save())
            fprintf(stderr, "vigiad: cannot save baseline\n");
        storage_append(REC_BASELINE, d->base_cols);
    }
}

/* One sample: measure, judge (or keep calibrating), explain, save. */
static void take_sample(struct daemon *d)
{
    struct sample s;
    bool calibrating = !d->base.ready;
    bool just_ready = false;

    memset(&d->v, 0, sizeof d->v);
    memset(&d->why, 0, sizeof d->why);
    d->v.cause = d->v.best = -1;

    collect_sample(&s);
    procs_scan(calibrating || d->programs_left > 0);
    if (d->programs_left > 0 && --d->programs_left == 0 && !programs_save())
        fprintf(stderr, "vigiad: cannot save program baselines\n");

    if (calibrating) {
        just_ready = baseline_calibrate(&d->base, &s, d->n,
                                        d->opt.calibration);
    } else {
        baseline_judge(&d->base, &s, &d->v);
        attribute(&d->v, &d->why);
    }
    update_status(d, calibrating);

    char row[ROW_LEN];
    format_row(row, sizeof row, calibrating, &s, &d->v, &d->why);
    if (d->csv) {
        fprintf(d->csv, "%s,%s\n", row, d->base_cols);
        fflush(d->csv);
    }
    if (d->opt.state_dir) {
        if (!storage_append(REC_SAMPLE, row))
            fprintf(stderr, "vigiad: cannot write history\n");
        status_save(&d->status);
    }

    if (just_ready)
        baseline_ready(d);
    if (!calibrating)
        report_changes(d);
    d->n++;
}

static void stop(struct daemon *d)
{
    if (d->csv && d->csv != stdout)
        fclose(d->csv);
    storage_close();
    fprintf(stderr, "vigiad: stopped\n");
}

int main(int argc, char **argv)
{
    static struct daemon d;          /* static: zero-filled, not on the stack */
    d.opt = parse_options(argc, argv);

    if (!start(&d))
        return EXIT_FAILURE;

    while (running && (d.opt.limit == 0 || d.n < d.opt.limit)) {
        wait_next_tick(&d);
        if (running)
            take_sample(&d);
    }

    stop(&d);
    return EXIT_SUCCESS;
}
