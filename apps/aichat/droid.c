/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
#define _GNU_SOURCE
#include "droid.h"
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/prctl.h>
#include <sys/socket.h>
#include <sys/wait.h>
#include <unistd.h>

#define MOST_IN (64 * 1024)             /* a line from the phone */
#define MOST_OUT (8 * 1024 * 1024)      /* waiting to go out: it hangs, away with it */
#define AGAIN_MS 5000
#define MOST_ON 8

static SxApp *APP;
static void (*HELLO)(void);
static void (*GOT)(const SxJson *j);
static char PROGRAM[PATH_MAX];
static char ON[200];                    /* the interfaces it listens on (droid-on), "" every WireGuard one */
static int FD = -1, TIMER, FLUSH;
static pid_t PID;
static char *OUT, IN[MOST_IN];
static size_t OUT_N, IN_N;

static void again(SxApp *a, void *d);

int droid_on(void) { return FD >= 0; }

/* reaped here: it gets a second to end by itself */
static void ended(void)
{
    if (FD >= 0) {
        sx_unwatch(APP, FD);
        close(FD);
    }
    FD = -1;
    if (PID > 0) {
        int gone = 0;
        kill(PID, SIGTERM);
        for (int i = 0; i < 20 && !gone; i++) {
            gone = waitpid(PID, NULL, WNOHANG) != 0;
            if (!gone)
                usleep(50000);
        }
        if (!gone) {
            kill(PID, SIGKILL);
            waitpid(PID, NULL, 0);
        }
    }
    PID = 0;
    free(OUT);
    OUT = NULL;
    OUT_N = IN_N = 0;
}

static void lost(void)
{
    ended();
    if (!TIMER)
        TIMER = sx_after(APP, AGAIN_MS, again, NULL);
}

static void flush_later(SxApp *a, void *d);

static void flush(void)
{
    size_t at = 0;
    while (FD >= 0 && at < OUT_N) {
        ssize_t k = send(FD, OUT + at, OUT_N - at, MSG_NOSIGNAL | MSG_DONTWAIT);
        if (k < 0 && errno == EINTR)
            continue;
        if (k < 0 && (errno == EAGAIN || errno == EWOULDBLOCK))
            break;
        if (k <= 0) {
            lost();
            return;
        }
        at += (size_t) k;
    }
    if (at)
        memmove(OUT, OUT + at, OUT_N -= at);
    if (OUT_N && !FLUSH)
        FLUSH = sx_after(APP, 40, flush_later, NULL);
}

static void flush_later(SxApp *a, void *d)
{
    (void) a, (void) d;
    FLUSH = 0;
    flush();
}

void droid_send(SxJson *j)
{
    char *s = FD >= 0 ? sx_json_write(j, 0) : NULL;
    sx_json_free(j);
    if (!s)
        return;
    size_t k = strlen(s);
    char *more = OUT_N + k + 1 <= MOST_OUT ? realloc(OUT, OUT_N + k + 1) : NULL;
    if (!more) {
        free(s);
        lost();
        return;
    }
    OUT = more;
    memcpy(OUT + OUT_N, s, k);
    OUT[OUT_N + k] = '\n';
    OUT_N += k + 1;
    free(s);
    flush();
}

static void ready(SxApp *a, void *d)
{
    (void) a, (void) d;
    ssize_t k = recv(FD, IN + IN_N, sizeof IN - IN_N, MSG_DONTWAIT);
    if (k < 0 && (errno == EINTR || errno == EAGAIN || errno == EWOULDBLOCK))
        return;
    if (k <= 0) {
        lost();
        return;
    }
    IN_N += (size_t) k;
    size_t from = 0;
    for (char *e; FD >= 0 && (e = memchr(IN + from, '\n', IN_N - from)); ) {
        SxJson *j = sx_json_parse(IN + from, (size_t) (e - (IN + from)), NULL);
        from = (size_t) (e - IN) + 1;
        if (j)
            GOT(j);
        sx_json_free(j);
    }
    if (FD < 0)                             /* lost while answering */
        return;
    memmove(IN, IN + from, IN_N -= from);
    if (IN_N == sizeof IN)                  /* no line is that long */
        lost();
}

static void begin(void)
{
    int sv[2];
    static char names[sizeof ON];
    char *argv[2 + 2 * MOST_ON + 1] = { "slynxdroid", "--serve" }, *save = NULL;
    int n = 2;
    snprintf(ON, sizeof ON, "%s", sx_setting_get("aichat", "droid-on") ? sx_setting_get("aichat", "droid-on") : "");
    snprintf(names, sizeof names, "%s", ON);
    for (char *w = strtok_r(names, " ,\t", &save); w && n < 2 + 2 * MOST_ON; w = strtok_r(NULL, " ,\t", &save))
        if (*w != '-' && strlen(w) < 16)
            argv[n++] = "--on", argv[n++] = w;
    if (n == 2 && *ON)                      /* named, but none of them can be one: not all instead */
        return;
    if (access(PROGRAM, X_OK) != 0 || socketpair(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0, sv) != 0)
        return;
    pid_t me = getpid();
    PID = fork();
    if (PID == 0) {
        prctl(PR_SET_PDEATHSIG, SIGTERM);
        if (getppid() != me)
            _exit(0);
        int nul = open("/dev/null", O_RDWR);
        if (nul >= 0)
            dup2(nul, 0), dup2(nul, 1);
        if (sv[1] == 3)
            fcntl(3, F_SETFD, 0);
        else
            dup2(sv[1], 3);
        sx_close_from(4);
        execv(PROGRAM, argv);
        _exit(127);
    }
    close(sv[1]);
    FD = sv[0];
    if (PID < 0 || !sx_watch(APP, FD, ready, NULL)) {
        if (PID < 0)
            PID = 0;
        lost();
        return;
    }
    HELLO();
}

static void again(SxApp *a, void *d)
{
    (void) a, (void) d;
    TIMER = 0;
    if (FD < 0 && sx_setting_bool("aichat", "droid", 0))
        begin();
}

void droid_reload(void)
{
    int on = sx_setting_bool("aichat", "droid", 0);
    const char *where = sx_setting_get("aichat", "droid-on");
    if (FD >= 0 && (!on || strcmp(ON, where ? where : "")))
        ended();
    if (on && FD < 0) {
        if (TIMER)
            sx_after_cancel(APP, TIMER), TIMER = 0;
        begin();
    }
}

void droid_start(SxApp *app, const char *self, void (*hello)(void), void (*got)(const SxJson *j))
{
    const char *slash = strrchr(self, '/');
    APP = app, HELLO = hello, GOT = got;
    if (!slash || (size_t) snprintf(PROGRAM, sizeof PROGRAM, "%.*s/slynxdroid", (int) (slash - self), self) >= sizeof PROGRAM)
        *PROGRAM = 0;
    droid_reload();
}

void droid_stop(void)
{
    if (APP)
        ended();
}
