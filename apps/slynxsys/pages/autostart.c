/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* System → Startup → At login: what the session starts when you log in.
 *
 * ~/.config/slynx/autostart, one command per line, started in that order from your home folder
 * (tools/slynx-session reads it). A line that starts with "off:" is kept but not started. Only
 * what is in this file starts: the /etc/xdg/autostart folders of other desktops are left alone.
 * No file yet: the session opens a terminal (slynxterm → Start in), and the page shows that line.
 *
 * The second tab, On demand: the D-Bus services any program can wake (../guard.c). One switch on top,
 * off until switched on: on, also at every login. Ticked may be started, unticked are blocked; new ones a package brought since the last login come first,
 * unticked, until you decide. Only in slynx: other desktops (XFCE …) don't see these choices. */
#include "../sys.h"
#include "../guard.h"
#include "nav.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#define MAX 10
#define G_EDIT(i) (MAX + 1 + (i))        /* form groups: 1 … MAX a line, then the same line being edited */
static const char *DEFAULT_CMD = "slynxterm";

static struct {
    SysForm *form;
    char *cmd[MAX];
    int on[MAX], n;
    SxWidget *row[MAX], *edit[MAX], *remove[MAX], *field[MAX], *program, *command;
    int editing;                          /* the line in its field, -1 none */
    SxProgram **all;                      /* every program (freed when the page is built again) */
    int n_all;
    SxProgram **apps;                     /* the ones in your menu, for the dropdown (pointing into all) */
    int n_apps;
    const char **names;
} A;

enum { TAB_LOGIN = 1, TAB_DEMAND };
static int TAB = TAB_LOGIN;

static struct {
    DSvc *s;
    int n;
    SxWidget *tabs, *find, *fold, *on;
    int was_on;
} G;

static void fill_demand(void)
{
    if (!G.s)
        G.s = calloc(GUARD_MAX, sizeof *G.s);
    G.n = guard_list(G.s, GUARD_MAX);
    sx_fold_clear(G.fold);
    int n_new = 0;
    for (int i = 0; i < G.n; i++)
        n_new += G.s[i].state == G_NEW;
    int sec_new = n_new ? sx_fold_section(G.fold, _("New since your last login: not started until you tick them")) : -1;
    int sec_run = sx_fold_section(G.fold, _("Running now"));
    int sec_rest = sx_fold_section(G.fold, _("The others"));
    for (int i = 0; i < G.n; i++) {
        DSvc *d = &G.s[i];
        const char *prog = strrchr(d->exec, '/');
        char prog_s[120];
        snprintf(prog_s, sizeof prog_s, "%.119s", prog ? prog + 1 : d->exec);
        prog_s[strcspn(prog_s, " ")] = 0;
        char label[400];
        snprintf(label, sizeof label, "%s   ·   %s%s", d->name, prog_s,
                 d->theirs ? _("   (a file of your own decides)") : "");
        int sec = d->state == G_NEW ? sec_new : d->running ? sec_run : sec_rest;
        sx_fold_item(G.fold, sec, label, d->state == G_ALLOW, d);
    }
    if (*sx_entry_get(G.find))
        sx_fold_filter(G.fold, sx_entry_get(G.find));
}

static void on_fold(SxWidget *w, void *data)
{
    (void) w; (void) data;
    form_changed(A.form);
}

/* the list only while it's on: off, slynx blocks nothing, so ticks there would say nothing */
static void show_list(int on)
{
    sx_widget_show(G.find, on);
    sx_widget_show(G.fold, on);
    sx_window_relayout(form_window(A.form));
}

static void on_switch(SxWidget *w, void *data)
{
    (void) data;
    show_list(sx_check_get(w));
    form_changed(A.form);
}

static void on_find(SxWidget *w, void *data)
{
    (void) data;
    sx_fold_filter(G.fold, sx_entry_get(w));
}

static void on_tab(SxWidget *w, void *data)
{
    (void) data;
    TAB = sx_tabs_get(w) + 1;
    form_show_tab(A.form, TAB);
}

static void path(char *out, size_t size)
{
    sx_config_path("slynx/autostart", out, size);
}

/* ---- the rows: each a form group of its own, shown while it holds a command ---- */
static void show_rows(void)
{
    for (int i = 0; i < MAX; i++) {
        if (i < A.n) {
            char text[128];
            size_t len = strlen(A.cmd[i]);
            if (len < 90) {
                snprintf(text, sizeof text, "%s", A.cmd[i]);
            } else {                                /* long ones: the start, then … */
                size_t cut = 86;
                while (cut && ((unsigned char) A.cmd[i][cut] & 0xc0) == 0x80)
                    cut--;
                snprintf(text, sizeof text, "%.*s…", (int) cut, A.cmd[i]);
            }
            sx_check_set_text(A.row[i], text);
            sx_check_set(A.row[i], A.on[i]);
        }
        form_show_group(A.form, i + 1, i < A.n && i != A.editing);
        form_show_group(A.form, G_EDIT(i), i < A.n && i == A.editing);
    }
    sx_widget_disable(A.program, A.n >= MAX);
    sx_widget_disable(A.command, A.n >= MAX);
}

static void clear(void)
{
    for (int i = 0; i < A.n; i++)
        free(A.cmd[i]);
    A.n = 0;
}

static void append(const char *cmd, int on)
{
    if (A.n >= MAX)
        return;
    A.cmd[A.n] = strdup(cmd);
    A.on[A.n++] = on;
}

static void on_tick(SxWidget *w, void *data)
{
    A.on[(int) (long) data] = sx_check_get(w);
    form_changed(A.form);
}

/* a command as typed, without the spaces around it, into out; 0: nothing there, or more than a line */
static int typed(SxWidget *w, char *out, size_t size)
{
    const char *c = sx_entry_get(w);
    while (*c == ' ' || *c == '\t')
        c++;
    snprintf(out, size, "%s", c);
    for (char *e = out + strlen(out); e > out && (e[-1] == ' ' || e[-1] == '\t');)
        *--e = 0;
    return *out && !strpbrk(out, "\n\r");
}

/* Edit: the line in a field of its own; OK or Enter keeps it (Apply too), Cancel leaves it as it was */
static void edit_done(int keep)
{
    int i = A.editing;
    if (i < 0)
        return;
    char cmd[2048];
    A.editing = -1;
    if (keep && i < A.n && typed(A.field[i], cmd, sizeof cmd) && strcmp(cmd, A.cmd[i])) {
        free(A.cmd[i]);
        A.cmd[i] = strdup(cmd);
        form_changed(A.form);
    }
    show_rows();
}

static void on_edit(SxWidget *w, void *data)
{
    (void) w;
    int i = (int) (long) data;
    edit_done(1);                       /* another one was open: kept */
    if (i >= A.n)
        return;
    A.editing = i;
    sx_entry_set(A.field[i], A.cmd[i]);
    show_rows();
    sx_window_focus(form_window(A.form), A.field[i]);
}

static void on_edit_ok(SxWidget *w, void *data)
{
    (void) w; (void) data;
    edit_done(1);
}

static void on_edit_cancel(SxWidget *w, void *data)
{
    (void) w; (void) data;
    edit_done(0);
}

static void on_remove(SxWidget *w, void *data)
{
    (void) w;
    int i = (int) (long) data;
    edit_done(1);
    if (i >= A.n)
        return;
    free(A.cmd[i]);
    memmove(&A.cmd[i], &A.cmd[i + 1], (size_t) (A.n - i - 1) * sizeof A.cmd[0]);
    memmove(&A.on[i], &A.on[i + 1], (size_t) (A.n - i - 1) * sizeof A.on[0]);
    A.n--;
    show_rows();
    form_changed(A.form);
}

/* ---- adding ---- */
/* an argument for sh: as it is when that's safe, else in '…' */
static void put_arg(char *out, size_t size, const char *arg)
{
    size_t len = strlen(out);
    int plain = *arg != 0;
    for (const char *p = arg; *p; p++)
        if (!strchr("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_./=:,+@%-", *p))
            plain = 0;
    if (len && len < size - 1)
        out[len++] = ' ';
    if (plain) {
        snprintf(out + len, size - len, "%s", arg);
        return;
    }
    if (len < size - 1)
        out[len++] = '\'';
    for (const char *p = arg; *p && len < size - 6; p++) {
        if (*p == '\'') {
            memcpy(out + len, "'\\''", 4);
            len += 4;
        } else {
            out[len++] = *p;
        }
    }
    if (len < size - 1)
        out[len++] = '\'';
    out[len] = 0;
}

static void on_program(SxWidget *w, void *data)
{
    (void) data;
    int i = sx_dropdown_get(w) - 1;
    if (i < 0 || i >= A.n_apps)
        return;
    char cmd[2048] = "";
    char **argv = sx_program_argv(A.apps[i], NULL);
    int broken = 0;
    for (int k = 0; argv[k]; k++)       /* one command a line: a line break in it (a .desktop's \n)
                                         * would make a second login command (security review) */
        broken |= strpbrk(argv[k], "\n\r") != NULL;
    for (int k = 0; argv[k] && !broken; k++)
        put_arg(cmd, sizeof cmd, argv[k]);
    sx_strv_free(argv);
    sx_dropdown_set(w, 0);
    if (!*cmd)
        return;
    append(cmd, 1);
    show_rows();
    form_changed(A.form);
}

static void on_command(SxWidget *w, void *data)
{
    (void) data;
    char cmd[2048];
    if (!typed(w, cmd, sizeof cmd))
        return;
    append(cmd, 1);
    sx_entry_set(w, "");
    show_rows();
    form_changed(A.form);
}

/* ---- the page ---- */
static void build(SysForm *f)
{
    SxWindow *win = form_window(f);
    if (A.all)
        sx_programs_free(A.all, A.n_all);
    free(A.apps);
    free(A.names);
    clear();
    memset(&A, 0, sizeof A);
    A.form = f;
    if (sys_embedded()) {               /* a tab of System → Startup: that group's tabs choose ours */
        TAB = !strcmp(sys_page_tab(), "demand") ? TAB_DEMAND : TAB_LOGIN;
        G.tabs = NULL;
    } else {
        static const char *const TAB_NAMES[] = { N_("At login"), N_("On demand") };
        G.tabs = sx_tabs_new(win, TAB_NAMES, 2, TAB - 1);
        sx_widget_on_change(G.tabs, on_tab, NULL);
        form_header(f, G.tabs);
    }
    form_tab(f, TAB_DEMAND);
    G.on = sx_toggle_new(win, _("On, at every login"), 0);
    sx_widget_on_change(G.on, on_switch, NULL);
    form_line_left(f, &G.on, 1);
    form_text(f, N_("On: a D-Bus service a package adds waits until you tick it here. Off: slynx blocks none."));
    G.find = sx_entry_new(win, "", _("Find… (a name, a program)"));
    sx_entry_search(G.find, 1);
    sx_entry_live(G.find, 1);
    sx_widget_on_change(G.find, on_find, NULL);
    form_wide(f, G.find);
    G.fold = sx_fold_new(win);
    sx_widget_on_change(G.fold, on_fold, NULL);
    form_fill(f, G.fold, 300, 20);
    form_tab(f, TAB_LOGIN);
    for (int i = 0; i < MAX; i++) {
        A.row[i] = sx_check_new(win, "", 1);
        A.remove[i] = sx_button_new(win, _("Remove"), SX_BUTTON_NORMAL);
        sx_widget_on_change(A.row[i], on_tick, (void *) (long) i);
        sx_widget_on_change(A.remove[i], on_remove, (void *) (long) i);
        A.edit[i] = sx_button_new(win, _("Edit"), SX_BUTTON_NORMAL);
        sx_widget_on_change(A.edit[i], on_edit, (void *) (long) i);
        SxWidget *line[3] = { A.row[i], A.edit[i], A.remove[i] };
        form_group(f, i + 1);
        form_line(f, NULL, line, 3);
        A.field[i] = sx_entry_new(win, "", _("a command"));
        sx_entry_chars(A.field[i], 40);
        sx_widget_on_change(A.field[i], on_edit_ok, NULL);
        SxWidget *ok = sx_button_new(win, _("OK"), SX_BUTTON_ACCENT), *no = sx_button_new(win, _("Cancel"), SX_BUTTON_NORMAL);
        sx_widget_on_change(ok, on_edit_ok, NULL);
        sx_widget_on_change(no, on_edit_cancel, NULL);
        SxWidget *inplace[3] = { A.field[i], ok, no };
        form_group(f, G_EDIT(i));
        form_line(f, NULL, inplace, 3);
    }
    form_group(f, 0);
    form_column(f, 1);                  /* the right column, as in Appearance */
    form_heading(f, N_("Add"));
    /* the programs you ticked for the menu: a short list, not everything that is installed */
    Conf conf;
    conf_load(&conf);
    A.all = sx_programs_load(&A.n_all);
    A.apps = calloc((size_t) A.n_all + 1, sizeof *A.apps);
    A.names = calloc((size_t) A.n_all + 2, sizeof *A.names);
    A.names[0] = N_("A program from your menu…");
    for (int i = 0; i < A.n_all; i++)
        if (conf_is_shown(&conf, A.all[i]->id)) {
            A.apps[A.n_apps] = A.all[i];
            A.names[++A.n_apps] = A.all[i]->name;
        }
    A.program = sx_dropdown_new(win, A.names, A.n_apps + 1, 0);
    sx_widget_on_change(A.program, on_program, NULL);
    form_row(f, N_("Program"), A.program);
    A.command = sx_entry_new(win, "", _("or any command, then Enter"));
    sx_widget_on_change(A.command, on_command, NULL);
    form_row(f, N_("Command"), A.command);
    form_text(f, N_("Started when you log in, top to bottom, from your home folder. Untick one to skip it "
                 "and keep it. Only what is here starts: other desktops' autostart folders are left alone."));
    form_column(f, 0);
}

static void load(SysForm *f)
{
    (void) f;
    A.editing = -1;
    clear();
    char p[1024], line[4096];
    path(p, sizeof p);
    FILE *fp = fopen(p, "r");
    if (!fp) {
        append(DEFAULT_CMD, 1);
    } else {
        while (fgets(line, sizeof line, fp)) {
            char *l = line;
            l[strcspn(l, "\r\n")] = 0;
            while (*l == ' ' || *l == '\t')
                l++;
            if (!*l || *l == '#')
                continue;
            int on = strncmp(l, "off:", 4) != 0;
            if (!on)
                for (l += 4; *l == ' ' || *l == '\t';)
                    l++;
            if (*l)
                append(l, on);
        }
        fclose(fp);
    }
    show_rows();
    fill_demand();
    G.was_on = guard_enabled();
    sx_check_set(G.on, G.was_on);
    show_list(G.was_on);
    form_show_tab(A.form, TAB);
}

static int apply(SysForm *f, char *msg, int len)
{
    (void) f;
    edit_done(1);                       /* still in its field: as typed */
    char p[1024], tmp[1100];
    path(p, sizeof p);
    snprintf(tmp, sizeof tmp, "%s", p);
    *strrchr(tmp, '/') = 0;
    mkdir(tmp, 0755);
    snprintf(tmp, sizeof tmp, "%s.new", p);
    FILE *fp = fopen(tmp, "w");
    int ok = fp != NULL;
    if (fp) {
        fprintf(fp, "# slynx autostart: one command per line, started in this order when you log in,\n"
                    "# from your home folder. A line that starts with \"off:\" is not started.\n"
                    "# slynxsys → System → Startup → At login writes this file; editing it by hand is fine too.\n");
        for (int i = 0; i < A.n; i++)
            fprintf(fp, "%s%s\n", A.on[i] ? "" : "off: ", A.cmd[i]);
        ok = fclose(fp) == 0 && rename(tmp, p) == 0;
    }
    /* on demand: ticked = allowed */
    int changed = 0, ended = 0;
    for (int i = 0; i < sx_fold_count(G.fold); i++) {
        DSvc *d = sx_fold_data(G.fold, i);
        if (!d)
            continue;
        int st = sx_fold_checked(G.fold, i) ? G_ALLOW : G_BLOCK;
        if (st != d->state)
            changed++;
        d->state = st;
    }
    int gok = !changed || guard_save(G.s, G.n, &ended);
    int on = sx_check_get(G.on), switched = on != G.was_on;
    if (gok && switched) {
        gok = guard_switch(on);
        G.was_on = on;
    }
    if ((changed || switched) && gok)
        fill_demand();
    if (!ok)
        snprintf(msg, (size_t) len, "%s", _("Couldn't write ~/.config/slynx/autostart."));
    else if (!gok)
        snprintf(msg, (size_t) len, "%s", _("Couldn't write ~/.config/slynx/on-demand."));
    else if (switched)
        snprintf(msg, (size_t) len, "%s", on ? _("On: what a package adds from now on waits for your tick.")
                                             : _("Off: slynx blocks no D-Bus service; your ticks are kept."));
    else if (changed)
        snprintf(msg, (size_t) len, _("Saved. Blocked ones can't be started any more%s."),
                 ended ? _("; the ones that ran are ended") : "");
    else
        snprintf(msg, (size_t) len, "%s", _("Saved: it starts at your next login."));
    return ok && gok;
}

const SysPage page_autostart = {
    .area = N_("System"), .name = N_("Startup"), .id = "system/autostart",
    .words = "autostart login session start startup programs dbus d-bus on demand activation services block privacy",
    .about = "What starts when you log in, top to bottom.",

    .build = build, .load = load, .apply = apply,
    .own_tabs = 1,
};
