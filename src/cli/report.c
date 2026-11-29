/* report.c - "vigia report": decrypt the history and explain it.
 *
 * Reading the history (one record at a time, see read_history):
 *   baseline record  -> keep its columns (mu, sigma of every metric)
 *   sample record    -> count it; if the alert is up, it belongs to an
 *                       episode (alert up without interruption)
 *
 * Printing: title, baseline table, summary, one block per episode with
 * its cause, the programs that contributed and the events before it.
 */
#define _GNU_SOURCE        /* strptime and timegm, to read pacman.log */
#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>

#include "attribution.h"
#include "cli.h"
#include "record.h"
#include "util.h"

#define MAX_EPISODES 200
#define MAX_PROGRAMS 12            /* contributors kept per episode */

/* One program that was above its normal use during an episode. */
struct program {
    char   name[PROC_NAME_LEN];
    bool   memory;             /* amounts in MB; otherwise % of one core */
    double sum, peak;          /* over the samples of the episode         */
};

struct episode {
    double start, end, peak;   /* times and highest index */
    long   samples;
    char   cause[24];          /* metric at the peak      */
    enum reason reason;
    char   process[PROC_NAME_LEN];
    double amount;
    struct program prog[MAX_PROGRAMS];
    int    n_prog;
};

/* Everything collected while reading the history. */
struct report {
    long   samples, monitor, alert_samples, improved_samples;
    double first, last, index_sum;
    double threshold;                  /* of the alert method in use */
    double last_value[M_COUNT];
    bool   last_valid[M_COUNT];
    char   baseline[RECORD_MAX];       /* the latest baseline columns */
    struct episode ep[MAX_EPISODES];   /* the most recent ones        */
    int    n_ep;
    long   total_ep;
    bool   in_alert;
};

/* ------------------------------------------------------------------ */
/* Reading                                                             */
/* ------------------------------------------------------------------ */

/* Add the contributors of one sample ("cpu;name=amount;...") to the
 * totals of the episode. */
static void add_programs(struct episode *e, char *field)
{
    char *save = NULL;                       /* strtok_r keeps its place here */
    char *kind = strtok_r(field, ";", &save);
    if (!kind)
        return;
    bool memory = strcmp(kind, "mem") == 0;

    for (char *item; (item = strtok_r(NULL, ";", &save)) != NULL;) {
        char *eq = strchr(item, '=');        /* "name=amount" */
        if (!eq)
            continue;
        *eq = '\0';
        double amount = atof(eq + 1);

        struct program *p = NULL;
        for (int i = 0; i < e->n_prog && !p; i++)
            if (e->prog[i].memory == memory &&
                strcmp(e->prog[i].name, item) == 0)
                p = &e->prog[i];
        if (!p) {                            /* first time in this episode */
            if (e->n_prog == MAX_PROGRAMS)
                continue;
            p = &e->prog[e->n_prog++];
            memset(p, 0, sizeof *p);
            snprintf(p->name, sizeof p->name, "%.15s", item);
            p->memory = memory;
        }
        p->sum += amount;
        if (amount > p->peak)
            p->peak = amount;
    }
}

/* A new episode starts. Only the latest MAX_EPISODES are kept. */
static struct episode *new_episode(struct report *r, double t)
{
    r->total_ep++;
    if (r->n_ep == MAX_EPISODES) {
        memmove(&r->ep[0], &r->ep[1], sizeof r->ep[0] * (MAX_EPISODES - 1));
        r->n_ep--;
    }
    struct episode *e = &r->ep[r->n_ep++];
    memset(e, 0, sizeof *e);
    e->start = t;
    return e;
}

/* One sample with the alert up: it extends the current episode, which
 * is described by its worst moment (the peak of the index). */
static void follow_episode(struct report *r, char **f, double t)
{
    struct episode *e = r->in_alert ? &r->ep[r->n_ep - 1]
                                    : new_episode(r, t);
    r->in_alert = true;
    r->alert_samples++;

    double index = atof(f[COL_INDEX]);
    e->end = t;
    e->samples++;
    if (index >= e->peak) {
        e->peak = index;
        snprintf(e->cause, sizeof e->cause, "%s", f[COL_CAUSE]);
        e->reason = reason_from_name(f[COL_REASON]);
        snprintf(e->process, sizeof e->process, "%s", f[COL_PROCESS]);
        e->amount = atof(f[COL_AMOUNT]);
    }
    if (f[COL_PROGRAMS][0] != '\0')
        add_programs(e, f[COL_PROGRAMS]);
}

/* Called by read_history for every record. */
static void report_record(char type, char *text, void *ctx)
{
    struct report *r = ctx;

    if (type == REC_BASELINE) {              /* the daemon (re)started */
        snprintf(r->baseline, sizeof r->baseline, "%s", text);
        r->in_alert = false;
        return;
    }
    if (type != REC_SAMPLE)
        return;

    /* Rows of older versions lack the last columns: treat them as "". */
    char *f[COL_COUNT];
    int fields = csv_split(text, f, COL_COUNT);
    if (fields < COL_PROGRAMS)
        return;
    for (int i = fields; i < COL_COUNT; i++)
        f[i] = "";

    double t = atof(f[COL_TIME]);
    if (r->samples == 0)
        r->first = t;
    if (t - r->last > 120.0)                 /* gap: the daemon was off */
        r->in_alert = false;
    r->last = t;
    r->samples++;
    for (int m = 0; m < M_COUNT; m++) {
        r->last_valid[m] = f[COL_METRIC + m][0] != '\0';
        r->last_value[m] = atof(f[COL_METRIC + m]);
    }
    if (strcmp(f[COL_PHASE], "monitor") != 0)
        return;                              /* still calibrating */

    r->monitor++;
    r->index_sum += atof(f[COL_INDEX]);
    if (f[COL_THRESHOLD][0] != '\0')
        r->threshold = atof(f[COL_THRESHOLD]);
    if (f[COL_IMPROVED][0] == '1')
        r->improved_samples++;

    if (f[COL_ALERT][0] == '1')
        follow_episode(r, f, t);
    else
        r->in_alert = false;
}

/* ------------------------------------------------------------------ */
/* Events before an episode                                            */
/* ------------------------------------------------------------------ */

/* Packages installed, upgraded or removed between two times, from the
 * pacman log. Lines look like:
 *   [2026-11-14T20:01:02+0100] [ALPM] upgraded linux (6.1 -> 6.2) */
static void print_package_changes(double from, double to)
{
    FILE *f = fopen("/var/log/pacman.log", "r");
    if (!f)
        return;

    char line[512], names[400] = "";
    int count = 0;
    while (fgets(line, sizeof line, f)) {
        struct tm tm;
        memset(&tm, 0, sizeof tm);
        char *rest = strptime(line, "[%Y-%m-%dT%H:%M:%S%z]", &tm);
        if (!rest)
            continue;
        double t = (double)timegm(&tm) - (double)tm.tm_gmtoff;
        char action[16], name[64];
        if (t < from || t > to ||
            sscanf(rest, " [ALPM] %15s %63s", action, name) != 2)
            continue;
        if (strcmp(action, "upgraded") != 0 &&
            strcmp(action, "installed") != 0 &&
            strcmp(action, "removed") != 0)
            continue;
        if (count < 4)
            append(names, sizeof names, "%s%s", count ? ", " : "", name);
        count++;
    }
    fclose(f);
    if (count == 0)
        return;
    printf("     %s%d package%s changed in the previous 24 h: %s", DIM, count,
           count == 1 ? "" : "s", names);
    if (count > 4)
        printf(" and %d more", count - 4);
    printf("%s\n", RESET);
}

/* Services enabled between two times. Enabling a service creates a link
 * in /etc/systemd/system/<target>.wants/; its date is when. */
static void print_service_changes(double from, double to)
{
    const char *base = "/etc/systemd/system";
    DIR *top = opendir(base);
    if (!top)
        return;

    struct dirent *d;
    while ((d = readdir(top)) != NULL) {
        size_t len = strlen(d->d_name);
        if (len < 7 || strcmp(d->d_name + len - 6, ".wants") != 0)
            continue;

        char dir_path[PATH_LEN];
        snprintf(dir_path, sizeof dir_path, "%s/%.200s", base, d->d_name);
        DIR *wants = opendir(dir_path);
        if (!wants)
            continue;
        struct dirent *u;
        while ((u = readdir(wants)) != NULL) {
            char path[PATH_LEN + 300];
            struct stat st;
            if (u->d_name[0] == '.')
                continue;
            snprintf(path, sizeof path, "%s/%s", dir_path, u->d_name);
            if (lstat(path, &st) == 0 && (double)st.st_mtime >= from &&
                (double)st.st_mtime <= to)
                printf("     %sservice enabled in the previous 24 h: %s%s\n",
                       DIM, u->d_name, RESET);
        }
        closedir(wants);
    }
    closedir(top);
}

/* ------------------------------------------------------------------ */
/* Printing                                                            */
/* ------------------------------------------------------------------ */

static void print_title(const struct report *r)
{
    char a[32], b[32], d[32];
    format_time(r->first, a, sizeof a);
    format_time(r->last, b, sizeof b);
    format_duration(r->last - r->first, d, sizeof d);

    printf("\n  %s╭────────────────────────────────────────────────────────────────╮%s\n", DIM, RESET);
    printf("  %s│%s  %sVIGIA%s  system performance report                              %s│%s\n",
           DIM, RESET, BOLD, RESET, DIM, RESET);
    printf("  %s╰────────────────────────────────────────────────────────────────╯%s\n", DIM, RESET);
    printf("  %sPeriod %s  %s  →  %s  (%s)\n", DIM, RESET, a, b, d);
    printf("  %sSamples%s  %ld, of which %ld compared against the baseline\n",
           DIM, RESET, r->samples, r->monitor);
}

/* Normal value of every metric (mu ± sigma), its last value and a gauge
 * of how many sigmas away it is. */
static void print_baseline_table(const struct report *r)
{
    section("BASELINE  what is normal for this computer, and where it is now");
    printf("  %s%-20s %19s %7s %-4s  %s%s\n", DIM, "metric",
           "normal (μ ± σ)", "now", "", "-5σ  │  +5σ", RESET);

    char copy[RECORD_MAX], *col[BASELINE_COLS];
    snprintf(copy, sizeof copy, "%s", r->baseline);
    int n = csv_split(copy, col, BASELINE_COLS);

    for (int m = 0; m < M_COUNT && 2 * m + 1 < n; m++) {
        if (col[2 * m][0] == '\0') {
            printf("  %s%-20s %16s%s\n", DIM, metric_label(m),
                   "not available", RESET);
            continue;
        }
        double mean = atof(col[2 * m]), sigma = atof(col[2 * m + 1]);
        char normal[40];
        snprintf(normal, sizeof normal, "%.1f ± %.1f", mean, sigma);
        /* Widths count bytes and "±" is two bytes in one column, so 17
         * here lines up with 16 columns. */
        printf("  %-20s %17s", metric_label(m), normal);
        if (!r->last_valid[m] || sigma <= 0.0) {
            printf("\n");
            continue;
        }
        double z = (r->last_value[m] - mean) / sigma;
        printf(" %7.1f %-4s  ", r->last_value[m], metric_unit(m));
        gauge(z);
        printf("  %s%+.1fσ%s\n", color_of_z(z), z, RESET);
    }
}

static void print_summary(const struct report *r)
{
    double slow   = (double)r->alert_samples / (double)r->monitor;
    double better = (double)r->improved_samples / (double)r->monitor;
    double mean   = r->index_sum / (double)r->monitor;

    section("SUMMARY");
    printf("  Slower than normal   ");
    bar(slow, 24, slow > 0.0 ? YELLOW : GREEN);
    printf("  %5.1f%% of the time, %ld episode%s\n", 100.0 * slow,
           r->total_ep, r->total_ep == 1 ? "" : "s");
    printf("  Better than normal   ");
    bar(better, 24, CYAN);
    printf("  %5.1f%% of the time\n", 100.0 * better);
    printf("  Mean index           ");
    bar(mean / (2.0 * r->threshold), 24, color_of_index(mean, r->threshold));
    printf("  %5.2f  %s(alert at %.2f)%s\n", mean, DIM, r->threshold, RESET);
    if (r->last_valid[M_DISK_FULL] && r->last_value[M_DISK_FULL] >= 90.0)
        printf("  %sWarning: the root filesystem is %.0f%% full%s\n", RED,
               r->last_value[M_DISK_FULL], RESET);
}

/* qsort order: largest total contribution first. */
static int by_contribution(const void *a, const void *b)
{
    const struct program *x = a, *y = b;
    return (x->sum < y->sum) - (x->sum > y->sum);
}

/* Ranked list of the programs of one kind (CPU or memory). */
static void print_programs(struct episode *e, bool memory)
{
    qsort(e->prog, (size_t)e->n_prog, sizeof e->prog[0], by_contribution);

    const char *unit = memory ? "MB" : "%";
    double top = 0.0;
    int rank = 0;
    for (int i = 0; i < e->n_prog; i++) {
        const struct program *p = &e->prog[i];
        if (p->memory != memory)
            continue;
        double mean = p->sum / (double)e->samples;
        /* Leave out the ones that barely count; keep the list short. */
        if (rank > 0 && (mean < (memory ? 10.0 : 1.0) || rank == 8))
            continue;
        if (rank == 0) {
            top = mean;
            printf("     %sprograms above their normal %s use"
                   "%*s average       peak%s\n", DIM,
                   memory ? "memory" : "CPU", memory ? 8 : 11, "", RESET);
        }
        rank++;
        printf("      %s%2d.%s %-15s ", DIM, rank, RESET, p->name);
        bar(top > 0.0 ? mean / top : 0.0, 16, rank == 1 ? YELLOW : DIM);
        printf(" %8.0f %-2s %8.0f %s\n", mean, unit, p->peak, unit);
    }
}

/* Metric name of the CSV -> label for people ("cpu_pct" -> "CPU usage"). */
static const char *label_of(const char *name)
{
    int m = metric_from_name(name);
    return m >= 0 ? metric_label(m) : name;
}

static void print_episode(struct episode *e, double threshold)
{
    char when[32], lasted[32], text[200];
    format_time(e->start, when, sizeof when);
    format_duration(e->end - e->start, lasted, sizeof lasted);
    explanation_text(e->reason, e->process, e->amount, text, sizeof text);
    const char *color = color_of_index(e->peak, threshold);

    printf("  %s●%s %s%s%s   lasted %s   peak index %s%.1f%s  %s%s%s\n",
           color, RESET, BOLD, when, RESET, lasted, color, e->peak, RESET,
           DIM, e->peak >= 2.0 * threshold ? "strong" : "mild", RESET);
    printf("     %sworst metric  %s%s\n", DIM, RESET, label_of(e->cause));
    printf("     %scause         %s%s\n", DIM, RESET, text);
    print_programs(e, false);
    print_programs(e, true);
    print_package_changes(e->start - 86400.0, e->start);
    print_service_changes(e->start - 86400.0, e->start);
}

static void print_episodes(struct report *r)
{
    char title[80];
    if (r->total_ep > r->n_ep)
        snprintf(title, sizeof title, "DEGRADATION EPISODES  latest %d of %ld",
                 r->n_ep, r->total_ep);
    else
        snprintf(title, sizeof title, "DEGRADATION EPISODES");
    section(title);

    if (r->n_ep == 0)
        printf("  %sNone. The system stayed within its baseline.%s\n", GREEN,
               RESET);
    for (int i = 0; i < r->n_ep; i++) {
        if (i > 0)
            printf("\n");
        print_episode(&r->ep[i], r->threshold);
    }
}

int cmd_report(void)
{
    static struct report r;          /* static: large, zero-filled */
    r.threshold = ALERT_THRESHOLD;   /* rows of older versions have none */
    if (read_history(report_record, &r) < 0)
        return EXIT_FAILURE;
    if (r.samples == 0) {
        printf("The history is empty.\n");
        return EXIT_SUCCESS;
    }

    print_title(&r);
    if (r.monitor == 0) {
        printf("\n  Still calibrating: there is no baseline yet.\n\n");
        return EXIT_SUCCESS;
    }
    print_baseline_table(&r);
    print_summary(&r);
    print_episodes(&r);
    print_boot_history();
    printf("\n");
    return EXIT_SUCCESS;
}
