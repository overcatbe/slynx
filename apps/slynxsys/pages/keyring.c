/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* Security → Passwords & keyring: the keyring (programs' secrets) on top, your passwords under it.
 *
 * Your passwords are slynxvault's (apps/vault: one file, one master password, Argon2id and
 * AES-256-GCM). It's made here: the master password twice, 12 characters at least (Generate shows
 * one once). Then: Open slynxvault (the everyday window), Import… (pass, the keyring, Chromium, a
 * CSV, a slynxvault export: apps/vault/import.c), Export… (a file under its own password), Change
 * master password…. Each asks for the master password first and opens the vault only for as long
 * as it takes; slynxvault, if it's open meanwhile, reads the file anew before it saves.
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
#include "vault.h"
#include "import.h"
#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

enum { G_V_NONE = 1, G_V_HAVE, G_KR_OFF, G_KR_ON, G_KR_NOPAM, G_KR_OUT };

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

/* ---- your passwords: slynxvault's vault, made and filled here ---- */
static struct {
    Vault v;                        /* open only while an import, export or change runs */
    int busy;
    SxWidget *pw, *pw2;
    char next[16];                  /* what the master password is asked for */
    char newpw[512];                /* Change: the new one, until it's typed again */
} VS;

static int chars(const char *s)         /* characters, not bytes */
{
    int n = 0;
    for (; *s; s++)
        n += ((unsigned char) *s & 0xc0) != 0x80;
    return n;
}

static void v_show(SysForm *f)
{
    int have = vault_exists(vault_default_path());
    form_show_group(f, G_V_NONE, !have);
    form_show_group(f, G_V_HAVE, have);
}

static void v_done(void)                /* the vault closed again, its key wiped */
{
    vault_close(&VS.v);
    sx_wipe(VS.newpw, sizeof VS.newpw);
    VS.busy = 0;
}

static void v_changed(void)
{
}

static void on_v_gen(SxWidget *w, void *data)
{
    (void) w; (void) data;
    char g[25];
    if (!sx_password(g, 24))
        return;
    sx_entry_set(VS.pw, g);
    sx_entry_set(VS.pw2, g);
    sx_entry_secret(VS.pw, 0);          /* shown, once: you write it down */
    sx_wipe(g, sizeof g);
    sys_status(_("Write it down somewhere safe: without it nobody opens the vault, you neither."));
}

static void do_create(SxApp *app, void *data)
{
    (void) app; (void) data;
    Vault v;
    int r = vault_create(&v, vault_default_path(), sx_entry_get(VS.pw));
    vault_close(&v);
    VS.busy = 0;
    if (r != 1) {
        sys_status(_("The vault can't be written."));
        return;
    }
    sx_entry_set(VS.pw, "");
    sx_entry_set(VS.pw2, "");
    sx_entry_secret(VS.pw, 1);
    sys_status(_("Your vault is ready."));
    if (sys_form_is(P.form, P.token))
        v_show(P.form);
}

static void on_v_create(SxWidget *w, void *data)
{
    (void) w; (void) data;
    if (VS.busy)
        return;
    const char *pw = sx_entry_get(VS.pw);
    if (chars(pw) < VAULT_MIN_PASSWORD) {
        char m[200];
        snprintf(m, sizeof m, _("At least %d characters."), VAULT_MIN_PASSWORD);
        sys_status(m);
        return;
    }
    if (strcmp(pw, sx_entry_get(VS.pw2))) {
        sys_status(_("The two don't match."));
        return;
    }
    VS.busy = 1;
    sys_status(_("Making it …"));
    sx_after(sys_app(), 30, do_create, NULL);   /* Argon2id takes half a second: the line is drawn first */
}

static void on_v_open(SxWidget *w, void *data)
{
    (void) w; (void) data;
    char *argv[] = { "slynxvault", NULL };
    sx_spawn(argv, NULL);
}

/* Change master password…: the new one, then again */
static void change_again(int button, const char *text, int ticked, void *data)
{
    (void) ticked; (void) data;
    if (button != 1 || !text || strcmp(text, VS.newpw)) {
        if (button == 1)
            sys_status(_("The two don't match: the master password stays as it was."));
        v_done();
        return;
    }
    int r = vault_change_password(&VS.v, VS.newpw);
    sys_status(r == 1 ? _("The vault has its new master password. slynxvault asks for it from now on.")
                      : _("Not changed: the vault file can't be written."));
    v_done();
}

static void change_new(int button, const char *text, int ticked, void *data)
{
    (void) ticked; (void) data;
    if (button != 1 || !text) {
        v_done();
        return;
    }
    if (chars(text) < VAULT_MIN_PASSWORD) {
        char m[200];
        snprintf(m, sizeof m, _("At least %d characters: the master password stays as it was."), VAULT_MIN_PASSWORD);
        sys_status(m);
        v_done();
        return;
    }
    snprintf(VS.newpw, sizeof VS.newpw, "%s", text);
    const char *const B[] = { _("Cancel"), _("Change") };
    SxAskOpts o = { .value = "", .select_to = -1, .secret = 1 };
    sx_ask_full(sys_app(), form_window(P.form), _("Change master password"), _("The same again:"), B, 2, &o,
                change_again, NULL);
}

static VaultUi VUI;

/* the menu of sources a moment after the password window has gone: opened while that one still
 * closes, it lost the mouse to it and closed at once */
static void start_import(SxApp *app, void *data)
{
    (void) app; (void) data;
    import_menu(&VUI);
}

/* the master password first; then what was asked for, with the vault open for as long as it takes */
static void master_answer(int button, const char *text, int ticked, void *data)
{
    (void) ticked; (void) data;
    if (button != 1 || !text || !*text) {
        VS.busy = 0;
        return;
    }
    int r = vault_open(&VS.v, vault_default_path(), text);
    if (r != 1) {
        VS.busy = 0;
        sys_status(r == 0 ? _("That's not the master password.") : _("The vault can't be read."));
        return;
    }
    VaultUi u = { sys_app(), form_window(P.form), &VS.v, sys_status, v_changed, v_done };
    VUI = u;
    if (!strcmp(VS.next, "import")) {
        sx_after(sys_app(), 150, start_import, NULL);
    } else if (!strcmp(VS.next, "export")) {
        if (!VS.v.n) {
            sys_status(_("Nothing to export yet."));
            v_done();
            return;
        }
        export_start(&u);
    } else {
        char q[300];
        snprintf(q, sizeof q, _("The new master password (at least %d characters):"), VAULT_MIN_PASSWORD);
        const char *const B[] = { _("Cancel"), _("Next") };
        SxAskOpts o = { .value = "", .select_to = -1, .secret = 1 };
        sx_ask_full(sys_app(), form_window(P.form), _("Change master password"), q, B, 2, &o, change_new, NULL);
    }
}

static void with_master(SxWidget *w, void *data)
{
    (void) w;
    if (VS.busy)
        return;
    VS.busy = 1;
    snprintf(VS.next, sizeof VS.next, "%s", (const char *) data);
    const char *title = !strcmp(VS.next, "import") ? _("Import") : !strcmp(VS.next, "export") ? _("Export")
                                                                                              : _("Change master password");
    const char *const B[] = { _("Cancel"), _("Open") };
    SxAskOpts o = { .value = "", .select_to = -1, .secret = 1 };
    sx_ask_full(sys_app(), form_window(P.form), title, _("The vault's master password:"), B, 2, &o, master_answer,
                NULL);
}

static void load(SysForm *f)
{
    kr_show(f);
    v_show(f);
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
    form_text(f, N_("Your own logins, in slynxvault: one file, opened by its master password (Argon2id, "
                    "AES-256-GCM, the names sealed too). Nobody can get that password back, slynx neither."));
    form_group(f, G_V_NONE);
    form_text(f, N_("No vault yet. Its master password: at least 12 characters, typed twice. Write it down "
                    "somewhere safe."));
    VS.pw = sx_entry_new(win, "", _("master password"));
    sx_entry_secret(VS.pw, 1);
    sx_entry_chars(VS.pw, 30);
    form_row(f, N_("Master password"), VS.pw);
    VS.pw2 = sx_entry_new(win, "", _("the same again"));
    sx_entry_secret(VS.pw2, 1);
    sx_entry_chars(VS.pw2, 30);
    sx_widget_on_change(VS.pw2, on_v_create, NULL);
    form_row(f, N_("Again"), VS.pw2);
    SxWidget *make[2] = { button(win, _("Generate"), on_v_gen), sx_button_new(win, _("Create my vault"), SX_BUTTON_ACCENT) };
    sx_widget_on_change(make[1], on_v_create, NULL);
    form_line_left(f, make, 2);
    form_group(f, G_V_HAVE);
    form_text(f, N_("Your vault is ready. slynxvault opens it every day; here your passwords come in and go out."));
    SxWidget *use[4] = { sx_button_new(win, _("Open slynxvault"), SX_BUTTON_ACCENT), button(win, _("Import…"), NULL),
                         button(win, _("Export…"), NULL), button(win, _("Change master password…"), NULL) };
    sx_widget_on_change(use[0], on_v_open, NULL);
    sx_widget_on_change(use[1], with_master, "import");
    sx_widget_on_change(use[2], with_master, "export");
    sx_widget_on_change(use[3], with_master, "change");
    form_line_left(f, use, 4);
    form_group(f, 0);
}

const SysPage page_keyring = {
    .area = N_("Security"), .name = N_("Passwords & keyring"), .id = "security/keyring",
    .words = "passwords keyring vault slynxvault master password manager import export pass secret login",
    .about = "The keyring (programs' secrets) and your passwords (slynxvault).",

    .build = build, .load = load,
    .wide = 1,                          /* the whole width, not Security's 2/3 */
};
