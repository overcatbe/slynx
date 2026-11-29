/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* Passwords: Import and Export, in windows of their own (from Security → Passwords & keyring).
 *
 *   Import   from Chromium itself (its passwords, opened with its key from the keyring; nothing
 *            unencrypted on the disk) or from a CSV export (Chromium, Firefox, Bitwarden …): a list
 *            by type with ticks (the ones the store has already unticked), then the ticked ones in;
 *            a CSV is shredded afterwards if you say so
 *   Export   every entry into a CSV (Chromium's columns, Firefox and AIcove read it too): GnuPG asks
 *            for the passphrase once; a clear warning, and Shred it when you're done with the file */
#include "sys.h"
#include "passio.h"
#include "passdlg.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ---- import ---- */
typedef struct {
    SysDialog *d;
    void (*done)(void);
    PassItem *items;
    int n, csv;
    SxWidget *src_chromium, *src_csv, *path, *read, *fold, *shred;
} Imp;

static void imp_gone(SysDialog *d, void *data)
{
    (void) d;
    Imp *im = data;
    passio_wipe(im->items, PASSIO_MAX);
    free(im->items);
    free(im);
}

static void on_close(SxWidget *w, void *data)
{
    (void) w;
    sys_dialog_close(data);
}

static void imp_read(Imp *im)
{
    char msg[300];
    im->csv = sx_check_get(im->src_csv);
    passio_wipe(im->items, PASSIO_MAX);
    int ok = im->csv ? passio_read_csv(sx_entry_get(im->path), im->items, PASSIO_MAX, &im->n, msg, sizeof msg)
                     : passio_read_chromium(im->items, PASSIO_MAX, &im->n, msg, sizeof msg);
    sx_fold_clear(im->fold);
    if (!ok) {
        im->n = 0;
        sys_dialog_status(im->d, msg);
        return;
    }
    /* by type, as the store has them; one section per type, in order of the first one found */
    char types[32][32];
    int sec[32], n_types = 0, already = 0;
    for (int i = 0; i < im->n; i++) {
        char t[32];
        snprintf(t, sizeof t, "%.*s", (int) strcspn(im->items[i].name, "/"), im->items[i].name);
        int k = -1;
        for (int j = 0; j < n_types; j++)
            if (!strcmp(types[j], t))
                k = j;
        if (k < 0 && n_types < 32) {
            snprintf(types[n_types], sizeof types[0], "%s", t);
            sec[n_types] = sx_fold_section(im->fold, t);
            k = n_types++;
        }
        char label[320];
        snprintf(label, sizeof label, "%s%s", im->items[i].name + strlen(t) + 1,
                 im->items[i].exists ? _("   (in the store already)") : "");
        sx_fold_item(im->fold, sec[k < 0 ? 0 : k], label, im->items[i].take, &im->items[i]);
        already += im->items[i].exists;
    }
    char s[400];
    /* TRANSLATORS: the first %s is the line before (how many logins were read), %d how many of them the store has */
    snprintf(s, sizeof s, ngettext("%s %d are in the store already (not ticked).",
                                   "%s %d are in the store already (not ticked).", (unsigned long) already), msg, already);
    sys_dialog_status(im->d, s);
}

static void on_imp_read(SxWidget *w, void *data)
{
    (void) w;
    imp_read(sys_dialog_data(data));
}

static void on_imp_source(SxWidget *w, void *data)
{
    Imp *im = data;
    sx_widget_disable(im->path, w == im->src_chromium ? sx_check_get(w) : !sx_check_get(w));
    sx_widget_disable(im->shred, sx_check_get(im->src_chromium));
}

static void on_imp_go(SxWidget *w, void *data)
{
    (void) w;
    Imp *im = sys_dialog_data(data);
    for (int i = 0; i < sx_fold_count(im->fold); i++) {
        PassItem *it = sx_fold_data(im->fold, i);
        if (it)
            it->take = sx_fold_checked(im->fold, i);
    }
    char msg[300];
    int n = passio_import(im->items, im->n, msg, sizeof msg);
    if (n && im->csv && sx_check_get(im->shred)) {
        char m2[400];
        snprintf(m2, sizeof m2, "%s %s", msg, passio_shred(sx_entry_get(im->path)) ? _("The CSV is shredded.") :
                                                                                    _("The CSV couldn't be shredded."));
        snprintf(msg, sizeof msg, "%.299s", m2);
    }
    sys_dialog_status(im->d, msg);
    if (n && im->done)
        im->done();                     /* the page lists them */
    if (n)
        imp_read(im);                   /* now they're "in the store already" */
}

void pass_import_open(void (*done)(void))
{
    Imp *im = calloc(1, sizeof *im);
    im->done = done;
    im->items = calloc(PASSIO_MAX, sizeof *im->items);
    const char *about = N_("Logins into your store: from Chromium itself (opened with its key from the keyring, "
                           "nothing unencrypted on the disk), or from a CSV a browser or password manager exported.");
    im->d = sys_dialog_new(_("Import passwords"), about, 760, 760, imp_gone, im);
    if (!im->d) {
        free(im->items);
        free(im);
        return;
    }
    SysForm *f = sys_dialog_form(im->d);
    SxWindow *win = form_window(f);
    form_text(f, about);
    im->src_chromium = sx_radio_new(win, _("From Chromium"), 1, 1);
    im->src_csv = sx_radio_new(win, _("From a CSV file"), 1, 0);
    SxWidget *src[] = { im->src_chromium, im->src_csv };
    form_line(f, NULL, src, 2);
    im->path = sx_entry_new(win, "~/Downloads/Chromium Passwords.csv", _("the exported file"));
    sx_entry_chars(im->path, 40);
    sx_widget_disable(im->path, 1);
    form_row(f, N_("File"), im->path);
    im->shred = sx_check_new(win, _("Shred the CSV after importing (it holds every password unencrypted)"), 1);
    sx_widget_disable(im->shred, 1);
    form_row(f, NULL, im->shred);
    sx_widget_on_change(im->src_chromium, on_imp_source, im);
    sx_widget_on_change(im->src_csv, on_imp_source, im);
    im->read = sys_dialog_button(im->d, _("Close"), SX_BUTTON_NORMAL, on_close);
    sys_dialog_button(im->d, _("Import ticked"), SX_BUTTON_ACCENT, on_imp_go);
    sys_dialog_button(im->d, _("Read"), SX_BUTTON_NORMAL, on_imp_read);
    im->fold = sx_fold_new(win);
    form_fill(f, im->fold, 300, 20);
    sys_dialog_ready(im->d);
}

/* ---- export ---- */
typedef struct {
    SysDialog *d;
    SxApp *app;
    char (*names)[256];
    int n, at;
    PassItem *items;
    SxWidget *path, *go, *shred;
    int running;
} Exp;

static void exp_gone(SysDialog *d, void *data)
{
    (void) d;
    Exp *ex = data;
    if (ex->running)
        return;                         /* gpg still working: freed when it ends (exp_next) */
    passio_wipe(ex->items, PASSIO_MAX);
    free(ex->items);
    free(ex->names);
    free(ex);
}

static void exp_next(int ok, const char *out, void *data);

static void exp_step(Exp *ex)
{
    while (ex->at < ex->n) {
        if (pass_decrypt(ex->app, ex->names[ex->at], exp_next, ex))
            return;
        ex->at++;                       /* couldn't even start: on */
    }
    /* all opened: the file */
    ex->running = 0;
    char msg[400];
    passio_write_csv(sx_entry_get(ex->path), ex->items, ex->n, msg, sizeof msg);
    passio_wipe(ex->items, PASSIO_MAX);
    sys_dialog_status(ex->d, msg);
    sx_widget_disable(ex->go, 0);
    sx_widget_disable(ex->shred, 0);
}

static void exp_next(int ok, const char *out, void *data)
{
    Exp *ex = data;
    PassItem *it = &ex->items[ex->at];
    snprintf(it->name, sizeof it->name, "%s", ex->names[ex->at]);
    if (ok)
        pass_parse(out, &it->e);
    ex->at++;
    if (ex->at % 20 == 0) {
        char s[100];
        snprintf(s, sizeof s, _("Opening … %d of %d"), ex->at, ex->n);
        sys_dialog_status(ex->d, s);
    }
    exp_step(ex);
}

static void on_exp_go(SxWidget *w, void *data)
{
    (void) w;
    Exp *ex = sys_dialog_data(data);
    if (ex->running)
        return;
    ex->n = pass_list(ex->names, PASS_MAX);
    ex->at = 0;
    ex->running = 1;
    sx_widget_disable(ex->go, 1);
    sys_dialog_status(ex->d, _("Opening every entry … (GnuPG asks for your passphrase once)"));
    exp_step(ex);
}

static void on_exp_shred(SxWidget *w, void *data)
{
    (void) w;
    Exp *ex = sys_dialog_data(data);
    sys_dialog_status(ex->d, passio_shred(sx_entry_get(ex->path)) ? _("Shredded: the file is gone.")
                                                                   : _("Couldn't shred it (is it there?)."));
}

void pass_export_open(void)
{
    Exp *ex = calloc(1, sizeof *ex);
    ex->app = sys_app();
    ex->names = calloc(PASS_MAX, sizeof *ex->names);
    ex->items = calloc(PASSIO_MAX, sizeof *ex->items);
    const char *about = N_("Every entry into one CSV file, as Chromium, Firefox and AIcove read it. The file holds "
                           "every password UNENCRYPTED: import it where you need it, then Shred it.");
    ex->d = sys_dialog_new(_("Export passwords"), about, 640, 330, exp_gone, ex);
    if (!ex->d) {
        free(ex->items);
        free(ex->names);
        free(ex);
        return;
    }
    SysForm *f = sys_dialog_form(ex->d);
    SxWindow *win = form_window(f);
    form_text(f, about);
    ex->path = sx_entry_new(win, "~/passwords-export.csv", _("where the file goes"));
    sx_entry_chars(ex->path, 36);
    form_row(f, N_("File"), ex->path);
    sys_dialog_button(ex->d, _("Close"), SX_BUTTON_NORMAL, on_close);
    ex->go = sys_dialog_button(ex->d, _("Export"), SX_BUTTON_ACCENT, on_exp_go);
    ex->shred = sys_dialog_button(ex->d, _("Shred it"), SX_BUTTON_DANGER, on_exp_shred);
    sx_widget_disable(ex->shred, 1);
    sys_dialog_ready(ex->d);
}
