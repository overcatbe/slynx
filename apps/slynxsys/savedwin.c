/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* Saved passwords, in a window of its own (from Security → Passwords & keyring): one program's at
 * a time (savedpw.c finds which have any), a table to sort and search, each one shown or copied,
 * and Export… into Documents as a CSV other browsers import. Read only: nothing goes back into the
 * programs. The passwords are wiped when the window goes. */
#include "sys.h"
#include "savedpw.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

enum { G_PRIMARY = 1 };
enum { A_SHOW, A_COPY, A_USER, N_ACTS };
static const char *const A_ICON[N_ACTS] = { "view-reveal", "dialog-password", "avatar-default" };
static const char *const A_TIP[N_ACTS] = { N_("Show"), N_("Copy password"), N_("Copy user") };

static struct {
    SysDialog *d;
    SavedSource src[SAVED_SOURCES];
    int n_src, cur;
    const char *src_names[SAVED_SOURCES];
    SavedLogin *all;
    int n;
    unsigned char *shown;           /* its password shown */
    int idx[SAVED_MAX], n_rows;
    char (*text)[1100];
    const char *rows[SAVED_MAX];
    int sort_col, sort_desc;
    SxWidget *pick, *primary, *search, *list;
} W = { .sort_col = -1 };

static void wipe(void)
{
    if (W.all) {
        saved_wipe(W.all, SAVED_MAX);
        free(W.all);
    }
    if (W.text) {
        explicit_bzero(W.text, sizeof *W.text * SAVED_MAX);
        free(W.text);
    }
    free(W.shown);
    W.all = NULL, W.text = NULL, W.shown = NULL;
    W.n = W.n_rows = 0;
}

static void gone(SysDialog *d, void *data)
{
    (void) d; (void) data;
    wipe();
    W.d = NULL;
}

static int by_column(const void *a, const void *b)
{
    const SavedLogin *x = &W.all[*(const int *) a], *y = &W.all[*(const int *) b];
    int r = W.sort_col == 1 ? strcasecmp(x->user, y->user)
          : W.sort_col == 2 ? strcmp(x->password, y->password)
          : W.sort_col == 3 ? (x->used > y->used) - (x->used < y->used)
          : strcasecmp(x->site, y->site);
    if (W.sort_desc)
        r = -r;
    return r ? r : strcasecmp(x->site, y->site);
}

static void fill(void)
{
    if (!W.list)
        return;
    const char *q = sx_entry_get(W.search);
    W.n_rows = 0;
    for (int i = 0; i < W.n; i++)
        if (!*q || sx_fold_contains(W.all[i].site, q) || sx_fold_contains(W.all[i].user, q))
            W.idx[W.n_rows++] = i;
    qsort(W.idx, (size_t) W.n_rows, sizeof *W.idx, by_column);
    for (int k = 0; k < W.n_rows; k++) {
        const SavedLogin *l = &W.all[W.idx[k]];
        char when[32] = "";
        if (l->used)
            strftime(when, sizeof when, "%e %b %Y", localtime(&l->used));
        snprintf(W.text[k], sizeof W.text[0], "%.300s\t%.250s\t%.500s\t%s", l->site, l->user,
                 W.shown[W.idx[k]] ? l->password : "••••••••", when + (when[0] == ' '));
        W.rows[k] = W.text[k];
    }
    sx_list_set_items(W.list, W.rows, W.n_rows, -1);
    for (int k = 0; k < W.n_rows; k++)
        sx_list_row_actions(W.list, k, A_ICON, A_TIP, N_ACTS);
}

/* the program picked: its logins read (with its primary password, if it asked for one) */
static void load(const char *primary)
{
    wipe();
    W.all = calloc(SAVED_MAX, sizeof *W.all);
    W.text = calloc(SAVED_MAX, sizeof *W.text);
    W.shown = calloc(SAVED_MAX, 1);
    if (!W.all || !W.text || !W.shown)
        return;
    char msg[300] = "";
    int r = W.cur < W.n_src ? saved_read(&W.src[W.cur], primary, W.all, SAVED_MAX, &W.n, msg, sizeof msg) : 0;
    form_show_group(sys_dialog_form(W.d), G_PRIMARY, r < 0);
    sys_dialog_status(W.d, msg);
    fill();
    sx_window_relayout(form_window(sys_dialog_form(W.d)));
}

static void on_pick(SxWidget *w, void *data)
{
    (void) data;
    W.cur = sx_dropdown_get(w);
    sx_entry_set(W.primary, "");
    load("");
}

static void on_primary(SxWidget *w, void *data)
{
    (void) w; (void) data;
    char pw[256];
    snprintf(pw, sizeof pw, "%s", sx_entry_get(W.primary));
    sx_entry_set(W.primary, "");
    load(pw);
    explicit_bzero(pw, sizeof pw);
}

static void on_search(SxWidget *w, void *data)
{
    (void) w; (void) data;
    fill();
}

static void on_sort(SxWidget *w, int col, int desc, void *data)
{
    (void) w; (void) data;
    W.sort_col = col;
    W.sort_desc = desc;
    fill();
}

static void on_action(SxWidget *w, int row, int act, void *data)
{
    (void) w; (void) data;
    if (row < 0 || row >= W.n_rows)
        return;
    int i = W.idx[row];
    if (act == A_SHOW) {
        W.shown[i] = !W.shown[i];
        fill();
    } else {
        sx_clip_set(sys_app(), act == A_COPY ? W.all[i].password : W.all[i].user, act == A_COPY ? 45000 : 0);
        sys_dialog_status(W.d, act == A_COPY ? _("Copied: gone from the clipboard in 45 seconds.") : _("Copied."));
    }
}

static void on_close(SxWidget *w, void *data)
{
    (void) w;
    sys_dialog_close(data);
}

/* the Documents folder (user-dirs), else home: no folder is made */
static void documents(char *out, size_t n)
{
    const char *h = getenv("HOME"), *x = getenv("XDG_CONFIG_HOME");
    char p[700], l[500];
    snprintf(out, n, "%s/Documents", h ? h : ".");
    if (x && *x)
        snprintf(p, sizeof p, "%s/user-dirs.dirs", x);
    else
        snprintf(p, sizeof p, "%s/.config/user-dirs.dirs", h ? h : ".");
    FILE *f = fopen(p, "r");
    while (f && fgets(l, sizeof l, f)) {
        if (strncmp(l, "XDG_DOCUMENTS_DIR=\"", 19))
            continue;
        char *v = l + 19;
        v[strcspn(v, "\"")] = 0;
        if (!strncmp(v, "$HOME", 5))
            snprintf(out, n, "%s%s", h ? h : "", v + 5);
        else if (*v == '/')
            snprintf(out, n, "%s", v);
        break;
    }
    if (f)
        fclose(f);
    struct stat st;
    if (stat(out, &st) != 0 || !S_ISDIR(st.st_mode))
        snprintf(out, n, "%s", h ? h : ".");
}

static void on_export(SxWidget *w, void *data)
{
    (void) w; (void) data;
    if (!W.n) {
        sys_dialog_status(W.d, _("Nothing to export."));
        return;
    }
    char dir[600], name[120], path[900], day[16];
    documents(dir, sizeof dir);
    time_t now = time(NULL);
    strftime(day, sizeof day, "%Y-%m-%d", localtime(&now));
    snprintf(name, sizeof name, "%s", W.src[W.cur].name);
    for (char *c = name; *c; c++)          /* "Thunderbird · default" → a plain file name */
        if (*c == '/' || (unsigned char) *c >= 0x80)
            *c = ' ';
    int k = 1;
    do
        snprintf(path, sizeof path, k == 1 ? "%s/Saved passwords %s %s.csv" : "%s/Saved passwords %s %s (%d).csv", dir,
                 name, day, k);
    while (access(path, F_OK) == 0 && ++k < 100);
    char msg[1000];
    snprintf(msg, sizeof msg, saved_write_csv(path, W.all, W.n) ? _("Saved: %s") : _("Couldn't write %s."), path);
    sys_dialog_status(W.d, msg);
}

void saved_window_open(void)
{
    if (W.d) {
        sys_dialog_raise(W.d);
        return;
    }
    W.n_src = saved_sources(W.src, SAVED_SOURCES);
    for (int i = 0; i < W.n_src; i++)
        W.src_names[i] = W.src[i].name;
    W.cur = 0;
    W.d = sys_dialog_new(N_("Saved passwords"), "", 1100, 760, gone, NULL);
    if (!W.d)
        return;
    SysForm *f = sys_dialog_form(W.d);
    SxWindow *win = form_window(f);
    form_full_width(f);
    W.pick = sx_dropdown_new(win, W.src_names, W.n_src, 0);
    sx_widget_on_change(W.pick, on_pick, NULL);
    form_row(f, N_("From"), W.pick);
    form_group(f, G_PRIMARY);
    W.primary = sx_entry_new(win, "", _("its primary password, then Enter"));
    sx_entry_secret(W.primary, 1);
    sx_widget_on_change(W.primary, on_primary, NULL);
    form_row(f, N_("Primary password"), W.primary);
    form_group(f, 0);
    W.search = sx_entry_new(win, "", _("Find… (a site, a user)"));
    sx_entry_search(W.search, 1);
    sx_entry_live(W.search, 1);
    sx_widget_on_change(W.search, on_search, NULL);
    form_wide(f, W.search);
    W.list = sx_list_new(win, NULL, 0, -1);
    static const char *const HEAD[] = { N_("Site"), N_("User"), N_("Password"), N_("Last used") };
    sx_list_headers(W.list, HEAD, 4);
    sx_list_on_sort(W.list, on_sort, NULL);
    sx_list_on_action(W.list, on_action, NULL);
    form_grow(f, W.list, 300);
    sys_dialog_button(W.d, _("Close"), SX_BUTTON_NORMAL, on_close);
    sys_dialog_button(W.d, _("Export…"), SX_BUTTON_NORMAL, on_export);
    load("");
    sys_dialog_ready(W.d);
}
