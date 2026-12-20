/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* Programs → slynxvault: your passwords. One file, opened by its master password (apps/vault/vault.c:
 * Argon2id, AES-256-GCM, the names sealed too).
 *
 *   No vault yet: the master password twice (12 characters at least; Generate shows one, once),
 *   Create my vault.
 *   Locked: the master password, Open.
 *   Open: Find, New…, Import…, Lock (Export… and Change master password… in the Settings fold); the list the whole width,
 *   each row with its icons: show, copy the password (gone from the clipboard after clip-seconds),
 *   copy the user, edit, delete (asks first). Show and Edit open a window by the row (nothing
 *   under the list). Import… shows what it found right here, a tick list in the list's place
 *   (apps/vault/import.c), then the list again.
 *
 * It locks itself after lock-minutes without a key or a click, and when the page goes (another
 * page, slynxsys closed): the vault closed, its key and every copy wiped. Settings, in a closed
 * fold on top: ~/.config/slynx/vault lock-minutes = 5, clip-seconds = 45. The keyring (programs'
 * own secrets) is Security → Passwords & keyring. */
#include "../sys.h"
#include "vault.h"
#include "import.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

enum { G_NONE = 1, G_LOCKED, G_OPEN, G_IMPORT, G_SET, G_SET_OPEN };

static const char *const TYPES[] = { "web", "mail", "social", "shopping", "finance", "gov", "games", "media",
                                     "app", "wifi", "pc", "server", "db", "vpn", "crypto", "keyring", "other" };
#define N_TYPES ((int) (sizeof TYPES / sizeof TYPES[0]))

enum { A_SHOW, A_COPY, A_COPY_USER, A_EDIT, A_DELETE, N_ACTS };
static const char *const ACT_ICON[N_ACTS] = { "view-reveal", "dialog-password", "avatar-default", "document-edit",
                                               "edit-delete" };
static const char *const ACT_TIP[N_ACTS] = { N_("Show"), N_("Copy password"), N_("Copy user"), N_("Edit"), N_("Delete") };

static struct {
    SysForm *form;
    unsigned token;
    Vault v;
    int open, importing, busy;
    time_t used;
    int lock_min, clip_s;
    SxWidget *set_fold;                 /* the settings' fold header */
    SxWidget *c_pw, *c_pw2;             /* no vault yet */
    SxWidget *l_pw;                     /* locked */
    SxWidget *search, *list;            /* open */
    int *shown;
    const char **labels;
    int n_shown;
    char picked[512];                   /* the chosen one's name */
    SysDialog *view, *edit;
    SxWidget *v_pw, *v_hide, *v_user, *v_url, *v_notes, *v_copy, *v_cuser, *v_edit;
    SxWidget *e_type, *e_name, *e_pw, *e_gen, *e_user, *e_url, *e_notes, *e_save, *e_cancel;
    const char *e_types[N_TYPES + 1];   /* the dropdown's: ours, and the entry's own if it has another */
    char e_own[64];
    int e_n;
    int editing_new;
    char edit_of[512];
    SxWidget *i_fold, *i_say, *i_go, *i_cancel;   /* an import's tick list, on the page */
    char newpw[512];                    /* Change master password: the new one, until it's typed again */
} V;

static void used(void)
{
    V.used = time(NULL);
}

static int chars(const char *s)         /* characters, not bytes */
{
    int n = 0;
    for (; *s; s++)
        n += ((unsigned char) *s & 0xc0) != 0x80;
    return n;
}

static void read_settings(void)
{
    V.lock_min = sx_setting_int("vault", "lock-minutes", 5, 1, 240);
    V.clip_s = sx_setting_int("vault", "clip-seconds", 45, 5, 600);
}

static int here(void)                   /* still this page */
{
    return V.form && sys_form_is(V.form, V.token);
}

static void groups(void)
{
    if (!here())
        return;
    int have = vault_exists(vault_default_path());
    form_show_group(V.form, G_NONE, !have);
    form_show_group(V.form, G_LOCKED, have && !V.open);
    form_show_group(V.form, G_OPEN, V.open && !V.importing);
    form_show_group(V.form, G_IMPORT, V.open && V.importing);
    form_show_group(V.form, G_SET, V.set_fold && sx_check_get(V.set_fold));
    form_show_group(V.form, G_SET_OPEN, V.set_fold && sx_check_get(V.set_fold) && V.open);
    sx_window_relayout(form_window(V.form));
}

static const VaultEntry *entry(const char *name)
{
    int i = vault_find(&V.v, name);
    return i >= 0 ? &V.v.e[i] : NULL;
}

static const char *field(const VaultEntry *e, const char *key)
{
    const char *s = e ? vault_get(e, key) : NULL;
    return s ? s : "";
}

/* ---- the list ---- */
static void fill_list(void)
{
    if (!here() || !V.open)
        return;
    free(V.shown);
    free(V.labels);
    V.shown = calloc((size_t) V.v.n + 1, sizeof *V.shown);
    V.labels = calloc((size_t) V.v.n + 1, sizeof *V.labels);
    V.n_shown = 0;
    const char *q = sx_entry_get(V.search);
    int sel = -1;
    for (int i = 0; i < V.v.n && V.shown && V.labels; i++) {
        const VaultEntry *e = &V.v.e[i];
        const char *n = field(e, "name");
        if (*q && !sx_fold_contains(n, q) && !sx_fold_contains(field(e, "user"), q) &&
            !sx_fold_contains(field(e, "url"), q))
            continue;
        if (!strcmp(n, V.picked))
            sel = V.n_shown;
        V.shown[V.n_shown] = i;
        V.labels[V.n_shown++] = n;
    }
    sx_list_set_items(V.list, V.labels, V.n_shown, sel);
    for (int i = 0; i < V.n_shown; i++)
        sx_list_row_actions(V.list, i, ACT_ICON, ACT_TIP, N_ACTS);
}

/* an entry field holds about a thousand letters: a longer value, only looked at here, stays whole */
static void set_unless_cut(VaultEntry *e, const char *key, const char *typed)
{
    const char *was = vault_get(e, key);
    size_t l = strlen(typed);
    if (!was || l < 1000 || strlen(was) <= l || strncmp(was, typed, l))
        vault_set(e, key, typed);
}

/* ---- lock ---- */
static unsigned long long TYPED;        /* what the Edit window's fields said a moment ago (tick) */

/* it locks while an entry is being edited: what was changed goes into the vault first, under a name of its own ("web/shop
 * (unsaved)"), the entry it came from stays as it is. A password made here may be the only copy. 1: kept, its name in kept */
static int edit_kept(char *kept, size_t n)
{
    if (!V.edit || !V.open || !sys_dialog_changed(V.edit))
        return 0;
    if (vault_changed(&V.v) && !vault_reload(&V.v))
        return 0;                       /* another master password meanwhile: this one can't write */
    const char *rest = sx_entry_get(V.e_name);
    int t = sx_dropdown_get(V.e_type);
    for (int k = 1; k < 1000; k++) {
        char no[16] = "";
        if (k > 1)
            snprintf(no, sizeof no, " %d", k);
        snprintf(kept, n, "%s/%.400s%s(%s%s)", V.e_types[t >= 0 && t < V.e_n ? t : 0], rest, *rest ? " " : "", _("unsaved"), no);
        if (vault_find(&V.v, kept) < 0)
            break;
    }
    const char *notes = sx_textbox_get(V.e_notes);
    VaultEntry *e = vault_add(&V.v);
    if (!e)
        return 0;
    vault_set(e, "name", kept);
    vault_set(e, "user", sx_entry_get(V.e_user));
    vault_set(e, "password", sx_entry_get(V.e_pw));
    vault_set(e, "url", sx_entry_get(V.e_url));
    vault_set(e, "notes", strlen(notes) <= VAULT_MAX_TEXT ? notes : "");
    vault_sort(&V.v);
    return vault_save(&V.v) == 1;
}

static void close_dialogs(void)
{
    if (V.view) {
        SysDialog *d = V.view;
        V.view = NULL;
        sys_dialog_close(d);
    }
    if (V.edit) {
        sx_entry_set(V.e_pw, "");
        SysDialog *d = V.edit;
        V.edit = NULL;
        sys_dialog_close(d);
    }
}

static void lock_now(const char *why)
{
    if (!V.open)
        return;
    char kept[600], said[900];
    if (edit_kept(kept, sizeof kept)) {
        snprintf(said, sizeof said, _("What you were editing is kept as “%s”."), kept);
        why = said;                     /* (that it's locked is seen) */
    }
    close_dialogs();
    import_forget();
    V.importing = 0;
    if (here()) {
        sx_entry_set(V.search, "");
        sx_list_set_items(V.list, NULL, 0, -1);
    }
    free(V.shown);
    free(V.labels);
    V.shown = NULL;
    V.labels = NULL;
    V.n_shown = 0;
    vault_close(&V.v);
    sx_wipe(V.newpw, sizeof V.newpw);
    V.open = 0;
    *V.picked = 0;
    if (here()) {
        groups();
        if (why)
            sys_status(why);
        sx_window_focus(form_window(V.form), V.l_pw);
    }
}

static void on_lock(SxWidget *w, void *data)
{
    (void) w; (void) data;
    lock_now(_("Locked."));
}

static void page_gone(SysForm *f, void *data)  /* another page, or slynxsys closes: nothing stays */
{
    (void) f; (void) data;
    lock_now(NULL);
    V.form = NULL;
}

static void tick(SysForm *f)
{
    if (V.edit) {                       /* typing in the Edit window is use too */
        unsigned long long now = sx_window_typed(form_window(sys_dialog_form(V.edit)));
        if (now != TYPED)
            used();
        TYPED = now;
    }
    if (V.open && time(NULL) - V.used >= (time_t) V.lock_min * 60) {
        char msg[200];
        snprintf(msg, sizeof msg,
                 ngettext("Locked after %d minute without use.", "Locked after %d minutes without use.", V.lock_min),
                 V.lock_min);
        lock_now(msg);
    }
    form_after(f, 10000, tick);
}

/* slynxvault's file changed meanwhile (another slynxsys): read anew with the key we have */
static int fresh(void)
{
    if (!vault_changed(&V.v))
        return 1;
    if (!vault_reload(&V.v)) {
        lock_now(_("The master password was changed elsewhere: open it again."));
        return 0;
    }
    vault_sort(&V.v);
    fill_list();
    return 1;
}

/* ---- open, create ---- */
static void opened(void)
{
    V.open = 1;
    V.importing = 0;
    used();
    vault_sort(&V.v);
    groups();
    fill_list();
    char msg[120];
    snprintf(msg, sizeof msg, ngettext("%d password.", "%d passwords.", V.v.n), V.v.n);
    sys_status(msg);
    sx_window_focus(form_window(V.form), V.search);
}

static void do_open(SxApp *app, void *data)
{
    (void) app; (void) data;
    V.busy = 0;
    if (!here())
        return;
    int r = vault_open(&V.v, vault_default_path(), sx_entry_get(V.l_pw));
    sx_entry_set(V.l_pw, "");
    if (r != 1) {
        sys_status(r == 0 ? _("That's not the master password.") : _("The vault can't be read."));
        return;
    }
    opened();
}

static void on_open(SxWidget *w, void *data)
{
    (void) w; (void) data;
    if (V.busy || V.open || !*sx_entry_get(V.l_pw))
        return;
    V.busy = 1;
    sys_status(_("Opening …"));
    sx_after(sys_app(), 30, do_open, NULL);     /* Argon2id takes half a second: the line is drawn first */
}

static void on_gen_master(SxWidget *w, void *data)
{
    (void) w; (void) data;
    char g[25];
    if (!sx_password(g, 24))
        return;
    sx_entry_set(V.c_pw, g);
    sx_entry_set(V.c_pw2, g);
    sx_entry_secret(V.c_pw, 0);         /* shown, once: you write it down */
    sx_wipe(g, sizeof g);
    sys_status(_("Write it down somewhere safe: without it nobody opens the vault, you neither."));
}

static void do_create(SxApp *app, void *data)
{
    (void) app; (void) data;
    V.busy = 0;
    if (!here())
        return;
    int r = vault_create(&V.v, vault_default_path(), sx_entry_get(V.c_pw));
    sx_entry_set(V.c_pw, "");
    sx_entry_set(V.c_pw2, "");
    sx_entry_secret(V.c_pw, 1);
    if (r != 1) {
        sys_status(_("The vault can't be written."));
        return;
    }
    opened();
    sys_status(_("Your vault is ready. Import… brings your passwords in."));
}

static void on_create(SxWidget *w, void *data)
{
    (void) w; (void) data;
    if (V.busy)
        return;
    const char *pw = sx_entry_get(V.c_pw);
    if (chars(pw) < VAULT_MIN_PASSWORD) {
        char m[200];
        snprintf(m, sizeof m, _("At least %d characters."), VAULT_MIN_PASSWORD);
        sys_status(m);
        return;
    }
    if (strcmp(pw, sx_entry_get(V.c_pw2))) {
        sys_status(_("The two don't match."));
        return;
    }
    V.busy = 1;
    sys_status(_("Making it …"));
    sx_after(sys_app(), 30, do_create, NULL);
}

/* ---- copy ---- */
static void copy_pw(const char *name)
{
    const VaultEntry *e = entry(name);
    const char *p = field(e, "password");
    if (!*p) {
        sys_status(_("This one has no password."));
        return;
    }
    sx_clip_set(sys_app(), p, V.clip_s * 1000);
    char msg[200];
    snprintf(msg, sizeof msg, _("The password is on the clipboard for %d seconds."), V.clip_s);
    sys_status(msg);
}

static void copy_user(const char *name)
{
    const char *u = field(entry(name), "user");
    sx_clip_set(sys_app(), u, 0);
    sys_status(*u ? _("The user name is on the clipboard.") : _("This one has no user name."));
}

/* ---- the Show window ---- */
static void do_edit(int is_new);

static void show_fill(void)
{
    if (!V.view)
        return;
    const VaultEntry *e = entry(V.picked);
    const char *p = field(e, "password");
    char dots[64];
    int n = (int) strlen(p) > 20 ? 20 : (int) strlen(p);
    for (int i = 0; i < n; i++)
        memcpy(dots + 3 * i, "•", 3);
    dots[3 * n] = 0;
    sx_label_set(V.v_pw, sx_check_get(V.v_hide) ? dots : p);
    sx_label_set(V.v_user, *field(e, "user") ? field(e, "user") : "—");
    sx_label_set(V.v_url, *field(e, "url") ? field(e, "url") : "—");
    sx_textbox_set(V.v_notes, field(e, "notes"));
    sx_window_relayout(form_window(sys_dialog_form(V.view)));
}

static void view_gone(SysDialog *d, void *data)
{
    (void) d; (void) data;
    V.view = NULL;
}

static void on_hide(SxWidget *w, void *data)
{
    (void) w; (void) data;
    used();
    show_fill();
}

static void view_button(SxWidget *w, void *data)
{
    (void) data;
    used();
    if (w == V.v_copy)
        copy_pw(V.picked);
    else if (w == V.v_cuser)
        copy_user(V.picked);
    else if (w == V.v_edit) {
        if (V.view)
            sys_dialog_close(V.view);   /* Show gives way to Edit */
        do_edit(0);
    }
}

static void do_show(void)
{
    if (V.view)
        sys_dialog_close(V.view);       /* another one's: this one's instead */
    V.view = sys_dialog_new(V.picked, "", 640, 440, view_gone, NULL);
    if (!V.view)
        return;
    SysForm *f = sys_dialog_form(V.view);
    SxWindow *win = form_window(f);
    V.v_pw = sx_label_new(win, "", SX_LABEL_NORMAL);
    V.v_hide = sx_toggle_new(win, _("Hide"), 1);     /* dots first: nobody behind you reads it */
    sx_widget_on_change(V.v_hide, on_hide, NULL);
    SxWidget *pl[] = { V.v_pw, V.v_hide };
    form_line(f, N_("Password"), pl, 2);
    V.v_user = sx_label_new(win, "", SX_LABEL_NORMAL);
    form_row(f, N_("User"), V.v_user);
    V.v_url = sx_label_new(win, "", SX_LABEL_NORMAL);
    form_row(f, N_("Address"), V.v_url);
    V.v_notes = sx_textbox_new(win, "", 4);
    form_row(f, N_("Notes"), V.v_notes);
    V.v_copy = sys_dialog_button(V.view, _("Copy password"), SX_BUTTON_ACCENT, view_button);
    V.v_cuser = sys_dialog_button(V.view, _("Copy user"), SX_BUTTON_NORMAL, view_button);
    V.v_edit = sys_dialog_button(V.view, _("Edit"), SX_BUTTON_NORMAL, view_button);
    sys_dialog_ready(V.view);
    sys_dialog_near_pointer(V.view);
    show_fill();
}

/* ---- the Edit window: New… and Edit ---- */
static void edit_gone(SysDialog *d, void *data)
{
    (void) d; (void) data;
    V.edit = NULL;
}

static void close_edit(void)
{
    if (V.edit) {
        sx_entry_set(V.e_pw, "");
        SysDialog *d = V.edit;
        V.edit = NULL;
        sys_dialog_close(d);
    }
}

static void on_edit_button(SxWidget *w, void *data)
{
    (void) data;
    used();
    if (w == V.e_gen) {
        char g[21];
        if (sx_password(g, 20)) {
            sx_entry_set(V.e_pw, g);
            sx_entry_secret(V.e_pw, 0); /* a new one: shown, to see it came */
        }
        sx_wipe(g, sizeof g);
        return;
    }
    if (w == V.e_cancel) {
        close_edit();
        return;
    }
    if (!fresh())
        return;
    const char *rest = sx_entry_get(V.e_name);
    if (!*rest) {
        sys_dialog_status(V.edit, _("It needs a name."));
        return;
    }
    if (!*sx_entry_get(V.e_pw)) {
        sys_dialog_status(V.edit, _("It needs a password (Generate makes one)."));
        return;
    }
    if (strlen(sx_entry_get(V.e_user)) > VAULT_MAX_TEXT || strlen(sx_entry_get(V.e_pw)) > VAULT_MAX_TEXT ||
        strlen(sx_entry_get(V.e_url)) > VAULT_MAX_TEXT || strlen(sx_textbox_get(V.e_notes)) > VAULT_MAX_TEXT) {
        sys_dialog_status(V.edit, _("Too long: one field holds 1 MiB at most."));
        return;
    }
    char name[600];
    snprintf(name, sizeof name, "%s/%s", V.e_types[sx_dropdown_get(V.e_type)], rest);
    int other = vault_find(&V.v, name), mine = V.editing_new ? -1 : vault_find(&V.v, V.edit_of);
    if (other >= 0 && other != mine) {
        sys_dialog_status(V.edit, _("There is one with that name already."));
        return;
    }
    VaultEntry *e = mine >= 0 ? &V.v.e[mine] : vault_add(&V.v);
    if (!e)
        return;
    vault_set(e, "name", name);
    set_unless_cut(e, "user", sx_entry_get(V.e_user));
    set_unless_cut(e, "password", sx_entry_get(V.e_pw));
    set_unless_cut(e, "url", sx_entry_get(V.e_url));
    vault_set(e, "notes", sx_textbox_get(V.e_notes));
    vault_sort(&V.v);
    if (vault_save(&V.v) != 1) {
        sys_dialog_status(V.edit, _("Not saved: the vault file can't be written."));
        return;
    }
    if (!sx_fits(V.picked, "%s", name))
        *V.picked = 0;
    char msg[700];
    snprintf(msg, sizeof msg, _("%s saved."), name);
    sys_status(msg);
    close_edit();
    fill_list();
}

static void do_edit(int is_new)
{
    if (V.edit && sys_dialog_changed(V.edit)) {     /* one is open and not saved: that one first */
        sys_dialog_raise(V.edit);
        sys_dialog_leave(V.edit);
        return;
    }
    close_edit();
    V.editing_new = is_new;
    snprintf(V.edit_of, sizeof V.edit_of, "%s", is_new ? "" : V.picked);
    const VaultEntry *e = is_new ? NULL : entry(V.picked);
    char type[64] = "web", rest[512] = "";
    if (e) {
        const char *n = field(e, "name"), *slash = strchr(n, '/');
        if (slash) {
            snprintf(type, sizeof type, "%.*s", (int) (slash - n), n);
            snprintf(rest, sizeof rest, "%s", slash + 1);
        } else {
            snprintf(type, sizeof type, "other");
            snprintf(rest, sizeof rest, "%s", n);
        }
    }
    V.e_n = 0;                          /* our types, and this one's own if it has another */
    int t = -1;
    for (int i = 0; i < N_TYPES; i++) {
        if (!strcmp(TYPES[i], type))
            t = V.e_n;
        V.e_types[V.e_n++] = TYPES[i];
    }
    if (t < 0) {
        snprintf(V.e_own, sizeof V.e_own, "%s", type);
        t = V.e_n;
        V.e_types[V.e_n++] = V.e_own;
    }
    char title[600];
    snprintf(title, sizeof title, is_new ? _("New password") : _("Edit %s"), V.picked);
    V.edit = sys_dialog_new(title, "", 680, 560, edit_gone, NULL);
    if (!V.edit)
        return;
    SysForm *f = sys_dialog_form(V.edit);
    SxWindow *win = form_window(f);
    V.e_type = sx_dropdown_new(win, V.e_types, V.e_n, t);
    form_row(f, N_("Type"), V.e_type);
    V.e_name = sx_entry_new(win, rest, _("example.com (a / makes a folder)"));
    form_row(f, N_("Name"), V.e_name);
    V.e_pw = sx_entry_new(win, field(e, "password"), "");
    sx_entry_secret(V.e_pw, 1);
    V.e_gen = sx_button_new(win, _("Generate"), SX_BUTTON_NORMAL);
    sx_widget_on_change(V.e_gen, on_edit_button, NULL);
    SxWidget *pw[] = { V.e_pw, V.e_gen };
    form_line(f, N_("Password"), pw, 2);
    V.e_user = sx_entry_new(win, field(e, "user"), "");
    form_row(f, N_("User"), V.e_user);
    V.e_url = sx_entry_new(win, field(e, "url"), _("https://…"));
    form_row(f, N_("Address"), V.e_url);
    V.e_notes = sx_textbox_new(win, field(e, "notes"), 4);
    form_row(f, N_("Notes"), V.e_notes);
    V.e_save = sys_dialog_button(V.edit, _("Save"), SX_BUTTON_ACCENT, on_edit_button);
    V.e_cancel = sys_dialog_button(V.edit, _("Cancel"), SX_BUTTON_NORMAL, on_edit_button);
    sys_dialog_ready(V.edit);
    sys_dialog_near_pointer(V.edit);
    if (is_new) {                       /* a good one ready; type over it for your own */
        char g[21];
        if (sx_password(g, 20))
            sx_entry_set(V.e_pw, g);
        sx_wipe(g, sizeof g);
    }
    sys_dialog_asks(V.edit, NULL);      /* a password made here and used on a website isn't lost by a × */
    sx_window_focus(win, is_new ? V.e_name : V.e_pw);
}

/* ---- delete ---- */
static void delete_answer(int button, const char *text, int ticked, void *data)
{
    (void) text; (void) ticked;
    char *name = data;
    if (button == 1 && V.open && fresh()) {
        int i = vault_find(&V.v, name);
        if (i >= 0) {
            vault_remove(&V.v, i);
            sys_status(vault_save(&V.v) == 1 ? _("Deleted.") : _("Not saved: the vault file can't be written."));
        }
        if (!strcmp(V.picked, name))
            *V.picked = 0;
        fill_list();
    }
    free(name);
}

static void ask_delete(void)
{
    char q[700];
    snprintf(q, sizeof q, _("Delete %s? It's gone for good."), V.picked);
    const char *const B[] = { _("Cancel"), _("Delete") };
    SxAskOpts o = { .select_to = -1, .danger = 1 };
    sx_ask_full(sys_app(), form_window(V.form), _("Delete password"), q, B, 2, &o, delete_answer, strdup(V.picked));
}

/* ---- the list's rows ---- */
static void on_action(SxWidget *w, int row, int act, void *data)
{
    (void) w; (void) data;
    used();
    if (row < 0 || row >= V.n_shown || !fresh())
        return;
    if (row >= V.n_shown)
        return;
    snprintf(V.picked, sizeof V.picked, "%s", field(&V.v.e[V.shown[row]], "name"));
    switch (act) {
    case A_SHOW: do_show(); break;
    case A_COPY: copy_pw(V.picked); break;
    case A_COPY_USER: copy_user(V.picked); break;
    case A_EDIT: do_edit(0); break;
    case A_DELETE: ask_delete(); break;
    }
}

static void on_pick(SxWidget *w, void *data)
{
    (void) data;
    used();
    int r = sx_list_get(w);
    if (r >= 0 && r < V.n_shown)
        snprintf(V.picked, sizeof V.picked, "%s", field(&V.v.e[V.shown[r]], "name"));
    if (V.view)
        show_fill();
}

static void on_search(SxWidget *w, void *data)
{
    (void) w; (void) data;
    used();
    fill_list();
}

static void on_new(SxWidget *w, void *data)
{
    (void) w; (void) data;
    used();
    do_edit(1);
}

/* ---- Import…, Export… (apps/vault/import.c), Change master password… ---- */
static void ui_changed(void)
{
    used();
    fill_list();
}

static void ui_show_import(int on)
{
    V.importing = on;
    groups();
}

static VaultUi ui(void)
{
    return (VaultUi) { sys_app(), form_window(V.form), &V.v, sys_status, ui_changed, NULL,
                       V.i_fold, V.i_say, V.i_go, V.i_cancel, ui_show_import };
}

static void on_import(SxWidget *w, void *data)
{
    (void) w; (void) data;
    used();
    if (!fresh())
        return;
    close_dialogs();
    VaultUi u = ui();
    import_menu(&u);
}

static void on_export(SxWidget *w, void *data)
{
    (void) w; (void) data;
    used();
    if (!V.v.n) {
        sys_status(_("Nothing to export yet."));
        return;
    }
    VaultUi u = ui();
    export_start(&u);
}

static void change_again(int button, const char *text, int ticked, void *data)
{
    (void) ticked; (void) data;
    if (button == 1 && text && V.open) {
        if (strcmp(text, V.newpw))
            sys_status(_("The two don't match: the master password stays as it was."));
        else
            sys_status(vault_change_password(&V.v, V.newpw) == 1 ? _("The vault has its new master password.")
                                                                  : _("Not changed: the vault file can't be written."));
    }
    sx_wipe(V.newpw, sizeof V.newpw);
}

static void change_new(int button, const char *text, int ticked, void *data)
{
    (void) ticked; (void) data;
    if (button != 1 || !text || !V.open)
        return;
    if (chars(text) < VAULT_MIN_PASSWORD) {
        char m[200];
        snprintf(m, sizeof m, _("At least %d characters: the master password stays as it was."), VAULT_MIN_PASSWORD);
        sys_status(m);
        return;
    }
    snprintf(V.newpw, sizeof V.newpw, "%s", text);
    const char *const B[] = { _("Cancel"), _("Change") };
    SxAskOpts o = { .value = "", .select_to = -1, .secret = 1 };
    sx_ask_full(sys_app(), form_window(V.form), _("Change master password"), _("The same again:"), B, 2, &o,
                change_again, NULL);
}

static void on_change_pw(SxWidget *w, void *data)
{
    (void) w; (void) data;
    used();
    char q[300];
    snprintf(q, sizeof q, _("The new master password (at least %d characters):"), VAULT_MIN_PASSWORD);
    const char *const B[] = { _("Cancel"), _("Next") };
    SxAskOpts o = { .value = "", .select_to = -1, .secret = 1 };
    sx_ask_full(sys_app(), form_window(V.form), _("Change master password"), q, B, 2, &o, change_new, NULL);
}

/* ---- the page ---- */
static void on_set_fold(SxWidget *w, void *data)
{
    (void) w; (void) data;
    groups();
}

static SxWidget *button(SxWindow *win, const char *text, SxCallback cb)
{
    SxWidget *b = sx_button_new(win, text, SX_BUTTON_NORMAL);
    sx_widget_on_change(b, cb, NULL);
    return b;
}

static void load(SysForm *f)
{
    form_theme_load(f);                 /* the settings in the fold */
    read_settings();
    groups();
    if (V.open)
        fill_list();
}

static int apply(SysForm *f, char *msg, int len)
{
    int r = form_theme_apply(f, msg, len);
    read_settings();
    return r;
}

static void build(SysForm *f)
{
    SxWindow *win = form_window(f);
    lock_now(NULL);                     /* a page built anew starts locked */
    V.form = f;
    V.token = form_token(f);
    V.importing = 0;
    read_settings();
    form_on_free(f, page_gone, NULL);
    form_after(f, 10000, tick);
    form_full_width(f);

    /* the settings first, folded: nothing under the list */
    V.set_fold = sx_fold_header_new(win, _("Settings"), 0);
    sx_widget_on_change(V.set_fold, on_set_fold, NULL);
    form_line_left(f, &V.set_fold, 1);
    form_group(f, G_SET);
    form_setting_number(f, N_("Unused, locks after"), "vault", "lock-minutes", 1, 240, N_("minutes"), 5);
    form_setting_number(f, N_("Clear clipboard after"), "vault", "clip-seconds", 5, 600, N_("seconds"), 45);
    form_group(f, G_SET_OPEN);          /* these two only while the vault is open */
    SxWidget *rare[] = { button(win, _("Export…"), on_export), button(win, _("Change master password…"), on_change_pw) };
    form_line_left(f, rare, 2);
    form_group(f, 0);

    form_group(f, G_NONE);
    form_text(f, N_("At least 12 characters. Nobody can recover it"));
    V.c_pw = sx_entry_new(win, "", _("master password"));
    sx_entry_secret(V.c_pw, 1);
    sx_entry_chars(V.c_pw, 30);
    form_row(f, N_("Master password"), V.c_pw);
    V.c_pw2 = sx_entry_new(win, "", _("the same again"));
    sx_entry_secret(V.c_pw2, 1);
    sx_entry_chars(V.c_pw2, 30);
    sx_widget_on_change(V.c_pw2, on_create, NULL);
    form_row(f, N_("Again"), V.c_pw2);
    SxWidget *make[2] = { button(win, _("Generate"), on_gen_master),
                          sx_button_new(win, _("Create my vault"), SX_BUTTON_ACCENT) };
    sx_widget_on_change(make[1], on_create, NULL);
    form_line_left(f, make, 2);

    form_group(f, G_LOCKED);
    form_text(f, N_("Your passwords. The master password opens them."));
    V.l_pw = sx_entry_new(win, "", _("master password"));
    sx_entry_secret(V.l_pw, 1);
    sx_entry_chars(V.l_pw, 30);
    sx_widget_on_change(V.l_pw, on_open, NULL);
    SxWidget *op = sx_button_new(win, _("Open"), SX_BUTTON_ACCENT);
    sx_widget_on_change(op, on_open, NULL);
    SxWidget *lp[] = { V.l_pw, op };
    form_line(f, N_("Master password"), lp, 2);

    form_group(f, G_OPEN);
    V.search = sx_entry_new(win, "", _("Find… (name, user, site)"));
    sx_entry_search(V.search, 1);
    sx_entry_chars(V.search, 30);
    sx_entry_live(V.search, 1);
    sx_widget_on_change(V.search, on_search, NULL);
    SxWidget *top[] = { button(win, _("New…"), on_new), button(win, _("Import…"), on_import),
                        button(win, _("Lock"), on_lock) };
    form_item(f, V.search, top, 3);     /* find on the left, the buttons on the right */
    V.list = sx_list_new(win, NULL, 0, -1);
    sx_widget_on_change(V.list, on_pick, NULL);
    sx_list_on_action(V.list, on_action, NULL);
    form_fill(f, V.list, 280, 60);

    form_group(f, G_IMPORT);            /* an import's tick list, in the list's place */
    V.i_say = sx_para_new(win, "", SX_LABEL_NORMAL);
    form_wide(f, V.i_say);              /* what was found, as long as it needs */
    V.i_cancel = sx_button_new(win, _("Cancel"), SX_BUTTON_NORMAL);
    V.i_go = sx_button_new(win, "", SX_BUTTON_ACCENT);
    SxWidget *ib[] = { V.i_go, V.i_cancel };
    form_line_left(f, ib, 2);
    V.i_fold = sx_fold_new(win);
    form_fill(f, V.i_fold, 280, 60);
    form_group(f, 0);
    groups();
}

const SysPage page_vault = {
    .area = N_("Desktop"), .name = N_("slynxvault"), .id = "desktop/programs/slynxvault",
    .words = "slynxvault vault password passwords manager master import export pass keepass lock clipboard",
    .about = "Your passwords: one file, one master password.",
    .build = build, .load = load, .apply = apply,
    .wide = 1,
};
