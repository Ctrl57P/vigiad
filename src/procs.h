/* procs.h - CPU and memory use of every program, against its own normal. */
#ifndef VIGIA_PROCS_H
#define VIGIA_PROCS_H

#include <stdbool.h>
#include <stdio.h>

#define PROC_NAME_LEN 16      /* the kernel cuts names to 15 characters */

/* A program and how far it is above its normal use. */
struct culprit {
    char   name[PROC_NAME_LEN];
    double excess;            /* % of one core, or megabytes */
};

/* Read every /proc/<pid>/stat and add the numbers up by program name.
 * With `learning`, also update each program's normal (mean) use. */
void procs_scan(bool learning);

/* The `max` programs furthest above their normal use (by memory or by
 * CPU), largest first, leaving out those below `min_excess`.
 * Returns how many were written into `list`. */
int procs_ranking(bool by_memory, double min_excess, struct culprit *list,
                  int max);

/* Current CPU (% of one core) and memory (MB) of one program, as of the
 * last scan. False if it is not running. */
bool procs_usage(const char *name, double *cpu_pct, double *rss_mb);

/* Save and restore every program's normal use ("cpu rss name" lines). */
void procs_save(FILE *f);
bool procs_load(FILE *f);

#endif
