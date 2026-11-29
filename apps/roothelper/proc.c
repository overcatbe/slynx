/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* proc-end PID TERM|KILL: slynxsys → System → Monitor ends a process that isn't yours (one of root's,
 * another user's). Your own it ends itself, without this. Checked strictly: PID only digits, a real
 * process, never 1 (init) or this helper or the one that started it; the signal only TERM (asks it
 * to end) or KILL (ends it). polkit asks for the administrator (org.slynx.root.proc-end). */
#include "roothelper.h"
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/types.h>
#include <unistd.h>

/* when the process started (/proc/PID/stat, field 22, in clock ticks since boot); 0 when it's gone.
 * A PID is used again once its process ends: with this, ending "it" never hits a newcomer */
static unsigned long long proc_start(int pid)
{
    char p[64], buf[1024];
    snprintf(p, sizeof p, "/proc/%d/stat", pid);
    FILE *f = fopen(p, "r");
    if (!f)
        return 0;
    size_t k = fread(buf, 1, sizeof buf - 1, f);
    fclose(f);
    buf[k] = 0;
    char *s = strrchr(buf, ')');        /* the name may hold spaces and ')' itself: after its last ')' */
    if (!s)
        return 0;
    s++;
    for (int field = 3; field < 22 && s; field++) {     /* " S ppid …": field 3 is the state */
        s = strchr(s + 1, ' ');
    }
    return s ? strtoull(s + 1, NULL, 10) : 0;
}

int proc_end(int argc, char **argv)
{
    if (argc != 4 && argc != 5) {
        fprintf(stderr, "use: slynx-roothelper proc-end PID TERM|KILL [START]\n");
        return 2;
    }
    const char *p = argv[2];
    if (!*p || strlen(p) > 9)
        goto bad;
    for (const char *c = p; *c; c++)
        if (*c < '0' || *c > '9')
            goto bad;
    pid_t pid = (pid_t) atol(p);
    if (pid <= 1 || pid == getpid() || pid == getppid())
        goto bad;
    int sig = !strcmp(argv[3], "TERM") ? SIGTERM : !strcmp(argv[3], "KILL") ? SIGKILL : 0;
    if (!sig)
        goto bad;
    /* START (slynxsys sends it): the process it chose, still. The password prompt takes seconds,
     * and a PID can be someone else's by then (security review) */
    if (argc == 5) {
        const char *st = argv[4];
        if (!*st || strlen(st) > 20 || strspn(st, "0123456789") != strlen(st))
            goto bad;
        if (proc_start((int) pid) != strtoull(st, NULL, 10)) {
            fprintf(stderr, "slynx-roothelper: that process has ended (its number is another's now)\n");
            return 1;
        }
    }
    if (kill(pid, sig) != 0) {
        perror("slynx-roothelper: proc-end");
        return 1;
    }
    printf("ended %d (%s)\n", (int) pid, argv[3]);
    return 0;
bad:
    fprintf(stderr, "slynx-roothelper: not a process this may end\n");
    return 2;
}
