/* baseline.c - the model.
 *
 *   calibration 1:  mean (mu) and standard deviation (sigma) per metric
 *   calibration 2:  mean (mu_I) and standard deviation (sigma_I) of the
 *                   weighted index while the system is still normal
 *   monitoring:     z = (x - mu) / sigma          how far from normal
 *                   s = a*z + (1-a)*s             ignore isolated spikes
 *                   D = max(0, s_i)               "max" method
 *                   I = sum w_i * max(0, s_i)     "weights" method
 *                   alert when the index of the selected method stays
 *                   over its threshold (2, or mu_I + k*sigma_I) for
 *                   ALERT_PERSIST samples in a row
 *                   gain = max(-s_i, 0)           best metric right now
 *                   improved when gain >= 2 and nothing degraded
 */
#include "baseline.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

#include "util.h"

/* ------------------------------------------------------------------ */
/* Tables of the model                                                 */
/* ------------------------------------------------------------------ */

/* Minimum sigma per metric. An idle system can be so stable that sigma is
 * almost zero, which would turn any tiny change into a huge z-score. The
 * floor is the smallest change we consider meaningful for that metric. */
static const double sigma_floor[M_COUNT] = {
    [M_CPU]       = 2.0,     /* percentage points */
    [M_MEM]       = 1.0,
    [M_SWAP]      = 1.0,
    [M_TEMP]      = 2.0,     /* degrees Celsius   */
    [M_PSI_CPU]   = 1.0,
    [M_PSI_MEM]   = 1.0,
    [M_PSI_IO]    = 1.0,
    [M_LATENCY]   = 100.0,   /* microseconds      */
    [M_THROTTLE]  = 5.0,     /* percentage points */
    [M_SWAPIO]    = 100.0,   /* pages per second  */
    [M_DISK_FULL] = 2.0,     /* percentage points */
    [M_DISK_IO]   = 5.0,     /* milliseconds      */
    [M_GPU]       = 5.0,     /* percentage points */
};

/* Same idea for sigma_I: on an idle system the index barely moves and
 * the threshold would sit almost at mu_I. */
#define INDEX_SIGMA_FLOOR 0.5

/* Weights of the "weights" method. What matters is how a metric hurts
 * the user, not how busy the machine is:
 *
 *   - PSI (time tasks spent WAITING for CPU, memory or disk) and the
 *     wake-up latency measure what a person notices: things are slow.
 *     They get the largest weights.
 *   - CPU use, RAM use and temperature only say the machine is working.
 *     A compiler at 100 % CPU with nothing waiting is the computer doing
 *     its job. Their z-scores are also "cheap": against an idle baseline,
 *     half the cores busy is already z = 27 for CPU use. So they get very
 *     small weights (0.02 * 27 is about 0.5): context, never an alert on
 *     their own.
 *   - Swap, swap activity, disk latency, frequency limit and disk space
 *     sit in between: symptoms of a shortage, but also of normal work.
 *
 * Only the ratios between weights matter: multiplying all of them by c
 * multiplies I, mu_I and sigma_I by c, and the alert does not change. */
static const double default_weight[M_COUNT] = {
    [M_CPU]       = 0.02,
    [M_MEM]       = 0.02,
    [M_SWAP]      = 0.1,
    [M_TEMP]      = 0.02,
    [M_PSI_CPU]   = 1.0,
    [M_PSI_MEM]   = 1.0,
    [M_PSI_IO]    = 0.7,
    [M_LATENCY]   = 0.8,
    [M_THROTTLE]  = 0.1,
    [M_SWAPIO]    = 0.3,
    [M_DISK_FULL] = 0.1,
    [M_DISK_IO]   = 0.3,
    [M_GPU]       = 0.02,
};

/* ------------------------------------------------------------------ */
/* Settings                                                            */
/* ------------------------------------------------------------------ */

void model_defaults(struct model *cfg)
{
    cfg->method = METHOD_MAX;
    cfg->alpha  = EWMA_ALPHA;
    cfg->k      = INDEX_K;
    memcpy(cfg->weight, default_weight, sizeof cfg->weight);
}

const char *method_name(enum method m)
{
    return m == METHOD_WEIGHTS ? "weights" : "max";
}

/* "psi_cpu_pct=1,cpu_pct=0.1" -> change those weights. A name may appear
 * more than once (the last value wins). Nothing changes if any name or
 * number is wrong. */
#define MAX_WEIGHT_ITEMS 64

static bool set_weights(struct model *cfg, const char *list)
{
    char copy[1024];
    char *item[MAX_WEIGHT_ITEMS];
    double w[M_COUNT];

    if (strlen(list) >= sizeof copy)
        return false;
    snprintf(copy, sizeof copy, "%s", list);
    memcpy(w, cfg->weight, sizeof w);

    int n = csv_split(copy, item, MAX_WEIGHT_ITEMS);
    for (int i = 0; i < n; i++) {
        char *eq = strchr(item[i], '=');        /* "name=value" */
        if (!eq)
            return false;
        *eq = '\0';
        int m = metric_from_name(item[i]);
        if (m < 0 || !text_to_number(eq + 1, 0.0, 1e9, &w[m]))
            return false;
    }
    memcpy(cfg->weight, w, sizeof w);
    return true;
}

bool model_option(struct model *cfg, int option, const char *value)
{
    switch (option) {
    case 'm':
        if (strcmp(value, "max") == 0)
            cfg->method = METHOD_MAX;
        else if (strcmp(value, "weights") == 0)
            cfg->method = METHOD_WEIGHTS;
        else
            return false;
        return true;
    case 't':
        return text_to_number(value, 0.0, 100.0, &cfg->k);
    case 'a':
        return text_to_number(value, 0.001, 1.0, &cfg->alpha);
    case 'w':
        return set_weights(cfg, value);
    }
    return false;
}

void baseline_init(struct baseline *b, const struct model *cfg)
{
    memset(b, 0, sizeof *b);
    b->cfg = *cfg;
}

double baseline_threshold(const struct baseline *b)
{
    if (b->cfg.method == METHOD_WEIGHTS)
        return b->index_mean + b->cfg.k * b->index_sigma;
    return ALERT_THRESHOLD;
}

/* ------------------------------------------------------------------ */
/* Statistics                                                          */
/* ------------------------------------------------------------------ */

/* Welford's algorithm: running mean and sum of squared distances, one
 * value at a time, without keeping the values. */
static void welford(long *count, double *mean, double *m2, double x)
{
    (*count)++;
    double delta = x - *mean;
    *mean += delta / (double)*count;
    *m2   += delta * (x - *mean);
}

static double std_dev(long count, double m2)
{
    return count > 1 ? sqrt(m2 / (double)(count - 1)) : 0.0;
}

/* Smoothed z-score of one metric: z, then the EWMA. */
static double smooth(struct baseline *b, int m, double x)
{
    double z = (x - b->mean[m]) / b->sigma[m];
    double a = b->cfg.alpha;

    if (b->ewma_started[m]) {
        b->ewma[m] = a * z + (1.0 - a) * b->ewma[m];
    } else {
        b->ewma[m] = z;              /* first value: nothing to smooth */
        b->ewma_started[m] = true;
    }
    return b->ewma[m];
}

/* z-scores and both indexes of one sample. */
static void score(struct baseline *b, const struct sample *s,
                  struct verdict *v)
{
    double biggest_term = 0.0;

    memset(v, 0, sizeof *v);
    v->cause_max = v->cause_w = v->cause = v->best = -1;

    for (int m = 0; m < M_COUNT; m++) {
        if (!s->valid[m] || b->count[m] == 0)
            continue;
        double sm = smooth(b, m, s->value[m]);
        v->z[m] = sm;

        /* Max method: the worst metric. */
        if (sm > v->index_max) {
            v->index_max = sm;
            v->cause_max = m;
        }

        /* Weights method. Only "worse than normal" counts: a metric that
         * is better than usual must not hide another one that is worse. */
        if (sm > 0.0) {
            double term = b->cfg.weight[m] * sm;
            v->index_w += term;
            if (term > biggest_term) {
                biggest_term = term;
                v->cause_w = m;
            }
        }

        /* Improvement: the metric furthest below normal. */
        if (-sm > v->gain) {
            v->gain = -sm;
            v->best = m;
        }
    }
}

/* ------------------------------------------------------------------ */
/* Calibration                                                         */
/* ------------------------------------------------------------------ */

bool baseline_calibrate(struct baseline *b, const struct sample *s,
                        long n, long total)
{
    /* First half: mu and sigma of every metric. */
    if (!b->metrics_ready) {
        for (int m = 0; m < M_COUNT; m++)
            if (s->valid[m])
                welford(&b->count[m], &b->mean[m], &b->m2[m], s->value[m]);

        if (n + 1 >= total / 2) {
            for (int m = 0; m < M_COUNT; m++)
                b->sigma[m] = at_least(std_dev(b->count[m], b->m2[m]),
                                       sigma_floor[m]);
            b->metrics_ready = true;
        }
        return false;
    }

    /* Second half: with mu and sigma fixed, the values the weighted index
     * takes on a normal system: mu_I and sigma_I. */
    struct verdict v;
    score(b, s, &v);
    welford(&b->index_count, &b->index_mean, &b->index_m2, v.index_w);

    if (n + 1 >= total) {
        b->index_sigma = at_least(std_dev(b->index_count, b->index_m2),
                                  INDEX_SIGMA_FLOOR);
        b->ready = true;
        return true;
    }
    return false;
}

/* ------------------------------------------------------------------ */
/* Monitoring                                                          */
/* ------------------------------------------------------------------ */

/* Hysteresis: `*state` only flips after ALERT_PERSIST samples in a row
 * disagree with it. `*streak` counts those samples. */
static void hold(bool wanted, bool *state, int *streak)
{
    if (wanted == *state) {
        *streak = 0;                 /* agrees: start counting again */
        return;
    }
    if (++*streak >= ALERT_PERSIST) {
        *state  = wanted;            /* disagreed long enough: flip */
        *streak = 0;
    }
}

void baseline_judge(struct baseline *b, const struct sample *s,
                    struct verdict *v)
{
    score(b, s, v);

    bool weights = b->cfg.method == METHOD_WEIGHTS;
    v->index     = weights ? v->index_w : v->index_max;
    v->cause     = weights ? v->cause_w : v->cause_max;
    v->threshold = baseline_threshold(b);

    /* Degraded: the index over its threshold. Better than normal: some
     * metric 2 sigma below normal while nothing is degraded. */
    bool over   = v->index >= v->threshold;
    bool better = v->gain >= ALERT_THRESHOLD && !over;
    hold(over, &b->alert, &b->streak);
    hold(better, &b->improved, &b->gain_streak);

    v->alert    = b->alert;
    v->improved = b->improved;
}
