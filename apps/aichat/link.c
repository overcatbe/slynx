/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* Pull-only cross-machine link: each AIchatSX GUI spawns "ssh <peer> aichatsx --stream" and reads
 * remote events straight from its own child pipe. No process can push remote lines or orders into
 * the local socket. */
#define _GNU_SOURCE
#include "link.h"
#include "hub.h"
#include "remote.h"
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/wait.h>
#include <unistd.h>

#define AGAIN_MS 20000
#define MAX_PC 16
#define MAX_SUB 8
#define MAX_LINE (256 * 1024)
#define FAR "aichatsx --stream"

typedef struct {
    char name[64];
    pid_t ssh;
    int in, out;
    int up;
    int timer;
    char *buf;
    size_t len, cap;
} Pc;

static Pc PC[MAX_PC];
static int N_PC;
static int SUB[MAX_SUB];
static int N_SUB;
static SxApp *APP;
static void (*CHANGED)(void);
static void (*GOT)(const char *peer, const char *json);
static void (*SUBSCRIBED)(void);

const char *link_here(void)
{
    static char h[65];
    if (!*h) {
        gethostname(h, sizeof h - 1);
        h[strcspn(h, ".")] = 0;
        if (!*h)
            snprintf(h, sizeof h, "local");
    }
    return h;
}

static void again(SxApp *a, void *data);

static void drop(Pc *p)
{
    int was = p->up;
    if (p->timer)
        sx_after_cancel(APP, p->timer), p->timer = 0;
    if (p->out >= 0)
        sx_unwatch(APP, p->out), close(p->out);
    if (p->in >= 0)
        close(p->in);
    if (p->ssh > 0) {
        kill(p->ssh, SIGTERM);
        waitpid(p->ssh, NULL, 0);
    }
    free(p->buf);
    p->buf = NULL;
    p->len = p->cap = 0;
    p->in = p->out = -1;
    p->ssh = 0;
    p->up = 0;
    if (was && GOT)
        GOT(p->name, NULL);
    if (was && CHANGED)
        CHANGED();
}

static void heard(SxApp *a, void *data)
{
    Pc *p = data;
    if (p->cap - p->len < 4096) {
        size_t want = p->cap ? p->cap * 2 : 8192;
        if (want > MAX_LINE) {
            drop(p);
            p->timer = sx_after(a, AGAIN_MS, again, p);
            return;
        }
        char *more = realloc(p->buf, want);
        if (!more) {
            drop(p);
            p->timer = sx_after(a, AGAIN_MS, again, p);
            return;
        }
        p->buf = more;
        p->cap = want;
    }
    ssize_t k = read(p->out, p->buf + p->len, p->cap - p->len - 1);
    if (k < 0 && (errno == EINTR || errno == EAGAIN))
        return;
    if (k <= 0) {
        drop(p);
        p->timer = sx_after(a, AGAIN_MS, again, p);
        return;
    }
    p->len += (size_t) k;
    p->buf[p->len] = 0;
    for (char *e; (e = memchr(p->buf, '\n', p->len));) {
        *e = 0;
        if (!p->up && !strcmp(p->buf, "up")) {
            p->up = 1;
            if (CHANGED)
                CHANGED();
        } else if (p->up && *p->buf && GOT) {
            GOT(p->name, p->buf);
        }
        size_t used = (size_t) (e + 1 - p->buf);
        p->len -= used;
        memmove(p->buf, e + 1, p->len + 1);
    }
}

static void again(SxApp *a, void *data)
{
    Pc *p = data;
    p->timer = 0;
    if (!sx_setting_bool("aichat", "link", 1))
        return;
    int in[2], out[2];
    if (pipe2(in, O_CLOEXEC))
        return;
    if (pipe2(out, O_CLOEXEC)) {
        close(in[0]), close(in[1]);
        return;
    }
    p->ssh = fork();
    if (p->ssh == 0) {
        int nul = open("/dev/null", O_WRONLY);
        dup2(in[0], 0);
        dup2(out[1], 1);
        if (nul >= 0) {
            dup2(nul, 2);
            if (nul > 2)
                close(nul);
        }
        signal(SIGPIPE, SIG_DFL);
        execlp("ssh", "ssh", "-T", "-o", "BatchMode=yes", "-o", "ConnectTimeout=5",
               "-o", "ServerAliveInterval=15", "-o", "ServerAliveCountMax=2",
               "--", p->name, FAR, (char *) NULL);
        _exit(127);
    }
    close(in[0]), close(out[1]);
    p->in = in[1];
    p->out = out[0];
    fcntl(p->out, F_SETFL, O_NONBLOCK);
    if (p->ssh < 0 || !sx_watch(a, p->out, heard, p)) {
        drop(p);
        p->timer = sx_after(a, AGAIN_MS, again, p);
    }
}

/* ---- subscribers (remote GUIs pulling from this GUI via aichatsx --stream) ---- */
static void sub_drop(int idx)
{
    int fd = SUB[idx];
    if (APP)
        sx_unwatch(APP, fd);
    close(fd);
    SUB[idx] = SUB[--N_SUB];
}

static void sub_ready(SxApp *a, void *data)
{
    (void) a;
    int fd = (int) (intptr_t) data;
    char b[64];
    ssize_t k = recv(fd, b, sizeof b, 0);
    if (k < 0 && (errno == EINTR || errno == EAGAIN))
        return;
    if (k <= 0) {
        for (int i = 0; i < N_SUB; i++)
            if (SUB[i] == fd) {
                sub_drop(i);
                return;
            }
    }
}

int link_subscribe(int fd)
{
    if (!APP || N_SUB >= MAX_SUB || !sx_setting_bool("aichat", "link", 1))
        return 0;
    fcntl(fd, F_SETFL, O_NONBLOCK);
    if (send(fd, "up\n", 3, MSG_NOSIGNAL) != 3)
        return 0;
    if (!sx_watch(APP, fd, sub_ready, (void *) (intptr_t) fd))
        return 0;
    SUB[N_SUB++] = fd;
    if (SUBSCRIBED)
        SUBSCRIBED();
    return 1;
}

void link_reload(void)
{
    if (!APP)
        return;
    for (int i = 0; i < N_PC; i++)
        drop(&PC[i]);
    N_PC = 0;
    if (!sx_setting_bool("aichat", "link", 1)) {
        while (N_SUB)
            sub_drop(N_SUB - 1);
        if (CHANGED)
            CHANGED();
        return;
    }
    char hosts[MAX_PC][64];
    int n = remote_machines(hosts, MAX_PC);
    const char *here = link_here();
    for (int i = 0; i < n && N_PC < MAX_PC; i++) {
        if (!*hosts[i] || !strcmp(hosts[i], here))
            continue;
        Pc *p = &PC[N_PC++];
        memset(p, 0, sizeof *p);
        snprintf(p->name, sizeof p->name, "%.63s", hosts[i]);
        p->in = p->out = -1;
        again(APP, p);
    }
    if (CHANGED)
        CHANGED();
}

void link_start(SxApp *app, void (*changed)(void), void (*got)(const char *peer, const char *json),
                void (*subscribed)(void))
{
    APP = app;
    CHANGED = changed;
    GOT = got;
    SUBSCRIBED = subscribed;
    signal(SIGPIPE, SIG_IGN);
    link_reload();
}

int link_heard(void)
{
    return N_SUB;
}

void link_send(SxJson *line)
{
    if (!N_SUB) {
        sx_json_free(line);
        return;
    }
    char *s = sx_json_write(line, 0), *l = NULL;
    int n = s ? asprintf(&l, "%s\n", s) : -1;
    for (int i = N_SUB - 1; i >= 0 && n > 0; i--)
        if (send(SUB[i], l, (size_t) n, MSG_NOSIGNAL) != n)
            sub_drop(i);
    free(l);
    free(s);
    sx_json_free(line);
}

int link_up(char *out, size_t n)
{
    int up = 0;
    size_t k = 0;
    if (n)
        *out = 0;
    for (int i = 0; i < N_PC; i++)
        if (PC[i].up && k + 1 < n) {
            int r = snprintf(out + k, n - k, "%s%s", up++ ? ", " : "", PC[i].name);
            k = r > 0 && k + (size_t) r < n ? k + (size_t) r : n - 1;
        }
    return up;
}

void link_stop(void)
{
    CHANGED = NULL;
    GOT = NULL;
    SUBSCRIBED = NULL;
    while (N_SUB)
        sub_drop(N_SUB - 1);
    for (int i = 0; i < N_PC; i++)
        drop(&PC[i]);
    N_PC = 0;
}

static int write_all(int fd, const char *s, size_t n)
{
    while (n) {
        ssize_t k = write(fd, s, n);
        if (k < 0 && errno == EINTR)
            continue;
        if (k <= 0)
            return 0;
        s += k;
        n -= (size_t) k;
    }
    return 1;
}

int link_stream(void)
{
    int sock = hub_stream_open(), got = 0;
    if (sock < 0)
        return 3;
    char buf[4096];
    for (;;) {
        struct pollfd p[2] = { { sock, POLLIN, 0 }, { 0, POLLIN, 0 } };
        int r = poll(p, 2, -1);
        if (r < 0) {
            if (errno == EINTR)
                continue;
            break;
        }
        if (p[0].revents & (POLLIN | POLLHUP | POLLERR)) {
            ssize_t k = recv(sock, buf, sizeof buf, 0);
            if (k <= 0 || !write_all(1, buf, (size_t) k))
                break;
            got = 1;
        }
        if (p[1].revents & (POLLIN | POLLHUP | POLLERR)) {
            ssize_t k = read(0, buf, sizeof buf);
            if (k <= 0)
                break;
        }
    }
    close(sock);
    return got ? 0 : 1;
}
