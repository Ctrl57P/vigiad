/* storage.h - what the daemon keeps on disk.
 *
 *   history.vgl      every sample, encrypted with the user's PUBLIC key.
 *                    The daemon can add records but cannot read them back.
 *   baseline.state   mu and sigma, so a restart does not recalibrate.
 *   programs.state   normal CPU and memory use of every program.
 *   status           current state and running totals, for notifications.
 */
#ifndef VIGIA_STORAGE_H
#define VIGIA_STORAGE_H

#include <stdbool.h>
#include "baseline.h"
#include "record.h"

/* Load the public key and open the history for appending. */
bool storage_open(const char *state_dir, const char *pubkey_path);
void storage_close(void);

/* Encrypt one record and append it to the history. */
bool storage_append(char type, const char *text);

/* Plain state files. The *_load functions return false if the file is
 * missing or was written by an incompatible version. */
bool baseline_save(const struct baseline *b);
bool baseline_load(struct baseline *b);
bool programs_save(void);
bool programs_load(void);
bool status_save(const struct status *s);
bool status_load(struct status *s);

#endif
