/* vigia-replay - run the model again over a CSV that was already recorded.
 *
 * It feeds the raw metric values of every row to the SAME functions the
 * daemon uses (baseline.c), so other weights, k or alpha can be tried on
 * one recording without repeating the experiment:
 *
 *   rows with phase "calibrate"   baseline_calibrate   (same halves)
 *   rows with phase "monitor"     baseline_judge
 *
 * Output: one CSV row per input row with both indexes, the threshold and
 * the alert of the selected method.
 */
#define _POSIX_C_SOURCE 200809L
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "baseline.h"
#include "collect.h"
#include "util.h"

#define LINE_LEN   8192
#define MAX_FIELDS 128

static void usage(const char *prog)
{
    fprintf(stderr,
        "Usage: %s [options] input.csv [output.csv]\n"
        MODEL_USAGE
        "Without output.csv the result goes to standard output.\n", prog);
}

/* Where each needed column is in the input. Found by header name, so
 * CSV files of older versions (other column order) also work. */
static int col_time = -1, col_phase = -1, col_metric[M_COUNT];

static bool read_header(FILE *in)
{
    char line[LINE_LEN], *f[MAX_FIELDS];
    if (!fgets(line, sizeof line, in))
        return false;
    int n = csv_split(line, f, MAX_FIELDS);

    for (int m = 0; m < M_COUNT; m++)
        col_metric[m] = -1;
    for (int i = 0; i < n; i++) {
        int m = metric_from_name(f[i]);
        if (m >= 0)
            col_metric[m] = i;
        else if (strcmp(f[i], "time") == 0)
            col_time = i;
        else if (strcmp(f[i], "phase") == 0)
            col_phase = i;
    }
    return col_time >= 0 && col_phase >= 0;
}

/* Raw metric values of one row. Missing column or empty field = invalid. */
static void row_sample(char **f, int n, struct sample *s)
{
    for (int m = 0; m < M_COUNT; m++) {
        int c = col_metric[m];
        s->valid[m] = c >= 0 && c < n && f[c][0] != '\0';
        s->value[m] = s->valid[m] ? atof(f[c]) : 0.0;
    }
}

/* Read the next data row. False at the end of the file. */
static bool next_row(FILE *in, char *line, char **f, int *n)
{
    while (fgets(line, LINE_LEN, in)) {
        *n = csv_split(line, f, MAX_FIELDS);
        if (*n > col_phase && *n > col_time)
            return true;             /* skip broken rows */
    }
    return false;
}

static bool is_calibration(char **f)
{
    return strcmp(f[col_phase], "calibrate") == 0;
}

/* How many calibration rows the file has, to split them in two halves
 * exactly like the daemon did. Leaves the file after the header. */
static long count_calibration(FILE *in)
{
    char line[LINE_LEN], *f[MAX_FIELDS];
    int n;
    long count = 0;
    while (next_row(in, line, f, &n))
        count += is_calibration(f);
    rewind(in);
    return fgets(line, sizeof line, in) ? count : 0;   /* skip header */
}

/* The model over every row. */
static void replay(FILE *in, FILE *out, const struct model *cfg,
                   long calibration)
{
    char line[LINE_LEN], *f[MAX_FIELDS];
    int n;
    long seen = 0;
    struct baseline base;
    baseline_init(&base, cfg);

    fprintf(out, "time,phase,index_max,cause_max,index_w,cause_w,threshold,"
                 "index,cause,alert\n");
    while (next_row(in, line, f, &n)) {
        struct sample s;
        row_sample(f, n, &s);

        if (is_calibration(f)) {
            baseline_calibrate(&base, &s, seen++, calibration);
            fprintf(out, "%s,calibrate,,,,,,,,\n", f[col_time]);
        } else if (base.ready) {
            struct verdict v;
            baseline_judge(&base, &s, &v);
            fprintf(out, "%s,monitor,%.3f,%s,%.3f,%s,%.3f,%.3f,%s,%d\n",
                    f[col_time], v.index_max,
                    metric_name_or_empty(v.cause_max), v.index_w,
                    metric_name_or_empty(v.cause_w), v.threshold, v.index,
                    metric_name_or_empty(v.cause), v.alert);
        }
    }

    fprintf(stderr, "vigia-replay: %ld calibration rows; mu_I=%.3f "
            "sigma_I=%.3f; method %s, threshold %.3f\n", calibration,
            base.index_mean, base.index_sigma, method_name(cfg->method),
            baseline_threshold(&base));
}

int main(int argc, char **argv)
{
    struct model cfg;
    model_defaults(&cfg);

    int c;
    while ((c = getopt(argc, argv, "h" MODEL_OPTIONS)) != -1) {
        if (c == 'h' || c == '?') {
            usage(argv[0]);
            return c == 'h' ? EXIT_SUCCESS : EXIT_FAILURE;
        }
        if (!model_option(&cfg, c, optarg)) {
            fprintf(stderr, "vigia-replay: invalid value for -%c: %s\n", c,
                    optarg);
            return EXIT_FAILURE;
        }
    }
    int files = argc - optind;
    if (files < 1 || files > 2) {
        usage(argv[0]);
        return EXIT_FAILURE;
    }

    const char *in_path = argv[optind];
    FILE *in = fopen(in_path, "r");
    if (!in) {
        perror(in_path);
        return EXIT_FAILURE;
    }
    FILE *out = files == 2 ? fopen(argv[optind + 1], "w") : stdout;
    if (!out) {
        perror(argv[optind + 1]);
        return EXIT_FAILURE;
    }
    if (!read_header(in)) {
        fprintf(stderr, "vigia-replay: %s has no time/phase columns\n",
                in_path);
        return EXIT_FAILURE;
    }
    long calibration = count_calibration(in);
    if (calibration < 4) {
        fprintf(stderr, "vigia-replay: need at least 4 calibration rows\n");
        return EXIT_FAILURE;
    }

    replay(in, out, &cfg, calibration);
    fclose(in);
    if (out != stdout)
        fclose(out);
    return EXIT_SUCCESS;
}
