/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* Tools: slynx's own, read and run here:
 *
 *   ~/.config/slynx/tools/<id>.txt      name, description, group, start, stop, folder, address,
 *                                       terminal, not_with, stop_everything, not_with_model,
 *                                       button: Label | command; lines we don't know are kept
 *                                       as they are
 *   ~/.cache/slynx/tools/<id>.pid|log   a tool with a start and no stop is kept running by us:
 *                                       its own session (setsid), its pid and its output there
 *
 * Running or not: kept ones by their pid (still the leader of its session), anything with an
 * address by whether it answers there; with neither there's no telling.
 *
 * The idle stop: a kept AI helper (pictures, voice, listening, search: tool_kind) gets a watcher
 * when it starts, as a model does (llama.c): stopped when nobody used it for the ai idle-stop
 * minutes. Used = tool_used (AIcoveSX, ~/.cache/slynx/tools/<id>.used), or its processes busy
 * (more than a second of CPU in the last 30 s: a picture that takes long isn't cut off). */
#define _GNU_SOURCE
#include "tools.h"
#include "aiservers.h"
#include "gpufit.h"
#include "llama.h"
#include "remote.h"
#include "slynx.h"
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <netdb.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

static const char *home(void)
{
    const char *h = getenv("HOME");
    return h ? h : ".";
}

const char *tools_dir(void)
{
    static char d[1024];
    sx_config_path("slynx/tools", d, sizeof d);
    return d;
}

static const char *run_dir(void)
{
    static char d[1024];
    const char *c = getenv("XDG_CACHE_HOME");
    if (c && *c == '/')
        snprintf(d, sizeof d, "%s/slynx/tools", c);
    else
        snprintf(d, sizeof d, "%s/.cache/slynx/tools", home());
    return d;
}

/* what kind of AI helper a tool is, by the start of its id (as AIcoveSX finds them) */
static const char *const KIND_PREFIX[TOOL_N_KINDS][5] = {
    [TOOL_KIND_PICTURES] = { "pictures", "image", "sd-", NULL },
    [TOOL_KIND_VOICE] = { "voice", "tts", "speech", NULL },
    [TOOL_KIND_LISTEN] = { "whisper", "listen", "stt", NULL },
    [TOOL_KIND_SEARCH] = { "searxng", "search", NULL },
};

const char *const *tool_kind_prefixes(int kind)
{
    return kind > TOOL_KIND_NONE && kind < TOOL_N_KINDS ? KIND_PREFIX[kind] : NULL;
}

int tool_kind(const char *id)
{
    for (int k = TOOL_KIND_NONE + 1; k < TOOL_N_KINDS; k++)
        for (int i = 0; KIND_PREFIX[k][i]; i++)
            if (!strncmp(id, KIND_PREFIX[k][i], strlen(KIND_PREFIX[k][i])))
                return k;
    return TOOL_KIND_NONE;
}

static int yes(const char *v)
{
    return !strcasecmp(v, "yes") || !strcmp(v, "true") || !strcmp(v, "1");
}

static int read_tool(const char *path, Tool *t)
{
    FILE *f = fopen(path, "r");
    if (!f)
        return 0;
    char line[2048];
    while (fgets(line, sizeof line, f)) {
        char *colon = strchr(line, ':');
        if (line[0] == '#') {           /* a comment: kept, as it is */
            size_t used = strlen(t->extra);
            if (!sx_fitsn(t->extra + used, sizeof t->extra - used, "%s%s", line, strchr(line, '\n') ? "" : "\n"))
                t->extra[used] = 0;     /* no room: the whole line stays out, not half of it */
            continue;
        }
        if (!colon)
            continue;
        *colon = 0;
        char *k = line, *v = colon + 1;
        sx_trim(k);
        sx_trim(v);
        if (!strcmp(k, "name")) snprintf(t->title, sizeof t->title, "%s", v);
        else if (!strcmp(k, "description")) snprintf(t->desc, sizeof t->desc, "%s", v);
        else if (!strcmp(k, "group")) snprintf(t->group, sizeof t->group, "%s", v);
        else if (!strcmp(k, "start")) snprintf(t->start, sizeof t->start, "%s", v);
        else if (!strcmp(k, "stop")) snprintf(t->stop, sizeof t->stop, "%s", v);
        else if (!strcmp(k, "folder")) snprintf(t->folder, sizeof t->folder, "%s", v);
        else if (!strcmp(k, "address")) snprintf(t->address, sizeof t->address, "%s", v);
        else if (!strcmp(k, "terminal")) t->terminal = yes(v);
        else if (!strcmp(k, "not_with")) snprintf(t->not_with, sizeof t->not_with, "%s", v);
        else if (!strcmp(k, "stop_everything")) t->stop_all = yes(v);
        else if (!strcmp(k, "not_with_model")) t->not_with_model = yes(v);
        else if (!strcmp(k, "button") && t->n_buttons < TOOL_BUTTONS && strchr(v, '|')) {
            char *bar = strchr(v, '|');
            *bar = 0;
            char *label = v, *cmd = bar + 1;
            sx_trim(label);
            sx_trim(cmd);
            snprintf(t->button_label[t->n_buttons], sizeof t->button_label[0], "%s", label);
            snprintf(t->button_cmd[t->n_buttons], sizeof t->button_cmd[0], "%s", cmd);
            t->n_buttons++;
        } else {                        /* not ours (or one button too many): back as it was */
            size_t used = strlen(t->extra);
            if (!sx_fitsn(t->extra + used, sizeof t->extra - used, "%s: %s\n", k, v))
                t->extra[used] = 0;
        }
    }
    fclose(f);
    if (!*t->group)
        snprintf(t->group, sizeof t->group, "Other");
    if (!*t->title)
        snprintf(t->title, sizeof t->title, "%s", t->id);
    return *t->start || *t->address || t->n_buttons;
}

static int by_group(const void *a, const void *b)
{
    const Tool *x = a, *y = b;
    int g = strcasecmp(x->group, y->group);
    return g ? g : strcasecmp(x->title, y->title);
}

int tools_load(Tool *t, int max)
{
    DIR *d = opendir(tools_dir());
    int n = 0;
    struct dirent *e;
    while (d && (e = readdir(d)) && n < max) {
        size_t l = strlen(e->d_name);
        if (e->d_name[0] == '.' || l < 5 || strcmp(e->d_name + l - 4, ".txt"))
            continue;
        memset(&t[n], 0, sizeof t[n]);
        snprintf(t[n].id, sizeof t[n].id, "%.*s", (int) (l - 4), e->d_name);
        char path[1400];
        snprintf(path, sizeof path, "%s/%s", tools_dir(), e->d_name);
        if (read_tool(path, &t[n]))
            n++;
    }
    if (d)
        closedir(d);
    n += ai_built_tools(t + n, max - n);    /* the ones slynxsys builds itself (no file) */
    qsort(t, (size_t) n, sizeof *t, by_group);
    return n;
}

/* ---- running or not ---- */
static int kept(const Tool *t)
{
    return *t->start && !*t->stop;
}

static void where(const Tool *t, char *host, size_t hn, char *port, size_t pn)
{
    *host = *port = 0;
    const char *a = t->address, *s = strstr(a, "://");
    int https = !strncmp(a, "https:", 6);
    if (s)
        a = s + 3;
    size_t end = strcspn(a, "/?#");
    char hp[256];
    snprintf(hp, sizeof hp, "%.*s", (int) end, a);
    char *colon = strrchr(hp, ':');
    if (colon && !strchr(hp, ']')) {
        *colon = 0;
        snprintf(port, pn, "%s", colon + 1);
    } else {
        snprintf(port, pn, "%s", https ? "443" : "80");
    }
    snprintf(host, hn, "%s", *hp ? hp : "localhost");
}

/* something answers there (a TCP connect, at most 300 ms): by its name, "localhost" may be IPv6 only */
static int answers(const Tool *t)
{
    if (!*t->address)
        return 0;
    char host[256], port[16];
    where(t, host, sizeof host, port, sizeof port);
    if (*t->remote)
        return remote_answers(atoi(port));
    struct addrinfo hints = { .ai_socktype = SOCK_STREAM }, *res = NULL;
    if (getaddrinfo(host, port, &hints, &res) != 0)
        return 0;
    int ok = 0;
    for (struct addrinfo *r = res; r && !ok; r = r->ai_next) {
        int fd = socket(r->ai_family, r->ai_socktype | SOCK_NONBLOCK | SOCK_CLOEXEC, r->ai_protocol);
        if (fd < 0)
            continue;
        if (connect(fd, r->ai_addr, r->ai_addrlen) == 0) {
            ok = 1;
        } else if (errno == EINPROGRESS) {
            struct pollfd p = { fd, POLLOUT, 0 };
            int err = 0;
            socklen_t el = sizeof err;
            if (poll(&p, 1, 300) == 1 && getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &el) == 0 && !err)
                ok = 1;
        }
        close(fd);
    }
    freeaddrinfo(res);
    return ok;
}

static pid_t tool_pid(const Tool *t)
{
    char path[1300];
    snprintf(path, sizeof path, "%s/%s.pid", run_dir(), t->id);
    FILE *f = fopen(path, "r");
    if (!f)
        return 0;
    long pid = 0;
    if (fscanf(f, "%ld", &pid) != 1)
        pid = 0;
    fclose(f);
    /* we started it as the leader of its own session: a stranger with the number isn't one */
    return pid > 0 && getsid((pid_t) pid) == (pid_t) pid ? (pid_t) pid : 0;
}

int tool_gone(const Tool *t)
{
    if (*t->remote || !*t->start || *t->stop || tool_pid(t))
        return 0;
    char path[1300];
    snprintf(path, sizeof path, "%s/%s.pid", run_dir(), t->id);
    return access(path, F_OK) == 0 ? 1 : 2;     /* tool_stop takes the file away */
}

/* another machine's helper: its item there, as last asked */
static int remote_item(const Tool *t, RemoteItem *it)
{
    return *t->remote && remote_find(t->remote, t->id, it);
}

int tool_state(const Tool *t)
{
    if (*t->remote) {
        RemoteItem it;
        if (!remote_item(t, &it) || !remote_runs(&it))
            return TOOL_STOPPED;
        return answers(t) ? TOOL_RUNNING : TOOL_STARTING;
    }
    if (t->built) {                     /* several on one port: only by its own pid */
        if (!tool_pid(t))
            return TOOL_STOPPED;
        if (!answers(t))
            return TOOL_STARTING;
        return TOOL_RUNNING;
    }
    int has_port = *t->address != 0;
    if (kept(t) && tool_pid(t)) {
        if (has_port && !answers(t))
            return TOOL_STARTING;
        return TOOL_RUNNING;
    }
    if (has_port)
        return answers(t) ? TOOL_RUNNING : TOOL_STOPPED;
    return kept(t) ? TOOL_STOPPED : TOOL_UNKNOWN;
}

/* ---- running things ---- */
void path_expand(const char *in, char *out, size_t n)
{
    if (in[0] == '~' && (in[1] == '/' || !in[1]))      /* not "~somebody/…" */
        snprintf(out, n, "%s%s", home(), in + 1);
    else
        snprintf(out, n, "%s", in);
}

/* the LoRA folder for the tools' start lines (--lora-model-dir "$SLYNX_LORAS"): AIcoveSX's personas,
 * each with its own LoRAs in <persona>/loras; sd-server looks in subfolders and is asked for
 * "<persona>/loras/<file>" */
void tools_loras_dir(char *out, size_t n)
{
    path_expand("~/AIcoveSX/personas", out, n);
}

static void loras_env(void)
{
    char p[1024];
    tools_loras_dir(p, sizeof p);
    setenv("SLYNX_LORAS", p, 1);
}

/* a program on its own: forked twice, so it's nobody's child here (no zombie when it ends, and
 * its pid is gone then); child() runs in it. The program's pid back, 0 when it failed. */
static pid_t detached(void (*child)(const void *arg), const void *arg)
{
    int pp[2];
    if (pipe(pp))
        return 0;
    pid_t p = fork();
    if (p == 0) {
        close(pp[0]);
        pid_t g = fork();
        if (g == 0) {
            close(pp[1]);
            setsid();
            child(arg);
            _exit(127);
        }
        if (write(pp[1], &g, sizeof g) != (ssize_t) sizeof g) { /* the parent sees 0 */ }
        _exit(0);
    }
    close(pp[1]);
    pid_t g = 0;
    if (p > 0) {
        if (read(pp[0], &g, sizeof g) != (ssize_t) sizeof g)
            g = 0;
        waitpid(p, NULL, 0);
    }
    close(pp[0]);
    return g > 0 ? g : 0;
}

/* in a terminal window that stays until Enter (sudo and questions are answered there) */
static void run_terminal(const void *arg)
{
    loras_env();
    char cmd[400];                      /* the terminal libslynx picks; its options stay words */
    snprintf(cmd, sizeof cmd, "exec %s %s sh -c \"$1\"", sx_terminal(), sx_terminal_run_flag());
    execl("/bin/sh", "sh", "-c", cmd, "sh", (const char *) arg, (char *) NULL);
}

void tool_terminal(const char *script, const char *folder)
{
    char cmd[4096], dir[1024];
    path_expand(*folder ? folder : "~", dir, sizeof dir);
    char q[1100];
    snprintf(cmd, sizeof cmd, "cd %s && { %s\n}; printf '\\n[finished - press Enter to close] '; read _",
             sx_sh_quote(dir, q, sizeof q), script);
    detached(run_terminal, cmd);
}

/* in the background, its own session; output to the log; 1 started */
static struct { char dir[1024], out[1300]; const char *script; } BG;

static void run_background(const void *arg)
{
    (void) arg;
    loras_env();
    int fd = open(BG.out, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    int nul = open("/dev/null", O_RDONLY);
    if (fd >= 0) {
        dup2(fd, 1);
        dup2(fd, 2);
    }
    if (nul >= 0)
        dup2(nul, 0);
    if (chdir(BG.dir) != 0)
        _exit(126);
    execl("/bin/sh", "sh", "-c", BG.script, (char *) NULL);
}

/* in the background, its own session; its output to the log (kept) or nowhere; its pid */
static pid_t in_background(const Tool *t, const char *script, int keep)
{
    path_expand(*t->folder ? t->folder : "~", BG.dir, sizeof BG.dir);
    sx_mkdirs(run_dir(), 0755);         /* ~/.cache/slynx may not be there yet (a new account) */
    if (keep)
        snprintf(BG.out, sizeof BG.out, "%s/%s.log", run_dir(), t->id);
    else
        snprintf(BG.out, sizeof BG.out, "/dev/null");
    BG.script = script;
    return detached(run_background, NULL);
}

/* ---- the idle stop ---- */
int tool_idle_watch = 1, tool_idle_for;

void tool_used_file(const Tool *t, char *out, size_t n)
{
    snprintf(out, n, "%s/%s.used", run_dir(), t->id);
}

/* busy: a program waits for its answer (a picture being painted, a voice being made): <id>.busy with
 * that program's pid, while it waits; such a helper is never stopped to make room */
static void busy_mark(const Tool *t, char *out, size_t n)
{
    snprintf(out, n, "%s/%s.busy", run_dir(), t->id);
}

void tool_busy(const Tool *t, int on)
{
    if (*t->remote)
        return;
    char p[1300];
    busy_mark(t, p, sizeof p);
    if (!on) {
        unlink(p);
        return;
    }
    sx_mkdirs_for(p, 0755);
    FILE *f = fopen(p, "we");
    if (f) {
        fprintf(f, "%d\n", (int) getpid());
        fclose(f);
    }
}

int tool_was_busy, tool_busy_ask;

int port_in_use(int port)
{
    static const char *const LIST[] = { "/proc/net/tcp", "/proc/net/tcp6" };
    int count = 0;
    for (int k = 0; k < 2; k++) {
        FILE *f = fopen(LIST[k], "re");
        char line[400];
        unsigned at, state;
        while (f && fgets(line, sizeof line, f))    /* "0: 0100007F:1EB4 0100007F:D8A2 01 …": 01 connected */
            count += sscanf(line, " %*d: %*[0-9A-Fa-f]:%x %*[0-9A-Fa-f]:%*x %x", &at, &state) == 2 && (int) at == port &&
                     state == 1;
        if (f)
            fclose(f);
    }
    return count;
}

int tool_is_busy(const Tool *t)
{
    if (tool_busy_ask && *t->address) {     /* another machine's program marks nothing here: its connection says it */
        char host[256], port[16];
        where(t, host, sizeof host, port, sizeof port);
        if (port_in_use(atoi(port)))
            return 1;
    }
    char p[1300];
    busy_mark(t, p, sizeof p);
    FILE *f = fopen(p, "re");
    int pid = 0;
    if (!f)
        return 0;
    if (fscanf(f, "%d", &pid) != 1)
        pid = 0;
    fclose(f);
    struct stat st;                     /* its waiter gone, or hours old: not busy any more */
    if (pid <= 0 || kill(pid, 0) != 0 || stat(p, &st) != 0 || time(NULL) - st.st_mtime > 2 * 3600) {
        unlink(p);
        return 0;
    }
    return 1;
}

void tool_used(const Tool *t)
{
    if (*t->remote)
        return;
    char stamp[1300];
    tool_used_file(t, stamp, sizeof stamp);
    sx_mkdirs_for(stamp, 0755);
    int fd = open(stamp, O_WRONLY | O_CREAT | O_CLOEXEC, 0644);
    if (fd >= 0) {
        futimens(fd, NULL);         /* now */
        close(fd);
    }
}

/* a helper's idle minutes: the voice its own (AI → Voice: 1 by default, "defaults" as the rest), the
 * others AI → Defaults' (llama_idle_minutes); 0 never */
static int idle_minutes(const Tool *t)
{
    if (tool_kind(t->id) == TOOL_KIND_VOICE) {
        const char *v = sx_setting_get("ai", "voice-idle-stop");
        if (!v || !*v)
            return 1;
        if (strcmp(v, "defaults")) {
            int m = atoi(v);
            return m > 0 ? m : 1;
        }
    }
    return llama_idle_minutes();
}

/* the CPU time (clock ticks) of every process in the group, the session it leads */
static unsigned long long group_ticks(pid_t group)
{
    unsigned long long sum = 0;
    DIR *d = opendir("/proc");
    struct dirent *e;
    while (d && (e = readdir(d))) {
        if (e->d_name[0] < '1' || e->d_name[0] > '9')
            continue;
        char path[300], buf[1024];
        snprintf(path, sizeof path, "/proc/%s/stat", e->d_name);
        FILE *f = fopen(path, "re");
        size_t k = f ? fread(buf, 1, sizeof buf - 1, f) : 0;
        if (f)
            fclose(f);
        buf[k] = 0;
        char *close_ = strrchr(buf, ')');   /* after the name, which may hold anything */
        int pgrp = 0;
        unsigned long long ut = 0, st = 0;
        if (close_ && sscanf(close_ + 2, "%*c %*d %d %*d %*d %*d %*u %*u %*u %*u %*u %llu %llu", &pgrp, &ut, &st) == 3 &&
            pgrp == (int) group)
            sum += ut + st;
    }
    if (d)
        closedir(d);
    return sum;
}

int tool_stop(const Tool *t, char *msg, int len);

/* a process of its own beside the helper: every 30 s, has nobody used it for the idle minutes?
 * Then it's stopped. It ends with the helper it was started for. */
static void watch_idle(const Tool *t, pid_t helper)
{
    pid_t p = fork();
    if (p != 0) {
        if (p > 0)
            while (waitpid(p, NULL, 0) < 0 && errno == EINTR)
                ;
        return;
    }
    if (fork() != 0)
        _exit(0);
    setsid();
    sx_close_from(0);
    Tool me = *t;
    char stamp[1300];
    tool_used_file(&me, stamp, sizeof stamp);
    tool_used(&me);                 /* just started: it counts as used */
    long hz = sysconf(_SC_CLK_TCK);
    unsigned long long was = group_ticks(helper);
    for (;;) {
        sleep(30);
        if (tool_pid(&me) != helper)
            break;                  /* stopped, or started anew (with its own watcher) */
        unsigned long long now = group_ticks(helper);
        if (now > was + (unsigned long long) (hz > 0 ? hz : 100))
            tool_used(&me);         /* busy: more than a second of CPU in 30 s */
        was = now;
        int m = tool_idle_for > 0 ? tool_idle_for : idle_minutes(&me);
        struct stat st;
        if (m <= 0 || stat(stamp, &st) != 0)
            continue;
        if (time(NULL) - st.st_mtime >= (time_t) m * 60) {
            char msg[300];
            tool_stop(&me, msg, sizeof msg);
            break;
        }
    }
    _exit(0);
}

int tool_stop(const Tool *t, char *msg, int len)
{
    if (*t->remote) {
        RemoteItem it;
        if (!remote_item(t, &it)) {
            snprintf(msg, (size_t) len, "%s", _("Nothing runs there."));
            return 1;
        }
        return remote_stop_port(remote_local_port(&it), msg, len);
    }
    if (*t->stop) {
        if (t->terminal)
            tool_terminal(t->stop, t->folder);
        else
            in_background(t, t->stop, 0);
        snprintf(msg, (size_t) len, _("Stopping %s …"), t->title);
        return 1;
    }
    pid_t pid = tool_pid(t);
    if (!pid) {
        snprintf(msg, (size_t) len, _("%s isn't running here."), t->title);
        return 0;
    }
    char path[1300];
    snprintf(path, sizeof path, "%s/%s.pid", run_dir(), t->id);
    unlink(path);                       /* first: whoever waits for it sees it's stopped, not that it died (tool_gone) */
    kill(-pid, SIGTERM);
    for (int i = 0; i < 30 && kill(-pid, 0) == 0; i++)
        usleep(100000);
    if (kill(-pid, 0) == 0)
        kill(-pid, SIGKILL);
    snprintf(msg, (size_t) len, _("%s stopped."), t->title);
    return 1;
}

int tool_start(const Tool *all, int n, const Tool *t, char *msg, int len)
{
    if (*t->remote) {
        RemoteItem it;
        if (!remote_item(t, &it)) {
            snprintf(msg, (size_t) len, _("%s isn't known on %s any more."), t->title, t->remote);
            return 0;
        }
        return remote_start(&it, msg, len);
    }
    if (!*t->start) {
        snprintf(msg, (size_t) len, _("%s has no start command."), t->title);
        return 0;
    }
    tool_was_busy = 0;
    /* a built one: whatever of its kind runs here goes first (the built ones share a port; one
     * picture model or one listener at a time on the GPU, as hand-made ones say with not_with), never in the
     * middle of its work */
    for (int i = 0; t->built && i < n; i++)
        if (!*all[i].remote && strcmp(all[i].id, t->id) && tool_kind(all[i].id) == tool_kind(t->id) &&
            tool_state(&all[i]) >= TOOL_STARTING && tool_is_busy(&all[i])) {
            tool_was_busy = 1;
            snprintf(msg, (size_t) len, _("%s waits: %s is busy, and both don't fit."), t->title, all[i].title);
            return 0;
        }
    for (int i = 0; t->built && i < n; i++)
        if (!*all[i].remote && strcmp(all[i].id, t->id) && tool_kind(all[i].id) == tool_kind(t->id) &&
            tool_state(&all[i]) >= TOOL_STARTING) {
            char m[200];
            tool_stop(&all[i], m, sizeof m);
            for (int k = 0; k < 30 && tool_pid(&all[i]); k++)
                usleep(100000);
        }
    /* the ones that can't run together with it go first */
    char list[256];
    snprintf(list, sizeof list, "%s", t->not_with);
    for (char *s = strtok(list, ", "); s; s = strtok(NULL, ", "))
        for (int i = 0; i < n; i++)
            if (!strcmp(all[i].id, s) && strcmp(all[i].id, t->id) && tool_state(&all[i]) >= TOOL_STARTING) {
                char m[200];
                tool_stop(&all[i], m, sizeof m);
            }
    /* room on this machine's GPU (gpufit.c): what's in the way steps aside. Another
     * machine's model takes nothing here. */
    if (gpu_user(t) && tool_state(t) < TOOL_STARTING) {
        char busy[128];
        if (!tools_make_room(all, n, t, fit_need(t->start), t->not_with_model, busy, sizeof busy)) {
            tool_was_busy = 1;
            snprintf(msg, (size_t) len, _("%s waits: %s is busy, and both don't fit."), t->title, busy);
            return 0;
        }
    }
    if (kept(t)) {
        if (tool_state(t) >= TOOL_STARTING) {
            snprintf(msg, (size_t) len, _("%s is already running."), t->title);
            return 0;
        }
        pid_t p = in_background(t, t->start, 1);
        if (p <= 0) {
            snprintf(msg, (size_t) len, _("Couldn't start %s."), t->title);
            return 0;
        }
        char path[1300];
        snprintf(path, sizeof path, "%s/%s.pid", run_dir(), t->id);
        FILE *f = fopen(path, "w");
        if (f) {
            fprintf(f, "%d\n", (int) p);
            fclose(f);
        }
        if (tool_kind(t->id) != TOOL_KIND_NONE && tool_idle_watch)
            watch_idle(t, p);       /* (started for another machine: that one stops it) */
        tool_idle_watch = 1;
        tool_idle_for = 0;
        snprintf(msg, (size_t) len, _("Starting %s …"), t->title);
        return 1;
    }
    if (t->terminal)
        tool_terminal(t->start, t->folder);
    else
        in_background(t, t->start, 0);
    snprintf(msg, (size_t) len, _("Starting %s …"), t->title);
    return 1;
}

/* a helper that takes GPU memory here: pictures, voice, listening, or one marked never-together */
int gpu_user(const Tool *t)
{
    int k = tool_kind(t->id);
    return !*t->remote && (k == TOOL_KIND_PICTURES || k == TOOL_KIND_VOICE || k == TOOL_KIND_LISTEN ||
                           t->not_with_model);
}

static void stop_and_wait(const Tool *t)
{
    char m[200];
    tool_stop(t, m, sizeof m);
    for (int k = 0; k < 50 && tool_pid(t); k++)     /* its memory free first */
        usleep(100000);
}

/* room for one that starts (self, NULL the chat model) needing need bytes, by the choice (gpufit.c):
 * together: nothing; one at a time: every other GPU user here goes, the chat model too; Auto: on a small
 * card the same, on a bigger one the other helpers step aside until all that's left fits, the chat model last.
 * What runs on the processor beside a card (0 bytes) isn't in the way, and needs no room. One marked
 * never-together (turns) always takes turns with the chat model. A busy helper (tool_busy) is never stopped:
 * when one is in the way, nothing more is stopped, 0, and busy says which. */
int tools_make_room(const Tool *all, int n, const Tool *self, long long need, int turns, char *busy, size_t bn)
{
    static long long takes[TOOL_MAX];   /* each running one's; -1: not here, or not running */
    static char works[TOOL_MAX];        /* busy */
    static char line[LLAMA_OPTIONS + 6000];
    int mode = fit_mode(), model = self && llama_running_line(line, sizeof line);
    int every = mode == FIT_TURNS || (mode == FIT_AUTO && fit_auto_turns(NULL, 0));
    long long model_takes = model ? fit_need(line) : 0, sum = need + model_takes, idle = 0;
    if (busy && bn)
        *busy = 0;
    for (int i = 0; i < n && i < TOOL_MAX; i++) {
        const Tool *o = &all[i];
        int here = !(self && !strcmp(o->id, self->id)) && gpu_user(o) && tool_state(o) >= TOOL_STARTING;
        takes[i] = here ? fit_need(o->start) : -1;
        works[i] = here && tool_is_busy(o);
        sum += here ? takes[i] : 0;
        idle += here && !works[i] ? takes[i] : 0;
    }
    /* left: what stays when those that may go have gone. A busy one is only waited for when that isn't enough */
#define IN_THE_WAY(bytes, left) \
    (need > 0 && (bytes) > 0 && (mode == FIT_TURNS || (mode == FIT_AUTO && (every || !fit_room(left)))))
    for (int pass = 0; pass < 2; pass++)        /* first the busy ones: one that would have to go is waited for */
        for (int i = 0; i < n && i < TOOL_MAX; i++) {
            const Tool *o = &all[i];
            int forced = !self && o->not_with_model;    /* the chat model loads: never-together ones go */
            if (takes[i] < 0 || works[i] != !pass || !(forced || IN_THE_WAY(takes[i], pass ? sum : sum - idle)))
                continue;
            if (!pass) {
                if (busy && bn)
                    snprintf(busy, bn, "%s", o->title);
                return 0;
            }
            stop_and_wait(o);
            sum -= takes[i];
        }
    if (model && (turns || IN_THE_WAY(model_takes, sum))) {
        char m[200];
        llama_stop_wait(m, sizeof m);
    }
#undef IN_THE_WAY
    return 1;
}

int tools_room_for_model(long long need, char *busy, size_t bn)
{
    static Tool all[TOOL_MAX];
    int n = tools_load(all, TOOL_MAX);
    return tools_make_room(all, n, NULL, need, 0, busy, bn);
}

/* a running AI check (aicheck.c: "pid id" in ai-check.run) ended first, else it starts the next server; 1 there was one */
static int check_ended(void)
{
    char path[1100], line[200] = "", args[400] = "";
    snprintf(path, sizeof path, "%s/.cache/slynx/ai-check.run", home());
    FILE *f = fopen(path, "re");
    if (!f)
        return 0;
    long pid = fgets(line, sizeof line, f) ? atol(line) : 0;
    fclose(f);
    if (pid <= 1)
        return 0;
    snprintf(path, sizeof path, "/proc/%ld/cmdline", pid);     /* a stranger with the number isn't one */
    f = fopen(path, "re");
    size_t n = f ? fread(args, 1, sizeof args - 1, f) : 0;
    if (f)
        fclose(f);
    for (size_t i = 0; i < n; i++)
        if (!args[i])
            args[i] = ' ';
    if (!strstr(args, "--ai check") || kill((pid_t) pid, SIGTERM) != 0)
        return 0;
    for (int i = 0; i < 30 && kill((pid_t) pid, 0) == 0; i++)   /* 3 s */
        usleep(100000);
    return 1;
}

int tools_stop_all(char *msg, int len)
{
    char done[600] = "", m[300];
    size_t used = 0;
    if (check_ended())
        used += (size_t) snprintf(done, sizeof done, "%s", _("the check"));
    if (remote_tunnel(LLAMA_PORT, NULL, 0, NULL, 0)) {     /* another machine's model: there, and the tunnel */
        if (remote_stop_port(LLAMA_PORT, m, sizeof m))
            used += (size_t) snprintf(done + used, sizeof done - used, "%s%s", used ? ", " : "", _("the model"));
    } else if (llama_running(NULL, 0) && llama_stop(m, sizeof m)) {
        used += (size_t) snprintf(done + used, sizeof done - used, "%s%s", used ? ", " : "", _("the model"));
    }
    static Tool all[TOOL_MAX];
    int n = tools_load(all, TOOL_MAX);
    for (int i = 0; i < n && used < sizeof done - 1; i++)
        if (all[i].stop_all && tool_state(&all[i]) >= TOOL_STARTING && tool_stop(&all[i], m, sizeof m))
            used += (size_t) snprintf(done + used, sizeof done - used, "%s%s", used ? ", " : "", all[i].title);
    if (!*done) {
        snprintf(msg, (size_t) len, "%s", _("Nothing ran."));
        return 0;
    }
    /* TRANSLATORS: %s is a list: "the model, Pictures, Voice" */
    snprintf(msg, (size_t) len, _("Stopped: %s"), done);
    return 1;
}

void tool_button(const Tool *t, int i)
{
    if (i >= 0 && i < t->n_buttons)
        tool_terminal(t->button_cmd[i], t->folder);
}

static void run_open(const void *arg)
{
    execlp("xdg-open", "xdg-open", (const char *) arg, (char *) NULL);
}

void tool_open(const Tool *t)
{
    if (!*t->address)
        return;
    char url[300];
    snprintf(url, sizeof url, "%s%s", strstr(t->address, "://") ? "" : "http://", t->address);
    detached(run_open, url);
}

int tool_log(const Tool *t, char *path, int len)
{
    snprintf(path, (size_t) len, "%s/%s.log", run_dir(), t->id);
    return kept(t) && access(path, R_OK) == 0;
}

/* ---- made and changed in the Tool window ---- */
/* the file's name from the tool's name: "Local example.org" → local-example-org; another one there:
 * -2, -3 … */
static void make_id(const char *name, char *id, size_t n)
{
    size_t k = 0;
    int dash = 0;
    for (const char *c = name; *c && k + 1 < n && k < 60; c++) {
        unsigned char u = (unsigned char) *c;
        if ((u >= 'a' && u <= 'z') || (u >= '0' && u <= '9')) {
            if (dash && k)
                id[k++] = '-';
            id[k++] = (char) u;
            dash = 0;
        } else if (u >= 'A' && u <= 'Z') {
            if (dash && k)
                id[k++] = '-';
            id[k++] = (char) (u - 'A' + 'a');
            dash = 0;
        } else {
            dash = 1;
        }
    }
    id[k] = 0;
    if (!k)
        snprintf(id, n, "tool");
    char base[100], path[1300];
    snprintf(base, sizeof base, "%s", id);
    for (int i = 2; i < 1000; i++) {
        snprintf(path, sizeof path, "%s/%s.txt", tools_dir(), id);
        if (access(path, F_OK) != 0)
            return;
        snprintf(id, n, "%.80s-%d", base, i);
    }
}

/* one line of the file: a value never runs over into the next */
static void put(FILE *f, const char *key, const char *v)
{
    if (!v || !*v)
        return;
    fprintf(f, "%s: ", key);
    for (const char *c = v; *c; c++)
        fputc(*c == '\n' || *c == '\r' ? ' ' : *c, f);
    fputc('\n', f);
}

int tool_save(Tool *t, char *msg, int len)
{
    sx_mkdirs(tools_dir(), 0755);
    if (!*t->id)
        make_id(t->title, t->id, sizeof t->id);
    char path[1300], tmp[1400];
    snprintf(path, sizeof path, "%s/%s.txt", tools_dir(), t->id);
    snprintf(tmp, sizeof tmp, "%s.new", path);
    FILE *f = fopen(tmp, "w");
    if (!f) {
        snprintf(msg, (size_t) len, _("Couldn't write %s: %s"), tmp, strerror(errno));
        return 0;
    }
    put(f, "name", t->title);
    put(f, "description", t->desc);
    put(f, "group", t->group);
    put(f, "start", t->start);
    put(f, "stop", t->stop);
    put(f, "folder", t->folder);
    put(f, "address", t->address);
    if (t->terminal)
        put(f, "terminal", "yes");
    put(f, "not_with", t->not_with);
    if (t->stop_all)
        put(f, "stop_everything", "yes");
    if (t->not_with_model)
        put(f, "not_with_model", "yes");
    for (int b = 0; b < t->n_buttons; b++)
        if (*t->button_label[b] && *t->button_cmd[b]) {
            char v[600];
            snprintf(v, sizeof v, "%s | %s", t->button_label[b], t->button_cmd[b]);
            put(f, "button", v);
        }
    fputs(t->extra, f);
    int ok = fflush(f) == 0 && fsync(fileno(f)) == 0;
    ok &= fclose(f) == 0;
    if (!ok || rename(tmp, path) != 0) {
        unlink(tmp);
        snprintf(msg, (size_t) len, _("Couldn't write %s: %s"), path, strerror(errno));
        return 0;
    }
    return 1;
}

int tool_delete(const Tool *t)
{
    char path[1300];
    snprintf(path, sizeof path, "%s/%s.txt", tools_dir(), t->id);
    return unlink(path) == 0;
}
