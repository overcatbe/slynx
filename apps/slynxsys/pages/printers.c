/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* System → Printers: installed printers, default printer and print queue via CUPS CLI tools
 * (lpstat, lpoptions, lp, cancel). Heavy setup & drivers stay in CUPS's own web UI (localhost:631). */
#include "../sys.h"
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define MAX_PRINTERS 64
#define MAX_JOBS 128

enum { ST_IDLE, ST_PRINTING, ST_DISABLED, ST_OTHER };

typedef struct {
    char name[128];
    int state;
    char note[128];
} Printer;

typedef struct {
    char id[160];
    char printer[128];
    char owner[96];
    char size[32];
} Job;

static struct {
    SysForm *form;
    unsigned token;
    int installed, running, loading;
    char def[128];
    Printer p[MAX_PRINTERS];
    int np, p_sel;
    Job j[MAX_JOBS];
    int nj, j_sel;
    char p_rows[MAX_PRINTERS][280];
    const char *p_ptr[MAX_PRINTERS];
    char j_rows[MAX_JOBS][432];
    const char *j_ptr[MAX_JOBS];
    SxWidget *note, *refresh, *cups, *plist, *btn_def, *btn_test, *jlist, *btn_cancel, *btn_all;
} P;

static int digits_only(const char *s)
{
    if (!s || !*s)
        return 0;
    for (; *s; s++)
        if (!isdigit((unsigned char) *s))
            return 0;
    return 1;
}

static int safe_token(const char *s)
{
    if (!s || !*s || *s == '-')
        return 0;
    for (; *s; s++)
        if ((unsigned char) *s <= ' ' || (unsigned char) *s == 0x7f)
            return 0;
    return 1;
}

static void fmt_bytes(long long b, char *out, size_t n)
{
    if (b < 1024)
        snprintf(out, n, "%lld B", b);
    else if (b < 1024 * 1024)
        snprintf(out, n, "%.1f KB", (double) b / 1024.0);
    else
        snprintf(out, n, "%.1f MB", (double) b / (1024.0 * 1024.0));
}

static const char *state_word(int st)
{
    switch (st) {
    case ST_IDLE: return _("Idle");
    case ST_PRINTING: return _("Printing");
    case ST_DISABLED: return _("Disabled");
    default: return _("Unknown");
    }
}

static void buttons_update(void)
{
    int ok = P.installed && P.running;
    int hp = ok && P.p_sel >= 0 && P.p_sel < P.np;
    int hj = ok && P.j_sel >= 0 && P.j_sel < P.nj;
    sx_widget_disable(P.cups, !ok);
    sx_widget_disable(P.btn_def, !hp);
    sx_widget_disable(P.btn_test, !hp);
    sx_widget_disable(P.btn_cancel, !hj);
    sx_widget_disable(P.btn_all, !(ok && P.nj > 0));
}

static void fill_ui(const char *keep_p, const char *keep_j)
{
    P.p_sel = -1;
    for (int i = 0; i < P.np; i++) {
        if (*P.p[i].note)
            snprintf(P.p_rows[i], sizeof P.p_rows[0], "%s\t%s — %s", P.p[i].name, state_word(P.p[i].state), P.p[i].note);
        else
            snprintf(P.p_rows[i], sizeof P.p_rows[0], "%s\t%s", P.p[i].name, state_word(P.p[i].state));
        P.p_ptr[i] = P.p_rows[i];
        if (keep_p && *keep_p && !strcmp(P.p[i].name, keep_p))
            P.p_sel = i;
    }
    if (P.p_sel < 0 && P.np > 0)
        P.p_sel = 0;
    sx_list_set_items(P.plist, P.p_ptr, P.np, P.p_sel);
    for (int i = 0; i < P.np; i++)
        if (*P.def && !strcmp(P.p[i].name, P.def))
            sx_list_row_mark(P.plist, i, SX_MARK_STAR);

    P.j_sel = -1;
    for (int i = 0; i < P.nj; i++) {
        snprintf(P.j_rows[i], sizeof P.j_rows[0], "%s\t%s\t%s\t%s", P.j[i].id, P.j[i].printer, P.j[i].owner, P.j[i].size);
        P.j_ptr[i] = P.j_rows[i];
        if (keep_j && *keep_j && !strcmp(P.j[i].id, keep_j))
            P.j_sel = i;
    }
    sx_list_set_items(P.jlist, P.j_ptr, P.nj, P.j_sel);

    char msg[200];
    if (!P.installed)
        snprintf(msg, sizeof msg, "%s", _("CUPS is not installed."));
    else if (!P.running)
        snprintf(msg, sizeof msg, "%s", _("CUPS is not running."));
    else if (!P.np)
        snprintf(msg, sizeof msg, "%s", _("No printers configured."));
    else if (*P.def)
        snprintf(msg, sizeof msg, _("Default: %s"), P.def);
    else
        snprintf(msg, sizeof msg, "%s", _("No default printer."));
    sx_label_set(P.note, msg);
    buttons_update();
}

static void parse_lpstat(const char *out)
{
    P.running = 0;
    P.def[0] = 0;
    P.np = 0;
    P.nj = 0;
    int last_p = -1;
    char line[512];
    for (const char *p = out ? out : ""; sx_next_line(&p, line, sizeof line);) {
        if (line[0] == '\t' || line[0] == ' ') {
            if (last_p >= 0 && !*P.p[last_p].note) {
                char *t = sx_trim(line);
                if (*t && strncmp(t, "Alerts:", 7))
                    snprintf(P.p[last_p].note, sizeof P.p[0].note, "%s", t);
            }
            continue;
        }
        last_p = -1;
        if (!strcmp(line, "scheduler is running")) {
            P.running = 1;
            continue;
        }
        const char *dd = strstr(line, "default destination: ");
        if (dd) {
            char *v = sx_trim((char *) dd + strlen("default destination: "));
            if (safe_token(v))
                snprintf(P.def, sizeof P.def, "%s", v);
            continue;
        }
        if (!strncmp(line, "printer ", 8) && P.np < MAX_PRINTERS) {
            char nm[128] = "";
            if (sscanf(line + 8, "%127s", nm) == 1 && safe_token(nm)) {
                Printer *pr = &P.p[P.np];
                memset(pr, 0, sizeof *pr);
                snprintf(pr->name, sizeof pr->name, "%s", nm);
                if (strstr(line, " is idle"))
                    pr->state = ST_IDLE;
                else if (strstr(line, " now printing"))
                    pr->state = ST_PRINTING;
                else if (strstr(line, " disabled"))
                    pr->state = ST_DISABLED;
                else
                    pr->state = ST_OTHER;
                last_p = P.np++;
            }
            continue;
        }
        if (!strncmp(line, "lpstat:", 7) || !strncmp(line, "scheduler ", 10) || !strncmp(line, "no system ", 10))
            continue;
        char jid[160], owner[96], sz[32];
        if (P.nj < MAX_JOBS && sscanf(line, "%159s %95s %31s", jid, owner, sz) == 3) {
            const char *dash = strrchr(jid, '-');
            if (dash && dash > jid && digits_only(dash + 1) && digits_only(sz) && safe_token(jid)) {
                Job *j = &P.j[P.nj++];
                snprintf(j->id, sizeof j->id, "%s", jid);
                size_t pl = (size_t) (dash - jid);
                if (pl >= sizeof j->printer)
                    pl = sizeof j->printer - 1;
                memcpy(j->printer, jid, pl);
                j->printer[pl] = 0;
                snprintf(j->owner, sizeof j->owner, "%s", owner);
                fmt_bytes(strtoll(sz, NULL, 10), j->size, sizeof j->size);
            }
        }
    }
}

static void refresh_done(SxApp *app, int code, const char *out, void *data)
{
    (void) app; (void) code; (void) data;
    P.loading = 0;
    if (!sys_form_is(P.form, P.token))
        return;
    char kp[128] = "", kj[160] = "";
    if (P.p_sel >= 0 && P.p_sel < P.np)
        snprintf(kp, sizeof kp, "%s", P.p[P.p_sel].name);
    if (P.j_sel >= 0 && P.j_sel < P.nj)
        snprintf(kj, sizeof kj, "%s", P.j[P.j_sel].id);
    parse_lpstat(out);
    fill_ui(kp, kj);
}

static void reload(void)
{
    P.installed = sx_in_path("lpstat");
    if (!P.installed) {
        P.running = P.np = P.nj = 0;
        P.def[0] = 0;
        fill_ui(NULL, NULL);
        return;
    }
    if (P.loading)
        return;
    char *argv[] = { "env", "LC_ALL=C", "lpstat", "-r", "-d", "-p", "-o", NULL };
    if (sx_run_async(form_window(P.form)->app, argv, NULL, NULL, SX_RUN_STDERR, refresh_done, NULL) >= 0)
        P.loading = 1;
}

static void action_done(SxApp *app, int code, const char *out, void *data)
{
    (void) app; (void) out;
    const char *ok_msg = data;
    if (!sys_form_is(P.form, P.token))
        return;
    sys_status(code == 0 ? ok_msg : _("Could not reach CUPS."));
    reload();
}

static void on_refresh(SxWidget *w, void *d)
{
    (void) w; (void) d;
    reload();
}

static void on_cups(SxWidget *w, void *d)
{
    (void) w; (void) d;
    char *argv[] = { "xdg-open", "http://localhost:631", NULL };
    sys_spawn(argv);
}

static void on_default(SxWidget *w, void *d)
{
    (void) w; (void) d;
    if (P.p_sel < 0 || P.p_sel >= P.np || !safe_token(P.p[P.p_sel].name))
        return;
    char *argv[] = { "lpoptions", "-d", P.p[P.p_sel].name, NULL };
    sx_run_async(form_window(P.form)->app, argv, NULL, NULL, SX_RUN_QUIET, action_done, _("Default printer set."));
}

static void on_test(SxWidget *w, void *d)
{
    (void) w; (void) d;
    if (P.p_sel < 0 || P.p_sel >= P.np || !safe_token(P.p[P.p_sel].name))
        return;
    static const char *TEST = "/usr/share/cups/data/testprint";
    if (access(TEST, R_OK) == 0) {
        char *argv[] = { "lp", "-d", P.p[P.p_sel].name, (char *) TEST, NULL };
        sx_run_async(form_window(P.form)->app, argv, NULL, NULL, SX_RUN_QUIET, action_done, _("Test page sent."));
    } else {
        char body[256];
        snprintf(body, sizeof body, "slynx test page\nPrinter: %s\n", P.p[P.p_sel].name);
        char *argv[] = { "lp", "-d", P.p[P.p_sel].name, "-t", "slynx test page", NULL };
        sx_run_async(form_window(P.form)->app, argv, body, NULL, SX_RUN_QUIET, action_done, _("Test page sent."));
    }
}

static void on_cancel(SxWidget *w, void *d)
{
    (void) w; (void) d;
    if (P.j_sel < 0 || P.j_sel >= P.nj || !safe_token(P.j[P.j_sel].id))
        return;
    char *argv[] = { "cancel", P.j[P.j_sel].id, NULL };
    sx_run_async(form_window(P.form)->app, argv, NULL, NULL, SX_RUN_QUIET, action_done, _("Job cancelled."));
}

static void on_cancel_all(SxWidget *w, void *d)
{
    (void) w; (void) d;
    if (P.nj <= 0)
        return;
    char *argv[] = { "cancel", "-a", NULL };
    sx_run_async(form_window(P.form)->app, argv, NULL, NULL, SX_RUN_QUIET, action_done, _("All jobs cancelled."));
}

static void on_pick_p(SxWidget *w, void *d)
{
    (void) d;
    P.p_sel = sx_list_get(w);
    buttons_update();
}

static void on_pick_j(SxWidget *w, void *d)
{
    (void) d;
    P.j_sel = sx_list_get(w);
    buttons_update();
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
    P.p_sel = P.j_sel = -1;
    form_full_width(f);

    P.note = sx_label_new(win, "", SX_LABEL_DIM);
    P.refresh = sx_button_new(win, _("Refresh"), SX_BUTTON_NORMAL);
    P.cups = sx_button_new(win, _("Open CUPS"), SX_BUTTON_NORMAL);
    sx_widget_on_change(P.refresh, on_refresh, NULL);
    sx_widget_on_change(P.cups, on_cups, NULL);
    SxWidget *top[] = { P.refresh, P.cups };
    form_item(f, P.note, top, 2);

    form_heading(f, N_("Printers"));
    P.plist = sx_list_new(win, NULL, 0, -1);
    static const char *const PHEAD[] = { N_("Printer"), N_("State") };
    sx_list_headers(P.plist, PHEAD, 2);
    sx_widget_on_change(P.plist, on_pick_p, NULL);
    form_fill(f, P.plist, 110, 0);
    P.btn_def = sx_button_new(win, _("Set as default"), SX_BUTTON_ACCENT);
    P.btn_test = sx_button_new(win, _("Print test page"), SX_BUTTON_NORMAL);
    sx_widget_on_change(P.btn_def, on_default, NULL);
    sx_widget_on_change(P.btn_test, on_test, NULL);
    SxWidget *pbtns[] = { P.btn_def, P.btn_test };
    form_line_left(f, pbtns, 2);

    form_heading(f, N_("Print queue"));
    P.jlist = sx_list_new(win, NULL, 0, -1);
    static const char *const JHEAD[] = { N_("Job"), N_("Printer"), N_("Owner"), N_("Size") };
    sx_list_headers(P.jlist, JHEAD, 4);
    sx_widget_on_change(P.jlist, on_pick_j, NULL);
    form_fill(f, P.jlist, 110, 0);
    P.btn_cancel = sx_button_new(win, _("Cancel job"), SX_BUTTON_NORMAL);
    P.btn_all = sx_button_new(win, _("Cancel all"), SX_BUTTON_NORMAL);
    sx_widget_on_change(P.btn_cancel, on_cancel, NULL);
    sx_widget_on_change(P.btn_all, on_cancel_all, NULL);
    SxWidget *jbtns[] = { P.btn_cancel, P.btn_all };
    form_line_left(f, jbtns, 2);

    buttons_update();
}

const SysPage page_printers = {
    .area = N_("System"), .name = N_("Printers"), .id = "system/printers",
    .words = "printers print cups queue job lpstat default paper",
    .about = N_("Installed printers, default printer and print queue (CUPS)."),
    .build = build, .load = load,
    .wide = 1,
};
