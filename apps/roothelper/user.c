/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* slynx-roothelper user-…: what only root may change about a user (slynxsys → System → User). Always the user who
 * asks (PKEXEC_UID, from pkexec), never another one: no name is taken.
 *
 *   user-groups +GROUP|-GROUP …       into a group, out of one; the primary group isn't one of them. gpasswd does it
 *   user-expiry password DAYS|never   a new password every so many days (1 … 3650)
 *   user-expiry account DATE|never    no login from that day on: YYYY-MM-DD, after today. chage does both */
#define _GNU_SOURCE
#include "roothelper.h"
#include <ctype.h>
#include <grp.h>
#include <pwd.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

static struct passwd *asking(void)
{
    const char *v = getenv("PKEXEC_UID");
    char *end = NULL;
    unsigned long uid = v && isdigit((unsigned char) *v) ? strtoul(v, &end, 10) : 0;
    struct passwd *pw = uid && end && !*end && uid < (uid_t) -1 ? getpwuid((uid_t) uid) : NULL;
    if (!pw || !*pw->pw_name || *pw->pw_name == '-') {
        fprintf(stderr, "slynx-roothelper: which user? (start it through pkexec)\n");
        return NULL;
    }
    return pw;
}

static int run(char *const argv[])
{
    pid_t pid = fork();
    if (pid == 0) {
        dup2(2, 1);                     /* what it says is for the reader, not a result */
        clearenv();                     /* execvp looks through the PATH set here, not the caller's */
        setenv("PATH", "/usr/sbin:/sbin:/usr/bin:/bin", 1);
        setenv("LC_ALL", "C", 1);
        execvp(argv[0], argv);
        _exit(127);
    }
    int st = 0;
    if (pid < 0 || waitpid(pid, &st, 0) != pid || !WIFEXITED(st))
        return 0;
    if (WEXITSTATUS(st) == 127)
        fprintf(stderr, "%s isn't installed\n", argv[0]);
    return WEXITSTATUS(st) == 0;
}

static int group_ok(const char *g)
{
    size_t n = strlen(g);
    if (!n || n > 32 || !(isalpha((unsigned char) *g) || *g == '_'))
        return 0;
    for (const char *p = g; *p; p++)
        if (!isalnum((unsigned char) *p) && !strchr("_-.", *p))
            return 0;
    return 1;
}

int user_groups(int argc, char **argv)
{
    struct passwd *pw = asking();
    if (!pw)
        return 1;
    char name[64];
    gid_t own = pw->pw_gid;
    if (snprintf(name, sizeof name, "%s", pw->pw_name) >= (int) sizeof name)
        return 1;
    if (argc < 3 || argc > 60) {
        fprintf(stderr, "use: slynx-roothelper user-groups +GROUP|-GROUP …\n");
        return 2;
    }
    for (int i = 2; i < argc; i++) {    /* all looked at before the first is changed */
        struct group *g = (*argv[i] == '+' || *argv[i] == '-') && group_ok(argv[i] + 1) ? getgrnam(argv[i] + 1) : NULL;
        if (!g) {
            fprintf(stderr, "no such group: %.40s\n", argv[i]);
            return 2;
        }
        if (g->gr_gid == own) {
            fprintf(stderr, "%s is the primary group\n", argv[i] + 1);
            return 2;
        }
    }
    for (int i = 2; i < argc; i++) {
        char *cmd[] = { "gpasswd", *argv[i] == '+' ? "-a" : "-d", name, argv[i] + 1, NULL };
        if (!run(cmd))
            return 1;
    }
    return 0;
}

/* YYYY-MM-DD, a real day, after today */
static int day_ok(const char *d)
{
    int y, m, day, n = 0;
    if (strlen(d) != 10 || sscanf(d, "%4d-%2d-%2d%n", &y, &m, &day, &n) != 3 || n != 10 || y > 2200)
        return 0;
    struct tm t = { .tm_year = y - 1900, .tm_mon = m - 1, .tm_mday = day, .tm_hour = 12, .tm_isdst = -1 };
    time_t then = mktime(&t), now = time(NULL);
    return then != (time_t) -1 && t.tm_mon == m - 1 && t.tm_mday == day && then > now + 12 * 3600;
}

int user_expiry(int argc, char **argv)
{
    struct passwd *pw = asking();
    if (!pw)
        return 1;
    const char *what = argc == 4 ? argv[2] : "", *v = argc == 4 ? argv[3] : "";
    int never = !strcmp(v, "never"), days = 0;
    char more;
    if (!strcmp(what, "password") && (never || (isdigit((unsigned char) *v) && sscanf(v, "%4d%c", &days, &more) == 1 && days >= 1 && days <= 3650))) {
        char *cmd[] = { "chage", "-M", never ? "99999" : (char *) v, pw->pw_name, NULL };
        return !run(cmd);
    }
    if (!strcmp(what, "account") && (never || day_ok(v))) {
        char *cmd[] = { "chage", "-E", never ? "-1" : (char *) v, pw->pw_name, NULL };
        return !run(cmd);
    }
    fprintf(stderr, "use: slynx-roothelper user-expiry password DAYS|never, account YYYY-MM-DD|never (after today)\n");
    return 2;
}
