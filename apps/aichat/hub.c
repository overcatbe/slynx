/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
#define _GNU_SOURCE
#include "hub.h"
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <sys/un.h>
#include <unistd.h>

#define MOST (256 * 1024)           /* bytes of one request */
#define SOCK_NAME "aichatsx.sock"

static HubAsked ASKED;
static HubWait WAITED;
static HubStream STREAMED;

static int runtime(char *out, size_t n, const char *name)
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
                char *answer = ASKED(what, pid, id, sx_json_str_or(sx_json_get(j, "text"), ""), &ok);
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
    if (!runtime(at.sun_path, sizeof at.sun_path, SOCK_NAME))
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

/* Claude Code session PID from CLAUDE_CODE_MESSAGING_SOCKET */
static int claude_pid(void)
{
    const char *s = getenv("CLAUDE_CODE_MESSAGING_SOCKET"), *b = s ? strrchr(s, '/') : NULL;
    return b ? atoi(b + 1) : 0;
}

static const char *env_id(const char *override)
{
    if (override && *override)
        return override;
    const char *a = getenv("ANTIGRAVITY_CONVERSATION_ID");
    return a && *a ? a : "";
}

int hub_ask(const char *what, const char *id, const char *text, char **answer)
{
    char path[108];
    int fd = runtime(path, sizeof path, SOCK_NAME) ? reach(path, 2) : -1, done = -1;
    *answer = NULL;
    if (fd < 0)
        return -1;
    struct timeval tv = { 15, 0 };
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    SxJson *j = sx_json_new_object();
    sx_json_set(j, "do", sx_json_new_string(what));
    sx_json_set(j, "pid", sx_json_new_int(claude_pid()));
    const char *sid = env_id(id);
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
    char path[108];
    *out = NULL;
    int fd = runtime(path, sizeof path, SOCK_NAME) ? reach(path, 0) : -1;
    if (fd < 0)
        return -1;
    SxJson *j = sx_json_new_object();
    sx_json_set(j, "do", sx_json_new_string("wait"));
    const char *sid = env_id(id);
    char fallback[32];
    if (!*sid) {
        snprintf(fallback, sizeof fallback, "pid-%d", (int) getppid());
        sid = fallback;
    }
    sx_json_set(j, "id", sx_json_new_string(sid));
    sx_json_set(j, "name", sx_json_new_string(name && *name ? name : "Gemini"));
    sx_json_set(j, "pid", sx_json_new_int((int) getppid()));
    char *line = sx_json_write(j, 0);
    int ok = line && put_all(fd, line, strlen(line)) && put_all(fd, "\n", 1);
    free(line);
    sx_json_free(j);
    if (!ok) {
        close(fd);
        return -1;
    }
    char *got = take(fd, 0);
    close(fd);
    if (got && *got) {
        *out = got;
        return 1;
    }
    free(got);
    return 0;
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

int hub_stream_open(void)
{
    char path[108];
    int fd = runtime(path, sizeof path, SOCK_NAME) ? reach(path, 2) : -1;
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

int hub_inbox(int pid, char *out, size_t n)
{
    char name[64];
    struct stat st;
    snprintf(name, sizeof name, "cc-socks/%d.sock", pid);
    if (runtime(out, n, name) && stat(out, &st) == 0 && S_ISSOCK(st.st_mode))
        return 1;
    return snprintf(out, n, "/tmp/cc-socks-%u/%d.sock", (unsigned) getuid(), pid) < (int) n && stat(out, &st) == 0 &&
           S_ISSOCK(st.st_mode) && st.st_uid == getuid();
}

int hub_deliver(int pid, const char *text)
{
    char path[108];
    int fd = hub_inbox(pid, path, sizeof path) ? reach(path, 2) : -1;
    if (fd < 0)
        return 0;
    SxJson *j = sx_json_new_object(), *m = sx_json_new_object();
    sx_json_set(m, "role", sx_json_new_string("user"));
    sx_json_set(m, "content", sx_json_new_string(text));
    sx_json_set(j, "type", sx_json_new_string("user"));
    sx_json_set(j, "message", m);
    char *line = sx_json_write(j, 0);
    int ok = line && put_all(fd, line, strlen(line)) && put_all(fd, "\n", 1);
    free(line);
    sx_json_free(j);
    close(fd);
    return ok;
}
