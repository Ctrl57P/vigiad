/* collect.h - system metrics, read from /proc and /sys (read only). */
#ifndef VIGIA_COLLECT_H
#define VIGIA_COLLECT_H

#include <stdbool.h>

/* Index of every metric in a sample. "Higher is worse" for all of them. */
enum metric {
    M_CPU = 0,   /* CPU usage, percent of all cores            */
    M_MEM,       /* RAM in use, percent                        */
    M_SWAP,      /* swap in use, percent                       */
    M_TEMP,      /* CPU temperature, degrees Celsius           */
    M_PSI_CPU,   /* time tasks waited for CPU, percent         */
    M_PSI_MEM,   /* time tasks waited for memory, percent      */
    M_PSI_IO,    /* time tasks waited for I/O, percent         */
    M_LATENCY,   /* wake-up delay of a 10 ms sleep, microsecs  */
    M_THROTTLE,  /* CPU frequency limit below its maximum, %   */
    M_SWAPIO,    /* pages swapped in or out per second         */
    M_DISK_FULL, /* root filesystem in use, percent            */
    M_DISK_IO,   /* average time per disk request, millisecs   */
    M_GPU,       /* GPU usage, percent (optional, sysfs only)  */
    M_COUNT
};

/* One measurement of every metric. */
struct sample {
    double value[M_COUNT];
    bool   valid[M_COUNT];   /* false when the source is unavailable */
};

/* Names of a metric: short (CSV header), for people, and its unit. */
const char *metric_name(int m);
const char *metric_label(int m);
const char *metric_unit(int m);

/* "cpu_pct" -> M_CPU. -1 if no metric has that name. */
int metric_from_name(const char *name);

/* Same as metric_name, but "" for -1 (no metric). */
const char *metric_name_or_empty(int m);

/* Find the sensors and take a first reading of the counters. */
void collect_init(void);

/* Fill one sample. Rates are measured since the previous call. */
void collect_sample(struct sample *s);

#endif
