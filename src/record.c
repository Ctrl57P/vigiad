/* record.c - formats shared by vigiad and vigia. */
#define _POSIX_C_SOURCE 200809L    /* strtok_r */
#include "record.h"

#include <sodium.h>
#include <stdlib.h>
#include <string.h>

void record_header(FILE *out)
{
    fprintf(out, "time,phase");
    for (int m = 0; m < M_COUNT; m++)
        fprintf(out, ",%s", metric_name(m));
    fprintf(out, ",index,cause,alert,improved,reason,process,amount,programs"
                 ",index_max,cause_max,index_w,cause_w,threshold");
    for (int m = 0; m < M_COUNT; m++)
        fprintf(out, ",mu_%s,sigma_%s", metric_name(m), metric_name(m));
    fprintf(out, ",mu_index,sigma_index\n");
}

int programs_parse(char *field, bool *memory, struct culprit *list, int max)
{
    char *save = NULL;                       /* strtok_r keeps its place here */
    char *kind = strtok_r(field, ";", &save);
    *memory = kind && strcmp(kind, "mem") == 0;

    int n = 0;
    for (char *item; n < max && (item = strtok_r(NULL, ";", &save));) {
        char *eq = strchr(item, '=');        /* "name=amount" */
        if (!eq)
            continue;
        *eq = '\0';
        snprintf(list[n].name, sizeof list[n].name, "%.15s", item);
        list[n].excess = atof(eq + 1);
        n++;
    }
    return n;
}

void status_write(FILE *f, const struct status *s)
{
    fprintf(f, "time=%lld\n", s->time);
    fprintf(f, "state=%s\n", s->state);
    fprintf(f, "method=%s\n", s->method);
    fprintf(f, "index=%.2f\n", s->index);
    fprintf(f, "threshold=%.2f\n", s->threshold);
    fprintf(f, "cause=%s\n", s->cause);
    fprintf(f, "gain=%.2f\n", s->gain);
    fprintf(f, "best=%s\n", s->best);
    fprintf(f, "since=%lld\n", s->since);
    fprintf(f, "samples=%lld\n", s->samples);
    fprintf(f, "alert_samples=%lld\n", s->alert_samples);
    fprintf(f, "alerts=%lld\n", s->alerts);
    fprintf(f, "index_sum=%.3f\n", s->index_sum);
}

/* Copy the text after "key=" into `out` if the line starts with it. */
static bool text_value(const char *line, const char *key, char *out,
                       size_t size)
{
    size_t len = strlen(key);
    if (strncmp(line, key, len) != 0)
        return false;
    snprintf(out, size, "%s", line + len);
    return true;
}

bool status_read(const char *path, struct status *s)
{
    memset(s, 0, sizeof *s);
    FILE *f = fopen(path, "r");
    if (!f)
        return false;

    char line[128];
    while (fgets(line, sizeof line, f)) {
        line[strcspn(line, "\n")] = '\0';
        /* Each line matches exactly one of these; the rest is ignored. */
        if (sscanf(line, "time=%lld", &s->time) == 1 ||
            sscanf(line, "since=%lld", &s->since) == 1 ||
            sscanf(line, "samples=%lld", &s->samples) == 1 ||
            sscanf(line, "alert_samples=%lld", &s->alert_samples) == 1 ||
            sscanf(line, "alerts=%lld", &s->alerts) == 1 ||
            sscanf(line, "index=%lf", &s->index) == 1 ||
            sscanf(line, "threshold=%lf", &s->threshold) == 1 ||
            sscanf(line, "gain=%lf", &s->gain) == 1 ||
            sscanf(line, "index_sum=%lf", &s->index_sum) == 1 ||
            text_value(line, "state=", s->state, sizeof s->state) ||
            text_value(line, "method=", s->method, sizeof s->method) ||
            text_value(line, "cause=", s->cause, sizeof s->cause) ||
            text_value(line, "best=", s->best, sizeof s->best))
            continue;
    }
    fclose(f);
    return true;
}

bool public_key_read(const char *path, unsigned char *key)
{
    char hex[crypto_box_PUBLICKEYBYTES * 2 + 1];
    FILE *f = fopen(path, "r");
    if (!f)
        return false;
    size_t n = fread(hex, 1, sizeof hex - 1, f);
    fclose(f);
    hex[n] = '\0';
    return n == sizeof hex - 1 &&
           sodium_hex2bin(key, crypto_box_PUBLICKEYBYTES, hex, n, NULL, NULL,
                          NULL) == 0;
}
