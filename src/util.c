/* util.c - small helpers shared by every program of Vigia. */
#include "util.h"

#include <errno.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

bool text_to_number(const char *text, double min, double max, double *out)
{
    char *end;                       /* where strtod stopped reading */
    errno = 0;
    double value = strtod(text, &end);

    /* Wrong when: too big (errno), nothing read (end == text), something
     * left after the number ("0.3x"), or out of range. Written as !(...)
     * so that "nan", which fails every comparison, is rejected too. */
    if (errno != 0 || end == text || *end != '\0' ||
        !(value >= min && value <= max))
        return false;
    *out = value;
    return true;
}

double parse_number(const char *text, double min, double max,
                    const char *what, const char *who)
{
    double value;
    if (!text_to_number(text, min, max, &value)) {
        fprintf(stderr, "%s: invalid %s: %s\n", who, what, text);
        exit(EXIT_FAILURE);
    }
    return value;
}

long parse_whole(const char *text, long min, long max,
                 const char *what, const char *who)
{
    double value = parse_number(text, (double)min, (double)max, what, who);

    /* (long) cuts the decimals: if that changes the number, it had some. */
    if (value != (double)(long)value) {
        fprintf(stderr, "%s: %s must be a whole number: %s\n", who, what,
                text);
        exit(EXIT_FAILURE);
    }
    return (long)value;
}

int csv_split(char *line, char **field, int max)
{
    int count = 0;
    line[strcspn(line, "\r\n")] = '\0';      /* drop the end of line     */
    field[count++] = line;                   /* field 0 starts at line[0] */

    for (char *p = line; *p != '\0' && count < max; p++) {
        if (*p == ',') {
            *p = '\0';                       /* previous field ends here */
            field[count++] = p + 1;          /* next one starts after it */
        }
    }
    return count;
}

double at_least(double value, double floor)
{
    return value > floor ? value : floor;
}

void join_path(char *out, size_t size, const char *dir, const char *file)
{
    snprintf(out, size, "%s/%s", dir, file);
}

void append(char *buf, size_t size, const char *fmt, ...)
{
    size_t used = strlen(buf);
    if (used >= size)
        return;                      /* already full */

    va_list args;                    /* the "..." arguments */
    va_start(args, fmt);
    vsnprintf(buf + used, size - used, fmt, args);
    va_end(args);
}
