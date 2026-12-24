/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* AI → Chat: the language models on this machine, found by themselves, in one list:
 *
 *   your models         ~/.config/slynx/models/NAME.txt: name, description, model file, eyes, GPU layers,
 *                       options (../llama.c); whether the model file is there; Start / Stop, Settings
 *   model files         every GGUF in the models folder and the usual places (~/models, llama.cpp's
 *                       and LM Studio's caches) that none of your models uses yet: Start as they are,
 *                       or + to make one of your models from it
 *   Ollama's models     (ollama list / ps): Run in a terminal, Stop
 *
 * llama-server is started by slynx itself, on 127.0.0.1:8080 (where chat programs talk to it). Above the
 * list: what runs, Stop, and Find models: a window that searches Hugging Face for GGUF models
 * (anonymously, most downloaded first), shows a model's files with their sizes, and downloads the
 * ticked ones into the models folder with curl (going on after a broken connection). The downloads
 * have a list of their own above the models (only while there are any): pause, resume, cancel, each
 * or all. Under it: the models folder and llama-server. Nothing found: "such
 * empty". */
#define _GNU_SOURCE
#include "../sys.h"
#include "../aicheck.h"
#include "../aiservers.h"
#include "../llama.h"
#include "../remote.h"
#include "../tools.h"
#include <ctype.h>
#include <dirent.h>
#include <fcntl.h>
#include <glob.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#define MAXL 64
#define MAXF 256
#define MAXO 64
enum { G_NONE = 1, G_PICKED, G_DOWNLOADS };

typedef struct {
    char path[600], name[200];
    long long size;
    int eyes;                       /* an mmproj file: a model's eyes, not a model */
} File;

typedef struct {
    char name[128], size[32], until[64];
    int loaded;
} Oll;

static struct {
    SysForm *form;
    unsigned token;             /* form_token: still this page? (sys_form_is) */
    char ollama[600], llama_server[1024], models_dir[1024];
    /* your models */
    Launcher l[MAXL];
    int nl;
    SxWidget *head, *stop, *find, *list, *title, *desc, *downloads, *dl_pause, *dl_cancel, *dl_list;
    int idx_kind[MAXL + MAXF + MAXO + REMOTE_MAX], idx[MAXL + MAXF + MAXO + REMOTE_MAX], n_rows, picked;
    int act[MAXL + MAXF + MAXO + REMOTE_MAX][5]; /* what each row's icons do (M_*) */
    int check_timer;                /* a model check runs: the rows anew every second */
    int failed[MAXL];               /* its last check: aicheck_line's (2 the row in red) */
    char text[MAXL + MAXF + MAXO + REMOTE_MAX][400];
    const char *rows[MAXL + MAXF + MAXO + REMOTE_MAX];
    /* the other machines' (Settings → Machines), as last asked */
    RemoteItem r[REMOTE_MAX];
    int nr;
    /* Ollama */
    Oll o[MAXO];
    int no;

    /* files */
    File f[MAXF];
    int nf;
    char running_model[600];
    pid_t llama_pid;
    /* downloads, as last shown */
    LlamaDownload d[LLAMA_DL_MAX];
    int nd, nd_done;
} P;

/* ---- jobs: a command in the background, its output to a callback (at most 3 at once) ---- */
typedef struct {
    pid_t pid;
    void (*done)(int code, char *out);
} Job;
static Job JOBS[3];

static void job_done(SxApp *app, int code, const char *out, void *data)
{
    (void) app;
    Job *j = data;
    j->pid = 0;
    char *mine = strdup(out);               /* the callbacks cut it into lines */
    if (j->done && mine)
        j->done(code, mine);
    free(mine);
}

static int run(char *const argv[], void (*done)(int code, char *out))
{
    Job *j = NULL;
    for (int i = 0; i < 3 && !j; i++)
        if (!JOBS[i].pid)
            j = &JOBS[i];
    if (!j)
        return 0;
    j->done = done;
    pid_t p = sx_run_async(sys_app(), argv, NULL, NULL, SX_RUN_STDERR, job_done, j);
    if (p < 0)
        return 0;
    j->pid = p;
    return 1;
}

static int here(void)
{
    return sys_form_is(P.form, P.token);
}

static void last_line(char *out, char *buf, size_t n)
{
    char *e = buf + strlen(buf);
    while (e > buf && (e[-1] == '\n' || e[-1] == ' '))
        *--e = 0;
    char *nl = strrchr(buf, '\n');
    snprintf(out, n, "%s", nl ? nl + 1 : buf);
}

/* ---- finding things ---- */

static void read_launchers(void)
{
    P.nl = llama_launchers_load(P.l, MAXL);
}

static int by_fname(const void *a, const void *b)
{
    return strcasecmp(((const File *) a)->name, ((const File *) b)->name);
}

static void scan(const char *dir, int depth)
{
    if (depth > 3 || P.nf >= MAXF)
        return;
    DIR *d = opendir(dir);
    if (!d)
        return;
    struct dirent *e;
    while ((e = readdir(d)) && P.nf < MAXF) {
        if (e->d_name[0] == '.')
            continue;
        char p[1200];
        snprintf(p, sizeof p, "%s/%s", dir, e->d_name);
        struct stat st;
        if (stat(p, &st) != 0)
            continue;
        if (S_ISDIR(st.st_mode)) {
            scan(p, depth + 1);
            continue;
        }
        size_t n = strlen(e->d_name);
        if (n < 6 || strcasecmp(e->d_name + n - 5, ".gguf"))
            continue;
        int dup = 0;
        for (int i = 0; i < P.nf; i++)
            dup |= !strcmp(P.f[i].path, p);
        if (dup)
            continue;
        File *x = &P.f[P.nf++];
        snprintf(x->path, sizeof x->path, "%.599s", p);
        snprintf(x->name, sizeof x->name, "%.199s", e->d_name);
        x->size = st.st_size;
        x->eyes = strcasestr(e->d_name, "mmproj") != NULL;
    }
    closedir(d);
}

static Tool TOOLS[TOOL_MAX];         /* your tools: a GGUF one of them runs (the voice server's) isn't a model */
static int NTOOLS;

static void read_files(void)
{
    P.nf = 0;
    NTOOLS = tools_load(TOOLS, TOOL_MAX);
    const char *h = getenv("HOME") ? getenv("HOME") : "";
    char d[700];
    if (*P.models_dir)
        scan(P.models_dir, 0);
    const char *more[] = { "models", "Models", ".cache/llama.cpp", ".lmstudio/models", ".cache/lm-studio/models" };
    for (size_t i = 0; i < sizeof more / sizeof more[0]; i++) {
        snprintf(d, sizeof d, "%s/%s", h, more[i]);
        scan(d, 0);
    }
    qsort(P.f, (size_t) P.nf, sizeof *P.f, by_fname);
}

/* a llama-server of yours that runs: its pid and its model */
static void find_llama(void)
{
    P.llama_pid = llama_running(P.running_model, sizeof P.running_model);
}

/* ---- filling ---- */
enum { K_LAUNCHER, K_FILE, K_OLLAMA, K_REMOTE };

/* a row's icons: ▶ or ■, ⚙ (a launcher's settings) or + (a new launcher for a
 * bare file), its file's folder, 🗑 (asks first, saying what goes) */
enum { M_START, M_STOP, M_SETTINGS, M_NEW, M_DELETE, M_FOLDER, M_CHECK };
static const char *const M_ICON[] = { "media-playback-start", "media-playback-stop", "configure", "list-add",
                                      "edit-delete", "folder-open", "system-run" };
static const char *const M_TIP[] = { N_("Start"), N_("Stop"), N_("Settings"), N_("Add as a model"), N_("Delete"),
                                     N_("Open folder"), N_("Check this model") };

static void show_downloads(void);
static void open_find(void);
static void open_settings(int launcher, int file);

/* a launcher's model or eyes file as a full path (relative ones are in the models folder) */
static void launcher_file(const Launcher *x, const char *f, char *out, size_t n)
{
    (void) x;
    llama_file(f, out, n);
}

static void launcher_path(const char *id, char *out, size_t n)
{
    llama_launcher_path(id, out, n);
}

/* the launcher whose model runs now, -1 none */
static int running_launcher(void)
{
    if (!*P.running_model)
        return -1;
    for (int i = 0; i < P.nl; i++) {
        char full[1100];
        if (*P.l[i].host || !*P.l[i].model)
            continue;
        llama_file(P.l[i].model, full, sizeof full);
        if (!strcmp(full, P.running_model))
            return i;
    }
    return -1;
}

/* a file a local launcher already uses */
static int used_by_launcher(const File *x)
{
    for (int i = 0; i < P.nl; i++) {
        if (*P.l[i].host || !*P.l[i].model)
            continue;
        const char *m = P.l[i].model, *b = strrchr(m, '/');
        if (!strcmp(b ? b + 1 : m, x->name))
            return 1;
    }
    for (int i = 0; i < NTOOLS; i++) {
        const char *at = strstr(TOOLS[i].start, x->name);
        size_t l = strlen(x->name);
        if (at && (at == TOOLS[i].start || strchr("/ '\"", at[-1])) && strchr(" '\"", at[l] ? at[l] : ' '))
            return 1;
    }
    return 0;
}

static void check_tick(SxApp *app, void *d);

static void fill(void)
{
    if (!here())
        return;
    show_downloads();                   /* first: a finished one is a new row among the models */
    find_llama();
    P.n_rows = 0;
    char s[32];
    int rl = running_launcher();
    static AiCheck checks[200];         /* the model checks' last results (AI → Check, aicheck.c) */
    char checking[200];
    int check_pid, nc = aicheck_results(checks, 200, checking, sizeof checking, &check_pid);
    for (int i = 0; i < P.nl; i++) {
        Launcher *x = &P.l[i];
        int k = P.n_rows++;
        P.idx_kind[k] = K_LAUNCHER, P.idx[k] = i;
        /* TRANSLATORS: "on " goes before a machine's name: the model runs on that machine */
        char cid[160], last[400];
        aicheck_chat_id(x->id, cid, sizeof cid);
        const AiCheck *c = aicheck_find(checks, nc, cid);
        P.failed[i] = 0;
        if (check_pid && !strcmp(checking, cid))
            snprintf(last, sizeof last, "%s", _("checking …"));
        else if (c && c->result != AICHECK_OK)      /* its last check: why it doesn't do */
            P.failed[i] = aicheck_line(c, last, sizeof last);
        else
            snprintf(last, sizeof last, "%.120s", x->desc);
        snprintf(P.text[k], sizeof P.text[0], "%s%.100s%s\t%s%.120s\t%.160s", i == rl ? "● " : "", x->name,
                 *x->eyes ? "  👁" : "",       /* it sees: an eyes file (mmproj) */
                 *x->host ? _("on ") : "", *x->host ? x->host : x->present ? x->model : _("the model file is missing"),
                 last);         /* (cut to the row's room: the column shows less anyway) */
    }
    for (int i = 0; i < P.nf; i++) {
        File *x = &P.f[i];
        if (x->eyes || used_by_launcher(x))
            continue;
        int k = P.n_rows++, runs = *P.running_model && !strcmp(P.running_model, x->path);
        P.idx_kind[k] = K_FILE, P.idx[k] = i;
        snprintf(s, sizeof s, "%.1f GB", x->size / 1073741824.0);
        snprintf(P.text[k], sizeof P.text[0], "%s%s\t%s\t%s", runs ? "● " : "", x->name, s,
                 runs ? _("running") : _("model file"));
    }
    for (int i = 0; i < P.no; i++) {
        int k = P.n_rows++;
        P.idx_kind[k] = K_OLLAMA, P.idx[k] = i;
        snprintf(P.text[k], sizeof P.text[0], "%s%s\t%s\tOllama%s", P.o[i].loaded ? "● " : "", P.o[i].name,
                 P.o[i].size, P.o[i].loaded ? _(", loaded") : "");
    }
    /* the other machines' models: run there, used here through a tunnel */
    static RemoteItem all[REMOTE_MAX];
    int na = remote_known(all, REMOTE_MAX), remote_runs_now = -1;
    P.nr = 0;
    for (int i = 0; i < na; i++)
        if (all[i].kind == RK_MODEL && all[i].present)
            P.r[P.nr++] = all[i];
    for (int i = 0; i < P.nr; i++) {
        RemoteItem *x = &P.r[i];
        int k = P.n_rows++, runs = remote_runs(x), up = remote_available(x->host);
        if (runs)
            remote_runs_now = i;
        P.idx_kind[k] = K_REMOTE, P.idx[k] = i;
        snprintf(P.text[k], sizeof P.text[0], "%s%.100s%s	🖥 %s	%s", runs ? "● " : "", x->name,
                 x->eyes ? "  👁" : "", x->host,
                 runs ? _("running there") : up ? _("on another machine") : _("that machine doesn't answer"));
    }
    for (int k = 0; k < P.n_rows; k++)
        P.rows[k] = P.text[k];
    form_show_group(P.form, G_NONE, P.n_rows == 0);
    sx_list_set_items(P.list, P.rows, P.n_rows, P.picked < P.n_rows ? P.picked : -1);
    /* what runs */
    char h[700];
    int loaded = 0;
    for (int i = 0; i < P.no; i++)
        loaded += P.o[i].loaded;
    if (remote_runs_now >= 0)
        snprintf(h, sizeof h, _("%s runs on %s"), P.r[remote_runs_now].name, P.r[remote_runs_now].host);
    else if (P.llama_pid && rl >= 0)
        snprintf(h, sizeof h, _("llama-server runs: %s"), P.l[rl].name);
    else if (P.llama_pid)
        snprintf(h, sizeof h, _("llama-server runs: %s"), strrchr(P.running_model, '/') ? strrchr(P.running_model, '/') + 1
                                                                                  : P.running_model);
    else if (loaded)
        snprintf(h, sizeof h, ngettext("Ollama has %d model loaded", "Ollama has %d models loaded", (unsigned long) loaded),
                 loaded);
    else
        snprintf(h, sizeof h, "%s", _("Nothing runs."));
    sx_para_set(P.head, h);
    sx_widget_disable(P.stop, P.llama_pid == 0 && remote_runs_now < 0);
    /* each row's icons */
    for (int k = 0; k < P.n_rows; k++) {
        int kind = P.idx_kind[k], i = P.idx[k], n = 0, *a = P.act[k];
        if (kind == K_LAUNCHER) {
            if (!*P.l[i].host)          /* another machine's: listed, nothing to start or set here */
                a[n++] = i == rl ? M_STOP : M_START, a[n++] = M_CHECK, a[n++] = M_SETTINGS, a[n++] = M_FOLDER,
                a[n++] = M_DELETE;
        } else if (kind == K_REMOTE) {
            if (remote_available(P.r[i].host))
                a[n++] = remote_runs(&P.r[i]) ? M_STOP : M_START;
        } else if (kind == K_FILE) {
            int runs = *P.running_model && !strcmp(P.running_model, P.f[i].path);
            if (*P.llama_server)
                a[n++] = runs ? M_STOP : M_START;
            a[n++] = M_NEW;
            a[n++] = M_FOLDER;
            a[n++] = M_DELETE;
        } else {
            a[n++] = P.o[i].loaded ? M_STOP : M_START;
            a[n++] = M_DELETE;
        }
        const char *icons[5], *tips[5];
        for (int j = 0; j < n; j++)
            icons[j] = M_ICON[a[j]], tips[j] = _(M_TIP[a[j]]);
        sx_list_row_actions(P.list, k, icons, tips, n);
        aicheck_tint(P.list, k, kind == K_LAUNCHER ? P.failed[i] : 0);
    }
    sx_window_relayout(form_window(P.form));
    if (check_pid && !P.check_timer)
        P.check_timer = sx_after(form_window(P.form)->app, 1000, check_tick, NULL);
}

/* ---- Ollama ---- */
static void ps_done(int code, char *out)
{
    (void) code;
    for (int i = 0; i < P.no; i++)
        P.o[i].loaded = 0;
    char *save = NULL;
    int first = 1;
    for (char *l = strtok_r(out, "\n", &save); l; l = strtok_r(NULL, "\n", &save)) {
        if (first) {                    /* NAME ID SIZE PROCESSOR UNTIL */
            first = 0;
            continue;
        }
        char name[128];
        if (sscanf(l, "%127s", name) != 1)
            continue;
        for (int i = 0; i < P.no; i++)
            if (!strcmp(P.o[i].name, name)) {
                P.o[i].loaded = 1;
                char *u = strstr(l, "  ") ? strrchr(l, ' ') : NULL;
                /* the last column ("4 minutes from now") is several words: keep what follows the
                 * processor column */
                const char *until = strstr(l, "GPU") ? strstr(l, "GPU") + 3 : strstr(l, "CPU") ? strstr(l, "CPU") + 3 : "";
                while (*until == ' ')
                    until++;
                (void) u;
                snprintf(P.o[i].until, sizeof P.o[i].until, "%.63s", until);
            }
    }
    fill();
}

static void list_done(int code, char *out)
{
    P.no = 0;
    if (code == 0) {
        char *save = NULL;
        int first = 1;
        for (char *l = strtok_r(out, "\n", &save); l && P.no < MAXO; l = strtok_r(NULL, "\n", &save)) {
            if (first) {                /* NAME ID SIZE MODIFIED */
                first = 0;
                continue;
            }
            Oll *x = &P.o[P.no];
            memset(x, 0, sizeof *x);
            char id[64], n1[16], n2[16];
            if (sscanf(l, "%127s %63s %15s %15s", x->name, id, n1, n2) == 4) {
                snprintf(x->size, sizeof x->size, "%s %s", n1, n2);
                P.no++;
            }
        }
    }
    char *argv[] = { P.ollama, "ps", NULL };
    run(argv, ps_done);
    fill();
}

static void ask_ollama(void)
{
    char *argv[] = { P.ollama, "list", NULL };
    run(argv, list_done);
}

static void ollama_done(int code, char *out)
{
    char last[300];
    last_line(last, out, sizeof last);
    sys_status(code == 0 ? _("Done.") : *last ? last : _("Ollama said no."));
    if (here())
        ask_ollama();
}

/* ---- buttons ---- */
static void on_button(SxWidget *w, void *d)
{
    (void) d;
    if (w == P.find) {
        open_find();
        return;
    }
    if (w == P.stop) {
        char m[300];
        if (remote_tunnel(LLAMA_PORT, NULL, 0, NULL, 0))   /* another machine's, through the tunnel */
            remote_stop_port(LLAMA_PORT, m, sizeof m);
        else
            llama_stop(m, sizeof m);
        sys_status(m);
        fill();
        return;
    }
}

/* ---- a row's icons ---- */
static long long launcher_bytes(const Launcher *x)
{
    char full[1000];
    struct stat st;
    if (!*x->model)
        return 0;
    launcher_file(x, x->model, full, sizeof full);
    return stat(full, &st) == 0 ? st.st_size : 0;
}

typedef struct {
    int kind;
    char what[700];                 /* the launcher's id, the file's path, Ollama's name: still the same? */
} Doomed;

static int doomed_index(const Doomed *d)
{
    for (int i = 0; d->kind == K_LAUNCHER && i < P.nl; i++)
        if (!strcmp(P.l[i].id, d->what))
            return i;
    for (int i = 0; d->kind == K_FILE && i < P.nf; i++)
        if (!strcmp(P.f[i].path, d->what))
            return i;
    for (int i = 0; d->kind == K_OLLAMA && i < P.no; i++)
        if (!strcmp(P.o[i].name, d->what))
            return i;
    return -1;
}

static void delete_answer(int button, const char *text, int ticked, void *data)
{
    (void) text; (void) ticked;
    Doomed *d = data;
    int i = button == 1 && sys_form_is(P.form, P.token) ? doomed_index(d) : -1;
    if (i < 0) {
        free(d);
        return;
    }
    char m[300] = "Deleted.";
    if (d->kind == K_FILE) {
        if (unlink(P.f[i].path) != 0)
            snprintf(m, sizeof m, "Couldn't delete %s.", P.f[i].name);
    } else if (d->kind == K_LAUNCHER) {
        Launcher *x = &P.l[i];
        char full[1000], lp[700];
        if (*x->model) {
            launcher_file(x, x->model, full, sizeof full);
            unlink(full);
        }
        if (*x->eyes) {                 /* its eyes: only when no other launcher uses them */
            int shared = 0;
            for (int k = 0; k < P.nl; k++)
                shared |= k != i && !strcmp(P.l[k].eyes, x->eyes);
            if (!shared) {
                launcher_file(x, x->eyes, full, sizeof full);
                unlink(full);
            }
        }
        launcher_path(x->id, lp, sizeof lp);
        if (unlink(lp) != 0)
            snprintf(m, sizeof m, _("Couldn't delete the model %s."), x->id);
    } else {
        char *argv[] = { P.ollama, "rm", P.o[i].name, NULL };
        run(argv, ollama_done);
        snprintf(m, sizeof m, "%s", _("Removing it from Ollama …"));
    }
    free(d);
    sys_status(m);
    P.picked = -1;
    read_launchers();
    read_files();
    fill();
}

/* Delete, asked first, saying exactly what goes */
static void ask_delete(int kind, int i)
{
    Doomed *d = calloc(1, sizeof *d);
    d->kind = kind;
    char q[1200];
    if (kind == K_LAUNCHER) {
        Launcher *x = &P.l[i];
        snprintf(d->what, sizeof d->what, "%s", x->id);
        long long b = launcher_bytes(x);
        if (*x->model && b)
            snprintf(q, sizeof q, _("Delete the model %.200s and its file %.300s (%.1f GB)%s? This can't be "
                     "undone."), x->name, x->model, b / 1073741824.0, *x->eyes ? _(", with its eyes file if no other "
                     "model uses it") : "");
        else
            snprintf(q, sizeof q, _("Delete the model %.200s? Its file isn't there."), x->name);
    } else if (kind == K_FILE) {
        snprintf(d->what, sizeof d->what, "%s", P.f[i].path);
        snprintf(q, sizeof q, _("Delete %.300s (%.1f GB)? This can't be undone."), P.f[i].name,
                 P.f[i].size / 1073741824.0);
    } else {
        snprintf(d->what, sizeof d->what, "%s", P.o[i].name);
        snprintf(q, sizeof q, _("Remove %.300s (%s) from Ollama?"), P.o[i].name, P.o[i].size);
    }
    const char *const B[] = { _("Cancel"), _("Delete") };
    SxAskOpts o = { .danger = 1 };
    sx_ask_full(form_window(P.form)->app, form_window(P.form), _("Delete"), q, B, 2, &o, delete_answer, d);
}

static void check_tick(SxApp *app, void *d)
{
    (void) app; (void) d;
    P.check_timer = 0;
    fill();                             /* (again in a second while the check runs) */
}

static void on_action(SxWidget *w, int row, int act, void *data)
{
    (void) w; (void) data;
    if (row < 0 || row >= P.n_rows || act < 0 || act > 4)
        return;
    P.picked = row;
    int kind = P.idx_kind[row], i = P.idx[row], what = P.act[row][act];
    switch (what) {
    case M_CHECK: {                     /* on its own (aicheck.c): the row says how it went */
        static AiCheck all[200];
        char running[200], cid[160];
        int pid;
        aicheck_results(all, 200, running, sizeof running, &pid);
        if (pid) {
            sys_status(_("A check runs already."));
            return;
        }
        aicheck_chat_id(P.l[i].id, cid, sizeof cid);
        char *argv[] = { "slynxsys", "--ai", "check", cid, NULL };
        sys_spawn(argv);
        if (!P.check_timer)
            P.check_timer = sx_after(form_window(P.form)->app, 1000, check_tick, NULL);
        return;
    }
    case M_SETTINGS:
    case M_NEW:
        open_settings(kind == K_LAUNCHER ? i : -1, kind == K_FILE ? i : -1);
        return;
    case M_DELETE:
        ask_delete(kind, i);
        break;
    case M_FOLDER: {                    /* the folder its model file is in */
        char full[1200];
        if (kind == K_LAUNCHER)
            llama_file(P.l[i].model, full, sizeof full);
        else
            snprintf(full, sizeof full, "%s", P.f[i].path);
        char *slash = strrchr(full, '/');
        if (slash)
            *slash = 0;
        sys_open_folder(slash ? full : "~");
        return;
    }
    case M_START:
        if (kind == K_REMOTE) {
            char m[600];
            sys_status(_("Starting it there …"));
            remote_start(&P.r[i], m, sizeof m);
            sys_status(m);
        } else if (kind == K_LAUNCHER || kind == K_FILE) {
            char m[600];
            if (kind == K_LAUNCHER)
                llama_start(&P.l[i], m, sizeof m);
            else
                llama_start_file(P.f[i].path, m, sizeof m);
            sys_status(m);
        } else {
            char *argv[] = { "slynxterm", "-e", P.ollama, "run", P.o[i].name, NULL };
            sys_spawn(argv);
        }
        break;
    case M_STOP:
        if (kind == K_REMOTE) {
            char m[300];
            remote_stop_port(P.r[i].port, m, sizeof m);
            sys_status(m);
        } else if (kind == K_FILE || kind == K_LAUNCHER) {
            char m[300];
            llama_stop(m, sizeof m);
            sys_status(m);
        } else if (kind == K_OLLAMA) {
            char *argv[] = { P.ollama, "stop", P.o[i].name, NULL };
            run(argv, ollama_done);
        }
        break;
    }
    fill();
}

static void on_pick(SxWidget *w, void *d)
{
    (void) d;
    P.picked = sx_list_get(w);
    fill();
}

static void tick(SysForm *f)
{
    if (!JOBS[0].pid && !JOBS[1].pid && !JOBS[2].pid && *P.ollama)
        ask_ollama();
    fill();
    form_after(f, 5000, tick);
}

static void load(SysForm *f)
{
    form_theme_load(f);             /* the models folder and llama-server fields */
    if (*P.ollama)
        ask_ollama();
    fill();
    form_after(f, 5000, tick);
}

/* ---- the downloads (../llama.c), a row each: how far, what it does, since when ---- */
static void dl_when(time_t t, char *out, size_t n)      /* today: the time; before: the day too */
{
    time_t now = time(NULL);
    struct tm a, b;
    localtime_r(&t, &a);
    localtime_r(&now, &b);
    strftime(out, n, a.tm_yday == b.tm_yday && a.tm_year == b.tm_year ? "%H:%M" : "%e %b, %H:%M", &a);
}

static const char *dl_state(const LlamaDownload *d)
{
    switch (d->state) {
    case LLAMA_DL_RUNNING: return d->checking ? _("checking") : _("downloading");
    case LLAMA_DL_PAUSED: return _("paused");
    case LLAMA_DL_DONE: return _("done");
    }
    return d->why == 22 ? _("stopped: the server refused it") : d->why == 23 ? _("stopped: couldn't write the file")
           : d->why == LLAMA_DL_DAMAGED ? _("damaged") : d->why ? _("stopped: no connection") : _("stopped");
}

static void show_downloads(void)
{
    if (!here())
        return;
    P.nd = llama_downloads(P.d, LLAMA_DL_MAX);
    static char text[LLAMA_DL_MAX][500];
    const char *rows[LLAMA_DL_MAX];
    long long have = 0, total = 0;
    int running = 0, waiting = 0, done = 0;
    for (int i = 0; i < P.nd; i++) {
        const LlamaDownload *d = &P.d[i];
        char more[16] = "", size[100], at[40], when[80];
        if (d->files > 1)
            snprintf(more, sizeof more, "  +%d", d->files - 1);
        if (d->state == LLAMA_DL_DONE) {
            done++;
            snprintf(size, sizeof size, "%.1f GB", d->have / 1073741824.0);
            dl_when(d->finished, at, sizeof at);
            snprintf(when, sizeof when, _("finished %s"), at);
        } else {
            running += d->state == LLAMA_DL_RUNNING;
            waiting += d->state != LLAMA_DL_RUNNING;
            if (d->state == LLAMA_DL_RUNNING)
                have += d->have, total += d->total;
            snprintf(size, sizeof size, _("%.1f of %.1f GB   (%lld%%)"), d->have / 1073741824.0, d->total / 1073741824.0,
                     d->total ? d->have * 100 / d->total : 0);
            dl_when(d->started, at, sizeof at);
            snprintf(when, sizeof when, _("started %s"), at);
        }
        snprintf(text[i], sizeof text[0], "%.150s%s\t%s\t%s\t%s", d->name, more, size, dl_state(d), when);
        rows[i] = text[i];
    }
    sx_list_set_items(P.dl_list, rows, P.nd, -1);
    for (int i = 0; i < P.nd; i++) {
        int st = P.d[i].state;
        const char *icons[2], *tips[2];
        int n = 0;
        if (st != LLAMA_DL_DONE)
            icons[n] = st == LLAMA_DL_RUNNING ? "media-playback-pause" : "media-playback-start",
            tips[n++] = st == LLAMA_DL_RUNNING ? _("Pause") : _("Resume");
        icons[n] = st == LLAMA_DL_DONE ? "window-close" : "edit-delete";
        tips[n++] = st == LLAMA_DL_DONE ? _("Off the list (the file stays)") : _("Cancel the download");
        sx_list_row_actions(P.dl_list, i, icons, tips, n);
    }
    char t[200];
    if (running)
        snprintf(t, sizeof t, _("Downloading: %.1f of %.1f GB   (%lld%%)"), have / 1073741824.0, total / 1073741824.0,
                 total ? have * 100 / total : 0);
    else
        snprintf(t, sizeof t, "%s", _("Downloads"));
    sx_label_set(P.downloads, t);
    sx_button_set_text(P.dl_pause, running || !waiting ? _("Pause all") : _("Resume all"));
    sx_widget_disable(P.dl_pause, !running && !waiting);
    sx_widget_disable(P.dl_cancel, !running && !waiting);
    form_show_group(P.form, G_DOWNLOADS, P.nd > 0);
    if (done > P.nd_done)               /* one more is there: among the models too */
        read_files();
    P.nd_done = done;
}

typedef struct {
    int n;
    char job[][sizeof ((LlamaDownload *) 0)->job];
} Dropped;

static void dl_cancel_answer(int button, const char *text, int ticked, void *data)
{
    (void) text; (void) ticked;
    Dropped *x = data;
    for (int i = 0; button == 1 && i < x->n; i++)
        llama_download_cancel(x->job[i]);
    free(x);
    if (button == 1 && here())
        fill();
}

/* Cancel, asked first: row, or -1: all that aren't done */
static void dl_ask_cancel(int row)
{
    Dropped *x = calloc(1, sizeof *x + (size_t) P.nd * sizeof x->job[0]);
    if (!x)
        return;
    long long have = 0;
    for (int i = 0; i < P.nd; i++)
        if ((row < 0 || i == row) && P.d[i].state != LLAMA_DL_DONE) {
            snprintf(x->job[x->n++], sizeof x->job[0], "%s", P.d[i].job);
            have += P.d[i].have;
        }
    if (!x->n) {
        free(x);
        return;
    }
    char q[700];
    if (row >= 0)
        snprintf(q, sizeof q, _("Cancel the download of %.200s? The unfinished file (%.1f GB so far) is deleted."),
                 P.d[row].name, have / 1073741824.0);
    else
        snprintf(q, sizeof q, ngettext("Cancel %d download? Unfinished files (%.1f GB so far) are deleted.",
                                       "Cancel %d downloads? Unfinished files (%.1f GB so far) are deleted.",
                                       (unsigned long) x->n), x->n, have / 1073741824.0);
    const char *const B[] = { _("Keep"), row >= 0 ? _("Cancel the download") : _("Cancel all") };
    SxAskOpts o = { .danger = 1 };
    sx_ask_full(form_window(P.form)->app, form_window(P.form), _("Downloads"), q, B, 2, &o, dl_cancel_answer, x);
}

static void on_dl_action(SxWidget *w, int row, int act, void *data)
{
    (void) w; (void) data;
    if (row < 0 || row >= P.nd)
        return;
    const LlamaDownload *d = &P.d[row];
    char m[300] = "";
    if (d->state == LLAMA_DL_DONE)
        llama_download_cancel(d->job);
    else if (act == 1)
        dl_ask_cancel(row);
    else if (d->state == LLAMA_DL_RUNNING)
        llama_download_pause(d->job);
    else if (!llama_download_resume(d->job, m, sizeof m))
        sys_status(m);
    fill();
}

static void on_dl_button(SxWidget *w, void *data)
{
    (void) data;
    if (w == P.dl_cancel) {
        dl_ask_cancel(-1);
        return;
    }
    int running = 0;
    char m[300] = "";
    for (int i = 0; i < P.nd; i++)
        running += P.d[i].state == LLAMA_DL_RUNNING;
    for (int i = 0; i < P.nd; i++) {
        if (running && P.d[i].state == LLAMA_DL_RUNNING)
            llama_download_pause(P.d[i].job);
        else if (!running && P.d[i].state != LLAMA_DL_DONE && !llama_download_resume(P.d[i].job, m, sizeof m))
            sys_status(m);
    }
    fill();
}

/* ---- Find models: Hugging Face ---- */
#define FIND_MAX 40
#define FILE_MAX 64
typedef struct {
    SysDialog *d;
    SxWidget *query, *results, *files, *status;
    char repo[FIND_MAX][160];
    char rev[FIND_MAX][48];         /* its version now: files are listed and loaded from this one */
    long long downloads[FIND_MAX];
    int likes[FIND_MAX], n, picked;
    char text[FIND_MAX][300];
    const char *rows[FIND_MAX];
    char path[FILE_MAX][300];
    long long size[FILE_MAX];
    char sum[FILE_MAX][72];         /* SHA-256, "" not said */
    int nf;
    char ftext[FILE_MAX][400];
} Find;
static Find *FIND;

static void find_gone(SysDialog *d, void *data)
{
    (void) d;
    if (FIND == data)
        FIND = NULL;
    free(data);
}

static void find_close(SxWidget *w, void *data)
{
    (void) w;
    sys_dialog_close(data);
}

static void url_part(const char *in, char *out, size_t n)       /* letters, digits, -._~ ; the rest %XX */
{
    size_t k = 0;
    for (const unsigned char *c = (const unsigned char *) in; *c && k + 4 < n; c++) {
        if ((*c >= 'a' && *c <= 'z') || (*c >= 'A' && *c <= 'Z') || (*c >= '0' && *c <= '9') || strchr("-._~", *c))
            out[k++] = (char) *c;
        else
            k += (size_t) snprintf(out + k, n - k, "%%%02X", *c);
    }
    out[k] = 0;
}

static void results_done(int code, char *out)
{
    Find *f = FIND;
    if (!f)
        return;
    f->n = 0;
    f->picked = -1;
    SxJson *o = code == 0 ? sx_json_parse(out, (size_t) -1, NULL) : NULL;
    if (sx_json_is(o, SX_JSON_ARRAY))
        for (size_t i = 0; i < sx_json_len(o) && f->n < FIND_MAX; i++) {
            SxJson *m = sx_json_at(o, i);
            const char *id = sx_json_str(sx_json_get(m, "id"));
            if (!id || !*id)
                continue;
            snprintf(f->repo[f->n], sizeof f->repo[0], "%.159s", id);
            const char *rev = sx_json_str_or(sx_json_get(m, "sha"), "");
            int good = strlen(rev) == 40 && strspn(rev, "0123456789abcdef") == 40;
            snprintf(f->rev[f->n], sizeof f->rev[0], "%s", good ? rev : "main");
            f->downloads[f->n] = sx_json_int(sx_json_get(m, "downloads"), 0);
            f->likes[f->n] = (int) sx_json_int(sx_json_get(m, "likes"), 0);
            long long dl = f->downloads[f->n];
            char ds[32];
            snprintf(ds, sizeof ds, dl >= 1000000 ? "%.1f M" : dl >= 1000 ? "%.0f k" : "%.0f",
                     dl >= 1000000 ? dl / 1e6 : dl >= 1000 ? dl / 1e3 : (double) dl);
            /* TRANSLATORS: a list row (a model found); the tabs separate its columns, keep them */
            snprintf(f->text[f->n], sizeof f->text[0], ngettext("%s\t%s downloads\t%d likes", "%s\t%s downloads\t%d likes",
                                                                (unsigned long) f->likes[f->n]), f->repo[f->n], ds,
                     f->likes[f->n]);
            f->rows[f->n] = f->text[f->n];
            f->n++;
        }
    sx_json_free(o);
    sx_list_set_items(f->results, f->rows, f->n, -1);
    sx_fold_clear(f->files);
    char m[120];
    snprintf(m, sizeof m, code ? _("Hugging Face can't be reached.")
                          : f->n ? ngettext("%d found. Choose one to see its files.", "%d found. Choose one to see its files.",
                                            (unsigned long) f->n)
                                 : _("Nothing found."), f->n);
    sys_dialog_status(f->d, m);
    sx_window_relayout(form_window(sys_dialog_form(f->d)));
}

static void find_search(SxWidget *w, void *data)
{
    (void) w;
    Find *f = sys_dialog_data(data);
    char q[300], url[700];
    url_part(sx_entry_get(f->query), q, sizeof q);
    snprintf(url, sizeof url, "https://huggingface.co/api/models?search=%s&filter=gguf&sort=downloads&direction=-1&limit=%d"
             "&expand%%5B%%5D=sha&expand%%5B%%5D=downloads&expand%%5B%%5D=likes",
             q, FIND_MAX);
    char *argv[] = { "curl", "-s", "-f", "-A", "slynx/1.0", "--max-time", "20", url, NULL };
    if (run(argv, results_done))
        sys_dialog_status(f->d, _("Searching …"));
}

static int split_part(const char *p)      /* "-00002-of-00003.gguf": not the first part of a split file */
{
    const char *x = strstr(p, "-of-");
    return x && x - p >= 6 && strncmp(x - 5, "00001", 5) != 0;
}

static void files_done(int code, char *out)
{
    Find *f = FIND;
    if (!f)
        return;
    f->nf = 0;
    sx_fold_clear(f->files);
    SxJson *o = code == 0 ? sx_json_parse(out, (size_t) -1, NULL) : NULL;
    int sec_m = -1, sec_e = -1;
    if (sx_json_is(o, SX_JSON_ARRAY))
        for (size_t i = 0; i < sx_json_len(o) && f->nf < FILE_MAX; i++) {
            SxJson *e = sx_json_at(o, i);
            if (strcmp(sx_json_str_or(sx_json_get(e, "type"), ""), "file"))
                continue;
            const char *p = sx_json_str(sx_json_get(e, "path"));
            if (!p)
                continue;
            size_t l = strlen(p);
            if (l < 6 || strcasecmp(p + l - 5, ".gguf"))
                continue;
            int k = f->nf++;
            snprintf(f->path[k], sizeof f->path[0], "%.299s", p);
            f->size[k] = sx_json_int(sx_json_get(e, "size"), 0);
            SxJson *lfs_size = sx_json_get(sx_json_get(e, "lfs"), "size");
            if (lfs_size)
                f->size[k] = sx_json_int(lfs_size, 0);
            snprintf(f->sum[k], sizeof f->sum[0], "%.71s", sx_json_str_or(sx_json_get(sx_json_get(e, "lfs"), "oid"), ""));
            int eyes = strcasestr(p, "mmproj") != NULL;
            snprintf(f->ftext[k], sizeof f->ftext[0], "%-60.60s %6.1f GB%s", p, f->size[k] / 1073741824.0,
                     split_part(p) ? _("   (part)") : "");
            if (eyes && sec_e < 0)
                sec_e = sx_fold_section(f->files, _("Eyes (for models that see pictures)"));
            if (!eyes && sec_m < 0)
                sec_m = sx_fold_section(f->files, _("The model, in sizes (Q4 smaller and rougher, Q8 bigger and finer)"));
            sx_fold_item(f->files, eyes ? sec_e : sec_m, f->ftext[k], 0, (void *) (long) k);
        }
    sx_json_free(o);
    sys_dialog_status(f->d, code ? _("Hugging Face doesn't show its files (it may need a login).")
                                 : f->nf ? _("Tick what you want, then Download.") : _("No GGUF files in it."));
    sx_window_relayout(form_window(sys_dialog_form(f->d)));
}

static void find_pick(SxWidget *w, void *data)
{
    (void) data;
    Find *f = FIND;
    if (!f)
        return;
    int i = sx_list_get(w);
    if (i < 0 || i >= f->n)
        return;
    f->picked = i;
    char url[400];
    snprintf(url, sizeof url, "https://huggingface.co/api/models/%s/tree/%s?recursive=true", f->repo[i], f->rev[i]);
    char *argv[] = { "curl", "-s", "-f", "-A", "slynx/1.0", "--max-time", "30", url, NULL };
    if (run(argv, files_done))
        sys_dialog_status(f->d, _("Looking at its files …"));
}

/* what a file is called here. Many models' eyes are all called mmproj-F16.gguf, and the next one
 * would overwrite the last: the model's name (its repo's, without -GGUF) goes in front, unless it's
 * in there already */
static void local_name(const char *repo, const char *path, char *out, size_t n)
{
    const char *base = strrchr(path, '/') ? strrchr(path, '/') + 1 : path;
    const char *slash = strrchr(repo, '/');
    char model[160];
    snprintf(model, sizeof model, "%s", slash ? slash + 1 : repo);
    size_t l = strlen(model);
    if (l > 5 && !strcasecmp(model + l - 4, "GGUF") && strchr("-_.", model[l - 5]))
        model[l - 5] = 0;
    if (strcasestr(base, "mmproj") && *model && !strcasestr(base, model))
        snprintf(out, n, "%s-%s", model, base);
    else
        snprintf(out, n, "%s", base);
}

static void find_download(SxWidget *w, void *data)
{
    (void) w;
    Find *f = sys_dialog_data(data);
    if (f->picked < 0)
        return;
    char dest_dir[1024];
    llama_models_dir(dest_dir, sizeof dest_dir);
    sx_mkdirs(dest_dir, 0755);
    static char url[FILE_MAX][800], dest[FILE_MAX][1540];
    const char *urls[FILE_MAX], *dests[FILE_MAX], *sums[FILE_MAX];
    long long sizes[FILE_MAX], total = 0;
    int n = 0;
    for (int i = 0; i < sx_fold_count(f->files) && n < FILE_MAX; i++) {
        if (!sx_fold_checked(f->files, i))
            continue;
        int k = (int) (long) sx_fold_data(f->files, i);
        if (k < 0 || k >= f->nf)
            continue;
        char base[500], ppart[600];
        local_name(f->repo[f->picked], f->path[k], base, sizeof base);
        url_part(f->path[k], ppart, sizeof ppart);
        /* the path's slashes stay slashes */
        for (char *c; (c = strstr(ppart, "%2F"));) {
            *c = '/';
            memmove(c + 1, c + 3, strlen(c + 3) + 1);
        }
        snprintf(url[n], sizeof url[n], "https://huggingface.co/%.159s/resolve/%s/%.480s", f->repo[f->picked],
                 f->rev[f->picked], ppart);
        snprintf(dest[n], sizeof dest[n], "%s/%s", dest_dir, base);
        urls[n] = url[n];
        dests[n] = dest[n];
        sizes[n] = f->size[k];
        sums[n] = f->sum[k];
        total += f->size[k];
        n++;
    }
    if (!n) {
        sys_dialog_status(f->d, _("Tick a file first."));
        return;
    }
    char m[300];
    if (!llama_download(f->repo[f->picked], urls, dests, sizes, sums, n, m, sizeof m)) {
        sys_dialog_status(f->d, m);
        return;
    }
    snprintf(m, sizeof m, ngettext("Downloading %d file, %.1f GB, into %.150s. It goes on when this window closes.",
                                   "Downloading %d files, %.1f GB, into %.150s. It goes on when this window closes.",
                                   (unsigned long) n), n, total / 1073741824.0, dest_dir);
    sys_dialog_status(f->d, m);
    if (here())
        fill();
}

static void find_page(SxWidget *w, void *data)
{
    (void) w;
    Find *f = sys_dialog_data(data);
    if (f->picked < 0) {
        sys_dialog_status(f->d, _("Choose a model first."));

        return;
    }
    char url[300];
    snprintf(url, sizeof url, "https://huggingface.co/%s", f->repo[f->picked]);
    char *argv[] = { "xdg-open", url, NULL };
    sys_spawn(argv);
}

static void open_find(void)
{
    if (FIND) {
        sys_dialog_raise(FIND->d);
        return;
    }
    Find *f = calloc(1, sizeof *f);
    f->picked = -1;
    f->d = sys_dialog_new(_("Find models"), "", 735, 570, find_gone, f);
    if (!f->d) {
        free(f);
        return;
    }
    FIND = f;
    SysForm *fo = sys_dialog_form(f->d);
    form_full_width(fo);
    SxWindow *win = form_window(fo);
    f->query = sx_entry_new(win, "", _("a name: qwen, gemma, llama … then Enter"));
    sx_entry_search(f->query, 1);
    sx_widget_on_change(f->query, find_search, f->d);
    form_wide(fo, f->query);
    f->results = sx_list_new(win, NULL, 0, -1);
    sx_widget_on_change(f->results, find_pick, NULL);
    form_fill(fo, f->results, 75, 0);
    f->files = sx_fold_new(win);
    form_fill_as(fo, f->files, sx_fold_height);
    sys_dialog_button(f->d, _("Close"), SX_BUTTON_NORMAL, find_close);
    sys_dialog_button(f->d, _("Download"), SX_BUTTON_ACCENT, find_download);
    sys_dialog_button(f->d, _("Hugging Face page"), SX_BUTTON_NORMAL, find_page);
    sys_dialog_ready(f->d);
    sys_dialog_status(f->d, _("Searches Hugging Face for GGUF models, the most downloaded first."));
}

/* one more option at the end of a line of them; what doesn't fit is cut, len stays inside */
static void opt_add(char *out, size_t n, size_t *len, const char *flag, const char *val)
{
    if (*len + 1 >= n)
        return;
    *len += (size_t) snprintf(out + *len, n - *len, "%s%s%s%s", *len ? " " : "", flag, *val ? " " : "", val);
    if (*len >= n)
        *len = n - 1;
}

/* ---- a model's settings (or a new one): ~/.config/slynx/models/<id>.txt (../llama.c) ---- */
/* the writing style a model starts with; a chat program's own values win when it sends them with a
 * message: the same names on both sides */
#define N_SAMP 10
/* the sliders: from, to, one step, where it rests while empty (llama-server's own default) */
static const struct { const char *flag, *alt, *label, *hint; double min, max, step, rest; } SAMP[N_SAMP] = {
    { "--temp", "--temperature", N_("Temperature"), N_("how free it writes: 0.3 careful … 1.0 lively (empty: 0.8)"), 0, 2, 0.05, 0.8 },
    { "--min-p", NULL, "Min-P", N_("cuts unlikely words, good with a high temperature: 0.05"), 0, 1, 0.01, 0.05 },
    { "--top-p", NULL, "Top-P", N_("only the likeliest words adding up to this: 0.95"), 0, 1, 0.01, 0.95 },
    { "--top-k", NULL, "Top-K", N_("only this many likeliest words: 40"), 0, 200, 1, 40 },
    { "--repeat-penalty", NULL, N_("Repeat penalty"), N_("against saying the same again: 1.1"), 1, 2, 0.01, 1 },
    { "--dry-multiplier", NULL, "DRY", N_("against repeated phrases: 0.8 (0 off)"), 0, 2, 0.05, 0 },
    { "--xtc-probability", NULL, N_("XTC probability"), N_("now and then skips the obvious word: 0.5 (0 off)"), 0, 1, 0.01, 0 },
    { "--xtc-threshold", NULL, N_("XTC threshold"), N_("which words count as obvious: 0.1"), 0, 0.5, 0.01, 0.1 },
    { "-n", "--n-predict", N_("Answer length"), N_("at most this many tokens (empty: no limit)"), 0, 0, 0, 0 },
    /* TRANSLATORS: the random seed a model starts from */
    { "--seed", NULL, N_("Seed"), N_("the same seed, the same answer (empty: different each time)"), 0, 0, 0, 0 },
};
/* what each does, for newcomers (tooltips), in SAMP's order */
static const char *const SAMP_TIPS[N_SAMP] = {
    N_("0.3 careful, 0.7–0.9 normal, 1.2 lively"),
    N_("Usual 0.05"),
    N_("Usual 0.95, 1 off"),
    N_("Usual 40, 0 off"),
    N_("1.0 off, 1.05–1.1 mild"),
    N_("0 off, 0.8 usual"),
    N_("0 off, 0.5 creative"),
    N_("Usual 0.1"),
    N_("Empty: no limit"),
    N_("Empty: random"),
};
typedef struct {
    SysDialog *d;
    char id[96];                    /* "" a new one */
    SxWidget *name, *desc, *model, *eyes, *ctx, *layers, *opts;
    int cut;                        /* the file's options are longer than what is shown: not saved over */
    SxWidget *parallel, *threads, *batch, *ubatch, *fa, *ctk, *ctv, *jinja, *mlock, *nommap;
    SxWidget *samp[N_SAMP];
    const char *model_names[MAXF + 1], *eye_names[MAXF + 1];
    char model_paths[MAXF + 1][600], eye_paths[MAXF + 1][600];
    int n_models, n_eyes;
} Ls;

static void ls_gone(SysDialog *d, void *data)
{
    (void) d;
    free(data);
}

static void ls_close(SxWidget *w, void *data)
{
    (void) w;
    sys_dialog_leave(data);
}

/* a file for the launcher: relative to the models folder when it's in it */
static void rel(const char *path, char *out, size_t n)
{
    size_t k = strlen(P.models_dir);
    if (k && !strncmp(path, P.models_dir, k) && path[k] == '/')
        snprintf(out, n, "%s", path + k + 1);
    else
        snprintf(out, n, "%s", path);
}

static void ls_save(SxWidget *w, void *data)
{
    (void) w;
    Ls *l = sys_dialog_data(data);
    const char *name = sx_entry_get(l->name);
    if (!*name || strchr(name, '\n')) {
        sys_dialog_status(l->d, _("A name, please."));
        return;
    }
    int m = sx_dropdown_get(l->model), e = sx_dropdown_get(l->eyes);
    if (m < 0 || m >= l->n_models) {
        sys_dialog_status(l->d, _("Choose its model file."));
        return;
    }
    const char *ctx = sx_entry_get(l->ctx), *layers = sx_entry_get(l->layers), *opts = sx_entry_get(l->opts);
    for (const char *c = ctx; *c; c++)
        if (*c < '0' || *c > '9') {
            sys_dialog_status(l->d, _("The context: a number of tokens, like 32768."));
            return;
        }
    if (*layers && strcmp(layers, "all") && strcmp(layers, "auto") && strspn(layers, "0123456789") != strlen(layers)) {
        sys_dialog_status(l->d, _("GPU layers: all, auto, or a number."));
        return;
    }
    /* a new one's file name: from its name */
    char id[96];
    if (*l->id) {
        snprintf(id, sizeof id, "%s", l->id);
    } else {
        size_t k = 0;
        for (const char *c = name; *c && k < 60; c++) {
            char ch = (char) (*c >= 'A' && *c <= 'Z' ? *c - 'A' + 'a' : *c);
            if ((ch >= 'a' && ch <= 'z') || (ch >= '0' && ch <= '9') || ch == '.')
                id[k++] = ch;
            else if (k && id[k - 1] != '-')
                id[k++] = '-';
        }
        while (k && id[k - 1] == '-')
            k--;
        id[k] = 0;
        if (!*id)
            snprintf(id, sizeof id, "model");
        char p[700], base[96];
        snprintf(base, sizeof base, "%.80s", id);
        for (int n = 2; launcher_path(id, p, sizeof p), access(p, F_OK) == 0; n++)
            snprintf(id, sizeof id, "%.80s-%d", base, n);
    }
    char path[700], tmp[720];
    launcher_path(id, path, sizeof path);
    /* what we don't show (persona, …) stays as it was */
    static char keep[8192];
    size_t kl = 0;
    keep[0] = 0;
    FILE *old = fopen(path, "r");
    if (old) {
        char *line = NULL, key[32];
        size_t cap = 0;
        while (getline(&line, &cap, old) > 0) {     /* whole lines, however long */
            if (sscanf(line, "%31[a-z_]:", key) == 1 &&
                (!strcmp(key, "name") || !strcmp(key, "description") || !strcmp(key, "model") || !strcmp(key, "eyes") ||
                 !strcmp(key, "gpu_layers") || !strcmp(key, "options")))
                continue;
            if (kl + strlen(line) < sizeof keep - 1) {
                memcpy(keep + kl, line, strlen(line) + 1);
                kl += strlen(line);
            }
        }
        free(line);
        fclose(old);
    }
    char dir[700];
    llama_launchers_dir(dir, sizeof dir);
    sx_mkdirs(dir, 0755);
    snprintf(tmp, sizeof tmp, "%s.new", path);
    FILE *f = fopen(tmp, "w");
    if (!f) {
        sys_dialog_status(l->d, _("Couldn't save the model's settings."));
        return;
    }
    char r[600];
    fprintf(f, "name: %s\n", name);
    if (*sx_entry_get(l->desc))
        fprintf(f, "description: %s\n", sx_entry_get(l->desc));
    rel(l->model_paths[m], r, sizeof r);
    fprintf(f, "model: %s\n", r);
    if (e > 0 && e < l->n_eyes) {
        rel(l->eye_paths[e], r, sizeof r);
        fprintf(f, "eyes: %s\n", r);
    }
    if (*layers)
        fprintf(f, "gpu_layers: %s\n", layers);
    /* the options line: the fields, then everything else as it was */
    char all[LLAMA_OPTIONS];
    size_t al = 0;
    all[0] = 0;
#define ADD(flag, val) opt_add(all, sizeof all, &al, flag, val)
    if (*ctx)
        ADD("-c", ctx);
    const char *par = sx_entry_get(l->parallel), *thr = sx_entry_get(l->threads), *bat = sx_entry_get(l->batch),
               *ub = sx_entry_get(l->ubatch);
    const char *nums[] = { par, thr, bat, ub };
    for (int i = 0; i < 4; i++)
        if (strspn(nums[i], "0123456789") != strlen(nums[i])) {
            fclose(f);
            unlink(tmp);
            sys_dialog_status(l->d, _("Parallel, threads and the batches: numbers, or empty."));
            return;
        }
    if (*par)
        ADD("--parallel", par);
    if (*thr)
        ADD("-t", thr);
    if (*bat)
        ADD("-b", bat);
    if (*ub)
        ADD("-ub", ub);
    static const char *const FA[] = { "", "on", "off", "auto" }, *const CT[] = { "", "f16", "q8_0", "q4_0" };
    int fa = sx_dropdown_get(l->fa), ck = sx_dropdown_get(l->ctk), cv = sx_dropdown_get(l->ctv);
    if (fa > 0)
        ADD("-fa", FA[fa]);
    if (ck > 0)
        ADD("-ctk", CT[ck]);
    if (cv > 0)
        ADD("-ctv", CT[cv]);
    if (sx_check_get(l->jinja))
        ADD("--jinja", "");
    if (sx_check_get(l->mlock))
        ADD("--mlock", "");
    if (sx_check_get(l->nommap))
        ADD("--no-mmap", "");
    for (int i = 0; i < N_SAMP; i++) {
        const char *v = sx_entry_get(l->samp[i]);
        if (!*v)
            continue;
        if (strspn(v, "0123456789.-") != strlen(v)) {
            fclose(f);
            unlink(tmp);
            char m[160];
            snprintf(m, sizeof m, _("%s: a number, or empty."), _(SAMP[i].label));
            sys_dialog_status(l->d, m);
            return;
        }
        ADD(SAMP[i].flag, v);
    }
    if (*opts)
        ADD(opts, "");
#undef ADD
    if (l->cut || al + 1 >= sizeof all) {       /* too long: nothing saved rather than half of it */
        fclose(f);
        unlink(tmp);
        sys_dialog_status(l->d, _("Couldn't save the model's settings."));
        return;
    }
    if (*all)
        fprintf(f, "options: %s\n", all);
    fputs(keep, f);
    if (fclose(f) != 0 || rename(tmp, path) != 0) {
        sys_dialog_status(l->d, _("Couldn't save the model's settings."));
        return;
    }
    snprintf(l->id, sizeof l->id, "%s", id);
    sys_dialog_status(l->d, _("Saved."));
    sys_dialog_asks(l->d, NULL);
    if (here()) {
        read_launchers();
        fill();
    }
}

static int samp_index(const char *t)
{
    for (int i = 0; i < N_SAMP; i++)
        if (!strcmp(t, SAMP[i].flag) || (SAMP[i].alt && !strcmp(t, SAMP[i].alt)))
            return i;
    return -1;
}

static void open_settings(int launcher, int file)
{
    Ls *l = calloc(1, sizeof *l);
    l->d = sys_dialog_new(launcher >= 0 ? _("Model settings") : _("New model"), "", 720, 735, ls_gone, l);
    if (!l->d) {
        free(l);
        return;
    }
    SysForm *fo = sys_dialog_form(l->d);
    SxWindow *win = form_window(fo);
    /* the files to choose from: models and eyes */
    l->eye_names[0] = N_("none");
    l->n_eyes = 1;
    for (int i = 0; i < P.nf; i++) {
        if (P.f[i].eyes) {
            snprintf(l->eye_paths[l->n_eyes], sizeof l->eye_paths[0], "%s", P.f[i].path);
            l->eye_names[l->n_eyes] = P.f[i].name;
            l->n_eyes++;
        } else {
            snprintf(l->model_paths[l->n_models], sizeof l->model_paths[0], "%s", P.f[i].path);
            l->model_names[l->n_models] = P.f[i].name;
            l->n_models++;
        }
    }
    int m_sel = 0, e_sel = 0;
    char ctx[32] = "", layers[32] = "", opts[LLAMA_OPTIONS] = "", name[128] = "", desc[300] = "";
    char par[16] = "", thr[16] = "", bat[16] = "", ub[16] = "", samp[N_SAMP][16];
    memset(samp, 0, sizeof samp);
    int fa_sel = 0, ck_sel = 0, cv_sel = 0, jinja = 0, mlock = 0, nommap = 0;
    if (launcher >= 0) {
        Launcher *x = &P.l[launcher];
        snprintf(l->id, sizeof l->id, "%s", x->id);
        snprintf(name, sizeof name, "%s", x->name);
        snprintf(desc, sizeof desc, "%s", x->desc);
        char full[1000];
        launcher_file(x, x->model, full, sizeof full);
        for (int i = 0; i < l->n_models; i++)
            if (!strcmp(l->model_paths[i], full))
                m_sel = i;
        if (*x->eyes) {
            launcher_file(x, x->eyes, full, sizeof full);
            for (int i = 1; i < l->n_eyes; i++)
                if (!strcmp(l->eye_paths[i], full))
                    e_sel = i;
        }
        /* its file: gpu_layers and options, the context taken out of the options */
        char lp[700], line[LLAMA_OPTIONS + 300], key[32], val[LLAMA_OPTIONS + 100];
        launcher_path(x->id, lp, sizeof lp);
        FILE *f = fopen(lp, "r");
        while (f && fgets(line, sizeof line, f)) {
            if (sscanf(line, "%31[a-z_]: %4195[^\n]", key, val) != 2)
                continue;
            if (!strcmp(key, "gpu_layers"))
                snprintf(layers, sizeof layers, "%.31s", val);
            else if (!strcmp(key, "options")) {
                /* the ones with a field of their own go there; the rest stays in "other options" */
                l->cut = strlen(val) >= LLAMA_OPTIONS;
                val[LLAMA_OPTIONS - 1] = 0;
                char *tok[LLAMA_OPTIONS / 2];
                int nt = 0;
                char *save = NULL;
                for (char *t = strtok_r(val, " ", &save); t && nt < LLAMA_OPTIONS / 2; t = strtok_r(NULL, " ", &save))
                    tok[nt++] = t;
                size_t ol = 0;
                for (int i = 0; i < nt; i++) {
                    const char *t = tok[i], *next = i + 1 < nt ? tok[i + 1] : "";
#define IS(a, b) (!strcmp(t, a) || !strcmp(t, b))
                    if (IS("-c", "--ctx-size") && *next) {
                        snprintf(ctx, sizeof ctx, "%.31s", next), i++;
                    } else if (IS("-np", "--parallel") && *next) {
                        snprintf(par, sizeof par, "%.15s", next), i++;
                    } else if (IS("-t", "--threads") && *next) {
                        snprintf(thr, sizeof thr, "%.15s", next), i++;
                    } else if (IS("-b", "--batch-size") && *next) {
                        snprintf(bat, sizeof bat, "%.15s", next), i++;
                    } else if (IS("-ub", "--ubatch-size") && *next) {
                        snprintf(ub, sizeof ub, "%.15s", next), i++;
                    } else if (IS("-fa", "--flash-attn")) {
                        if (!strcmp(next, "on") || !strcmp(next, "off") || !strcmp(next, "auto"))
                            fa_sel = !strcmp(next, "on") ? 1 : !strcmp(next, "off") ? 2 : 3, i++;
                        else
                            fa_sel = 1;     /* the older bare flag */
                    } else if (IS("-ctk", "--cache-type-k") && *next) {
                        ck_sel = !strcmp(next, "f16") ? 1 : !strcmp(next, "q8_0") ? 2 : !strcmp(next, "q4_0") ? 3 : 0;
                        if (!ck_sel)
                            opt_add(opts, sizeof opts, &ol, t, next);
                        i++;
                    } else if (IS("-ctv", "--cache-type-v") && *next) {
                        cv_sel = !strcmp(next, "f16") ? 1 : !strcmp(next, "q8_0") ? 2 : !strcmp(next, "q4_0") ? 3 : 0;
                        if (!cv_sel)
                            opt_add(opts, sizeof opts, &ol, t, next);
                        i++;
                    } else if (samp_index(t) >= 0 && *next) {
                        snprintf(samp[samp_index(t)], sizeof samp[0], "%.15s", next), i++;
                    } else if (!strcmp(t, "--jinja")) {
                        jinja = 1;
                    } else if (!strcmp(t, "--mlock")) {
                        mlock = 1;
                    } else if (!strcmp(t, "--no-mmap")) {
                        nommap = 1;
                    } else {
                        opt_add(opts, sizeof opts, &ol, t, "");
                    }
#undef IS
                }
            }
        }
        if (f)
            fclose(f);
    } else if (file >= 0) {
        for (int i = 0; i < l->n_models; i++)
            if (!strcmp(l->model_paths[i], P.f[file].path))
                m_sel = i;
        size_t nl = strlen(P.f[file].name);
        snprintf(name, sizeof name, "%.*s", (int) (nl > 5 ? nl - 5 : nl), P.f[file].name);   /* without .gguf */
        snprintf(ctx, sizeof ctx, "32768");
    }
    l->name = sx_entry_new(win, name, _("what the chat calls it"));
    l->desc = sx_entry_new(win, desc, _("one line, optional"));
    l->model = sx_dropdown_new(win, l->model_names, l->n_models, m_sel);
    l->eyes = sx_dropdown_new(win, l->eye_names, l->n_eyes, e_sel);
    l->ctx = sx_entry_new(win, ctx, _("tokens it remembers, like 32768"));
    l->layers = sx_entry_new(win, layers, _("all (everything on the graphics card), auto, or a number"));
    l->opts = sx_entry_new(win, "", _("anything else for llama-server, as on its command line"));
    sx_entry_room(l->opts, LLAMA_OPTIONS);
    sx_entry_set(l->opts, opts);
    l->cut |= strcmp(sx_entry_get(l->opts), opts) != 0;
    l->parallel = sx_entry_new(win, par, _("chats at the same time (empty: llama-server decides)"));
    l->threads = sx_entry_new(win, thr, _("processor threads (empty: llama-server decides)"));
    l->batch = sx_entry_new(win, bat, _("tokens read in one go (empty: 2048)"));
    l->ubatch = sx_entry_new(win, ub, _("the same, per step on the card (empty: 512)"));
    /* TRANSLATORS: flash attention: on, off, or automatic */
    static const char *const FA_N[] = { N_("llama-server decides"), N_("on"), N_("off"), N_("auto") };
    static const char *const CT_N[] = { N_("llama-server decides (f16)"), N_("f16: full"), N_("q8_0: half the memory"),
                                        N_("q4_0: a quarter, a bit rougher") };
    l->fa = sx_dropdown_new(win, FA_N, 4, fa_sel);
    l->ctk = sx_dropdown_new(win, CT_N, 4, ck_sel);
    l->ctv = sx_dropdown_new(win, CT_N, 4, cv_sel);
    l->jinja = sx_check_new(win, _("Own chat template (Jinja): tools, thinking"), jinja);
    l->mlock = sx_check_new(win, _("Lock in memory (mlock)"), mlock);
    l->nommap = sx_check_new(win, _("No mmap"), nommap);
    SxWidget *e[] = { l->name, l->desc, l->ctx, l->layers, l->opts, l->parallel, l->threads, l->batch, l->ubatch };
    for (int i = 0; i < 9; i++)
        sx_entry_chars(e[i], 56);
    form_heading(fo, N_("The model"));
    form_row(fo, N_("Name"), l->name);
    form_row(fo, N_("Description"), l->desc);
    form_row(fo, N_("Model file"), l->model);
    form_row(fo, N_("Eyes"), l->eyes);
    form_heading(fo, N_("Memory"));
    form_row(fo, N_("Context"), l->ctx);
    form_row(fo, N_("GPU layers"), l->layers);
    form_row(fo, N_("KV cache, keys"), l->ctk);
    form_row(fo, N_("KV cache, values"), l->ctv);
    form_row(fo, NULL, l->mlock);
    form_row(fo, NULL, l->nommap);
    form_heading(fo, N_("Speed"));
    form_row(fo, N_("Flash attention"), l->fa);
    form_row(fo, N_("Parallel"), l->parallel);
    form_row(fo, N_("Threads"), l->threads);
    form_row(fo, N_("Batch"), l->batch);
    form_row(fo, N_("Micro-batch"), l->ubatch);
    form_heading(fo, N_("Writing style"));
    form_text(fo, N_("Chat programs can override"));
    for (int i = 0; i < N_SAMP; i++) {
        if (SAMP[i].step > 0) {         /* a slider and the exact number; the hint under them */
            SxWidget *slider;
            l->samp[i] = form_knob(fo, SAMP[i].min, SAMP[i].max, SAMP[i].step, SAMP[i].rest, NULL, NULL, &slider);
            form_knob_set(l->samp[i], samp[i]);
            SxWidget *line[] = { slider, l->samp[i] };
            form_line(fo, SAMP[i].label, line, 2);
            form_tip(fo, SAMP_TIPS[i]);
            form_text(fo, SAMP[i].hint);
            continue;
        }
        l->samp[i] = sx_entry_new(win, samp[i], _(SAMP[i].hint));
        sx_entry_chars(l->samp[i], 56);
        form_row(fo, SAMP[i].label, l->samp[i]);
        form_tip(fo, SAMP_TIPS[i]);
    }
    form_heading(fo, N_("More"));
    form_row(fo, NULL, l->jinja);
    form_row(fo, N_("Other options"), l->opts);
    sys_dialog_button(l->d, _("Close"), SX_BUTTON_NORMAL, ls_close);
    sys_dialog_button(l->d, _("Save"), SX_BUTTON_ACCENT, ls_save);
    sys_dialog_ready(l->d);
    sys_dialog_asks(l->d, NULL);
}

static void build(SysForm *f)
{
    SxWindow *win = form_window(f);
    memset(&P, 0, sizeof P);
    P.form = f;
    P.token = form_token(f);
    P.picked = -1;
    llama_models_dir(P.models_dir, sizeof P.models_dir);
    llama_server_path(P.llama_server, sizeof P.llama_server);
    sx_which("ollama", P.ollama, sizeof P.ollama);
    read_launchers();
    read_files();
    form_full_width(f);
    machines_line(f);
    form_group(f, G_NONE);
    form_heading(f, N_("such empty"));
    form_text(f, N_("Ollama or GGUF files, needs llama-server"));
    form_group(f, 0);
    P.head = sx_para_new(win, "", SX_LABEL_NORMAL);
    P.stop = sx_button_new(win, _("Stop"), SX_BUTTON_NORMAL);
    P.find = sx_button_new(win, _("Find models…"), SX_BUTTON_ACCENT);
    sx_widget_on_change(P.stop, on_button, NULL);
    sx_widget_on_change(P.find, on_button, NULL);
    SxWidget *top[] = { P.stop, P.find };
    form_item(f, P.head, top, 2);
    form_group(f, G_DOWNLOADS);
    P.downloads = sx_label_new(win, "", SX_LABEL_DIM);
    P.dl_pause = sx_button_new(win, _("Pause all"), SX_BUTTON_NORMAL);
    P.dl_cancel = sx_button_new(win, _("Cancel all"), SX_BUTTON_NORMAL);
    sx_widget_on_change(P.dl_pause, on_dl_button, NULL);
    sx_widget_on_change(P.dl_cancel, on_dl_button, NULL);
    SxWidget *all[] = { P.dl_pause, P.dl_cancel };
    form_item(f, P.downloads, all, 2);
    P.dl_list = sx_list_new(win, NULL, 0, -1);
    sx_list_on_action(P.dl_list, on_dl_action, NULL);
    form_wide(f, P.dl_list);
    form_gap(f);
    form_group(f, 0);
    P.list = sx_list_new(win, NULL, 0, -1);
    sx_widget_on_change(P.list, on_pick, NULL);
    sx_list_on_action(P.list, on_action, NULL);
    form_fill(f, P.list, 150, 15);      /* what each one is: its columns; what to do: its icons */
    form_group(f, 0);
    form_gap(f);
    /* empty: what AIcove found by itself, shown in the field */
    static char found_dir[1200], found_server[1200];
    char fp[1024];
    if (llama_found_models_dir(fp, sizeof fp))
        snprintf(found_dir, sizeof found_dir, _("empty: %s (found)"), fp);
    else
        snprintf(found_dir, sizeof found_dir, "%s", _("~/models: where downloads go, searched first"));
    if (sx_which("llama-server", fp, sizeof fp) || llama_found_server(fp, sizeof fp))
        snprintf(found_server, sizeof found_server, _("empty: %s (found)"), fp);
    else
        snprintf(found_server, sizeof found_server, "%s", _("not found: install llama.cpp, or choose it"));
    form_setting_path(f, N_("Models folder"), "ai", "models-dir", found_dir, "", 0);
    form_setting_path(f, N_("llama-server"), "ai", "llama-server", found_server, "", 1);
    char prog[1024];
    llama_server_path(prog, sizeof prog);
    form_ai_server(f, prog, &TESTED_LLAMA);
    /* when one nobody uses stops: AI → Defaults (for every helper too) */
}

const SysPage page_models = {
    .area = N_("AI"), .name = N_("Chat"), .id = "ai/chat",       /* "ai/models" before: main.c takes it too */
    .words = "models llm language llama gguf ollama launcher start stop huggingface lm studio llama-server folder",
    .about = "The language models on this machine.",

    .build = build, .load = load, .apply = form_theme_apply,
};
