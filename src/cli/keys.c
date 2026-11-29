/* keys.c - the key pair and the password.
 *
 *   public.key   one line of hex. The daemon encrypts with it.
 *   secret.key   "VIGIAKEY1\n" + salt + nonce + encrypted secret key.
 *                Only the password opens it.
 *
 * Password -> key: Argon2id (crypto_pwhash), slow on purpose so that
 * guessing passwords is expensive. The salt makes the result unique.
 */
#define _POSIX_C_SOURCE 200809L
#include <sodium.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <termios.h>
#include <unistd.h>

#include "cli.h"
#include "record.h"

#define KEY_MAGIC     "VIGIAKEY1\n"
#define KEY_MAGIC_LEN 10
#define PASSWORD_MAX  256

/* The parts of secret.key, in file order after the magic. */
struct secret_file {
    unsigned char salt[crypto_pwhash_SALTBYTES];
    unsigned char nonce[crypto_secretbox_NONCEBYTES];
    unsigned char boxed[crypto_box_SECRETKEYBYTES + crypto_secretbox_MACBYTES];
};

/* Read a password without showing it on screen. If standard input is
 * not a terminal (a script), read one line from it instead. */
static bool read_password(const char *prompt, char *buf, size_t size)
{
    struct termios old;
    bool tty = isatty(STDIN_FILENO) && tcgetattr(STDIN_FILENO, &old) == 0;

    if (tty) {                       /* turn off the echo of keystrokes */
        struct termios quiet = old;
        quiet.c_lflag &= ~(tcflag_t)ECHO;
        fprintf(stderr, "%s", prompt);
        tcsetattr(STDIN_FILENO, TCSAFLUSH, &quiet);
    }
    bool ok = fgets(buf, (int)size, stdin) != NULL;
    if (tty) {                       /* and back on */
        tcsetattr(STDIN_FILENO, TCSAFLUSH, &old);
        fprintf(stderr, "\n");
    }
    if (ok)
        buf[strcspn(buf, "\n")] = '\0';
    return ok && buf[0] != '\0';
}

/* Password + salt -> 32-byte key. */
static bool derive_key(unsigned char *key, const char *password,
                       const unsigned char *salt)
{
    return crypto_pwhash(key, crypto_secretbox_KEYBYTES, password,
                         strlen(password), salt,
                         crypto_pwhash_OPSLIMIT_MODERATE,
                         crypto_pwhash_MEMLIMIT_MODERATE,
                         crypto_pwhash_ALG_ARGON2ID13) == 0;
}

/* Ask for a new password twice. */
static bool new_password(char *password)
{
    char again[PASSWORD_MAX];
    if (!read_password("New Vigia password: ", password, PASSWORD_MAX) ||
        !read_password("Repeat it: ", again, sizeof again)) {
        fprintf(stderr, "vigia: empty password\n");
        return false;
    }
    bool same = strcmp(password, again) == 0;
    sodium_memzero(again, sizeof again);
    if (!same)
        fprintf(stderr, "vigia: the passwords do not match\n");
    return same;
}

static bool write_secret_file(const char *path, const struct secret_file *s)
{
    FILE *f = fopen(path, "wb");
    if (!f || fchmod(fileno(f), 0600) != 0) {
        perror(path);
        if (f)
            fclose(f);
        return false;
    }
    bool ok = fwrite(KEY_MAGIC, 1, KEY_MAGIC_LEN, f) == KEY_MAGIC_LEN &&
              fwrite(s, 1, sizeof *s, f) == sizeof *s;
    if (fclose(f) != 0 || !ok) {
        perror(path);
        return false;
    }
    return true;
}

static bool write_public_file(const char *path, const unsigned char *pk)
{
    char hex[crypto_box_PUBLICKEYBYTES * 2 + 1];
    sodium_bin2hex(hex, sizeof hex, pk, crypto_box_PUBLICKEYBYTES);
    FILE *f = fopen(path, "w");
    if (!f) {
        perror(path);
        return false;
    }
    fprintf(f, "%s\n", hex);
    return fclose(f) == 0;
}

int cmd_init(int argc, char **argv)
{
    bool force = argc > 1 && strcmp(argv[1], "--force") == 0;
    char pub_path[PATH_LEN], sec_path[PATH_LEN];
    key_path(pub_path, "public.key");
    key_path(sec_path, "secret.key");

    if (!force && access(sec_path, F_OK) == 0) {
        fprintf(stderr, "vigia: %s already exists.\n"
                "A new key cannot read the history written with the old "
                "one. Use 'vigia init --force' to replace it anyway.\n",
                sec_path);
        return EXIT_FAILURE;
    }
    if (!make_dirs(key_dir)) {
        perror(key_dir);
        return EXIT_FAILURE;
    }

    char password[PASSWORD_MAX];
    if (!new_password(password))
        return EXIT_FAILURE;

    /* New key pair; the secret key is locked with the password. */
    unsigned char pk[crypto_box_PUBLICKEYBYTES];
    unsigned char sk[crypto_box_SECRETKEYBYTES];
    unsigned char key[crypto_secretbox_KEYBYTES];
    struct secret_file s;

    crypto_box_keypair(pk, sk);
    randombytes_buf(s.salt, sizeof s.salt);
    randombytes_buf(s.nonce, sizeof s.nonce);
    bool ok = derive_key(key, password, s.salt);
    if (ok)
        crypto_secretbox_easy(s.boxed, sk, sizeof sk, s.nonce, key);
    sodium_memzero(sk, sizeof sk);
    sodium_memzero(key, sizeof key);
    sodium_memzero(password, sizeof password);
    if (!ok) {
        fprintf(stderr, "vigia: not enough memory to derive the key\n");
        return EXIT_FAILURE;
    }

    if (!write_secret_file(sec_path, &s) || !write_public_file(pub_path, pk))
        return EXIT_FAILURE;

    printf("Keys created in %s\n"
           "  public.key  give this one to the daemon (it only encrypts)\n"
           "  secret.key  stays here, encrypted with your password\n",
           key_dir);
    return EXIT_SUCCESS;
}

bool load_keys(unsigned char *pk, unsigned char *sk)
{
    char path[PATH_LEN];
    key_path(path, "public.key");
    if (!public_key_read(path, pk)) {
        fprintf(stderr, "vigia: no usable public key in %s "
                "(run: vigia init)\n", key_dir);
        return false;
    }

    char magic[KEY_MAGIC_LEN];
    struct secret_file s;
    key_path(path, "secret.key");
    FILE *f = fopen(path, "rb");
    if (!f) {
        perror(path);
        return false;
    }
    bool ok = fread(magic, 1, sizeof magic, f) == sizeof magic &&
              memcmp(magic, KEY_MAGIC, sizeof magic) == 0 &&
              fread(&s, 1, sizeof s, f) == sizeof s;
    fclose(f);
    if (!ok) {
        fprintf(stderr, "vigia: %s is damaged\n", path);
        return false;
    }

    char password[PASSWORD_MAX];
    unsigned char key[crypto_secretbox_KEYBYTES];
    if (!read_password("Vigia password: ", password, sizeof password))
        return false;
    ok = derive_key(key, password, s.salt) &&
         crypto_secretbox_open_easy(sk, s.boxed, sizeof s.boxed, s.nonce,
                                    key) == 0;
    sodium_memzero(password, sizeof password);
    sodium_memzero(key, sizeof key);
    if (!ok)
        fprintf(stderr, "vigia: wrong password\n");
    return ok;
}
