/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* System → Monitor: how the machine is doing right now, and what is running (our own
 * system monitor, in slynxsys, slynxcontrol links here).
 *
 *   the last minute   small graphs: the CPU, memory, the network (in and out), the hottest
 *                     temperature, and each graphics card that says how busy it is (AMD, NVIDIA;
 *                     Intel's doesn't), a point a second
 *   the processes     the busiest first (or by memory, or by name): name, whose, CPU, memory, PID.
 *                     Each row's icons (the slynxsys rule: what you DO with a row is on the row):
 *                     ■ End asks it to stop (TERM: it may save first), ⊘ Kill stops it at once
 *                     (KILL, asks you first). Your own processes directly; another user's or the system's
 *                     through slynx-roothelper (proc-end), with the administrator's password.
 *
 * Everything from lib/sysinfo.c (the same code slynxcontrol's meters use), read every second, only
 * while this tab is on screen (form_after: the timer ends with the page). Nothing in the background. */
#include "../sys.h"
#include "sysinfo.h"
#include "gpu.h"
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/types.h>
#include <unistd.h>

#define EVERY_MS 1000
#define HIST 60                         /* a minute, a point a second */
#define ROWS 40
#define GPUS_SHOWN 2                    /* a graph each, up to two cards */                         /* processes shown */
#define MAX_PROCS 4096

enum { BY_CPU, BY_MEM, BY_NAME };

static struct {
    SysForm *form;
    SxWidget *head, *graphs, *list, *sort[3];
    double cpu[HIST], mem[HIST], rx[HIST], tx[HIST], temp[HIST];
    double gpu[GPUS_SHOWN][HIST];
    Gpu cards[GPU_MAX];
    int n_cards;                        /* the ones with a load figure, up to GPUS_SHOWN */
    int n_hist;                         /* how many points so far (up to HIST) */
    HwLive live;
    HwProc *procs;                      /* MAX_PROCS, the last reading */
    int n_procs, sort_by;
    int shown_pid[ROWS], n_shown;
    char rows[ROWS][256];
    const char *row_ptr[ROWS];
    int sel_pid;                        /* the one chosen, kept across readings */
    char sel_name[64];
    int sel_uid;
    unsigned long long sel_start;       /* when it started: the same process, not one with its number later */
} P;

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


static void push(double *h, double v)
{
    if (P.n_hist < HIST)
        h[P.n_hist] = v;
    else {
        memmove(h, h + 1, sizeof h[0] * (HIST - 1));
        h[HIST - 1] = v;
    }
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

/* ---- the graphs: four panels, a line each (the network: in, and out dimmed) ---- */
static void panel(SxCanvas *c, SxApp *a, int x, int y, int w, int h, const char *title, const char *now,
                  const double *v1, const double *v2, double top)
{
    SxTheme *t = &a->theme;
    int pad = sx_px(a, 8), lh = sx_font_height(a->font_small);
    sx_rrect_border(c, &t->surface, &t->border, x, y, w, h, sx_px(a, t->radius), 1);
    sx_text(c, a->font_small, &t->dim, x + pad, y + pad, title);
    int nw = sx_text_width(a, a->font, now);
    sx_text(c, a->font, &t->fg, x + w - pad - nw, y + pad - sx_px(a, 2), now);
    int gx = x + pad, gy = y + pad + lh + sx_px(a, 6), gw = w - 2 * pad, gh = h - (gy - y) - pad;
    if (gh < 4 || top <= 0)
        return;
    sx_fill(c, &t->border, gx, gy + gh, gw, 1);         /* the floor */
    const double *vs[2] = { v1, v2 };
    for (int s = 0; s < 2; s++) {
        if (!vs[s] || P.n_hist < 2)
            continue;
        const double *v = vs[s];
        double step = (double) gw / (HIST - 1);
        int start = HIST - P.n_hist;                    /* the line comes in from the right */
        for (int i = 1; i < P.n_hist; i++) {
            double a0 = v[i - 1] / top, a1 = v[i] / top;
            if (a0 > 1) a0 = 1;
            if (a1 > 1) a1 = 1;
            sx_line(c, s ? &t->dim : &t->accent, gx + (start + i - 1) * step, gy + gh - a0 * gh,
                    gx + (start + i) * step, gy + gh - a1 * gh, sx_px(a, 2));
        }
    }
}

static void graphs_paint(SxWidget *w, SxCanvas *c)
{
    SxApp *a = w->win->app;
    int n = 4 + P.n_cards, gap = sx_px(a, 12), cols = w->w > sx_px(a, 900) ? (n > 4 ? 3 : 4) : 2;
    int rows = (n + cols - 1) / cols;
    int pw = (w->w - (cols - 1) * gap) / cols, ph = (w->h - (rows - 1) * gap) / rows;
    char now[128], b1[32], b2[32];
    HwLive *l = &P.live;
    double nmax = 1024;
    for (int i = 0; i < P.n_hist; i++) {
        if (P.rx[i] > nmax) nmax = P.rx[i];
        if (P.tx[i] > nmax) nmax = P.tx[i];
    }
    for (int k = 0; k < n; k++) {
        int x = w->x + (k % cols) * (pw + gap), y = w->y + (k / cols) * (ph + gap);
        switch (k) {
        case 0:
            snprintf(now, sizeof now, l->cpu < 0 ? "…" : "%d %%", l->cpu);
            panel(c, a, x, y, pw, ph, "CPU", now, P.cpu, NULL, 100);
            break;
        case 1:
            human(l->mem_total - l->mem_avail, b1, sizeof b1);
            human(l->mem_total, b2, sizeof b2);
            snprintf(now, sizeof now, "%s of %s", b1, b2);
            panel(c, a, x, y, pw, ph, _("MEMORY"), now, P.mem, NULL, 100);
            break;
        case 2:
            human(l->net_rx < 0 ? 0 : l->net_rx, b1, sizeof b1);
            human(l->net_tx < 0 ? 0 : l->net_tx, b2, sizeof b2);
            snprintf(now, sizeof now, "↓ %s/s  ↑ %s/s", b1, b2);
            panel(c, a, x, y, pw, ph, _("NETWORK"), now, P.rx, P.tx, nmax);
            break;
        case 3:
            if (l->hottest < 0)
                snprintf(now, sizeof now, "%s", _("no sensor"));
            else
                snprintf(now, sizeof now, "%d °C", l->hottest);
            panel(c, a, x, y, pw, ph, l->hottest < 0 ? _("HOTTEST") : l->hottest_name, now, P.temp, NULL, 100);
            break;
        default: {                      /* a graphics card: its load, its memory in use (an APU's
                                         * own and what it borrows from the system, together) */
            Gpu *g = &P.cards[k - 4];
            human(g->vram_used + g->gtt_used, b1, sizeof b1);
            snprintf(now, sizeof now, "%d %%  ·  %s", g->busy, b1);
            panel(c, a, x, y, pw, ph, g->name, now, P.gpu[k - 4], NULL, 100);
            break;
        }
        }
    }
}

static void graphs_size(SxWidget *w, int *width, int *height)
{
    SxApp *a = w->win->app;
    int n = 4 + P.n_cards, rows = (n + 1) / 2;      /* narrow: two to a row */
    *width = sx_px(a, 600);
    *height = sx_px(a, rows * 150);
}

static const SxClass GRAPHS = { .name = "monitor-graphs", .paint = graphs_paint, .size = graphs_size };

/* ---- the processes ---- */
static int by_cpu(const void *a, const void *b)
{
    double x = ((const HwProc *) a)->cpu, y = ((const HwProc *) b)->cpu;
    return x < y ? 1 : x > y ? -1 : 0;
}

static int by_mem(const void *a, const void *b)
{
    long long x = ((const HwProc *) a)->rss, y = ((const HwProc *) b)->rss;
    return x < y ? 1 : x > y ? -1 : 0;
}

static int by_name(const void *a, const void *b)
{
    return strcasecmp(((const HwProc *) a)->name, ((const HwProc *) b)->name);
}

static void show_procs(void)
{
    qsort(P.procs, (size_t) P.n_procs, sizeof P.procs[0],
          P.sort_by == BY_MEM ? by_mem : P.sort_by == BY_NAME ? by_name : by_cpu);
    int sel = -1;
    P.n_shown = 0;
    for (int i = 0; i < P.n_procs && P.n_shown < ROWS; i++) {
        HwProc *p = &P.procs[i];
        if (p->rss == 0 && p->cpu < 0.05 && P.sort_by != BY_NAME)
            continue;                   /* kernel threads, idle: not what you look for */
        char mem[32], name[40];
        if (p->rss)
            human(p->rss, mem, sizeof mem);
        else
            snprintf(mem, sizeof mem, "–");      /* a kernel thread: no memory of its own */
        if (strlen(p->name) > 18)                /* a kernel worker's long name: the PID stays in view */
            snprintf(name, sizeof name, "%.17s…", p->name);
        else
            snprintf(name, sizeof name, "%.*s", (int) sizeof name - 1, p->name);   /* shown */
        snprintf(P.rows[P.n_shown], sizeof P.rows[0], "%s\t%s\t%.1f %%\t%s\t%d", name, p->user, p->cpu, mem, p->pid);
        P.row_ptr[P.n_shown] = P.rows[P.n_shown];
        if (p->pid == P.sel_pid)
            sel = P.n_shown;
        P.shown_pid[P.n_shown++] = p->pid;
    }
    sx_list_set_items(P.list, P.row_ptr, P.n_shown, sel);
    static const char *const ICONS[2] = { "media-playback-stop", "action-unavailable" };
    static const char *const TIPS[2] = { N_("End: asks it to stop (it may save first)"), N_("Kill: stops it at once") };
    for (int k = 0; k < P.n_shown; k++)
        sx_list_row_actions(P.list, k, ICONS, TIPS, 2);
}

/* ---- reading ---- */
static void read_now(void)
{
    hw_live(&P.live);
    HwLive *l = &P.live;
    double mem = l->mem_total ? 100.0 * (double) (l->mem_total - l->mem_avail) / (double) l->mem_total : 0;
    push(P.cpu, l->cpu < 0 ? 0 : l->cpu);
    push(P.mem, mem);
    push(P.rx, l->net_rx < 0 ? 0 : (double) l->net_rx);
    push(P.tx, l->net_tx < 0 ? 0 : (double) l->net_tx);
    push(P.temp, l->hottest < 0 ? 0 : l->hottest);
    Gpu all[GPU_MAX];
    int na = gpu_live(all, GPU_MAX);
    P.n_cards = 0;
    for (int i = 0; i < na && P.n_cards < GPUS_SHOWN; i++)
        if (all[i].busy >= 0)           /* Intel's says no load: no graph */
            P.cards[P.n_cards++] = all[i];
    for (int i = 0; i < P.n_cards; i++)
        push(P.gpu[i], P.cards[i].busy);
    if (P.n_hist < HIST)
        P.n_hist++;
    P.n_procs = hw_procs(P.procs, MAX_PROCS);
    char h[200], root[32];
    human(l->root_free, root, sizeof root);
    snprintf(h, sizeof h, _("%d processes   ·   %d threads   ·   %s free on /   ·   read every second while this tab is open"),
             P.n_procs, l->cores, root);
    sx_label_set(P.head, h);
    show_procs();
    sx_widget_redraw(P.graphs);
}

static void tick(SysForm *f)
{
    read_now();
    form_after(f, EVERY_MS, tick);
}

/* ---- choosing, ending ---- */
static void on_pick(SxWidget *w, void *data)
{
    (void) data;
    int i = sx_list_get(w);
    if (i < 0 || i >= P.n_shown)
        return;
    P.sel_pid = P.shown_pid[i];
    for (int k = 0; k < P.n_procs; k++)
        if (P.procs[k].pid == P.sel_pid) {
            snprintf(P.sel_name, sizeof P.sel_name, "%s", P.procs[k].name);
            P.sel_uid = P.procs[k].uid;
        }
    P.sel_start = proc_start(P.sel_pid);
}

static void on_sort(SxWidget *w, void *data)
{
    if (!sx_check_get(w))
        return;
    P.sort_by = (int) (long) data;
    show_procs();
}

static void root_done(SxApp *app, int code, const char *out, void *data)
{
    (void) app;
    char msg[400];
    sys_root_said(code, out ? out : "", (const char *) data, _("Couldn't end it"), msg, sizeof msg);
    sys_status(msg);
}

static void end_it(int sig)
{
    if (P.sel_pid <= 1)
        return;
    char msg[200];
    if (!P.sel_start || proc_start(P.sel_pid) != P.sel_start) {
        snprintf(msg, sizeof msg, _("Couldn't end “%s”: it may have ended already."), P.sel_name);
        sys_status(msg);
        return;
    }
    if (P.sel_uid == (int) getuid()) {              /* yours: directly */
        if (kill(P.sel_pid, sig) == 0)
            snprintf(msg, sizeof msg, "%s “%s” (%d).", sig == SIGKILL ? _("Killed") : _("Asked to end"), P.sel_name, P.sel_pid);
        else
            snprintf(msg, sizeof msg, _("Couldn't end “%s”: it may have ended already."), P.sel_name);
        sys_status(msg);
        return;
    }
    char pid[16], start[24];                        /* another user's, or the system's: the administrator */
    snprintf(pid, sizeof pid, "%d", P.sel_pid);
    snprintf(start, sizeof start, "%llu", P.sel_start);    /* checked again as root, after the password */
    const char *args[] = { "proc-end", pid, sig == SIGKILL ? "KILL" : "TERM", start, NULL };
    sys_root(args, NULL, root_done, sig == SIGKILL ? _("Killed") : _("Asked to end"));
    sys_status(_("Root password needed …"));
}


static void kill_answer(int button, void *data)
{
    (void) data;
    if (button == 1)
        end_it(SIGKILL);
}

/* a row's icon: 0 End, 1 Kill (asks first) */
static void on_action(SxWidget *w, int row, int action, void *data)
{
    (void) data;
    if (row < 0 || row >= P.n_shown)
        return;
    sx_list_set(w, row);
    on_pick(w, NULL);
    if (P.sel_pid <= 1)
        return;
    if (action == 0) {
        end_it(SIGTERM);
        return;
    }
    char text[300];
    snprintf(text, sizeof text, _("“%s” (%d) stops at once, without saving anything. End asks it to stop instead."),
             P.sel_name, P.sel_pid);
    const char *const B[] = { _("Cancel"), _("Kill") };
    sx_ask(sys_app(), w->win, _("Kill it?"), text, B, 2, kill_answer, NULL);
}

static void load(SysForm *f)
{
    read_now();
    form_after(f, EVERY_MS, tick);
}

static void free_procs(void)
{
    free(P.procs);
    P.procs = NULL;
}

static void go_tasks(SxWidget *w, void *d)
{
    (void) w;
    (void) d;
    sys_go("system/tasks");
}

static void build(SysForm *f)
{
    SxWindow *win = form_window(f);
    free_procs();
    memset(&P, 0, sizeof P);
    P.form = f;
    P.procs = calloc(MAX_PROCS, sizeof *P.procs);
    P.head = sx_label_new(win, "", SX_LABEL_DIM);
    form_wide(f, P.head);
    SxWidget *g = calloc(1, sizeof *g);
    g->cls = &GRAPHS;
    g->visible = 1;
    sx_window_add(win, g);
    P.graphs = g;
    {                                   /* as tall as its rows: the cards are counted once here */
        Gpu all[GPU_MAX];
        int na = gpu_live(all, GPU_MAX), nc = 0;
        for (int i = 0; i < na && nc < GPUS_SHOWN; i++)
            nc += all[i].busy >= 0;
        form_tall(f, P.graphs, ((4 + nc + 1) / 2) * 150);
    }
    static SxWidget *to_tasks;              /* the calm list, to find and end things: its own tab */
    to_tasks = sx_button_new(win, _("Task manager…"), SX_BUTTON_NORMAL);
    sx_widget_on_change(to_tasks, go_tasks, NULL);
    SxWidget *tt[] = { to_tasks };
    form_heading_with(f, N_("Processes"), tt, 1);
    static const char *const SORTS[] = { N_("Busiest"), N_("Most memory"), N_("By name") };
    for (int i = 0; i < 3; i++) {
        P.sort[i] = sx_radio_new(win, _(SORTS[i]), 77, i == 0);
        sx_widget_on_change(P.sort[i], on_sort, (void *) (long) i);
    }
    form_line_left(f, P.sort, 3);
    P.list = sx_list_new(win, NULL, 0, -1);
    sx_widget_on_change(P.list, on_pick, NULL);
    sx_list_on_action(P.list, on_action, NULL);
    sx_list_keep_place(P.list, 1);      /* refreshed every second: where you scrolled to stays */
    form_fill(f, P.list, 300, 0);
    form_text(f, N_("Name, whose, CPU (of one core; a busy program can pass 100 %), memory, PID. On each row: ■ asks "
                 "it to stop, so it can save first; ⊘ stops it at once. Another user's or the system's needs the "
                 "root password."));
}

const SysPage page_monitor = {
    .area = N_("System"), .name = N_("Monitor"), .id = "system/monitor",
    .words = "monitor system monitor task manager processes process kill end top htop cpu memory ram load "
             "network speed graph usage",
    .about = "How the machine is doing right now, and what is running.",

    .build = build, .load = load,
};
