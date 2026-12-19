/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* Tools: what you run on this machine (local sites, servers, the AI helpers, …), one tab per
 * category. Each one a row: running or not, Start / Stop, Open (its address), its own actions
 * (Logs, From server, …), the log of what we keep running, Edit. New tool… makes one
 * (../tooldlg.c, the same window as Edit).
 *
 * Read again every time the page opens, the state every few seconds. ../tools.c does the work. */
#include "../sys.h"
#include "../tools.h"
#include "../tooldlg.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define MAX_GROUPS 8

static struct {
    SysForm *form;
    Tool t[TOOL_MAX];
    int n;
    char groups[MAX_GROUPS][64];
    const char *group_names[MAX_GROUPS];
    int n_groups, tab;
    SxWidget *tabs;
    SxWidget *state[TOOL_MAX], *run[TOOL_MAX], *stop[TOOL_MAX], *open[TOOL_MAX], *log[TOOL_MAX], *edit[TOOL_MAX], *remove[TOOL_MAX];
    SxWidget *button[TOOL_MAX][TOOL_BUTTONS];
} P;

static void show(void)
{
    static const char *const WORD[] = { "", N_("stopped"), N_("starting…"), N_("running") };
    for (int i = 0; i < P.n; i++) {
        if (P.t[i].group[0] && strcmp(P.t[i].group, P.groups[P.tab - 1]) && P.n_groups > 1)
            continue;                   /* another tab: not asked now (an address may take a moment) */
        int st = tool_state(&P.t[i]);
        sx_label_set(P.state[i], sx_tr(WORD[st]));
        if (P.run[i] && !P.stop[i])    /* we can tell: one button, Start or Stop */
            sx_button_set_text(P.run[i], st >= TOOL_STARTING ? _("Stop") : _("Start"));
        if (P.open[i])
            sx_widget_disable(P.open[i], st == TOOL_STOPPED);
    }
}

static void tick(SysForm *f)
{
    show();
    form_after(f, 3000, tick);
}

static void on_tab(SxWidget *w, void *data)
{
    (void) data;
    P.tab = sx_tabs_get(w) + 1;
    form_show_tab(P.form, P.tab);
    show();
}

/* the tools' folder as you'd write it: ~/.config/slynx/tools */
static const char *shown_dir(void)
{
    static char d[1100];
    const char *h = getenv("HOME"), *t = tools_dir();
    size_t hl = h ? strlen(h) : 0;
    if (hl && !strncmp(t, h, hl) && t[hl] == '/')
        snprintf(d, sizeof d, "~%s", t + hl);
    else
        snprintf(d, sizeof d, "%s", t);
    return d;
}

/* saved or deleted in the Tool window: the page again, as the files are now */
static void tools_changed(void)
{
    sys_go("tools");
}

static void on_new(SxWidget *w, void *data)
{
    (void) w; (void) data;
    tool_window_open(NULL, P.t, P.n, tools_changed);
}

/* Remove, asked first; what it started keeps running. By its file's name: the list may be another by now */
static void remove_answer(int button, const char *text, int ticked, void *data)
{
    (void) text; (void) ticked;
    char *id = data;
    for (int i = 0; button == 1 && i < P.n; i++)
        if (!strcmp(P.t[i].id, id)) {
            char s[300];
            snprintf(s, sizeof s, tool_delete(&P.t[i]) ? _("\"%s\" is deleted.") : _("Couldn't delete %s."), P.t[i].title);
            sys_status(s);
            tools_changed();
            break;
        }
    free(id);
}

static void ask_remove(const Tool *t)
{
    char q[700];
    snprintf(q, sizeof q, _("Remove %.200s? Its file (%.200s.txt) is deleted; what it runs isn't touched."), t->title, t->id);
    const char *const B[] = { _("Cancel"), _("Remove") };
    SxAskOpts o = { .danger = 1 };
    sx_ask_full(form_window(P.form)->app, form_window(P.form), _("Remove"), q, B, 2, &o, remove_answer, strdup(t->id));
}

static void on_tool(SxWidget *w, void *data)
{
    int i = (int) (long) data;
    if (i >= P.n)
        return;
    Tool *t = &P.t[i];
    char msg[300] = "";
    if (w == P.run[i]) {
        if (!P.stop[i] && tool_state(t) >= TOOL_STARTING)
            tool_stop(t, msg, sizeof msg);
        else
            tool_start(P.t, P.n, t, msg, sizeof msg);
    } else if (w == P.stop[i]) {
        tool_stop(t, msg, sizeof msg);
    } else if (w == P.edit[i]) {
        tool_window_open(t, P.t, P.n, tools_changed);
        return;
    } else if (w == P.remove[i]) {
        ask_remove(t);
        return;
    } else if (w == P.open[i]) {
        tool_open(t);
    } else if (w == P.log[i]) {
        char path[1300], cmd[1400];
        if (tool_log(t, path, sizeof path)) {
            char q[1100];
            snprintf(cmd, sizeof cmd, "tail -n 300 -f %s", sx_sh_quote(path, q, sizeof q));
            tool_terminal(cmd, "");
        } else {
            snprintf(msg, sizeof msg, _("%s has no log yet (it's written while slynx keeps it running)."), t->title);
        }
    } else {
        for (int b = 0; b < t->n_buttons; b++)
            if (w == P.button[i][b])
                tool_button(t, b);
    }
    if (*msg)
        sys_status(msg);
    show();
}

static void load(SysForm *f)
{
    form_show_tab(f, P.tab);
    show();
    form_after(f, 3000, tick);
}

static SxWidget *button(SxWindow *win, const char *text, int i)
{
    SxWidget *b = sx_button_new(win, text, SX_BUTTON_NORMAL);
    sx_widget_on_change(b, on_tool, (void *) (long) i);
    return b;
}

static void build(SysForm *f)
{
    SxWindow *win = form_window(f);
    memset(&P, 0, sizeof P);
    P.form = f;
    P.n = tools_load(P.t, TOOL_MAX);
    for (int i = 0; i < P.n;)           /* the ones slynxsys builds (AI → Listen …): no file to edit */
        if (P.t[i].built)
            memmove(&P.t[i], &P.t[i + 1], (size_t) (--P.n - i) * sizeof P.t[0]);
        else
            i++;
    SxWidget *add = sx_button_new(win, _("New tool…"), SX_BUTTON_ACCENT);
    sx_widget_on_change(add, on_new, NULL);
    if (!P.n) {
        char s[1300];
        snprintf(s, sizeof s, _("No tools yet: New tool… makes one. Each is a small text file in %s."), shown_dir());
        form_text(f, s);
        SxWidget *only[] = { add };
        form_line_left(f, only, 1);
        return;
    }
    for (int i = 0; i < P.n; i++) {
        int found = 0;
        for (int g = 0; g < P.n_groups; g++)
            found |= !strcmp(P.groups[g], P.t[i].group);
        if (!found && P.n_groups < MAX_GROUPS) {
            snprintf(P.groups[P.n_groups], sizeof P.groups[0], "%s", P.t[i].group);
            P.group_names[P.n_groups] = P.groups[P.n_groups];
            P.n_groups++;
        }
    }
    P.tab = 1;
    P.tabs = sx_tabs_new(win, P.group_names, P.n_groups, 0);
    sx_widget_on_change(P.tabs, on_tab, NULL);
    form_header(f, P.tabs);         /* the tabs stay put; what's under them scrolls */
    form_tab(f, 0);                 /* on every tab */
    SxWidget *top[] = { add };
    form_line_left(f, top, 1);
    for (int i = 0; i < P.n; i++) {
        Tool *t = &P.t[i];
        int tab = 1;
        for (int g = 0; g < P.n_groups; g++)
            if (!strcmp(P.groups[g], t->group))
                tab = g + 1;
        form_tab(f, tab);
        SxWidget *name = sx_label_new(win, t->title, SX_LABEL_NORMAL);
        SxWidget *row[6 + TOOL_BUTTONS + 1];
        int k = 0;
        P.state[i] = sx_label_new(win, "", SX_LABEL_DIM);
        row[k++] = P.state[i];
        for (int b = 0; b < t->n_buttons; b++)
            row[k++] = P.button[i][b] = button(win, t->button_label[b], i);
        char logpath[1300];
        if (*t->start && !*t->stop) {
            (void) logpath;
            row[k++] = P.log[i] = button(win, _("Log"), i);
        }
        if (*t->address)
            row[k++] = P.open[i] = button(win, _("Open"), i);
        if (*t->start && *t->stop && !*t->address)     /* no telling whether it runs: both */
            row[k++] = P.stop[i] = button(win, _("Stop"), i);
        if (*t->start)
            row[k++] = P.run[i] = button(win, _("Start"), i);
        row[k++] = P.edit[i] = button(win, _("Edit"), i);
        row[k++] = P.remove[i] = button(win, _("Remove"), i);
        form_item(f, name, row, k);
        if (*t->desc)
            form_text(f, t->desc);
        form_gap(f);
    }
    form_tab(f, 0);
    char s[1300];
    snprintf(s, sizeof s, _("Your tools are files in %s. Commands marked \"terminal\" (asking for a password) "
                            "open in a terminal window. The personas' LoRAs in a start line: \"$SLYNX_LORAS\"."), shown_dir());
    form_text(f, s);
}

const SysPage page_tools = {
    .area = N_("Tools"), .name = N_("Tools"), .id = "tools",
    .words = "tools programs servers running start stop logs sites local new edit category actions",
    .about = "What you run on this machine: local sites, servers, the AI helpers. New tool… makes one, Edit changes it.",

    .build = build, .load = load,
    .own_tabs = 1,
};
