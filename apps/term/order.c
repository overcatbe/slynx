/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* Direct input socket for slynxterm: $XDG_RUNTIME_DIR/slynxterm/<pid>.sock (mode 0600).
 * Accepts UTF-8 text from AIchatSX (SO_PEERCRED UID, and its program is the aichatsx beside this slynxterm)
 * and hands it to slynxterm's PTY input handler as if typed by the user. */
#define _GNU_SOURCE
#include "slynx.h"
#include <errno.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <sys/un.h>
#include <unistd.h>

#define ORDER_MAX (64 * 1024)

static int SOCK_FD = -1;
static char SOCK_PATH[108];
static int (*INJECT)(const char *text, size_t len);

/* a program's file; 1, 2 replaced since it started (an update), 0 unknown */
static int exe_of(const char *link, char exe[PATH_MAX])
{
    ssize_t n = readlink(link, exe, PATH_MAX - 1);
    if (n <= 0)
        return 0;
    exe[n] = 0;
    if (n > 10 && !strcmp(exe + n - 10, " (deleted)")) {
        exe[n - 10] = 0;
        return 2;
    }
    return 1;
}

/* the aichatsx installed beside us, not any program of that name */
static int peer_is_aichatsx(int pid)
{
    char link[64], exe[PATH_MAX], own[PATH_MAX], want[PATH_MAX + 16];
    struct stat a, b;
    snprintf(link, sizeof link, "/proc/%d/exe", pid);
    int is = pid > 0 ? exe_of(link, exe) : 0;
    if (!is || !exe_of("/proc/self/exe", own))
        return 0;
    snprintf(want, sizeof want, "%.*s/aichatsx", (int) (strrchr(own, '/') - own), own);
    if (is == 2)
        return !strcmp(exe, want);
    return stat(link, &a) == 0 && stat(want, &b) == 0 && a.st_dev == b.st_dev && a.st_ino == b.st_ino;
}

static void on_order_accept(SxApp *app, void *data)
{
    (void) app; (void) data;
    int fd = accept4(SOCK_FD, NULL, NULL, SOCK_CLOEXEC);
    if (fd < 0)
        return;
    struct timeval tv = { 1, 0 };
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
    struct ucred who;
    socklen_t wl = sizeof who;
    char ok = '0';
    if (getsockopt(fd, SOL_SOCKET, SO_PEERCRED, &who, &wl) == 0 &&
        who.uid == getuid() && peer_is_aichatsx((int) who.pid)) {
        char *buf = malloc(ORDER_MAX + 1);
        if (buf) {
            size_t len = 0;
            while (len < ORDER_MAX) {
                ssize_t k = recv(fd, buf + len, ORDER_MAX - len, 0);
                if (k < 0 && errno == EINTR)
                    continue;
                if (k <= 0)
                    break;
                len += (size_t) k;
            }
            buf[len] = 0;
            if (len > 0 && INJECT && INJECT(buf, len))
                ok = '1';
            free(buf);
        }
    }
    (void) send(fd, &ok, 1, MSG_NOSIGNAL);
    close(fd);
}

void term_order_start(SxApp *app, int (*inject)(const char *text, size_t len))
{
    char dir[96];
    if (!sx_runtime_path(dir, sizeof dir, "slynxterm"))
        return;
    mkdir(dir, 0700);
    struct stat st;
    if (stat(dir, &st) != 0 || !S_ISDIR(st.st_mode) || st.st_uid != getuid())
        return;
    struct sockaddr_un at = { .sun_family = AF_UNIX };
    if (snprintf(at.sun_path, sizeof at.sun_path, "%s/%d.sock", dir, (int) getpid()) >= (int) sizeof at.sun_path)
        return;
    unlink(at.sun_path);
    int fd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
    if (fd < 0)
        return;
    mode_t was = umask(0177);
    int ok = bind(fd, (struct sockaddr *) &at, sizeof at) == 0 && listen(fd, 8) == 0;
    umask(was);
    if (!ok || !sx_watch(app, fd, on_order_accept, NULL)) {
        close(fd);
        unlink(at.sun_path);
        return;
    }
    SOCK_FD = fd;
    snprintf(SOCK_PATH, sizeof SOCK_PATH, "%s", at.sun_path);
    INJECT = inject;
}

void term_order_stop(SxApp *app)
{
    if (SOCK_FD >= 0) {
        sx_unwatch(app, SOCK_FD);
        close(SOCK_FD);
        SOCK_FD = -1;
    }
    if (*SOCK_PATH) {
        unlink(SOCK_PATH);
        SOCK_PATH[0] = 0;
    }
    INJECT = NULL;
}
