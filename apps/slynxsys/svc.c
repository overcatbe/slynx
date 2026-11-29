/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* The system's services, read as you, for whatever starts them:
 *
 *   Slackware   /etc/rc.d/rc.<name>: on at boot = executable; running = a program it starts
 *               (the /usr/sbin/… paths in it) has a process; the first comment says what it is
 *   SysV        /etc/init.d/<name>: on = an S link in /etc/rc[2-5].d; running = "service <name>
 *               status" says so (exit 0, as LSB has it); "Short-Description:" says what
 *   OpenRC      /etc/init.d/<name>: on = /etc/runlevels/default/<name>; running = rc-service status
 *   runit       /etc/sv (Void) or /etc/runit/sv (Artix): on = a link in /var/service or
 *               /run/runit/service; running = its supervise/stat says "run"
 *   s6          s6-rc-db list services; on = in the "default" bundle; running = s6-rc -a list
 *   FreeBSD     service -l; on = "service <name> enabled"; running = "service <name> status"
 *   OpenBSD     rcctl ls all / on / started
 *   systemd     systemctl list-unit-files --type=service, list-units --state=running
 *
 * Only Slackware's has been tried on a real machine so far; the others follow their own tools'
 * documentation. Changes go through slynx-roothelper (svcroot.c), as root. */
#define _GNU_SOURCE
#include "svc.h"
#include <ctype.h>
#include <dirent.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

static int exists(const char *p)
{
    return access(p, F_OK) == 0;
}

/* its own, not libslynx's sx_which: this file is also in slynx-roothelper, the pkexec helper, which
 * runs as root and stays small (no X, no libslynx) */
static int in_path(const char *prog)
{
    char *path = getenv("PATH") ? strdup(getenv("PATH")) : strdup("/usr/bin:/bin:/usr/sbin:/sbin");
    int found = 0;
    for (char *d = strtok(path, ":"); d && !found; d = strtok(NULL, ":")) {
        char p[1024];
        snprintf(p, sizeof p, "%s/%s", d, prog);
        found = access(p, X_OK) == 0;
    }
    char *extra[] = { "/usr/sbin", "/sbin", "/usr/bin", "/bin", NULL };
    for (int i = 0; extra[i] && !found; i++) {
        char p[1024];
        snprintf(p, sizeof p, "%s/%s", extra[i], prog);
        found = access(p, X_OK) == 0;
    }
    free(path);
    return found;
}

int svc_system(void)
{
    char comm[64] = "";
    FILE *f = fopen("/proc/1/comm", "r");
    if (f) {
        if (fgets(comm, sizeof comm, f))
            comm[strcspn(comm, "\n")] = 0;
        fclose(f);
    }
    if (!strcmp(comm, "systemd") || exists("/run/systemd/system"))
        return SVC_SYSTEMD;
    if (exists("/etc/slackware-version") || exists("/etc/rc.d/rc.M"))
        return SVC_SLACKWARE;
    if (in_path("rc-service") && exists("/etc/runlevels"))
        return SVC_OPENRC;
    if (!strcmp(comm, "runit") || exists("/run/runit") || exists("/var/service"))
        return SVC_RUNIT;
    if (!strcmp(comm, "s6-svscan") || in_path("s6-rc"))
        return SVC_S6;
    if (in_path("rcctl"))
        return SVC_OPENBSD;
    if (exists("/etc/rc.conf") && in_path("sysrc"))
        return SVC_FREEBSD;
    if (exists("/etc/init.d"))
        return SVC_SYSV;
    return SVC_NONE;
}

const char *svc_system_name(int sys)
{
    static const char *const N[] = { "no service system slynx knows", "Slackware's rc.d", "SysV init",
                                     "OpenRC", "runit", "s6", "FreeBSD's rc", "OpenBSD's rc", "systemd" };
    return sys >= 0 && sys <= SVC_SYSTEMD ? N[sys] : N[0];
}

int svc_valid_name(const char *s)
{
    if (!*s || *s == '.' || *s == '-' || strlen(s) > 63)
        return 0;
    for (const char *p = s; *p; p++)
        if (!isalnum((unsigned char) *p) && !strchr("._-@:", *p))
            return 0;
    return 1;
}

/* a program's output, its first n bytes; exit status in *st */
static int run(char *const argv[], char *out, size_t n, int *st)
{
    int pp[2];
    if (pipe(pp))
        return 0;
    pid_t p = fork();
    if (p == 0) {
        dup2(pp[1], 1);
        int nul = open("/dev/null", 0);
        if (nul >= 0)
            dup2(nul, 2);
        close(pp[0]);
        execvp(argv[0], argv);
        _exit(127);
    }
    close(pp[1]);
    size_t got = 0;
    ssize_t k;
    char junk[4096];
    while ((k = read(pp[0], got < n - 1 ? out + got : junk, got < n - 1 ? n - 1 - got : sizeof junk)) > 0)
        if (got < n - 1)
            got += (size_t) k;
    out[got < n ? got : n - 1] = 0;
    close(pp[0]);
    int status = 0;
    waitpid(p, &status, 0);
    if (st)
        *st = WIFEXITED(status) ? WEXITSTATUS(status) : 1;
    return p > 0;
}

static int by_name(const void *a, const void *b)
{
    return strcasecmp(((const Svc *) a)->name, ((const Svc *) b)->name);
}

/* ---- running programs: their names (/proc/<pid>/comm), for Slackware's guess ---- */
static char PROCS[1024][16];
static int N_PROCS;

static void read_procs(void)
{
    N_PROCS = 0;
    DIR *d = opendir("/proc");
    if (!d)
        return;
    struct dirent *e;
    while ((e = readdir(d)) && N_PROCS < 1024) {
        if (!isdigit((unsigned char) e->d_name[0]))
            continue;
        char p[300];
        snprintf(p, sizeof p, "/proc/%s/comm", e->d_name);
        FILE *f = fopen(p, "r");
        if (!f)
            continue;
        if (fgets(PROCS[N_PROCS], sizeof PROCS[0], f)) {
            PROCS[N_PROCS][strcspn(PROCS[N_PROCS], "\n")] = 0;
            N_PROCS++;
        }
        fclose(f);
    }
    closedir(d);
}

static int proc_running(const char *name)
{
    char n[16];
    snprintf(n, sizeof n, "%.15s", name);           /* comm is cut at 15 */
    for (int i = 0; i < N_PROCS; i++)
        if (!strcmp(PROCS[i], n))
            return 1;
    return 0;
}

/* a process named like the service: rc.crond → crond, rc.elogind → elogind-daemon, rc.avahidaemon →
 * avahi-daemon (dashes don't count, the process may say more) */
static int proc_like(const char *n)
{
    char want[64];
    size_t w = 0;
    for (const char *p = n; *p && w < sizeof want - 1; p++)
        if (*p != '-' && *p != '_')
            want[w++] = *p;
    want[w] = 0;
    if (w < 3)
        return 0;
    for (int i = 0; i < N_PROCS; i++) {
        char have[16];
        size_t h = 0;
        for (const char *p = PROCS[i]; *p && h < sizeof have - 1; p++)
            if (*p != '-' && *p != '_')
                have[h++] = *p;
        have[h] = 0;
        /* the same, or one starts the other (comm is cut at 15: "avahidaemon" vs "avahidaemon") */
        if (!strcmp(have, want) || (h >= 3 && !strncmp(have, want, h < w ? h : w) && (h >= w || h == 13)))
            return 1;
    }
    return 0;
}

/* the first comment line of a script that says something ("Start/stop/restart the ssh server") */
static void comment_of(const char *path, char *out, size_t n, const char *lsb_key)
{
    *out = 0;
    FILE *f = fopen(path, "r");
    if (!f)
        return;
    char line[300];
    char first[160] = "";
    for (int i = 0; i < 40 && fgets(line, sizeof line, f); i++) {
        line[strcspn(line, "\n")] = 0;
        char *k = lsb_key ? strstr(line, lsb_key) : NULL;
        if (k) {                        /* LSB's header says it best */
            k += strlen(lsb_key);
            while (*k == ' ' || *k == '\t')
                k++;
            snprintf(out, n, "%s", k);
            fclose(f);
            return;
        }
        if (!*first && line[0] == '#' && line[1] != '!') {
            char *t = line + 1;
            while (*t == ' ' || *t == '#')
                t++;
            if (strlen(t) > 6 && !strstr(t, "Copyright") && !strstr(t, "Version") && !strstr(t, "$Id"))
                snprintf(first, sizeof first, "%s", t);
        }
    }
    fclose(f);
    size_t l = strlen(first);
    while (l && (first[l - 1] == ':' || first[l - 1] == '.' || first[l - 1] == ' '))
        first[--l] = 0;
    snprintf(out, n, "%s", first);
}

/* ---- Slackware ---- */
static int slack_skip(const char *n)
{
    static const char *const SKIP[] = { "rc.0", "rc.4", "rc.6", "rc.K", "rc.M", "rc.S", "rc.local",
                                        "rc.local_shutdown", "rc.modules", "rc.modules.local", "rc.font",
                                        "rc.keymap", "rc.loop", "rc.inet1", "rc.inet2", "rc.sysvinit", NULL };
    for (int i = 0; SKIP[i]; i++)
        if (!strcmp(n, SKIP[i]))
            return 1;
    const char *dot = strrchr(n, '.');
    return strncmp(n, "rc.", 3) || (dot && (!strcmp(dot, ".new") || !strcmp(dot, ".orig") || !strcmp(dot, ".conf") ||
                                            !strcmp(dot, ".bak")));
}

/* the programs it starts: /usr/sbin/sshd … → "sshd"; one of them running → running */
static int slack_running(const char *path, const char *name)
{
    FILE *f = fopen(path, "r");
    if (!f)
        return RUN_UNKNOWN;
    char line[512];
    int known = 0, yes = 0;
    while (!yes && fgets(line, sizeof line, f)) {
        if (line[0] == '#')
            continue;
        for (char *p = line; (p = strpbrk(p, "/")); ) {
            static const char *const DIRS[] = { "/usr/sbin/", "/usr/bin/", "/sbin/", "/bin/", "/usr/libexec/",
                                                "/usr/lib64/", "/opt/", NULL };
            int hit = -1;
            for (int i = 0; DIRS[i]; i++)
                if (!strncmp(p, DIRS[i], strlen(DIRS[i])))
                    hit = i;
            if (hit < 0) {
                p++;
                continue;
            }
            char prog[128];
            size_t l = strcspn(p, " \t\"';)|&>\n");
            snprintf(prog, sizeof prog, "%.*s", (int) l, p);
            p += l;
            const char *base = strrchr(prog, '/') ? strrchr(prog, '/') + 1 : prog;
            static const char *const TOOLS[] = { "sh", "bash", "echo", "cat", "kill", "killall", "pkill", "pgrep",
                                                 "sleep", "rm", "mkdir", "chmod", "chown", "grep", "sed", "test",
                                                 "true", "false", "ps", "touch", "ssh-keygen", "logger", "basename",
                                                 "install", "ln", "cp", "mv", "awk", "pidof", "stat", NULL };
            int tool = !*base;
            for (int i = 0; TOOLS[i] && !tool; i++)
                tool = !strcmp(base, TOOLS[i]);
            if (tool || access(prog, X_OK) != 0)
                continue;
            known = 1;
            if (proc_running(base))
                yes = 1;
        }
    }
    fclose(f);
    if (!known) {                       /* no program in it it names: by its name */
        if (proc_like(name + 3))
            return RUN_YES;
        return RUN_UNKNOWN;
    }
    return yes ? RUN_YES : RUN_NO;
}

static int list_slackware(Svc *out, int max)
{
    DIR *d = opendir("/etc/rc.d");
    if (!d)
        return 0;
    read_procs();
    int n = 0;
    struct dirent *e;
    while ((e = readdir(d)) && n < max) {
        if (slack_skip(e->d_name))
            continue;
        char p[600];
        snprintf(p, sizeof p, "/etc/rc.d/%s", e->d_name);
        struct stat st;
        if (stat(p, &st) != 0 || !S_ISREG(st.st_mode))
            continue;
        Svc *s = &out[n++];
        memset(s, 0, sizeof *s);
        snprintf(s->name, sizeof s->name, "%.63s", e->d_name);
        s->enabled = (st.st_mode & 0111) != 0;
        s->running = slack_running(p, e->d_name);
        comment_of(p, s->desc, sizeof s->desc, NULL);
    }
    closedir(d);
    return n;
}

/* ---- SysV and OpenRC: /etc/init.d ---- */
static int sysv_enabled(const char *name)
{
    for (int lvl = 2; lvl <= 5; lvl++) {
        char dir[64];
        snprintf(dir, sizeof dir, "/etc/rc%d.d", lvl);
        DIR *d = opendir(dir);
        if (!d)
            continue;
        struct dirent *e;
        int yes = 0;
        while ((e = readdir(d)) && !yes)
            yes = e->d_name[0] == 'S' && strlen(e->d_name) > 3 && !strcmp(e->d_name + 3, name);
        closedir(d);
        if (yes)
            return 1;
    }
    return 0;
}

static int list_initd(Svc *out, int max, int openrc)
{
    DIR *d = opendir("/etc/init.d");
    if (!d)
        return 0;
    int n = 0;
    struct dirent *e;
    while ((e = readdir(d)) && n < max) {
        if (e->d_name[0] == '.' || !svc_valid_name(e->d_name) || !strcmp(e->d_name, "README") ||
            !strcmp(e->d_name, "functions.sh") || !strcmp(e->d_name, "rc") || !strcmp(e->d_name, "skeleton"))
            continue;
        char p[600];
        snprintf(p, sizeof p, "/etc/init.d/%s", e->d_name);
        if (access(p, X_OK) != 0)
            continue;
        Svc *s = &out[n++];
        memset(s, 0, sizeof *s);
        snprintf(s->name, sizeof s->name, "%.63s", e->d_name);
        comment_of(p, s->desc, sizeof s->desc, openrc ? "description=" : "Short-Description:");
        if (openrc) {
            char *q = strchr(s->desc, '"');
            if (q) {                    /* description="…" */
                memmove(s->desc, q + 1, strlen(q));
                s->desc[strcspn(s->desc, "\"")] = 0;
            }
            char lvl[600];
            snprintf(lvl, sizeof lvl, "/etc/runlevels/default/%s", e->d_name);
            s->enabled = exists(lvl);
            char *argv[] = { "rc-service", s->name, "status", NULL };
            char o[256];
            int st = 1;
            run(argv, o, sizeof o, &st);
            s->running = st == 0 ? RUN_YES : RUN_NO;
        } else {
            s->enabled = sysv_enabled(e->d_name);
            char *argv[] = { "service", s->name, "status", NULL };
            char o[256];
            int st = 4;
            run(argv, o, sizeof o, &st);
            s->running = st == 0 ? RUN_YES : st == 3 ? RUN_NO : RUN_UNKNOWN;
        }
    }
    closedir(d);
    return n;
}

/* ---- runit ---- */
static int list_runit(Svc *out, int max)
{
    const char *avail = exists("/etc/sv") ? "/etc/sv" : "/etc/runit/sv";
    const char *active = exists("/var/service") ? "/var/service" : "/run/runit/service";
    DIR *d = opendir(avail);
    if (!d)
        return 0;
    int n = 0;
    struct dirent *e;
    while ((e = readdir(d)) && n < max) {
        if (e->d_name[0] == '.' || !svc_valid_name(e->d_name))
            continue;
        Svc *s = &out[n++];
        memset(s, 0, sizeof *s);
        snprintf(s->name, sizeof s->name, "%.63s", e->d_name);
        char p[700];
        snprintf(p, sizeof p, "%s/%s", active, e->d_name);
        s->enabled = exists(p);
        snprintf(p, sizeof p, "%s/%s/supervise/stat", active, e->d_name);
        FILE *f = fopen(p, "r");
        s->running = RUN_UNKNOWN;
        if (f) {
            char st[16] = "";
            if (fgets(st, sizeof st, f))
                s->running = !strncmp(st, "run", 3) ? RUN_YES : RUN_NO;
            fclose(f);
        } else if (!s->enabled) {
            s->running = RUN_NO;
        }
        snprintf(p, sizeof p, "%s/%s/run", avail, e->d_name);
        comment_of(p, s->desc, sizeof s->desc, NULL);
    }
    closedir(d);
    return n;
}

/* ---- the ones that list themselves: a program's lines ---- */
static int has_word(const char *text, const char *word)
{
    size_t l = strlen(word);
    for (const char *p = text; (p = strstr(p, word)); p += l)
        if ((p == text || isspace((unsigned char) p[-1])) && (!p[l] || isspace((unsigned char) p[l])))
            return 1;
    return 0;
}

static int list_lines(Svc *out, int max, char *const all[], char *const on[], char *const up[])
{
    static char a[65536], o[65536], u[65536];
    int st;
    if (!run(all, a, sizeof a, &st))
        return 0;
    if (on)
        run(on, o, sizeof o, &st);
    else
        o[0] = 0;
    if (up)
        run(up, u, sizeof u, &st);
    else
        u[0] = 0;
    int n = 0;
    for (char *line = strtok(a, "\n"); line && n < max; line = strtok(NULL, "\n")) {
        char name[64];
        if (sscanf(line, " %63s", name) != 1 || !svc_valid_name(name))
            continue;
        Svc *s = &out[n++];
        memset(s, 0, sizeof *s);
        snprintf(s->name, sizeof s->name, "%s", name);
        s->enabled = has_word(o, name);
        s->running = up ? (has_word(u, name) ? RUN_YES : RUN_NO) : RUN_UNKNOWN;
    }
    return n;
}

static int list_systemd(Svc *out, int max)
{
    static char a[131072], r[65536];
    char *all[] = { "systemctl", "list-unit-files", "--type=service", "--no-legend", "--no-pager", "--plain", NULL };
    char *run_[] = { "systemctl", "list-units", "--type=service", "--state=running", "--no-legend", "--no-pager",
                     "--plain", NULL };
    int st;
    if (!run(all, a, sizeof a, &st))
        return 0;
    run(run_, r, sizeof r, &st);
    int n = 0;
    for (char *line = strtok(a, "\n"); line && n < max; line = strtok(NULL, "\n")) {
        char name[96], state[32];
        if (sscanf(line, " %95s %31s", name, state) != 2 || strchr(name, '@') || strlen(name) > 63)
            continue;
        if (strcmp(state, "enabled") && strcmp(state, "disabled"))
            continue;                   /* static, masked, alias: not switched on or off by people */
        Svc *s = &out[n++];
        memset(s, 0, sizeof *s);
        snprintf(s->name, sizeof s->name, "%.63s", name);
        s->enabled = !strcmp(state, "enabled");
        s->running = has_word(r, name) ? RUN_YES : RUN_NO;
    }
    return n;
}

int svc_list(Svc *out, int max)
{
    int n = 0;
    switch (svc_system()) {
    case SVC_SLACKWARE: n = list_slackware(out, max); break;
    case SVC_SYSV: n = list_initd(out, max, 0); break;
    case SVC_OPENRC: n = list_initd(out, max, 1); break;
    case SVC_RUNIT: n = list_runit(out, max); break;
    case SVC_S6: {
        char *all[] = { "s6-rc-db", "list", "services", NULL }, *on[] = { "s6-rc-db", "contents", "default", NULL },
             *up[] = { "s6-rc", "-a", "list", NULL };
        n = list_lines(out, max, all, on, up);
        break;
    }
    case SVC_FREEBSD: {
        char *all[] = { "service", "-l", NULL }, *on[] = { "service", "-e", NULL };
        n = list_lines(out, max, all, on, NULL);
        break;
    }
    case SVC_OPENBSD: {
        char *all[] = { "rcctl", "ls", "all", NULL }, *on[] = { "rcctl", "ls", "on", NULL },
             *up[] = { "rcctl", "ls", "started", NULL };
        n = list_lines(out, max, all, on, up);
        break;
    }
    case SVC_SYSTEMD: n = list_systemd(out, max); break;
    }
    qsort(out, (size_t) n, sizeof *out, by_name);
    return n;
}
