/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* A notice when a job is done: the freedesktop.org way (org.freedesktop.Notifications on the
 * session D-Bus), so slynxnote shows it as a bubble. A job runs from cron, which doesn't know the
 * desktop's bus: its address is then taken from slynxnote's own environment (yours, it runs with the
 * desktop); no desktop, no notice. */
#define _GNU_SOURCE
#include "notice.h"
#include "slynx.h"
#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include <fcntl.h>
#include <time.h>

/* a variable of the desktop's (DBUS_SESSION_BUS_ADDRESS, DISPLAY …): ours, else slynxnote's (else
 * slynx-wm's): cron gives a job none of them */
static int desktop_env(const char *key, char *out, size_t n)
{
    const char *env = getenv(key);
    size_t kl = strlen(key);
    if (env && *env) {
        snprintf(out, n, "%s", env);
        return 1;
    }
    static const char *const WHO[] = { "slynxnote", "slynx-wm", NULL };
    for (int w = 0; WHO[w]; w++) {
        DIR *d = opendir("/proc");
        struct dirent *e;
        while (d && (e = readdir(d))) {
            if (e->d_name[0] < '1' || e->d_name[0] > '9')
                continue;
            char path[300], comm[64] = "";
            struct stat st;
            snprintf(path, sizeof path, "/proc/%s", e->d_name);
            if (stat(path, &st) || st.st_uid != getuid())
                continue;
            snprintf(path, sizeof path, "/proc/%s/comm", e->d_name);
            FILE *f = fopen(path, "re");
            if (!f)
                continue;
            if (!fgets(comm, sizeof comm, f))
                *comm = 0;
            fclose(f);
            comm[strcspn(comm, "\n")] = 0;
            if (strcmp(comm, WHO[w]))
                continue;
            snprintf(path, sizeof path, "/proc/%s/environ", e->d_name);
            if (!(f = fopen(path, "re")))
                continue;
            char var[1024];
            size_t k = 0;
            int c, found = 0;
            while ((c = fgetc(f)) != EOF && !found) {
                if (c) {
                    if (k < sizeof var - 1)
                        var[k++] = (char) c;
                    continue;
                }
                var[k] = 0;
                k = 0;
                if (!strncmp(var, key, kl) && var[kl] == '=') {
                    snprintf(out, n, "%s", var + kl + 1);
                    found = 1;
                }
            }
            fclose(f);
            if (found) {
                closedir(d);
                return 1;
            }
        }
        if (d)
            closedir(d);
    }
    return 0;
}

static int bus_address(char *out, size_t n)
{
    return desktop_env("DBUS_SESSION_BUS_ADDRESS", out, n);
}

/* the notice; open (persona/chat, NULL none): a click on it opens that chat, waited for while it
 * shows (at most ten minutes) */
static int send_it(const char *summary, const char *body, const char *open);

int notice_send(const char *summary, const char *body)
{
    return send_it(summary, body, NULL);
}

int notice_send_open(const char *summary, const char *body, const char *open)
{
    return send_it(summary, body, open);
}

/* aicovesx --open … started on the desktop (cron's job has no DISPLAY of its own), not waited for */
static void open_chat(const char *what)
{
    static const char *const KEYS[] = { "DISPLAY", "XAUTHORITY", "XDG_RUNTIME_DIR", "DBUS_SESSION_BUS_ADDRESS" };
    char vals[4][1024];
    for (int i = 0; i < 4; i++)
        if (!desktop_env(KEYS[i], vals[i], sizeof vals[i]))
            *vals[i] = 0;
    pid_t pid = fork();
    if (pid != 0)
        return;
    setsid();
    if (fork() != 0)                    /* the grandchild runs it: nobody to wait for it */
        _exit(0);
    for (int i = 0; i < 4; i++)
        if (*vals[i])
            setenv(KEYS[i], vals[i], 1);
    int null = open("/dev/null", O_RDWR);
    if (null >= 0) {
        dup2(null, 0);
        dup2(null, 1);
        dup2(null, 2);
    }
    execlp("aicovesx", "aicovesx", "--open", what, (char *) NULL);
    _exit(127);
}

static int send_it(const char *summary, const char *body, const char *open_what)
{
    char addr[1024];                    /* the desktop's session bus (a job from cron has none of its own) */
    if (!bus_address(addr, sizeof addr))
        return 0;
    SxNotify n = { .app = "AIcoveSX", .icon = "system-run", .summary = summary, .body = body,
                   .timeout_ms = open_what ? 30000 : 10000,         /* one to click stays a little longer */
                   .click = open_what ? "Open the chat" : NULL, .wait = open_what ? 600 : 0, .bus = addr };
    int r = sx_notify_full(&n);
    if (r == 2)                         /* clicked: that chat opens */
        open_chat(open_what);
    return r > 0;
}
