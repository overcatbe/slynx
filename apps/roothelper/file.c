/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* slynx-roothelper file-save PATH: save a single file for slynxedit over a private pipe.
 *
 * polkit runs this with auth_admin (no caching), so every new session requires the root password.
 * Once started, this helper locks onto PATH (holding its parent directory's fd) and waits on stdin
 * for SAVE commands for up to 5 minutes idle, or until stdin closes (tab or editor closed):
 *
 *   stdout:  READY\n                 once PATH and parent folder are validated
 *   stdin:   SAVE <bytes>\n<payload> atomic write beside PATH, keeping owner/group/mode
 *   stdout:  OK\n  or  ERR <msg>\n
 *
 * Symlinks, non-regular targets, relative paths, ".." components, and /proc, /sys, /dev are
 * refused. A broken or closed pipe exits immediately with no orphan process. */
#define _GNU_SOURCE
#include "roothelper.h"
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <poll.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/random.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#define MAX_FILE (64u * 1024u * 1024u)
#define IDLE_MS  (5 * 60 * 1000)
#define IO_MS    (30 * 1000)

typedef struct {
    char buf[4096];
    size_t pos, len;
} InBuf;

static long long now_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (long long) ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

static void reply_line(const char *msg)
{
    char line[256];
    int n = snprintf(line, sizeof line, "%s\n", msg);
    if (n > 0)
        rh_write_all(STDOUT_FILENO, line, (size_t) (n < (int) sizeof line ? n : (int) sizeof line - 1));
}

static int in_fill(InBuf *in, int timeout_ms)
{
    if (in->pos < in->len)
        return 1;
    long long end = now_ms() + timeout_ms;
    for (;;) {
        long long rem = end - now_ms();
        if (rem <= 0)
            return 0;
        struct pollfd pfd = { STDIN_FILENO, POLLIN, 0 };
        int r = poll(&pfd, 1, (int) rem);
        if (r < 0) {
            if (errno == EINTR)
                continue;
            return -1;
        }
        if (r == 0)
            return 0;
        ssize_t k = read(STDIN_FILENO, in->buf, sizeof in->buf);
        if (k < 0) {
            if (errno == EINTR)
                continue;
            return -1;
        }
        if (k == 0)
            return 0;
        in->pos = 0;
        in->len = (size_t) k;
        return 1;
    }
}

/* 1: line read; 0: clean EOF or idle timeout before any byte; -1: error or truncated */
static int in_line(InBuf *in, char *out, size_t max, int timeout_ms)
{
    size_t n = 0;
    for (;;) {
        int r = in_fill(in, n ? IO_MS : timeout_ms);
        if (r <= 0)
            return n == 0 && r == 0 ? 0 : -1;
        while (in->pos < in->len) {
            char c = in->buf[in->pos++];
            if (c == '\n') {
                out[n] = 0;
                return 1;
            }
            if (n + 1 >= max)
                return -1;
            out[n++] = c;
        }
    }
}

static int in_bytes(InBuf *in, char *dst, size_t total, int timeout_ms)
{
    size_t got = 0;
    while (got < total) {
        int r = in_fill(in, timeout_ms);
        if (r <= 0)
            return 0;
        size_t avail = in->len - in->pos;
        size_t take = total - got < avail ? total - got : avail;
        memcpy(dst + got, in->buf + in->pos, take);
        in->pos += take;
        got += take;
    }
    return 1;
}

static int split_path(const char *path, char *dir, size_t dir_sz, char *base, size_t base_sz)
{
    if (!path || path[0] != '/')
        return 0;
    size_t len = strlen(path);
    if (len < 2 || len >= PATH_MAX || path[len - 1] == '/')
        return 0;
    static const char *const SKIP[] = { "/proc", "/sys", "/dev" };
    for (size_t i = 0; i < sizeof SKIP / sizeof SKIP[0]; i++) {
        size_t sl = strlen(SKIP[i]);
        if (!strncmp(path, SKIP[i], sl) && (path[sl] == '/' || path[sl] == 0))
            return 0;
    }
    const char *p = path;
    while (*p) {
        while (*p == '/')
            p++;
        const char *e = p;
        while (*e && *e != '/')
            e++;
        size_t cl = (size_t) (e - p);
        if ((cl == 1 && p[0] == '.') || (cl == 2 && p[0] == '.' && p[1] == '.'))
            return 0;
        p = e;
    }
    const char *sl = strrchr(path, '/');
    if (!sl || !sl[1] || strlen(sl + 1) >= base_sz || strlen(sl + 1) > NAME_MAX)
        return 0;
    size_t dl = sl == path ? 1 : (size_t) (sl - path);
    if (dl >= dir_sz)
        return 0;
    memcpy(dir, path, dl);
    dir[dl] = 0;
    snprintf(base, base_sz, "%s", sl + 1);
    return 1;
}

static int make_temp(int dirfd, char *name, size_t name_sz)
{
    static unsigned seq;
    for (int tries = 0; tries < 32; tries++) {
        uint32_t r[2];
        if (getrandom(r, sizeof r, 0) != (ssize_t) sizeof r) {
            struct timespec ts;
            clock_gettime(CLOCK_MONOTONIC, &ts);
            r[0] = (uint32_t) ts.tv_nsec ^ (uint32_t) getpid();
            r[1] = (uint32_t) ts.tv_sec ^ ++seq;
        }
        snprintf(name, name_sz, ".slynxedit~%08x%08x", r[0], r[1]);
        int fd = openat(dirfd, name, O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC, 0600);
        if (fd >= 0)
            return fd;
        if (errno != EEXIST)
            return -1;
    }
    errno = EEXIST;
    return -1;
}

static int save_one(int dirfd, const char *base, const char *data, size_t len, char *err, size_t err_sz)
{
    struct stat st;
    int had = 0;
    if (fstatat(dirfd, base, &st, AT_SYMLINK_NOFOLLOW) == 0) {
        if (!S_ISREG(st.st_mode)) {
            snprintf(err, err_sz, "target is not a regular file");
            return 0;
        }
        had = 1;
    } else if (errno != ENOENT) {
        snprintf(err, err_sz, "%s", strerror(errno));
        return 0;
    }
    char tmp[64];
    int fd = make_temp(dirfd, tmp, sizeof tmp);
    if (fd < 0) {
        snprintf(err, err_sz, "%s", strerror(errno));
        return 0;
    }
    int ok = 1;
    if (had)
        ok = fchown(fd, st.st_uid, st.st_gid) == 0 && fchmod(fd, st.st_mode & 07777) == 0;
    else
        ok = fchmod(fd, 0644) == 0;
    if (ok && len > 0)
        ok = rh_write_all(fd, data, len);
    if (ok)
        ok = fsync(fd) == 0;
    int saved_err = ok ? 0 : errno;
    if (close(fd) != 0 && ok) {
        ok = 0;
        saved_err = errno;
    }
    if (ok && renameat(dirfd, tmp, dirfd, base) != 0) {
        ok = 0;
        saved_err = errno;
    }
    if (!ok) {
        unlinkat(dirfd, tmp, 0);
        snprintf(err, err_sz, "%s", strerror(saved_err ? saved_err : EIO));
        return 0;
    }
    return 1;
}

int file_save(int argc, char **argv)
{
    if (argc != 3) {
        fprintf(stderr, "use: slynx-roothelper file-save PATH\n");
        return 2;
    }
    char dir[PATH_MAX], base[NAME_MAX + 1];
    if (!split_path(argv[2], dir, sizeof dir, base, sizeof base)) {
        fprintf(stderr, "slynx-roothelper: invalid file path\n");
        return 2;
    }
    int dirfd = open(dir, O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    if (dirfd < 0) {
        fprintf(stderr, "slynx-roothelper: cannot open folder %s: %s\n", dir, strerror(errno));
        return 1;
    }
    struct stat st;
    if (fstatat(dirfd, base, &st, AT_SYMLINK_NOFOLLOW) == 0) {
        if (!S_ISREG(st.st_mode)) {
            fprintf(stderr, "slynx-roothelper: %s is not a regular file\n", argv[2]);
            close(dirfd);
            return 3;
        }
    } else if (errno != ENOENT) {
        fprintf(stderr, "slynx-roothelper: cannot stat %s: %s\n", argv[2], strerror(errno));
        close(dirfd);
        return 1;
    }
    signal(SIGPIPE, SIG_IGN);
    reply_line("READY");
    InBuf in = { .pos = 0, .len = 0 };
    char line[64];
    for (;;) {
        int r = in_line(&in, line, sizeof line, IDLE_MS);
        if (r == 0)
            break;
        if (r < 0 || strncmp(line, "SAVE ", 5) != 0 || !line[5] || strspn(line + 5, "0123456789") != strlen(line + 5)) {
            reply_line("ERR bad request");
            close(dirfd);
            return 2;
        }
        errno = 0;
        unsigned long long ulen = strtoull(line + 5, NULL, 10);
        if (errno != 0 || ulen > MAX_FILE) {
            reply_line("ERR file too large");
            close(dirfd);
            return 2;
        }
        size_t len = (size_t) ulen;
        char *data = malloc(len ? len : 1);
        if (!data) {
            reply_line("ERR out of memory");
            close(dirfd);
            return 1;
        }
        if (len > 0 && !in_bytes(&in, data, len, IO_MS)) {
            free(data);
            close(dirfd);
            return 1;
        }
        char err[160] = "";
        int ok = save_one(dirfd, base, data, len, err, sizeof err);
        free(data);
        if (ok) {
            reply_line("OK");
        } else {
            char msg[200];
            for (char *q = err; *q; q++)
                if (*q == '\n' || *q == '\r')
                    *q = ' ';
            snprintf(msg, sizeof msg, "ERR %s", err);
            reply_line(msg);
        }
    }
    close(dirfd);
    return 0;
}
