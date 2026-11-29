/* system.c - what vigia asks of the operating system: create folders,
 * run a program, show a desktop notification. */
#define _POSIX_C_SOURCE 200809L
#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

#include "cli.h"

/* Create a folder and its parents, like "mkdir -p" (mode 0700). */
bool make_dirs(const char *path)
{
    char tmp[PATH_LEN];
    snprintf(tmp, sizeof tmp, "%s", path);

    /* Cut the path at every '/' and create each piece in turn. */
    for (char *p = tmp + 1; *p; p++) {
        if (*p == '/') {
            *p = '\0';
            if (mkdir(tmp, 0700) != 0 && errno != EEXIST)
                return false;
            *p = '/';
        }
    }
    return mkdir(tmp, 0700) == 0 || errno == EEXIST;
}

/* Run a program with fixed arguments (no shell, so nothing in them can
 * be interpreted as a command) and wait for it. With `out`, its standard
 * output is captured there. Returns its exit status, -1 on failure.
 *
 *   fork()   makes a copy of this process: the "child"
 *   execvp() the child becomes the other program
 *   pipe()   a one-way channel: the child writes, we read
 */
int run(char *const argv[], char *out, size_t size)
{
    int fd[2] = { -1, -1 };          /* fd[0] read end, fd[1] write end */
    if (out && pipe(fd) != 0)
        return -1;

    pid_t pid = fork();
    if (pid == 0) {                  /* in the child */
        if (out) {
            dup2(fd[1], STDOUT_FILENO);      /* its output -> the pipe */
            close(fd[0]);
            close(fd[1]);
        }
        execvp(argv[0], argv);
        _exit(127);                  /* only reached if exec failed */
    }

    if (out) {
        close(fd[1]);
        size_t used = 0;
        ssize_t n = 0;
        while (pid > 0 && used < size - 1 &&
               (n = read(fd[0], out + used, size - 1 - used)) > 0)
            used += (size_t)n;
        out[used] = '\0';
        close(fd[0]);
    }

    int status;
    if (pid < 0 || waitpid(pid, &status, 0) < 0 || !WIFEXITED(status))
        return -1;
    return WEXITSTATUS(status);
}

/* Desktop notification through notify-send, or printed with --print. */
bool send_notification(const char *urgency, const char *title,
                       const char *body, bool print_only)
{
    if (print_only) {
        printf("[%s] %s\n%s\n", urgency, title, body);
        return true;
    }
    char *argv[] = { "notify-send", "-a", "Vigia", "-u", (char *)urgency,
                     (char *)title, (char *)body, NULL };
    return run(argv, NULL, 0) == 0;
}
