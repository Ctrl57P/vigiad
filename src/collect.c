/* collect.c - system metrics.
 *
 * Every metric comes from a small text file the kernel publishes. If a
 * file is missing or unreadable, that metric is only marked invalid: the
 * daemon keeps running with the others.
 *
 * Two kinds of sources:
 *   - a current value (RAM in use, temperature): read it and done;
 *   - a counter that only grows (CPU time, microseconds spent waiting):
 *     what matters is how much it grew since the previous sample.
 *     struct counter remembers the previous reading.
 */
#define _POSIX_C_SOURCE 200809L
#include "collect.h"

#include <stdio.h>
#include <string.h>
#include <sys/statvfs.h>
#include <time.h>
#include <unistd.h>

#define LINE_LEN 256
#define PATH_LEN 128

/* ------------------------------------------------------------------ */
/* Metric names                                                        */
/* ------------------------------------------------------------------ */

static const char *const names[M_COUNT] = {
    "cpu_pct", "mem_pct", "swap_pct", "temp_c",
    "psi_cpu_pct", "psi_mem_pct", "psi_io_pct", "latency_us",
    "throttle_pct", "swapio_pps", "disk_full_pct", "disk_io_ms", "gpu_pct",
};

static const char *const labels[M_COUNT] = {
    "CPU usage", "RAM usage", "swap usage", "CPU temperature",
    "CPU pressure", "memory pressure", "I/O pressure", "wake-up latency",
    "CPU frequency limit", "swap activity", "disk space", "disk latency",
    "GPU usage",
};

static const char *const units[M_COUNT] = {
    "%", "%", "%", "C", "%", "%", "%", "us", "%", "pg/s", "%", "ms", "%",
};

const char *metric_name(int m)  { return names[m]; }
const char *metric_label(int m) { return labels[m]; }
const char *metric_unit(int m)  { return units[m]; }

const char *metric_name_or_empty(int m)
{
    return m >= 0 ? names[m] : "";
}

int metric_from_name(const char *name)
{
    for (int m = 0; m < M_COUNT; m++)
        if (strcmp(names[m], name) == 0)
            return m;
    return -1;
}

/* ------------------------------------------------------------------ */
/* Small helpers                                                       */
/* ------------------------------------------------------------------ */

/* A kernel counter that only grows, and its previous reading. */
struct counter {
    unsigned long long prev;
    bool ok;                         /* prev holds a real reading */
};

/* Store a new reading. Returns true, with *grew set, when there is a
 * previous reading to compare with and the counter did not go back. */
static bool counter_step(struct counter *c, bool ok, unsigned long long now,
                         double *grew)
{
    bool usable = ok && c->ok && now >= c->prev;
    if (usable)
        *grew = (double)(now - c->prev);
    c->prev = now;
    c->ok   = ok;
    return usable;
}

/* Mark one metric of the sample as measured. */
static void set(struct sample *s, int m, double value)
{
    s->value[m] = value;
    s->valid[m] = true;
}

/* The first number in a file (sysfs files hold a single number). */
static bool read_number(const char *path, double *value)
{
    FILE *f = fopen(path, "r");
    if (!f)
        return false;
    bool ok = fscanf(f, "%lf", value) == 1;
    fclose(f);
    return ok;
}

/* The number on the line that starts with `key`, in files made of
 * "key value" lines such as /proc/meminfo ("MemTotal:  16000 kB") or
 * /proc/vmstat ("pswpin 0"). The key includes its ':' or ' '. */
static bool read_key(const char *path, const char *key,
                     unsigned long long *value)
{
    FILE *f = fopen(path, "r");
    if (!f)
        return false;
    char line[LINE_LEN];
    size_t len = strlen(key);
    bool found = false;
    while (!found && fgets(line, sizeof line, f))
        found = strncmp(line, key, len) == 0 &&
                sscanf(line + len, "%llu", value) == 1;
    fclose(f);
    return found;
}

/* ------------------------------------------------------------------ */
/* Metrics that are a current value                                    */
/* ------------------------------------------------------------------ */

/* RAM and swap in use, as a percentage of their size. */
static void read_memory(struct sample *s)
{
    const char *path = "/proc/meminfo";
    unsigned long long total, avail, swap_total, swap_free;

    if (read_key(path, "MemTotal:", &total) &&
        read_key(path, "MemAvailable:", &avail) &&
        total > 0 && avail <= total)
        set(s, M_MEM, 100.0 * (double)(total - avail) / (double)total);

    if (read_key(path, "SwapTotal:", &swap_total) &&
        read_key(path, "SwapFree:", &swap_free) &&
        swap_total > 0 && swap_free <= swap_total)
        set(s, M_SWAP, 100.0 * (double)(swap_total - swap_free) /
                       (double)swap_total);
}

static char temp_path[PATH_LEN];     /* found once by find_temp_sensor */

/* Look for a known CPU sensor among /sys/class/hwmon/hwmon0..15. */
static void find_temp_sensor(void)
{
    static const char *const known[] = {
        "k10temp", "coretemp", "zenpower", "cpu_thermal",
    };

    for (int i = 0; i < 16; i++) {
        char path[PATH_LEN], name[32] = "";
        snprintf(path, sizeof path, "/sys/class/hwmon/hwmon%d/name", i);
        FILE *f = fopen(path, "r");
        if (!f)
            continue;
        if (fgets(name, sizeof name, f))
            name[strcspn(name, "\n")] = '\0';
        fclose(f);

        for (size_t k = 0; k < sizeof known / sizeof known[0]; k++) {
            if (strcmp(name, known[k]) == 0) {
                snprintf(temp_path, sizeof temp_path,
                         "/sys/class/hwmon/hwmon%d/temp1_input", i);
                return;
            }
        }
    }
}

static void read_temperature(struct sample *s)
{
    double millidegrees;
    if (temp_path[0] != '\0' && read_number(temp_path, &millidegrees))
        set(s, M_TEMP, millidegrees / 1000.0);
}

static double elapsed_us(const struct timespec *a, const struct timespec *b)
{
    return (double)(b->tv_sec - a->tv_sec) * 1e6 +
           (double)(b->tv_nsec - a->tv_nsec) / 1e3;
}

/* Responsiveness: ask for a 10 ms sleep and measure how late the
 * scheduler wakes us up. A busy system wakes us later. */
static void read_latency(struct sample *s)
{
    const struct timespec ten_ms = { .tv_sec = 0, .tv_nsec = 10000000L };
    struct timespec before, after;

    if (clock_gettime(CLOCK_MONOTONIC, &before) != 0)
        return;
    nanosleep(&ten_ms, NULL);
    if (clock_gettime(CLOCK_MONOTONIC, &after) != 0)
        return;

    double late = elapsed_us(&before, &after) - 10000.0;
    set(s, M_LATENCY, late > 0.0 ? late : 0.0);
}

/* Throttling: how far the allowed frequency (scaling_max_freq) is below
 * what the hardware can do (cpuinfo_max_freq), averaged over the CPUs.
 * The kernel lowers the limit when it throttles. 0 = no limit. */
static void read_throttle(struct sample *s)
{
    const char *dir = "/sys/devices/system/cpu";
    double sum = 0.0;
    int cpus = 0;

    for (int i = 0; i < 256; i++) {
        char path[PATH_LEN];
        double limit, max;
        snprintf(path, sizeof path, "%s/cpu%d/cpufreq/scaling_max_freq",
                 dir, i);
        if (!read_number(path, &limit))
            break;
        snprintf(path, sizeof path, "%s/cpu%d/cpufreq/cpuinfo_max_freq",
                 dir, i);
        if (!read_number(path, &max) || max <= 0.0)
            break;
        if (limit < max)
            sum += 100.0 * (max - limit) / max;
        cpus++;
    }
    if (cpus > 0)
        set(s, M_THROTTLE, sum / cpus);
}

/* Percentage of the root filesystem in use, same formula as `df`. */
static void read_disk_full(struct sample *s)
{
    struct statvfs fs;
    if (statvfs("/", &fs) != 0)
        return;
    double used  = (double)(fs.f_blocks - fs.f_bfree);
    double total = used + (double)fs.f_bavail;
    if (total > 0.0)
        set(s, M_DISK_FULL, 100.0 * used / total);
}

static char gpu_path[PATH_LEN];      /* found once by find_gpu */

/* Optional GPU usage. Only drivers that publish gpu_busy_percent in sysfs
 * (amdgpu and others); the daemon never runs programs like nvidia-smi. */
static void find_gpu(void)
{
    for (int i = 0; i < 8; i++) {
        char path[PATH_LEN];
        double busy;
        snprintf(path, sizeof path,
                 "/sys/class/drm/card%d/device/gpu_busy_percent", i);
        if (read_number(path, &busy)) {
            snprintf(gpu_path, sizeof gpu_path, "%s", path);
            return;
        }
    }
}

static void read_gpu(struct sample *s)
{
    double busy;
    if (gpu_path[0] != '\0' && read_number(gpu_path, &busy) &&
        busy >= 0.0 && busy <= 100.0)
        set(s, M_GPU, busy);
}

/* ------------------------------------------------------------------ */
/* Metrics that come from a growing counter                            */
/* ------------------------------------------------------------------ */

static struct counter cpu_total, cpu_idle;

/* CPU use: of the time that passed, how much was NOT idle.
 * /proc/stat, first line: "cpu user nice system idle iowait irq ...". */
static void read_cpu(struct sample *s)
{
    unsigned long long v[8] = {0}, total = 0;
    FILE *f = fopen("/proc/stat", "r");
    int n = 0;
    if (f) {
        n = fscanf(f, "cpu %llu %llu %llu %llu %llu %llu %llu %llu",
                   &v[0], &v[1], &v[2], &v[3], &v[4], &v[5], &v[6], &v[7]);
        fclose(f);
    }
    for (int i = 0; i < 8; i++)
        total += v[i];
    unsigned long long idle = v[3] + v[4];       /* idle + iowait */

    double d_total, d_idle;
    bool ok = n >= 4;
    bool a = counter_step(&cpu_total, ok, total, &d_total);
    bool b = counter_step(&cpu_idle, ok, idle, &d_idle);
    if (a && b && d_total > 0.0)
        set(s, M_CPU, 100.0 * (d_total - d_idle) / d_total);
}

static struct counter psi[3];
static const char *const psi_file[3] = {
    "/proc/pressure/cpu", "/proc/pressure/memory", "/proc/pressure/io",
};
static const int psi_metric[3] = { M_PSI_CPU, M_PSI_MEM, M_PSI_IO };

/* Pressure (PSI): percentage of the time some task was waiting for CPU,
 * memory or disk. First line: "some avg10=... total=<microseconds>". */
static void read_pressure(struct sample *s, double dt_us)
{
    for (int i = 0; i < 3; i++) {
        unsigned long long stalled = 0;
        char line[LINE_LEN];
        bool ok = false;
        FILE *f = fopen(psi_file[i], "r");
        if (f) {
            const char *p = fgets(line, sizeof line, f) ?
                            strstr(line, "total=") : NULL;
            ok = p && sscanf(p, "total=%llu", &stalled) == 1;
            fclose(f);
        }

        double grew;
        if (counter_step(&psi[i], ok, stalled, &grew) && dt_us > 0.0) {
            double pct = 100.0 * grew / dt_us;
            set(s, psi_metric[i], pct > 100.0 ? 100.0 : pct);
        }
    }
}

static struct counter swap_pages;

/* Swap activity: pages moved in and out of swap per second. */
static void read_swap_activity(struct sample *s, double dt_us)
{
    unsigned long long in = 0, out = 0;
    bool ok = read_key("/proc/vmstat", "pswpin ", &in) &&
              read_key("/proc/vmstat", "pswpout ", &out);

    double grew;
    if (counter_step(&swap_pages, ok, in + out, &grew) && dt_us > 0.0)
        set(s, M_SWAPIO, grew * 1e6 / dt_us);
}

static struct counter io_requests, io_ms;

/* Disk latency: average milliseconds per request in this interval, over
 * every physical disk (/proc/diskstats). Partitions and virtual devices
 * are skipped so nothing is counted twice. 0 when the disks were idle. */
static void read_disk_latency(struct sample *s)
{
    unsigned long long requests = 0, ms = 0;
    FILE *f = fopen("/proc/diskstats", "r");
    bool ok = f != NULL;
    char line[LINE_LEN];

    while (f && fgets(line, sizeof line, f)) {
        char name[32], path[PATH_LEN];
        unsigned long long rd, rd_ms, wr, wr_ms;
        if (sscanf(line, "%*u %*u %31s %llu %*u %*u %llu %llu %*u %*u %llu",
                   name, &rd, &rd_ms, &wr, &wr_ms) != 5)
            continue;
        if (strncmp(name, "dm-", 3) == 0 || strncmp(name, "loop", 4) == 0 ||
            strncmp(name, "zram", 4) == 0 || strncmp(name, "ram", 3) == 0)
            continue;
        snprintf(path, sizeof path, "/sys/block/%s", name);
        if (access(path, F_OK) != 0)         /* a partition, not a disk */
            continue;
        requests += rd + wr;
        ms       += rd_ms + wr_ms;
    }
    if (f)
        fclose(f);

    double d_requests, d_ms;
    bool a = counter_step(&io_requests, ok, requests, &d_requests);
    bool b = counter_step(&io_ms, ok, ms, &d_ms);
    if (a && b)
        set(s, M_DISK_IO, d_requests > 0.0 ? d_ms / d_requests : 0.0);
}

/* ------------------------------------------------------------------ */
/* Public functions                                                    */
/* ------------------------------------------------------------------ */

static struct timespec prev_time;

void collect_sample(struct sample *s)
{
    memset(s, 0, sizeof *s);
    read_latency(s);                 /* first: it sleeps 10 ms */

    struct timespec now;
    clock_gettime(CLOCK_MONOTONIC, &now);
    double dt_us = elapsed_us(&prev_time, &now);
    prev_time = now;

    read_cpu(s);
    read_pressure(s, dt_us);
    read_swap_activity(s, dt_us);
    read_disk_latency(s);
    read_memory(s);
    read_temperature(s);
    read_throttle(s);
    read_disk_full(s);
    read_gpu(s);
}

void collect_init(void)
{
    find_temp_sensor();
    find_gpu();

    /* A first sample stores the starting value of every counter, so the
     * next sample can already compute how much they grew. */
    struct sample ignored;
    collect_sample(&ignored);
}
