/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* A program that runs only once (slynxmail, slynxcal, AIcoveSX): the first one listens on
 * $XDG_RUNTIME_DIR/<name>.sock (yours only), a second one hands it a line and is gone. */
#define _GNU_SOURCE
#include "slynx.h"
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <sys/un.h>
#include <unistd.h>

int sx_runtime_path(char *out, size_t n, const char *name)
{
    const char *run = getenv("XDG_RUNTIME_DIR");
    if (run && *run == '/')
        return snprintf(out, n, "%s/%s", run, name) < (int) n;
    char fb[64];
    struct stat st;
    snprintf(fb, sizeof fb, "/run/user/%u", (unsigned) getuid());
    if (stat(fb, &st) == 0 && S_ISDIR(st.st_mode) && st.st_uid == getuid() && (st.st_mode & 077) == 0)
        return snprintf(out, n, "%s/%s", fb, name) < (int) n;
    return 0;
}

static int one_path(const char *name, struct sockaddr_un *a)
{
    const char *run = getenv("XDG_RUNTIME_DIR");
    memset(a, 0, sizeof *a);
    a->sun_family = AF_UNIX;
    return run && *run ? sx_fits(a->sun_path, "%s/%s.sock", run, name)
                       : sx_fits(a->sun_path, "/tmp/%s-%u.sock", name, (unsigned) getuid());
}

/* the other end is a program of the same user: without a runtime folder of your own the socket is in /tmp, for all */
static int same_user(int fd)
{
    struct ucred who;
    socklen_t l = sizeof who;
    return getsockopt(fd, SOL_SOCKET, SO_PEERCRED, &who, &l) == 0 && who.uid == getuid();
}

static int reach(const char *name)      /* the one that runs; -1 none */
{
    struct sockaddr_un a;
    int fd = one_path(name, &a) ? socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0) : -1;
    if (fd >= 0 && (connect(fd, (struct sockaddr *) &a, sizeof a) != 0 || !same_user(fd))) {
        close(fd);
        fd = -1;
    }
    return fd;
}

int sx_one_ask(const char *name, const char *line)
{
    int fd = reach(name);
    if (fd < 0)
        return 0;
    size_t k = strlen(line);
    int ok = write(fd, line, k) == (ssize_t) k && write(fd, "\n", 1) == 1;
    close(fd);
    return ok;
}

typedef struct {
    int fd;
    void (*got)(char *line);
} One;

static void asked(SxApp *app, void *data)
{
    (void) app;
    One *o = data;
    int fd = accept4(o->fd, NULL, NULL, SOCK_CLOEXEC);
    if (fd < 0)
        return;
    if (!same_user(fd)) {
        close(fd);
        return;
    }
    struct timeval tv = { 1, 0 };       /* a line, at once; never waited for long */
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    static char line[70000];            /* (a mailto: can be long) */
    size_t n = 0;
    ssize_t k;
    while (n + 1 < sizeof line && (k = read(fd, line + n, sizeof line - 1 - n)) > 0)
        n += (size_t) k;
    close(fd);
    line[n] = 0;
    line[strcspn(line, "\n")] = 0;
    if (*line)
        o->got(line);
}

int sx_one_listen(SxApp *app, const char *name, void (*got)(char *line))
{
    struct sockaddr_un a;
    int there = reach(name);
    if (there >= 0) {                   /* another one listens: it keeps doing it */
        close(there);
        return 0;
    }
    One *o = one_path(name, &a) ? malloc(sizeof *o) : NULL;
    if (!o)
        return 0;
    unlink(a.sun_path);                 /* one left behind */
    *o = (One) { socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0), got };
    if (o->fd >= 0 && bind(o->fd, (struct sockaddr *) &a, sizeof a) == 0 && listen(o->fd, 4) == 0 &&
        sx_watch(app, o->fd, asked, o))
        return 1;
    if (o->fd >= 0)
        close(o->fd);
    free(o);
    return 0;
}
