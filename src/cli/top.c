/* top.c - "vigia top": a compact live table, in the style of nvidia-smi.
 *
 *   vigia top          one snapshot
 *   vigia top -l 2     redraw every 2 seconds (Ctrl+C to quit)
 *
 * Where each part of the table comes from:
 *   header       the daemon's status file (state, index, method, alerts)
 *                and boots.csv (average boot time)
 *   Now          measured here, with the daemon's own collect.c
 *   Today, Yesterday, Last week
 *                averages from the encrypted history: asks for the
 *                password once, when the command starts
 *   Normal       mu of the baseline, from the history; every value is
 *                coloured by its z = (x - mu) / sigma
 *   Processes    measured here, with the daemon's own procs.c
 *   New          programs that stood out for the first time in the last
 *                7 days (history) and packages changed (pacman log)
 */
#define _POSIX_C_SOURCE 200809L
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include "cli.h"
#include "collect.h"
#include "procs.h"
#include "record.h"
#include "util.h"

#define WIDTH      78          /* inside the two borders: 80 columns  */
#define DAY        86400.0     /* seconds                             */
#define NEW_DAYS   7           /* "new" = first seen in this many days */
#define MAX_SEEN   512         /* programs remembered from the history */
#define SHOW_PROCS 5
#define SHOW_NEW   5

/* The metrics shown, in this order. */
static const int rows[] = {
    M_CPU, M_PSI_CPU, M_MEM, M_PSI_MEM, M_PSI_IO, M_TEMP, M_LATENCY,
    M_DISK_FULL,
};

/* ------------------------------------------------------------------ */
/* What the history tells us (read once)                               */
/* ------------------------------------------------------------------ */

enum { P_TODAY, P_YESTERDAY, P_WEEK, P_COUNT };

/* Running sums, to get an average per metric in a period. */
struct average {
    double sum[M_COUNT];
    long   n[M_COUNT];
};

/* A program and when it first stood out in the history. */
struct seen {
    char   name[PROC_NAME_LEN];
    double first;
};

struct history {
    double start[P_COUNT], end[P_COUNT];   /* time span of each period */
    struct average period[P_COUNT];
    double mean[M_COUNT], sigma[M_COUNT];  /* the latest baseline      */
    double first_sample;                   /* when the history begins  */
    struct seen seen[MAX_SEEN];
    int    n_seen;
};

/* Today = since local midnight; yesterday = the day before; last week =
 * the 7 days before today. */
static void set_periods(struct history *h)
{
    time_t now = time(NULL);
    struct tm tm;
    localtime_r(&now, &tm);
    tm.tm_hour = tm.tm_min = tm.tm_sec = 0;
    double midnight = (double)mktime(&tm);

    h->start[P_TODAY]     = midnight;            h->end[P_TODAY]     = (double)now;
    h->start[P_YESTERDAY] = midnight - DAY;      h->end[P_YESTERDAY] = midnight;
    h->start[P_WEEK]      = midnight - 7 * DAY;  h->end[P_WEEK]      = midnight;
}

/* Remember when each program stood out for the first time. */
static void note_programs(struct history *h, char *field, double t)
{
    struct culprit list[8];
    bool memory;
    int n = programs_parse(field, &memory, list, 8);

    for (int i = 0; i < n; i++) {
        bool known = false;
        for (int k = 0; k < h->n_seen && !known; k++)
            known = strcmp(h->seen[k].name, list[i].name) == 0;
        if (!known && h->n_seen < MAX_SEEN) {
            struct seen *s = &h->seen[h->n_seen++];
            memcpy(s->name, list[i].name, sizeof s->name);
            s->first = t;
        }
    }
}

/* The mu and sigma of every metric, from a baseline record. */
static void note_baseline(struct history *h, const char *text)
{
    char copy[RECORD_MAX], *col[BASELINE_COLS];
    snprintf(copy, sizeof copy, "%s", text);
    int n = csv_split(copy, col, BASELINE_COLS);
    for (int m = 0; m < M_COUNT && 2 * m + 1 < n; m++) {
        h->mean[m]  = atof(col[2 * m]);
        h->sigma[m] = atof(col[2 * m + 1]);
    }
}

/* Called by read_history for every record. */
static void history_record(char type, char *text, void *ctx)
{
    struct history *h = ctx;
    if (type == REC_BASELINE) {
        note_baseline(h, text);
        return;
    }
    if (type != REC_SAMPLE)
        return;
    /* Rows of older versions end earlier; the metrics are always there. */
    char *f[COL_COUNT];
    int fields = csv_split(text, f, COL_COUNT);
    if (fields < COL_INDEX)
        return;

    double t = atof(f[COL_TIME]);
    if (h->first_sample == 0.0)
        h->first_sample = t;

    for (int p = 0; p < P_COUNT; p++) {
        if (t < h->start[p] || t >= h->end[p])
            continue;
        for (int m = 0; m < M_COUNT; m++) {
            if (f[COL_METRIC + m][0] == '\0')
                continue;                    /* not measured */
            h->period[p].sum[m] += atof(f[COL_METRIC + m]);
            h->period[p].n[m]++;
        }
    }
    if (fields > COL_PROGRAMS && f[COL_PROGRAMS][0] != '\0')
        note_programs(h, f[COL_PROGRAMS], t);
}

/* ------------------------------------------------------------------ */
/* Drawing                                                             */
/* ------------------------------------------------------------------ */

/* "+------+------+": a line with a '+' after each width. */
static void rule(const int *widths, int n)
{
    putchar('+');
    for (int i = 0; i < n; i++) {
        for (int k = 0; k < widths[i]; k++)
            putchar('-');
        putchar('+');
    }
    putchar('\n');
}

static const int FULL[]   = { WIDTH };
static const int THIRDS[] = { 26, 26, 24 };

/* "12.3 %", "45.0 C", "61 us": the value with its unit. */
static void format_value(char *buf, size_t size, int m, double v)
{
    const char *unit = metric_unit(m);
    int decimals = strcmp(unit, "us") == 0 ? 0 : 1;
    snprintf(buf, size, "%.*f %s", decimals, v, unit);
}

/* One cell of 11 columns, coloured by how far it is from normal. */
static void value_cell(const struct history *h, int m, bool valid, double v)
{
    char text[24] = "-";
    const char *color = "";
    if (valid) {
        format_value(text, sizeof text, m, v);
        if (h->sigma[m] > 0.0)
            color = color_of_z((v - h->mean[m]) / h->sigma[m]);
    }
    printf("%s%11s%s", color, text, RESET);
}

static void print_header(const struct status *s, bool have_status)
{
    time_t now = time(NULL);
    bool running = have_status && now - s->time <= STALE_SECONDS;
    char date[32], left[WIDTH], state[24] = "unknown", index[24] = "-";
    char boot[24] = "no data";
    const char *state_color = DIM, *index_color = "";

    format_time((double)now, date, sizeof date);
    date[16] = '\0';                          /* drop the seconds */
    snprintf(left, sizeof left, "VIGIA   vigiad: %s   method: %s   alerts: %lld",
             running ? "active" : "stopped",
             have_status && s->method[0] ? s->method : "max",
             have_status ? s->alerts : 0LL);

    if (have_status && strcmp(s->state, "calibrating") == 0) {
        snprintf(state, sizeof state, "CALIBRATING");
    } else if (have_status) {
        bool alert = strcmp(s->state, "alert") == 0;
        bool better = strcmp(s->state, "better") == 0;
        snprintf(state, sizeof state, "%s",
                 alert ? "SLOWER" : better ? "BETTER" : "NORMAL");
        snprintf(index, sizeof index, "%.2f / %.2f", s->index, s->threshold);
        index_color = color_of_index(s->index, s->threshold);
        state_color = alert ? index_color : better ? CYAN : GREEN;
    }
    double mean, sd;
    int boots = boot_stats(NULL, &mean, &sd);
    if (boots > 0)
        snprintf(boot, sizeof boot, "%.1f s (%d)", mean, boots);

    rule(FULL, 1);
    printf("| %-*s%s |\n", WIDTH - 2 - (int)strlen(date), left, date);
    rule(THIRDS, 3);
    printf("| State   %s%-17s%s| Index   %s%-17s%s| Boot avg  %-13s|\n",
           state_color, state, RESET, index_color, index, RESET, boot);
    rule(THIRDS, 3);
}

static void print_metrics(const struct history *h, const struct sample *now)
{
    printf("| %-17s%11s%11s%11s%11s%11s%*s|\n", "Metric", "Now", "Today",
           "Yesterday", "Last week", "Normal", WIDTH - 73, "");

    for (size_t r = 0; r < sizeof rows / sizeof rows[0]; r++) {
        int m = rows[r];
        printf("| %-17s", metric_label(m));
        value_cell(h, m, now->valid[m], now->value[m]);
        for (int p = 0; p < P_COUNT; p++) {
            const struct average *a = &h->period[p];
            value_cell(h, m, a->n[m] > 0, a->n[m] ? a->sum[m] / a->n[m] : 0.0);
        }
        char normal[24] = "-";
        if (h->sigma[m] > 0.0)
            format_value(normal, sizeof normal, m, h->mean[m]);
        printf("%s%11s%s%*s|\n", DIM, normal, RESET, WIDTH - 73, "");
    }
    rule(FULL, 1);
}

/* The programs using the most CPU right now. With no normal use loaded
 * (vigia does not read programs.state), procs_ranking's "excess" is
 * simply the current use, so it gives them already sorted. */
static void print_processes(void)
{
    struct culprit top[SHOW_PROCS];
    int n = procs_ranking(false, 0.0, top, SHOW_PROCS);

    printf("| %-49s%12s%14s  |\n", "Processes", "CPU %", "RAM MB");
    for (int i = 0; i < n; i++) {
        double cpu, rss;
        if (procs_usage(top[i].name, &cpu, &rss))
            printf("|  %-48s%12.1f%14.0f  |\n", top[i].name, cpu, rss);
    }
    rule(FULL, 1);
}

/* One line of the "new" section. */
static void new_line(const char *name, const char *what, double t)
{
    char date[32], text[96];
    format_time(t, date, sizeof date);
    date[10] = '\0';                          /* only the day */
    snprintf(text, sizeof text, "%s %s", what, date);
    printf("|  %-16.16s %-59.59s|\n", name, text);
}

/* The last SHOW_NEW package changes (the log is in time order, so the
 * newest overwrite the oldest in this small ring) and how many in all. */
struct package_ring {
    char   name[SHOW_NEW][64];
    char   action[SHOW_NEW][16];
    double time[SHOW_NEW];
    int    total;
};

static void keep_package(double t, const char *action, const char *name,
                         void *ctx)
{
    struct package_ring *r = ctx;
    int slot = r->total++ % SHOW_NEW;
    snprintf(r->name[slot], sizeof r->name[slot], "%s", name);
    snprintf(r->action[slot], sizeof r->action[slot], "%s", action);
    r->time[slot] = t;
}

static void print_new(const struct history *h)
{
    double since = (double)time(NULL) - NEW_DAYS * DAY;
    printf("| %-77s|\n", "New in the last 7 days");

    /* Programs: only if the history is older than the window, otherwise
     * every program would look new. */
    int shown = 0;
    for (int i = 0; i < h->n_seen && shown < SHOW_NEW; i++) {
        const struct seen *s = &h->seen[i];
        if (s->first >= since && s->first > h->first_sample + DAY) {
            new_line(s->name, "program, first stood out", s->first);
            shown++;
        }
    }
    static struct package_ring r;
    r.total = 0;
    for_each_package_change(since, (double)time(NULL), keep_package, &r);

    int kept = r.total < SHOW_NEW ? r.total : SHOW_NEW;
    if (r.total > SHOW_NEW) {
        char more[48];
        snprintf(more, sizeof more, "%d earlier package changes, latest:",
                 r.total - SHOW_NEW);
        printf("|  %-76s|\n", more);
    }
    for (int i = 0; i < kept; i++) {          /* oldest of the kept first */
        int slot = (r.total - kept + i) % SHOW_NEW;
        char what[32];
        snprintf(what, sizeof what, "package %s", r.action[slot]);
        new_line(r.name[slot], what, r.time[slot]);
    }
    if (shown == 0 && r.total == 0)
        printf("|  %-76s|\n", "nothing new");
    rule(FULL, 1);
}

/* ------------------------------------------------------------------ */
/* The command                                                         */
/* ------------------------------------------------------------------ */

static void draw(const struct history *h, bool clear)
{
    struct sample now;
    struct status s;
    bool have_status = daemon_status(&s);

    collect_sample(&now);
    procs_scan(false);

    if (clear)
        printf("\033[H\033[2J");              /* cursor home, clear screen */
    print_header(&s, have_status);
    print_metrics(h, &now);
    print_processes();
    print_new(h);
    fflush(stdout);
}

int cmd_top(int argc, char **argv)
{
    long interval = 0;                        /* 0 = one snapshot */
    if (argc == 3 && strcmp(argv[1], "-l") == 0)
        interval = parse_whole(argv[2], 1, 3600, "interval", "vigia");
    else if (argc != 1) {
        fprintf(stderr, "Usage: vigia top [-l seconds]\n");
        return EXIT_FAILURE;
    }

    /* The history, once: averages per period, baseline, programs seen.
     * static: the struct is large, keep it off the stack. */
    static struct history h;
    set_periods(&h);
    if (read_history(history_record, &h) < 0)
        return EXIT_FAILURE;

    /* CPU use and per-program CPU are measured over an interval: take a
     * first reading now and draw after one second. */
    collect_init();
    procs_scan(false);
    sleep(1);

    bool clear = interval > 0 && isatty(STDOUT_FILENO);
    draw(&h, clear);
    while (interval > 0) {
        sleep((unsigned)interval);
        draw(&h, clear);
    }
    return EXIT_SUCCESS;
}
