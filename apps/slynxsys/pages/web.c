/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* Server → Web: what serves web pages on this machine, found by itself (../webdet.c), one tab each:
 *
 *   wwwdev   your sites' local copies, as ~/bin/wwwdev runs them (~/Projects/www/sites.conf): running
 *            or not, Start / Stop (all or one), Open, Sync with the server and Logs in a terminal
 *   Apache   running or not, on at boot, its ports; Start / Stop / Reload / Restart and On at boot
 *            through the system's own service (slynx-roothelper, pkexec); its sites (the main one and
 *            every VirtualHost) with Open; the error log in a terminal; a sites file that's
 *            switched off is said
 *   nginx    the same, with its server { } blocks
 *
 * Nothing found: "such empty", what the page is for, and wwwdev: Create new (wwwdev init in a
 * terminal) when it's installed, Get wwwdev (its page) when not. */
#include "../sys.h"
#include "../ports.h"
#include "../svc.h"
#include "../webdet.h"
#include <dirent.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

#define MAXS 64
enum { T_WWWDEV = 1, T_APACHE, T_NGINX };
enum { G_NONE = 1, G_DEV_PICKED, G_AP_PICKED, G_NG_PICKED, G_AP_OFF, G_NG_OFF };

/* ---- wwwdev ---- */
typedef struct {
    char name[128], db[64], source[256];
    int port, up;
} Site;

static struct {
    Site s[MAXS];
    int n, picked, db_up;
    char text[MAXS][300];
    const char *rows[MAXS];
    char wwwdev[600], conf[600];
    SxWidget *head, *all_start, *all_stop, *list;
    int act[MAXS][4];               /* what each row's icons do (D_*) */
} D;

/* a site's icons (as in AIcove): ▶ or ■, ↗ open, ⟳ sync with the server (when it
 * came from one), 📄 its logs */
enum { D_RUN, D_OPEN, D_SYNC, D_LOGS };

/* ---- Apache, nginx: the same widgets twice ---- */
typedef struct {
    WebServer w;
    int boot, picked, g_picked, g_off;
    char text[WEB_SITES][700];
    const char *rows[WEB_SITES];
    /* what is installed and where: the files it reads, its logs */
    char fpath[32][300], ftext[32][400];
    const char *frows[32];
    int nf;
    SxWidget *head, *off, *start, *stop, *reload, *restart, *boot_c, *logs, *list;
    SxWidget *bin, *version, *svc, *files;
} Srv;

static struct {
    SysForm *form;
    unsigned token;             /* form_token: still this page? (sys_form_is) */
    SxWidget *tabs, *empty_btn;
    char wwwdev_cmd[600];           /* wwwdev, wherever it is ("" not installed) */
    int tab_of[3], n_tabs, tab;     /* tab_of[i]: T_* of the i-th tab shown */
    Srv ap, ng;
} P;

static struct {
    pid_t pid;
} J;

/* ---- wwwdev ---- */
static int mariadb_up(void)
{
    DIR *d = opendir("/proc");
    if (!d)
        return 0;
    struct dirent *e;
    int up = 0;
    while (!up && (e = readdir(d))) {
        char p[300], comm[32] = "";
        snprintf(p, sizeof p, "/proc/%s/comm", e->d_name);
        FILE *f = fopen(p, "r");
        if (!f)
            continue;
        if (fgets(comm, sizeof comm, f))
            comm[strcspn(comm, "\n")] = 0;
        fclose(f);
        up = !strcmp(comm, "mariadbd") || !strcmp(comm, "mysqld");
    }
    closedir(d);
    return up;
}

static void dev_read(void)
{
    D.n = 0;
    FILE *f = fopen(D.conf, "r");
    if (!f)
        return;
    char l[700];
    while (D.n < MAXS && fgets(l, sizeof l, f)) {
        Site *s = &D.s[D.n];
        if (l[0] == '#' || sscanf(l, "%127s %d %63s %255s", s->name, &s->port, s->db, s->source) != 4)
            continue;
        D.n++;
    }
    fclose(f);
    static Port ports[512];
    int np = ports_read(ports, 512);
    for (int i = 0; i < D.n; i++) {
        D.s[i].up = 0;
        for (int k = 0; k < np; k++)
            if (ports[k].tcp && ports[k].port == D.s[i].port)
                D.s[i].up = 1;
    }
    D.db_up = mariadb_up();
}

static void dev_fill(void)
{
    dev_read();
    int up = 0;
    for (int i = 0; i < D.n; i++) {
        up += D.s[i].up;
        snprintf(D.text[i], sizeof D.text[0], "%s\t:%d\t%s\t%s%s", D.s[i].name, D.s[i].port,
                 D.s[i].up ? _("running") : _("stopped"), strcmp(D.s[i].db, "-") ? _("database ") : "",
                 strcmp(D.s[i].db, "-") ? D.s[i].db : "");
        D.rows[i] = D.text[i];
    }
    sx_list_set_items(D.list, D.rows, D.n, D.picked < D.n ? D.picked : -1);
    for (int i = 0; i < D.n; i++) {
        const char *icons[4], *tips[4];
        int n = 0, *a = D.act[i];
        a[n] = D_RUN, icons[n] = D.s[i].up ? "media-playback-stop" : "media-playback-start",
        tips[n++] = D.s[i].up ? N_("Stop") : N_("Start");
        a[n] = D_OPEN, icons[n] = "go-jump", tips[n++] = N_("Open");
        if (strcmp(D.s[i].source, "-"))
            a[n] = D_SYNC, icons[n] = "view-refresh", tips[n++] = N_("Sync with the server");
        a[n] = D_LOGS, icons[n] = "text-x-log", tips[n++] = N_("Logs");
        sx_list_row_actions(D.list, i, icons, tips, n);
    }
    char h[200];
    snprintf(h, sizeof h, _("%d of %d running   ·   MariaDB %s"), up, D.n, D.db_up ? _("running") : _("stopped"));
    sx_label_set(D.head, h);
    sx_widget_disable(D.all_start, J.pid != 0);
    sx_widget_disable(D.all_stop, J.pid != 0 || (!up && !D.db_up));
}

/* ---- Apache, nginx ---- */
static void srv_read(Srv *s, int nginx)
{
    if (nginx)
        web_nginx(&s->w);
    else
        web_apache(&s->w);
    s->boot = 0;
    if (*s->w.service) {
        static Svc all[512];
        int n = svc_list(all, 512);
        for (int i = 0; i < n; i++)
            if (!strcmp(all[i].name, s->w.service))
                s->boot = all[i].enabled;
    }
}

static void srv_fill(Srv *s, const char *what)
{
    WebServer *w = &s->w;
    char ports[100] = "";
    for (int i = 0; i < w->n_ports; i++)
        snprintf(ports + strlen(ports), sizeof ports - strlen(ports), "%s%d", i ? ", " : "", w->ports[i]);
    char h[400];
    /* TRANSLATORS: "Apache running   ·   on at boot   ·   ports 80, 443" */
    snprintf(h, sizeof h, ngettext("%s %s   ·   %s at boot   ·   port %s", "%s %s   ·   %s at boot   ·   ports %s",
                                   (unsigned long) w->n_ports),
             what, w->running ? _("running") : _("stopped"), s->boot ? _("on") : _("off"), *ports ? ports : _("none"));
    sx_para_set(s->head, h);
    int has_svc = *w->service != 0, busy = J.pid != 0;
    sx_widget_disable(s->start, !has_svc || busy || w->running);
    sx_widget_disable(s->stop, !has_svc || busy || !w->running);
    sx_widget_disable(s->reload, !has_svc || busy || !w->running);
    sx_widget_disable(s->restart, !has_svc || busy || !w->running);
    sx_widget_disable(s->boot_c, !has_svc || busy);
    sx_check_set(s->boot_c, s->boot);
    sx_widget_disable(s->logs, !w->log_readable);
    form_show_group(P.form, s->g_off, *w->off_include != 0);
    if (*w->off_include) {
        char t[500];
        snprintf(t, sizeof t, _("Switched off, so its sites don't count: %s"), w->off_include);
        sx_para_set(s->off, t);
    }
    for (int i = 0; i < w->n_sites; i++) {
        WebSite *x = &w->site[i];
        snprintf(s->text[i], sizeof s->text[0], "%s\t:%d\t%.400s", *x->name ? x->name : _("(the main site)"),
                 x->port, *x->root ? x->root : _("no folder set"));
        s->rows[i] = s->text[i];
    }
    sx_list_set_items(s->list, s->rows, w->n_sites, s->picked < w->n_sites ? s->picked : -1);
    for (int i = 0; i < w->n_sites; i++) {      /* ↗ the site, 📁 its folder */
        static const char *const ICONS[] = { "go-jump", "folder" }, *const TIPS[] = { N_("Open the site"), N_("Open its folder") };
        sx_list_row_actions(s->list, i, ICONS, TIPS, 2);
    }
    /* installed: the program, its version, its service */
    sx_label_set(s->bin, *w->bin ? w->bin : _("not found"));
    sx_label_set(s->version, *w->version ? w->version : "—");
    sx_label_set(s->svc, *w->service ? w->service : _("none found"));
    /* its files: every config it reads (the main one first), a switched-off sites file, the logs;
     * shown short (narrow column): below the main config's folder relative, a log by its name */
    s->nf = 0;
    char base[300] = "";
    if (w->n_files) {
        snprintf(base, sizeof base, "%s", w->file[0].path);
        char *sl = strrchr(base, '/');
        if (sl)
            sl[1] = 0;
    }
#define FILE_ROW(kind, path)                                                                              \
    do {                                                                                                  \
        if (s->nf < 32 && *(path)) {                                                                      \
            snprintf(s->fpath[s->nf], sizeof s->fpath[0], "%s", path);                                    \
            const char *shown = *base && !strncmp(path, base, strlen(base)) ? (path) + strlen(base)       \
                              : strrchr(path, '/') && !strncmp(kind, "log", 3) ? strrchr(path, '/') + 1 : (path); \
            snprintf(s->ftext[s->nf], sizeof s->ftext[0], "%s\t%s", _(kind), shown);                      \
            s->frows[s->nf] = s->ftext[s->nf];                                                            \
            s->nf++;                                                                                      \
        }                                                                                                 \
    } while (0)
    /* TRANSLATORS: kinds of a web server's files: the main config, a sites file, another config, a log */
    for (int i = 0; i < w->n_files; i++)
        FILE_ROW(i == 0 ? N_("main") : w->file[i].sites ? N_("sites") : N_("config"), w->file[i].path);
    FILE_ROW(N_("sites, off"), w->off_file);
    FILE_ROW(N_("log"), w->log);
    FILE_ROW(N_("log"), w->access_log);
#undef FILE_ROW
    sx_list_set_items(s->files, s->frows, s->nf, -1);
    for (int i = 0; i < s->nf; i++) {
        static const char *const ICONS[] = { "document-edit", "folder" };
        static const char *const TIPS[] = { N_("Open it (saving needs root)"), N_("Open its folder") };
        sx_list_row_actions(s->files, i, ICONS, TIPS, 2);
    }
}

static void open_url(const char *host, int port);

/* a file or a folder in your default program for it (text: your editor; a folder: your file manager) */
static void open_default(const char *mime, const char *path)
{
    char id[256] = "";
    sx_default_program(mime, id, sizeof id);
    const char *home = getenv("HOME");
    const char *dirs[] = { "%s/.local/share/applications/%s", "/usr/local/share/applications/%s%s",
                           "/usr/share/applications/%s%s" };
    SxProgram *p = NULL;
    for (int i = 0; i < 3 && *id && !p; i++) {
        char f[700];
        if (i == 0)
            snprintf(f, sizeof f, dirs[0], home ? home : "", id);
        else
            snprintf(f, sizeof f, dirs[i], "", id);
        p = sx_program_read(f);
    }
    if (p) {
        sx_program_run(p, path);
        sx_program_free(p);
        return;
    }
    char *argv[] = { "xdg-open", (char *) path, NULL };     /* no default set: the system's way */
    sys_spawn(argv);
}

static void open_folder_of(const char *path, int is_dir)
{
    char d[400];
    snprintf(d, sizeof d, "%s", path);
    if (!is_dir) {
        char *slash = strrchr(d, '/');
        if (slash && slash != d)
            *slash = 0;
    }
    open_default("inode/directory", d);
}

static Srv *srv_of(SxWidget *list)
{
    return list == P.ap.list || list == P.ap.files ? &P.ap : list == P.ng.list || list == P.ng.files ? &P.ng : NULL;
}

static void on_srv_action(SxWidget *w, int row, int act, void *d)
{
    (void) d;
    Srv *s = srv_of(w);
    if (!s)
        return;
    if (w == s->list) {
        if (row < 0 || row >= s->w.n_sites)
            return;
        WebSite *x = &s->w.site[row];
        if (act == 0 && !s->w.running)
            sys_status(_("It isn't running: Start first."));
        else if (act == 0)
            open_url(*x->name ? x->name : "localhost", x->port);
        else if (*x->root)
            open_folder_of(x->root, 1);
        else
            sys_status(_("This site has no folder set."));
    } else if (row >= 0 && row < s->nf) {
        if (act == 0)
            open_default("text/plain", s->fpath[row]);
        else
            open_folder_of(s->fpath[row], 0);
    }
}

static void fill(void)
{
    for (int i = 0; i < P.n_tabs; i++) {
        if (P.tab_of[i] == T_WWWDEV)
            dev_fill();
        else if (P.tab_of[i] == T_APACHE)
            srv_fill(&P.ap, "Apache");
        else
            srv_fill(&P.ng, "nginx");
    }
    sx_window_relayout(form_window(P.form));
}

static void reread(void)
{
    if (P.ap.w.present)
        srv_read(&P.ap, 0);
    if (P.ng.w.present)
        srv_read(&P.ng, 1);
    fill();
}

/* ---- jobs: wwwdev start|stop, or slynx-roothelper service … ---- */
static void after_job(SxApp *app, void *data)
{
    (void) app; (void) data;
    if (sys_form_is(P.form, P.token))
        reread();
}

static void job_done(SxApp *app, int code, const char *out, void *data)
{
    (void) data;
    J.pid = 0;
    char m[400];
    sys_root_said(code, out, _("Done"), _("Not done"), m, sizeof m);
    sys_status(m);
    sx_after(app, 300, after_job, NULL);    /* a moment to be up, or gone */
}

static void started(pid_t p, const char *msg)
{
    if (p < 0)
        return;
    J.pid = p;
    sys_status(msg);
    fill();
}

static void start_job(char *const argv[], const char *msg)
{
    if (!J.pid)
        started(sx_run_async(sys_app(), argv, NULL, NULL, SX_RUN_STDERR, job_done, NULL), msg);
}

static void service(Srv *s, const char *act)
{
    if (J.pid)
        return;
    const char *args[] = { "service", act, s->w.service, NULL };
    char m[200];
    snprintf(m, sizeof m, _("%s %s … (the administrator's password may be asked)"), act, s->w.service);
    started(sys_root(args, NULL, job_done, NULL), m);
}

static void in_terminal(char *const argv[])
{
    sys_spawn(argv);
}

static void open_url(const char *host, int port)
{
    char url[300];
    if (port == 80 || port == 0)
        snprintf(url, sizeof url, "http://%s/", host);
    else
        snprintf(url, sizeof url, "http://%s:%d/", host, port);
    char *argv[] = { "xdg-open", url, NULL };
    sys_spawn(argv);
}

static void on_button(SxWidget *w, void *d)
{
    (void) d;
    if (w == P.empty_btn) {
        if (*P.wwwdev_cmd) {
            char *argv[] = { "slynxterm", "-e", P.wwwdev_cmd, "init", NULL };
            in_terminal(argv);
        } else {
            char *argv[] = { "xdg-open", "https://github.com/overcatbe/wwwdev", NULL };
            sys_spawn(argv);
        }
        return;
    }
    /* wwwdev */
    const char *site = D.picked >= 0 && D.picked < D.n ? D.s[D.picked].name : NULL;
    if (w == D.all_start || w == D.all_stop) {
        char *argv[] = { D.wwwdev, w == D.all_start ? "start" : "stop", NULL };
        start_job(argv, w == D.all_start ? _("Starting …") : _("Stopping …"));
        return;
    }
    (void) site;

    /* Apache, nginx */
    Srv *s = NULL;
    SxWidget *const *b;
    Srv *both[] = { &P.ap, &P.ng };
    for (int i = 0; i < 2 && !s; i++) {
        SxWidget *mine[] = { both[i]->start, both[i]->stop, both[i]->reload, both[i]->restart, both[i]->boot_c,
                             both[i]->logs };
        b = mine;
        for (int k = 0; k < 6; k++)
            if (b[k] == w)
                s = both[i];
    }
    if (!s)
        return;
    if (w == s->start)
        service(s, "start");
    else if (w == s->stop)
        service(s, "stop");
    else if (w == s->reload)
        service(s, "reload");
    else if (w == s->restart)
        service(s, "restart");
    else if (w == s->boot_c)
        service(s, sx_check_get(w) ? "enable" : "disable");
    else if (w == s->logs) {
        char *argv[] = { "slynxterm", "-e", "tail", "-n", "200", "-f", s->w.log, NULL };
        in_terminal(argv);
    }
}

/* a site's ▶ / ■ or ↗ */
static void on_dev_action(SxWidget *w, int row, int act, void *d)
{
    (void) w; (void) d;
    if (row < 0 || row >= D.n)
        return;
    D.picked = row;
    Site *s = &D.s[row];
    act = act >= 0 && act < 4 ? D.act[row][act] : -1;
    if (act == D_SYNC || act == D_LOGS) {
        char *argv[] = { "slynxterm", "-e", D.wwwdev, act == D_SYNC ? "sync" : "logs", s->name, NULL };
        in_terminal(argv);
    } else if (act == D_OPEN) {
        if (s->up)
            open_url("localhost", s->port);
        else
            sys_status(_("It isn't running: start it first."));
    } else if (J.pid) {
        sys_status(_("wwwdev is still busy: a moment."));
    } else {
        char *argv[] = { D.wwwdev, s->up ? "stop" : "start", s->name, NULL };
        start_job(argv, s->up ? _("Stopping …") : _("Starting …"));
    }
    fill();
}

static void on_pick(SxWidget *w, void *d)
{
    (void) d;
    if (w == D.list)
        D.picked = sx_list_get(w);
    else if (w == P.ap.list)
        P.ap.picked = sx_list_get(w);
    else if (w == P.ng.list)
        P.ng.picked = sx_list_get(w);
    fill();
}

static void on_tab(SxWidget *w, void *d)
{
    (void) d;
    P.tab = sx_tabs_get(w);
    form_show_tab(P.form, P.tab_of[P.tab]);
    fill();
}

static void load(SysForm *f)
{
    (void) f;
    form_show_group(P.form, G_NONE, P.n_tabs == 0);
    if (P.n_tabs)
        form_show_tab(P.form, P.tab_of[P.tab]);
    fill();
}

/* ---- building ---- */
/* Apache's or nginx's tab: what it does across the top; its sites left; what is
 * installed and its files right, each to open */
static void build_srv(SysForm *f, SxWindow *win, Srv *s, int tab, int g_picked, int g_off)
{
    s->picked = -1;
    s->g_picked = g_picked;
    s->g_off = g_off;
    form_tab(f, tab);
    form_column(f, FORM_TOP);
    s->head = sx_para_new(win, "", SX_LABEL_HEADING);
    form_wide(f, s->head);
    s->start = sx_button_new(win, _("Start"), SX_BUTTON_NORMAL);
    s->stop = sx_button_new(win, _("Stop"), SX_BUTTON_NORMAL);
    s->reload = sx_button_new(win, _("Reload"), SX_BUTTON_NORMAL);
    s->restart = sx_button_new(win, _("Restart"), SX_BUTTON_NORMAL);
    s->logs = sx_button_new(win, _("Logs"), SX_BUTTON_NORMAL);
    SxWidget *row[] = { s->start, s->stop, s->reload, s->restart, s->logs };
    form_line_left(f, row, 5);

    form_column(f, 0);
    form_heading(f, N_("Sites"));
    form_group(f, g_off);
    s->off = sx_para_new(win, "", SX_LABEL_DIM);
    form_wide(f, s->off);
    form_group(f, 0);
    s->list = sx_list_new(win, NULL, 0, -1);
    sx_list_on_action(s->list, on_srv_action, NULL);
    form_fill(f, s->list, 160, 40);

    form_column(f, 1);
    form_heading(f, N_("Installed"));
    s->bin = sx_label_new(win, "", SX_LABEL_NORMAL);
    form_row(f, N_("Program"), s->bin);
    s->version = sx_label_new(win, "", SX_LABEL_NORMAL);
    form_row(f, N_("Version"), s->version);
    s->svc = sx_label_new(win, "", SX_LABEL_NORMAL);
    form_row(f, N_("Service"), s->svc);
    s->boot_c = sx_check_new(win, _("On at boot"), 0);
    form_row(f, NULL, s->boot_c);
    form_heading(f, N_("Files"));
    s->files = sx_list_new(win, NULL, 0, -1);
    sx_list_on_action(s->files, on_srv_action, NULL);
    form_fill(f, s->files, 160, 40);
    form_column(f, 0);

    SxWidget *all[] = { s->start, s->stop, s->reload, s->restart, s->logs, s->boot_c };
    for (int i = 0; i < 6; i++)
        sx_widget_on_change(all[i], on_button, NULL);
    sx_widget_on_change(s->list, on_pick, NULL);
}

static void build(SysForm *f)
{
    SxWindow *win = form_window(f);
    int keep_tab = P.tab;
    memset(&P, 0, sizeof P);
    memset(&D, 0, sizeof D);
    P.form = f;
    P.token = form_token(f);
    D.picked = -1;
    const char *h = getenv("HOME");
    snprintf(D.wwwdev, sizeof D.wwwdev, "%s/bin/wwwdev", h ? h : "");
    snprintf(D.conf, sizeof D.conf, "%s/Projects/www/sites.conf", h ? h : "");
    /* what's here */
    static const char *names[3];
    if (web_wwwdev()) {
        names[P.n_tabs] = "wwwdev";
        P.tab_of[P.n_tabs++] = T_WWWDEV;
    }
    srv_read(&P.ap, 0);
    if (P.ap.w.present) {
        names[P.n_tabs] = "Apache";
        P.tab_of[P.n_tabs++] = T_APACHE;
    }
    srv_read(&P.ng, 1);
    if (P.ng.w.present) {
        names[P.n_tabs] = "nginx";
        P.tab_of[P.n_tabs++] = T_NGINX;
    }
    P.tab = keep_tab < P.n_tabs ? keep_tab : 0;
    form_full_width(f);
    if (P.n_tabs) {
        P.tab = sys_page_tab_index(names, P.n_tabs, P.tab);    /* a link to one of them (the docs) */
        P.tabs = sx_tabs_new(win, names, P.n_tabs, P.tab);
        sx_widget_on_change(P.tabs, on_tab, NULL);
        form_header(f, P.tabs);
    }
    form_group(f, G_NONE);
    form_heading(f, N_("such empty"));
    form_text(f, N_("What serves web pages on this machine: Apache, nginx, or wwwdev, which runs local copies of "
                 "your PHP sites without root and keeps them in step with the live server."));
    /* wwwdev: in your PATH, or in ~/bin */
    const char *path = getenv("PATH");
    char dirs[4096];
    snprintf(dirs, sizeof dirs, "%s:%s/bin", path ? path : "", h ? h : "");
    for (char *dd = strtok(dirs, ":"); dd && !*P.wwwdev_cmd; dd = strtok(NULL, ":")) {
        char c[700];
        snprintf(c, sizeof c, "%.600s/wwwdev", dd);
        if (access(c, X_OK) == 0)
            snprintf(P.wwwdev_cmd, sizeof P.wwwdev_cmd, "%.599s", c);
    }
    P.empty_btn = sx_button_new(win, *P.wwwdev_cmd ? _("Create new") : _("Get wwwdev"), SX_BUTTON_ACCENT);
    sx_widget_on_change(P.empty_btn, on_button, NULL);
    form_row(f, NULL, P.empty_btn);
    form_group(f, 0);
    /* wwwdev */
    form_tab(f, T_WWWDEV);
    D.head = sx_label_new(win, "", SX_LABEL_HEADING);
    D.all_start = sx_button_new(win, _("Start all"), SX_BUTTON_NORMAL);
    D.all_stop = sx_button_new(win, _("Stop all"), SX_BUTTON_NORMAL);
    SxWidget *top[] = { D.all_start, D.all_stop };
    form_item(f, D.head, top, 2);
    D.list = sx_list_new(win, NULL, 0, -1);
    sx_widget_on_change(D.list, on_pick, NULL);
    sx_list_on_action(D.list, on_dev_action, NULL);
    form_fill(f, D.list, 200, 20);
    sx_widget_on_change(D.all_start, on_button, NULL);
    sx_widget_on_change(D.all_stop, on_button, NULL);
    /* Apache, nginx */
    build_srv(f, win, &P.ap, T_APACHE, G_AP_PICKED, G_AP_OFF);
    build_srv(f, win, &P.ng, T_NGINX, G_NG_PICKED, G_NG_OFF);
    form_tab(f, 0);
}

const SysPage page_web = {
    .area = N_("Server"), .name = N_("Web"), .id = "server/web",
    .words = "web sites local wwwdev php mariadb localhost apache httpd nginx vhost server",
    .about = "What serves web pages here: your wwwdev sites, Apache, nginx.",

    .build = build, .load = load,
    .own_tabs = 1,
    .wide = 1,                          /* the whole width, not Server's 2/3 */
};
