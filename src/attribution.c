/* attribution.c - the "why". Plain if-rules, no machine learning.
 *
 * Step 1: the metric behind the index belongs to a group.
 * Step 2: the group decides the reason, and for CPU and memory, which
 *         program is furthest above its normal use.
 *
 *   group    metrics                                 conclusion
 *   -------  --------------------------------------  ------------------------
 *   CPU      CPU use, CPU pressure, latency          program using the CPU
 *   heat     temperature                             heat from a program, or
 *                                                    cooling if CPU is normal
 *   memory   RAM, swap, memory pressure, swapping    program filling the RAM
 *   other    frequency limit, disk space,            fixed reason per metric
 *            I/O pressure, disk latency, GPU
 */
#include "attribution.h"

#include <stdio.h>
#include <string.h>

/* A program is only blamed if it stands out by at least this much. */
#define MIN_CPU_EXCESS 10.0    /* percent of one core */
#define MIN_MEM_EXCESS 50.0    /* megabytes           */

/* Smaller amounts still enter the list of contributors. */
#define LIST_CPU_EXCESS 2.0
#define LIST_MEM_EXCESS 20.0

enum group { G_CPU, G_HEAT, G_MEMORY, G_OTHER };

static enum group group_of(int metric)
{
    switch (metric) {
    case M_CPU: case M_PSI_CPU: case M_LATENCY:
        return G_CPU;
    case M_TEMP:
        return G_HEAT;
    case M_MEM: case M_SWAP: case M_PSI_MEM: case M_SWAPIO:
        return G_MEMORY;
    default:
        return G_OTHER;
    }
}

/* Reason of the metrics of the "other" group: no program to look for. */
static const enum reason fixed_reason[M_COUNT] = {
    [M_THROTTLE]  = R_THROTTLE,
    [M_DISK_FULL] = R_DISK_FULL,
    [M_PSI_IO]    = R_STORAGE,
    [M_DISK_IO]   = R_STORAGE,
    [M_GPU]       = R_GPU,
};

static const char *const reason_names[R_COUNT] = {
    "", "cpu_process", "cpu_general", "heat_load", "cooling", "throttle",
    "mem_process", "mem_general", "disk_full", "storage", "gpu",
};

const char *reason_name(enum reason r)
{
    return reason_names[r];
}

enum reason reason_from_name(const char *name)
{
    for (int r = 1; r < R_COUNT; r++)
        if (strcmp(reason_names[r], name) == 0)
            return (enum reason)r;
    return R_NONE;
}

/* Name the top program of the list as the cause, if it stands out by at
 * least `min`. Returns false if no program does. */
static bool blame_top(struct explanation *e, enum reason r, double min)
{
    if (e->n_top == 0 || e->top[0].excess < min)
        return false;
    e->reason = r;
    e->amount = e->top[0].excess;
    memcpy(e->process, e->top[0].name, sizeof e->process);
    return true;
}

/* The program blamed earlier in the current episode. */
static struct explanation episode;

/* When the load stops, the index stays high for a while (smoothing, heat
 * that takes time to leave). In that tail no program stands out any more,
 * so keep blaming the one found earlier in this episode. */
static void remember_culprit(struct explanation *e)
{
    bool vague = e->reason == R_CPU_GENERAL || e->reason == R_MEM_GENERAL ||
                 e->reason == R_COOLING;

    if (e->process[0] != '\0') {
        episode = *e;
    } else if (vague && episode.process[0] != '\0') {
        e->reason = episode.reason;
        e->amount = episode.amount;
        memcpy(e->process, episode.process, sizeof e->process);
    }
}

void attribute(const struct verdict *v, struct explanation *e)
{
    memset(e, 0, sizeof *e);
    if (v->cause < 0 || v->index < v->threshold) {
        memset(&episode, 0, sizeof episode);    /* the episode is over */
        return;
    }

    enum group g = group_of(v->cause);
    bool cpu_high = v->z[M_CPU] >= ALERT_THRESHOLD;

    /* The contributors: by memory for the memory group, by CPU for the
     * CPU and heat groups (heat comes from CPU work). */
    if (g == G_MEMORY) {
        e->top_is_memory = true;
        e->n_top = procs_ranking(true, LIST_MEM_EXCESS, e->top, TOP_PROGRAMS);
    } else if (g == G_CPU || g == G_HEAT) {
        e->n_top = procs_ranking(false, LIST_CPU_EXCESS, e->top, TOP_PROGRAMS);
    }

    switch (g) {
    case G_CPU:
        if (!blame_top(e, R_CPU_PROCESS, MIN_CPU_EXCESS))
            e->reason = R_CPU_GENERAL;
        break;
    case G_HEAT:
        if (!cpu_high)
            e->reason = R_COOLING;
        else if (!blame_top(e, R_HEAT_LOAD, MIN_CPU_EXCESS))
            e->reason = R_CPU_GENERAL;
        break;
    case G_MEMORY:
        if (!blame_top(e, R_MEM_PROCESS, MIN_MEM_EXCESS))
            e->reason = R_MEM_GENERAL;
        break;
    case G_OTHER:
        e->reason = fixed_reason[v->cause];
        break;
    }

    remember_culprit(e);
}

/* Sentences of the reasons that do not name a program. */
static const char *const plain_text[R_COUNT] = {
    [R_NONE]        = "no explanation",
    [R_CPU_GENERAL] = "CPU busy, no single program stands out",
    [R_COOLING]     = "CPU hot without extra load: probably cooling "
                      "(fan, dust, room temperature)",
    [R_THROTTLE]    = "CPU frequency capped by the system (thermal or "
                      "power throttling)",
    [R_MEM_GENERAL] = "RAM use high, no single program stands out",
    [R_DISK_FULL]   = "the root filesystem is filling up",
    [R_STORAGE]     = "storage slow or saturated (requests waiting on "
                      "the disk)",
    [R_GPU]         = "GPU busier than normal",
};

void explanation_text(enum reason r, const char *process, double amount,
                      char *buf, size_t size)
{
    switch (r) {
    case R_CPU_PROCESS:
        snprintf(buf, size, "CPU taken by \"%s\" (%.0f%% of one core above "
                 "its normal use)", process, amount);
        break;
    case R_HEAT_LOAD:
        snprintf(buf, size, "CPU heated by the load of \"%s\" (%.0f%% of one "
                 "core above its normal use)", process, amount);
        break;
    case R_MEM_PROCESS:
        snprintf(buf, size, "RAM filled by \"%s\" (%.0f MB above its normal "
                 "use)", process, amount);
        break;
    default:
        snprintf(buf, size, "%s", plain_text[r]);
        break;
    }
}
