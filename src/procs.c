/* procs.c - which program is using more CPU or RAM than it normally does.
 *
 * Processes are grouped by program name, so an application made of many
 * processes (a browser) counts as one. For each name we keep its current
 * use and its normal use (the mean during calibration). The "excess" of a
 * program is current - normal.
 */
#define _POSIX_C_SOURCE 200809L
#include "procs.h"

#include <ctype.h>
#include <dirent.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#define MAX_NAMES 1024

/* One program. An empty name marks a free row of the table. */
struct program {
    char   name[PROC_NAME_LEN];
    bool   seen;                     /* present in this scan          */
    bool   seen_before;              /* present in the previous scan  */
    unsigned long long ticks;        /* CPU time of all its processes */
    unsigned long long prev_ticks;
    double cpu_pct;                  /* % of one core, last interval  */
    double rss_mb;                   /* memory in use, megabytes      */
    long   normal_n;                 /* samples behind the normal use */
    double normal_cpu, normal_rss;   /* normal (mean) use             */
};

static struct program table[MAX_NAMES];
static struct timespec prev_time;

/* Row of a program, added in a free row if it is new. NULL if full. */
static struct program *find_or_add(const char *name)
{
    struct program *free_row = NULL;
    for (int i = 0; i < MAX_NAMES; i++) {
        if (table[i].name[0] == '\0') {
            if (!free_row)
                free_row = &table[i];
        } else if (strcmp(table[i].name, name) == 0) {
            return &table[i];
        }
    }
    if (free_row) {
        memset(free_row, 0, sizeof *free_row);
        snprintf(free_row->name, sizeof free_row->name, "%s", name);
    }
    return free_row;
}

/* Replace characters that would break the CSV (",", ";", "=") or the
 * terminal (non-printable) with '_'. */
static void clean_name(char *name)
{
    for (char *p = name; *p; p++)
        if (*p == ',' || *p == ';' || *p == '=' ||
            !isprint((unsigned char)*p))
            *p = '_';
}

/* /proc/<pid>/stat: "pid (name) state ... utime stime ... rss ...".
 * Adds the CPU time and memory of one process to its program. */
static void read_process(const char *pid, long page_kb)
{
    char path[64], buf[512];
    snprintf(path, sizeof path, "/proc/%s/stat", pid);
    FILE *f = fopen(path, "r");
    if (!f)
        return;                      /* the process ended meanwhile */
    size_t len = fread(buf, 1, sizeof buf - 1, f);
    fclose(f);
    buf[len] = '\0';

    /* The name is between the first '(' and the LAST ')': a name may
     * itself contain parentheses. */
    char *open = strchr(buf, '(');
    char *close = strrchr(buf, ')');
    if (!open || !close || close < open)
        return;
    *close = '\0';
    char name[PROC_NAME_LEN];
    snprintf(name, sizeof name, "%s", open + 1);
    clean_name(name);
    if (name[0] == '\0')
        return;

    /* After the name: fields 3..24. %*d / %*u read a field and skip it;
     * we keep utime (14), stime (15) and rss (24). */
    unsigned long long utime, stime;
    long rss_pages;
    if (sscanf(close + 1,
               " %*c %*d %*d %*d %*d %*d %*u %*u %*u %*u %*u %llu %llu"
               " %*d %*d %*d %*d %*d %*d %*u %*u %ld",
               &utime, &stime, &rss_pages) != 3)
        return;

    struct program *p = find_or_add(name);
    if (!p)
        return;
    p->seen    = true;
    p->ticks  += utime + stime;
    p->rss_mb += (double)rss_pages * (double)page_kb / 1024.0;
}

/* After reading every process: CPU % of each program and, while
 * learning, its running mean (normal use). */
static void update_programs(double dt, bool learning)
{
    long hz = sysconf(_SC_CLK_TCK);       /* CPU ticks per second */

    for (int i = 0; i < MAX_NAMES; i++) {
        struct program *p = &table[i];
        if (p->name[0] == '\0')
            continue;

        /* The total goes down when one of its processes exits; count
         * that interval as zero instead of a negative number. */
        p->cpu_pct = 0.0;
        if (p->seen && p->seen_before && dt > 0.0 && hz > 0 &&
            p->ticks >= p->prev_ticks)
            p->cpu_pct = 100.0 * (double)(p->ticks - p->prev_ticks) /
                         (double)hz / dt;

        if (learning) {              /* running mean; absent counts as 0 */
            p->normal_n++;
            p->normal_cpu += (p->cpu_pct - p->normal_cpu) / p->normal_n;
            p->normal_rss += (p->rss_mb - p->normal_rss) / p->normal_n;
        }
        if (!p->seen && p->normal_n == 0)
            p->name[0] = '\0';       /* gone and never normal: free it */
    }
}

void procs_scan(bool learning)
{
    struct timespec now;
    clock_gettime(CLOCK_MONOTONIC, &now);
    /* Seconds since the previous scan. On the first scan no program was
     * "seen before", so this value is not used yet. */
    double dt = (double)(now.tv_sec - prev_time.tv_sec) +
                (double)(now.tv_nsec - prev_time.tv_nsec) / 1e9;
    prev_time = now;

    /* Start a new scan: what we have becomes "the previous scan". */
    for (int i = 0; i < MAX_NAMES; i++) {
        struct program *p = &table[i];
        p->seen_before = p->seen;
        p->prev_ticks  = p->ticks;
        p->seen   = false;
        p->ticks  = 0;
        p->rss_mb = 0.0;
    }

    DIR *dir = opendir("/proc");
    if (!dir)
        return;
    long page_kb = sysconf(_SC_PAGESIZE) / 1024;
    struct dirent *d;
    while ((d = readdir(dir)) != NULL)
        if (isdigit((unsigned char)d->d_name[0]))   /* a process id */
            read_process(d->d_name, page_kb);
    closedir(dir);

    update_programs(dt, learning);
}

int procs_ranking(bool by_memory, double min_excess, struct culprit *list,
                  int max)
{
    int n = 0;
    for (int i = 0; i < MAX_NAMES; i++) {
        const struct program *p = &table[i];
        if (p->name[0] == '\0' || !p->seen)
            continue;
        double excess = by_memory ? p->rss_mb - p->normal_rss
                                  : p->cpu_pct - p->normal_cpu;
        if (excess < min_excess)
            continue;

        /* Insertion into a short sorted list: find its place, move the
         * smaller ones one step down, the last one falls off if full. */
        int pos = n;
        while (pos > 0 && list[pos - 1].excess < excess)
            pos--;
        if (pos >= max)
            continue;
        if (n < max)
            n++;
        for (int k = n - 1; k > pos; k--)
            list[k] = list[k - 1];
        memcpy(list[pos].name, p->name, sizeof list[pos].name);
        list[pos].excess = excess;
    }
    return n;
}

bool procs_usage(const char *name, double *cpu_pct, double *rss_mb)
{
    for (int i = 0; i < MAX_NAMES; i++) {
        const struct program *p = &table[i];
        if (p->seen && strcmp(p->name, name) == 0) {
            *cpu_pct = p->cpu_pct;
            *rss_mb  = p->rss_mb;
            return true;
        }
    }
    return false;
}

void procs_save(FILE *f)
{
    for (int i = 0; i < MAX_NAMES; i++) {
        const struct program *p = &table[i];
        if (p->name[0] != '\0' && p->normal_n > 0)
            fprintf(f, "%.3f %.3f %s\n", p->normal_cpu, p->normal_rss,
                    p->name);
    }
}

bool procs_load(FILE *f)
{
    char line[128];
    int loaded = 0;
    while (fgets(line, sizeof line, f)) {
        double cpu, rss;
        int name_at = 0;
        /* The name goes last because it may contain spaces. %n stores
         * how many characters were read so far: where the name starts. */
        if (sscanf(line, "%lf %lf %n", &cpu, &rss, &name_at) != 2 ||
            name_at == 0)
            continue;
        line[strcspn(line, "\n")] = '\0';

        char name[PROC_NAME_LEN];
        snprintf(name, sizeof name, "%.15s", line + name_at);
        struct program *p = name[0] ? find_or_add(name) : NULL;
        if (!p)
            continue;
        p->normal_n   = 1;
        p->normal_cpu = cpu;
        p->normal_rss = rss;
        loaded++;
    }
    return loaded > 0;
}
