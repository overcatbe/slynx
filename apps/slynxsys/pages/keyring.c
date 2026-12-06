/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* Security → Passwords & keyring: the keyring, where programs keep their own secrets, and what's in
 * it: every entry in a list the whole width, found as you type, each row with its icons: show (a
 * window by the row: the secret under dots until Hide is off, its attributes), copy (gone from the
 * clipboard after 45 seconds; a program's binary key can't be), delete (asks first). Read through
 * the Secret Service, so whatever keyring answers (slynx's, gnome-keyring …), while it's open.
 * Your own passwords are slynxvault's (Programs → slynxvault, pages/vault.c); a line points there.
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
 * Two stores, two locks: the keyring with the login password, the vault with its master password
 * (both AES-256-GCM, the keys from Argon2id). */
#include "../sys.h"
#include "../savedpw.h"
#include "../passio.h"
#include <ctype.h>
#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

enum { G_KR_OFF = 1, G_KR_ON, G_KR_NOPAM, G_KR_OUT, G_KL_NONE };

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

static struct {
    SysForm *form;
    unsigned token;                 /* form_token: still this page? (sys_form_is) */
} P;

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
    sys_status(_("Root password needed …"));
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

/* ---- what's in the keyring: a list, as the vault's ---- */
#define KL_MAX 2000
#define KL_CLIP_MS 45000
/* a keyring entry's icons; a Chromium login's (under Chromium's entry, unfolded) */
enum { KA_SHOW, KA_COPY, KA_DELETE, N_KACTS };
static const char *const KA_ICON[N_KACTS] = { "view-reveal", "dialog-password", "edit-delete" };
static const char *const KA_TIP[N_KACTS] = { N_("Show"), N_("Copy"), N_("Delete") };
enum { LA_SHOW, LA_COPY, LA_USER, N_LACTS };
static const char *const LA_ICON[N_LACTS] = { "view-reveal", "dialog-password", "avatar-default" };
static const char *const LA_TIP[N_LACTS] = { N_("Show"), N_("Copy password"), N_("Copy user") };

static struct {
    SxSecretItem *it;               /* every entry, its secret too: wiped when the page goes */
    int n;
    char (*names)[320];
    int chromium;                   /* the entry that is Chromium's key (its logins fold under it), -1 */
    int cr_open, cr_read;
    PassItem *cr;                   /* Chromium's saved logins, read with that key (passio.c) */
    int n_cr;
    char (*cr_names)[300];
    int *row_kind, *row_idx;        /* each row of the list: 0 a keyring entry, 1 a Chromium login */
    const char **labels;
    char (*row_text)[340];
    int n_rows;
    SxWidget *search, *list, *none;
    int kind, picked;               /* the one chosen */
    SysDialog *view;
    SxWidget *v_sec, *v_hide, *v_attrs, *v_user, *v_url;
} KL = { .chromium = -1, .picked = -1 };

static void kl_free_rows(void)
{
    free(KL.row_kind), free(KL.row_idx), free(KL.labels), free(KL.row_text);
    KL.row_kind = KL.row_idx = NULL, KL.labels = NULL, KL.row_text = NULL;
    KL.n_rows = 0;
}

static void kl_free(void)
{
    if (KL.view) {
        SysDialog *d = KL.view;
        KL.view = NULL;
        sys_dialog_close(d);
    }
    if (KL.it)
        sx_secret_list_free(KL.it, KL.n);
    if (KL.cr) {
        passio_wipe(KL.cr, PASSIO_MAX);
        free(KL.cr);
    }
    free(KL.it), free(KL.names), free(KL.cr_names);
    KL.it = NULL, KL.names = NULL, KL.cr = NULL, KL.cr_names = NULL;
    KL.n = KL.n_cr = 0;
    KL.cr_read = 0;
    KL.chromium = KL.picked = -1;
    kl_free_rows();
}

static void kl_add_row(int kind, int idx, const char *text)
{
    snprintf(KL.row_text[KL.n_rows], sizeof KL.row_text[0], "%s", text);
    KL.row_kind[KL.n_rows] = kind;
    KL.row_idx[KL.n_rows] = idx;
    KL.labels[KL.n_rows] = KL.row_text[KL.n_rows];
    KL.n_rows++;
}

static void kl_fill(void)
{
    if (!KL.list || !sys_form_is(P.form, P.token))
        return;
    kl_free_rows();
    int max = KL.n + KL.n_cr + 1;
    KL.row_kind = calloc((size_t) max, sizeof *KL.row_kind);
    KL.row_idx = calloc((size_t) max, sizeof *KL.row_idx);
    KL.labels = calloc((size_t) max, sizeof *KL.labels);
    KL.row_text = calloc((size_t) max, sizeof *KL.row_text);
    if (!KL.row_kind || !KL.row_idx || !KL.labels || !KL.row_text)
        return;
    const char *q = sx_entry_get(KL.search);
    for (int i = 0; i < KL.n; i++) {
        int cr = i == KL.chromium;
        int logins = 0;                 /* a search finds Chromium's logins too */
        for (int k = 0; cr && *q && k < KL.n_cr; k++)
            logins |= sx_fold_contains(KL.cr_names[k], q);
        if (*q && !sx_fold_contains(KL.names[i], q) && !sx_fold_contains(KL.it[i].attrs, q) && !logins)
            continue;
        char t[340];
        if (cr)
            snprintf(t, sizeof t, "%s %s", KL.cr_open ? "▾" : "▸", KL.names[i]);
        else
            snprintf(t, sizeof t, "%s", KL.names[i]);
        kl_add_row(0, i, t);
        if (cr && KL.cr_open)
            for (int k = 0; k < KL.n_cr; k++) {
                if (*q && !sx_fold_contains(KL.cr_names[k], q) && !sx_fold_contains(KL.names[i], q))
                    continue;
                snprintf(t, sizeof t, "      %s", KL.cr_names[k]);
                kl_add_row(1, k, t);
            }
    }
    sx_list_set_items(KL.list, KL.labels, KL.n_rows, -1);
    for (int r = 0; r < KL.n_rows; r++)
        if (KL.row_kind[r])
            sx_list_row_actions(KL.list, r, LA_ICON, LA_TIP, N_LACTS);
        else
            sx_list_row_actions(KL.list, r, KA_ICON, KA_TIP, N_KACTS);
    form_show_group(P.form, G_KL_NONE, KL.n == 0);
}

static int by_label(const void *a, const void *b)
{
    return strcasecmp(((const SxSecretItem *) a)->label, ((const SxSecretItem *) b)->label);
}

static void kl_read(void)
{
    int was_open = KL.cr_open;
    kl_free();
    KL.cr_open = was_open;
    KL.it = calloc(KL_MAX, sizeof *KL.it);
    KL.n = KL.it ? sx_secret_list(KL.it, KL_MAX) : 0;
    qsort(KL.it, (size_t) KL.n, sizeof *KL.it, by_label);
    KL.names = calloc((size_t) KL.n + 1, sizeof *KL.names);
    for (int i = 0; i < KL.n && KL.names; i++) {
        /* an entry that names its program: the program, then what it is ("Signal · Chromium Safe
         * Storage": Signal's, not Chromium's) */
        char app[64];
        const char *l = *KL.it[i].label ? KL.it[i].label : _("unnamed");
        if (sx_secret_attr(&KL.it[i], "application", app, sizeof app) && *app) {
            app[0] = (char) toupper((unsigned char) app[0]);
            snprintf(KL.names[i], sizeof KL.names[i], "%.60s · %.200s", app, l);   /* shown */
            if (!strcasecmp(app, "chromium"))
                KL.chromium = i;
        } else {
            snprintf(KL.names[i], sizeof KL.names[i], KL.it[i].text ? "%s" : _("%s (a program's key)"), l);
        }
    }
    kl_fill();
}

/* Chromium's saved logins, read once with its key when its entry is first unfolded */
static void kl_read_chromium(void)
{
    if (KL.cr_read)
        return;
    KL.cr_read = 1;
    KL.cr = calloc(PASSIO_MAX, sizeof *KL.cr);
    char msg[400] = "";
    if (!KL.cr || !passio_read_chromium(KL.cr, PASSIO_MAX, &KL.n_cr, msg, sizeof msg)) {
        sys_status(*msg ? msg : _("Chromium's passwords couldn't be read."));
        KL.n_cr = 0;
        return;
    }
    KL.cr_names = calloc((size_t) KL.n_cr + 1, sizeof *KL.cr_names);
    for (int k = 0; k < KL.n_cr && KL.cr_names; k++) {   /* "github.com · mi": the type left out */
        const char *n = KL.cr[k].name, *slash = strchr(n, '/');
        char site[256];
        snprintf(site, sizeof site, "%s", slash ? slash + 1 : n);
        char *u = *KL.cr[k].e.user ? strrchr(site, '/') : NULL;
        if (u)
            *u = 0;
        snprintf(KL.cr_names[k], sizeof KL.cr_names[k], *KL.cr[k].e.user ? "%s · %s" : "%s", site, KL.cr[k].e.user);
    }
    char m[120];
    snprintf(m, sizeof m, ngettext("Chromium: %d saved password.", "Chromium: %d saved passwords.", KL.n_cr), KL.n_cr);
    sys_status(m);
}

static void kl_on_pick(SxWidget *w, void *data)    /* a click on Chromium's entry folds it open or shut */
{
    (void) data;
    int r = sx_list_get(w);
    if (r < 0 || r >= KL.n_rows || KL.row_kind[r] || KL.row_idx[r] != KL.chromium)
        return;
    KL.cr_open = !KL.cr_open;
    if (KL.cr_open)
        kl_read_chromium();
    kl_fill();
}

/* ---- the Show window: a keyring entry, or a Chromium login ---- */
static void dots(char *out, size_t n, int len)
{
    int k = len > 20 ? 20 : len;
    if ((size_t) (3 * k + 1) > n)
        k = (int) (n - 1) / 3;
    for (int i = 0; i < k; i++)
        memcpy(out + 3 * i, "•", 3);
    out[3 * k] = 0;
}

static void kl_show_fill(void)
{
    if (!KL.view || KL.picked < 0)
        return;
    char shown[600];
    if (KL.kind == 0) {
        const SxSecretItem *it = &KL.it[KL.picked];
        if (!it->text)
            snprintf(shown, sizeof shown, ngettext("a program's key, %d byte", "a program's key, %d bytes", (int) it->len),
                     (int) it->len);
        else if (sx_check_get(KL.v_hide))
            dots(shown, sizeof shown, (int) it->len);
        else
            snprintf(shown, sizeof shown, "%.*s", (int) it->len, it->secret);
        sx_textbox_set(KL.v_attrs, it->attrs);
    } else {
        const PassItem *c = &KL.cr[KL.picked];
        if (sx_check_get(KL.v_hide))
            dots(shown, sizeof shown, (int) strlen(c->e.password));
        else
            snprintf(shown, sizeof shown, "%s", c->e.password);
        sx_label_set(KL.v_user, *c->e.user ? c->e.user : "—");
        sx_label_set(KL.v_url, *c->e.url ? c->e.url : "—");
    }
    sx_label_set(KL.v_sec, shown);
    sx_window_relayout(form_window(sys_dialog_form(KL.view)));
}

static void kl_copy(int kind, int i, int user)
{
    if (kind == 0) {
        if (!KL.it[i].text) {
            sys_status(_("A program's key: nothing a person can paste."));
            return;
        }
        sx_clip_set(sys_app(), KL.it[i].secret, KL_CLIP_MS);
    } else if (user) {
        sx_clip_set(sys_app(), KL.cr[i].e.user, 0);
        sys_status(*KL.cr[i].e.user ? _("The user name is on the clipboard.") : _("This one has no user name."));
        return;
    } else {
        sx_clip_set(sys_app(), KL.cr[i].e.password, KL_CLIP_MS);
    }
    sys_status(_("The password is on the clipboard for 45 seconds."));
}

static void kl_view_gone(SysDialog *d, void *data)
{
    (void) d; (void) data;
    KL.view = NULL;
}

static void kl_on_hide(SxWidget *w, void *data)
{
    (void) w; (void) data;
    kl_show_fill();
}

static void kl_view_button(SxWidget *w, void *data)
{
    (void) w;
    kl_copy(KL.kind, KL.picked, data != NULL);
}

static void kl_show(void)
{
    if (KL.view)
        sys_dialog_close(KL.view);
    const char *title = KL.kind ? KL.cr_names[KL.picked] : KL.names[KL.picked];
    KL.view = sys_dialog_new(title, "", 640, 460, kl_view_gone, NULL);
    if (!KL.view)
        return;
    SysForm *f = sys_dialog_form(KL.view);
    SxWindow *win = form_window(f);
    KL.v_sec = sx_label_new(win, "", SX_LABEL_NORMAL);
    KL.v_hide = sx_toggle_new(win, _("Hide"), 1);    /* dots first: nobody behind you reads it */
    sx_widget_on_change(KL.v_hide, kl_on_hide, NULL);
    SxWidget *pl[] = { KL.v_sec, KL.v_hide };
    if (KL.kind == 0) {
        form_line(f, N_("Secret"), pl, 2);
        KL.v_attrs = sx_textbox_new(win, "", 5);
        form_row(f, N_("Attributes"), KL.v_attrs);
        if (KL.it[KL.picked].text)
            sys_dialog_button(KL.view, _("Copy"), SX_BUTTON_ACCENT, kl_view_button);
    } else {
        form_line(f, N_("Password"), pl, 2);
        KL.v_user = sx_label_new(win, "", SX_LABEL_NORMAL);
        form_row(f, N_("User"), KL.v_user);
        KL.v_url = sx_label_new(win, "", SX_LABEL_NORMAL);
        form_row(f, N_("Address"), KL.v_url);
        sys_dialog_button(KL.view, _("Copy password"), SX_BUTTON_ACCENT, kl_view_button);
        SxWidget *cu = sys_dialog_button(KL.view, _("Copy user"), SX_BUTTON_NORMAL, kl_view_button);
        sx_widget_on_change(cu, kl_view_button, (void *) 1);
    }
    sys_dialog_ready(KL.view);
    sys_dialog_near_pointer(KL.view);
    kl_show_fill();
}

static void kl_delete_answer(int button, const char *text, int ticked, void *data)
{
    (void) text; (void) ticked;
    char *path = data;
    if (button == 1 && sys_form_is(P.form, P.token)) {
        sys_status(sx_secret_delete(path) ? _("Deleted from the keyring.") : _("The keyring didn't delete it."));
        kl_read();
    }
    free(path);
}

static void kl_on_action(SxWidget *w, int row, int act, void *data)
{
    (void) w; (void) data;
    if (row < 0 || row >= KL.n_rows)
        return;
    KL.kind = KL.row_kind[row];
    KL.picked = KL.row_idx[row];
    if (KL.kind == 1) {                 /* a Chromium login: show, copy password, copy user */
        if (act == LA_SHOW)
            kl_show();
        else
            kl_copy(1, KL.picked, act == LA_USER);
        return;
    }
    if (act == KA_SHOW)
        kl_show();
    else if (act == KA_COPY)
        kl_copy(0, KL.picked, 0);
    else if (act == KA_DELETE) {
        char q[700];
        snprintf(q, sizeof q, _("Delete %s from the keyring? The program that keeps it there loses it."),
                 KL.names[KL.picked]);
        const char *const B[] = { _("Cancel"), _("Delete") };
        SxAskOpts o = { .select_to = -1, .danger = 1 };
        sx_ask_full(sys_app(), form_window(P.form), _("Delete from the keyring"), q, B, 2, &o, kl_delete_answer,
                    strdup(KL.it[KL.picked].path));
    }
}

static void kl_on_search(SxWidget *w, void *data)
{
    (void) w; (void) data;
    kl_fill();
}

static void kl_on_reload(SxWidget *w, void *data)
{
    (void) w; (void) data;
    kl_read();
    if (KL.cr_open)
        kl_read_chromium(), kl_fill();
}

static void kl_page_gone(SysForm *f, void *data)   /* another page: the secrets go from memory */
{
    (void) f; (void) data;
    kl_free();
    KL.cr_open = 0;
    KL.list = KL.search = KL.none = NULL;
}

static void on_to_vault(SxWidget *w, void *data)   /* your passwords: Programs → slynxvault */
{
    (void) w; (void) data;
    char *argv[] = { "slynxsys", "--page", "desktop/programs/slynxvault", NULL };
    sx_spawn(argv, NULL);               /* the running slynxsys goes there */
}

static void load(SysForm *f)
{
    kr_show(f);
    kl_read();
}

static SxWidget *button(SxWindow *win, const char *text, SxCallback cb)
{
    SxWidget *b = sx_button_new(win, text, SX_BUTTON_NORMAL);
    sx_widget_on_change(b, cb, NULL);
    return b;
}

/* the programs' own saved passwords (Chromium, Thunderbird …), in a window of their own */
static void on_saved(SxWidget *w, void *data)
{
    (void) w; (void) data;
    saved_window_open();
}

static void build(SysForm *f)
{
    SxWindow *win = form_window(f);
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
    form_text(f, N_("Your own logins are slynxvault's: Programs → slynxvault."));
    SxWidget *to[] = { button(win, _("Open slynxvault"), on_to_vault),
                       button(win, _("Saved passwords…"), on_saved) };    /* the programs' own */
    form_line_left(f, to, 2);

    /* what's in it, the whole width, last: nothing under the list */
    form_heading(f, N_("In the keyring"));
    form_group(f, G_KL_NONE);
    form_text(f, N_("Nothing to show: the keyring is empty, locked, or none answers."));
    form_group(f, 0);
    form_full_width(f);
    KL.search = sx_entry_new(win, "", _("Find… (a part of the name)"));
    sx_entry_chars(KL.search, 34);
    sx_entry_live(KL.search, 1);
    sx_widget_on_change(KL.search, kl_on_search, NULL);
    SxWidget *rl = button(win, _("Read again"), kl_on_reload);
    form_item(f, KL.search, &rl, 1);
    KL.list = sx_list_new(win, NULL, 0, -1);
    sx_widget_on_change(KL.list, kl_on_pick, NULL);
    sx_list_on_action(KL.list, kl_on_action, NULL);
    form_fill(f, KL.list, 280, 60);
    form_on_free(f, kl_page_gone, NULL);
}

const SysPage page_keyring = {
    .area = N_("Security"), .name = N_("Passwords & keyring"), .id = "security/keyring",
    .words = "passwords keyring vault slynxvault master password manager import export pass secret login",
    .about = "The keyring (programs' secrets) and your passwords (slynxvault).",

    .build = build, .load = load,
    .wide = 1,                          /* the whole width, not Security's 2/3 */
};
