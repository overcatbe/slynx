/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* System → Task manager: what is running, to find and end it calmly (Ctrl+Shift+Escape opens it).
 *
 *   Find        a name, a command or a PID: only what matches
 *   Everyone's  your own processes, or everyone's (the system's and other users' too, kernel
 *               threads left out)
 *   the list    name, PID, whose, CPU, memory, started. Rows stay where they are: only the numbers
 *               change (every two seconds); new ones come at the end, ended ones go. A click on a
 *               column's name sorts by it, once; the selection stays on its process, not its row.
 *               On each row (the slynxsys rule: what you do with a row is on the row):
 *               ■ End asks it to stop (TERM: it may save first), ⊘ Kill stops it at once (KILL,
 *               asks first), × End all of this program (every process of yours with its name:
 *               what a game under Wine leaves behind)
 *   below it    the picked one: its whole command, its folder, its parent, since when
 *
 * Another user's or the system's process: through slynx-roothelper (proc-end), with root's
 * password, as on the Monitor. Read only while this tab is on screen (form_after). */
#define _GNU_SOURCE                     /* strcasestr */
#include "../sys.h"
#include "sysinfo.h"
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/types.h>
#include <time.h>
#include <unistd.h>

#define EVERY_MS 2000
#define TIDY_EVERY 10                   /* ticks: ended rows go every 20 s (and on a sort, a find, a switch) */
#define MAX_PROCS 4096

enum { COL_NAME, COL_PID, COL_USER, COL_CPU, COL_MEM, COL_START, N_COLS };

typedef struct {
    HwProc p;
    unsigned long long start;           /* clock ticks after boot (/proc/PID/stat field 22) */
    int seen;                           /* in the last reading */
    int ended;                          /* gone, its row kept (greyed) until the next tidy: nothing moves */
} Row;

static struct {
    SysForm *form;
    SxWidget *find, *all, *list, *details;
    Row *rows;                          /* MAX_PROCS, in the order they're shown (stable) */
    int n;
    HwProc *read;                       /* MAX_PROCS: the last reading */
    int shown[MAX_PROCS];               /* the list's rows: indexes into rows */
    int n_shown;
    char (*text)[220];
    const char **ptr;
    int sel_pid;                        /* the picked process (it, not its row) */
    unsigned long long sel_start;
    int ticks;                          /* since the last tidy */
} P;

/* when it started (/proc/PID/stat, field 22, clock ticks since boot); 0 when it's gone. A PID is
 * used again once its process ends: with this, ending "it" never hits a newcomer */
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
    char *s = strrchr(buf, ')');        /* the name may hold spaces and ')': after its last ')' */
    if (!s)
        return 0;
    s++;
    for (int field = 3; field < 22 && s; field++)
        s = strchr(s + 1, ' ');
    return s ? strtoull(s + 1, NULL, 10) : 0;
}

static int proc_ppid(int pid)
{
    char p[64], buf[1024];
    snprintf(p, sizeof p, "/proc/%d/stat", pid);
    FILE *f = fopen(p, "r");
    if (!f)
        return 0;
    size_t k = fread(buf, 1, sizeof buf - 1, f);
    fclose(f);
    buf[k] = 0;
    char *s = strrchr(buf, ')');
    int ppid = 0;
    if (s)
        sscanf(s + 1, " %*c %d", &ppid);
    return ppid;
}

/* its whole command line, spaces between the words */
static void proc_cmd(int pid, char *out, size_t n)
{
    char p[64];
    snprintf(p, sizeof p, "/proc/%d/cmdline", pid);
    *out = 0;
    FILE *f = fopen(p, "r");
    if (!f)
        return;
    size_t k = fread(out, 1, n - 1, f);
    fclose(f);
    out[k] = 0;
    for (size_t i = 0; i + 1 < k; i++)
        if (!out[i])
            out[i] = ' ';
}

static void human(long long b, char *out, size_t n)
{
    if (b >= 1LL << 30)
        snprintf(out, n, "%.1f GB", (double) b / (1 << 30));
    else if (b >= 1 << 20)
        snprintf(out, n, "%.0f MB", (double) b / (1 << 20));
    else if (b >= 1 << 10)
        snprintf(out, n, "%.0f KB", (double) b / (1 << 10));
    else
        snprintf(out, n, "%lld B", b);
}

/* started: the clock time today, else the date */
static void when_started(unsigned long long ticks, char *out, size_t n)
{
    *out = 0;
    double up = 0;
    FILE *f = fopen("/proc/uptime", "r");
    if (!f)
        return;
    if (fscanf(f, "%lf", &up) != 1)
        up = 0;
    fclose(f);
    long hz = sysconf(_SC_CLK_TCK);
    if (!up || hz <= 0)
        return;
    time_t now = time(NULL), t = now - (time_t) up + (time_t) (ticks / (unsigned long long) hz);
    struct tm a, b;
    localtime_r(&t, &a);
    localtime_r(&now, &b);
    strftime(out, n, a.tm_yday == b.tm_yday && a.tm_year == b.tm_year ? "%H:%M" : "%b %d %H:%M", &a);
}

/* ---- the rows: as they were, the numbers new ---- */
static int wanted(const HwProc *p)
{
    if (!sx_check_get(P.all) && p->uid != (int) getuid())
        return 0;
    if (p->rss == 0 && p->uid == 0)
        return 0;                       /* a kernel thread: not what you look for */
    return 1;
}

/* tidy: ended rows go (else they stay, marked ended); new ones always come at the end */
static int read_now(int tidy)
{
    int nr = hw_procs(P.read, MAX_PROCS);
    for (int i = 0; i < P.n; i++)
        P.rows[i].seen = 0;
    for (int k = 0; k < nr; k++) {
        HwProc *p = &P.read[k];
        int i = 0;
        while (i < P.n && P.rows[i].p.pid != p->pid)
            i++;
        unsigned long long st = 0;
        if (i < P.n) {                  /* known: the same one, or a newcomer with its PID */
            st = proc_start(p->pid);
            if (st && st != P.rows[i].start) {      /* a newcomer with an ended one's PID: the old row ends,
                                                     * the new one comes at the end */
                P.rows[i].ended = 1;
                P.rows[i].p.pid = -P.rows[i].p.pid;     /* never matched again */
                i = P.n;
            }
        }
        if (i == P.n) {                 /* new: at the end, nothing above it moves */
            if (P.n >= MAX_PROCS)
                continue;
            P.rows[P.n].start = st ? st : proc_start(p->pid);
            P.rows[P.n].ended = 0;
            P.n++;
        }
        P.rows[i].p = *p;
        P.rows[i].seen = 1;
    }
    for (int i = 0; i < P.n; i++)
        if (!P.rows[i].seen)
            P.rows[i].ended = 1;
    if (!tidy)
        return 0;
    /* the tidy: ended rows go; those above the first row shown are counted, so the list can be
     * scrolled up by as many and what's on screen stays where it is */
    int top = P.list ? sx_list_top(P.list) : 0, above = 0, k = 0;
    for (int j = 0; j < P.n_shown && j < top; j++)     /* the rows as shown until now */
        above += P.rows[P.shown[j]].ended;
    for (int i = 0; i < P.n; i++)
        if (!P.rows[i].ended)
            P.rows[k++] = P.rows[i];
    P.n = k;
    P.n_shown = 0;                      /* the indexes into rows are old now: show_rows makes them anew */
    return above;
}

static int matches(const Row *r, const char *q)
{
    if (!*q)
        return 1;
    char pid[16];
    snprintf(pid, sizeof pid, "%d", r->p.pid);
    if (strcasestr(r->p.name, q) || !strcmp(pid, q))
        return 1;
    char cmd[1024];
    proc_cmd(r->p.pid, cmd, sizeof cmd);
    return strcasestr(cmd, q) != NULL;
}

static void show_details(void);

static void show_rows(void)
{
    const char *q = sx_entry_get(P.find);
    int sel = -1;
    P.n_shown = 0;
    for (int i = 0; i < P.n; i++) {
        Row *r = &P.rows[i];
        if (r->ended) {                 /* gone: its row stays as it was until the tidy */
            if (!*q || strcasestr(r->p.name, q)) {
                snprintf(P.text[P.n_shown], sizeof P.text[0], "%.40s\t%s", r->p.name, _("(ended)"));
                P.ptr[P.n_shown] = P.text[P.n_shown];
                P.shown[P.n_shown++] = i;
            }
            continue;
        }
        if (!wanted(&r->p) || !matches(r, q))
            continue;
        char mem[32], when[32];
        if (r->p.rss)
            human(r->p.rss, mem, sizeof mem);
        else
            snprintf(mem, sizeof mem, "–");
        when_started(r->start, when, sizeof when);
        if (sx_check_get(P.all))        /* everyone's: whose it is too */
            snprintf(P.text[P.n_shown], sizeof P.text[0], "%.40s\t%d\t%s\t%.1f %%\t%s\t%s", r->p.name, r->p.pid,
                     r->p.user, r->p.cpu, mem, when);
        else                            /* only yours: "whose" would say you on every row */
            snprintf(P.text[P.n_shown], sizeof P.text[0], "%.40s\t%d\t%.1f %%\t%s\t%s", r->p.name, r->p.pid,
                     r->p.cpu, mem, when);
        P.ptr[P.n_shown] = P.text[P.n_shown];
        if (r->p.pid == P.sel_pid && r->start == P.sel_start)
            sel = P.n_shown;
        P.shown[P.n_shown++] = i;
    }
    sx_list_set_items(P.list, P.ptr, P.n_shown, sel);
    static const char *const ICONS[3] = { "media-playback-stop", "action-unavailable", "window-close" };
    static const char *const TIPS[3] = { N_("End: asks it to stop (it may save first)"), N_("Kill: stops it at once"),
                                         N_("End all of this program (every process of yours with its name)") };
    const char *tips[3] = { _(TIPS[0]), _(TIPS[1]), _(TIPS[2]) };
    for (int k = 0; k < P.n_shown; k++)
        if (!P.rows[P.shown[k]].ended)  /* an ended one: nothing to do with it */
            sx_list_row_actions(P.list, k, ICONS, tips, 3);
    if (sel < 0 && P.sel_pid)           /* it ended (or is filtered out): nothing picked */
        P.sel_pid = 0, P.sel_start = 0;
    show_details();
}

static void show_details(void)
{
    if (!P.sel_pid) {
        /* five lines, as a picked one's: the list above doesn't jump when one is picked */
        sx_para_set(P.details, _("Pick a process to see its command, its folder and where it came from.\n\n\n\n"));
        sx_window_relayout(form_window(P.form));
        return;
    }
    const Row *r = NULL;
    for (int i = 0; i < P.n && !r; i++)
        if (P.rows[i].p.pid == P.sel_pid && P.rows[i].start == P.sel_start)
            r = &P.rows[i];
    if (!r)
        return;
    if (r->ended) {
        char t[200];
        snprintf(t, sizeof t, _("%s (%d) has ended.\n\n\n\n"), r->p.name, r->p.pid < 0 ? -r->p.pid : r->p.pid);
        sx_para_set(P.details, t);
        return;
    }
    char cmd[1024], dir[1024] = "", link[64], when[32], parent[160] = "";
    proc_cmd(r->p.pid, cmd, sizeof cmd);
    snprintf(link, sizeof link, "/proc/%d/cwd", r->p.pid);
    ssize_t k = readlink(link, dir, sizeof dir - 1);
    dir[k > 0 ? k : 0] = 0;
    int pp = proc_ppid(r->p.pid);
    for (int i = 0; i < P.n && pp > 0; i++)
        if (P.rows[i].p.pid == pp)
            snprintf(parent, sizeof parent, "%s (%d)", P.rows[i].p.name, pp);
    if (!*parent && pp > 0)
        snprintf(parent, sizeof parent, "%d", pp);
    when_started(r->start, when, sizeof when);
    char t[3000];
    snprintf(t, sizeof t, _("%s (%d)\nCommand: %s\nFolder: %s\nStarted by: %s\nSince: %s"), r->p.name, r->p.pid,
             *cmd ? cmd : "–", *dir ? dir : _("(not yours to see)"), *parent ? parent : "–", *when ? when : "–");
    sx_para_set(P.details, t);
    sx_window_relayout(form_window(P.form));      /* more lines than before: what's below moves down */
}

static void tick(SysForm *f)
{
    int tidy = ++P.ticks >= TIDY_EVERY;
    if (tidy)
        P.ticks = 0;
    int above = read_now(tidy);
    show_rows();
    if (above)                          /* rows gone above the screen's first: scrolled up as many */
        sx_list_set_top(P.list, sx_list_top(P.list) - above);
    form_after(f, EVERY_MS, tick);
}

/* ---- sorting: once, on a click on a column's name ---- */
static int SORT_COL, SORT_DESC;

static int cmp_rows(const void *a, const void *b)
{
    const Row *x = a, *y = b;
    int c = 0;
    switch (SORT_COL) {
    case COL_NAME: c = strcasecmp(x->p.name, y->p.name); break;
    case COL_PID: c = (x->p.pid > y->p.pid) - (x->p.pid < y->p.pid); break;
    case COL_USER: c = strcasecmp(x->p.user, y->p.user); break;
    case COL_CPU: c = (x->p.cpu > y->p.cpu) - (x->p.cpu < y->p.cpu); break;
    case COL_MEM: c = (x->p.rss > y->p.rss) - (x->p.rss < y->p.rss); break;
    case COL_START: c = (x->start > y->start) - (x->start < y->start); break;
    }
    return SORT_DESC ? -c : c;
}

/* a sort, a find, a switch: your own doing, the ended rows go at once */
static void drop_ended(void)
{
    int k = 0;
    for (int i = 0; i < P.n; i++)
        if (!P.rows[i].ended)
            P.rows[k++] = P.rows[i];
    P.n = k;
    P.n_shown = 0;
    P.ticks = 0;
}

static void on_sort(SxWidget *w, int col, int desc, void *data)
{
    (void) data;
    drop_ended();
    if (w && !sx_check_get(P.all) && col >= COL_USER)  /* no Whose column: the ones after it move up */
        col++;
    SORT_COL = col;
    SORT_DESC = desc;
    qsort(P.rows, (size_t) P.n, sizeof P.rows[0], cmp_rows);
    show_rows();
}

static void set_headers(void)
{
    static const char *const HEAD[N_COLS] = { N_("Name"), N_("PID"), N_("Whose"), N_("CPU"), N_("Memory"), N_("Started") };
    const char *head[N_COLS];
    int n = 0, all = sx_check_get(P.all);
    for (int i = 0; i < N_COLS; i++)
        if (i != COL_USER || all)
            head[n++] = _(HEAD[i]);
    sx_list_headers(P.list, head, n);
}

static void on_find(SxWidget *w, void *data)
{
    (void) data;
    if (w == P.all)
        set_headers();
    drop_ended();
    show_rows();
}

static void on_pick(SxWidget *w, void *data)
{
    (void) data;
    int k = sx_list_get(w);
    if (k < 0 || k >= P.n_shown)
        return;
    P.sel_pid = P.rows[P.shown[k]].p.pid;
    P.sel_start = P.rows[P.shown[k]].start;
    show_details();
}

/* ---- ending ---- */
static void root_done(SxApp *app, int code, const char *out, void *data)
{
    (void) app;
    char msg[400];
    sys_root_said(code, out ? out : "", (const char *) data, _("Couldn't end it"), msg, sizeof msg);
    sys_status(msg);
}

static void end_one(const Row *r, int sig)
{
    char msg[300];
    if (r->p.pid <= 1)
        return;
    if (!r->start || proc_start(r->p.pid) != r->start) {
        snprintf(msg, sizeof msg, _("Couldn't end “%s”: it may have ended already."), r->p.name);
        sys_status(msg);
        return;
    }
    if (r->p.uid == (int) getuid()) {   /* yours: directly */
        if (kill(r->p.pid, sig) == 0)
            snprintf(msg, sizeof msg, "%s “%s” (%d).", sig == SIGKILL ? _("Killed") : _("Asked to end"), r->p.name,
                     r->p.pid);
        else
            snprintf(msg, sizeof msg, _("Couldn't end “%s”: it may have ended already."), r->p.name);
        sys_status(msg);
        return;
    }
    char pid[16], start[24];            /* another user's, or the system's: root */
    snprintf(pid, sizeof pid, "%d", r->p.pid);
    snprintf(start, sizeof start, "%llu", r->start);   /* checked again as root, after the password */
    const char *args[] = { "proc-end", pid, sig == SIGKILL ? "KILL" : "TERM", start, NULL };
    sys_root(args, NULL, root_done, sig == SIGKILL ? _("Killed") : _("Asked to end"));
    sys_status(_("Root password needed …"));
}

static Row *picked(void)
{
    for (int i = 0; i < P.n; i++)
        if (P.rows[i].p.pid == P.sel_pid && P.rows[i].start == P.sel_start)
            return &P.rows[i];
    return NULL;
}

static void kill_answer(int button, void *data)
{
    (void) data;
    Row *r = picked();
    if (button == 1 && r)
        end_one(r, SIGKILL);
}

/* every process of yours with its name; another user's or the system's are left (one by one, each
 * asks for root's password) */
static void end_all_answer(int button, void *data)
{
    (void) data;
    Row *r = picked();
    if (button != 1 || !r)
        return;
    char name[64];
    snprintf(name, sizeof name, "%s", r->p.name);
    int ended = 0, others = 0;
    for (int i = 0; i < P.n; i++) {
        Row *x = &P.rows[i];
        if (strcmp(x->p.name, name) || x->p.pid <= 1)
            continue;
        if (x->p.uid != (int) getuid()) {
            others++;
            continue;
        }
        if (x->start && proc_start(x->p.pid) == x->start && kill(x->p.pid, SIGTERM) == 0)
            ended++;
    }
    char msg[300];
    if (others)
        snprintf(msg, sizeof msg, _("Asked %d of “%s” to end; %d more aren't yours (End each, with root's password)."),
                 ended, name, others);
    else
        snprintf(msg, sizeof msg, ngettext("Asked %d of “%s” to end.", "Asked all %d of “%s” to end.", (unsigned long) ended),
                 ended, name);
    sys_status(msg);
}

/* a row's icon: 0 End, 1 Kill (asks first), 2 End all of this program (asks first) */
static void on_action(SxWidget *w, int row, int action, void *data)
{
    (void) data;
    if (row < 0 || row >= P.n_shown)
        return;
    sx_list_set(w, row);
    on_pick(w, NULL);
    Row *r = picked();
    if (!r || r->p.pid <= 1 || r->ended)    /* an ended one has no icons; a click that came anyway: nothing */
        return;
    char text[400];
    if (action == 0) {
        end_one(r, SIGTERM);
        return;
    }
    if (action == 1) {
        snprintf(text, sizeof text, _("“%s” (%d) stops at once, without saving anything. End asks it to stop instead."),
                 r->p.name, r->p.pid);
        const char *const B[] = { _("Cancel"), _("Kill") };
        sx_ask(sys_app(), w->win, _("Kill it?"), text, B, 2, kill_answer, NULL);
        return;
    }
    int n = 0;
    for (int i = 0; i < P.n; i++)
        n += !strcmp(P.rows[i].p.name, r->p.name) && P.rows[i].p.uid == (int) getuid();
    snprintf(text, sizeof text, ngettext("%d process of yours is called “%s”: it is asked to stop (it may save first).",
                                         "%d processes of yours are called “%s”: each is asked to stop (they may save first).",
                                         (unsigned long) n), n, r->p.name);
    const char *const B[] = { _("Cancel"), _("End all") };
    sx_ask(sys_app(), w->win, _("End all of this program?"), text, B, 2, end_all_answer, NULL);
}

/* ---- the page ---- */
static void load(SysForm *f)
{
    read_now(1);
    on_sort(NULL, COL_NAME, 0, NULL);   /* the first look: by name (the CPU only counts from now) */
    form_after(f, EVERY_MS, tick);
}

static void free_all(void)
{
    free(P.rows);
    free(P.read);
    free(P.text);
    free(P.ptr);
}

static void build(SysForm *f)
{
    SxWindow *win = form_window(f);
    free_all();
    memset(&P, 0, sizeof P);
    P.form = f;
    P.rows = calloc(MAX_PROCS, sizeof *P.rows);
    P.read = calloc(MAX_PROCS, sizeof *P.read);
    P.text = calloc(MAX_PROCS, sizeof *P.text);
    P.ptr = calloc(MAX_PROCS, sizeof *P.ptr);
    P.find = sx_entry_new(win, "", _("Find: a name, a command or a PID"));
    sx_widget_on_change(P.find, on_find, NULL);
    P.all = sx_check_new(win, _("Everyone's (the system's and other users' too)"), 0);
    sx_widget_on_change(P.all, on_find, NULL);
    SxWidget *top[] = { P.find, P.all };
    form_line_left(f, top, 2);
    P.list = sx_list_new(win, NULL, 0, -1);
    set_headers();
    sx_list_on_sort(P.list, on_sort, NULL);
    sx_list_keep_place(P.list, 1);      /* refreshed every 2 s: it never scrolls by itself */
    sx_widget_on_change(P.list, on_pick, NULL);
    sx_list_on_action(P.list, on_action, NULL);
    form_fill_down(f, P.list, 240);    /* down to the window's bottom, however few rows (the details and
                                         * the words below it keep their room) */
    P.details = sx_para_new(win, "", SX_LABEL_DIM);
    form_wide(f, P.details);
    form_text(f, N_("Rows stay where they are; a click on a column's name sorts by it. CPU is of one core (a busy "
                 "program can pass 100 %). On each row: ■ asks it to stop, so it can save first; ⊘ stops it at "
                 "once; × ends all of yours with its name. Another user's or the system's needs root's password. "
                 "Ctrl+Shift+Escape opens this page from anywhere."));
}

const SysPage page_tasks = {
    .area = N_("System"), .name = N_("Task manager"), .id = "system/tasks",
    .words = "task manager tasks processes process kill end stop frozen hanging program ps top htop pid",
    .about = "What is running: find it and end it.",
    .build = build, .load = load,
};
