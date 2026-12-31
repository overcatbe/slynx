/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* slynxtraffic: who talks to where. It shows what slynx-guardd (apps/guard) writes down: every new
 * outgoing connection, which program made it, to which name and address.
 *
 *   Live         the newest first: time, program, where to (the name when a DNS answer told us,
 *                else the address), port
 *   By program   every program with how often and to how many places; choose one: its places,
 *                how often, when last
 *   Never        the places nothing may connect to (/etc/slynx-guard/never); Allow again
 *
 * A place chosen in Live or By program: "Never <host>" or "Never *.<domain>" puts it on the list
 * (slynx-guardd --never through pkexec); from then on every new connection there is dropped and
 * shows here with ✕.
 *
 * Start and Stop are the guard's one switch, off until switched on: Start is on now and at every boot
 * (slynx-guardd --on), Stop is off now and at boot (--off), through pkexec (the administrator's
 * password, remembered a few minutes). slynxsys → Security → Traffic shows this window inside its tab
 * (slynxtraffic --into WINDOW). The window reads /run/slynx-guard.sock (root and the "users" group may): the last 2000
 * on connecting, then each new one. The guard goes on when the window closes; nothing is lost.
 * SLYNX_GUARD_SOCK: another socket (for trying it out). */
#define _GNU_SOURCE
#include "../roothelper/rclocal.h"
#include "slynx.h"
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#define MAX_EV 20000
#define SHOW 2000
#define MAX_PROG 512
#define MAX_DEST 1000

typedef struct {
    time_t t;
    int pid, uid, port, tcp, never;
    char prog[64];                  /* the program file's name ("chromium"), or its comm */
    char where[200];                /* the name, or the address */
    char ip[48];
} Ev;

static struct {
    SxApp *app;
    SxWindow *win;
    Ev *ev;
    int n_ev, first;                /* a ring: first is the oldest */
    int fd;
    char part[2048];
    size_t part_len;
    int refresh_id, retry_id;
    pid_t job;
    /* the lists' texts (the lists show these, so they stay) */
    char (*live)[300];
    const char *live_rows[SHOW];
    char progs[MAX_PROG][64];
    int prog_count[MAX_PROG], prog_places[MAX_PROG];
    char prog_text[MAX_PROG][160];
    const char *prog_rows[MAX_PROG];
    int n_prog, picked;
    char (*dest)[300];
    const char *dest_rows[MAX_DEST];
    char (*live_where)[200], (*dest_where)[200];
    char chosen[200];               /* the place picked in a list */
    char **never;                   /* the never list's places */
    int n_never;
    char never_one[260], never_dom[260], dom_pat[260];
    SxWidget *status, *start, *stop, *find, *tabs, *list_live, *list_prog, *list_dest, *list_never;
    SxWidget *b_one, *b_dom, *b_allow, *chosen_l;
} T;

static Ev *ev_at(int i)
{
    return &T.ev[(T.first + i) % MAX_EV];
}

static const char *sock_path(void)
{
    const char *s = getenv("SLYNX_GUARD_SOCK");
    return s && *s ? s : "/run/slynx-guard.sock";
}

/* ---- the lists ---- */
static int matches(const Ev *e, const char *q)
{
    return !*q || sx_fold_contains(e->prog, q) || sx_fold_contains(e->where, q) || strstr(e->ip, q);
}

static void fill_live(void)
{
    const char *q = sx_entry_get(T.find);
    int n = 0;
    for (int i = T.n_ev - 1; i >= 0 && n < SHOW; i--) {
        Ev *e = ev_at(i);
        if (!matches(e, q))
            continue;
        struct tm tm;
        localtime_r(&e->t, &tm);
        snprintf(T.live[n], sizeof T.live[0], "%02d:%02d:%02d\t%s %s\t→ %s\t:%d\t%s", tm.tm_hour, tm.tm_min,
                 tm.tm_sec, e->never ? "✕" : " ", e->prog, e->where, e->port, e->tcp ? "" : "udp");
        snprintf(T.live_where[n], sizeof T.live_where[0], "%s", e->where);
        T.live_rows[n] = T.live[n];
        n++;
    }
    sx_list_set_items(T.list_live, T.live_rows, n, -1);
}

static void fill_dest(void)
{
    int n = 0;
    if (T.picked >= 0 && T.picked < T.n_prog) {
        /* the places of that program: how often, when last */
        static char where[MAX_DEST][200];
        static int count[MAX_DEST], port[MAX_DEST];
        static time_t last[MAX_DEST];
        int nd = 0;
        for (int i = 0; i < T.n_ev; i++) {
            Ev *e = ev_at(i);
            if (strcmp(e->prog, T.progs[T.picked]))
                continue;
            int k = -1;
            for (int j = 0; j < nd; j++)
                if (port[j] == e->port && !strcmp(where[j], e->where))
                    k = j;
            if (k < 0 && nd < MAX_DEST) {
                k = nd++;
                snprintf(where[k], sizeof where[0], "%s", e->where);
                port[k] = e->port;
                count[k] = 0;
            }
            if (k >= 0) {
                count[k]++;
                last[k] = e->t;
            }
        }
        /* the most recent first */
        for (int a = 0; a < nd; a++)
            for (int b = a + 1; b < nd; b++)
                if (last[b] > last[a]) {
                    char tw[200];
                    memcpy(tw, where[a], sizeof tw);
                    memcpy(where[a], where[b], sizeof tw);
                    memcpy(where[b], tw, sizeof tw);
                    int tc = count[a], tp = port[a];
                    time_t tl = last[a];
                    count[a] = count[b], port[a] = port[b], last[a] = last[b];
                    count[b] = tc, port[b] = tp, last[b] = tl;
                }
        for (int k = 0; k < nd; k++) {
            struct tm tm;
            localtime_r(&last[k], &tm);
            /* TRANSLATORS: a list row, columns split by tabs: place, :port, how often, when last (hh:mm) */
            snprintf(T.dest[n], sizeof T.dest[0], _("%s\t:%d\t%d×\tlast %02d:%02d"), where[k], port[k], count[k],
                     tm.tm_hour, tm.tm_min);
            snprintf(T.dest_where[n], sizeof T.dest_where[0], "%s", where[k]);
            T.dest_rows[n] = T.dest[n];
            n++;
        }
    }
    sx_list_set_items(T.list_dest, T.dest_rows, n, -1);
}

static void fill_prog(void)
{
    const char *q = sx_entry_get(T.find);
    char keep[64] = "";
    if (T.picked >= 0 && T.picked < T.n_prog)
        snprintf(keep, sizeof keep, "%s", T.progs[T.picked]);
    T.n_prog = 0;
    for (int i = 0; i < T.n_ev; i++) {
        Ev *e = ev_at(i);
        if (!matches(e, q))
            continue;
        int k = -1;
        for (int j = 0; j < T.n_prog; j++)
            if (!strcmp(T.progs[j], e->prog))
                k = j;
        if (k < 0 && T.n_prog < MAX_PROG) {
            k = T.n_prog++;
            snprintf(T.progs[k], sizeof T.progs[0], "%s", e->prog);
            T.prog_count[k] = 0;
        }
        if (k >= 0)
            T.prog_count[k]++;
    }
    /* the busiest first */
    for (int a = 0; a < T.n_prog; a++)
        for (int b = a + 1; b < T.n_prog; b++)
            if (T.prog_count[b] > T.prog_count[a]) {
                char tp[64];
                memcpy(tp, T.progs[a], sizeof tp);
                memcpy(T.progs[a], T.progs[b], sizeof tp);
                memcpy(T.progs[b], tp, sizeof tp);
                int tc = T.prog_count[a];
                T.prog_count[a] = T.prog_count[b];
                T.prog_count[b] = tc;
            }
    T.picked = -1;
    for (int k = 0; k < T.n_prog; k++) {
        /* how many different places */
        static char seen[MAX_DEST][200];
        int ns = 0;
        for (int i = 0; i < T.n_ev && ns < MAX_DEST; i++) {
            Ev *e = ev_at(i);
            if (strcmp(e->prog, T.progs[k]))
                continue;
            int dup = 0;
            for (int j = 0; j < ns && !dup; j++)
                dup = !strcmp(seen[j], e->where);
            if (!dup)
                snprintf(seen[ns++], sizeof seen[0], "%s", e->where);
        }
        T.prog_places[k] = ns;
        snprintf(T.prog_text[k], sizeof T.prog_text[0], "%s\t%d×\t→ %d", T.progs[k], T.prog_count[k],
                 ns);
        T.prog_rows[k] = T.prog_text[k];
        if (*keep && !strcmp(keep, T.progs[k]))
            T.picked = k;
    }
    sx_list_set_items(T.list_prog, T.prog_rows, T.n_prog, T.picked);
    fill_dest();
}

static void fill(SxApp *a, void *d)
{
    (void) a; (void) d;
    T.refresh_id = 0;
    if (sx_tabs_get(T.tabs) == 0)
        fill_live();
    else if (sx_tabs_get(T.tabs) == 1)
        fill_prog();
    sx_window_redraw(T.win);
}

static void fill_soon(void)
{
    if (!T.refresh_id)
        T.refresh_id = sx_after(T.app, 400, fill, NULL);    /* many at once: one redraw */
}

/* ---- the guard's lines ---- */
static void add_line(char *l)
{
    char *f[10];
    int n = 0;
    for (char *s = l; n < 10; n++) {
        f[n] = s;
        s = strchr(s, '\t');
        if (!s) {
            n++;
            break;
        }
        *s++ = 0;
    }
    if (n < 9)
        return;
    Ev e = { 0 };
    e.t = (time_t) atol(f[0]);
    e.pid = atoi(f[1]);
    e.uid = atoi(f[2]);
    const char *base = strrchr(f[3], '/');
    if (strcmp(f[3], "?"))
        snprintf(e.prog, sizeof e.prog, "%s", base ? base + 1 : f[3]);
    else if (strcmp(f[4], "?"))
        snprintf(e.prog, sizeof e.prog, "%s", f[4]);
    else
        snprintf(e.prog, sizeof e.prog, _("(unknown)"));     /* ended before it could be looked at */
    e.tcp = !strcmp(f[5], "tcp");
    snprintf(e.ip, sizeof e.ip, "%s", f[6]);
    e.port = atoi(f[7]);
    snprintf(e.where, sizeof e.where, "%s", *f[8] ? f[8] : f[6]);
    e.never = n > 9 && !strcmp(f[9], "never");
    if (T.n_ev < MAX_EV) {
        T.ev[(T.first + T.n_ev++) % MAX_EV] = e;
    } else {
        T.ev[T.first] = e;
        T.first = (T.first + 1) % MAX_EV;
    }
}

static char NOT_AT_BOOT[300];               /* started, but its line for the boot couldn't be written: why */

static void try_connect(SxApp *a, void *d);

static void lost(const char *why)
{
    if (T.fd >= 0) {
        sx_unwatch(T.app, T.fd);
        close(T.fd);
        T.fd = -1;
    }
    sx_label_set(T.status, why);
    sx_widget_disable(T.start, 0);
    sx_widget_disable(T.stop, 1);
    if (!T.retry_id)
        T.retry_id = sx_after(T.app, 3000, try_connect, NULL);
    sx_window_relayout(T.win);
}

static void on_read(SxApp *a, void *d)
{
    (void) a; (void) d;
    char buf[16384];
    ssize_t k = read(T.fd, buf, sizeof buf);
    if (k <= 0) {
        if (k < 0 && (errno == EAGAIN || errno == EINTR))
            return;
        lost(_("The guard has stopped: nothing is being watched."));
        return;
    }
    for (ssize_t i = 0; i < k; i++) {
        if (buf[i] == '\n') {
            T.part[T.part_len] = 0;
            add_line(T.part);
            T.part_len = 0;
        } else if (T.part_len < sizeof T.part - 1) {
            T.part[T.part_len++] = buf[i];
        }
    }
    fill_soon();
}

static void try_connect(SxApp *a, void *d)
{
    (void) a; (void) d;
    T.retry_id = 0;
    if (T.fd >= 0)
        return;
    int fd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
    struct sockaddr_un sa = { .sun_family = AF_UNIX };
    snprintf(sa.sun_path, sizeof sa.sun_path, "%s", sock_path());
    if (fd < 0 || connect(fd, (struct sockaddr *) &sa, sizeof sa) != 0) {
        int denied = errno == EACCES;
        if (fd >= 0)
            close(fd);
        lost(denied ? _("The guard runs, but you may not read it (you need to be in the \"users\" group).")
                    : _("The guard is off: Start watches every outgoing connection, from now on and after every boot."));
        return;
    }
    fcntl(fd, F_SETFL, O_NONBLOCK);
    T.fd = fd;
    T.n_ev = T.first = 0;                   /* it sends what it has: from the start */
    T.part_len = 0;
    sx_watch(T.app, fd, on_read, NULL);
    char say[500];
    /* TRANSLATORS: the traffic guard is on, but won't start at boot; %s = why, in English */
    snprintf(say, sizeof say, _("Watching now, but not at boot: %s"), NOT_AT_BOOT);
    sx_label_set(T.status, *NOT_AT_BOOT ? say : _("Watching every new outgoing connection. Everything goes through."));
    sx_widget_disable(T.start, 1);
    sx_widget_disable(T.stop, 0);
    sx_window_relayout(T.win);
    fill_soon();
}

static void read_never(void);

/* ---- Start, Stop: pkexec slynx-guardd ---- */
static void job_done(SxApp *a, int code, const char *out, void *d)
{
    T.job = 0;
    *NOT_AT_BOOT = 0;
    const char *end = d && !code && out ? strstr(out, "\n" GUARD_NOT_AT_BOOT) : NULL, *why = end;
    while (why && why > out && why[-1] != '\n')
        why--;
    if (end)                                /* other lines there are no failure (rc.local_shutdown, "already running") */
        snprintf(NOT_AT_BOOT, sizeof NOT_AT_BOOT, "%.*s", (int) (end - why), why);
    read_never();
    try_connect(a, NULL);
}

static void run_guard2(const char *arg, const char *place)
{
    if (T.job)
        return;
    char *argv[] = { "pkexec", LIBEXECDIR "/slynx-guardd", (char *) arg, (char *) place, NULL };
    pid_t p = sx_run_async(T.app, argv, NULL, NULL, SX_RUN_STDERR, job_done, !strcmp(arg, "--on") ? T.app : NULL);
    if (p < 0)
        return;
    T.job = p;
    sx_label_set(T.status, _("Root password needed …"));
    sx_window_relayout(T.win);
}

static void run_guard(const char *arg)
{
    run_guard2(arg, NULL);
}

/* ---- the never list ---- */
static int NEVER_MORE;                      /* it's longer than what is used */

static void read_never(void)
{
    for (int i = 0; i < T.n_never; i++)
        free(T.never[i]);
    T.n_never = 0;
    FILE *f = fopen("/etc/slynx-guard/never", "r");
    if (f) {
        char *l = NULL;
        size_t cap = 0;
        int room = 0, more = 0;
        while (getline(&l, &cap, f) > 0) {
            l[strcspn(l, " \t\r\n#")] = 0;
            if (!*l)
                continue;
            if (T.n_never == 20000) {       /* as many as the guard uses (guardd.c MAX_NEVER) */
                more = 1;
                break;
            }
            if (T.n_never >= room) {
                char **m = realloc(T.never, sizeof *m * (size_t) (room = room ? room * 2 : 256));
                if (!m)
                    break;
                T.never = m;
            }
            if ((T.never[T.n_never] = strdup(l)))
                T.n_never++;
        }
        free(l);
        fclose(f);
        NEVER_MORE = more;
    }
    sx_list_set_items(T.list_never, (const char *const *) T.never, T.n_never, -1);
    sx_widget_disable(T.b_allow, 1);
}

/* a name, not a bare address: only names can go on the list */
static int has_name(const char *w)
{
    for (const char *c = w; *c; c++)
        if ((*c >= 'a' && *c <= 'z') || (*c >= 'A' && *c <= 'Z'))
            return 1;
    return 0;
}

static void show_chosen(void)
{
    int tab = sx_tabs_get(T.tabs), ok = *T.chosen && has_name(T.chosen) && tab != 2;
    char l[300];
    if (tab == 2)
        snprintf(l, sizeof l, "%s", NEVER_MORE ? _("The never list is too long: only the first 20000 places are used.") : "");
    else if (!*T.chosen)
        snprintf(l, sizeof l, _("Choose a place to keep everything away from it."));
    else if (!ok)
        snprintf(l, sizeof l, _("%.150s: no name known (an address only), so it can't go on the never list."), T.chosen);
    else
        snprintf(l, sizeof l, "%.200s", T.chosen);
    sx_label_set(T.chosen_l, l);
    sx_widget_show(T.b_one, ok);
    /* the domain: the last two parts (ingest.us.sentry.io → sentry.io) */
    const char *dom = T.chosen + strlen(T.chosen);
    int dots = 0;
    while (dom > T.chosen && !(dom[-1] == '.' && ++dots == 2))
        dom--;
    int has_dom = ok && dom != T.chosen;
    sx_widget_show(T.b_dom, has_dom);
    if (ok) {
        snprintf(T.never_one, sizeof T.never_one, _("Never %.200s"), T.chosen);
        sx_button_set_text(T.b_one, T.never_one);
        snprintf(T.dom_pat, sizeof T.dom_pat, "*.%.200s", dom);
        snprintf(T.never_dom, sizeof T.never_dom, _("Never *.%.200s"), dom);
        sx_button_set_text(T.b_dom, T.never_dom);
    }
    sx_widget_show(T.b_allow, tab == 2);
    sx_window_relayout(T.win);
}

static void on_live_pick(SxWidget *w, void *d)
{
    (void) d;
    int i = sx_list_get(w);
    snprintf(T.chosen, sizeof T.chosen, "%s", i >= 0 ? T.live_where[i] : "");
    show_chosen();
}

static void on_dest_pick(SxWidget *w, void *d)
{
    (void) d;
    int i = sx_list_get(w);
    snprintf(T.chosen, sizeof T.chosen, "%s", i >= 0 ? T.dest_where[i] : "");
    show_chosen();
}

static void on_never_one(SxWidget *w, void *d)
{
    (void) w; (void) d;
    run_guard2("--never", T.chosen);
}

static void on_never_dom(SxWidget *w, void *d)
{
    (void) w; (void) d;
    run_guard2("--never", T.dom_pat);               /* "*.x.y" (the button's words may be translated) */
}

static void on_never_pick(SxWidget *w, void *d)
{
    (void) d;
    sx_widget_disable(T.b_allow, sx_list_get(w) < 0);
}

static void on_allow(SxWidget *w, void *d)
{
    (void) w; (void) d;
    int i = sx_list_get(T.list_never);
    if (i >= 0 && i < T.n_never)
        run_guard2("--allow", T.never[i]);
}

static void on_start(SxWidget *w, void *d)
{
    (void) w; (void) d;
    run_guard("--on");                  /* on now and at every boot */
}

static void on_stop(SxWidget *w, void *d)
{
    (void) w; (void) d;
    run_guard("--off");                 /* off now and at boot */
}

static void on_find(SxWidget *w, void *d)
{
    (void) w; (void) d;
    fill(T.app, NULL);
}

static void on_tab(SxWidget *w, void *d)
{
    (void) d;
    int tab = sx_tabs_get(w), live = tab == 0;
    sx_widget_show(T.list_live, live);
    sx_widget_show(T.list_prog, tab == 1);
    sx_widget_show(T.list_dest, tab == 1);
    sx_widget_show(T.list_never, tab == 2);
    T.chosen[0] = 0;
    if (tab == 2)
        read_never();
    show_chosen();
    sx_window_relayout(T.win);
    fill(T.app, NULL);
}

static void on_pick(SxWidget *w, void *d)
{
    (void) d;
    T.picked = sx_list_get(w);
    fill_dest();
    sx_window_redraw(T.win);
}

/* ---- the window ---- */
static void layout(SxWindow *w, void *d)
{
    (void) d;
    SxApp *a = w->app;
    int pad = sx_pt(a, 12), gap = sx_pt(a, 7.5), ch = sx_control_height(a), bw, bh, sw, sh;
    int x = pad, y = pad, inner = w->w - 2 * pad;
    sx_widget_size(T.stop, &bw, &bh);
    int bw2;
    sx_widget_size(T.start, &bw2, &bh);
    sx_widget_place(T.stop, w->w - pad - bw, y, bw, ch);
    sx_widget_place(T.start, w->w - pad - bw - gap - bw2, y, bw2, ch);
    sx_widget_size(T.status, &sw, &sh);
    sx_widget_place(T.status, x, y + (ch - sh) / 2, inner - bw - bw2 - 3 * gap, sh);
    y += ch + gap;
    sx_widget_place(T.find, x, y, inner, ch);
    y += ch + gap;
    sx_widget_size(T.tabs, &sw, &sh);
    sx_widget_place(T.tabs, x, y, inner, sh);
    y += sh + gap;
    /* the action row at the bottom: what's chosen, and its buttons */
    int ab = w->h - pad - ch, rx = w->w - pad;
    SxWidget *acts[] = { T.b_dom, T.b_one, T.b_allow };
    for (int i = 0; i < 3; i++)
        if (acts[i]->visible) {
            int aw, ah;
            sx_widget_size(acts[i], &aw, &ah);
            sx_widget_place(acts[i], rx - aw, ab, aw, ch);
            rx -= aw + gap;
        }
    sx_widget_size(T.chosen_l, &sw, &sh);
    sx_widget_place(T.chosen_l, x, ab + (ch - sh) / 2, rx - x - gap, sh);
    int bottom = ab - gap, lh = bottom - y;
    sx_widget_place(T.list_live, x, y, inner, lh);
    sx_widget_place(T.list_never, x, y, inner, lh);
    int left = inner * 2 / 5;
    sx_widget_place(T.list_prog, x, y, left - gap / 2, lh);
    sx_widget_place(T.list_dest, x + left + gap / 2, y, inner - left - gap / 2, lh);
}

static void paint(SxWindow *w, SxCanvas *c, void *d)
{
    (void) d;
    sx_fill(c, &w->app->theme.bg, 0, 0, w->w, w->h);
}

int main(int argc, char **argv)
{
    if (sx_help(argc, argv, "slynxtraffic"))
        return 0;
    unsigned long into = 0;             /* --into WINDOW: inside slynxsys → Security → Traffic */
    for (int i = 1; i < argc; i++)
        if (!strcmp(argv[i], "--into") && i + 1 < argc)
            into = strtoul(argv[++i], NULL, 0);
    SxApp *a = sx_open();
    if (!a) {
        fprintf(stderr, "slynxtraffic: no X display\n");
        return 1;
    }
    a->embed = (Window) into;
    T.app = a;
    T.fd = -1;
    T.picked = -1;
    T.ev = calloc(MAX_EV, sizeof *T.ev);
    T.live = calloc(SHOW, sizeof *T.live);
    T.dest = calloc(MAX_DEST, sizeof *T.dest);
    T.win = sx_window_new(a, _("slynxtraffic"), 750, 510, 420, 270, paint, NULL, NULL);   /* layout once the widgets are there */
    T.status = sx_label_new(T.win, "", SX_LABEL_NORMAL);
    sx_window_main(T.win);
    T.start = sx_button_new(T.win, _("Start"), SX_BUTTON_ACCENT);
    T.stop = sx_button_new(T.win, _("Stop"), SX_BUTTON_NORMAL);
    sx_widget_on_change(T.start, on_start, NULL);
    sx_widget_on_change(T.stop, on_stop, NULL);
    T.find = sx_entry_new(T.win, "", _("Find… (a program, a name, an address)"));
    sx_entry_search(T.find, 1);
    sx_entry_live(T.find, 1);
    sx_widget_on_change(T.find, on_find, NULL);
    static const char *const TABS[] = { N_("Live"), N_("By program"), N_("Never") };
    T.tabs = sx_tabs_new(T.win, TABS, 3, 0);
    sx_widget_on_change(T.tabs, on_tab, NULL);
    T.list_live = sx_list_new(T.win, NULL, 0, -1);
    T.list_prog = sx_list_new(T.win, NULL, 0, -1);
    T.list_dest = sx_list_new(T.win, NULL, 0, -1);
    T.list_never = sx_list_new(T.win, NULL, 0, -1);
    sx_widget_on_change(T.list_prog, on_pick, NULL);
    sx_widget_on_change(T.list_live, on_live_pick, NULL);
    sx_widget_on_change(T.list_dest, on_dest_pick, NULL);
    sx_widget_on_change(T.list_never, on_never_pick, NULL);
    sx_widget_show(T.list_prog, 0);
    sx_widget_show(T.list_dest, 0);
    sx_widget_show(T.list_never, 0);
    T.chosen_l = sx_label_new(T.win, "", SX_LABEL_DIM);
    T.b_one = sx_button_new(T.win, _("Never"), SX_BUTTON_DANGER);
    T.b_dom = sx_button_new(T.win, _("Never"), SX_BUTTON_DANGER);
    T.b_allow = sx_button_new(T.win, _("Allow again"), SX_BUTTON_NORMAL);
    sx_widget_on_change(T.b_one, on_never_one, NULL);
    sx_widget_on_change(T.b_dom, on_never_dom, NULL);
    sx_widget_on_change(T.b_allow, on_allow, NULL);
    T.live_where = calloc(SHOW, sizeof *T.live_where);
    T.dest_where = calloc(MAX_DEST, sizeof *T.dest_where);
    read_never();
    show_chosen();
    T.win->layout = layout;
    sx_window_relayout(T.win);
    try_connect(a, NULL);
    sx_window_focus(T.win, T.find);
    sx_main(a);
    if (T.fd >= 0)
        close(T.fd);
    sx_close(a);
    return 0;
}
