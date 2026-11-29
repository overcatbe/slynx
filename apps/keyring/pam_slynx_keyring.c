/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* pam_slynx_keyring: the login password opens slynx-keyring, so it isn't asked for twice.
 *
 * In /etc/pam.d/system-auth, "optional" (a problem here never stops a login), the auth and
 * password lines BEFORE pam_unix: Slackware has pam_unix "sufficient", and a sufficient module
 * that succeeds ends the stack, so anything after it never runs (which is why pam_gnome_keyring,
 * placed after it, never sees the password and gnome-keyring asks later):
 *
 *   -auth      optional  /usr/local/lib64/security/pam_slynx_keyring.so     before pam_unix
 *   -password  optional  /usr/local/lib64/security/pam_slynx_keyring.so     before pam_unix
 *   -session   optional  /usr/local/lib64/security/pam_slynx_keyring.so     anywhere
 *
 *   auth      we ask for the password ourselves ("Password: ", the usual prompt), so pam_unix
 *             (try_first_pass) takes the same one: typed once. It is kept in the PAM handle
 *             (pam_set_data), nowhere else
 *
 * Only for logins (the services login, xdm, sddm, lightdm, slim, lxdm, greetd; more with
 * service=NAME), never for root: su and sudo pass through here too, and their password is not
 * the keyring's business.
 *   session   as you (never as root), and only when slynx-keyring is switched on ("use = yes",
 *             what slynx-session starts it by), it goes into your kernel keyring for ten minutes
 *             under "slynx-keyring:login"; slynx-keyring takes it from there when the session
 *             starts, and removes it. When the login ends, the master key slynx-keyring kept for it
 *             ("slynx-keyring:master") is removed: the next login opens it with its password
 *   password  you change your password (passwd): as you, the keyring's master key is locked
 *             anew with the new one; every secret stays as it is
 *
 * The password is wiped from memory as soon as it isn't needed. Nothing is written as root. */
#define _GNU_SOURCE                     /* setresuid, setresgid */
#define PAM_SM_AUTH
#define PAM_SM_SESSION
#define PAM_SM_PASSWORD
#include "store.h"
#include <grp.h>
#include <keyutils.h>
#include <pwd.h>
#include <security/pam_ext.h>
#include <security/pam_modules.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <syslog.h>
#include <unistd.h>

#define DATA "slynx-keyring-password"
#define KEEP_SECONDS 600

static const char *const LOGINS[] = { "login", "xdm", "sddm", "lightdm", "slim", "lxdm", "greetd", NULL };

/* a login (by its service), of a user who isn't root? */
static int ours(pam_handle_t *pamh, int argc, const char **argv)
{
    const void *svc = NULL;
    const char *user = NULL;
    if (pam_get_item(pamh, PAM_SERVICE, &svc) != PAM_SUCCESS || !svc)
        return 0;
    if (pam_get_user(pamh, &user, NULL) != PAM_SUCCESS || !user)
        return 0;
    struct passwd *pw = getpwnam(user);
    if (!pw || pw->pw_uid == 0)
        return 0;
    for (int i = 0; LOGINS[i]; i++)
        if (!strcmp(svc, LOGINS[i]))
            return 1;
    for (int i = 0; i < argc; i++)
        if (!strncmp(argv[i], "service=", 8) && !strcmp(argv[i] + 8, svc))
            return 1;
    return 0;
}

static void wipe_data(pam_handle_t *pamh, void *data, int status)
{
    (void) pamh; (void) status;
    if (data) {
        kr_wipe(data, strlen(data));
        free(data);
    }
}

/* run fn as the user, in a child: root's rights are never used for the keyring */
static int as_user(pam_handle_t *pamh, int (*fn)(void *arg), void *arg)
{
    const char *user = NULL;
    if (pam_get_user(pamh, &user, NULL) != PAM_SUCCESS || !user)
        return 0;
    struct passwd *pw = getpwnam(user);
    if (!pw)
        return 0;
    pid_t pid = fork();
    if (pid < 0)
        return 0;
    if (pid == 0) {
        if (getuid() != pw->pw_uid || geteuid() != pw->pw_uid) {   /* root: become the user, wholly */
            if (initgroups(pw->pw_name, pw->pw_gid) != 0 || setresgid(pw->pw_gid, pw->pw_gid, pw->pw_gid) != 0 ||
                setresuid(pw->pw_uid, pw->pw_uid, pw->pw_uid) != 0)
                _exit(1);
        }
        setenv("HOME", pw->pw_dir, 1);
        unsetenv("XDG_DATA_HOME");          /* the keyring's folder: the user's own */
        _exit(fn(arg) ? 0 : 1);
    }
    int st = 0;
    while (waitpid(pid, &st, 0) < 0)
        ;
    return WIFEXITED(st) && WEXITSTATUS(st) == 0;
}

PAM_EXTERN int pam_sm_authenticate(pam_handle_t *pamh, int flags, int argc, const char **argv)
{
    (void) flags;
    if (!ours(pamh, argc, argv))
        return PAM_IGNORE;
    const void *tok = NULL;
    if (pam_get_item(pamh, PAM_AUTHTOK, &tok) != PAM_SUCCESS || !tok) {
        const char *typed = NULL;           /* we come first: ask, the usual way; pam_unix takes it */
        if (pam_get_authtok(pamh, PAM_AUTHTOK, &typed, NULL) != PAM_SUCCESS)
            return PAM_IGNORE;
        tok = typed;
    }
    if (!tok || !*(const char *) tok)
        return PAM_IGNORE;                  /* no password (a key, a fingerprint): nothing to do */
    char *copy = strdup(tok);
    if (!copy || pam_set_data(pamh, DATA, copy, wipe_data) != PAM_SUCCESS)
        wipe_data(pamh, copy, 0);
    /* never "success": we only keep the password for the keyring, we don't check it. Were this line
     * ever written "sufficient" instead of "optional" in /etc/pam.d, a success here would let anyone
     * in without the right password; "ignore" can't. */
    return PAM_IGNORE;
}

PAM_EXTERN int pam_sm_setcred(pam_handle_t *pamh, int flags, int argc, const char **argv)
{
    (void) pamh; (void) flags; (void) argc; (void) argv;
    return PAM_SUCCESS;
}

/* is slynx-keyring switched on? The same test as slynx-session's, which starts it only then
 * ("use = yes" in ~/.config/slynx/keyring). Read as the user (as_user), in their home */
static int keyring_on(void)
{
    const char *home = getenv("HOME");
    char path[1024], line[256];
    if (!home || snprintf(path, sizeof path, "%s/.config/slynx/keyring", home) >= (int) sizeof path)
        return 0;
    FILE *f = fopen(path, "re");
    int on = 0;
    while (f && !on && fgets(line, sizeof line, f)) {
        char *s = line;
        if (strncmp(s, "use", 3))
            continue;
        s += 3;
        s += strspn(s, " \t");
        if (*s != '=')
            continue;
        s += 1 + strspn(s + 1, " \t");
        on = !strncmp(s, "yes", 3);
    }
    if (f)
        fclose(f);
    return on;
}

/* only when the keyring is on: off, nobody would take it, and the login password would sit in the
 * kernel keyring for ten minutes, readable by every program of the user (security review) */
static int hand_over(void *arg)
{
    const char *pw = arg;
    if (!keyring_on())
        return 1;                           /* nothing to do: not an error */
    key_serial_t k = add_key("user", kr_kernel_name("login"), pw, strlen(pw), KEY_SPEC_USER_KEYRING);
    if (k < 0)
        return 0;
    keyctl_set_timeout(k, KEEP_SECONDS);    /* not taken in ten minutes: it goes by itself */
    return 1;
}

PAM_EXTERN int pam_sm_open_session(pam_handle_t *pamh, int flags, int argc, const char **argv)
{
    (void) flags; (void) argc; (void) argv;
    const void *pw = NULL;
    if (pam_get_data(pamh, DATA, &pw) != PAM_SUCCESS || !pw)
        return PAM_IGNORE;
    int ok = as_user(pamh, hand_over, (void *) pw);
    pam_set_data(pamh, DATA, NULL, NULL);   /* wiped now (wipe_data runs), not at the end */
    if (!ok)
        pam_syslog(pamh, LOG_NOTICE, "couldn't hand the password to slynx-keyring");
    return ok ? PAM_SUCCESS : PAM_IGNORE;
}

static int drop_keys(void *arg)
{
    (void) arg;
    const char *names[] = { kr_kernel_name("master"), kr_kernel_name("login") };
    for (int i = 0; i < 2; i++) {
        key_serial_t k = keyctl_search(KEY_SPEC_USER_KEYRING, "user", names[i], 0);
        if (k >= 0) {
            keyctl_revoke(k);
            keyctl_unlink(k, KEY_SPEC_USER_KEYRING);
        }
    }
    return 1;
}

PAM_EXTERN int pam_sm_close_session(pam_handle_t *pamh, int flags, int argc, const char **argv)
{
    (void) flags;
    if (!ours(pamh, argc, argv))
        return PAM_IGNORE;
    as_user(pamh, drop_keys, NULL);     /* the login ends: what was kept for it goes */
    return PAM_SUCCESS;
}

struct change {
    const char *old_pw, *new_pw;
};

static int change(void *arg)
{
    struct change *c = arg;
    if (!kr_exists())
        return 1;                           /* no keyring yet: nothing to change */
    return kr_change_password(c->old_pw, c->new_pw);
}

PAM_EXTERN int pam_sm_chauthtok(pam_handle_t *pamh, int flags, int argc, const char **argv)
{
    (void) argc; (void) argv;
    if (!(flags & PAM_UPDATE_AUTHTOK))
        return PAM_IGNORE;                  /* the first pass only checks; we change on the second */
    const char *user = NULL;
    struct passwd *who = pam_get_user(pamh, &user, NULL) == PAM_SUCCESS && user ? getpwnam(user) : NULL;
    if (!who || who->pw_uid == 0)
        return PAM_IGNORE;                  /* root's password is not the keyring's business */
    const void *old_pw = NULL, *new_pw = NULL;
    pam_get_item(pamh, PAM_OLDAUTHTOK, &old_pw);
    pam_get_item(pamh, PAM_AUTHTOK, &new_pw);
    if (!old_pw || !new_pw)
        return PAM_IGNORE;
    struct change c = { old_pw, new_pw };
    if (!as_user(pamh, change, &c)) {
        pam_syslog(pamh, LOG_NOTICE, "slynx-keyring kept the old password (it didn't open with the old one)");
        return PAM_IGNORE;                  /* the login password changes anyway; the keyring asks once */
    }
    return PAM_SUCCESS;
}
