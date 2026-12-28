/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
#define _GNU_SOURCE
#include "serve.h"
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <sys/un.h>
#include <unistd.h>

#define MOST (64 * 1024)            /* bytes of one request: paths only, never a text */

static int FD = -1;
static ServeAsked ASKED;
static struct sockaddr_un AT = { .sun_family = AF_UNIX };

static void put_all(int fd, const char *s, size_t n)
{
    while (n) {
        ssize_t k = send(fd, s, n, MSG_NOSIGNAL);
        if (k < 0 && errno == EINTR)
            continue;
        if (k <= 0)
            return;
        s += k;
        n -= (size_t) k;
    }
}

static void asked(SxApp *app, void *data)
{
    (void) app, (void) data;
    int fd = accept4(FD, NULL, NULL, SOCK_CLOEXEC);
    if (fd < 0)
        return;
    struct ucred who;
    socklen_t wl = sizeof who;
    struct timeval tv = { 1, 0 };
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
    char *b = malloc(MOST);
    size_t n = 0;
    if (b && getsockopt(fd, SOL_SOCKET, SO_PEERCRED, &who, &wl) == 0 && who.uid == getuid()) {
        while (n + 1 < MOST) {
            ssize_t k = recv(fd, b + n, MOST - 1 - n, 0);
            if (k < 0 && errno == EINTR)
                continue;
            if (k <= 0)
                break;
            n += (size_t) k;
            if (memchr(b + n - k, '\n', (size_t) k))
                break;
        }
        b[n] = 0;
        SxJson *j = sx_json_parse(b, (size_t) -1, NULL);
        if (j) {
            int ok = 0;
            char *answer = ASKED(j, &ok);
            put_all(fd, ok ? "1" : "0", 1);
            if (answer)
                put_all(fd, answer, strlen(answer));
            free(answer);
            sx_json_free(j);
        }
    }
    free(b);
    close(fd);
}

int serve_start(SxApp *app, ServeAsked a)
{
    char name[48];
    if (FD >= 0)
        return 1;
    snprintf(name, sizeof name, "slynxedit-%d.sock", (int) getpid());
    if (!sx_runtime_path(AT.sun_path, sizeof AT.sun_path, name))
        return 0;
    unlink(AT.sun_path);                /* of an earlier one with this pid */
    int fd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
    if (fd < 0)
        return 0;
    mode_t was = umask(0177);
    int ok = bind(fd, (struct sockaddr *) &AT, sizeof AT) == 0 && listen(fd, 8) == 0;
    umask(was);
    ASKED = a;
    FD = fd;
    if (ok && sx_watch(app, fd, asked, NULL))
        return 1;
    close(fd);
    FD = -1;
    unlink(AT.sun_path);
    return 0;
}

void serve_stop(void)
{
    if (FD < 0)
        return;
    close(FD);
    FD = -1;
    unlink(AT.sun_path);
}
