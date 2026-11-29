/* attribution.h - explicit rules that turn a deviation into a cause. */
#ifndef VIGIA_ATTRIBUTION_H
#define VIGIA_ATTRIBUTION_H

#include <stddef.h>
#include "baseline.h"
#include "procs.h"

enum reason {
    R_NONE = 0,
    R_CPU_PROCESS,   /* one program is using the CPU                   */
    R_CPU_GENERAL,   /* CPU busy, no single program stands out         */
    R_HEAT_LOAD,     /* temperature up because a program loads the CPU */
    R_COOLING,       /* temperature up without CPU load                */
    R_THROTTLE,      /* CPU frequency capped                           */
    R_MEM_PROCESS,   /* one program is filling the RAM                 */
    R_MEM_GENERAL,   /* RAM high, no single program stands out         */
    R_DISK_FULL,     /* root filesystem filling up                     */
    R_STORAGE,       /* disk requests slow or queued                   */
    R_GPU,           /* GPU busier than normal                         */
    R_COUNT
};

#define TOP_PROGRAMS 5

struct explanation {
    enum reason reason;
    char   process[PROC_NAME_LEN];   /* empty when no program is blamed */
    double amount;                   /* % of a core or MB above normal  */

    /* Every program that contributed, largest first. */
    struct culprit top[TOP_PROGRAMS];
    int    n_top;
    bool   top_is_memory;            /* amounts in MB instead of % CPU  */
};

/* Apply the rules to a verdict (uses the last procs_scan). */
void attribute(const struct verdict *v, struct explanation *e);

/* Short name of a reason (CSV) and the way back. */
const char *reason_name(enum reason r);
enum reason reason_from_name(const char *name);

/* One sentence a person can read. */
void explanation_text(enum reason r, const char *process, double amount,
                      char *buf, size_t size);

#endif
