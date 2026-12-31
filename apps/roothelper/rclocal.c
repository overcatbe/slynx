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

/* how the file is: at: the line with script in it; out: the first "exit" at a line's very beginning, so not in an if or the like
 * (nothing below it runs); last: nothing but empty lines & comments below that; before: where it begins */
typedef struct { int at, out, last; long before; } Look;

static Look look(const char *path, const char *script)
{
    Look k = { 0 };
    char *line = NULL;
    size_t cap = 0;
    long pos = 0;
    ssize_t got;
    FILE *f = fopen(path, "re");
    for (int n = 1; f && (got = getline(&line, &cap, f)) >= 0; n++, pos += got) {
        const char *p = line + strspn(line, " \t");
        if (!*p || *p == '#' || *p == '\n')
            continue;
        if (!k.at && strstr(p, script))
            k.at = n;
        if (k.out)
            k.last = 0;
        else if (p == line && !strncmp(p, "exit", 4) && (!p[4] || strchr(" \t\r\n;", p[4])))
            k.out = n, k.last = 1, k.before = pos;
    }
    free(line);
    if (f)
        fclose(f);
    return k;
}

/* text into the file before byte at: a new file beside it, then renamed over it, with its owner & mode */
static int put_before(const char *path, long at, const char *text, const struct stat *st)
{
    char tmp[80], buf[8192];
    snprintf(tmp, sizeof tmp, "%s.slynx-new", path);
    unlink(tmp);
    int in = open(path, O_RDONLY | O_NOFOLLOW | O_CLOEXEC),
        out = open(tmp, O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC, 0600), ok = in >= 0 && out >= 0;
    long pos = 0;
    ssize_t n = 0;
    while (ok && (n = read(in, buf, pos < at && at - pos < (long) sizeof buf ? (size_t) (at - pos) : sizeof buf)) > 0) {
        ok = write(out, buf, (size_t) n) == n;
        pos += n;
        if (ok && pos == at)
            ok = write(out, text, strlen(text)) == (ssize_t) strlen(text);
    }
    if (ok && !at)                              /* it begins with the exit: no "#!" line, not a script to touch */
        ok = 0;
    ok = ok && n == 0 && pos >= at && fchown(out, st->st_uid, st->st_gid) == 0 && fchmod(out, st->st_mode & 07777) == 0 && fsync(out) == 0;
    if (in >= 0)
        close(in);
    if (out >= 0 && close(out) != 0)
        ok = 0;
    ok = ok && rename(tmp, path) == 0;
    if (!ok)
        unlink(tmp);
    return ok;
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
    Look k = fresh ? (Look) { 0 } : look(path, script);
    if (k.at && (!k.out || k.at < k.out))
        return 1;
    if (k.out && (k.at || !k.last)) {           /* somebody meant that: theirs to change */
        fprintf(stderr, "%s ends at line %d (exit), the lines for %s below it wouldn't run\n", path, k.out, script);
        return 0;
    }
    int fd = k.out ? -1 : open(path, O_WRONLY | O_APPEND | O_NOFOLLOW | O_CLOEXEC | (fresh ? O_CREAT | O_EXCL : 0), 0755);
    char text[600];
    int n = snprintf(text, sizeof text, "%s\n# %s (on while %s is executable)\nif [ -x /etc/rc.d/%s ]; then\n  /etc/rc.d/%s %s\nfi\n",
                     fresh ? "#!/bin/sh\n" : "", what, script, script, script, act);
    if (k.out) {                                /* "exit 0" as its last line: ours before it */
        if (put_before(path, k.before, text, &st))
            return 1;
        fprintf(stderr, "couldn't write the lines for %s into %s\n", script, path);
        return 0;
    }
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
