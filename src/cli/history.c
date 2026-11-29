/* history.c - decrypt the history written by the daemon, and "vigia export".
 *
 * history.vgl = "VIGIA1\n" + record + record + ...
 * record      = [2 bytes: size][crypto_box_seal(letter + text)]
 */
#define _POSIX_C_SOURCE 200809L
#include <sodium.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "cli.h"
#include "record.h"

/* Decrypt every record of one file and hand it to `fn`.
 * Returns the number of records, or -1 if the file cannot be used. */
static long read_history_file(const char *path, const unsigned char *pk,
                              const unsigned char *sk, record_fn fn,
                              void *ctx)
{
    FILE *f = fopen(path, "rb");
    if (!f)
        return -1;

    char magic[sizeof HISTORY_MAGIC - 1];
    if (fread(magic, 1, sizeof magic, f) != sizeof magic ||
        memcmp(magic, HISTORY_MAGIC, sizeof magic) != 0) {
        fprintf(stderr, "vigia: %s is not a Vigia history\n", path);
        fclose(f);
        return -1;
    }

    long count = 0;
    unsigned char size[2];
    unsigned char sealed[RECORD_MAX + crypto_box_SEALBYTES];
    unsigned char plain[RECORD_MAX + 1];

    while (fread(size, 1, 2, f) == 2) {
        size_t total = (size_t)size[0] | ((size_t)size[1] << 8);
        if (total <= crypto_box_SEALBYTES || total > sizeof sealed)
            break;                           /* damaged */
        if (fread(sealed, 1, total, f) != total)
            break;                           /* record still being written */
        if (crypto_box_seal_open(plain, sealed, total, pk, sk) != 0) {
            fprintf(stderr, "vigia: a record could not be decrypted "
                    "(written with another key?)\n");
            break;
        }
        plain[total - crypto_box_SEALBYTES] = '\0';
        fn((char)plain[0], (char *)plain + 1, ctx);   /* letter, text */
        count++;
    }
    fclose(f);
    sodium_memzero(plain, sizeof plain);
    return count;
}

long read_history(record_fn fn, void *ctx)
{
    char path[PATH_LEN];
    state_path(path, HISTORY_FILE);
    if (access(path, R_OK) != 0) {
        fprintf(stderr, "vigia: cannot read %s (is vigiad running with "
                "-d %s?)\n", path, state_dir);
        return -1;
    }

    unsigned char pk[crypto_box_PUBLICKEYBYTES];
    unsigned char sk[crypto_box_SECRETKEYBYTES];
    if (!load_keys(pk, sk))
        return -1;

    /* The rotated (older) file first, so records come in time order. */
    long total = 0, n;
    state_path(path, HISTORY_OLD_FILE);
    if (access(path, R_OK) == 0 &&
        (n = read_history_file(path, pk, sk, fn, ctx)) > 0)
        total += n;
    state_path(path, HISTORY_FILE);
    n = read_history_file(path, pk, sk, fn, ctx);
    sodium_memzero(sk, sizeof sk);
    return n < 0 ? -1 : total + n;
}

/* ------------------------------------------------------------------ */
/* export                                                              */
/* ------------------------------------------------------------------ */

struct export {
    FILE *out;
    char  baseline[RECORD_MAX];    /* current baseline columns */
    long  rows;
};

static int count_commas(const char *text)
{
    int n = 0;
    for (; *text; text++)
        n += *text == ',';
    return n;
}

/* Called for every record. A baseline record changes the columns that
 * are added to the following sample rows. */
static void export_record(char type, char *text, void *ctx)
{
    struct export *e = ctx;

    if (type == REC_BASELINE) {
        /* Older versions did not write mu_index,sigma_index. */
        bool old = count_commas(text) < BASELINE_COLS - 1;
        snprintf(e->baseline, sizeof e->baseline, "%s%s", text,
                 old ? ",," : "");
    } else if (type == REC_SAMPLE) {
        /* Rows of older versions lack the last columns: pad them. */
        fprintf(e->out, "%s", text);
        for (int c = count_commas(text); c < COL_COUNT - 1; c++)
            fputc(',', e->out);
        fprintf(e->out, ",%s\n", e->baseline);
        e->rows++;
    }
}

int cmd_export(int argc, char **argv)
{
    static struct export e;
    e.out = stdout;

    /* Until a baseline record arrives, its columns are empty. */
    memset(e.baseline, ',', BASELINE_COLS - 1);

    if (argc > 1 && !(e.out = fopen(argv[1], "w"))) {
        perror(argv[1]);
        return EXIT_FAILURE;
    }
    record_header(e.out);
    long n = read_history(export_record, &e);
    if (e.out != stdout)
        fclose(e.out);
    if (n < 0)
        return EXIT_FAILURE;
    fprintf(stderr, "vigia: %ld samples exported\n", e.rows);
    return EXIT_SUCCESS;
}
