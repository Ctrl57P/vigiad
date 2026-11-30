/* vigia - user tool for the Vigia daemon.
 *
 *   vigia init              create the key pair, protected by a password
 *   vigia report            decrypt the history and explain what happened
 *   vigia export [file]     decrypt the history to CSV (for graphs)
 *   vigia top [-l seconds]  live table, like nvidia-smi
 *   vigia status            current state (no password needed)
 *   vigia notify            desktop notification when the state changes
 *   vigia notify --summary  desktop notification with the period summary
 *   vigia boot              record this boot's duration and compare it
 *
 * The daemon encrypts with the public key and can never read the history.
 * The secret key lives here, encrypted with a password only the user knows.
 */
#define _POSIX_C_SOURCE 200809L
#include <sodium.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "cli.h"
#include "record.h"
#include "util.h"

char key_dir[PATH_LEN - 64];
char state_dir[PATH_LEN - 64];
char user_dir[PATH_LEN - 64];

void key_path(char *out, const char *file)
{
    join_path(out, PATH_LEN, key_dir, file);
}

void state_path(char *out, const char *file)
{
    join_path(out, PATH_LEN, state_dir, file);
}

void user_path(char *out, const char *file)
{
    join_path(out, PATH_LEN, user_dir, file);
}

/* $XDG_<name> if it is an absolute path, otherwise $HOME/<fallback>. */
static void xdg_dir(char *out, size_t size, const char *name,
                    const char *fallback)
{
    const char *xdg = getenv(name);
    const char *home = getenv("HOME");
    if (xdg && xdg[0] == '/')
        snprintf(out, size, "%s/vigia", xdg);
    else
        snprintf(out, size, "%s/%s/vigia", home ? home : ".", fallback);
}

static void default_dirs(void)
{
    xdg_dir(key_dir, sizeof key_dir, "XDG_CONFIG_HOME", ".config");
    xdg_dir(user_dir, sizeof user_dir, "XDG_STATE_HOME", ".local/state");
    snprintf(state_dir, sizeof state_dir, "%s", DEFAULT_STATE_DIR);
}

static void usage(void)
{
    fprintf(stderr,
        "Usage: vigia [-C key_dir] [-D state_dir] <command>\n"
        "  init [--force]       create the key pair and its password\n"
        "  report               decrypt the history and explain it\n"
        "  export [file.csv]    decrypt the history to CSV\n"
        "  top [-l seconds]     live table of the system; -l redraws it\n"
        "  status               current state (no password)\n"
        "  notify [--summary] [--print]\n"
        "                       desktop notification: state change, or the\n"
        "                       period summary; --print writes it instead\n"
        "  boot [--notify]      record and compare this boot's duration\n"
        "Defaults: key_dir ~/.config/vigia, state_dir " DEFAULT_STATE_DIR "\n");
}

int main(int argc, char **argv)
{
    default_dirs();
    init_colors();

    int opt;
    while ((opt = getopt(argc, argv, "+C:D:h")) != -1) {
        switch (opt) {
        case 'C': snprintf(key_dir, sizeof key_dir, "%s", optarg); break;
        case 'D': snprintf(state_dir, sizeof state_dir, "%s", optarg); break;
        default:
            usage();
            return opt == 'h' ? EXIT_SUCCESS : EXIT_FAILURE;
        }
    }
    if (optind >= argc) {
        usage();
        return EXIT_FAILURE;
    }
    if (sodium_init() < 0) {
        fprintf(stderr, "vigia: cannot start libsodium\n");
        return EXIT_FAILURE;
    }

    /* The command and its own arguments: argv[0] is the command name. */
    const char *cmd = argv[optind];
    int    sub_argc = argc - optind;
    char **sub_argv = argv + optind;

    if (strcmp(cmd, "init") == 0)   return cmd_init(sub_argc, sub_argv);
    if (strcmp(cmd, "report") == 0) return cmd_report();
    if (strcmp(cmd, "export") == 0) return cmd_export(sub_argc, sub_argv);
    if (strcmp(cmd, "top") == 0)    return cmd_top(sub_argc, sub_argv);
    if (strcmp(cmd, "status") == 0) return cmd_status();
    if (strcmp(cmd, "notify") == 0) return cmd_notify(sub_argc, sub_argv);
    if (strcmp(cmd, "boot") == 0)   return cmd_boot(sub_argc, sub_argv);

    usage();
    return EXIT_FAILURE;
}
