/* baseline.h - the model: what is "normal" and how far the system is
 * from it. The daemon and vigia-replay both use it, so a replay computes
 * exactly what the daemon would have computed. */
#ifndef VIGIA_BASELINE_H
#define VIGIA_BASELINE_H

#include <stdbool.h>
#include "collect.h"

#define EWMA_ALPHA       0.3   /* default weight of the newest sample      */
#define ALERT_THRESHOLD  2.0   /* "max" method: alert at 2 sigma           */
#define INDEX_K          5.0   /* "weights" method: alert at mu_I + k*s_I  */
#define ALERT_PERSIST    5     /* consecutive samples to switch the alert  */

/* Two ways of turning the per-metric scores s_i into one index:
 *   max      D = max(0, s_i)                 alert when D >= 2
 *   weights  I = sum of w_i * max(0, s_i)    alert when I >= mu_I + k*sigma_I */
enum method { METHOD_MAX = 0, METHOD_WEIGHTS };

/* Settings of the model. */
struct model {
    enum method method;
    double alpha;              /* EWMA smoothing factor                   */
    double k;                  /* sigmas of the index for the threshold   */
    double weight[M_COUNT];    /* w_i of every metric (weights method)    */
};

/* Command-line options of the model, shared by vigiad and vigia-replay. */
#define MODEL_OPTIONS "m:t:a:w:"
#define MODEL_USAGE \
    "  -m  alert method: max (default) or weights\n" \
    "  -t  k of the weights method: alert at mu_I + k*sigma_I (default 5)\n" \
    "  -a  EWMA smoothing factor alpha, 0 < alpha <= 1 (default 0.3)\n" \
    "  -w  change weights, e.g. -w psi_cpu_pct=1,cpu_pct=0.1\n"

struct baseline {
    struct model cfg;

    /* Calibration, first half: mean and variance of every metric. */
    long   count[M_COUNT];
    double mean[M_COUNT];      /* mu    */
    double m2[M_COUNT];        /* sum of squared distances to the mean */
    double sigma[M_COUNT];     /* sigma, fixed when the first half ends */
    bool   metrics_ready;

    /* Calibration, second half: mean and variance of the weighted index. */
    long   index_count;
    double index_mean;         /* mu_I    */
    double index_m2;
    double index_sigma;        /* sigma_I */
    bool   ready;              /* calibration over: monitoring */

    /* Monitoring. */
    double ewma[M_COUNT];      /* smoothed z-score s_i of every metric */
    bool   ewma_started[M_COUNT];
    int    streak;             /* samples in a row contradicting `alert` */
    bool   alert;
    int    gain_streak;        /* same, for `improved`                   */
    bool   improved;
};

/* The judgement of one sample. */
struct verdict {
    double z[M_COUNT];         /* smoothed z-score, 0 if metric invalid   */

    /* Both indexes are always computed, so they can be compared. */
    double index_max;          /* D: worst smoothed z (0 if none above 0) */
    int    cause_max;          /* metric behind D, -1 if none             */
    double index_w;            /* I: weighted sum of the smoothed z       */
    int    cause_w;            /* metric with the largest w_i * s_i       */

    /* The ones of the selected method: what the alert is based on. */
    double index;
    int    cause;
    double threshold;          /* 2, or mu_I + k * sigma_I               */
    bool   alert;

    double gain;               /* improvement: best smoothed z below 0    */
    int    best;               /* metric behind the gain, -1 if none      */
    bool   improved;           /* sustained gain and nothing degraded     */
};

/* Settings: defaults, and one command-line option (-m, -t, -a or -w).
 * model_option returns false if the value is wrong. */
void model_defaults(struct model *cfg);
bool model_option(struct model *cfg, int option, const char *value);
const char *method_name(enum method m);

/* Start an empty baseline with these settings. */
void baseline_init(struct baseline *b, const struct model *cfg);

/* One calibration sample. `n` is its number (0, 1, 2...) and `total` the
 * length of the calibration. Returns true when calibration has just
 * ended (b->ready is then true). */
bool baseline_calibrate(struct baseline *b, const struct sample *s,
                        long n, long total);

/* One monitoring sample: compare it with the baseline. */
void baseline_judge(struct baseline *b, const struct sample *s,
                    struct verdict *v);

/* Alert threshold of the selected method. */
double baseline_threshold(const struct baseline *b);

#endif
