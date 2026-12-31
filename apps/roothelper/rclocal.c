/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* Slackware runs only its own scripts at boot, and rc.local. The lines that start slynx's (the traffic guard, the charge
 * limit, slynx-net) are written there when one is switched on at boot, never by the package: once, at the end, nothing
 * else in the file is touched. They only do something while the script is executable, so switched off they stay.
 * extras/slynx-clean finds each block by its first line: the words stay as they are. */
#define _GNU_SOURCE
#include "rclocal.h"
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#define LOCAL "/etc/rc.d/rc.local"

static int in_file(const char *path, const char *script)
{
    char *line = NULL;
    size_t cap = 0;
    int there = 0;
    FILE *f = fopen(path, "re");
    while (f && !there && getline(&line, &cap, f) >= 0)
        there = line[strspn(line, " \t")] != '#' && strstr(line, script) != NULL;
    free(line);
    if (f)
        fclose(f);
    return there;
}

static int add(const char *path, const char *script, const char *what, const char *act)
{
    struct stat st;
    int fresh = lstat(path, &st) != 0 && errno == ENOENT;
    if (!fresh && (stat(path, &st) != 0 || !S_ISREG(st.st_mode) || st.st_uid != 0)) {      /* a link: what's behind it */
        fprintf(stderr, "%s isn't a file of root's, left alone\n", path);
        return 0;
    }
    if (!fresh && !(st.st_mode & 0100)) {
        fprintf(stderr, "%s isn't executable, so the system doesn't run it\n", path);
        return 0;
    }
    if (!fresh && in_file(path, script))
        return 1;
    int fd = open(path, O_WRONLY | O_APPEND | O_NOFOLLOW | O_CLOEXEC | (fresh ? O_CREAT | O_EXCL : 0), 0755);
    char text[600];
    int n = snprintf(text, sizeof text, "%s\n# %s (on while %s is executable)\nif [ -x /etc/rc.d/%s ]; then\n  /etc/rc.d/%s %s\nfi\n",
                     fresh ? "#!/bin/sh\n" : "", what, script, script, script, act);
    int ours = fd >= 0 && fstat(fd, &st) == 0 && S_ISREG(st.st_mode) && st.st_uid == 0,
        ok = ours && write(fd, text, (size_t) n) == n && fsync(fd) == 0 && (!fresh || fchmod(fd, 0755) == 0);
    if (ours && !ok) {                          /* the disk is full: no half block stays, nothing below it would run */
        if (fresh)
            unlink(path);
        else if (ftruncate(fd, st.st_size) != 0)
            fprintf(stderr, "%s: its last lines are slynx's & incomplete, please take them out\n", path);
    }
    if (fd >= 0)
        close(fd);
    if (!ok)
        fprintf(stderr, "couldn't write the lines for %s into %s\n", script, path);
    return ok;
}

int rc_local_line(const char *script)
{
    static const char *const OURS[][2] = {
        { "rc.slynx-guard", "the slynx traffic guard" },
        { "rc.slynx-charge-limit", "the battery's charge limit, set by slynx" },
        { "rc.slynx-net", "slynx-net runs the network" },
    };
    for (size_t i = 0; i < sizeof OURS / sizeof *OURS; i++)
        if (!strcmp(script, OURS[i][0])) {
            char at[64];
            snprintf(at, sizeof at, "/etc/rc.d/%s", script);
            if (access(at, F_OK) != 0)          /* not Slackware, or slynx is gone: nothing to start */
                return 1;
            if (!add(LOCAL, script, OURS[i][1], "start"))
                return 0;
            if (!i)                         /* its rules go at shutdown; without that it starts all the same */
                add(LOCAL "_shutdown", script, OURS[i][1], "stop");
            return 1;
        }
    return 1;
}
