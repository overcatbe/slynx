/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* Security → Open ports: what listens on this machine, and who can reach it (../ports.c reads the
 * kernel's tables). Open to every network first, then one address, then this machine only.
 * Root's programs can't be seen as you: "Name all" asks slynx-roothelper (pkexec, read only). */
#include "../sys.h"
#include "../ports.h"
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

#define MAXP 512

static struct {
    SysForm *form;
    unsigned token;             /* form_token: still this page? (sys_form_is) */
    Port all[MAXP];
    int n;
    const char *shown[MAXP];
    char text[MAXP][200];
    int idx[MAXP], n_shown, picked;
    SxWidget *search, *list, *refresh, *all_names, *title, *where, *who;
} P;

/* names from slynx-roothelper (inode → program) and its job: kept while slynxsys runs */
static struct {
    unsigned long inode[4096];
    char name[4096][32];
    int n;
    pid_t job;
} R;

static const char *reach_word(const Port *p)
{
    return p->reach == REACH_ALL ? _("every network") : p->reach == REACH_LOCAL ? _("this machine only") : p->addr;
}

static void names_from_root(Port *p)
{
    if (*p->program)
        return;
    for (int i = 0; i < R.n; i++)
        if (R.inode[i] == p->inode) {
            snprintf(p->program, sizeof p->program, "%s", R.name[i]);
            return;
        }
}

static void filter(void)
{
    const char *q = sx_entry_get(P.search);
    P.n_shown = 0;
    int sel = -1;
    for (int i = 0; i < P.n; i++) {
        Port *p = &P.all[i];
        char port[16];
        snprintf(port, sizeof port, "%d", p->port);
        if (*q && !sx_fold_contains(p->program, q) && !sx_fold_contains(p->known, q) && !strstr(port, q) &&
            !sx_fold_contains(reach_word(p), q))
            continue;
        const char *who = *p->program ? p->program : *p->known ? p->known : "?";
        snprintf(P.text[P.n_shown], sizeof P.text[0], "%d\t%s\t%s\t%s%s", p->port, p->tcp ? "tcp" : "udp",
                 who, reach_word(p), p->reach == REACH_ALL ? "  (!)" : "");
        P.shown[P.n_shown] = P.text[P.n_shown];
        P.idx[P.n_shown] = i;
        if (i == P.picked)
            sel = P.n_shown;
        P.n_shown++;
    }
    sx_list_set_items(P.list, P.shown, P.n_shown, sel);
}

static void show_picked(void)
{
    int ok = P.picked >= 0 && P.picked < P.n;
    form_show_group(P.form, 1, ok);
    if (!ok)
        return;
    Port *p = &P.all[P.picked];
    char s[300];
    snprintf(s, sizeof s, "%s %d  ·  %s", p->tcp ? "TCP" : "UDP", p->port,
             *p->program ? p->program : _("a program of another user (Name all shows it)"));
    sx_label_set(P.title, s);
    if (p->reach == REACH_ALL)
        snprintf(s, sizeof s, _("Reachable from every network this machine is on%s: other machines can connect, "
                                "unless a firewall stops them."), p->six ? _(" (IPv4 and IPv6)") : "");
    else if (p->reach == REACH_LOCAL)
        snprintf(s, sizeof s, "%s", _("This machine only: nothing from outside reaches it."));
    else
        snprintf(s, sizeof s, _("Only on the address %s: the network that address belongs to can reach it."), p->addr);
    sx_para_set(P.where, s);
    snprintf(s, sizeof s, _("Runs as %s%s%s"), p->user, *p->known ? _("  ·  the port is known for: ") : "", p->known);
    sx_label_set(P.who, s);
    sx_window_relayout(form_window(P.form));    /* the text above wraps: room for its lines */
}

static void reload(void)
{
    P.n = ports_read(P.all, MAXP);
    for (int i = 0; i < P.n; i++)
        names_from_root(&P.all[i]);
    int open = 0;
    for (int i = 0; i < P.n; i++)
        open += P.all[i].reach == REACH_ALL;
    if (P.picked >= P.n)
        P.picked = -1;
    filter();
    show_picked();
    char s[160];
    snprintf(s, sizeof s, ngettext("%d listening, %d of them open to every network.",
                                   "%d listening, %d of them open to every network.", (unsigned long) P.n), P.n, open);
    sys_status(s);
}

/* ---- slynx-roothelper ports, in the background ---- */
static void job_done(SxApp *app, int code, const char *out, void *data)
{
    (void) app; (void) data;
    R.job = 0;
    int here = sys_form_is(P.form, P.token);   /* the page may be another one by now */
    if (here)
        sx_widget_disable(P.all_names, 0);
    if (code != 0) {
        char msg[400];
        sys_root_said(code, out, _("Named"), _("Not named"), msg, sizeof msg);
        sys_status(msg);
        return;
    }
    R.n = 0;
    for (const char *l = out; *l && R.n < 4096;) {      /* "INODE PROGRAM" lines; anything else skipped */
        char nm[32];
        unsigned long ino;
        if (sscanf(l, "%lu %31[^\n]", &ino, nm) == 2) {
            R.inode[R.n] = ino;
            snprintf(R.name[R.n++], sizeof R.name[0], "%s", nm);
        }
        const char *nl = strchr(l, '\n');
        l = nl ? nl + 1 : l + strlen(l);
    }
    if (here)
        reload();
}

static void on_all_names(SxWidget *w, void *data)
{
    (void) w; (void) data;
    if (R.job)
        return;
    const char *args[] = { "ports", NULL };
    R.job = sys_root(args, NULL, job_done, NULL);
    if (R.job < 0) {
        R.job = 0;
        return;
    }
    sx_widget_disable(P.all_names, 1);
    sys_status(_("Naming every program … (the administrator's password may be asked)"));
}

static void on_refresh(SxWidget *w, void *data)
{
    (void) w; (void) data;
    reload();
}

static void on_pick(SxWidget *w, void *data)
{
    (void) data;
    int i = sx_list_get(w);
    if (i < 0 || i >= P.n_shown)
        return;
    P.picked = P.idx[i];
    show_picked();
}

static void on_search(SxWidget *w, void *data)
{
    (void) w; (void) data;
    filter();
}

static void load(SysForm *f)
{
    (void) f;
    reload();
}

static void build(SysForm *f)
{
    SxWindow *win = form_window(f);
    memset(&P, 0, sizeof P);
    P.form = f;
    P.token = form_token(f);
    P.picked = -1;
    form_full_width(f);
    P.search = sx_entry_new(win, "", _("Find… (a port, a program, \"every\")"));
    sx_entry_live(P.search, 1);
    sx_widget_on_change(P.search, on_search, NULL);
    P.refresh = sx_button_new(win, _("Refresh"), SX_BUTTON_NORMAL);
    P.all_names = sx_button_new(win, _("Name all"), SX_BUTTON_NORMAL);
    sx_widget_on_change(P.refresh, on_refresh, NULL);
    sx_widget_on_change(P.all_names, on_all_names, NULL);
    SxWidget *top[] = { P.refresh, P.all_names };
    form_item(f, P.search, top, 2);
    P.list = sx_list_new(win, NULL, 0, -1);
    sx_widget_on_change(P.list, on_pick, NULL);
    form_fill(f, P.list, 300, 130);
    form_group(f, 1);
    P.title = sx_label_new(win, "", SX_LABEL_HEADING);
    form_wide(f, P.title);
    P.where = sx_para_new(win, "", SX_LABEL_NORMAL);
    form_wide(f, P.where);
    P.who = sx_label_new(win, "", SX_LABEL_DIM);
    form_wide(f, P.who);
    form_group(f, 0);
}

const SysPage page_ports = {
    .area = N_("Security"), .name = N_("Open ports"), .id = "security/ports",
    .words = "ports listening network ss netstat firewall open tcp udp",
    .about = "What listens on this machine, and who can reach it.",

    .build = build, .load = load,
};
