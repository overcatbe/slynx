/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
#define _GNU_SOURCE
#include "hub.h"
#include <dirent.h>
#include <errno.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/prctl.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <sys/un.h>
#include <unistd.h>

#define MOST (256 * 1024)           /* bytes of one request */
static char SOCK_NAME[48] = "aichatsx.sock";
static int CODE_KEY;

static HubAsked ASKED;
static HubWait WAITED;
static HubStream STREAMED;

static int reach(const char *path, int timeout_s)
{
    struct sockaddr_un a = { .sun_family = AF_UNIX };
    if (strlen(path) >= sizeof a.sun_path)
        return -1;
    memcpy(a.sun_path, path, strlen(path) + 1);
    int fd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
    if (fd < 0)
        return -1;
    if (timeout_s > 0) {
        struct timeval tv = { timeout_s, 0 };
        setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
        setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    }
    if (connect(fd, (struct sockaddr *) &a, sizeof a) == 0)
        return fd;
    close(fd);
    return -1;
}

static int put_all(int fd, const char *s, size_t n)
{
    while (n) {
        ssize_t k = send(fd, s, n, MSG_NOSIGNAL);
        if (k < 0 && errno == EINTR)
            continue;
        if (k <= 0)
            return 0;
        s += k;
        n -= (size_t) k;
    }
    return 1;
}

/* until a newline or EOF; malloc'd, NULL: nothing or too large */
static char *take(int fd, int to_newline)
{
    size_t n = 0, cap = 4096;
    char *b = malloc(cap);
    for (ssize_t k; b;) {
        if (n + 1 == cap) {
            char *more = cap < MOST ? realloc(b, cap *= 2) : NULL;
            if (!more) {
                free(b);
                return NULL;
            }
            b = more;
        }
        k = recv(fd, b + n, cap - 1 - n, 0);
        if (k < 0 && errno == EINTR)
            continue;
        if (k <= 0)
            break;
        n += (size_t) k;
        if (to_newline && memchr(b + n - k, '\n', (size_t) k))
            break;
    }
    if (b)
        b[n] = 0;
    return b;
}

int hub_parent(int pid)
{
    char path[64], line[512];
    int up = 0;
    snprintf(path, sizeof path, "/proc/%d/stat", pid);
    FILE *f = fopen(path, "re");
    if (f && fgets(line, sizeof line, f)) {
        char *e = strrchr(line, ')');
        if (!e || sscanf(e + 1, " %*c %d", &up) != 1)
            up = 0;
    }
    if (f)
        fclose(f);
    return up;
}

/* started by sshd: aichatsx --stream, read-only feed for another PC's window */
static int below_sshd(int pid)
{
    for (int i = 0; pid > 1 && i < 12; i++, pid = hub_parent(pid)) {
        char path[64], name[32] = "";
        snprintf(path, sizeof path, "/proc/%d/comm", pid);
        FILE *f = fopen(path, "re");
        if (f && !fgets(name, sizeof name, f))
            *name = 0;
        if (f)
            fclose(f);
        if (!strncmp(name, "sshd", 4))
            return 1;
    }
    return 0;
}

static void asked(SxApp *app, void *data)
{
    (void) app;
    int fd = accept4(*(int *) data, NULL, NULL, SOCK_CLOEXEC);
    if (fd < 0)
        return;
    struct ucred who;
    socklen_t wl = sizeof who;
    struct timeval tv = { 1, 0 };
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
    int keep = 0;
    if (getsockopt(fd, SOL_SOCKET, SO_PEERCRED, &who, &wl) == 0 && who.uid == getuid()) {
        char *line = take(fd, 1);
        SxJson *j = line ? sx_json_parse(line, (size_t) -1, NULL) : NULL;
        if (j) {
            const char *what = sx_json_str_or(sx_json_get(j, "do"), "");
            const char *id = sx_json_str_or(sx_json_get(j, "id"), "");
            int pid = (int) sx_json_int(sx_json_get(j, "pid"), 0);
            if (!strcmp(what, "wait") && WAITED) {
                struct timeval no_tv = { 0, 0 };
                setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &no_tv, sizeof no_tv);
                setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &no_tv, sizeof no_tv);
                const char *name = sx_json_str_or(sx_json_get(j, "name"), "");
                keep = WAITED(fd, id, name, pid > 0 ? pid : (int) who.pid);
            } else if (!strcmp(what, "stream")) {
                if (STREAMED && below_sshd(who.pid)) {
                    struct timeval no_tv = { 0, 0 };
                    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &no_tv, sizeof no_tv);
                    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &no_tv, sizeof no_tv);
                    keep = STREAMED(fd);
                }
            } else {
                int ok = 0;
                char *answer = ASKED(what, id, sx_json_str_or(sx_json_get(j, "text"), ""), &ok);
                put_all(fd, ok ? "1" : "0", 1);
                if (answer)
                    put_all(fd, answer, strlen(answer));
                free(answer);
            }
            sx_json_free(j);
        }
        free(line);
    }
    if (!keep)
        close(fd);
}

int hub_listen(SxApp *app, HubAsked a, HubWait w, HubStream s)
{
    static int fd;
    struct sockaddr_un at = { .sun_family = AF_UNIX };
    if (!sx_runtime_path(at.sun_path, sizeof at.sun_path, SOCK_NAME))
        return 0;
    int there = reach(at.sun_path, 2);
    if (there >= 0) {
        close(there);
        return 0;
    }
    unlink(at.sun_path);
    fd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
    if (fd < 0)
        return 0;
    mode_t was = umask(0177);
    int ok = bind(fd, (struct sockaddr *) &at, sizeof at) == 0 && listen(fd, 16) == 0;
    umask(was);
    ASKED = a;
    WAITED = w;
    STREAMED = s;
    return ok && sx_watch(app, fd, asked, &fd);
}

/* the agent's own process: above the shells and helpers it starts for one command. In a terminal without an
 * agent that would be the terminal, shared by all its windows: the uppermost shell then */
static int agent_pid(void)
{
    static const char *const SHORT[] = { "sh", "bash", "dash", "zsh", "ksh", "mksh", "fish", "tcsh", "csh", "busybox", "env",
                                         "timeout", "nohup", "setsid", "nice", "stdbuf" };
    int pid = (int) getppid(), last = pid, tty = 0;
    for (int hops = 0; pid > 1 && hops < 20; hops++) {
        char path[64], line[512] = "", *e;
        int up = 0, t = 0, is = 0;
        snprintf(path, sizeof path, "/proc/%d/stat", pid);
        FILE *f = fopen(path, "re");
        if (f && !fgets(line, sizeof line, f))
            *line = 0;
        if (f)
            fclose(f);
        char *name = strchr(line, '(');
        if (!name || !(e = strrchr(line, ')')) || sscanf(e + 1, " %*c %d %*d %*d %d", &up, &t) != 2)
            return last;
        *e = 0;
        for (size_t i = 0; i < sizeof SHORT / sizeof SHORT[0]; i++)
            is |= !strcmp(name + 1, SHORT[i]);
        if (!is)
            return tty && t != tty ? last : pid;
        tty = t;
        last = pid;
        pid = up;
    }
    return last;
}

/* Session ID: explicit --id, else $AICHATSX_ID, else $ANTIGRAVITY_CONVERSATION_ID,
 * else the enclosing slynxterm PID ("term-<pid>"), else the agent's ("pid-<pid>"). */
static const char *resolve_id(const char *override, char *buf, size_t n)
{
    if (override && *override)
        return override;
    const char *v = getenv("AICHATSX_ID");
    if (v && *v)
        return v;
    v = getenv("ANTIGRAVITY_CONVERSATION_ID");
    if (v && *v)
        return v;
    int tp = hub_term_for((int) getpid());
    if (tp > 0) {
        snprintf(buf, n, "term-%d", tp);
        return buf;
    }
    snprintf(buf, n, "pid-%d", agent_pid());
    return buf;
}

void hub_code(int key)
{
    CODE_KEY = key;
    snprintf(SOCK_NAME, sizeof SOCK_NAME, "aichatsx-code-%d.sock", key);
}

int hub_editor(SxJson *ask, char **answer)
{
    char path[108], name[48];
    snprintf(name, sizeof name, "slynxedit-%d.sock", CODE_KEY);
    int fd = CODE_KEY && sx_runtime_path(path, sizeof path, name) ? reach(path, 2) : -1, done = -1;
    char *line = fd >= 0 ? sx_json_write(ask, 0) : NULL;
    *answer = NULL;
    if (line && put_all(fd, line, strlen(line)) && put_all(fd, "\n", 1)) {
        char *got = take(fd, 0);
        if (got && *got) {
            done = *got == '1';
            *answer = strdup(got + 1);
        }
        free(got);
    }
    free(line);
    sx_json_free(ask);
    if (fd >= 0)
        close(fd);
    return done;
}

int hub_ask(const char *what, const char *id, const char *text, char **answer)
{
    char path[108], idbuf[48];
    int fd = sx_runtime_path(path, sizeof path, SOCK_NAME) ? reach(path, 2) : -1, done = -1;
    *answer = NULL;
    if (fd < 0)
        return -1;
    struct timeval tv = { 15, 0 };
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    SxJson *j = sx_json_new_object();
    sx_json_set(j, "do", sx_json_new_string(what));
    const char *sid = resolve_id(id, idbuf, sizeof idbuf);
    if (*sid)
        sx_json_set(j, "id", sx_json_new_string(sid));
    sx_json_set(j, "text", sx_json_new_string(text ? text : ""));
    char *line = sx_json_write(j, 0);
    if (line && put_all(fd, line, strlen(line)) && put_all(fd, "\n", 1)) {
        char *got = take(fd, 0);
        if (got && *got) {
            done = *got == '1';
            *answer = strdup(got + 1);
        }
        free(got);
    }
    free(line);
    sx_json_free(j);
    close(fd);
    return done < 0 ? -2 : done;
}

int hub_wait(const char *id, const char *name, char **out)
{
    char path[108], idbuf[48];
    *out = NULL;
    pid_t parent = getppid();
    prctl(PR_SET_PDEATHSIG, SIGTERM);
    if (getppid() != parent)
        return -1;
    int term_pid = hub_term_for((int) getpid());
    const char *sid = resolve_id(id, idbuf, sizeof idbuf);
    for (;;) {
        if (getppid() != parent || (parent > 1 && kill(parent, 0) != 0))
            return -1;
        if (term_pid > 0 && kill(term_pid, 0) != 0)
            return -1;
        if (CODE_KEY && kill(CODE_KEY, 0) != 0)
            return 2;
        int fd = sx_runtime_path(path, sizeof path, SOCK_NAME) ? reach(path, 0) : -1;
        if (fd >= 0) {
            SxJson *j = sx_json_new_object();
            sx_json_set(j, "do", sx_json_new_string("wait"));
            sx_json_set(j, "id", sx_json_new_string(sid));
            sx_json_set(j, "name", sx_json_new_string(name && *name ? name : ""));
            sx_json_set(j, "pid", sx_json_new_int((int) parent));
            char *line = sx_json_write(j, 0);
            int ok = line && put_all(fd, line, strlen(line)) && put_all(fd, "\n", 1);
            free(line);
            sx_json_free(j);
            if (ok) {
                char *got = take(fd, 0);
                close(fd);
                if (got && got[0] == '\x04') {
                    free(got);
                    return 0;
                }
                if (got && *got) {
                    *out = got;
                    return 1;
                }
                free(got);
            } else {
                close(fd);
            }
        }
        sleep(2);
    }
}

void hub_gone(void)
{
    char path[108];
    if (CODE_KEY && sx_runtime_path(path, sizeof path, SOCK_NAME))
        unlink(path);
}

int hub_wait_push(SxApp *app, int *fd, const char *text)
{
    if (!fd || *fd < 0)
        return 0;
    int f = *fd;
    *fd = -1;
    sx_unwatch(app, f);
    struct timeval tv = { 2, 0 };
    setsockopt(f, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
    int ok = put_all(f, text, strlen(text));
    close(f);
    return ok;
}

void hub_wait_stop(SxApp *app, int *fd)
{
    if (!fd || *fd < 0)
        return;
    int f = *fd;
    *fd = -1;
    sx_unwatch(app, f);
    struct timeval tv = { 1, 0 };
    setsockopt(f, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
    (void) put_all(f, "\x04", 1);
    close(f);
}

int hub_stream_open(void)
{
    char path[108];
    int fd = sx_runtime_path(path, sizeof path, SOCK_NAME) ? reach(path, 2) : -1;
    if (fd < 0)
        return -1;
    static const char REQ[] = "{\"do\":\"stream\"}\n";
    if (!put_all(fd, REQ, sizeof REQ - 1)) {
        close(fd);
        return -1;
    }
    struct timeval no_tv = { 0, 0 };
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &no_tv, sizeof no_tv);
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &no_tv, sizeof no_tv);
    return fd;
}

static int term_sock(int term_pid, char *out, size_t n)
{
    char name[64];
    struct stat st;
    snprintf(name, sizeof name, "slynxterm/%d.sock", term_pid);
    return sx_runtime_path(out, n, name) && stat(out, &st) == 0 && S_ISSOCK(st.st_mode) && st.st_uid == getuid();
}

int hub_term_for(int pid)
{
    char path[108];
    for (int i = 0; pid > 1 && i < 24; i++, pid = hub_parent(pid))
        if (term_sock(pid, path, sizeof path))
            return pid;
    return 0;
}

int hub_terms(int *pids, int max)
{
    char dir[96], path[108];
    if (max <= 0 || !sx_runtime_path(dir, sizeof dir, "slynxterm"))
        return 0;
    DIR *d = opendir(dir);
    if (!d)
        return 0;
    int n = 0;
    struct dirent *e;
    while (n < max && (e = readdir(d))) {
        size_t l = strlen(e->d_name);
        if (l < 6 || strcmp(e->d_name + l - 5, ".sock") != 0)
            continue;
        char *end = NULL;
        long pid = strtol(e->d_name, &end, 10);
        if (!end || strcmp(end, ".sock") != 0 || pid <= 1)
            continue;
        if (!term_sock((int) pid, path, sizeof path) || kill((pid_t) pid, 0) != 0)
            continue;
        pids[n++] = (int) pid;
    }
    closedir(d);
    return n;
}

static int is_shell_name(const char *comm)
{
    static const char *const SHELLS[] = { "sh", "bash", "zsh", "fish", "dash", "ksh", "mksh", "ash",
                                          "csh", "tcsh", "login", NULL };
    if (*comm == '-')
        comm++;
    for (int i = 0; SHELLS[i]; i++)
        if (!strcmp(comm, SHELLS[i]))
            return 1;
    return 0;
}

/* Check slynxterm's foreground process group via /proc/<child>/stat tpgid.
 * Returns 1 when a non-shell program runs in the foreground, 0 when only a shell runs (or none). */
int hub_term_has_agent(int term_pid)
{
    if (term_pid <= 0)
        return 0;
    DIR *d = opendir("/proc");
    if (!d)
        return 0;
    int tpgid = 0;
    struct dirent *e;
    while ((e = readdir(d))) {
        char *end = NULL;
        long pid = strtol(e->d_name, &end, 10);
        if (!end || *end || pid <= 1)
            continue;
        char path[64], line[512];
        snprintf(path, sizeof path, "/proc/%ld/stat", pid);
        FILE *f = fopen(path, "re");
        if (!f)
            continue;
        int ppid = 0, pgrp = 0, tty = 0, fg = 0;
        if (fgets(line, sizeof line, f)) {
            char *rp = strrchr(line, ')');
            if (rp && sscanf(rp + 1, " %*c %d %d %*d %d %d", &ppid, &pgrp, &tty, &fg) == 4 &&
                ppid == term_pid && tty != 0 && fg > 0) {
                tpgid = fg;
                fclose(f);
                break;
            }
        }
        fclose(f);
    }
    closedir(d);
    if (tpgid <= 0)
        return 0;
    char cpath[64], comm[64] = "";
    snprintf(cpath, sizeof cpath, "/proc/%d/comm", tpgid);
    FILE *cf = fopen(cpath, "re");
    if (!cf)
        return 0;
    if (!fgets(comm, sizeof comm, cf))
        *comm = 0;
    fclose(cf);
    comm[strcspn(comm, "\r\n")] = 0;
    return *comm && !is_shell_name(comm);
}

int hub_term_send(int term_pid, const char *text)
{
    char path[108];
    if (term_pid <= 0 || !text || !*text || !term_sock(term_pid, path, sizeof path))
        return 0;
    int fd = reach(path, 2);
    if (fd < 0)
        return 0;
    int ok = put_all(fd, text, strlen(text)) && shutdown(fd, SHUT_WR) == 0;
    char reply = 0;
    if (ok) {
        ssize_t k;
        do {
            k = recv(fd, &reply, 1, 0);
        } while (k < 0 && errno == EINTR);
        ok = k == 1 && reply == '1';
    }
    close(fd);
    return ok;
}
