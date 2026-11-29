/* storage.c - encrypted history and plain state files of the daemon.
 *
 * All cryptography is libsodium. crypto_box_seal encrypts for a public
 * key with a throwaway sender key: whoever holds only the public key (the
 * daemon) cannot decrypt what it wrote a moment ago.
 */
#define _POSIX_C_SOURCE 200809L
#include "storage.h"

#include <sodium.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>

#include "procs.h"
#include "util.h"

#define PATH_LEN 512

static unsigned char public_key[crypto_box_PUBLICKEYBYTES];
static char          dir[PATH_LEN - 32];   /* the state directory */
static FILE         *history;

/* Full path of a file of the state directory. */
static void path_of(char *out, const char *file)
{
    join_path(out, PATH_LEN, dir, file);
}

/* ------------------------------------------------------------------ */
/* Encrypted history                                                   */
/* ------------------------------------------------------------------ */

bool storage_open(const char *state_dir, const char *pubkey_path)
{
    if (sodium_init() < 0) {
        fprintf(stderr, "vigiad: cannot start libsodium\n");
        return false;
    }
    if (!public_key_read(pubkey_path, public_key)) {
        fprintf(stderr, "vigiad: cannot read public key %s "
                "(create it with: vigia init)\n", pubkey_path);
        return false;
    }
    snprintf(dir, sizeof dir, "%s", state_dir);

    /* Keep the history bounded: one current file and one old file. */
    char path[PATH_LEN], old[PATH_LEN];
    struct stat st;
    path_of(path, HISTORY_FILE);
    path_of(old, HISTORY_OLD_FILE);
    if (stat(path, &st) == 0 && st.st_size > HISTORY_MAX_BYTES &&
        rename(path, old) != 0)
        perror("vigiad: rotate history");

    history = fopen(path, "ab");
    if (!history) {
        perror(path);
        return false;
    }
    /* Readable by the user, who decrypts it with the secret key. */
    if (fchmod(fileno(history), 0644) != 0)
        perror("vigiad: chmod history");
    if (fseek(history, 0, SEEK_END) == 0 && ftell(history) == 0)  /* new */
        fputs(HISTORY_MAGIC, history);
    return true;
}

void storage_close(void)
{
    if (history)
        fclose(history);
    history = NULL;
}

bool storage_append(char type, const char *text)
{
    unsigned char plain[RECORD_MAX];
    unsigned char sealed[RECORD_MAX + crypto_box_SEALBYTES];

    size_t len = strlen(text) + 1;           /* + the type letter */
    if (!history || len > sizeof plain)
        return false;
    plain[0] = (unsigned char)type;
    memcpy(plain + 1, text, len - 1);

    if (crypto_box_seal(sealed, plain, len, public_key) != 0)
        return false;
    sodium_memzero(plain, sizeof plain);     /* do not leave it in memory */

    /* [2 bytes: size, little endian][sealed record] */
    size_t total = len + crypto_box_SEALBYTES;
    unsigned char size[2] = { (unsigned char)(total & 0xff),
                              (unsigned char)(total >> 8) };
    return fwrite(size, 1, 2, history) == 2 &&
           fwrite(sealed, 1, total, history) == total &&
           fflush(history) == 0;
}

/* ------------------------------------------------------------------ */
/* Plain state files                                                   */
/* ------------------------------------------------------------------ */

/* Small files are written atomically: first "file.tmp", then rename it.
 * If the computer stops halfway, the old complete file is still there. */
static FILE *begin_write(const char *file, char *tmp, mode_t mode)
{
    char path[PATH_LEN];
    path_of(path, file);
    snprintf(tmp, PATH_LEN + 8, "%s.tmp", path);
    FILE *f = fopen(tmp, "w");
    if (f && fchmod(fileno(f), mode) != 0)
        perror("vigiad: chmod");
    return f;
}

static bool end_write(FILE *f, const char *file, const char *tmp)
{
    char path[PATH_LEN];
    path_of(path, file);
    bool ok = fflush(f) == 0;
    fclose(f);
    return ok && rename(tmp, path) == 0;
}

static FILE *open_state(const char *file)
{
    char path[PATH_LEN];
    path_of(path, file);
    return fopen(path, "r");
}

/* baseline.state: one line "name count mean sigma" per metric, then
 * "index count mu_I sigma_I". */
bool baseline_save(const struct baseline *b)
{
    char tmp[PATH_LEN + 8];
    FILE *f = begin_write(BASELINE_FILE, tmp, 0600);
    if (!f)
        return false;
    for (int m = 0; m < M_COUNT; m++)
        fprintf(f, "%s %ld %.9g %.9g\n", metric_name(m), b->count[m],
                b->mean[m], b->sigma[m]);
    fprintf(f, "index %ld %.9g %.9g\n", b->index_count, b->index_mean,
            b->index_sigma);
    return end_write(f, BASELINE_FILE, tmp);
}

bool baseline_load(struct baseline *b)
{
    FILE *f = open_state(BASELINE_FILE);
    if (!f)
        return false;

    char name[32];
    long count;
    double mean, sigma;
    int metrics = 0;
    bool index = false;
    while (fscanf(f, "%31s %ld %lf %lf", name, &count, &mean, &sigma) == 4) {
        int m = metric_from_name(name);
        if (m >= 0 && count >= 0 && sigma > 0.0) {
            b->count[m] = count;
            b->mean[m]  = mean;
            b->sigma[m] = sigma;
            metrics++;
        } else if (strcmp(name, "index") == 0 && sigma > 0.0) {
            b->index_count = count;
            b->index_mean  = mean;
            b->index_sigma = sigma;
            index = true;
        }
    }
    fclose(f);

    /* Older versions wrote no index line: calibrate again. */
    if (metrics != M_COUNT || !index)
        return false;
    b->metrics_ready = true;
    b->ready = true;
    return true;
}

bool programs_save(void)
{
    char tmp[PATH_LEN + 8];
    FILE *f = begin_write(PROGRAMS_FILE, tmp, 0600);
    if (!f)
        return false;
    procs_save(f);
    return end_write(f, PROGRAMS_FILE, tmp);
}

bool programs_load(void)
{
    FILE *f = open_state(PROGRAMS_FILE);
    if (!f)
        return false;
    bool ok = procs_load(f);
    fclose(f);
    return ok;
}

/* The status file is world-readable (0644): the user's notifier reads it
 * without a password. It holds no program names. */
bool status_save(const struct status *s)
{
    char tmp[PATH_LEN + 8];
    FILE *f = begin_write(STATUS_FILE, tmp, 0644);
    if (!f)
        return false;
    status_write(f, s);
    return end_write(f, STATUS_FILE, tmp);
}

bool status_load(struct status *s)
{
    char path[PATH_LEN];
    path_of(path, STATUS_FILE);
    return status_read(path, s);
}
