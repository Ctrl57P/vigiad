/* util.h - small helpers shared by every program of Vigia.
 *
 * Each one used to be copied in two to four files. Now there is one copy.
 */
#ifndef VIGIA_UTIL_H
#define VIGIA_UTIL_H

#include <stdbool.h>
#include <stddef.h>

/* Text -> number. False if the text is not a number or the number is
 * outside [min, max]. Never exits: for checks that print their own error. */
bool text_to_number(const char *text, double min, double max, double *out);

/* Same as text_to_number, but exits the program with
 *   "<who>: invalid <what>: <text>"
 * Used for command-line options, where a wrong value ends the program. */
double parse_number(const char *text, double min, double max,
                    const char *what, const char *who);

/* Same as parse_number, and the number must be whole (no decimals). */
long parse_whole(const char *text, long min, long max,
                 const char *what, const char *who);

/* Split a CSV line at its commas, in place: every comma becomes the end
 * of a text and field[i] points to where each field starts. Nothing is
 * copied. The end of line ("\n") is removed. Returns how many fields. */
int csv_split(char *line, char **field, int max);

/* The value, but never below `floor`. */
double at_least(double value, double floor);

/* out = "dir/file". */
void join_path(char *out, size_t size, const char *dir, const char *file);

/* Add formatted text to the end of buf, never past `size` bytes. */
__attribute__((format(printf, 3, 4)))
void append(char *buf, size_t size, const char *fmt, ...);

#endif
