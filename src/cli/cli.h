/* cli.h - what the files of the "vigia" tool share.
 *
 *   main.c     folders, the list of commands, main()
 *   ui.c       terminal output: colours, bars, dates
 *   system.c   create folders, run programs, desktop notifications
 *   keys.c     vigia init, the password, the key files
 *   history.c  decrypt the history, vigia export
 *   report.c   vigia report
 *   top.c      vigia top: live table, like nvidia-smi
 *   events.c   what changed on the system (pacman log)
 *   notify.c   vigia status, vigia notify
 *   boot.c     vigia boot
 */
#ifndef VIGIA_CLI_H
#define VIGIA_CLI_H

#include <stdbool.h>
#include <stddef.h>

#define PATH_LEN 512
#define STALE_SECONDS 600   /* status older than this = daemon not running */

struct status;

/* ---- main.c: folders ------------------------------------------------ */
extern char key_dir[];     /* public.key, secret.key (-C)                */
extern char state_dir[];   /* written by the daemon (-D)                 */
extern char user_dir[];    /* our own small files: notified, boots.csv   */

/* path = <folder>/<file> */
void key_path(char *out, const char *file);
void state_path(char *out, const char *file);
void user_path(char *out, const char *file);

/* ---- ui.c: terminal output ------------------------------------------ */
/* Colour codes; empty strings when the output is not a terminal. */
extern const char *RESET, *BOLD, *DIM, *RED, *GREEN, *YELLOW, *CYAN;
void init_colors(void);
const char *color_of_index(double index, double threshold);
const char *color_of_z(double z);
void section(const char *title);                 /* title + line        */
void bar(double fraction, int width, const char *color);   /* ███░░░    */
void gauge(double z);                            /* ·····│··●··         */
void format_time(double unix_time, char *buf, size_t size);
void format_duration(double seconds, char *buf, size_t size);

/* ---- system.c: the operating system --------------------------------- */
bool make_dirs(const char *path);                /* like mkdir -p       */
int  run(char *const argv[], char *out, size_t size);   /* exit status */
bool send_notification(const char *urgency, const char *title,
                       const char *body, bool print_only);

/* ---- keys.c ----------------------------------------------------------- */
/* Load both keys; asks for the password to unlock the secret one. */
bool load_keys(unsigned char *pk, unsigned char *sk);
int  cmd_init(int argc, char **argv);

/* ---- history.c -------------------------------------------------------- */
/* Called once per decrypted record: its type letter and its text. */
typedef void (*record_fn)(char type, char *text, void *ctx);
/* Decrypt every record (old file first) and hand it to fn. Returns the
 * number of records, or -1 on error (message already printed). */
long read_history(record_fn fn, void *ctx);
int  cmd_export(int argc, char **argv);

/* ---- events.c -------------------------------------------------------- */
/* Called for every package installed, upgraded or removed. */
typedef void (*package_fn)(double time, const char *action,
                           const char *name, void *ctx);
void for_each_package_change(double from, double to, package_fn fn,
                             void *ctx);

/* ---- notify.c / boot.c: also used by other commands ------------------ */
/* The daemon's status file. False if there is none yet. */
bool daemon_status(struct status *s);
/* Mean and standard deviation of the recorded boot times, leaving out
 * `skip_id` (NULL: none). Returns how many boots. */
int  boot_stats(const char *skip_id, double *mean, double *sd);

/* ---- the commands ------------------------------------------------------ */
int  cmd_report(void);
int  cmd_top(int argc, char **argv);
int  cmd_status(void);
int  cmd_notify(int argc, char **argv);
int  cmd_boot(int argc, char **argv);
void print_boot_history(void);                   /* part of the report  */

#endif
