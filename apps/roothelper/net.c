/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* slynx-roothelper network: who runs the network (slynxsys → Network).
 *   network slynx-net        slynx-net takes over from NetworkManager, until the restart
 *   network networkmanager   and gives back
 *   network boot-on | boot-off   at boot too: slynx-net.service enabled (systemd), or
 *                            /etc/rc.d/rc.slynx-net executable (Slackware: tools/net-boot puts it there,
 *                            rclocal.c its lines into rc.local). NetworkManager starts first, as always. */
#include "roothelper.h"
#include "rclocal.h"
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

#define RC "/etc/rc.d/rc.slynx-net"
#define UNIT "slynx-net.service"

static int systemctl(const char *what)
{
    pid_t pid = fork();
    if (pid == 0) {
        execlp("systemctl", "systemctl", "--quiet", what, UNIT, (char *) NULL);
        _exit(127);
    }
    int st = 0;
    return pid > 0 && waitpid(pid, &st, 0) == pid && WIFEXITED(st) && WEXITSTATUS(st) == 0;
}

/* the rc script executable or not; a link, or a file that isn't root's, left alone */
static int rc_mode(int on)
{
    int fd = open(RC, O_RDONLY | O_NOFOLLOW | O_CLOEXEC);
    if (fd < 0)
        return !on && errno == ENOENT;
    struct stat st;
    int ok = fstat(fd, &st) == 0 && S_ISREG(st.st_mode) && st.st_uid == 0
             && fchmod(fd, on ? (st.st_mode | 0111) & 07777 : st.st_mode & 07666) == 0;
    close(fd);
    return ok;
}

int network(int argc, char **argv)
{
    const char *what = argc == 3 ? argv[2] : "";
    if (!strcmp(what, "slynx-net") || !strcmp(what, "networkmanager")) {
        execl(BINDIR "/slynx-net", "slynx-net", *what == 's' ? "--take-over" : "--give-back", (char *) NULL);
        fprintf(stderr, "slynx-net isn't installed\n");
        return 1;
    }
    if (!strcmp(what, "boot-on") || !strcmp(what, "boot-off")) {
        int on = !strcmp(what, "boot-on");
        int ok = access("/run/systemd/system", F_OK) == 0 ? systemctl(on ? "enable" : "disable")
                                                              : (!on || rc_local_line("rc.slynx-net")) && rc_mode(on);
        if (!ok)
            fprintf(stderr, "couldn't switch slynx-net %s at boot\n", on ? "on" : "off");
        return !ok;
    }
    fprintf(stderr, "use: slynx-roothelper network slynx-net | networkmanager | boot-on | boot-off\n");
    return 2;
}
