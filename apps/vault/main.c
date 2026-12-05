/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* slynxvault: your passwords, in one file under one master password (vault.c: Argon2id,
 * AES-256-GCM, the names sealed too). Programs' own secrets are the keyring's; these are yours.
 *
 *   Locked: the master password, Open. No vault yet: Create my vault (the password twice, 12
 *   characters at least; Generate offers one, shown once: write it down).
 *   Open: Find on top, New… and Lock; the list on the left (its row icons: copy the password, on
 *   the clipboard for 45 seconds, copy the user, delete); the chosen one on the right: name, user,
 *   password (dots, the eye shows it; Generate; Copy), site, notes; Save, Delete.
 *
 *   Import… (pass, the keyring, Chromium, a CSV, a slynxvault export) and Export… (a file under its
 *   own password): import.c.
 *
 *   Ctrl+F find, Ctrl+N new, Ctrl+S save, Ctrl+L lock. It locks by itself after some minutes
 *   without a key or a click (slynxsys → Programs → slynxvault, 5 as it comes) and when it closes;
 *   locked, nothing of the vault is left in memory. No core dumps and no peeking by your other
 *   programs (PR_SET_DUMPABLE 0): a crash or a debugger doesn't hand the passwords out.
 *
 * Settings, ~/.config/slynx/vault (slynxsys writes them): lock-minutes = 5, clip-seconds = 45. */
#define _GNU_SOURCE
#include "slynx.h"
#include "vault.h"
#include "import.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/prctl.h>
#include <time.h>

enum { A_COPY, A_COPY_USER, A_DELETE, N_ACTS };
static const char *const ACT_ICON[N_ACTS] = { "dialog-password", "avatar-default", "edit-delete" };
static const char *const ACT_TIP[N_ACTS] = { N_("Copy password"), N_("Copy user"), N_("Delete") };

static struct {
    SxApp *app;
    SxWindow *win;
    Vault v;
    int open;                           /* the vault is open (else the locked view) */
    int creating;                       /* no vault yet: Create my vault */
    time_t used;                        /* the last key or click */
    int lock_min, clip_s;
    /* locked */
    SxWidget *title, *hint, *pw, *pw_eye, *pw2, *gen_master, *go, *say;
    /* open */
    SxWidget *search, *add, *lock, *list, *status, *imp, *exp;
    int *shown;                         /* the list's rows: indexes into v.e */
    const char **labels;
    int n_shown;
    int cur;                            /* the entry on the right (index into v.e), -1 a new one, -2 none */
    int dirty;
    SxWidget *l_name, *l_user, *l_pw, *l_url, *l_notes;
    SxWidget *name, *user, *pass, *eye, *gen, *copy, *url, *notes, *save, *del;
    int busy;
} V = { .cur = -2 };

static void used(void)
{
    V.used = time(NULL);
}

/* characters, not bytes: "Pässwort" is 8 */
static int chars(const char *s)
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

static void settings_saved(SxApp *app, const char *prog, void *data)
{
    (void) app; (void) data;
    if (!prog || !strcmp(prog, "vault"))
        read_settings();
}

static void status(const char *s)
{
    sx_label_set(V.status, s);
}

/* ---- the two views ---- */
static void show_view(void)
{
    SxWidget *locked[] = { V.title, V.hint, V.pw, V.pw_eye, V.go, V.say };
    SxWidget *open[] = { V.search, V.add, V.lock, V.imp, V.exp, V.list, V.status, V.l_name, V.l_user, V.l_pw, V.l_url, V.l_notes,
                         V.name, V.user, V.pass, V.eye, V.gen, V.copy, V.url, V.notes, V.save, V.del };
    for (size_t i = 0; i < sizeof locked / sizeof locked[0]; i++)
        sx_widget_show(locked[i], !V.open);
    sx_widget_show(V.pw2, !V.open && V.creating);
    sx_widget_show(V.gen_master, !V.open && V.creating);
    for (size_t i = 0; i < sizeof open / sizeof open[0]; i++)
        sx_widget_show(open[i], V.open);
    if (V.open) {
        int any = V.cur != -2;
        SxWidget *detail[] = { V.l_name, V.l_user, V.l_pw, V.l_url, V.l_notes, V.name, V.user, V.pass, V.eye,
                               V.gen, V.copy, V.url, V.notes, V.save, V.del };
        for (size_t i = 0; i < sizeof detail / sizeof detail[0]; i++)
            sx_widget_show(detail[i], any);
        sx_widget_show(V.del, V.cur >= 0);
    }
    sx_window_relayout(V.win);
    sx_window_redraw(V.win);
}

/* ---- the list ---- */
static void fill_list(void)
{
    free(V.shown);
    free(V.labels);
    V.shown = calloc((size_t) V.v.n + 1, sizeof *V.shown);
    V.labels = calloc((size_t) V.v.n + 1, sizeof *V.labels);
    V.n_shown = 0;
    const char *q = sx_entry_get(V.search);
    int sel = -1;
    for (int i = 0; i < V.v.n && V.shown && V.labels; i++) {
        const VaultEntry *e = &V.v.e[i];
        const char *n = vault_get(e, "name"), *u = vault_get(e, "user"), *s = vault_get(e, "url");
        if (*q && !sx_fold_contains(n ? n : "", q) && !sx_fold_contains(u ? u : "", q) &&
            !sx_fold_contains(s ? s : "", q))
            continue;
        if (i == V.cur)
            sel = V.n_shown;
        V.shown[V.n_shown] = i;
        V.labels[V.n_shown++] = n ? n : "";
    }
    sx_list_set_items(V.list, V.labels, V.n_shown, sel);
    for (int i = 0; i < V.n_shown; i++)
        sx_list_row_actions(V.list, i, ACT_ICON, ACT_TIP, N_ACTS);
}

/* ---- the entry on the right ---- */
static void detail_show(int i)
{
    V.cur = i;
    const VaultEntry *e = i >= 0 ? &V.v.e[i] : NULL;
    const char *g;
    sx_entry_set(V.name, e && (g = vault_get(e, "name")) ? g : "");
    sx_entry_set(V.user, e && (g = vault_get(e, "user")) ? g : "");
    sx_entry_set(V.pass, e && (g = vault_get(e, "password")) ? g : "");
    sx_entry_set(V.url, e && (g = vault_get(e, "url")) ? g : "");
    sx_textbox_set(V.notes, e && (g = vault_get(e, "notes")) ? g : "");
    sx_entry_secret(V.pass, 1);         /* dots again for each one */
    V.dirty = 0;
    show_view();
}

static int save_entry(void)
{
    const char *name = sx_entry_get(V.name);
    if (!*name) {
        status(_("It needs a name."));
        sx_window_focus(V.win, V.name);
        return 0;
    }
    int other = vault_find(&V.v, name);
    if (other >= 0 && other != V.cur) {
        status(_("There is one with that name already."));
        return 0;
    }
    VaultEntry *e = V.cur >= 0 ? &V.v.e[V.cur] : vault_add(&V.v);
    if (!e)
        return 0;
    vault_set(e, "name", name);
    vault_set(e, "user", sx_entry_get(V.user));
    vault_set(e, "password", sx_entry_get(V.pass));
    vault_set(e, "url", sx_entry_get(V.url));
    vault_set(e, "notes", sx_textbox_get(V.notes));
    char keep[512];
    snprintf(keep, sizeof keep, "%s", name);
    vault_sort(&V.v);
    V.cur = vault_find(&V.v, keep);
    if (vault_save(&V.v) != 1) {
        status(_("Not saved: the vault file can't be written."));
        return 0;
    }
    V.dirty = 0;
    fill_list();
    show_view();
    status(_("Saved."));
    return 1;
}

static void on_save(SxWidget *w, void *d)
{
    (void) w; (void) d;
    used();
    save_entry();
}

static void delete_answer(int button, void *data)
{
    (void) data;
    if (button != 1 || !V.open || V.cur < 0)
        return;
    vault_remove(&V.v, V.cur);
    if (vault_save(&V.v) != 1)
        status(_("Not saved: the vault file can't be written."));
    else
        status(_("Deleted."));
    fill_list();
    detail_show(-2);
}

static void delete_full(int button, const char *text, int ticked, void *data)
{
    (void) text; (void) ticked;
    delete_answer(button, data);
}

static void on_delete(SxWidget *w, void *d)
{
    (void) w; (void) d;
    used();
    if (V.cur < 0)
        return;
    const char *n = vault_get(&V.v.e[V.cur], "name");
    char q[600];
    snprintf(q, sizeof q, _("Delete %s? It's gone for good."), n ? n : "");
    const char *const B[] = { _("Cancel"), _("Delete") };
    SxAskOpts o = { .select_to = -1, .danger = 1 };
    sx_ask_full(V.app, V.win, _("Delete"), q, B, 2, &o, delete_full, NULL);
}

static void copy_field(int i, const char *key)
{
    const char *s = vault_get(&V.v.e[i], key);
    if (!s || !*s) {
        status(!strcmp(key, "user") ? _("This one has no user name.") : _("This one has no password."));
        return;
    }
    int pw = !strcmp(key, "password");
    sx_clip_set(V.app, s, pw ? V.clip_s * 1000 : 0);
    char msg[200];
    if (pw)
        snprintf(msg, sizeof msg, _("The password is on the clipboard for %d seconds."), V.clip_s);
    else
        snprintf(msg, sizeof msg, "%s", _("The user name is on the clipboard."));
    status(msg);
}

static int leave_ok(void)               /* unsaved changes on the right: they go (said so) */
{
    if (V.dirty)
        status(_("Not saved: the changes went."));
    return 1;
}

static void on_pick(SxWidget *w, void *d)
{
    (void) d;
    used();
    int r = sx_list_get(w);
    if (r < 0 || r >= V.n_shown || V.shown[r] == V.cur)
        return;
    leave_ok();
    detail_show(V.shown[r]);
}

static void on_action(SxWidget *w, int row, int act, void *d)
{
    (void) w; (void) d;
    used();
    if (row < 0 || row >= V.n_shown)
        return;
    int i = V.shown[row];
    if (i != V.cur) {                   /* the list marks it: the right side shows it too */
        leave_ok();
        detail_show(i);
    }
    if (act == A_COPY)
        copy_field(i, "password");
    else if (act == A_COPY_USER)
        copy_field(i, "user");
    else if (act == A_DELETE)
        on_delete(NULL, NULL);
}

static void on_add(SxWidget *w, void *d)
{
    (void) w; (void) d;
    used();
    leave_ok();
    sx_list_set(V.list, -1);
    detail_show(-1);
    char g[21];
    if (sx_password(g, 20))
        sx_entry_set(V.pass, g);        /* a good one ready; type over it for your own */
    sx_wipe(g, sizeof g);
    status(_("A new one: a name, then Save."));
    sx_window_focus(V.win, V.name);
}

static void on_eye(SxWidget *w, void *d)
{
    (void) w;
    used();
    SxWidget *f = d;
    static int shown_pw, shown_master;
    int *s = f == V.pass ? &shown_pw : &shown_master;
    *s = !*s;
    sx_entry_secret(f, !*s);
}

static void on_gen(SxWidget *w, void *d)
{
    (void) w; (void) d;
    used();
    char g[21];
    if (sx_password(g, 20)) {
        sx_entry_set(V.pass, g);
        V.dirty = 1;
        status(_("A new password, not saved yet."));
    }
    sx_wipe(g, sizeof g);
}

static void on_copy(SxWidget *w, void *d)
{
    (void) w; (void) d;
    used();
    const char *p = sx_entry_get(V.pass);
    if (!*p)
        return;
    sx_clip_set(V.app, p, V.clip_s * 1000);
    char msg[200];
    snprintf(msg, sizeof msg, _("The password is on the clipboard for %d seconds."), V.clip_s);
    status(msg);
}

static void on_edit(SxWidget *w, void *d)
{
    (void) w; (void) d;
    used();
    V.dirty = 1;
}

static void on_search(SxWidget *w, void *d)
{
    (void) w; (void) d;
    used();
    fill_list();
}

/* ---- lock, open, create ---- */
static void lock_now(const char *why)
{
    if (!V.open)
        return;
    import_forget();                    /* an import's window and what it found go too */
    sx_entry_set(V.name, "");           /* the fields' copies first, then the vault */
    sx_entry_set(V.user, "");
    sx_entry_set(V.pass, "");
    sx_entry_set(V.url, "");
    sx_textbox_set(V.notes, "");
    sx_entry_set(V.search, "");
    sx_list_set_items(V.list, NULL, 0, -1);
    free(V.shown);
    free(V.labels);
    V.shown = NULL;
    V.labels = NULL;
    V.n_shown = 0;
    vault_close(&V.v);
    V.open = 0;
    V.cur = -2;
    V.dirty = 0;
    sx_entry_set(V.pw, "");
    sx_entry_secret(V.pw, 1);
    sx_label_set(V.say, why ? why : "");
    show_view();
    sx_window_focus(V.win, V.pw);
}

static void on_lock(SxWidget *w, void *d)
{
    (void) w; (void) d;
    lock_now(_("Locked."));
}

static void idle_check(SxApp *app, void *d)
{
    (void) d;
    if (V.open && time(NULL) - V.used >= (time_t) V.lock_min * 60) {
        char msg[200];
        snprintf(msg, sizeof msg,
                 V.dirty ? ngettext("Locked after %d minute without use; the changes went.",
                                    "Locked after %d minutes without use; the changes went.", V.lock_min)
                         : ngettext("Locked after %d minute without use.", "Locked after %d minutes without use.",
                                    V.lock_min),
                 V.lock_min);
        lock_now(msg);
    }
    sx_after(app, 10000, idle_check, NULL);
}

static void opened(void)
{
    V.open = 1;
    V.creating = 0;
    used();
    sx_entry_set(V.pw, "");
    sx_entry_set(V.pw2, "");
    vault_sort(&V.v);
    fill_list();
    detail_show(-2);
    char msg[120];
    snprintf(msg, sizeof msg, ngettext("%d password.", "%d passwords.", V.v.n), V.v.n);
    status(msg);
    sx_window_focus(V.win, V.search);
}

/* Argon2id takes half a second: the "Opening …" is drawn first, then the work */
static void do_go(SxApp *app, void *d)
{
    (void) app; (void) d;
    const char *pw = sx_entry_get(V.pw);
    int r = V.creating ? vault_create(&V.v, vault_default_path(), pw) : vault_open(&V.v, vault_default_path(), pw);
    V.busy = 0;
    sx_widget_disable(V.go, 0);
    if (r == 1) {
        sx_label_set(V.say, "");
        opened();
        if (V.creating == 0 && V.v.n == 0)
            status(_("Your vault is ready. New… adds the first password."));
        return;
    }
    sx_entry_set(V.pw, "");
    sx_label_set(V.say, r == 0 ? _("That's not the password (or the file was changed).")
                               : V.creating ? _("The vault can't be written.") : _("The vault can't be read."));
    sx_window_focus(V.win, V.pw);
}

static void on_go(SxWidget *w, void *d)
{
    (void) w; (void) d;
    if (V.busy || V.open)
        return;
    const char *pw = sx_entry_get(V.pw);
    if (!*pw)
        return;
    if (V.creating) {
        if (chars(pw) < VAULT_MIN_PASSWORD) {
            char msg[200];
            snprintf(msg, sizeof msg, _("At least %d characters: it's all that stands between the file and whoever "
                                        "has it."),
                     VAULT_MIN_PASSWORD);
            sx_label_set(V.say, msg);
            return;
        }
        if (strcmp(pw, sx_entry_get(V.pw2))) {
            sx_label_set(V.say, _("The two don't match."));
            sx_window_focus(V.win, V.pw2);
            return;
        }
    }
    V.busy = 1;
    sx_widget_disable(V.go, 1);
    sx_label_set(V.say, V.creating ? _("Making it …") : _("Opening …"));
    sx_after(V.app, 30, do_go, NULL);
}

static void on_gen_master(SxWidget *w, void *d)
{
    (void) w; (void) d;
    char g[25];
    if (!sx_password(g, 24))
        return;
    sx_entry_set(V.pw, g);
    sx_entry_set(V.pw2, g);
    sx_entry_secret(V.pw, 0);           /* shown, once: you write it down */
    sx_label_set(V.say, _("Write it down somewhere safe: without it nobody opens the vault, you neither."));
    sx_wipe(g, sizeof g);
}

/* ---- Import…, Export… (import.c) ---- */
static void ui_changed(void)
{
    used();
    if (V.cur >= 0)                     /* sorted anew: the one on the right is found by its name again */
        V.cur = vault_find(&V.v, sx_entry_get(V.name));
    fill_list();
    show_view();
}

static VaultUi ui(void)
{
    return (VaultUi) { V.app, V.win, &V.v, status, ui_changed };
}

static void on_import(SxWidget *w, void *d)
{
    (void) w; (void) d;
    used();
    VaultUi u = ui();
    import_menu(&u);
}

static void on_export(SxWidget *w, void *d)
{
    (void) w; (void) d;
    used();
    if (!V.v.n) {
        status(_("Nothing to export yet."));
        return;
    }
    VaultUi u = ui();
    export_start(&u);
}

/* ---- keys ---- */
static int on_key(SxWindow *w, KeySym ks, unsigned state, void *d)
{
    (void) w; (void) d;
    used();
    if (!V.open || !(state & ControlMask))
        return 0;
    switch (ks) {
    case XK_f: case XK_F: sx_window_focus(V.win, V.search); return 1;
    case XK_n: case XK_N: on_add(NULL, NULL); return 1;
    case XK_s: case XK_S: if (V.cur != -2) save_entry(); return 1;
    case XK_l: case XK_L: on_lock(NULL, NULL); return 1;
    }
    return 0;
}

/* ---- layout and paint ---- */
static void layout(SxWindow *w, void *d)
{
    (void) d;
    if (!V.del)                         /* the window lays itself out once before its widgets exist */
        return;
    SxApp *a = w->app;
    int pad = sx_px(a, 12), ch = sx_control_height(a);
    if (!V.open) {                      /* one column in the middle */
        int cw = sx_px(a, 380), x = (w->w - cw) / 2, y = w->h / 4;
        int th, tw;
        sx_widget_size(V.title, &tw, &th);
        sx_widget_place(V.title, x, y, cw, th);
        y += th + pad;
        int hh = sx_para_height(V.hint, cw);
        sx_widget_place(V.hint, x, y, cw, hh);
        y += hh + pad;
        sx_widget_place(V.pw, x, y, cw - ch - pad / 2, ch);
        sx_widget_place(V.pw_eye, x + cw - ch, y, ch, ch);
        y += ch + pad / 2;
        if (V.creating) {
            sx_widget_place(V.pw2, x, y, cw - ch - pad / 2, ch);
            y += ch + pad;
            int gw, gh;
            sx_widget_size(V.gen_master, &gw, &gh);
            sx_widget_place(V.gen_master, x, y, gw, ch);
        } else {
            y += pad / 2;
        }
        int bw, bh;
        sx_widget_size(V.go, &bw, &bh);
        sx_widget_place(V.go, x + cw - bw, y, bw, ch);
        y += ch + pad;
        sx_widget_place(V.say, x, y, cw, sx_para_height(V.say, cw));
        return;
    }
    int left = w->w * 2 / 5 < sx_px(a, 260) ? sx_px(a, 260) : w->w * 2 / 5;
    int bw, bh, lw, lh;
    sx_widget_size(V.lock, &bw, &bh);
    sx_widget_place(V.lock, w->w - pad - bw, pad, bw, ch);
    int aw, ew, iw, gap = pad / 2;
    sx_widget_size(V.add, &aw, &bh);
    sx_widget_size(V.exp, &ew, &bh);
    sx_widget_size(V.imp, &iw, &bh);
    int bx = w->w - pad - bw - gap - aw;
    sx_widget_place(V.add, bx, pad, aw, ch);
    bx -= gap + ew;
    sx_widget_place(V.exp, bx, pad, ew, ch);
    bx -= gap + iw;
    sx_widget_place(V.imp, bx, pad, iw, ch);
    sx_widget_place(V.search, pad, pad, left - pad, ch);
    sx_widget_size(V.status, &lw, &lh);
    sx_widget_place(V.status, pad, w->h - pad - lh, w->w - 2 * pad, lh);
    int top = pad + ch + pad, bottom = w->h - pad - lh - pad / 2;
    sx_widget_place(V.list, pad, top, left - pad, bottom - top);
    /* the chosen one: labels in a column, fields after */
    int x = left + 2 * pad, labw = sx_px(a, 90), fx = x + labw, fw = w->w - pad - fx, y = top;
    SxWidget *labs[] = { V.l_name, V.l_user, V.l_pw, V.l_url };
    SxWidget *fields[] = { V.name, V.user, V.pass, V.url };
    for (int i = 0; i < 4; i++) {
        sx_widget_size(labs[i], &lw, &lh);
        sx_widget_place(labs[i], x, y + (ch - lh) / 2, labw - pad / 2, lh);
        int this_w = fw, rows = 1;
        if (fields[i] == V.pass) {      /* the eye beside it; Generate and Copy too, or under it when narrow */
            int gw, cw2, gh;
            sx_widget_size(V.gen, &gw, &gh);
            sx_widget_size(V.copy, &cw2, &gh);
            int beside = fw - ch - gw - cw2 - 3 * (pad / 2) >= sx_px(a, 220);
            this_w = fw - ch - pad / 2 - (beside ? gw + cw2 + 2 * (pad / 2) : 0);
            sx_widget_place(V.eye, fx + this_w + pad / 2, y, ch, ch);
            int bx = beside ? fx + this_w + ch + pad : fx, gy = beside ? y : y + ch + pad / 2;
            sx_widget_place(V.gen, bx, gy, gw, ch);
            sx_widget_place(V.copy, bx + gw + pad / 2, gy, cw2, ch);
            rows = beside ? 1 : 2;
        }
        sx_widget_place(fields[i], fx, y, this_w, ch);
        y += rows * (ch + pad / 2);
    }
    sx_widget_size(V.l_notes, &lw, &lh);
    sx_widget_place(V.l_notes, x, y + (ch - lh) / 2, labw - pad / 2, lh);
    int sw, sh;
    sx_widget_size(V.save, &sw, &sh);
    int by = bottom - ch;
    sx_widget_place(V.notes, fx, y, fw, by - pad - y);
    sx_widget_place(V.save, w->w - pad - sw, by, sw, ch);
    int dw;
    sx_widget_size(V.del, &dw, &sh);
    sx_widget_place(V.del, fx, by, dw, ch);
}

static void paint(SxWindow *w, SxCanvas *c, void *d)
{
    (void) d;
    SxTheme *t = &w->app->theme;
    sx_fill(c, &t->bg, 0, 0, w->w, w->h);
    if (V.open) {
        int left = w->w * 2 / 5 < sx_px(w->app, 260) ? sx_px(w->app, 260) : w->w * 2 / 5;
        sx_fill(c, &t->border, left + sx_px(w->app, 6), 0, 1, w->h);
    }
}

static void on_close(SxWindow *w, void *d)
{
    (void) d;
    lock_now(NULL);
    sx_window_close(w);
}

int main(void)
{
    prctl(PR_SET_DUMPABLE, 0, 0, 0, 0); /* no core dump, no ptrace by the user's other programs */
    SxApp *a = sx_open();
    if (!a) {
        fprintf(stderr, "slynxvault: no X display\n");
        return 1;
    }
    V.app = a;
    read_settings();
    a->on_settings = settings_saved;
    V.creating = !vault_exists(vault_default_path());
    V.win = sx_window_new(a, _("slynxvault"), 960, 620, 640, 420, paint, layout, NULL);
    sx_window_main(V.win);
    V.win->on_key = on_key;
    V.win->on_close = on_close;

    V.title = sx_label_new(V.win, V.creating ? _("Create my vault") : _("slynxvault"), SX_LABEL_HEADING);
    V.hint = sx_para_new(V.win,
                         V.creating ? _("Your passwords, in one file only this password opens. At least 12 "
                                        "characters, typed twice. Nobody can get them back without it.")
                                    : _("Your passwords. The master password opens them."),
                         SX_LABEL_DIM);
    V.pw = sx_entry_new(V.win, "", V.creating ? _("master password") : _("master password"));
    sx_entry_secret(V.pw, 1);
    sx_widget_on_change(V.pw, on_go, NULL);
    V.pw_eye = sx_button_new(V.win, "", SX_BUTTON_NORMAL);
    sx_button_set_icon(V.pw_eye, "view-reveal", _("Show the password"));
    sx_widget_on_change(V.pw_eye, on_eye, V.pw);
    V.pw_eye->focusable = 0;            /* Tab goes on to the next field, not to the eye */
    V.pw2 = sx_entry_new(V.win, "", _("the same again"));
    sx_entry_secret(V.pw2, 1);
    sx_widget_on_change(V.pw2, on_go, NULL);
    V.gen_master = sx_button_new(V.win, _("Generate"), SX_BUTTON_NORMAL);
    sx_widget_on_change(V.gen_master, on_gen_master, NULL);
    V.go = sx_button_new(V.win, V.creating ? _("Create") : _("Open"), SX_BUTTON_ACCENT);
    sx_widget_on_change(V.go, on_go, NULL);
    V.say = sx_para_new(V.win, "", SX_LABEL_DIM);

    V.search = sx_entry_new(V.win, "", _("Find… (name, user, site)"));
    sx_entry_live(V.search, 1);
    sx_widget_on_change(V.search, on_search, NULL);
    V.add = sx_button_new(V.win, _("New…"), SX_BUTTON_NORMAL);
    sx_widget_on_change(V.add, on_add, NULL);
    V.lock = sx_button_new(V.win, _("Lock"), SX_BUTTON_NORMAL);
    sx_widget_on_change(V.lock, on_lock, NULL);
    V.imp = sx_button_new(V.win, _("Import…"), SX_BUTTON_NORMAL);
    sx_widget_on_change(V.imp, on_import, NULL);
    V.exp = sx_button_new(V.win, _("Export…"), SX_BUTTON_NORMAL);
    sx_widget_on_change(V.exp, on_export, NULL);
    V.list = sx_list_new(V.win, NULL, 0, -1);
    sx_widget_on_change(V.list, on_pick, NULL);
    sx_list_on_action(V.list, on_action, NULL);
    V.status = sx_label_new(V.win, "", SX_LABEL_DIM);
    V.l_name = sx_label_new(V.win, _("Name"), SX_LABEL_DIM);
    V.l_user = sx_label_new(V.win, _("User"), SX_LABEL_DIM);
    V.l_pw = sx_label_new(V.win, _("Password"), SX_LABEL_DIM);
    V.l_url = sx_label_new(V.win, _("Site"), SX_LABEL_DIM);
    V.l_notes = sx_label_new(V.win, _("Notes"), SX_LABEL_DIM);
    V.name = sx_entry_new(V.win, "", _("web/example.com"));
    V.user = sx_entry_new(V.win, "", "");
    V.pass = sx_entry_new(V.win, "", "");
    sx_entry_secret(V.pass, 1);
    V.eye = sx_button_new(V.win, "", SX_BUTTON_NORMAL);
    sx_button_set_icon(V.eye, "view-reveal", _("Show the password"));
    sx_widget_on_change(V.eye, on_eye, V.pass);
    V.eye->focusable = 0;
    V.gen = sx_button_new(V.win, _("Generate"), SX_BUTTON_NORMAL);
    sx_widget_on_change(V.gen, on_gen, NULL);
    V.copy = sx_button_new(V.win, _("Copy"), SX_BUTTON_NORMAL);
    sx_widget_on_change(V.copy, on_copy, NULL);
    V.url = sx_entry_new(V.win, "", _("https://…"));
    V.notes = sx_textbox_new(V.win, "", 4);
    sx_textbox_wrap(V.notes, 1);
    SxWidget *edits[] = { V.name, V.user, V.pass, V.url, V.notes };
    for (size_t i = 0; i < sizeof edits / sizeof edits[0]; i++) {
        if (edits[i] != V.notes)
            sx_entry_live(edits[i], 1);
        sx_widget_on_change(edits[i], on_edit, NULL);
    }
    V.save = sx_button_new(V.win, _("Save"), SX_BUTTON_ACCENT);
    sx_widget_on_change(V.save, on_save, NULL);
    V.del = sx_button_new(V.win, _("Delete…"), SX_BUTTON_NORMAL);
    sx_widget_on_change(V.del, on_delete, NULL);

    show_view();
    sx_window_focus(V.win, V.pw);
    sx_after(a, 10000, idle_check, NULL);
    sx_main(a);
    lock_now(NULL);                     /* whatever ended it: nothing stays */
    return 0;
}
