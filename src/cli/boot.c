/* boot.c - "vigia boot": how long this boot took, against the others.
 *
 * Same model as the daemon, on one number: the boot time x of this boot,
 * mu and sigma of the previous boots, z = (x - mu) / sigma. A slow boot
 * (z >= 2) lists the slowest services.
 *
 * Every boot is one line of ~/.local/state/vigia/boots.csv:
 *   boot_id,unix_time,seconds
 * boot_id comes from the kernel and is different on every boot, so the
 * same boot is never recorded twice.
 */
#define _POSIX_C_SOURCE 200809L
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "baseline.h"
#include "cli.h"
#include "util.h"

#define BOOT_SIGMA_FLOOR 2.0     /* seconds */
#define BOOT_MIN_HISTORY 3       /* boots needed before judging one */

/* "systemd-analyze time" ends with "... = 1min 5.781s": add the parts. */
static bool parse_boot_seconds(const char *text, double *seconds)
{
    const char *p = strchr(text, '=');
    if (!p)
        return false;
    p++;
    *seconds = 0.0;
    bool any = false;
    while (*p && *p != '\n') {
        char *end;
        double v = strtod(p, &end);          /* the number ...          */
        if (end == p)
            break;
        if (strncmp(end, "min", 3) == 0) {   /* ... and its unit        */
            v *= 60.0;
            end += 3;
        } else if (strncmp(end, "ms", 2) == 0) {
            v /= 1000.0;
            end += 2;
        } else if (*end == 'h') {
            v *= 3600.0;
            end++;
        } else if (*end == 's') {
            end++;
        } else {
            break;
        }
        *seconds += v;
        any = true;
        p = end;
    }
    return any;
}

/* Mean and standard deviation of the recorded boots, leaving out
 * `skip_id` (this boot). Returns how many boots were used. */
static int boot_stats(const char *skip_id, double *mean, double *sd)
{
    char path[PATH_LEN], line[160];
    user_path(path, "boots.csv");
    *mean = *sd = 0.0;
    FILE *f = fopen(path, "r");
    if (!f)
        return 0;

    int n = 0;
    double m2 = 0.0;
    while (fgets(line, sizeof line, f)) {
        char id[64];
        double secs;
        if (sscanf(line, "%63[^,],%*[^,],%lf", id, &secs) != 2 ||
            (skip_id && strcmp(id, skip_id) == 0))
            continue;
        n++;
        double delta = secs - *mean;         /* Welford, as in baseline.c */
        *mean += delta / n;
        m2    += delta * (secs - *mean);
    }
    fclose(f);
    *sd = n > 1 ? sqrt(m2 / (n - 1)) : 0.0;
    return n;
}

static bool boot_recorded(const char *boot_id)
{
    char path[PATH_LEN], line[160];
    user_path(path, "boots.csv");
    FILE *f = fopen(path, "r");
    if (!f)
        return false;
    bool found = false;
    size_t len = strlen(boot_id);
    while (!found && fgets(line, sizeof line, f))
        found = strncmp(line, boot_id, len) == 0 && line[len] == ',';
    fclose(f);
    return found;
}

/* Add this boot to boots.csv, once. */
static void record_boot(const char *boot_id, double seconds)
{
    char path[PATH_LEN];
    FILE *f;
    if (boot_id[0] == '\0' || boot_recorded(boot_id) || !make_dirs(user_dir))
        return;
    user_path(path, "boots.csv");
    if ((f = fopen(path, "a")) != NULL) {
        fprintf(f, "%s,%lld,%.3f\n", boot_id, (long long)time(NULL), seconds);
        fclose(f);
    }
}

/* Print the first 5 lines of "systemd-analyze blame": slowest services. */
static void print_slowest_services(void)
{
    char out[2048];
    char *blame[] = { "systemd-analyze", "blame", "--no-pager", NULL };
    if (run(blame, out, sizeof out) != 0)
        return;
    int lines = 0;
    for (char *p = out; *p && lines < 5; p++) {
        putchar(*p);
        lines += *p == '\n';
    }
}

/* Part of "vigia report". */
void print_boot_history(void)
{
    double mean, sd;
    int n = boot_stats(NULL, &mean, &sd);
    if (n == 0)
        return;
    section("BOOT TIME");
    printf("  %d boot%s recorded, mean %.1f s, sigma %.1f s\n", n,
           n == 1 ? "" : "s", mean, sd);
}

int cmd_boot(int argc, char **argv)
{
    bool notify = argc > 1 && strcmp(argv[1], "--notify") == 0;

    char out[1024], boot_id[64] = "";
    char *analyze[] = { "systemd-analyze", "time", NULL };
    double seconds;
    if (run(analyze, out, sizeof out) != 0 ||
        !parse_boot_seconds(out, &seconds)) {
        fprintf(stderr, "vigia: boot time not available yet (the boot has "
                "not finished)\n");
        return EXIT_FAILURE;
    }
    FILE *f = fopen("/proc/sys/kernel/random/boot_id", "r");
    if (f) {
        if (fscanf(f, "%63s", boot_id) != 1)
            boot_id[0] = '\0';
        fclose(f);
    }

    /* Compare with the previous boots, then record this one. */
    double mean, sd;
    int n = boot_stats(boot_id, &mean, &sd);
    double sigma = at_least(sd, BOOT_SIGMA_FLOOR);
    double z = n >= BOOT_MIN_HISTORY ? (seconds - mean) / sigma : 0.0;
    record_boot(boot_id, seconds);

    printf("This boot took %.1f s\n", seconds);
    if (n < BOOT_MIN_HISTORY) {
        printf("Not enough history to compare yet (%d of %d boots).\n", n,
               BOOT_MIN_HISTORY);
        return EXIT_SUCCESS;
    }
    printf("Previous %d boots: mean %.1f s, sigma %.1f s -> z = %.1f\n", n,
           mean, sigma, z);
    if (z < ALERT_THRESHOLD) {
        printf("Normal.\n");
        return EXIT_SUCCESS;
    }

    printf("Slower than normal. Slowest services:\n");
    print_slowest_services();
    if (notify) {
        char body[200];
        snprintf(body, sizeof body, "This boot took %.0f s; normal is %.0f s."
                 "\nRun 'vigia boot' to see the slowest services.", seconds,
                 mean);
        send_notification("normal", "Slow boot", body, false);
    }
    return EXIT_SUCCESS;
}
