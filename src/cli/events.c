/* events.c - what changed on the system: packages from the pacman log.
 * Used by "vigia report" (events before an episode) and "vigia top"
 * (new software in the last days). */
#define _GNU_SOURCE        /* strptime and timegm */
#include <stdio.h>
#include <string.h>
#include <time.h>

#include "cli.h"

/* Lines of /var/log/pacman.log look like:
 *   [2026-11-14T20:01:02+0100] [ALPM] upgraded linux (6.1 -> 6.2) */
void for_each_package_change(double from, double to, package_fn fn,
                             void *ctx)
{
    FILE *f = fopen("/var/log/pacman.log", "r");
    if (!f)
        return;

    char line[512];
    while (fgets(line, sizeof line, f)) {
        struct tm tm;
        memset(&tm, 0, sizeof tm);
        char *rest = strptime(line, "[%Y-%m-%dT%H:%M:%S%z]", &tm);
        if (!rest)
            continue;
        /* timegm reads the fields as UTC; subtract the zone offset. */
        double t = (double)timegm(&tm) - (double)tm.tm_gmtoff;
        char action[16], name[64];
        if (t < from || t > to ||
            sscanf(rest, " [ALPM] %15s %63s", action, name) != 2)
            continue;
        if (strcmp(action, "upgraded") == 0 ||
            strcmp(action, "installed") == 0 ||
            strcmp(action, "removed") == 0)
            fn(t, action, name, ctx);
    }
    fclose(f);
}
