/* record.h - every format shared by the daemon (writer) and the CLI
 * (reader): file names, CSV columns, the status file and the public key.
 * If a format changes, it changes here and both sides follow. */
#ifndef VIGIA_RECORD_H
#define VIGIA_RECORD_H

#include <stdbool.h>
#include <stdio.h>
#include "collect.h"
#include "procs.h"

/* ---- Files ---------------------------------------------------------- */

#define DEFAULT_STATE_DIR "/var/lib/vigiad"
#define DEFAULT_PUBKEY    "/etc/vigiad/public.key"
#define STATUS_FILE       "status"          /* plain, aggregates only */
#define BASELINE_FILE     "baseline.state"  /* plain, mode 0600       */
#define PROGRAMS_FILE     "programs.state"  /* plain, mode 0600       */

/* ---- Encrypted history ---------------------------------------------
 * A magic line, then one record after another. Each record is a 2-byte
 * length (little endian) followed by that many bytes produced by
 * crypto_box_seal. The decrypted text starts with one letter that says
 * what the record is. */
#define HISTORY_MAGIC     "VIGIA1\n"
#define HISTORY_FILE      "history.vgl"
#define HISTORY_OLD_FILE  "history.vgl.1"
#define HISTORY_MAX_BYTES (64L * 1024 * 1024)   /* then it is rotated */
#define RECORD_MAX        1024                  /* plain text, bytes  */
#define REC_SAMPLE        'S'    /* one CSV row (without baseline columns) */
#define REC_BASELINE      'B'    /* the baseline columns                   */

/* ---- CSV ------------------------------------------------------------
 * Columns of a sample row. The baseline columns come after these:
 * mu_x,sigma_x for every metric, then mu_index,sigma_index. Rows written
 * by older versions end earlier: at COL_PROGRAMS or at COL_INDEX_MAX. */
enum {
    COL_TIME = 0,
    COL_PHASE,
    COL_METRIC,                          /* first of M_COUNT metrics */
    COL_INDEX = COL_METRIC + M_COUNT,    /* index of the method in use */
    COL_CAUSE,
    COL_ALERT,
    COL_IMPROVED,
    COL_REASON,
    COL_PROCESS,
    COL_AMOUNT,
    COL_PROGRAMS,   /* "cpu;name=amount;..." or "mem;name=amount;..." */
    COL_INDEX_MAX,  /* D of the "max" method      */
    COL_CAUSE_MAX,
    COL_INDEX_W,    /* I of the "weights" method  */
    COL_CAUSE_W,
    COL_THRESHOLD,  /* threshold of the method in use */
    COL_COUNT
};

/* Number of baseline columns: mu,sigma per metric + mu_index,sigma_index. */
#define BASELINE_COLS (2 * M_COUNT + 2)

/* Write the CSV header line. */
void record_header(FILE *out);

/* Read the "programs" column ("cpu;name=amount;name=amount" or
 * "mem;..."). Changes `field` in place. Fills up to `max` programs and
 * says whether the amounts are memory (MB) or CPU (% of one core). */
int programs_parse(char *field, bool *memory, struct culprit *list, int max);

/* ---- Status file ----------------------------------------------------
 * "key=value" lines. Written by the daemon after every sample, read by
 * the daemon when it starts (to keep its totals) and by "vigia status"
 * and "vigia notify". Only aggregates: no program names. */
struct status {
    long long time;             /* unix time of the last sample          */
    char      state[16];        /* calibrating, normal, alert or better  */
    char      method[16];       /* max or weights ("" from old daemons)  */
    double    index, threshold, gain;
    char      cause[32];        /* label of the worst metric             */
    char      best[32];         /* label of the most improved metric     */

    /* Totals since the daemon was first started. */
    long long since;            /* unix time of the first start          */
    long long samples;          /* monitoring samples                    */
    long long alert_samples;    /* samples with the alert raised         */
    long long alerts;           /* times the alert was raised            */
    double    index_sum;        /* to compute the mean index             */
};

void status_write(FILE *f, const struct status *s);
bool status_read(const char *path, struct status *s);   /* false: missing */

/* ---- Public key -----------------------------------------------------
 * One line of hexadecimal text. Written by "vigia init", read by both. */
bool public_key_read(const char *path, unsigned char *key);

#endif
