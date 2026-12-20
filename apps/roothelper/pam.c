/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* slynx-roothelper keyring-pam on: the login password opens the slynx keyring (slynxsys →
 * Passwords & keyring, Move). Three lines for pam_slynx_keyring.so, all "-…optional": a missing
 * module is skipped, a problem never stops a login (handbook/slynx-keyring.txt).
 *
 *   Debian and theirs   pam-auth-update --enable slynx-keyring (the profile meson installed)
 *   Slackware, Arch     /etc/pam.d/system-auth: auth and password right before pam_unix's line
 *                       (Slackware has it "sufficient": nothing after it would see the
 *                       password), session after the last session line
 *   authselect (Fedora) not touched: authselect would overwrite it; the page says how
 *
 * Already there: nothing to do. Anything not understood: the file stays as it was. */
#include "roothelper.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

#ifndef PAMDIR
#define PAMDIR "/usr/local/lib64/security"
#endif
#define SYSTEM_AUTH "/etc/pam.d/system-auth"
#define DEB_PROFILE "/usr/share/pam-configs/slynx-keyring"
#define DEB_UPDATE "/usr/sbin/pam-auth-update"
#define MODULE "pam_slynx_keyring.so"

/* a PAM line's type (auth, -auth …: without the "-") and whether its module is pam_unix */
static int line_is(const char *l, size_t len, const char *type, int *unix_mod)
{
    char buf[512];
    if (len >= sizeof buf)
        return 0;
    memcpy(buf, l, len);
    buf[len] = 0;
    char *p = buf + strspn(buf, " \t");
    if (*p == '#' || !*p)
        return 0;
    if (*p == '-')
        p++;
    size_t tl = strcspn(p, " \t");
    if (tl != strlen(type) || strncmp(p, type, tl))
        return 0;
    p += tl;
    p += strspn(p, " \t");
    if (*p == '[') {                    /* [success=1 default=ignore]: up to its ] */
        char *e = strchr(p, ']');
        if (!e)
            return 0;
        p = e + 1;
    } else
        p += strcspn(p, " \t");         /* the control word */
    p += strspn(p, " \t");
    size_t ml = strcspn(p, " \t");
    p[ml] = 0;
    const char *base = strrchr(p, '/') ? strrchr(p, '/') + 1 : p;
    *unix_mod = !strcmp(base, "pam_unix.so");
    return 1;
}

/* system-auth with our three lines; NULL: not a file we understand */
static char *with_ours(const char *text)
{
    size_t n = strlen(text);
    char *out = malloc(n + 512);
    if (!out)
        return NULL;
    /* where the session line goes: after the last session line */
    const char *last_session_end = NULL;
    for (const char *l = text; *l;) {
        const char *e = strchr(l, '\n');
        size_t len = e ? (size_t) (e - l) : strlen(l);
        int u;
        if (line_is(l, len, "session", &u))
            last_session_end = l + len;
        l += len + (e ? 1 : 0);
    }
    int auth = 0, pass = 0, sess = 0;
    size_t k = 0;
    for (const char *l = text; *l;) {
        const char *e = strchr(l, '\n');
        size_t len = e ? (size_t) (e - l) : strlen(l);
        int u = 0;
        if (!auth && line_is(l, len, "auth", &u) && u) {
            k += (size_t) sprintf(out + k, "-auth       optional      %s/%s\n", PAMDIR, MODULE);
            auth = 1;
        }
        if (!pass && line_is(l, len, "password", &u) && u) {
            k += (size_t) sprintf(out + k, "-password   optional      %s/%s\n", PAMDIR, MODULE);
            pass = 1;
        }
        memcpy(out + k, l, len);
        k += len;
        out[k++] = '\n';
        if (!sess && l + len == last_session_end) {
            k += (size_t) sprintf(out + k, "-session    optional      %s/%s\n", PAMDIR, MODULE);
            sess = 1;
        }
        l += len + (e ? 1 : 0);
    }
    out[k] = 0;
    if (!auth || !pass || !sess) {
        free(out);
        return NULL;
    }
    return out;
}

static int run(const char *path, const char *a1, const char *a2)
{
    pid_t pid = fork();
    if (pid == 0) {
        execl(path, path, a1, a2, (char *) NULL);
        _exit(127);
    }
    int st;
    return pid > 0 && waitpid(pid, &st, 0) == pid && WIFEXITED(st) && WEXITSTATUS(st) == 0;
}

int keyring_pam(int argc, char **argv)
{
    if (argc != 3 || strcmp(argv[2], "on")) {
        fprintf(stderr, "use: slynx-roothelper keyring-pam on\n");
        return 2;
    }
    if (access(DEB_PROFILE, F_OK) == 0 && access(DEB_UPDATE, X_OK) == 0) {
        if (!run(DEB_UPDATE, "--enable", "slynx-keyring")) {
            fprintf(stderr, "pam-auth-update didn't take the slynx-keyring profile\n");
            return 1;
        }
        printf("The login opens the slynx keyring (pam-auth-update)\n");
        return 0;
    }
    char *text = rh_slurp(SYSTEM_AUTH, 1 << 16);
    if (!text) {
        fprintf(stderr, "%s can't be read: add the lines by hand (docs: slynx-keyring)\n", SYSTEM_AUTH);
        return 1;
    }
    if (strstr(text, MODULE)) {
        free(text);
        printf("The login opens the slynx keyring already\n");
        return 0;
    }
    if (strstr(text, "authselect")) {
        free(text);
        fprintf(stderr, "%s is made by authselect, which would undo it: add the lines by hand (Handbook, slynx-keyring)\n", SYSTEM_AUTH);
        return 1;
    }
    char *new_text = with_ours(text);
    free(text);
    if (!new_text) {
        fprintf(stderr, "%s isn't laid out as slynx knows it: add the lines by hand (Handbook, slynx-keyring)\n", SYSTEM_AUTH);
        return 1;
    }
    struct stat st;
    mode_t mode = stat(SYSTEM_AUTH, &st) == 0 ? (st.st_mode & 07777) : 0644;
    int ok = rh_put(SYSTEM_AUTH, new_text, mode);
    free(new_text);
    if (!ok) {
        fprintf(stderr, "%s couldn't be written\n", SYSTEM_AUTH);
        return 1;
    }
    printf("The login opens the slynx keyring from the next login on\n");
    return 0;
}
