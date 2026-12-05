/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* Security → Passwords & keyring: the password store (pass's layout).
 *
 * The list is every entry ("web/example.com"), found as you type, the whole width. Each row has
 * its icons: show, copy the password (on the clipboard for 45 seconds, then it
 * goes again), copy the user, edit, delete (asks first). Show and Edit open a window of their own
 * next to the row (nothing under the list: with many entries it was out of sight); GnuPG may ask
 * for the passphrase first, in its own window. New… opens the same window as Edit, empty. Save
 * encrypts it for the store's key and commits it; Sync pulls and pushes the store's git.
 *
 * Nothing here keeps a password longer than it is needed: closing the Show window, choosing
 * another entry or saving wipes it. ../pass.c does the store's work.
 *
 * On top, the keyring (slynx-keyring, where programs keep their secrets): while it isn't in use,
 * "Move to the slynx keyring…" asks for the login password, runs slynx-keyring --move
 * (gnome-keyring's secrets come over, ours is switched on), lets the login open it (slynx-roothelper
 * keyring-pam on, the administrator's password) and starts it. gnome-keyring's files stay. While
 * ours is on: Switch it off… (slynx-keyring --disable: its secrets stay, locked) and Delete it…
 * (--delete: everything in it goes at the next login); both ask first and say who keeps programs'
 * secrets then: the system's Secret Service (gnome-keyring, oo7 …), or nobody. slynxsys shows a
 * yellow line and "!" until it's in use.
 *
 * Two stores, two locks: the keyring is locked with the login password (AES-256-GCM, the key from
 * Argon2id), the password store with the GnuPG key (gpg-agent asks for its passphrase). */
#include "../sys.h"
#include "../pass.h"
#include "../passdlg.h"
#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define CLIP_MS 45000

enum { G_NOSTORE = 1, G_STORE, G_KR_OFF, G_KR_ON, G_KR_NOPAM, G_KR_OUT };

/* ---- the keyring's state (sys.h) ---- */
static void home_path(char *out, size_t n, const char *xdg, const char *fallback, const char *rest)
{
    const char *x = getenv(xdg);
    if (x && *x == '/')
        snprintf(out, n, "%s/%s", x, rest);
    else
        snprintf(out, n, "%s/%s/%s", getenv("HOME") ? getenv("HOME") : "", fallback, rest);
}

int sys_keyring_ours(void)
{
    char p[1024], line[256];
    home_path(p, sizeof p, "XDG_CONFIG_HOME", ".config", "slynx/keyring");
    FILE *f = fopen(p, "re");
    int on = 0;
    while (f && fgets(line, sizeof line, f)) {
        char v[16];
        if (sscanf(line, " use = %15s", v) == 1)
            on = !strcmp(v, "yes");
    }
    if (f)
        fclose(f);
    return on;
}

int sys_keyring_other(void)
{
    char p[1024];
    home_path(p, sizeof p, "XDG_DATA_HOME", ".local/share", "keyrings");
    DIR *d = opendir(p);
    if (!d)
        return 0;
    struct dirent *e;
    int found = 0;
    while (!found && (e = readdir(d))) {
        size_t n = strlen(e->d_name);
        found = n > 8 && !strcmp(e->d_name + n - 8, ".keyring");
    }
    closedir(d);
    return found;
}

static int file_has(const char *path, const char *what)
{
    FILE *f = fopen(path, "re");
    char line[512];
    int found = 0;
    while (f && !found && fgets(line, sizeof line, f))
        found = line[strspn(line, " \t")] != '#' && strstr(line, what) != NULL;
    if (f)
        fclose(f);
    return found;
}

int sys_keyring_pam(void)
{
    return file_has("/etc/pam.d/system-auth", "pam_slynx_keyring.so") ||
           file_has("/etc/pam.d/common-auth", "pam_slynx_keyring.so");
}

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

/* ---- the keyring: Move, the login opening it, Back ---- */
static struct {
    SysDialog *d;
    SxWidget *pw, *go;
    int busy;
} K;

/* slynx-keyring beside us (the build folder while developing), else from PATH */
static void keyring_bin(char *out, size_t n)
{
    char self[1024];
    ssize_t k = readlink("/proc/self/exe", self, sizeof self - 1);
    if (k > 0) {
        self[k] = 0;
        char *slash = strrchr(self, '/');
        if (slash) {
            *slash = 0;
            snprintf(out, n, "%s/slynx-keyring", self);
            if (access(out, X_OK) == 0)
                return;
        }
    }
    snprintf(out, n, "slynx-keyring");
}

/* which of the keyring's rows show: off (Move), on, on without the login's lines, Back */
static void kr_show(SysForm *f)
{
    int ours = sys_keyring_ours();
    form_show_group(f, G_KR_OFF, !ours);
    form_show_group(f, G_KR_ON, ours);
    form_show_group(f, G_KR_NOPAM, ours && !sys_keyring_pam());
    form_show_group(f, G_KR_OUT, ours);
}

/* all done: ours starts now (it takes over from gnome-keyring and from the agent-only one) */
static void kr_started(const char *msg)
{
    char bin[1100];
    keyring_bin(bin, sizeof bin);
    char *argv[] = { bin, "--replace", NULL };
    sys_spawn(argv);
    K.busy = 0;
    sys_status(msg);
    sys_keyring_marks();
    if (sys_form_is(P.form, P.token))
        kr_show(P.form);
}

static void pam_done(SxApp *app, int code, const char *out, void *data)
{
    (void) app;
    int moving = data != NULL;
    char msg[512];
    sys_root_said(code, out, _("Done"), _("The login doesn't open it yet"), msg, sizeof msg);
    if (moving) {
        char all[700];
        snprintf(all, sizeof all, code == 0 ? _("The slynx keyring keeps your secrets now. %s")
                                            : _("The slynx keyring keeps your secrets now. %s (it asks once per login)"),
                 msg);
        kr_started(all);
        return;
    }
    K.busy = 0;
    sys_status(msg);
    if (sys_form_is(P.form, P.token))
        kr_show(P.form);
}

static void ask_pam(int moving)
{
    const char *args[] = { "keyring-pam", "on", NULL };
    if (sys_root(args, NULL, pam_done, moving ? (void *) 1 : NULL) < 0) {
        if (moving)
            kr_started(_("The slynx keyring keeps your secrets now (it asks once per login)."));
        else {
            K.busy = 0;
            sys_status(_("pkexec can't be started."));
        }
        return;
    }
    sys_status(_("Asking for the administrator's password …"));
}

static void moved(SxApp *app, int code, const char *out, void *data)
{
    (void) app; (void) data;
    if (code != 0) {
        K.busy = 0;
        const char *end = out + strlen(out);
        while (end > out && (end[-1] == '\n' || end[-1] == ' '))
            end--;
        const char *last = end;
        while (last > out && last[-1] != '\n')
            last--;
        char msg[400];
        snprintf(msg, sizeof msg, _("Not moved: %.*s"), (int) (end - last), last);
        if (K.d) {
            sys_dialog_status(K.d, msg);
            sx_widget_disable(K.go, 0);
        } else
            sys_status(msg);
        return;
    }
    if (K.d)
        sys_dialog_close(K.d);
    if (sys_keyring_pam())
        kr_started(_("The slynx keyring keeps your secrets now."));
    else
        ask_pam(1);                     /* before ours starts: its agent asks for the root password */
}

static void on_move_go(SxWidget *w, void *data)
{
    (void) w; (void) data;
    const char *pw = sx_entry_get(K.pw);
    if (!*pw) {
        sys_dialog_status(K.d, _("Your login password, please."));
        return;
    }
    char bin[1100], input[1100];
    keyring_bin(bin, sizeof bin);
    snprintf(input, sizeof input, "%s\n", pw);
    sx_entry_set(K.pw, "");
    char *argv[] = { bin, "--move", NULL };
    K.busy = 1;
    pid_t job = sx_run_async(sys_app(), argv, input, NULL, SX_RUN_STDERR, moved, NULL);
    explicit_bzero(input, sizeof input);
    if (job < 0) {
        K.busy = 0;
        sys_dialog_status(K.d, _("slynx-keyring can't be started."));
        return;
    }
    sx_widget_disable(K.go, 1);
    sys_dialog_status(K.d, sys_keyring_other() ? _("Moving … (gnome-keyring may ask for its own password)")
                                               : _("Switching on …"));
}

static void on_move_cancel(SxWidget *w, void *data)
{
    (void) w; (void) data;
    sys_dialog_close(K.d);
}

static void move_gone(SysDialog *d, void *data)
{
    (void) d; (void) data;
    K.d = NULL;
    K.pw = K.go = NULL;
}

static void on_move(SxWidget *w, void *data)
{
    (void) w; (void) data;
    if (K.d) {
        sys_dialog_raise(K.d);
        return;
    }
    if (K.busy)
        return;
    K.d = sys_dialog_new(N_("Move to the slynx keyring"),
                         sys_keyring_other() ? _("Everything in gnome-keyring comes over; its files stay as they are.")
                                             : _("Programs keep their secrets in it from now on."),
                         480, 230, move_gone, NULL);
    SysForm *f = sys_dialog_form(K.d);
    form_text(f, _("Your login password: the keyring is locked with it, so logging in opens it."));
    K.pw = sx_entry_new(form_window(f), "", _("login password"));
    sx_entry_secret(K.pw, 1);
    sx_widget_on_change(K.pw, on_move_go, NULL);     /* Enter */
    form_wide(f, K.pw);
    sys_dialog_button(K.d, _("Cancel"), SX_BUTTON_NORMAL, on_move_cancel);
    K.go = sys_dialog_button(K.d, _("Move"), SX_BUTTON_ACCENT, on_move_go);
    sys_dialog_ready(K.d);
    sx_window_focus(form_window(f), K.pw);
}

static void on_pam(SxWidget *w, void *data)
{
    (void) w; (void) data;
    if (K.busy)
        return;
    K.busy = 1;
    ask_pam(0);
}

/* who keeps programs' secrets while ours is off: the program the system's Secret Service file
 * starts on a call (gnome-keyring, oo7 …); 0: none, the computer has no keyring then. KWallet and
 * KeePassXC take over while they run, without such a file */
static int who_takes_over(char *out, size_t n)
{
    static const char *const DIRS[] = { "/usr/local/share/dbus-1/services", "/usr/share/dbus-1/services" };
    for (size_t i = 0; i < sizeof DIRS / sizeof DIRS[0]; i++) {
        char p[256], line[512];
        snprintf(p, sizeof p, "%s/org.freedesktop.secrets.service", DIRS[i]);
        FILE *f = fopen(p, "re");
        if (!f)
            continue;
        while (fgets(line, sizeof line, f)) {
            if (strncmp(line, "Exec=", 5))
                continue;
            char *x = line + 5;
            x[strcspn(x, " \t\n")] = 0;
            const char *b = strrchr(x, '/');
            b = b ? b + 1 : x;
            snprintf(out, n, "%.*s", (int) n - 1, !strcmp(b, "gnome-keyring-daemon") ? "gnome-keyring" : b);
            fclose(f);
            return *out != 0;
        }
        fclose(f);
    }
    return 0;
}

static void outed(SxApp *app, int code, const char *out, void *data)
{
    (void) app; (void) out;
    K.busy = 0;
    if (code != 0)
        sys_status(data ? _("Couldn't delete it.") : _("Couldn't switch it off."));
    else
        sys_status(data ? _("The slynx keyring goes at the next login, with everything in it.")
                        : _("The slynx keyring is off from the next login on. What's in it stays, locked."));
    sys_keyring_marks();
    if (sys_form_is(P.form, P.token))
        kr_show(P.form);
}

static void out_answer(int button, const char *text, int ticked, void *data)
{
    (void) text; (void) ticked;
    if (button != 1 || K.busy)
        return;
    char bin[1100];
    keyring_bin(bin, sizeof bin);
    char *argv[] = { bin, data ? "--delete" : "--disable", NULL };
    K.busy = 1;
    if (sx_run_async(sys_app(), argv, NULL, NULL, SX_RUN_STDERR, outed, data) < 0) {
        K.busy = 0;
        sys_status(_("slynx-keyring can't be started."));
    }
}

/* Switch it off… (data NULL) and Delete it… (data 1): both ask first, and say what comes after */
static void on_out(SxWidget *w, void *data)
{
    (void) w;
    if (K.busy)
        return;
    char who[64], after[300], q[900];
    if (who_takes_over(who, sizeof who))
        snprintf(after, sizeof after, _("From the next login on, %s keeps your programs' secrets."), who);
    else
        snprintf(after, sizeof after, "%s",
                 _("From the next login on, this computer has no keyring: programs like Chromium keep their "
                   "passwords almost unprotected."));
    if (data)
        snprintf(q, sizeof q, "%s %s",
                 _("Everything in the slynx keyring goes, for good: programs that kept their secrets there "
                   "(Chromium's saved passwords, mail and chat logins) can't read them any more."),
                 after);
    else
        snprintf(q, sizeof q, "%s %s", after,
                 _("What's in the slynx keyring stays, locked: Move to the slynx keyring… switches it on again."));
    const char *const OFF[] = { _("Cancel"), _("Switch off") }, *const DEL[] = { _("Cancel"), _("Delete") };
    SxWindow *win = form_window(P.form);
    SxAskOpts o = { .select_to = -1, .danger = 1 };     /* red, and Enter alone stays on Cancel */
    sx_ask_full(win->app, win, data ? _("Delete the slynx keyring") : _("Switch the slynx keyring off"), q,
                data ? DEL : OFF, 2, &o, out_answer, data);
}

static void load(SysForm *f)
{
    kr_show(f);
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

    /* the keyring first: where programs keep their secrets */
    form_heading(f, N_("Keyring"));
    form_text(f, N_("Where your programs keep their own secrets, by themselves (Chromium's key, mail and chat "
                    "logins). Locked with your login password."));
    form_group(f, G_KR_OFF);
    char who[64];
    form_text(f, sys_keyring_other()
                     ? N_("Your programs keep their secrets (Chromium's and Signal's keys, mail and chat logins) "
                          "in gnome-keyring. slynx has its own: locked with your login password, opened when you "
                          "log in, never asking again.")
                 : who_takes_over(who, sizeof who)
                     ? N_("The slynx keyring isn't switched on: the system's own keyring keeps your programs' "
                          "secrets.")
                     : N_("The slynx keyring isn't switched on: programs that keep secrets (Chromium's and "
                          "Signal's keys, mail and chat logins) have nowhere to keep them."));
    SxWidget *mv = sx_button_new(win, _("Move to the slynx keyring…"), SX_BUTTON_ACCENT);
    sx_widget_on_change(mv, on_move, NULL);
    form_line_left(f, &mv, 1);
    form_group(f, G_KR_ON);
    form_text(f, N_("The slynx keyring keeps your programs' secrets."));
    form_group(f, G_KR_NOPAM);
    form_text(f, N_("Logging in doesn't open it yet, so it asks for its password once per login."));
    SxWidget *pm = button(win, _("Let the login open it"), on_pam);
    form_line_left(f, &pm, 1);
    form_group(f, G_KR_OUT);
    SxWidget *out[2] = { button(win, _("Switch it off…"), on_out), button(win, _("Delete it…"), NULL) };
    sx_widget_on_change(out[1], on_out, (void *) 1);
    form_line_left(f, out, 2);
    form_group(f, 0);
    form_heading(f, N_("Passwords"));
    form_text(f, N_("Your own logins, kept with pass. Locked with your GnuPG key."));

    form_group(f, G_NOSTORE);
    form_text(f, N_("No password store yet (~/.password-store with a .gpg-id: the GnuPG key it's encrypted "
                 "for). \"pass init\" makes one."));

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
    form_text(f, N_("The store is pass's layout: pass itself sees the same entries. "
                 "Every change is a git commit; Sync brings it in step with the server."));
    form_group(f, 0);
}

const SysPage page_keyring = {
    .area = N_("Security"), .name = N_("Passwords & keyring"), .id = "security/keyring",
    .words = "passwords keyring pass gnupg gpg secret password manager login",
    .about = "Your passwords: the password store (pass + GnuPG).",

    .build = build, .load = load,
    .wide = 1,                          /* the whole width, not Security's 2/3 */
};
