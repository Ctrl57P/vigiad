/* ui.c - terminal output of vigia: colours, bars, gauges, dates. */
#define _POSIX_C_SOURCE 200809L
#include <stdio.h>
#include <stdlib.h>
#include <time.h>
#include <unistd.h>

#include "baseline.h"
#include "cli.h"

/* ANSI colour codes. They stay empty strings when the output is not a
 * terminal (a file, a pipe) or the user set NO_COLOR, so files get plain
 * text. */
const char *RESET = "", *BOLD = "", *DIM = "", *RED = "", *GREEN = "",
           *YELLOW = "", *CYAN = "";

void init_colors(void)
{
    if (!isatty(STDOUT_FILENO) || getenv("NO_COLOR"))
        return;
    RESET  = "\033[0m";
    BOLD   = "\033[1m";
    DIM    = "\033[2m";
    RED    = "\033[31m";
    GREEN  = "\033[32m";
    YELLOW = "\033[33m";
    CYAN   = "\033[36m";
}

/* Green below the threshold, yellow over it, red over twice it. */
const char *color_of_index(double index, double threshold)
{
    if (index >= 2.0 * threshold)
        return RED;
    if (index >= threshold)
        return YELLOW;
    return GREEN;
}

/* Same for one metric in sigmas; cyan when well below normal (better). */
const char *color_of_z(double z)
{
    if (z <= -ALERT_THRESHOLD)
        return CYAN;
    return color_of_index(z, ALERT_THRESHOLD);
}

void section(const char *title)
{
    printf("\n  %s%s%s\n  %s", BOLD, title, RESET, DIM);
    for (int i = 0; i < 66; i++)
        printf("─");
    printf("%s\n", RESET);
}

/* Horizontal bar: `fraction` (0..1) of `width` cells filled. */
void bar(double fraction, int width, const char *color)
{
    int filled = (int)(fraction * width + 0.5);
    if (filled > width)
        filled = width;
    if (filled == 0 && fraction > 0.0)
        filled = 1;                  /* something, however small, shows */

    printf("%s", color);
    for (int i = 0; i < filled; i++)
        printf("█");
    printf("%s%s", RESET, DIM);
    for (int i = filled; i < width; i++)
        printf("░");
    printf("%s", RESET);
}

/* Gauge of a deviation: the centre is "normal", each cell one sigma,
 * the dot is where the metric is now.   ·····│··●··   */
void gauge(double z)
{
    int pos = (int)(z >= 0 ? z + 0.5 : z - 0.5);     /* round */
    if (pos > 5)
        pos = 5;
    if (pos < -5)
        pos = -5;
    for (int i = -5; i <= 5; i++) {
        if (i == pos)
            printf("%s●%s", color_of_z(z), RESET);
        else
            printf("%s%s%s", DIM, i == 0 ? "│" : "·", RESET);
    }
}

void format_time(double unix_time, char *buf, size_t size)
{
    time_t t = (time_t)unix_time;
    struct tm tm;
    localtime_r(&t, &tm);
    strftime(buf, size, "%Y-%m-%d %H:%M:%S", &tm);
}

/* 45 s, 12 min, 3.5 h, 2.1 days. */
void format_duration(double seconds, char *buf, size_t size)
{
    long s = (long)(seconds + 0.5);
    if (s < 120)
        snprintf(buf, size, "%ld s", s);
    else if (s < 7200)
        snprintf(buf, size, "%ld min", s / 60);
    else if (s < 172800)
        snprintf(buf, size, "%.1f h", (double)s / 3600.0);
    else
        snprintf(buf, size, "%.1f days", (double)s / 86400.0);
}
