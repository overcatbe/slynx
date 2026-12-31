/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* slynx's language models, its own: nothing here reads or runs another program's files.
 *
 *   ~/.config/slynx/models/<id>.txt   a model's settings, one "key: value" a line:
 *                                         name: Gemma 4 31B
 *                                         description: one line
 *                                         model: gemma-4-31b-Q4_K_M.gguf     (relative: in the models folder)
 *                                         eyes: mmproj-gemma-4.gguf          (an image model's mmproj, optional)
 *                                         gpu_layers: all | auto | a number  (optional; auto: llama-server's choice)
 *                                         options: -c 32768 --jinja          (the rest, as on llama-server's command line)
 *                                         host: …                            (another machine's: listed, not started here)
 *                                     lines it doesn't know stay as they are when it's saved
 *   ~/.config/slynx/ai                models-dir (~/models), llama-server (else the one in PATH), loras
 *   ~/.cache/slynx/llama-server.log   what the running one says
 *   ~/.cache/slynx/llama-used         touched whenever a model is used (llama_used): the idle stop
 *                                     ends a model nobody used for the ai idle-stop minutes (10;
 *                                     "never": it runs until it's stopped)
 *
 * llama-server is started without a shell, its arguments split the way a shell would ("quotes"
 * and 'quotes' and \ escapes), listening on 127.0.0.1:8080 only. "all" GPU layers is sent as 999
 * (a number no model reaches, every version understands it); a model with eyes gets bigger batches
 * (-b/-ub 2048) unless it says otherwise, or pictures don't fit. */
#define _GNU_SOURCE
#include "llama.h"
#include "gpufit.h"
#include "tools.h"
#include "slynx.h"
#include <arpa/inet.h>
#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <glob.h>
#include <netinet/in.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

static const char *home(void)
{
    const char *h = getenv("HOME");
    return h ? h : "";
}

/* a folder with .gguf files in it (or one level down) */
static int has_gguf(const char *dir, int depth)
{
    DIR *d = opendir(dir);
    if (!d)
        return 0;
    int yes = 0;
    struct dirent *e;
    while (!yes && (e = readdir(d))) {
        if (e->d_name[0] == '.')
            continue;
        size_t l = strlen(e->d_name);
        if (l > 5 && !strcasecmp(e->d_name + l - 5, ".gguf")) {
            yes = 1;
        } else if (depth < 1) {
            char p[1200];
            struct stat st;
            snprintf(p, sizeof p, "%s/%s", dir, e->d_name);
            yes = stat(p, &st) == 0 && S_ISDIR(st.st_mode) && has_gguf(p, depth + 1);
        }
    }
    closedir(d);
    return yes;
}

/* nothing set: where the models are, found ("" none) — ~/models, else a "models" folder up to two
 * levels down in your home with .gguf files in it (~/AI-tools/models …) */
int llama_found_models_dir(char *out, size_t n)
{
    char p[1100];
    snprintf(p, sizeof p, "%s/models", home());
    if (has_gguf(p, 0)) {
        snprintf(out, n, "%s", p);
        return 1;
    }
    static const char *const PAT[] = { "%s/*/models", "%s/*/Models", "%s/*/*/models" };
    for (size_t k = 0; k < sizeof PAT / sizeof PAT[0]; k++) {
        char pat[1100];
        snprintf(pat, sizeof pat, PAT[k], home());
        glob_t g;
        int found = 0;
        if (glob(pat, GLOB_ONLYDIR, NULL, &g) == 0)
            for (size_t i = 0; i < g.gl_pathc && !found; i++)
                if (has_gguf(g.gl_pathv[i], 0)) {
                    snprintf(out, n, "%s", g.gl_pathv[i]);
                    found = 1;
                }
        globfree(&g);
        if (found)
            return 1;
    }
    *out = 0;
    return 0;
}

void llama_models_dir(char *out, size_t n)
{
    const char *v = sx_setting_get("ai", "models-dir");
    if (v && *v)
        path_expand(v, out, n);
    else if (!llama_found_models_dir(out, n))
        path_expand("~/models", out, n);
}

void llama_server_path(char *out, size_t n)
{
    const char *v = sx_setting_get("ai", "llama-server");
    *out = 0;
    if (v && *v) {
        char p[1024];
        path_expand(v, p, sizeof p);
        if (access(p, X_OK) == 0)
            snprintf(out, n, "%s", p);
        return;
    }
    if (!sx_which("llama-server", out, n))
        llama_found_server(out, n);
}

/* what follows a project's name in its folder's: 2 nothing (whisper.cpp), 1 a version (-1.9.6, -b7000), 0 the others and
 * what was put aside (-1.9.6-old, .bak) */
static int put_aside(const char *rest)      /* the word on its own: "-old", ".bak2", not "-gold" */
{
    static const char *const ASIDE[] = { "old", "bak", "backup", "orig" };
    for (size_t i = 0; i < sizeof ASIDE / sizeof *ASIDE; i++)
        for (const char *p = strcasestr(rest, ASIDE[i]); p; p = strcasestr(p + 1, ASIDE[i]))
            if ((p == rest || !isalpha((unsigned char) p[-1])) && !isalpha((unsigned char) p[strlen(ASIDE[i])]))
                return 1;
    return 0;
}

static int folder_rank(const char *rest)
{
    if (put_aside(rest))
        return 0;
    return !*rest ? 2 : strpbrk(rest, "0123456789") ? 1 : 0;
}

/* of two such: 1 when b goes before a. By rank, then the newest version (1.10 before 1.9); the same version: without
 * an addition first (1.9.6 before 1.9.6-rc1) */
static int goes_before(const char *a, const char *b)
{
    int ra = folder_rank(a), rb = folder_rank(b);
    if (ra != rb || ra != 1)
        return rb > ra;
    a = strpbrk(a, "0123456789"), b = strpbrk(b, "0123456789");
    size_t la = strspn(a, "0123456789."), lb = strspn(b, "0123456789.");
    while (la && a[la - 1] == '.')      /* 1.9.6.new: the last dot isn't the version's */
        la--;
    while (lb && b[lb - 1] == '.')
        lb--;
    char va[64], vb[64];
    snprintf(va, sizeof va, "%.*s", (int) la, a);
    snprintf(vb, sizeof vb, "%.*s", (int) lb, b);
    int c = strverscmp(vb, va);
    if (c)
        return c > 0;
    return !a[la] || !b[lb] ? a[la] && !b[lb] : strverscmp(b, a) > 0;
}

/* a server not in PATH, where its project usually ends up, built or unpacked: ~/llama.cpp, ~/src/llama.cpp-b1234,
 * ~/AI-tools/llama.cpp, /opt/llama.cpp … The same for whisper.cpp & stable-diffusion.cpp (aiservers.c); "" none */
int ai_found_program(const char *project, const char *prog, char *out, size_t n)
{
    char name[64];                      /* unpacked: llama-b1234, not llama.cpp */
    snprintf(name, sizeof name, "%.*s", (int) strcspn(project, "."), project);
    const char *const PAT[][3] = {      /* where, its folder's name, the program's folder in it */
        { "~/", project, "/build/bin" }, { "~/*/", project, "/build/bin" }, { "~/", name, "" }, { "~/*/", name, "" },
        { "~/", project, "/bin" }, { "~/*/", project, "/bin" }, { "~/.local/bin", NULL, NULL },
        { "/opt/", project, "/build/bin" }, { "/opt/", name, "" }, { "/opt/", project, "/bin" },
    };
    char aside[1100] = "";              /* one that was put aside: only when there's no other, wherever that is */
    for (size_t k = 0; k < sizeof PAT / sizeof PAT[0]; k++) {
        const char *where = PAT[k][0], *h = *where == '~' ? home() : "";
        char pat[1100];
        if (!(PAT[k][1] ? sx_fits(pat, "%s%s%s*%s/%s", h, where + (*where == '~'), PAT[k][1], PAT[k][2], prog)
                        : sx_fits(pat, "%s%s/%s", h, where + 1, prog)))
            continue;
        glob_t g;
        int found = 0;
        char best[256] = "", rest[256] = "";    /* after the project's name in its folder's */
        if (glob(pat, 0, NULL, &g) == 0)
            for (size_t i = 0; i < g.gl_pathc; i++) {
                const char *p = g.gl_pathv[i];
                if (access(p, X_OK) != 0)
                    continue;
                if (PAT[k][1]) {
                    int dir = (int) (strlen(p) - strlen(PAT[k][2]) - strlen(prog) - 1), at = dir;
                    while (at > 0 && p[at - 1] != '/')
                        at--;
                    at += (int) strlen(PAT[k][1]);
                    const char *more = project + strlen(PAT[k][1]);     /* found as llama: the .cpp is no addition */
                    if (*more && !strncmp(p + at, more, strlen(more)))
                        at += (int) strlen(more);
                    snprintf(rest, sizeof rest, "%.*s", dir - at, p + at);
                }
                if (found && !goes_before(best, rest))
                    continue;
                snprintf(out, n, "%s", p);
                snprintf(best, sizeof best, "%s", rest);
                found = 1;
            }
        globfree(&g);
        if (found && !(PAT[k][1] && put_aside(best)))
            return 1;
        if (found && !*aside)
            snprintf(aside, sizeof aside, "%s", out);
    }
    snprintf(out, n, "%s", aside);
    return *aside != 0;
}

int llama_found_server(char *out, size_t n) { return ai_found_program("llama.cpp", "llama-server", out, n); }

void llama_launchers_dir(char *out, size_t n)
{
    sx_config_path("slynx/models", out, n);
}

void llama_launcher_path(const char *id, char *out, size_t n)
{
    char d[1024];
    llama_launchers_dir(d, sizeof d);
    snprintf(out, n, "%s/%.90s.txt", d, id);
}

void llama_file(const char *f, char *out, size_t n)
{
    if (f[0] == '/' || f[0] == '~') {
        path_expand(f, out, n);
    } else {
        char d[1024];
        llama_models_dir(d, sizeof d);
        snprintf(out, n, "%.600s/%.400s", d, f);
    }
}

static int by_name(const void *a, const void *b)
{
    const Launcher *x = a, *y = b;
    if (!!*x->host != !!*y->host)
        return *x->host ? 1 : -1;       /* this machine's first */
    return strcasecmp(x->name, y->name);
}

int llama_launchers_load(Launcher *l, int max)
{
    char d[1024], pat[1100];
    llama_launchers_dir(d, sizeof d);
    snprintf(pat, sizeof pat, "%s/*.txt", d);
    glob_t g;
    if (glob(pat, 0, NULL, &g) != 0)
        return 0;
    int n = 0;
    for (size_t i = 0; i < g.gl_pathc && n < max; i++) {
        FILE *f = fopen(g.gl_pathv[i], "re");
        if (!f)
            continue;
        Launcher *x = &l[n];
        memset(x, 0, sizeof *x);
        const char *b = strrchr(g.gl_pathv[i], '/') + 1;
        snprintf(x->id, sizeof x->id, "%.*s", (int) (strlen(b) - 4), b);
        char line[LLAMA_OPTIONS + 300], k[32], v[LLAMA_OPTIONS + 100];
        while (fgets(line, sizeof line, f)) {
            if (sscanf(line, "%31[a-z_]: %4195[^\n]", k, v) != 2)
                continue;
            if (!strcmp(k, "name"))
                snprintf(x->name, sizeof x->name, "%.127s", v);
            else if (!strcmp(k, "description"))
                snprintf(x->desc, sizeof x->desc, "%.299s", v);
            else if (!strcmp(k, "model"))
                snprintf(x->model, sizeof x->model, "%.299s", v);
            else if (!strcmp(k, "eyes"))
                snprintf(x->eyes, sizeof x->eyes, "%.299s", v);
            else if (!strcmp(k, "host"))
                snprintf(x->host, sizeof x->host, "%.63s", v);
            else if (!strcmp(k, "gpu_layers"))
                snprintf(x->layers, sizeof x->layers, "%.31s", v);
            else if (!strcmp(k, "options"))
                snprintf(x->options, sizeof x->options, "%.*s", LLAMA_OPTIONS - 1, v);
        }
        fclose(f);
        if (!*x->name)
            memcpy(x->name, x->id, strlen(x->id) + 1);     /* id (96) fits name (128) */
        if (*x->model) {
            char full[1100];
            llama_file(x->model, full, sizeof full);
            x->present = access(full, R_OK) == 0;
        }
        n++;
    }
    globfree(&g);
    qsort(l, (size_t) n, sizeof *l, by_name);
    return n;
}

pid_t llama_running(char *model, size_t n)
{
    if (model && n)
        *model = 0;
    DIR *d = opendir("/proc");
    if (!d)
        return 0;
    pid_t found = 0;
    char mp[1100] = "";                 /* its model file (what it took is learned under it) */
    struct dirent *e;
    while (!found && (e = readdir(d))) {
        if (!isdigit((unsigned char) e->d_name[0]))
            continue;
        char p[300], comm[32] = "";
        snprintf(p, sizeof p, "/proc/%s/comm", e->d_name);
        FILE *f = fopen(p, "re");
        if (!f)
            continue;
        if (fgets(comm, sizeof comm, f))
            comm[strcspn(comm, "\n")] = 0;
        fclose(f);
        struct stat st;
        snprintf(p, sizeof p, "/proc/%s", e->d_name);
        if (strcmp(comm, "llama-server") || stat(p, &st) != 0 || st.st_uid != getuid())
            continue;                   /* yours only */
        char state = 0;                 /* a dead one nobody has reaped yet (Z) doesn't run */
        snprintf(p, sizeof p, "/proc/%s/stat", e->d_name);
        f = fopen(p, "re");
        if (f) {
            char sb[512];
            size_t sn = fread(sb, 1, sizeof sb - 1, f);
            sb[sn] = 0;
            fclose(f);
            char *close = strrchr(sb, ')');
            if (close && close[1] == ' ')
                state = close[2];
        }
        if (state == 'Z' || state == 'X')
            continue;
        snprintf(p, sizeof p, "/proc/%s/cmdline", e->d_name);
        f = fopen(p, "re");
        if (!f)
            continue;
        char buf[8192];
        size_t got = fread(buf, 1, sizeof buf - 1, f);
        fclose(f);
        buf[got] = 0;
        int port = LLAMA_PORT;          /* llama-server's own default */
        for (size_t i = 0; i < got;) {
            const char *arg = buf + i;
            size_t al = strlen(arg);
            if ((!strcmp(arg, "-m") || !strcmp(arg, "--model")) && i + al + 1 < got) {
                snprintf(mp, sizeof mp, "%s", arg + al + 1);
                if (model)
                    snprintf(model, n, "%s", arg + al + 1);
            }
            if (!strcmp(arg, "--port") && i + al + 1 < got)
                port = atoi(arg + al + 1);
            else if (!strncmp(arg, "--port=", 7))
                port = atoi(arg + 7);
            i += al + 1;
        }
        if (port != LLAMA_PORT) {       /* on another port: a helper (the voice server …), not the model */
            if (model && n)
                *model = 0;
            *mp = 0;
            continue;
        }
        found = (pid_t) atoi(e->d_name);
    }
    closedir(d);
    return found;
}

/* the running one's command line, a word a line (gpufit.c: what it takes); 0 none */
int llama_running_line(char *out, size_t n)
{
    char p[64];
    pid_t pid = llama_running(NULL, 0);
    *out = 0;
    snprintf(p, sizeof p, "/proc/%d/cmdline", (int) pid);
    FILE *f = pid > 0 ? fopen(p, "re") : NULL;
    if (!f)
        return 0;
    size_t got = fread(out, 1, n - 1, f);
    fclose(f);
    while (got && !out[got - 1])
        got--;
    out[got] = 0;
    for (size_t i = 0; i < got; i++)
        if (!out[i])
            out[i] = '\n';
    return got > 0;
}

/* ---- the command line ---- */
typedef struct {
    char *v[LLAMA_OPTIONS / 2 + 100];   /* the options' words, and ours */
    int n;
    char store[LLAMA_OPTIONS + 6000];
    size_t used;
} Argv;

static int add(Argv *a, const char *s)
{
    size_t l = strlen(s) + 1;
    if (a->n >= (int) (sizeof a->v / sizeof a->v[0]) - 2 || a->used + l > sizeof a->store)
        return 0;
    memcpy(a->store + a->used, s, l);
    a->v[a->n++] = a->store + a->used;
    a->used += l;
    a->v[a->n] = NULL;
    return 1;
}

/* "options:" into words, the way sh splits them (no variables, no globbing: words only); 0 when a
 * quote never ends */
static int split(Argv *a, const char *s)
{
    char w[LLAMA_OPTIONS];
    while (*s) {
        while (*s == ' ' || *s == '\t')
            s++;
        if (!*s)
            break;
        size_t k = 0;
        while (*s && *s != ' ' && *s != '\t' && k < sizeof w - 1) {
            if (*s == '\'' || *s == '"') {
                char q = *s++;
                while (*s && *s != q && k < sizeof w - 1) {
                    if (q == '"' && *s == '\\' && (s[1] == '"' || s[1] == '\\'))
                        s++;
                    w[k++] = *s++;
                }
                if (*s != q)
                    return 0;
                s++;
            } else if (*s == '\\' && s[1]) {
                w[k++] = s[1];
                s += 2;
            } else {
                w[k++] = *s++;
            }
        }
        w[k] = 0;
        if (!add(a, w))
            return 0;
    }
    return 1;
}

static int has(const Argv *a, const char *x, const char *y, const char *z)
{
    for (int i = 0; i < a->n; i++)
        if (!strcmp(a->v[i], x) || (y && !strcmp(a->v[i], y)) || (z && !strcmp(a->v[i], z)))
            return 1;
    return 0;
}

/* ---- the idle stop ---- */
int llama_idle_watch = 1, llama_idle_for;
static void cache_file(const char *name, char *out, size_t n)
{
    const char *c = getenv("XDG_CACHE_HOME");
    if (c && *c == '/')
        snprintf(out, n, "%s/slynx/%s", c, name);
    else
        snprintf(out, n, "%s/.cache/slynx/%s", home(), name);
}

void llama_log(char *out, size_t n)
{
    cache_file("llama-server.log", out, n);
}

void llama_used(void)
{
    char path[1100];
    cache_file("llama-used", path, sizeof path);
    sx_mkdirs_for(path, 0755);
    int fd = open(path, O_WRONLY | O_CREAT | O_CLOEXEC, 0644);
    if (fd >= 0) {
        futimens(fd, NULL);         /* now */
        close(fd);
    }
}

int llama_idle_minutes(void)
{
    const char *v = sx_setting_get("ai", "idle-stop");
    if (v && !strcasecmp(v, "never"))
        return 0;
    int m = v && *v ? atoi(v) : 10;
    return m > 0 ? m : 10;
}

/* what the model's server says of its work (/slots: is_processing, and each slot's last job, id_task): *busy, *jobs the
 * sum of the last jobs. 0: it doesn't say (--no-slots, a key, still loading). A socket of our own: watch_idle has no
 * files open, not even 0 to 2 */
static int server_work(int *busy, long long *jobs)
{
    static const char ASK[] = "GET /slots HTTP/1.0\r\nHost: 127.0.0.1\r\nConnection: close\r\n\r\n";
    struct sockaddr_in at = { .sin_family = AF_INET, .sin_port = htons(LLAMA_PORT), .sin_addr.s_addr = htonl(INADDR_LOOPBACK) };
    struct timeval wait = { .tv_sec = 5 };
    int s = socket(AF_INET, SOCK_STREAM | SOCK_CLOEXEC, 0), ok = 0;
    if (s < 0)
        return 0;
    setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, &wait, sizeof wait);
    setsockopt(s, SOL_SOCKET, SO_SNDTIMEO, &wait, sizeof wait);
    char *t = NULL;
    size_t n = 0;
    if (connect(s, (struct sockaddr *) &at, sizeof at) == 0 && send(s, ASK, sizeof ASK - 1, MSG_NOSIGNAL) == (ssize_t) sizeof ASK - 1)
        for (ssize_t got = 1; got > 0 && n < 4 << 20; n += got > 0 ? (size_t) got : 0) {
            char *more = realloc(t, n + 16385);
            if (!more)
                break;
            t = more;
            got = recv(s, t + n, 16384, 0);
        }
    close(s);
    if (t) {
        t[n] = 0;
        ok = !strncmp(t, "HTTP/1.", 7) && !strncmp(t + 8, " 200", 4);
        *busy = strstr(t, "\"is_processing\":true") != NULL;
        *jobs = 0;
        for (const char *p = t; (p = strstr(p, "\"id_task\":")); p += 10)
            *jobs += atoll(p + 10);
    }
    free(t);
    return ok;
}

/* a process of its own beside the model: every 30 s, has nobody used it for the idle minutes? Then
 * it's stopped. slynx's programs say when they use it (llama_used), others are seen by the server's work.
 * It ends with the model it was started for (another start has its own). */
static void watch_idle(void)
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
    pid_t model = 0;
    for (int i = 0; i < 40 && !model; i++) {    /* the model it watches: the one just started */
        sleep(1);
        model = llama_running(NULL, 0);
    }
    char stamp[1100];
    cache_file("llama-used", stamp, sizeof stamp);
    long long last = -1;
    while (model) {
        sleep(30);
        char p_[64];
        snprintf(p_, sizeof p_, "/proc/%d", (int) model);
        if (access(p_, F_OK) != 0 || llama_running(NULL, 0) != model)
            break;                  /* stopped, or another one runs (with its own watcher) */
        int busy = 0;
        long long jobs = 0;
        if (server_work(&busy, &jobs)) {
            if (busy || (last >= 0 && jobs != last))
                llama_used();           /* it answers, or has since the last look */
            last = jobs;
        }
        int m = llama_idle_for > 0 ? llama_idle_for : llama_idle_minutes();
        struct stat st;
        if (m <= 0 || stat(stamp, &st) != 0)
            continue;
        if (time(NULL) - st.st_mtime >= (time_t) m * 60) {
            char m[200];
            llama_stop(m, sizeof m);    /* (it notes which one ends: a start just now waits for that) */
            break;
        }
    }
    _exit(0);
}

/* room for it (what's in the way here steps aside first); 0: a busy helper is in the way (msg) */
static int fit_room_model(const Argv *a, char *msg, int len)
{
    char line[sizeof a->store + 1], busy[128];
    size_t l = 0;
    for (int i = 0; i < a->n; i++)
        l += (size_t) snprintf(line + l, sizeof line - l, "%s\n", a->v[i]);     /* (store holds them all, their ends too) */
    if (tools_room_for_model(fit_need(line), busy, sizeof busy))
        return 1;
    snprintf(msg, (size_t) len, _("The model waits: %s is busy, and both don't fit."), busy);
    return 0;
}

/* on its own: its own session, nobody's child here, its output into the log */
static int launch(Argv *a, char *msg, int len)
{
    char dir[1024], log[1100];
    const char *c = getenv("XDG_CACHE_HOME");
    if (c && *c == '/')
        snprintf(dir, sizeof dir, "%s/slynx", c);
    else
        snprintf(dir, sizeof dir, "%s/.cache/slynx", home());
    sx_mkdirs(dir, 0755);
    snprintf(log, sizeof log, "%s/llama-server.log", dir);
    pid_t p = fork();
    if (p < 0) {
        snprintf(msg, (size_t) len, "%s", _("Couldn't start llama-server."));
        return 0;
    }
    if (p == 0) {
        if (fork() != 0)
            _exit(0);
        setsid();
        int in = open("/dev/null", O_RDONLY), out = open(log, O_WRONLY | O_CREAT | O_TRUNC, 0644);
        if (in >= 0)
            dup2(in, 0);
        if (out >= 0) {
            dup2(out, 1);
            dup2(out, 2);
        }
        sx_close_from(3);
        if (chdir(home()) != 0) {
            /* stays where it is */
        }
        execv(a->v[0], a->v);
        _exit(127);
    }
    while (waitpid(p, NULL, 0) < 0 && errno == EINTR)
        ;
    llama_used();                   /* just started: it counts as used */
    if (llama_idle_watch)           /* (started for another machine: that one stops it) */
        watch_idle();
    snprintf(msg, (size_t) len, _("Starting … (a big model takes a moment; its log: %s)"), log);
    return 1;
}

static int base(Argv *a, const char *model, char *msg, int len)
{
    char server[1024], port[16];
    llama_server_path(server, sizeof server);
    if (!*server) {
        snprintf(msg, (size_t) len, "%s", _("llama-server isn't there: set where it is under AI → Chat."));
        return 0;
    }
    if (access(model, R_OK) != 0) {
        snprintf(msg, (size_t) len, _("Its model file is missing: %.300s"), model);
        return 0;
    }
    if (llama_running(NULL, 0)) {
        snprintf(msg, (size_t) len, "%s", _("A model runs already: stop it first."));
        return 0;
    }
    snprintf(port, sizeof port, "%d", LLAMA_PORT);
    a->n = 0;
    a->used = 0;
    return add(a, server) && add(a, "-m") && add(a, model) && add(a, "--host") && add(a, "127.0.0.1") &&
           add(a, "--port") && add(a, port);
}

int llama_start(const Launcher *l, char *msg, int len)
{
    if (*l->host) {
        snprintf(msg, (size_t) len, _("%s runs on %s: it isn't started from here."), l->name, l->host);
        return 0;
    }
    if (!*l->model) {
        snprintf(msg, (size_t) len, _("%s has no model file: Settings."), l->name);
        return 0;
    }
    char model[1100];
    llama_file(l->model, model, sizeof model);
    static Argv a;
    if (!base(&a, model, msg, len))
        return 0;
    if (*l->layers && strcmp(l->layers, "auto")) {
        if (strcmp(l->layers, "all") && strspn(l->layers, "0123456789") != strlen(l->layers)) {
            snprintf(msg, (size_t) len, _("%s: GPU layers must be all, auto or a number."), l->name);
            return 0;
        }
        add(&a, "-ngl");
        add(&a, strcmp(l->layers, "all") ? l->layers : "999");
    }
    if (*l->eyes) {
        char eyes[1100];
        llama_file(l->eyes, eyes, sizeof eyes);
        add(&a, "--mmproj");
        add(&a, eyes);
    }
    int at = a.n;
    if (!split(&a, l->options)) {
        snprintf(msg, (size_t) len, _("%s: its options line has a quote that never ends."), l->name);
        return 0;
    }
    if (*l->eyes) {                     /* pictures need room in one batch */
        Argv opts = { .n = 0 };
        for (int i = at; i < a.n; i++)
            add(&opts, a.v[i]);
        if (!has(&opts, "-b", "--batch-size", NULL)) {
            add(&a, "-b");
            add(&a, "2048");
        }
        if (!has(&opts, "-ub", "--ubatch-size", NULL)) {
            add(&a, "-ub");
            add(&a, "2048");
        }
    }
    if (!fit_room_model(&a, msg, len))     /* room on the GPU (gpufit.c) */
        return 0;
    return launch(&a, msg, len);
}

int llama_start_file(const char *path, char *msg, int len)
{
    static Argv a;
    if (!base(&a, path, msg, len))
        return 0;
    add(&a, "-ngl");
    add(&a, "999");
    if (!fit_room_model(&a, msg, len))
        return 0;
    return launch(&a, msg, len);
}

/* the one told to stop last is kept by its pid: it may take a while to end (a big model, the middle of an answer) */
int llama_ending(void)
{
    char p[1100];
    cache_file("llama-ending", p, sizeof p);
    FILE *f = fopen(p, "re");
    int pid = 0;
    if (!f)
        return 0;
    if (fscanf(f, "%d", &pid) != 1)
        pid = 0;
    fclose(f);
    return pid > 0 && llama_running(NULL, 0) == (pid_t) pid;
}

int llama_stop(char *msg, int len)
{
    pid_t p = llama_running(NULL, 0);
    if (!p) {
        snprintf(msg, (size_t) len, "%s", _("No model runs."));
        return 1;
    }
    if (kill(p, SIGTERM) != 0) {
        snprintf(msg, (size_t) len, _("Couldn't stop it: %s"), strerror(errno));
        return 0;
    }
    char ef[1100];
    cache_file("llama-ending", ef, sizeof ef);
    sx_mkdirs_for(ef, 0755);
    FILE *f = fopen(ef, "we");
    if (f) {
        fprintf(f, "%d\n", (int) p);
        fclose(f);
    }
    snprintf(msg, (size_t) len, "%s", _("Stopped."));
    return 1;
}

int llama_stop_wait(char *msg, int len)
{
    if (!llama_stop(msg, len))
        return 0;
    for (int i = 0; i < 100 && llama_running(NULL, 0); i++)     /* 10 s: its memory free again */
        usleep(100000);
    if (llama_running(NULL, 0)) {
        snprintf(msg, (size_t) len, "%s", _("The running model doesn't stop."));
        return 0;
    }
    return 1;
}

/* ---- downloads: curl in the background, file by file; a job each in ~/.cache/slynx/downloads:
 *
 *   NAME-STARTED.json       its files' addresses, destinations, sizes and SHA-256; "paused": true
 *   NAME-STARTED.json.why   it gave up: curl's exit code, or LLAMA_DL_DAMAGED
 *   NAME-STARTED.json.sum   a file is all there and being checked
 *   NAME-STARTED.done       the same file once everything is there (forgotten after a day)
 *
 * Whether one goes on is asked of /proc, not of the file: a shell of yours with the job's path on its
 * command line. So one that died (a reboot, kill) shows as stopped, and is never counted as going. ---- */
#define DL_KEEP_DONE 86400

/* sh -c this, slynx-download, the job file, then address, destination, size and SHA-256 ("-": not known)
 * of each file. A connection that drops, or gives nothing for a minute, is tried again every 15 seconds,
 * up to 20 times without a byte more (a server's "no": 3 times); what can't be written isn't tried again.
 * A file gets its name only when its sum is right; a wrong one is deleted, Resume loads it anew */
static const char DL_SCRIPT[] =
    "j=$1; shift; rm -f \"$j.why\" \"$j.sum\"\n"
    "gave_up() { rm -f \"$j.sum\"; echo \"$1\" > \"$j.why\"; exit 1; }\n"
    "while [ $# -ge 4 ]; do\n"
    "  n=0; had=0\n"
    "  while :; do\n"
    "    [ \"$3\" -gt 0 ] && [ -f \"$2.part\" ] && [ \"$(wc -c < \"$2.part\")\" -eq \"$3\" ] && break\n"
    "    curl -s -L -f -C - --connect-timeout 30 --speed-limit 1 --speed-time 60 -A slynx/1.0 -o \"$2.part\" \"$1\"\n"
    "    c=$?\n"
    "    [ $c = 0 ] && break\n"
    "    [ $c = 23 ] && gave_up $c\n"
    "    now=0; [ -f \"$2.part\" ] && now=$(wc -c < \"$2.part\")\n"
    "    [ \"$now\" -gt \"$had\" ] && { n=0; had=$now; }\n"
    "    n=$((n + 1)); most=20; [ $c = 22 ] && most=3\n"
    "    [ $n -ge $most ] && gave_up $c\n"
    "    sleep 15\n"
    "  done\n"
    "  if [ \"$4\" != - ]; then\n"
    "    : > \"$j.sum\"\n"
    "    s=$(sha256sum < \"$2.part\") || gave_up 200\n"
    "    [ \"${s%% *}\" = \"$4\" ] || { rm -f \"$2.part\"; gave_up 200; }\n"
    "    rm -f \"$j.sum\"\n"
    "  fi\n"
    "  mv -f \"$2.part\" \"$2\" || gave_up 23\n"
    "  shift 4\n"
    "done\n"
    "touch \"$j\"; mv -f \"$j\" \"${j%.json}.done\"\n";

void llama_download_dir(char *out, size_t n)
{
    snprintf(out, n, "%s/.cache/slynx/downloads", getenv("HOME") ? getenv("HOME") : "");
}

static long long file_size(const char *path)        /* -1: not there */
{
    struct stat st;
    return stat(path, &st) == 0 && S_ISREG(st.st_mode) ? (long long) st.st_size : -1;
}

/* the jobs' shells: d[i].pid, 0 none. /proc read once for all of them */
static void dl_find_pids(LlamaDownload *d, int n)
{
    for (int i = 0; i < n; i++)
        d[i].pid = 0;
    DIR *pr = n ? opendir("/proc") : NULL;
    if (!pr)
        return;
    const size_t MAX = 256 * 1024;
    char *buf = malloc(MAX);
    struct dirent *e;
    while (buf && (e = readdir(pr))) {
        if (!isdigit((unsigned char) e->d_name[0]))
            continue;
        char p[300], comm[32] = "";
        snprintf(p, sizeof p, "/proc/%s/comm", e->d_name);
        FILE *f = fopen(p, "re");
        if (!f)
            continue;
        if (fgets(comm, sizeof comm, f))
            comm[strcspn(comm, "\n")] = 0;
        fclose(f);
        struct stat st;
        snprintf(p, sizeof p, "/proc/%s", e->d_name);
        if (strcmp(comm, "sh") || stat(p, &st) != 0 || st.st_uid != getuid())
            continue;                   /* yours only */
        snprintf(p, sizeof p, "/proc/%s/cmdline", e->d_name);
        f = fopen(p, "re");
        if (!f)
            continue;
        size_t got = fread(buf, 1, MAX - 1, f);
        fclose(f);
        for (size_t i = 0; i < got; i++)
            if (!buf[i])
                buf[i] = '\n';
        buf[got] = 0;
        for (int i = 0; i < n; i++)
            if (strstr(buf, d[i].job))
                d[i].pid = (pid_t) atoi(e->d_name);
    }
    free(buf);
    closedir(pr);
}

static pid_t dl_pid(const char *job)
{
    LlamaDownload d = { 0 };
    snprintf(d.job, sizeof d.job, "%s", job);
    dl_find_pids(&d, 1);
    return d.pid;
}

/* one job's file into d; 0: not one */
static int dl_read(const char *dir, const char *file, LlamaDownload *d)
{
    memset(d, 0, sizeof *d);
    size_t l = strlen(file), cut = 0;
    if (l > 5 && !strcmp(file + l - 5, ".json"))
        cut = 5;
    else if (l > 5 && !strcmp(file + l - 5, ".done"))
        cut = 5, d->state = LLAMA_DL_DONE;
    if (!cut || (size_t) snprintf(d->job, sizeof d->job, "%s/%s", dir, file) >= sizeof d->job)
        return 0;
    SxJson *o = sx_json_read_file(d->job, NULL), *files = sx_json_get(o, "files");
    if (!sx_json_is(files, SX_JSON_ARRAY) || !sx_json_len(files)) {
        sx_json_free(o);
        return 0;
    }
    const char *dash = strrchr(file, '-');
    d->started = dash ? (time_t) atoll(dash + 1) : 0;
    d->files = (int) sx_json_len(files);
    int there = 0;
    for (int i = 0; i < d->files; i++) {
        SxJson *it = sx_json_at(files, (size_t) i);
        const char *to = sx_json_str_or(sx_json_get(it, "dest"), "");
        char part[1600];
        snprintf(part, sizeof part, "%s.part", to);
        long long whole = file_size(to), half = file_size(part);
        d->total += sx_json_int(sx_json_get(it, "size"), 0);
        d->have += half >= 0 ? half : whole > 0 ? whole : 0;
        there += whole >= 0;
        if (!i) {
            const char *b = strrchr(to, '/');
            snprintf(d->name, sizeof d->name, "%.199s", b ? b + 1 : to);
        }
    }
    if (d->state == LLAMA_DL_DONE) {
        struct stat st;
        d->finished = stat(d->job, &st) == 0 ? st.st_mtime : 0;
        if (!there || time(NULL) - d->finished > DL_KEEP_DONE) {        /* old, or deleted since */
            unlink(d->job);
            sx_json_free(o);
            return 0;
        }
    } else {
        d->state = sx_json_bool(sx_json_get(o, "paused"), 0) ? LLAMA_DL_PAUSED : LLAMA_DL_STOPPED;
        char why[1100];
        snprintf(why, sizeof why, "%s.why", d->job);
        FILE *f = fopen(why, "re");
        if (f) {
            if (fscanf(f, "%d", &d->why) != 1)
                d->why = 0;
            fclose(f);
        }
    }
    sx_json_free(o);
    return 1;
}

/* what isn't done first, in the order they were started; then the done ones, the latest first */
static int by_dl(const void *a, const void *b)
{
    const LlamaDownload *x = a, *y = b;
    int dx = x->state == LLAMA_DL_DONE, dy = y->state == LLAMA_DL_DONE;
    if (dx != dy)
        return dx - dy;
    if (dx && x->finished != y->finished)
        return x->finished < y->finished ? 1 : -1;
    if (x->started != y->started)
        return x->started < y->started ? -1 : 1;
    return strcmp(x->job, y->job);
}

int llama_downloads(LlamaDownload *d, int max)
{
    char dir[600];
    llama_download_dir(dir, sizeof dir);
    DIR *dp = opendir(dir);
    if (!dp)
        return 0;
    int n = 0;
    struct dirent *e;
    while (n < max && (e = readdir(dp)))
        n += dl_read(dir, e->d_name, &d[n]);
    closedir(dp);
    dl_find_pids(d, n);
    for (int i = 0; i < n; i++)
        if (d[i].pid && d[i].state != LLAMA_DL_DONE) {
            char sum[1100];
            snprintf(sum, sizeof sum, "%s.sum", d[i].job);
            d[i].state = LLAMA_DL_RUNNING;
            d[i].checking = access(sum, F_OK) == 0;
        }
    qsort(d, (size_t) n, sizeof *d, by_dl);
    return n;
}

/* a job that isn't done with this file in it */
int llama_download_of(const char *dest, LlamaDownload *out)
{
    static LlamaDownload d[LLAMA_DL_MAX];
    int n = llama_downloads(d, LLAMA_DL_MAX), found = 0;
    for (int i = 0; i < n && !found; i++) {
        if (d[i].state == LLAMA_DL_DONE)
            continue;
        SxJson *o = sx_json_read_file(d[i].job, NULL), *files = sx_json_get(o, "files");
        for (size_t k = 0; k < sx_json_len(files) && !found; k++)
            found = !strcmp(sx_json_str_or(sx_json_get(sx_json_at(files, k), "dest"), ""), dest);
        sx_json_free(o);
        if (found && out)
            *out = d[i];
    }
    return found;
}

static int is_sha256(const char *s)
{
    return s && strlen(s) == 64 && strspn(s, "0123456789abcdef") == 64;
}

/* the job's shell on what's still missing. fresh: just asked for, so a file that's there already is
 * loaded again (a broken one) */
static int dl_go(const char *job, int fresh, char *msg, int len)
{
    SxJson *o = sx_json_read_file(job, NULL), *files = sx_json_get(o, "files");
    size_t n = sx_json_len(files);
    char (*num)[24] = n ? calloc(n, sizeof *num) : NULL;
    char **argv = num ? calloc(4 * n + 6, sizeof *argv) : NULL;
    if (!argv) {
        free(num);
        sx_json_free(o);
        snprintf(msg, (size_t) len, "%s", _("Couldn't start the download."));
        return 0;
    }
    int k = 0;
    argv[k++] = "sh";
    argv[k++] = "-c";
    argv[k++] = (char *) DL_SCRIPT;
    argv[k++] = "slynx-download";
    argv[k++] = (char *) job;
    for (size_t i = 0; i < n; i++) {
        SxJson *it = sx_json_at(files, i);
        const char *url = sx_json_str(sx_json_get(it, "url")), *to = sx_json_str(sx_json_get(it, "dest"));
        const char *sum = sx_json_str(sx_json_get(it, "sha256"));
        long long size = sx_json_int(sx_json_get(it, "size"), 0);
        if (!url || !to || !*url || !*to)
            continue;
        char part[1600];
        snprintf(part, sizeof part, "%s.part", to);
        long long half = file_size(part);
        if (size > 0 && half > size)
            unlink(part);               /* more than the whole: it can only be wrong */
        if (!fresh && size > 0 && half < 0 && file_size(to) == size)
            continue;                   /* this one was finished before */
        argv[k++] = (char *) url;
        argv[k++] = (char *) to;
        snprintf(num[i], sizeof num[i], "%lld", size);
        argv[k++] = num[i];
        argv[k++] = is_sha256(sum) ? (char *) sum : "-";
    }
    sx_spawn(argv, NULL);
    free(argv);
    free(num);
    sx_json_free(o);
    for (int i = 0; i < 50 && access(job, F_OK) == 0 && !dl_pid(job); i++)
        usleep(10000);                  /* until it shows, so nobody starts it twice */
    return 1;
}

int llama_download(const char *name, const char *const *urls, const char *const *dests, const long long *sizes,
                   const char *const *sums, int n, char *msg, int len)
{
    for (int i = 0; i < n; i++)         /* two into one file would ruin it */
        if (llama_download_of(dests[i], NULL)) {
            const char *b = strrchr(dests[i], '/');
            snprintf(msg, (size_t) len, _("%.150s is in the downloads already."), b ? b + 1 : dests[i]);
            return 0;
        }
    SxJson *job = sx_json_new_object(), *files = sx_json_new_array();
    for (int i = 0; i < n; i++) {
        SxJson *it = sx_json_new_object();
        sx_json_set(it, "url", sx_json_new_string(urls[i]));
        sx_json_set(it, "dest", sx_json_new_string(dests[i]));
        sx_json_set(it, "size", sx_json_new_int(sizes[i]));
        if (is_sha256(sums[i]))
            sx_json_set(it, "sha256", sx_json_new_string(sums[i]));
        sx_json_push(files, it);
    }
    sx_json_set(job, "files", files);
    char dir[600], jpath[900], nm[200];
    llama_download_dir(dir, sizeof dir);
    sx_mkdirs(dir, 0755);
    snprintf(nm, sizeof nm, "%.150s", name);
    for (char *c = nm; *c; c++)
        if (*c == '/')
            *c = '_';
    time_t at = time(NULL);
    do                                  /* the same model twice in a second: the next one's free */
        snprintf(jpath, sizeof jpath, "%.400s/%.150s-%lld.json", dir, nm, (long long) at++);
    while (access(jpath, F_OK) == 0);
    int ok = sx_json_write_file(jpath, job, 0) == 0;
    sx_json_free(job);
    if (!ok) {
        snprintf(msg, (size_t) len, "%s", _("Couldn't write the download job."));
        return 0;
    }
    if (!dl_go(jpath, 1, msg, len)) {
        unlink(jpath);
        return 0;
    }
    return 1;
}

/* its shell and the curl in it ended; 1 when nothing of it runs any more */
static int dl_end(const char *job)
{
    pid_t p = 0;
    for (int i = 0; i < 100 && (p = dl_pid(job)); i++) {
        if (i == 0 || i == 50)          /* a group of its own (sx_spawn) */
            kill(getpgid(p) == p ? -p : p, i ? SIGKILL : SIGTERM);
        usleep(20000);
    }
    return !p;
}

static void dl_mark_paused(const char *job, int paused)
{
    SxJson *o = sx_json_read_file(job, NULL);   /* gone: it finished just now */
    if (o && sx_json_set(o, "paused", sx_json_new_bool(paused)))
        sx_json_write_file(job, o, 0);
    sx_json_free(o);
}

void llama_download_pause(const char *job)
{
    if (dl_end(job))
        dl_mark_paused(job, 1);
}

int llama_download_resume(const char *job, char *msg, int len)
{
    if (dl_pid(job))
        return 1;
    dl_mark_paused(job, 0);
    return dl_go(job, 0, msg, len);
}

void llama_download_cancel(const char *job)
{
    size_t l = strlen(job);
    if (l > 5 && !strcmp(job + l - 5, ".done")) {       /* only off the list: its files stay */
        unlink(job);
        return;
    }
    if (!dl_end(job))
        return;
    SxJson *o = sx_json_read_file(job, NULL), *files = sx_json_get(o, "files");
    for (size_t i = 0; i < sx_json_len(files); i++) {
        const char *to = sx_json_str(sx_json_get(sx_json_at(files, i), "dest"));
        char part[1600];
        if (to && *to && (size_t) snprintf(part, sizeof part, "%s.part", to) < sizeof part)
            unlink(part);
    }
    sx_json_free(o);
    char why[1100];
    snprintf(why, sizeof why, "%.1000s.why", job);
    unlink(why);
    snprintf(why, sizeof why, "%.1000s.sum", job);
    unlink(why);
    unlink(job);
}
