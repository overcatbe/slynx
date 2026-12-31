/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* The battery's charge limit, written into /sys/class/power_supply/<battery>/charge_control_end_threshold.
 * The kernel forgets it at every start.
 *
 *   charge-limit N           the battery charges up to N % (50 … 100), now: slynx-power, at each login
 *                            and whenever the setting changes. polkit's org.slynx.root.charge-limit
 *                            lets the person at the computer do it without a password; it takes
 *                            nothing but a number in that range. While it's on at boot, the number
 *                            kept for the boot follows.
 *   charge-limit-boot N      on at boot too, with N (slynxsys → Power → Also at boot): N into
 *                            /etc/slynx/charge-limit, and slynx-charge-limit.service enabled (systemd)
 *                            or /etc/rc.d/rc.slynx-charge-limit executable (Slackware: tools/charge-boot
 *                            puts it there, rclocal.c its lines into rc.local). The administrator's password
 *                            (org.slynx.root.charge-limit-boot).
 *   charge-limit-boot off    off at boot: the file away, the unit disabled or the rc script not executable
 *   charge-limit-boot apply  at boot, from the unit or the rc script (root already): the number from
 *                            the file, tried for up to 30 s, as the battery's limit may show up a
 *                            little after the battery itself */
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

#include "roothelper.h"
#include "rclocal.h"

#define LIMIT_FILE "/etc/slynx/charge-limit"
#define LIMIT_RC "/etc/rc.d/rc.slynx-charge-limit"
#define LIMIT_UNIT "slynx-charge-limit.service"

/* 50 … 100, or 0 */
static long percent(const char *s)
{
    char *end;
    long n = strtol(s, &end, 10);
    return end != s && (!*end || !strcmp(end, "\n")) && n >= 50 && n <= 100 ? n : 0;
}

/* into every battery that takes one; how many did */
static int write_limit(long n)
{
    DIR *d = opendir("/sys/class/power_supply");
    if (!d)
        return 0;
    struct dirent *e;
    int done = 0;
    while ((e = readdir(d))) {
        if (e->d_name[0] == '.' || strchr(e->d_name, '/'))
            continue;
        char type[32] = "", path[512];
        snprintf(path, sizeof path, "/sys/class/power_supply/%s/type", e->d_name);
        FILE *f = fopen(path, "r");
        if (!f)
            continue;
        if (!fgets(type, sizeof type, f))
            type[0] = 0;
        fclose(f);
        if (strncmp(type, "Battery", 7))
            continue;
        snprintf(path, sizeof path, "/sys/class/power_supply/%s/charge_control_end_threshold", e->d_name);
        f = fopen(path, "w");
        if (!f)
            continue;
        fprintf(f, "%ld\n", n);
        if (fclose(f) == 0)
            done++;
    }
    closedir(d);
    return done;
}

/* the number kept for the boot (0: off at boot) */
static long boot_limit(void)
{
    char *s = rh_slurp(LIMIT_FILE, 16);
    long n = s ? percent(s) : 0;
    free(s);
    return n;
}

static int keep(long n)
{
    char s[16];
    snprintf(s, sizeof s, "%ld\n", n);
    mkdir("/etc/slynx", 0755);          /* there already: fine */
    return rh_put(LIMIT_FILE, s, 0644);
}

/* systemd runs, and our unit is installed (the package's, or tools/charge-boot's) */
static int by_systemd(void)
{
    static const char *const DIRS[] = { "/etc/systemd/system", "/usr/lib/systemd/system", "/lib/systemd/system" };
    if (access("/run/systemd/system", F_OK))
        return 0;
    for (size_t i = 0; i < sizeof DIRS / sizeof DIRS[0]; i++) {
        char p[128];
        snprintf(p, sizeof p, "%s/" LIMIT_UNIT, DIRS[i]);
        if (access(p, F_OK) == 0)
            return 1;
    }
    return 0;
}

static int systemctl(const char *what)
{
    pid_t pid = fork();
    if (pid == 0) {
        execlp("systemctl", "systemctl", "--quiet", what, LIMIT_UNIT, (char *) NULL);
        _exit(127);
    }
    int st = 0;
    return pid > 0 && waitpid(pid, &st, 0) == pid && WIFEXITED(st) && WEXITSTATUS(st) == 0;
}

/* the rc script executable or not; a link, or a file that isn't root's, left alone */
static int rc_mode(int on)
{
    int fd = open(LIMIT_RC, O_RDONLY | O_NOFOLLOW | O_CLOEXEC);
    if (fd < 0)
        return !on && errno == ENOENT;  /* off, and no script at all: nothing to switch off */
    struct stat st;
    int ok = fstat(fd, &st) == 0 && S_ISREG(st.st_mode) && st.st_uid == 0
             && fchmod(fd, on ? (st.st_mode | 0111) & 07777 : st.st_mode & 07666) == 0;
    close(fd);
    return ok;
}

static int at_boot(int on)
{
    return by_systemd() ? systemctl(on ? "enable" : "disable")
                        : (!on || rc_local_line("rc.slynx-charge-limit")) && rc_mode(on);
}

int charge_limit(int argc, char **argv)
{
    long n = argc == 3 ? percent(argv[2]) : 0;
    if (!n) {
        fprintf(stderr, "use: slynx-roothelper charge-limit 50…100\n");
        return 2;
    }
    if (!write_limit(n)) {
        fprintf(stderr, "slynx-roothelper: no battery here takes a charge limit\n");
        return 1;
    }
    long kept = boot_limit();
    if (kept && kept != n && !keep(n))
        fprintf(stderr, "slynx-roothelper: couldn't keep %ld %% for the boot in " LIMIT_FILE "\n", n);
    return 0;
}

int charge_limit_boot(int argc, char **argv)
{
    if (argc != 3) {
        fprintf(stderr, "use: slynx-roothelper charge-limit-boot 50…100 | off | apply\n");
        return 2;
    }
    if (!strcmp(argv[2], "apply")) {
        long n = boot_limit();
        if (!n)
            return 0;                   /* off at boot */
        for (int i = 0; i < 30; i++) {
            if (write_limit(n))
                return 0;
            sleep(1);
        }
        fprintf(stderr, "slynx-roothelper: no battery here took the charge limit (%ld %%)\n", n);
        return 1;
    }
    if (!strcmp(argv[2], "off")) {
        int ok = at_boot(0);
        if (unlink(LIMIT_FILE) && access(LIMIT_FILE, F_OK) == 0)
            ok = 0;
        if (!ok)
            fprintf(stderr, "slynx-roothelper: couldn't switch the charge limit off at boot\n");
        return ok ? 0 : 1;
    }
    long n = percent(argv[2]);
    if (!n) {
        fprintf(stderr, "slynx-roothelper: the limit is 50 … 100\n");
        return 2;
    }
    if (!at_boot(1) || !keep(n)) {
        fprintf(stderr, "slynx-roothelper: couldn't switch the charge limit on at boot\n");
        return 1;
    }
    write_limit(n);                     /* and now, the same */
    return 0;
}
