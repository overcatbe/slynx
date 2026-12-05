/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* slynxvault's Import… and Export….
 *
 * Import, from:
 *   pass            ~/.password-store: every entry through gpg (gpg-agent asks for the passphrase
 *                   once), straight into memory; the store stays as it is
 *   the keyring     every unlocked item of the Secret Service (slynx-keyring, gnome-keyring …), as a
 *                   copy: programs keep theirs. Their binary keys (Chromium's, Signal's) aren't
 *                   ticked: they mean nothing to a person
 *   Chromium        its own password database (slynxsys's passio.c reads it)
 *   a CSV file      Chromium's, Firefox's, Bitwarden's export (passio.c)
 *   a slynxvault export   another vault file, with its own password
 * Each shows what it found in a window, by type (the first part of the name): ticked unless the
 * vault has that name already; Import takes the ticked ones (a name taken gets " 2", " 3" …).
 * Names as pass has them: type/site/user.
 *
 * Export: every entry into a file you choose, under its own password (12 characters at least,
 * twice): the vault's format, so Import reads it back, here or on another machine.
 *
 * Nothing found is written anywhere but into the vault; what an import holds is wiped when its
 * window closes, and when slynxvault locks. */
#define _GNU_SOURCE
#include "import.h"
#include "pass.h"
#include "passio.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

typedef struct {
    char *name, *user, *password, *url, *notes;
    int take;                           /* ticked as it comes */
    int exists;                         /* the vault has that name */
} Cand;

static VaultUi UI;
static int ACTIVE;                      /* an import or export is going on: done not called yet */

static void finish(void)                /* every way an import or export ends comes here, once */
{
    if (!ACTIVE)
        return;
    ACTIVE = 0;
    if (UI.done)
        UI.done();
}
static struct {
    Cand *c;
    int n, cap;
    SxWindow *win;
    SxWidget *fold, *go, *cancel, *say;
    char title[200];
} IM;

/* pass, read one by one */
static struct {
    char (*names)[256];
    int n, i, failed, running;
} PD;

static char *dup0(const char *s)
{
    return strdup(s ? s : "");
}

static void wipe_str(char *s)
{
    if (s) {
        sx_wipe(s, strlen(s));
        free(s);
    }
}

static void cands_free(void)
{
    for (int i = 0; i < IM.n; i++) {
        Cand *c = &IM.c[i];
        wipe_str(c->name), wipe_str(c->user), wipe_str(c->password), wipe_str(c->url), wipe_str(c->notes);
    }
    free(IM.c);
    IM.c = NULL;
    IM.n = IM.cap = 0;
}

static void cand_add(const char *name, const char *user, const char *password, const char *url, const char *notes,
                     int take)
{
    if (!password || !*password || !name || !*name)
        return;
    if (IM.n == IM.cap) {
        int cap = IM.cap ? IM.cap * 2 : 64;
        Cand *n = calloc((size_t) cap, sizeof *n);
        if (!n)
            return;
        if (IM.n)
            memcpy(n, IM.c, (size_t) IM.n * sizeof *n);
        free(IM.c);
        IM.c = n;
        IM.cap = cap;
    }
    Cand *c = &IM.c[IM.n++];
    c->name = dup0(name), c->user = dup0(user), c->password = dup0(password), c->url = dup0(url);
    c->notes = dup0(notes);
    c->exists = vault_find(UI.v, name) >= 0;
    c->take = take && !c->exists;
}

/* ---- the window: what was found, by type, ticked ---- */
static void count_ticked(void)
{
    int t = 0;
    for (int i = 0; i < sx_fold_count(IM.fold); i++)
        t += sx_fold_checked(IM.fold, i);
    char b[80];
    snprintf(b, sizeof b, ngettext("Import %d", "Import %d", t), t);
    sx_button_set_text(IM.go, b);
    sx_widget_disable(IM.go, t == 0);
    sx_window_relayout(IM.win);
}

static void on_tick(SxWidget *w, void *d)
{
    (void) w; (void) d;
    count_ticked();
}

static void im_destroy(void)            /* the window and what it found, wiped */
{
    if (IM.win) {
        SxWindow *w = IM.win;
        IM.win = NULL;
        sx_window_close(w);
    }
    cands_free();
}

static void im_close(void)
{
    im_destroy();
    finish();
}

static void im_close_cb(SxWindow *w, void *d)
{
    (void) w; (void) d;
    im_close();
}

static void on_cancel(SxWidget *w, void *d)
{
    (void) w; (void) d;
    im_close();
}

static void on_import(SxWidget *w, void *d)
{
    (void) w; (void) d;
    int added = 0;
    for (int k = 0; k < sx_fold_count(IM.fold); k++) {
        if (!sx_fold_checked(IM.fold, k))
            continue;
        Cand *c = sx_fold_data(IM.fold, k);
        char name[600];
        snprintf(name, sizeof name, "%s", c->name);
        for (int n = 2; vault_find(UI.v, name) >= 0 && n < 1000; n++)     /* a name only once */
            snprintf(name, sizeof name, "%s %d", c->name, n);
        VaultEntry *e = vault_add(UI.v);
        if (!e)
            break;
        vault_set(e, "name", name);
        vault_set(e, "user", c->user);
        vault_set(e, "password", c->password);
        vault_set(e, "url", c->url);
        vault_set(e, "notes", c->notes);
        added++;
    }
    vault_sort(UI.v);
    int saved = added ? vault_save(UI.v) == 1 : 1;
    char msg[200];
    if (!saved)
        snprintf(msg, sizeof msg, "%s", _("Not saved: the vault file can't be written."));
    else
        snprintf(msg, sizeof msg, ngettext("%d password came in.", "%d passwords came in.", added), added);
    im_destroy();
    UI.changed();
    UI.status(msg);
    finish();
}

static void im_layout(SxWindow *w, void *d)
{
    (void) d;
    if (!IM.cancel)
        return;
    SxApp *a = w->app;
    int pad = sx_px(a, 12), ch = sx_control_height(a), gw, cw, h;
    sx_widget_size(IM.go, &gw, &h);
    sx_widget_size(IM.cancel, &cw, &h);
    int sh = sx_para_height(IM.say, w->w - 2 * pad);
    sx_widget_place(IM.say, pad, pad, w->w - 2 * pad, sh);
    int top = pad + sh + pad / 2, by = w->h - pad - ch;
    sx_widget_place(IM.fold, pad, top, w->w - 2 * pad, by - pad - top);
    sx_widget_place(IM.go, w->w - pad - gw, by, gw, ch);
    sx_widget_place(IM.cancel, w->w - pad - gw - pad / 2 - cw, by, cw, ch);
}

static void im_paint(SxWindow *w, SxCanvas *c, void *d)
{
    (void) d;
    sx_fill(c, &w->app->theme.bg, 0, 0, w->w, w->h);
}

static int by_cand_name(const void *a, const void *b)
{
    return strcasecmp(((const Cand *) a)->name, ((const Cand *) b)->name);
}

static void im_show(void)
{
    if (IM.n == 0) {
        UI.status(_("Nothing found to import."));
        cands_free();
        finish();
        return;
    }
    qsort(IM.c, (size_t) IM.n, sizeof *IM.c, by_cand_name);
    int have = 0;
    for (int i = 0; i < IM.n; i++)
        have += IM.c[i].exists;
    IM.cancel = NULL;
    IM.win = sx_window_new(UI.app, IM.title, 560, 640, 400, 360, im_paint, im_layout, NULL);
    IM.win->on_close = im_close_cb;
    char say[400];
    if (have)
        snprintf(say, sizeof say, ngettext("%d found; %d is in the vault already (not ticked).",
                                           "%d found; %d are in the vault already (not ticked).", have),
                 IM.n, have);
    else
        snprintf(say, sizeof say, ngettext("%d found.", "%d found.", IM.n), IM.n);
    IM.say = sx_para_new(IM.win, say, SX_LABEL_DIM);
    IM.fold = sx_fold_new(IM.win);
    sx_fold_on_select(IM.fold, on_tick, NULL);
    char types[64][64];
    int n_types = 0, sec[64];
    for (int i = 0; i < IM.n; i++) {
        char t[64];
        const char *slash = strchr(IM.c[i].name, '/');
        snprintf(t, sizeof t, "%.*s", slash ? (int) (slash - IM.c[i].name) : 0, IM.c[i].name);
        if (!*t)
            snprintf(t, sizeof t, "%s", _("other"));
        int s = -1;
        for (int k = 0; k < n_types; k++)
            if (!strcmp(types[k], t))
                s = sec[k];
        if (s < 0 && n_types < 64) {
            snprintf(types[n_types], sizeof types[0], "%s", t);
            s = sec[n_types++] = sx_fold_section(IM.fold, t);
        }
        char label[700];
        snprintf(label, sizeof label, IM.c[i].exists ? _("%s (in the vault)") : "%s", IM.c[i].name);
        sx_fold_item(IM.fold, s, label, IM.c[i].take, &IM.c[i]);
    }
    IM.cancel = sx_button_new(IM.win, _("Cancel"), SX_BUTTON_NORMAL);
    sx_widget_on_change(IM.cancel, on_cancel, NULL);
    IM.go = sx_button_new(IM.win, "", SX_BUTTON_ACCENT);
    sx_widget_on_change(IM.go, on_import, NULL);
    count_ticked();
}

static void im_begin(const char *title)
{
    if (IM.win)
        im_destroy();
    cands_free();
    snprintf(IM.title, sizeof IM.title, "%s", title);
}

/* ---- from pass: one entry after the other through gpg ---- */
static void pd_next(void);

static void pd_done(int ok, const char *out, void *data)
{
    (void) data;
    if (!PD.running)
        return;
    if (ok) {
        PassEntry e;
        pass_parse(out, &e);
        cand_add(PD.names[PD.i], e.user, e.password, e.url, e.notes, 1);
        sx_wipe(&e, sizeof e);
    } else if (PD.i == 0) {             /* the first one already: no passphrase, or no key */
        PD.running = 0;
        free(PD.names);
        PD.names = NULL;
        UI.status(_("GnuPG didn't open the store (the passphrase was wrong, or the window was closed)."));
        finish();
        return;
    } else {
        PD.failed++;
    }
    PD.i++;
    pd_next();
}

static void pd_next(void)
{
    if (PD.i >= PD.n) {
        PD.running = 0;
        free(PD.names);
        PD.names = NULL;
        if (PD.failed) {
            char m[200];
            snprintf(m, sizeof m, ngettext("%d entry couldn't be read.", "%d entries couldn't be read.", PD.failed),
                     PD.failed);
            UI.status(m);
        } else {
            UI.status(_("Tick what should come in."));
        }
        im_show();
        return;
    }
    char m[200];
    snprintf(m, sizeof m, _("Reading pass: %d of %d …"), PD.i + 1, PD.n);
    UI.status(m);
    if (pass_decrypt(UI.app, PD.names[PD.i], pd_done, NULL) < 0) {
        PD.failed++;
        PD.i++;
        pd_next();
    }
}

static void from_pass(void)
{
    if (PD.running)
        return;
    im_begin(_("Import from pass"));
    PD.names = calloc(PASS_MAX, sizeof *PD.names);
    PD.n = PD.names ? pass_list(PD.names, PASS_MAX) : 0;
    PD.i = PD.failed = 0;
    if (PD.n == 0) {
        free(PD.names);
        PD.names = NULL;
        char m[400];
        snprintf(m, sizeof m, _("No pass store with entries in %s."), pass_dir());
        UI.status(m);
        finish();
        return;
    }
    PD.running = 1;
    UI.status(_("GnuPG may ask for your passphrase, once."));
    pd_next();
}

/* ---- from the keyring: a copy of every unlocked item ---- */
static void clean_label(const char *in, char *out, size_t n)   /* a / would make folders */
{
    size_t k = 0;
    for (; *in && k + 1 < n; in++)
        out[k++] = *in == '/' ? '-' : *in;
    out[k] = 0;
}

static void from_keyring(void)
{
    im_begin(_("Import from the keyring"));
    SxSecretItem *it = calloc(1000, sizeof *it);
    int n = it ? sx_secret_list(it, 1000) : 0;
    if (!n) {
        free(it);
        UI.status(_("The keyring gave nothing (none there, it's locked, or none answers)."));
        finish();
        return;
    }
    static const char *const USERS[] = { "username", "user", "account", "login", "email", "setting-name" };
    static const char *const URLS[] = { "origin_url", "url", "uri", "server", "host", "service" };
    for (int i = 0; i < n; i++) {
        char label[256], name[300], user[256] = "", url[512] = "", notes[1400];
        clean_label(it[i].label, label, sizeof label);
        snprintf(name, sizeof name, "keyring/%s", *label ? label : _("unnamed"));
        for (size_t k = 0; k < sizeof USERS / sizeof USERS[0] && !*user; k++)
            sx_secret_attr(&it[i], USERS[k], user, sizeof user);
        for (size_t k = 0; k < sizeof URLS / sizeof URLS[0] && !*url; k++)
            sx_secret_attr(&it[i], URLS[k], url, sizeof url);
        snprintf(notes, sizeof notes, "%s\n%s", _("From the keyring. Its attributes:"), it[i].attrs);
        /* a program's binary key (Chromium's, Signal's …) means nothing to a person: not ticked,
         * and only text goes in at all */
        int blob = !it[i].text || strcasestr(it[i].label, "Safe Storage") || it[i].len > 512;
        if (it[i].text)
            cand_add(name, user, it[i].secret, url, notes, !blob);
    }
    sx_secret_list_free(it, n);
    free(it);
    im_show();
}

/* ---- from Chromium, or a CSV file: slynxsys's passio.c reads them ---- */
static void from_items(PassItem *items, int n)
{
    for (int i = 0; i < n; i++)
        cand_add(items[i].name, items[i].e.user, items[i].e.password, items[i].e.url, items[i].e.notes, 1);
    passio_wipe(items, n);
    im_show();
}

static void from_chromium(void)
{
    im_begin(_("Import from Chromium"));
    PassItem *items = calloc(PASSIO_MAX, sizeof *items);
    int n = 0;
    char msg[400] = "";
    if (!items || !passio_read_chromium(items, PASSIO_MAX, &n, msg, sizeof msg)) {
        UI.status(*msg ? msg : _("Chromium's passwords couldn't be read."));
        if (items)
            passio_wipe(items, PASSIO_MAX);
        free(items);
        finish();
        return;
    }
    from_items(items, n);
    free(items);
}

static void csv_picked(SxApp *app, int code, const char *out, void *data)
{
    (void) app; (void) code; (void) data;
    char path[4096];
    snprintf(path, sizeof path, "%.*s", (int) strcspn(out ? out : "", "\n"), out ? out : "");
    if (!*path) {                       /* nothing chosen */
        finish();
        return;
    }
    im_begin(_("Import from a CSV file"));
    PassItem *items = calloc(PASSIO_MAX, sizeof *items);
    int n = 0;
    char msg[400] = "";
    if (!items || !passio_read_csv(path, items, PASSIO_MAX, &n, msg, sizeof msg)) {
        UI.status(*msg ? msg : _("That file couldn't be read."));
        if (items)
            passio_wipe(items, PASSIO_MAX);
        free(items);
        finish();
        return;
    }
    from_items(items, n);
    free(items);
}

static void choose(const char *mode, SxRunDone done)
{
    const char *home = getenv("HOME");
    char *argv[] = { "millersx", "--choose", (char *) mode, (char *) (home ? home : "/"), NULL };
    if (sx_run_async(UI.app, argv, NULL, NULL, 0, done, NULL) < 0) {
        UI.status(_("millerSX isn't there to choose a file."));
        finish();
    }
}

/* ---- from a slynxvault export: its file, then its password ---- */
static char EXPORT_PATH[4096];

static void export_file_pw(int button, const char *text, int ticked, void *data)
{
    (void) ticked; (void) data;
    if (button != 1 || !text || !*text) {
        finish();
        return;
    }
    Vault other;
    UI.status(_("Opening …"));
    int r = vault_open(&other, EXPORT_PATH, text);
    if (r != 1) {
        UI.status(r == 0 ? _("That's not its password (or the file was changed).") : _("That file isn't a slynxvault export."));
        finish();
        return;
    }
    im_begin(_("Import from a slynxvault export"));
    for (int i = 0; i < other.n; i++) {
        const VaultEntry *e = &other.e[i];
        cand_add(vault_get(e, "name"), vault_get(e, "user"), vault_get(e, "password"), vault_get(e, "url"),
                 vault_get(e, "notes"), 1);
    }
    vault_close(&other);
    im_show();
}

static void export_file_picked(SxApp *app, int code, const char *out, void *data)
{
    (void) app; (void) code; (void) data;
    snprintf(EXPORT_PATH, sizeof EXPORT_PATH, "%.*s", (int) strcspn(out ? out : "", "\n"), out ? out : "");
    if (!*EXPORT_PATH) {
        finish();
        return;
    }
    const char *const B[] = { _("Cancel"), _("Open") };
    SxAskOpts o = { .value = "", .select_to = -1, .secret = 1 };
    sx_ask_full(UI.app, UI.win, _("Import from a slynxvault export"), _("The export's password:"), B, 2, &o,
                export_file_pw, NULL);
}

/* ---- where from ---- */
static int PICKED;

static void picked(SxMenu *m, int item, void *data)
{
    (void) m; (void) item;
    PICKED = 1;
    switch ((int) (long) data) {
    case 0: from_pass(); break;
    case 1: from_keyring(); break;
    case 2: from_chromium(); break;
    case 3: choose("file", csv_picked); break;
    case 4: choose("file", export_file_picked); break;
    }
}

static void menu_check(SxApp *app, void *data)
{
    (void) app; (void) data;
    if (!PICKED)                        /* closed without a choice */
        finish();
}

/* the menu says it's done before it runs the chosen item: whether one was chosen is asked a moment
 * later, once it has had its turn */
static void menu_done(SxMenu *m, void *data)
{
    (void) data;
    sx_menu_free(m);
    sx_after(UI.app, 50, menu_check, NULL);
}

void import_menu(const VaultUi *ui)
{
    UI = *ui;
    ACTIVE = 1;
    PICKED = 0;
    SxMenu *m = sx_menu_new(UI.app);
    sx_menu_add(m, _("From pass (~/.password-store)"), picked, (void *) 0L);
    sx_menu_add(m, _("From the keyring (a copy)"), picked, (void *) 1L);
    sx_menu_add(m, _("From Chromium"), picked, (void *) 2L);
    sx_menu_add(m, _("From a CSV file (Chromium, Firefox, Bitwarden)…"), picked, (void *) 3L);
    sx_menu_add(m, _("From a slynxvault export…"), picked, (void *) 4L);
    sx_menu_on_done(m, menu_done, NULL);
    sx_menu_popup_at_pointer(m, 1);
}

/* ---- Export: a file, then its password twice ---- */
static char OUT_PATH[4096], OUT_PW[512];

static void export_again(int button, const char *text, int ticked, void *data)
{
    (void) ticked; (void) data;
    if (button != 1 || !text) {
        sx_wipe(OUT_PW, sizeof OUT_PW);
        finish();
        return;
    }
    int same = !strcmp(text, OUT_PW);
    if (!same) {
        sx_wipe(OUT_PW, sizeof OUT_PW);
        UI.status(_("The two don't match: nothing exported."));
        finish();
        return;
    }
    UI.status(_("Exporting …"));
    int r = vault_export(UI.v, OUT_PATH, OUT_PW);
    sx_wipe(OUT_PW, sizeof OUT_PW);
    char msg[4300];
    if (r == 1)
        snprintf(msg, sizeof msg, ngettext("%d password exported to %s.", "%d passwords exported to %s.", UI.v->n),
                 UI.v->n, OUT_PATH);
    else
        snprintf(msg, sizeof msg, _("Couldn't write %s."), OUT_PATH);
    UI.status(msg);
    finish();
}

static int chars(const char *s)
{
    int n = 0;
    for (; *s; s++)
        n += ((unsigned char) *s & 0xc0) != 0x80;
    return n;
}

static void export_pw(int button, const char *text, int ticked, void *data)
{
    (void) ticked; (void) data;
    if (button != 1 || !text) {
        finish();
        return;
    }
    if (chars(text) < VAULT_MIN_PASSWORD) {
        char m[200];
        snprintf(m, sizeof m, _("At least %d characters: nothing exported."), VAULT_MIN_PASSWORD);
        UI.status(m);
        finish();
        return;
    }
    snprintf(OUT_PW, sizeof OUT_PW, "%s", text);
    const char *const B[] = { _("Cancel"), _("Export") };
    SxAskOpts o = { .value = "", .select_to = -1, .secret = 1 };
    sx_ask_full(UI.app, UI.win, _("Export"), _("The same again:"), B, 2, &o, export_again, NULL);
}

static void out_picked(SxApp *app, int code, const char *out, void *data)
{
    (void) app; (void) code; (void) data;
    snprintf(OUT_PATH, sizeof OUT_PATH, "%.*s", (int) strcspn(out ? out : "", "\n"), out ? out : "");
    if (!*OUT_PATH) {
        finish();
        return;
    }
    char q[300];
    snprintf(q, sizeof q, _("The export's own password (at least %d characters). Import asks for it, here or on "
                            "another machine:"),
             VAULT_MIN_PASSWORD);
    const char *const B[] = { _("Cancel"), _("Next") };
    SxAskOpts o = { .value = "", .select_to = -1, .secret = 1 };
    sx_ask_full(UI.app, UI.win, _("Export"), q, B, 2, &o, export_pw, NULL);
}

void export_start(const VaultUi *ui)
{
    UI = *ui;
    ACTIVE = 1;
    const char *home = getenv("HOME");
    char *argv[] = { "millersx", "--choose", "save", "slynxvault-export", (char *) (home ? home : "/"), NULL };
    if (sx_run_async(UI.app, argv, NULL, NULL, 0, out_picked, NULL) < 0) {
        UI.status(_("millerSX isn't there to choose a file."));
        finish();
    }
}

void import_forget(void)
{
    PD.running = 0;                     /* a pass import still reading: what comes is dropped */
    free(PD.names);
    PD.names = NULL;
    sx_wipe(OUT_PW, sizeof OUT_PW);
    im_close();                         /* and done, if it wasn't */
    finish();
}
