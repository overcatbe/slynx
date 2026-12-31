/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* slynx-keyring: where programs keep their secrets (the freedesktop Secret Service).
 *
 * slynx-session starts it. At login the PAM module (pam/pam_slynx_keyring.c) put the login
 * password into the user's kernel keyring for a few minutes, under "slynx-keyring:login:<folder>" (kr_kernel_name); we take
 * it from there, open the store with it (or make the store, the first time) and remove it at once.
 * Once open, the master key itself waits in the kernel keyring ("slynx-keyring:master") for as long
 * as the login lasts: slynx can be left and started again from the same console without being
 * asked again. The PAM module removes it when the login ends; it is never written to disk.
 * Then we answer as org.freedesktop.secrets on the session bus (service.c).
 *
 * If the password wasn't there (another way of logging in) or doesn't fit (the password was
 * changed somewhere the PAM module didn't see), a slynx window asks for it at once, when the
 * session starts, before any program wants a secret; dismissed, it asks again when one does.
 * After that it stays open until logout.
 *
 *   slynx-keyring              the service
 *   slynx-keyring --replace    the service, taking the name from another keyring (gnome-keyring)
 *   slynx-keyring --import     copy everything from the keyring that runs now into ours (import.c)
 *   slynx-keyring --list       what is kept, for which program: names only, never a secret
 *   slynx-keyring --enable     use it from now on (and never gnome-keyring), --disable: back
 *   slynx-keyring --move       the login password on stdin: our store opened (or made),
 *                              gnome-keyring's secrets imported if it has any, then --enable
 *                              (slynxsys → Passwords & keyring)
 *   slynx-keyring --polkit-only   only polkit's agent (the administrator's password), no keyring:
 *                              slynx-session starts it while the keyring is off
 *   slynx-keyring --delete     off as --disable, and the store marked to go: everything in it, at
 *                              the next login (slynxsys → Passwords & keyring → Delete it…)
 *
 * --enable writes ~/.config/slynx/keyring ("use = yes", which slynx-session reads) and the
 * user's own D-Bus service files in ~/.local/share/dbus-1/services, which win over the system's:
 * org.freedesktop.secrets starts slynx-keyring when a program calls and nobody answers (outside
 * slynx too), org.gnome.keyring and the Secret portal's gnome-keyring backend start nothing. So
 * gnome-keyring is never started by a call. --disable removes them and writes "use = no".
 * --import and --list ask in the terminal for the password if the login's has gone already.
 *
 * slynx-session starts it only when ~/.config/slynx/keyring says "use = yes" (after the move from
 * gnome-keyring); "use = no" (or no file) leaves the Secret Service to whoever had it.
 */
#include "slynx.h"
#include "service.h"
#include "store.h"
#include <dirent.h>
#include <keyutils.h>
#include <stdio.h>
#include <sys/stat.h>
#include <termios.h>
#include <unistd.h>
#include <stdlib.h>
#include <string.h>

#define NAME "org.freedesktop.secrets"
#define KERNEL_KEY kr_kernel_name("login")
#define KERNEL_MASTER kr_kernel_name("master")

int kr_import(const char *password);    /* import.c */

static SxApp *A;
static DBusConnection *BUS;

/* the login password the PAM module left in the kernel keyring: taken, and gone from there */
static char *password_from_login(void)
{
    key_serial_t k = keyctl_search(KEY_SPEC_USER_KEYRING, "user", KERNEL_KEY, 0);
    if (k < 0)
        return NULL;
    void *buf = NULL;
    long n = keyctl_read_alloc(k, &buf);
    keyctl_unlink(k, KEY_SPEC_USER_KEYRING);
    keyctl_revoke(k);
    if (n <= 0) {
        free(buf);
        return NULL;
    }
    return buf;                         /* keyctl_read_alloc ends it with a 0 */
}

/* the master key, kept for the login (the PAM module removes it at the end) */
static void keep_master(void)
{
    unsigned char m[32];
    if (!kr_master_copy(m))
        return;
    add_key("user", KERNEL_MASTER, m, sizeof m, KEY_SPEC_USER_KEYRING);
    kr_wipe(m, sizeof m);
}

/* this login opened the keyring before (slynx started again from the same console) */
static int master_from_login(void)
{
    key_serial_t k = keyctl_search(KEY_SPEC_USER_KEYRING, "user", KERNEL_MASTER, 0);
    if (k < 0)
        return 0;
    void *buf = NULL;
    long n = keyctl_read_alloc(k, &buf);
    int ok = n == 32 && kr_unlock_master(buf);
    if (buf) {
        kr_wipe(buf, (size_t) (n > 0 ? n : 0));
        free(buf);
    }
    if (!ok)                            /* not this store's (another one, or old): gone */
        keyctl_unlink(k, KEY_SPEC_USER_KEYRING);
    return ok;
}

static void forget(char *pw)
{
    if (pw) {
        kr_wipe(pw, strlen(pw));
        free(pw);
    }
}

/* ---- switching it on and off ---- */
static const char *const SERVICES[][2] = {
    { "org.freedesktop.secrets", NULL },   /* this program itself, --replace */
    { "org.gnome.keyring", "/bin/false" },
    { "org.freedesktop.impl.portal.Secret", "/bin/false" },
};

static void user_path(char *out, size_t n, const char *xdg, const char *fallback, const char *rest)
{
    const char *x = getenv(xdg), *home = getenv("HOME");
    if (x && *x)
        snprintf(out, n, "%s/%s", x, rest);
    else
        snprintf(out, n, "%s/%s/%s", home ? home : "", fallback, rest);
}

static int enable(int on)
{
    char p[1024], self[1024] = "/usr/local/bin/slynx-keyring";
    ssize_t l = readlink("/proc/self/exe", self, sizeof self - 1);
    if (l > 0)
        self[l] = 0;
    user_path(p, sizeof p, "XDG_CONFIG_HOME", ".config", "slynx/keyring");
    sx_mkdirs_for(p, 0755);
    FILE *f = fopen(p, "w");
    if (!f)
        return 0;
    fprintf(f, "# slynx: who keeps the secrets (slynx-keyring --enable / --disable writes this)\nuse = %s\n",
            on ? "yes" : "no");
    fclose(f);
    for (size_t i = 0; i < sizeof SERVICES / sizeof SERVICES[0]; i++) {
        char rest[256];
        snprintf(rest, sizeof rest, "dbus-1/services/%s.service", SERVICES[i][0]);
        user_path(p, sizeof p, "XDG_DATA_HOME", ".local/share", rest);
        if (!on) {
            unlink(p);
            continue;
        }
        sx_mkdirs_for(p, 0755);
        f = fopen(p, "w");
        if (!f)
            return 0;
        char exec[1100];
        snprintf(exec, sizeof exec, "%s --replace", self);
        fprintf(f, "# slynx-keyring --enable: wins over the system's file of the same name; --disable removes it\n"
                   "[D-BUS Service]\nName=%s\nExec=%s\n",
                SERVICES[i][0], i == 0 ? exec : SERVICES[i][1]);
        fclose(f);
    }
    printf(on ? "slynx-keyring keeps the secrets from the next login on; gnome-keyring isn't started by calls any more.\n"
              : "Back to whoever had the Secret Service before (gnome-keyring), from the next login on.\n");
    return 1;
}

/* --delete: off now (as --disable), and the store marked to go. The keyring that runs keeps it in
 * memory and would write it back, so it goes at the next login, before anything can use it
 * (forget_marked, from --polkit-only, which slynx-session starts while the keyring is off).
 * Switched on again before that (--enable writes the file anew): the mark is gone, nothing goes. */
static int delete_later(void)
{
    if (!enable(0))
        return 0;
    char p[1024];
    user_path(p, sizeof p, "XDG_CONFIG_HOME", ".config", "slynx/keyring");
    FILE *f = fopen(p, "a");
    if (!f)
        return 0;
    fprintf(f, "delete = yes\n");
    fclose(f);
    printf("Everything in the slynx keyring goes at the next login.\n");
    return 1;
}

static int ends_with(const char *s, const char *end)
{
    size_t n = strlen(s), k = strlen(end);
    return n > k && !strcmp(s + n - k, end);
}

/* marked by --delete and still off: the store's own files go (master.key, the collections, one
 * half written), then its folder if nothing else is in it; the mark with them */
static void forget_marked(void)
{
    char p[1024], line[256], v[16];
    user_path(p, sizeof p, "XDG_CONFIG_HOME", ".config", "slynx/keyring");
    FILE *f = fopen(p, "re");
    int marked = 0, on = 0;
    while (f && fgets(line, sizeof line, f)) {
        if (sscanf(line, " delete = %15s", v) == 1 && !strcmp(v, "yes"))
            marked = 1;
        if (sscanf(line, " use = %15s", v) == 1)
            on = !strcmp(v, "yes");
    }
    if (f)
        fclose(f);
    if (!marked || on)
        return;
    const char *dir = kr_dir();
    DIR *d = opendir(dir);
    if (d) {
        struct dirent *e;
        while ((e = readdir(d))) {
            const char *n = e->d_name;
            if (!strcmp(n, "master.key") || !strcmp(n, "master.key.new") || ends_with(n, ".kr") ||
                ends_with(n, ".kr.new")) {
                char fp[1400];
                snprintf(fp, sizeof fp, "%s/%s", dir, n);
                unlink(fp);
            }
        }
        closedir(d);
        rmdir(dir);                     /* only if it's empty now */
    }
    if ((f = fopen(p, "w"))) {
        fprintf(f, "# slynx: who keeps the secrets (slynx-keyring --enable / --disable writes this)\nuse = no\n");
        fclose(f);
    }
    fprintf(stderr, "slynx-keyring: the slynx keyring was deleted, as asked\n");
}

/* gnome-keyring keeps something here: ~/.local/share/keyrings/<name>.keyring */
static int other_keyring(void)
{
    char p[1024];
    user_path(p, sizeof p, "XDG_DATA_HOME", ".local/share", "keyrings");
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

/* --move (slynxsys → Passwords & keyring, Move): the login password on stdin opens our store
 * (or makes it), gnome-keyring's secrets come over if it has any, and ours is switched on. The
 * master key waits in the kernel keyring, so the service started next asks nothing */
static void forget(char *pw);
static void keep_master(void);
static int move_in(void)
{
    char buf[1024];
    if (!fgets(buf, sizeof buf, stdin)) {
        fprintf(stderr, "No password given.\n");
        return 2;
    }
    buf[strcspn(buf, "\n")] = 0;
    char *pw = strdup(buf);
    explicit_bzero(buf, sizeof buf);
    if (!pw)
        return 1;
    int ok = kr_exists() ? kr_unlock(pw) : kr_create(pw);
    forget(pw);
    if (!ok) {
        fprintf(stderr, "That password doesn't open the slynx keyring.\n");
        return 3;
    }
    keep_master();
    if (other_keyring() && !kr_import(NULL)) {
        fprintf(stderr, "gnome-keyring's secrets didn't come over; nothing was switched.\n");
        return 4;
    }
    return enable(1) ? 0 : 1;
}

/* in the terminal, without showing it */
static char *password_from_terminal(const char *prompt)
{
    FILE *tty = fopen("/dev/tty", "r+");
    if (!tty)
        return NULL;
    struct termios old, quiet;
    int fd = fileno(tty), have = tcgetattr(fd, &old) == 0;
    if (have) {
        quiet = old;
        quiet.c_lflag &= ~(tcflag_t) ECHO;
        tcsetattr(fd, TCSAFLUSH, &quiet);
    }
    fputs(prompt, tty);
    fflush(tty);
    char buf[512];
    char *pw = NULL;
    if (fgets(buf, sizeof buf, tty)) {
        buf[strcspn(buf, "\r\n")] = 0;
        pw = strdup(buf);
    }
    kr_wipe(buf, sizeof buf);
    if (have)
        tcsetattr(fd, TCSAFLUSH, &old);
    fputs("\n", tty);
    fclose(tty);
    return pw;
}

/* --list: collections and items, names and programs, no secrets */
static int list(void)
{
    char names[16][64];
    int n = kr_collections(names, 16);
    for (int i = 0; i < n; i++) {
        KrCollection c;
        if (!kr_load(names[i], &c)) {
            printf("%s: can't be read\n", names[i]);
            continue;
        }
        printf("%s (%s): %d items\n", c.name, c.label ? c.label : "", c.n_items);
        for (int k = 0; k < c.n_items; k++) {
            const KrItem *it = &c.items[k];
            const char *app = kr_get_attr(it, "application"), *schema = kr_get_attr(it, "xdg:schema");
            printf("  %-40s %s%s%s\n", it->label ? it->label : "", app ? app : "", app && schema ? "  " : "",
                   schema ? schema : "");
        }
        kr_free(&c);
    }
    return 1;
}

/* ---- the window that asks, once ---- */
static void unread_seen(int button, void *data)
{
    (void) button; (void) data;
}

/* a file that's there and can't be read: it's left alone, and you hear about it */
static void say_unread(void)
{
    const char *p = kr_service_unread();
    if (!p || !A)
        return;
    char t[1500];
    snprintf(t, sizeof t, _("Your saved passwords can't be read. Nothing was changed, the file is still there: %s"), p);
    const char *b[] = { _("Close") };
    sx_ask(A, NULL, _("slynx-keyring"), t, b, 1, unread_seen, NULL);
}

static struct {
    SxWindow *win;
    SxWidget *text, *pass, *again, *status, *cancel, *go;
    int creating;                       /* no store yet: choose a password (twice) */
    int done;
} W;

static void ask_layout(SxWindow *w, void *data)
{
    (void) data;
    int pad = sx_pt(A, 13.5), ch = sx_control_height(A), gap = sx_pt(A, 7.5), bw, bh, y = pad;
    int th = sx_para_height(W.text, w->w - 2 * pad);
    sx_widget_place(W.text, pad, y, w->w - 2 * pad, th);
    y += th + gap;
    sx_widget_place(W.pass, pad, y, w->w - 2 * pad, ch);
    y += ch + gap;
    if (W.creating) {
        sx_widget_place(W.again, pad, y, w->w - 2 * pad, ch);
        y += ch + gap;
    }
    sx_widget_place(W.status, pad, y, w->w - 2 * pad, ch);
    sx_widget_size(W.go, &bw, &bh);
    int by = w->h - pad - ch;
    sx_widget_place(W.go, w->w - pad - bw, by, bw, ch);
    int cw;
    sx_widget_size(W.cancel, &cw, &bh);
    sx_widget_place(W.cancel, w->w - pad - bw - gap - cw, by, cw, ch);
}

static void ask_gone(SxWindow *w, void *data)
{
    (void) w; (void) data;
    if (!W.done)
        kr_service_dismissed();
    memset(&W, 0, sizeof W);
}

static void on_go(SxWidget *wd, void *data)
{
    (void) wd; (void) data;
    const char *pw = sx_entry_get(W.pass);
    if (!*pw)
        return;
    int ok;
    if (W.creating) {
        if (strcmp(pw, sx_entry_get(W.again))) {
            sx_label_set(W.status, _("The two don't match."));
            return;
        }
        ok = kr_create(pw);
    } else {
        ok = kr_unlock(pw);
    }
    sx_entry_set(W.pass, "");           /* it doesn't stay in the field */
    if (W.again)
        sx_entry_set(W.again, "");
    if (!ok) {
        sx_label_set(W.status, _("That wasn't it."));
        sx_window_focus(W.win, W.pass);
        return;
    }
    W.done = 1;
    keep_master();                      /* asked once for this login: not again */
    kr_service_unlocked();
    say_unread();
    sx_window_close(W.win);
}

static void on_cancel(SxWidget *wd, void *data)
{
    (void) wd; (void) data;
    sx_window_close(W.win);             /* ask_gone tells the program: dismissed */
}

static void ask(void)
{
    if (!A)
        return;
    if (W.win) {                        /* open already, perhaps behind another window: a program waits for it */
        sx_window_present(W.win);
        return;
    }
    W.creating = !kr_exists();
    W.win = sx_window_new(A, _("slynx-keyring"), 330, W.creating ? 187.5 : 150, 285, 135, NULL, NULL, NULL);
    W.text = sx_para_new(W.win, W.creating
                                    ? _("A program wants to keep a secret, and there is no keyring yet. Choose its "
                                        "password: best the one you log in with, then it opens by itself at login.")
                                    : _("A program wants a secret from your keyring. Its password (the one you log "
                                        "in with), once: it stays open until you log out."),
                         SX_LABEL_NORMAL);
    W.pass = sx_entry_new(W.win, "", _("password"));
    sx_entry_secret(W.pass, 1);
    sx_widget_on_change(W.pass, on_go, NULL);
    if (W.creating) {
        W.again = sx_entry_new(W.win, "", _("the same again"));
        sx_entry_secret(W.again, 1);
        sx_widget_on_change(W.again, on_go, NULL);
    }
    W.status = sx_label_new(W.win, "", SX_LABEL_DIM);
    W.cancel = sx_button_new(W.win, _("Not now"), SX_BUTTON_NORMAL);
    W.go = sx_button_new(W.win, W.creating ? _("Make it") : _("Unlock"), SX_BUTTON_ACCENT);
    sx_widget_on_change(W.cancel, on_cancel, NULL);
    sx_widget_on_change(W.go, on_go, NULL);
    W.win->on_destroy = ask_gone;
    W.win->layout = ask_layout;         /* now that its widgets are there */
    sx_window_relayout(W.win);
    sx_window_focus(W.win, W.pass);
}

/* ---- polkit's agent alone (--polkit-only): the keyring is off, but slynxsys, millerSX's Open as
 * root, the disks and the guard still need someone to ask for the administrator's password. It
 * holds AGENT_NAME; the full keyring takes that name over when it starts, and this one leaves
 * polkit to it ---- */
#define AGENT_NAME "org.slynx.PolkitAgent"
void pk_agent_stop(void);

static DBusHandlerResult agent_lost(DBusConnection *bus, DBusMessage *m, void *data)
{
    (void) bus; (void) data;
    const char *name;
    if (dbus_message_is_signal(m, "org.freedesktop.DBus", "NameLost") &&
        dbus_message_get_args(m, NULL, DBUS_TYPE_STRING, &name, DBUS_TYPE_INVALID) && !strcmp(name, AGENT_NAME)) {
        pk_agent_stop();
        exit(0);
    }
    return DBUS_HANDLER_RESULT_NOT_YET_HANDLED;
}

static int polkit_only(void)
{
    forget_marked();                    /* deleted in slynxsys: now, before anything can use it */
    A = sx_open();
    if (!A)
        return 1;                       /* it asks in windows: not without X */
    A->stay = 1;
    DBusError err;
    dbus_error_init(&err);
    BUS = dbus_bus_get(DBUS_BUS_SESSION, &err);
    if (!BUS) {
        fprintf(stderr, "slynx-keyring: no session bus: %s\n", err.message);
        return 1;
    }
    if (dbus_bus_request_name(BUS, AGENT_NAME, DBUS_NAME_FLAG_DO_NOT_QUEUE | DBUS_NAME_FLAG_ALLOW_REPLACEMENT, &err)
        != DBUS_REQUEST_NAME_REPLY_PRIMARY_OWNER)
        return 0;                       /* an agent runs already (the keyring, or another of these) */
    dbus_connection_add_filter(BUS, agent_lost, NULL, NULL);
    int pk_agent_start(SxApp *app);
    if (!pk_agent_start(A))
        return 1;
    sx_dbus_watch(A, BUS, NULL);
    sx_main(A);
    return 0;
}

/* switched off in slynxsys (--disable wrote "use = no"): started anyway (another desktop's startup,
 * by hand), it is only polkit's agent and leaves the passwords to whoever else keeps them, instead of
 * offering a new keyring while a program asks for its own password (random_guy). No file at all: a
 * new user, nothing decided, it runs as ever */
static int switched_off(void)
{
    char p[1024], line[256], v[16];
    user_path(p, sizeof p, "XDG_CONFIG_HOME", ".config", "slynx/keyring");
    FILE *f = fopen(p, "re");
    int off = 0;
    while (f && fgets(line, sizeof line, f))
        if (sscanf(line, " use = %15s", v) == 1)
            off = !strcmp(v, "no");
    if (f)
        fclose(f);
    return off;
}

/* ---- the bus ---- */
int main(int argc, char **argv)
{
    if (sx_help(argc, argv, "slynx-keyring"))
        return 0;
    int replace = 0, import = 0, listing = 0;
    if (argc == 2 && (!strcmp(argv[1], "--enable") || !strcmp(argv[1], "--disable")))
        return enable(!strcmp(argv[1], "--enable")) ? 0 : 1;
    if (argc == 2 && !strcmp(argv[1], "--polkit-only"))
        return polkit_only();
    if (argc == 2 && !strcmp(argv[1], "--delete"))
        return delete_later() ? 0 : 1;
    if (argc == 2 && !strcmp(argv[1], "--move"))
        return move_in();
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--replace"))
            replace = 1;
        else if (!strcmp(argv[i], "--import"))
            import = 1;
        else if (!strcmp(argv[i], "--list"))
            listing = 1;
        else {
            fprintf(stderr, "usage: slynx-keyring [--replace | --import | --list | --enable | --disable | --delete | --move | --polkit-only]\n");
            return 2;
        }
    }
    if (!import && !listing && switched_off()) {
        fprintf(stderr, "slynx-keyring: switched off (slynxsys → Security → Passwords & keyring): only polkit's agent\n");
        return polkit_only();
    }

    /* the login's password: open the store with it, or make the store with it; else the master
     * key this login kept (slynx started again from the same console) */
    char *pw = password_from_login();
    if (pw) {
        int ok = kr_exists() ? kr_unlock(pw) : kr_create(pw);
        if (!ok)
            fprintf(stderr, "slynx-keyring: the login password doesn't open the keyring; it asks when needed\n");
    }
    if (!kr_unlocked())
        master_from_login();
    if (kr_unlocked() && !import && !listing)
        keep_master();
    if (import || listing) {
        if (!kr_unlocked()) {                   /* the login's password has gone: ask here */
            forget(pw);
            int first = !kr_exists();
            pw = password_from_terminal(first ? "No slynx keyring yet. Its password (best: your login password): "
                                              : "The slynx keyring's password (your login password): ");
            if (first && pw) {
                char *again = password_from_terminal("The same again: ");
                int same = again && !strcmp(pw, again);
                forget(again);
                if (!same) {
                    fprintf(stderr, "They don't match.\n");
                    forget(pw);
                    return 1;
                }
            }
            if (!pw || !(first ? kr_create(pw) : kr_unlock(pw))) {
                fprintf(stderr, "That didn't open it.\n");
                forget(pw);
                return 1;
            }
        }
        forget(pw);
        return (import ? kr_import(NULL) : list()) ? 0 : 1;
    }
    forget(pw);

    A = sx_open();                      /* the window that may ask; without X, it just stays locked */
    if (A)
        A->stay = 1;
    DBusError err;
    dbus_error_init(&err);
    BUS = dbus_bus_get(DBUS_BUS_SESSION, &err);
    if (!BUS) {
        fprintf(stderr, "slynx-keyring: no session bus: %s\n", err.message);
        return 1;
    }
    unsigned flags = DBUS_NAME_FLAG_DO_NOT_QUEUE | (replace ? DBUS_NAME_FLAG_REPLACE_EXISTING : 0);
    int r = dbus_bus_request_name(BUS, NAME, flags, &err);
    if (r != DBUS_REQUEST_NAME_REPLY_PRIMARY_OWNER) {
        fprintf(stderr, "slynx-keyring: another keyring has %s (gnome-keyring?); --replace takes it over\n", NAME);
        return 1;
    }
    if (!kr_service_start(BUS, A ? ask : NULL)) {     /* no X: nothing can ask, so nothing waits */
        fprintf(stderr, "slynx-keyring: couldn't register on the bus\n");
        return 1;
    }
    if (A) {
        int nm_agent_start(SxApp *app);
        nm_agent_start(A);              /* NetworkManager's passwords (VPN, Wi-Fi): nmagent.c */
        int pk_agent_start(SxApp *app);
        /* polkit's agent is ours now: the --polkit-only one (keyring was off) leaves */
        dbus_bus_request_name(BUS, AGENT_NAME, DBUS_NAME_FLAG_DO_NOT_QUEUE | DBUS_NAME_FLAG_REPLACE_EXISTING, NULL);
        pk_agent_start(A);              /* the administrator's password, for polkit: polagent.c */
        sx_dbus_watch(A, BUS, NULL);
        say_unread();
        if (!kr_unlocked())
            ask();                      /* the login didn't open it: ask now, at the session's start,
                                         * before any program wants a secret */
        sx_main(A);
    } else {
        while (dbus_connection_read_write_dispatch(BUS, -1))
            ;
    }
    kr_lock();
    return 0;
}
