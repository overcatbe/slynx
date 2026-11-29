/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* pam_slynx_totp: the phone code for SSH logins with a password (slynxsys → Security → SSH,
 * "Keys, or password + phone code"). slynx-roothelper puts one line into /etc/pam.d/sshd, before
 * the system's own (the password):
 *
 *   auth required /usr/local/lib64/security/pam_slynx_totp.so
 *
 * so sshd asks the code first, then the password, and the login fails at the end when either was
 * wrong, without saying which ("required" goes on to the password even after a wrong code; a
 * later "sufficient" can't undo it). Key logins never come here: sshd doesn't ask PAM for those.
 *
 * Always asks, also for a user who has no code or doesn't exist (nothing to learn from the
 * question); no code set up, a file that isn't trusted, a wrong or spent code, too many tries:
 * PAM_AUTH_ERR, two seconds' delay, a line in the auth log (for fail2ban). The checks: totp.c.
 *
 * Option: dir=PATH, another folder than /etc/slynx/totp (the tests; the line is root's to write). */
#define _GNU_SOURCE
#include "totp.h"
#include <security/pam_ext.h>
#include <security/pam_modules.h>
#include <stdlib.h>
#include <string.h>
#include <syslog.h>
#include <time.h>
#include <unistd.h>

PAM_EXTERN int pam_sm_authenticate(pam_handle_t *pamh, int flags, int argc, const char **argv)
{
    (void) flags;
    const char *dir = TOTP_DIR;
    for (int i = 0; i < argc; i++)
        if (!strncmp(argv[i], "dir=", 4) && argv[i][4] == '/')
            dir = argv[i] + 4;
    const char *user = NULL, *rhost = NULL;
    if (pam_get_user(pamh, &user, NULL) != PAM_SUCCESS)
        user = NULL;
    pam_get_item(pamh, PAM_RHOST, (const void **) &rhost);
    char *resp = NULL;
    if (pam_prompt(pamh, PAM_PROMPT_ECHO_OFF, &resp, "Phone code: ") != PAM_SUCCESS)
        resp = NULL;
    int r = TOTP_WRONG, known = 0;
    if (resp && user && totp_name_ok(user)) {
        int dfd = totp_dir_open(dir);
        if (dfd >= 0) {
            Totp t;
            if (totp_load(dfd, user, &t) == 1) {
                known = 1;
                r = totp_check(&t, resp, (long long) time(NULL));
                if (!totp_save(dfd, user, &t))
                    r = TOTP_WRONG;     /* "last" not kept: the code could be used again; not this time */
            }
            totp_wipe(&t);
            close(dfd);                 /* the lock goes with it */
        }
    }
    if (resp) {
        explicit_bzero(resp, strlen(resp));
        free(resp);
    }
    if (r == TOTP_OK)
        return PAM_SUCCESS;
    static const char *const WHY[] = { "", "wrong code", "code already used", "too many tries, wait" };
    pam_syslog(pamh, LOG_NOTICE, "phone code refused for %s from %s: %s", user && totp_name_ok(user) ? user : "?",
               rhost ? rhost : "?", known ? WHY[r] : "no phone code set up");
    pam_fail_delay(pamh, 2000000);
    return PAM_AUTH_ERR;
}

PAM_EXTERN int pam_sm_setcred(pam_handle_t *pamh, int flags, int argc, const char **argv)
{
    (void) pamh, (void) flags, (void) argc, (void) argv;
    return PAM_SUCCESS;
}
