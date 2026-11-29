/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* Security → Passwords & keyring: the password store (pass's layout, shared with AIcove).
 *
 * The list is every entry ("web/example.com"), found as you type, the whole width. Each row has
 * its icons: show, copy the password (on the clipboard for 45 seconds, then it
 * goes again), copy the user, edit, delete (asks first). Show and Edit open a window of their own
 * next to the row (nothing under the list: with many entries it was out of sight); GnuPG may ask
 * for the passphrase first, in its own window. New… opens the same window as Edit, empty. Save
 * encrypts it for the store's key and commits it; Sync pulls and pushes the store's git.
 *
 * Nothing here keeps a password longer than it is needed: closing the Show window, choosing
 * another entry or saving wipes it. ../pass.c does the store's work. */
#include "../sys.h"
#include "../pass.h"
#include "../passdlg.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CLIP_MS 45000

enum { G_NOSTORE = 1, G_STORE };

static const char *const TYPES[] = { "web", "mail", "social", "shopping", "finance", "gov", "games", "media",
                                     "app", "wifi", "pc", "server", "db", "vpn", "crypto", "other" };
#define N_TYPES ((int) (sizeof TYPES / sizeof TYPES[0]))

static struct {
    SysForm *form;
    char (*all)[256];               /* every entry */
    int n_all;
    const char **shown;             /* what the search lets through */
    int n_shown;
    char picked[256];               /* the chosen one ("" none) */
    PassEntry e;                    /* the chosen one, decrypted ("" password: not yet) */
    int open, busy;
    SxWidget *search, *list, *sync, *add;
    /* the Show window: the chosen one, decrypted */
    SysDialog *view;
    SxWidget *pw, *pw_show, *user, *url, *notes, *v_copy, *v_user, *v_edit;
    /* the Edit window (New… too) */
    SysDialog *edit;
    SxWidget *e_type, *e_name, *e_pw, *e_gen, *e_user, *e_url, *e_notes, *e_save, *e_cancel;
    int editing_new;
    unsigned token;                 /* form_token: still this page? (sys_form_is) */
} P;

/* a row's icons, left to right */
enum { A_SHOW, A_COPY, A_COPY_USER, A_EDIT, A_DELETE, N_ACTS };
static const char *const ACT_ICON[N_ACTS] = { "view-reveal", "dialog-password", "avatar-default", "document-edit",
                                               "edit-delete" };
static const char *const ACT_TIP[N_ACTS] = { N_("Show"), N_("Copy password"), N_("Copy user"), N_("Edit"), N_("Delete") };

static void wipe_entry(void)
{
    explicit_bzero(&P.e, sizeof P.e);
    P.open = 0;
}

static void filter(void)
{
    const char *q = sx_entry_get(P.search);
    P.n_shown = 0;
    for (int i = 0; i < P.n_all; i++)
        if (!*q || sx_fold_contains(P.all[i], q))
            P.shown[P.n_shown++] = P.all[i];
    int sel = -1;
    for (int i = 0; i < P.n_shown; i++)
        if (!strcmp(P.shown[i], P.picked))
            sel = i;
    sx_list_set_items(P.list, P.shown, P.n_shown, sel);
    for (int i = 0; i < P.n_shown; i++)
        sx_list_row_actions(P.list, i, ACT_ICON, ACT_TIP, N_ACTS);
}

static void reload(void)
{
    if (!P.all) {
        P.all = calloc(PASS_MAX, sizeof *P.all);
        P.shown = calloc(PASS_MAX, sizeof *P.shown);
    }
    P.n_all = pass_list(P.all, PASS_MAX);
    filter();
}

/* the Show window, filled from the decrypted entry (dots until "Hide" is switched off) */
static void show_picked(void)
{
    if (!P.view || !P.open)
        return;
    sx_label_set(P.user, *P.e.user ? P.e.user : "—");
    sx_label_set(P.url, *P.e.url ? P.e.url : "—");
    sx_textbox_set(P.notes, P.e.notes);
    char dots[64];
    int n = (int) strlen(P.e.password);
    if (n > 20)
        n = 20;
    for (int i = 0; i < n; i++)
        memcpy(dots + 3 * i, "•", 3);
    dots[3 * n] = 0;
    sx_label_set(P.pw, sx_check_get(P.pw_show) ? dots : P.e.password);
    /* the line was measured with the old text: lay it out again, or "Hide" sits on the password */
    sx_window_relayout(form_window(sys_dialog_form(P.view)));
}

static void decrypted(int ok, const char *out, void *data)
{
    void (*then)(void) = (void (*)(void)) data;
    P.busy = 0;
    if (!ok) {
        sys_status(_("GnuPG couldn't open it (the passphrase was wrong, or the window was closed)."));
        show_picked();
        return;
    }
    pass_parse(out, &P.e);
    P.open = 1;
    sys_status("");
    show_picked();
    if (then)
        then();
}

static void open_then(void (*then)(void))
{
    if (P.open) {
        if (then)
            then();
        return;
    }
    if (P.busy)
        return;
    P.busy = 1;
    sys_status(_("Opening … (GnuPG may ask for your passphrase)"));
    if (!pass_decrypt(form_window(P.form)->app, P.picked, decrypted, (void *) then)) {
        P.busy = 0;
        sys_status(_("Couldn't start gpg."));
    }
    show_picked();
}

static void do_copy(void)
{
    sx_clip_set(form_window(P.form)->app, P.e.password, CLIP_MS);
    sys_status(_("The password is on the clipboard for 45 seconds."));
}

static void do_copy_user(void)
{
    sx_clip_set(form_window(P.form)->app, P.e.user, 0);
    sys_status(*P.e.user ? _("The user name is on the clipboard.") : _("This one has no user name."));
}

/* ---- the Show window ---- */
static void do_copy(void);
static void do_copy_user(void);
static void do_edit(void);

static void view_gone(SysDialog *d, void *data)
{
    (void) d; (void) data;
    P.view = NULL;
    if (sys_form_is(P.form, P.token))
        wipe_entry();                   /* closed: the decrypted entry is forgotten */
}

static void view_button(SxWidget *w, void *data)
{
    (void) data;
    if (w == P.v_copy)
        do_copy();
    else if (w == P.v_user)
        do_copy_user();
    else if (w == P.v_edit)
        do_edit();
}

static void on_pw_show(SxWidget *w, void *data)
{
    (void) w; (void) data;
    show_picked();
}

static void open_view(void)
{
    if (P.view) {
        sys_dialog_close(P.view);       /* another entry's: this one's instead */
        P.view = NULL;
    }
    P.view = sys_dialog_new(P.picked, "", 640, 440, view_gone, NULL);
    if (!P.view)
        return;
    SysForm *f = sys_dialog_form(P.view);
    SxWindow *win = form_window(f);
    P.pw = sx_label_new(win, "", SX_LABEL_NORMAL);
    P.pw_show = sx_toggle_new(win, _("Hide"), 1);    /* dots first: nobody behind you reads it */
    sx_widget_on_change(P.pw_show, on_pw_show, NULL);
    SxWidget *pl[] = { P.pw, P.pw_show };
    form_line(f, N_("Password"), pl, 2);
    P.user = sx_label_new(win, "", SX_LABEL_NORMAL);
    form_row(f, N_("User"), P.user);
    P.url = sx_label_new(win, "", SX_LABEL_NORMAL);
    form_row(f, N_("Address"), P.url);
    P.notes = sx_textbox_new(win, "", 4);
    form_row(f, N_("Notes"), P.notes);
    P.v_copy = sys_dialog_button(P.view, _("Copy password"), SX_BUTTON_ACCENT, view_button);
    P.v_user = sys_dialog_button(P.view, _("Copy user"), SX_BUTTON_NORMAL, view_button);
    P.v_edit = sys_dialog_button(P.view, _("Edit"), SX_BUTTON_NORMAL, view_button);
    sys_dialog_ready(P.view);
    sys_dialog_near_pointer(P.view);
    show_picked();
}

static void do_show(void)
{
    open_view();
}

/* ---- the Edit window: New… and Edit ---- */
static void edit_gone(SysDialog *d, void *data)
{
    (void) d; (void) data;
    P.edit = NULL;
}

static void close_edit(void)
{
    if (P.edit) {
        sx_entry_set(P.e_pw, "");
        sys_dialog_close(P.edit);
        P.edit = NULL;
    }
}

static void saved(int ok, const char *out, void *data)
{
    char *name = data;
    if (!sys_form_is(P.form, P.token)) {
        free(name);
        return;
    }
    if (ok) {
        char msg[300];
        snprintf(msg, sizeof msg, _("%s saved."), name);
        sys_status(msg);
        snprintf(P.picked, sizeof P.picked, "%s", name);
        wipe_entry();
        if (P.view)
            sys_dialog_close(P.view);
        close_edit();
        reload();
    } else {
        char msg[400];
        snprintf(msg, sizeof msg, _("Not saved: %.300s"), *out ? out : _("gpg failed"));
        if (P.edit)
            sys_dialog_status(P.edit, msg);
        else
            sys_status(msg);
    }
    free(name);
}

static void edit_say(const char *text)
{
    if (P.edit)
        sys_dialog_status(P.edit, text);
}

static void on_edit_button(SxWidget *w, void *data)
{
    (void) data;
    if (w == P.e_gen) {
        char g[32];
        pass_generate(g, 20);
        sx_entry_set(P.e_pw, g);
        sx_entry_secret(P.e_pw, 0);     /* a new one: shown, to see it came */
        explicit_bzero(g, sizeof g);
        return;
    }
    if (w == P.e_cancel) {
        close_edit();
        return;
    }
    char name[300];
    snprintf(name, sizeof name, "%s/%s", TYPES[sx_dropdown_get(P.e_type)], sx_entry_get(P.e_name));
    if (!*sx_entry_get(P.e_name) || !pass_valid_name(name)) {
        edit_say(_("A name: letters, digits, . _ @ + - and spaces (a / makes a folder)."));
        return;
    }
    if (!*sx_entry_get(P.e_pw)) {
        edit_say(_("It needs a password (Generate makes one)."));
        return;
    }
    if (P.editing_new)
        for (int i = 0; i < P.n_all; i++)
            if (!strcmp(P.all[i], name)) {
                edit_say(_("There is one with that name already: Edit that one."));
                return;
            }
    PassEntry e;
    memset(&e, 0, sizeof e);
    snprintf(e.password, sizeof e.password, "%s", sx_entry_get(P.e_pw));
    snprintf(e.user, sizeof e.user, "%s", sx_entry_get(P.e_user));
    snprintf(e.url, sizeof e.url, "%s", sx_entry_get(P.e_url));
    snprintf(e.notes, sizeof e.notes, "%s", sx_textbox_get(P.e_notes));
    /* renamed: the old one goes once the new one is saved */
    if (!P.editing_new && strcmp(name, P.picked)) {
        char msg[300];
        pass_remove(P.picked, msg, sizeof msg);
    }
    if (!pass_save(form_window(P.form)->app, name, &e, saved, strdup(name)))
        edit_say(_("Couldn't start gpg."));
    else
        edit_say(_("Saving …"));
    explicit_bzero(&e, sizeof e);
}

static void edit_fields(int is_new)
{
    close_edit();
    P.editing_new = is_new;
    char title[300];
    snprintf(title, sizeof title, is_new ? _("New password") : _("Edit %s"), P.picked);
    P.edit = sys_dialog_new(title, "", 680, 560, edit_gone, NULL);
    if (!P.edit)
        return;
    SysForm *f = sys_dialog_form(P.edit);
    SxWindow *win = form_window(f);
    P.e_type = sx_dropdown_new(win, TYPES, N_TYPES, 0);
    form_row(f, N_("Type"), P.e_type);
    P.e_name = sx_entry_new(win, "", _("example.com (a / makes a folder)"));
    form_row(f, N_("Name"), P.e_name);
    P.e_pw = sx_entry_new(win, "", "");
    sx_entry_secret(P.e_pw, 1);
    P.e_gen = sx_button_new(win, _("Generate"), SX_BUTTON_NORMAL);
    sx_widget_on_change(P.e_gen, on_edit_button, NULL);
    SxWidget *pw[] = { P.e_pw, P.e_gen };
    form_line(f, N_("Password"), pw, 2);
    P.e_user = sx_entry_new(win, "", "");
    form_row(f, N_("User"), P.e_user);
    P.e_url = sx_entry_new(win, "", _("https://…"));
    form_row(f, N_("Address"), P.e_url);
    P.e_notes = sx_textbox_new(win, "", 4);
    form_row(f, N_("Notes"), P.e_notes);
    P.e_save = sys_dialog_button(P.edit, _("Save"), SX_BUTTON_ACCENT, on_edit_button);
    P.e_cancel = sys_dialog_button(P.edit, _("Cancel"), SX_BUTTON_NORMAL, on_edit_button);
    sys_dialog_ready(P.edit);
    sys_dialog_near_pointer(P.edit);

    char type[64] = "web", rest[256] = "";
    if (!is_new) {
        const char *slash = strchr(P.picked, '/');
        if (slash) {
            snprintf(type, sizeof type, "%.*s", (int) (slash - P.picked), P.picked);
            snprintf(rest, sizeof rest, "%s", slash + 1);
        } else {
            snprintf(type, sizeof type, "other");
            snprintf(rest, sizeof rest, "%s", P.picked);
        }
    }
    int t = N_TYPES - 1;
    for (int i = 0; i < N_TYPES; i++)
        if (!strcmp(TYPES[i], type))
            t = i;
    sx_dropdown_set(P.e_type, t);
    sx_entry_set(P.e_name, rest);
    sx_entry_set(P.e_pw, is_new ? "" : P.e.password);
    sx_entry_set(P.e_user, is_new ? "" : P.e.user);
    sx_entry_set(P.e_url, is_new ? "" : P.e.url);
    sx_textbox_set(P.e_notes, is_new ? "" : P.e.notes);
    sx_window_focus(form_window(f), is_new ? P.e_name : P.e_pw);
}

static void do_edit(void)
{
    if (P.view)
        sys_dialog_close(P.view);       /* the Show window gives way to Edit */
    edit_fields(0);
}

/* ---- the buttons ---- */
static void on_button(SxWidget *w, void *data)          /* New… */
{
    (void) data;
    if (w == P.add)
        edit_fields(1);
    show_picked();
}

/* Delete, asked first: the entry's name in the question */
static void delete_answer(int button, void *data)
{
    char *name = data;
    if (button == 1 && sys_form_is(P.form, P.token) && !strcmp(name, P.picked)) {
        char msg[300];
        pass_remove(P.picked, msg, sizeof msg);
        sys_status(msg);
        P.picked[0] = 0;
        wipe_entry();
        reload();
        show_picked();
    }
    free(name);
}

static void pick_row(int i);

/* a row's icon: that row chosen, then what the icon does */
static void on_action(SxWidget *w, int row, int act, void *data)
{
    (void) w; (void) data;
    pick_row(row);
    if (!*P.picked)
        return;
    switch (act) {
    case A_SHOW: open_then(do_show); break;
    case A_COPY: open_then(do_copy); break;
    case A_COPY_USER: open_then(do_copy_user); break;
    case A_EDIT: open_then(do_edit); break;
    case A_DELETE: {
        const char *const B[] = { _("Cancel"), _("Delete") };
        char q[400];
        snprintf(q, sizeof q, _("Delete %s? Its git history keeps the old version."), P.picked);
        sx_ask(form_window(P.form)->app, form_window(P.form), _("Delete password"), q, B, 2, delete_answer,
               strdup(P.picked));
        break;
    }
    }
    show_picked();
}

static void synced(int ok, const char *out, void *data)
{
    (void) data;
    char msg[400];
    snprintf(msg, sizeof msg, ok ? _("In step with the server.") : _("Sync: %.300s"), out);
    sys_status(msg);
    sx_widget_disable(P.sync, 0);
    reload();
}

static void on_sync(SxWidget *w, void *data)
{
    (void) data;
    sx_widget_disable(w, 1);
    sys_status(_("Syncing …"));
    if (!pass_sync(form_window(P.form)->app, synced, NULL)) {
        sx_widget_disable(w, 0);
        sys_status(_("Couldn't start git."));
    }
}

static void imported(void)
{
    reload();
}

static void on_import(SxWidget *w, void *data)
{
    (void) w; (void) data;
    pass_import_open(imported);
}

static void on_export(SxWidget *w, void *data)
{
    (void) w; (void) data;
    pass_export_open();
}

static void pick_row(int i)
{
    if (i < 0 || i >= P.n_shown || !strcmp(P.shown[i], P.picked))
        return;
    snprintf(P.picked, sizeof P.picked, "%s", P.shown[i]);
    if (P.view)                         /* the one before: its window goes, and it's forgotten */
        sys_dialog_close(P.view);
    close_edit();
    wipe_entry();
}

static void on_pick(SxWidget *w, void *data)
{
    (void) data;
    pick_row(sx_list_get(w));
}

static void on_search(SxWidget *w, void *data)
{
    (void) w; (void) data;
    filter();
}

static void load(SysForm *f)
{
    int ready = pass_ready();
    form_show_group(f, G_NOSTORE, !ready);
    form_show_group(f, G_STORE, ready);
    if (ready)
        reload();
    show_picked();
}

static SxWidget *button(SxWindow *win, const char *text, SxCallback cb)
{
    SxWidget *b = sx_button_new(win, text, SX_BUTTON_NORMAL);
    sx_widget_on_change(b, cb, NULL);
    return b;
}

static void build(SysForm *f)
{
    SxWindow *win = form_window(f);
    if (P.all)
        free(P.all), free(P.shown);
    memset(&P, 0, sizeof P);
    P.form = f;
    P.token = form_token(f);

    form_group(f, G_NOSTORE);
    form_text(f, N_("No password store yet (~/.password-store with a .gpg-id: the GnuPG key it's encrypted "
                 "for). AIcove's Passwords tab makes one, so does \"pass init\"."));

    form_full_width(f);
    form_group(f, G_STORE);
    P.search = sx_entry_new(win, "", _("Find… (a part of the name)"));
    sx_entry_chars(P.search, 34);
    sx_entry_live(P.search, 1);
    sx_widget_on_change(P.search, on_search, NULL);
    P.add = button(win, _("New…"), on_button);
    P.sync = button(win, _("Sync"), on_sync);
    SxWidget *imp = sx_button_new(win, _("Import…"), SX_BUTTON_NORMAL);
    SxWidget *exp = sx_button_new(win, _("Export…"), SX_BUTTON_NORMAL);
    sx_widget_on_change(imp, on_import, NULL);
    sx_widget_on_change(exp, on_export, NULL);
    SxWidget *top[] = { P.add, imp, exp, P.sync };
    form_item(f, P.search, top, 4);        /* find on the left, the buttons on the right */
    P.list = sx_list_new(win, NULL, 0, -1);
    sx_widget_on_change(P.list, on_pick, NULL);
    sx_list_on_action(P.list, on_action, NULL);
    form_fill(f, P.list, 280, 60);      /* the window's height: Show and Edit open windows of their own */

    form_group(f, G_STORE);
    form_text(f, N_("The store is pass's layout and AIcove's too: either can be used, they see the same entries. "
                 "Every change is a git commit; Sync brings it in step with the server."));
    form_group(f, 0);
}

const SysPage page_keyring = {
    .area = N_("Security"), .name = N_("Passwords & keyring"), .id = "security/keyring",
    .words = "passwords keyring pass gnupg gpg secret password manager login",
    .about = "Your passwords: the password store (pass + GnuPG), shared with AIcove.",

    .build = build, .load = load,
    .wide = 1,                          /* the whole width, not Security's 2/3 */
};
