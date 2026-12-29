/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* polkit's authentication agent: when a program asks for something that needs the
 * administrator (Open as root, mounting a disk, a system setting), polkit asks the agent of the
 * session to get the password, and the agent shows a slynx window. In XFCE that's polkit-gnome;
 * here it lives in slynx-keyring, which already asks for every other password.
 *
 *   RegisterAuthenticationAgent      we tell polkit (org.freedesktop.PolicyKit1) we're this
 *                                    session's agent; again when polkitd starts anew
 *   BeginAuthentication(action, message, icon, details, cookie, identities)
 *                                    the window: polkit's message, who it asks for (root, on
 *                                    Slackware), the password
 *   CancelAuthentication(cookie)     not needed any more: the window closes
 *
 * We never check the password ourselves: polkit's own helper does (polkit-agent-helper-1, through
 * PAM's "polkit-1"). It gets the user's name, then the cookie, asks for the password
 * ("PAM_PROMPT_ECHO_OFF …") and tells polkit itself when it was right; then it says SUCCESS (or
 * FAILURE) and we answer BeginAuthentication. Where it waits behind polkit's socket
 * (/run/polkit/agent-helper.socket: polkit 127 on, under systemd, e.g. Arch and Manjaro, where the
 * helper isn't setuid any more) we talk to it there, as polkit's own agent library does; else
 * (Slackware: no systemd, the helper setuid root) we start it ourselves with the name. Only polkitd may ask (the owner of
 * org.freedesktop.PolicyKit1 on the bus). The password goes from the field to the
 * helper's pipe and is wiped from our memory. */
#define _GNU_SOURCE
#include "slynx.h"
#include <dbus/dbus.h>
#include <fcntl.h>
#include <pwd.h>
#include <signal.h>
#include <stdio.h>
#include <limits.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <sys/wait.h>
#include <unistd.h>

#define PK "org.freedesktop.PolicyKit1"
#define PK_PATH "/org/freedesktop/PolicyKit1/Authority"
#define AGENT_PATH "/org/slynx/PolicyKit1/AuthenticationAgent"
#define HELPER_SOCKET "/run/polkit/agent-helper.socket"   /* polkit 127 on, under systemd */
#define I_AGENT "org.freedesktop.PolicyKit1.AuthenticationAgent"
#define MAX_IDS 8
#define TRIES 3

static const char *const HELPERS[] = { "/usr/lib/polkit-1/polkit-agent-helper-1",
                                       "/usr/libexec/polkit-agent-helper-1",
                                       "/usr/lib64/polkit-1/polkit-agent-helper-1",
                                       "/usr/local/lib/polkit-1/polkit-agent-helper-1" };

static DBusConnection *SYS;
static SxApp *A;

/* the one question being asked (polkit asks one at a time per session) */
static struct {
    DBusMessage *msg;               /* BeginAuthentication, answered when it's done */
    char cookie[256], user[64];
    SxWindow *win;
    SxWidget *text, *by, *who, *field, *error, *go, *cancel;
    pid_t helper;                   /* ours, started; -1: the one behind polkit's socket */
    int to_helper, from_helper;     /* the helper's stdin and stdout (the socket: both ends) */
    int sock;                       /* it's the socket's */
    char got[1024];                 /* what the helper said, not a whole line yet */
    size_t n_got;
    char *password;                 /* only while the helper wants it */
    int named;                      /* who asks is known: the line by */
    int tries;
    int answered;
} Q;

static void send_and_drop(DBusMessage *r)
{
    dbus_connection_send(SYS, r, NULL);
    dbus_message_unref(r);
    dbus_connection_flush(SYS);
}

static void wipe_password(void)
{
    if (Q.password) {
        explicit_bzero(Q.password, strlen(Q.password));
        free(Q.password);
        Q.password = NULL;
    }
}

static void helper_stop(void)
{
    if (Q.from_helper >= 0) {
        sx_unwatch(A, Q.from_helper);
        close(Q.from_helper);
    }
    if (Q.to_helper > 0)
        close(Q.to_helper);
    Q.from_helper = Q.to_helper = -1;
    if (Q.helper > 0) {
        kill(Q.helper, SIGTERM);
        waitpid(Q.helper, NULL, 0);
    }
    Q.helper = 0;
    Q.sock = 0;
    Q.n_got = 0;
    wipe_password();
}

/* a line to the helper; to the socket without SIGPIPE when it has hung up (then its end comes as
 * an empty read) */
static void helper_say(const char *text)
{
    char b[600];
    int n = snprintf(b, sizeof b, "%s\n", text);
    if (n > 0 && n < (int) sizeof b) {
        if (Q.sock)
            (void) send(Q.to_helper, b, (size_t) n, MSG_NOSIGNAL);
        else if (write(Q.to_helper, b, (size_t) n) < 0) {
            /* gone: its end comes as an empty read */
        }
    }
    explicit_bzero(b, sizeof b);    /* it may have been the password */
}

/* the answer to polkit: done (the helper told it whether the password was right) or not */
static void answer(int ok, const char *why)
{
    if (!Q.msg || Q.answered)
        return;
    send_and_drop(ok ? dbus_message_new_method_return(Q.msg)
                     : dbus_message_new_error(Q.msg, "org.freedesktop.PolicyKit1.Error.Cancelled", why));
    Q.answered = 1;
}

static void window_gone(SxWindow *w, void *data)
{
    (void) w; (void) data;
    helper_stop();
    answer(0, "the window was closed");
    if (Q.msg)
        dbus_message_unref(Q.msg);
    memset(&Q, 0, sizeof Q);
    Q.to_helper = Q.from_helper = -1;
}

static void say_error(const char *text)
{
    sx_label_set(Q.error, text);
    sx_widget_disable(Q.field, 0);
    sx_widget_disable(Q.go, 0);
    sx_entry_set(Q.field, "");
    sx_window_focus(Q.win, Q.field);
}

/* one line from the helper */
static void helper_line(const char *l)
{
    if (!strncmp(l, "PAM_PROMPT_ECHO_OFF", 19) || !strncmp(l, "PAM_PROMPT_ECHO_ON", 18)) {
        if (Q.password) {               /* the password, once */
            helper_say(Q.password);
            wipe_password();
        } else {
            helper_say("");             /* a second question we have no answer for */
        }
    } else if (!strncmp(l, "PAM_ERROR_MSG ", 14) || !strncmp(l, "PAM_TEXT_INFO ", 14)) {
        sx_label_set(Q.error, l + 14);
    } else if (!strcmp(l, "SUCCESS")) {
        helper_stop();
        answer(1, NULL);
        sx_window_close(Q.win);
    } else if (!strcmp(l, "FAILURE")) {
        helper_stop();
        if (++Q.tries >= TRIES) {
            answer(0, "wrong password");
            sx_window_close(Q.win);
        } else {
            say_error(_("That wasn't it. Try again."));
        }
    }
}

static void from_helper(SxApp *app, void *data)
{
    (void) app; (void) data;
    ssize_t k = read(Q.from_helper, Q.got + Q.n_got, sizeof Q.got - 1 - Q.n_got);
    if (k <= 0) {                       /* it ended without saying: count it as a wrong try */
        helper_stop();
        say_error(_("The check ended without an answer. Try again."));
        return;
    }
    Q.n_got += (size_t) k;
    Q.got[Q.n_got] = 0;
    char *nl;
    while ((nl = memchr(Q.got, '\n', Q.n_got))) {
        *nl = 0;
        char line[1024];
        snprintf(line, sizeof line, "%s", Q.got);
        size_t used = (size_t) (nl - Q.got) + 1;
        memmove(Q.got, nl + 1, Q.n_got - used);
        Q.n_got -= used;
        helper_line(line);
        if (Q.from_helper < 0)          /* done (or stopped): the rest doesn't matter */
            return;
    }
}

static const char *helper_path(void)
{
    for (size_t i = 0; i < sizeof HELPERS / sizeof HELPERS[0]; i++)
        if (access(HELPERS[i], X_OK) == 0)
            return HELPERS[i];
    return NULL;
}

/* the helper is there (ours or the socket's): the cookie, which question this is; then it asks for
 * the password (helper_line) */
static void talk(const char *pw)
{
    Q.password = strdup(pw);
    sx_entry_set(Q.field, "");          /* not in the field any more */
    helper_say(Q.cookie);
    sx_watch(A, Q.from_helper, from_helper, NULL);
    sx_label_set(Q.error, _("Checking…"));
    sx_widget_disable(Q.field, 1);
    sx_widget_disable(Q.go, 1);
}

/* polkit's socket, connected: the helper systemd starts for us (-1: no socket, or nobody there) */
static int helper_socket(void)
{
    if (access(HELPER_SOCKET, F_OK) != 0)
        return -1;
    int fd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
    if (fd < 0)
        return -1;
    struct sockaddr_un a = { .sun_family = AF_UNIX };
    snprintf(a.sun_path, sizeof a.sun_path, "%s", HELPER_SOCKET);
    if (connect(fd, (struct sockaddr *) &a, sizeof a) != 0) {
        close(fd);
        return -1;
    }
    return fd;
}

static void on_go(SxWidget *w, void *data)
{
    (void) w; (void) data;
    const char *pw = sx_entry_get(Q.field);
    if (!*pw || Q.helper)
        return;
    int fd = helper_socket();
    if (fd >= 0) {                      /* behind polkit's socket: our name first, there */
        int out = fcntl(fd, F_DUPFD_CLOEXEC, 0);
        if (out < 0) {
            close(fd);
            say_error(_("Couldn't start the check."));
            return;
        }
        Q.helper = -1;
        Q.sock = 1;
        Q.to_helper = out;
        Q.from_helper = fd;
        helper_say(Q.user);
        talk(pw);
        return;
    }
    const char *helper = helper_path();
    if (!helper) {
        say_error(_("polkit's helper (polkit-agent-helper-1) isn't installed."));
        return;
    }
    int in[2], out[2];
    if (pipe2(in, O_CLOEXEC) || pipe2(out, O_CLOEXEC)) {
        say_error(_("Couldn't start the check."));
        return;
    }
    pid_t p = fork();
    if (p == 0) {
        dup2(in[0], 0);
        dup2(out[1], 1);
        execl(helper, helper, Q.user, (char *) NULL);
        _exit(127);
    }
    close(in[0]);
    close(out[1]);
    if (p < 0) {
        close(in[1]);
        close(out[0]);
        say_error(_("Couldn't start the check."));
        return;
    }
    Q.helper = p;
    Q.to_helper = in[1];
    Q.from_helper = out[0];
    talk(pw);
}

static void on_cancel(SxWidget *w, void *data)
{
    (void) w; (void) data;
    sx_window_close(Q.win);
}

static void layout(SxWindow *w, void *data)
{
    (void) data;
    int pad = sx_pt(A, 13.5), ch = sx_control_height(A), gap = sx_pt(A, 7.5), bw, bh, y = pad;
    int th = sx_para_height(Q.text, w->w - 2 * pad);
    sx_widget_place(Q.text, pad, y, w->w - 2 * pad, th);
    y += th + gap;
    if (Q.named) {
        sx_widget_place(Q.by, pad, y, w->w - 2 * pad, sx_font_height(A->font) + sx_pt(A, 1.5));
        y += sx_font_height(A->font) + sx_pt(A, 4.5);
    }
    sx_widget_place(Q.who, pad, y, w->w - 2 * pad, sx_font_height(A->font_small) + sx_pt(A, 1.5));
    y += sx_font_height(A->font_small) + sx_pt(A, 4.5);
    sx_widget_place(Q.field, pad, y, w->w - 2 * pad, ch);
    y += ch + sx_pt(A, 4.5);
    sx_widget_place(Q.error, pad, y, w->w - 2 * pad, sx_font_height(A->font_small) + sx_pt(A, 1.5));
    int by = w->h - pad - ch, gw, cw;
    sx_widget_size(Q.go, &gw, &bh);
    sx_widget_size(Q.cancel, &cw, &bh);
    (void) bw;
    sx_widget_place(Q.go, w->w - pad - gw, by, gw, ch);
    sx_widget_place(Q.cancel, w->w - pad - gw - gap - cw, by, cw, ch);
}

/* the identities polkit accepts, a(sa{sv}): the unix-user ones' uids */
static int identities(DBusMessageIter *arr, unsigned *uids, int max)
{
    int n = 0;
    DBusMessageIter a, st, d, e, v;
    if (dbus_message_iter_get_arg_type(arr) != DBUS_TYPE_ARRAY)
        return 0;
    dbus_message_iter_recurse(arr, &a);
    for (; dbus_message_iter_get_arg_type(&a) == DBUS_TYPE_STRUCT && n < max; dbus_message_iter_next(&a)) {
        const char *kind;
        dbus_message_iter_recurse(&a, &st);
        dbus_message_iter_get_basic(&st, &kind);
        if (strcmp(kind, "unix-user"))
            continue;                   /* unix-group: not asked for directly */
        dbus_message_iter_next(&st);
        dbus_message_iter_recurse(&st, &d);
        for (; dbus_message_iter_get_arg_type(&d) == DBUS_TYPE_DICT_ENTRY; dbus_message_iter_next(&d)) {
            const char *key;
            dbus_message_iter_recurse(&d, &e);
            dbus_message_iter_get_basic(&e, &key);
            dbus_message_iter_next(&e);
            dbus_message_iter_recurse(&e, &v);
            if (!strcmp(key, "uid") && dbus_message_iter_get_arg_type(&v) == DBUS_TYPE_UINT32) {
                dbus_uint32_t u;
                dbus_message_iter_get_basic(&v, &u);
                uids[n++] = u;
            }
        }
    }
    return n;
}

/* the program that asks, by its number in polkit's details (a{ss}: polkit.subject-pid, else the caller's): its file,
 * the whole path when it isn't one of the system's, or a program could call itself anything. "" not known */
static void asker(DBusMessageIter *details, char *out, size_t n)
{
    static const char *const KEY[] = { "polkit.subject-pid", "polkit.caller-pid" }, *const SYSTEM[] = { "/usr/", "/bin/", "/sbin/", "/opt/" };
    long pid[2] = { 0, 0 };
    DBusMessageIter d, e;
    *out = 0;
    dbus_message_iter_recurse(details, &d);
    for (; dbus_message_iter_get_arg_type(&d) == DBUS_TYPE_DICT_ENTRY; dbus_message_iter_next(&d)) {
        const char *k, *v;
        dbus_message_iter_recurse(&d, &e);
        dbus_message_iter_get_basic(&e, &k);
        dbus_message_iter_next(&e);
        dbus_message_iter_get_basic(&e, &v);
        for (int i = 0; i < 2; i++)
            if (!strcmp(k, KEY[i]))
                pid[i] = atol(v);
    }
    for (int i = 0; i < 2 && !*out; i++) {
        char p[64], exe[PATH_MAX] = "";
        if (pid[i] <= 0)
            continue;
        snprintf(p, sizeof p, "/proc/%ld/exe", pid[i]);
        ssize_t k = readlink(p, exe, sizeof exe - 1);
        if (k > 0) {
            exe[k] = 0;
            const char *show = exe;
            for (size_t s = 0; s < sizeof SYSTEM / sizeof SYSTEM[0]; s++)
                if (!strncmp(exe, SYSTEM[s], strlen(SYSTEM[s])))
                    show = strrchr(exe, '/') + 1;
            snprintf(out, n, "%s", show);
        } else {                        /* its file isn't ours to see: root's, then its name will do */
            char l[256];
            unsigned eff = 1;
            snprintf(p, sizeof p, "/proc/%ld/status", pid[i]);
            FILE *f = fopen(p, "re");
            while (f && fgets(l, sizeof l, f))
                if (sscanf(l, "Name: %63[^\n]", exe) != 1 && sscanf(l, "Uid: %*u %u", &eff) == 1)
                    break;
            if (f) {                    /* not root's: it hides its file, and a name it can give itself */
                if (eff == 0)
                    snprintf(out, n, "%s", exe);
                else
                    snprintf(out, n, "? (PID %ld)", pid[i]);
                fclose(f);
            }
        }
        for (char *c = out; *c; c++)
            if ((unsigned char) *c < 32 || *c == 127)
                *c = '?';
    }
}

static void begin(DBusMessage *m)
{
    DBusMessageIter it;
    const char *action = "", *message = "", *icon = "", *cookie = "";
    if (!dbus_message_has_signature(m, "sssa{ss}sa(sa{sv})") || !dbus_message_iter_init(m, &it))
        goto bad;
    dbus_message_iter_get_basic(&it, &action);
    dbus_message_iter_next(&it);
    dbus_message_iter_get_basic(&it, &message);
    dbus_message_iter_next(&it);
    dbus_message_iter_get_basic(&it, &icon);
    dbus_message_iter_next(&it);
    char by[PATH_MAX];
    asker(&it, by, sizeof by);
    dbus_message_iter_next(&it);
    if (dbus_message_iter_get_arg_type(&it) != DBUS_TYPE_STRING)
        goto bad;
    dbus_message_iter_get_basic(&it, &cookie);
    dbus_message_iter_next(&it);
    unsigned uids[MAX_IDS];
    int n = identities(&it, uids, MAX_IDS);
    if (!n)
        goto bad;
    if (Q.win) {                        /* one at a time: polkit asks again later */
        send_and_drop(dbus_message_new_error(m, "org.freedesktop.PolicyKit1.Error.Failed", "already asking"));
        return;
    }
    /* whom to ask for: you, if you may; else root; else the first one */
    unsigned uid = uids[0];
    for (int i = 0; i < n; i++)
        if (uids[i] == 0)
            uid = 0;
    for (int i = 0; i < n; i++)
        if (uids[i] == getuid())
            uid = uids[i];
    struct passwd *pw = getpwuid(uid);
    if (!pw)
        goto bad;
    memset(&Q, 0, sizeof Q);
    Q.to_helper = Q.from_helper = -1;
    Q.msg = dbus_message_ref(m);
    snprintf(Q.cookie, sizeof Q.cookie, "%s", cookie);
    snprintf(Q.user, sizeof Q.user, "%s", pw->pw_name);

    Q.win = sx_window_new(A, uid == 0 ? _("Root password") : pw->pw_name, 345, 200, 300, 185, NULL, NULL, NULL);
    Q.text = sx_para_new(Q.win, *message ? message : action, SX_LABEL_NORMAL);
    char who[160] = "";                 /* root: the message says it already */
    if (uid != 0)
        snprintf(who, sizeof who, _("The password of %s:"), pw->pw_name);
    Q.who = sx_label_new(Q.win, who, SX_LABEL_DIM);
    char asks[PATH_MAX + 80] = "";
    const char *end = by;               /* a long path: its end, the program's name is there; all of it as the tooltip */
    if (strlen(by) > 44) {
        end = by + strlen(by) - 42;
        while (((unsigned char) *end & 0xC0) == 0x80)
            end++;
    }
    char shown[PATH_MAX + 8];
    snprintf(shown, sizeof shown, "%s%s", end > by ? "…" : "", end);
    if (*by)
        snprintf(asks, sizeof asks, _("Asked by: %s"), shown);
    Q.named = *by != 0;
    Q.by = sx_label_new(Q.win, asks, SX_LABEL_NORMAL);
    if (end > by)
        sx_widget_tip(Q.by, by);
    Q.field = sx_entry_new(Q.win, "", "");
    sx_entry_secret(Q.field, 1);
    sx_widget_on_change(Q.field, on_go, NULL);
    Q.error = sx_label_new(Q.win, "", SX_LABEL_DIM);
    Q.cancel = sx_button_new(Q.win, _("Cancel"), SX_BUTTON_NORMAL);
    Q.go = sx_button_new(Q.win, _("OK"), SX_BUTTON_ACCENT);
    sx_widget_on_change(Q.cancel, on_cancel, NULL);
    sx_widget_on_change(Q.go, on_go, NULL);
    Q.win->on_destroy = window_gone;
    Q.win->layout = layout;
    sx_window_relayout(Q.win);
    sx_window_focus(Q.win, Q.field);
    return;
bad:
    send_and_drop(dbus_message_new_error(m, "org.freedesktop.PolicyKit1.Error.Failed", "can't ask for that"));
}

static DBusHandlerResult handle(DBusConnection *bus, DBusMessage *m, void *data)
{
    (void) data;
    if (dbus_message_get_type(m) != DBUS_MESSAGE_TYPE_METHOD_CALL)
        return DBUS_HANDLER_RESULT_NOT_YET_HANDLED;
    /* only polkitd asks us: the one that owns polkit's name on the bus (it runs as its own user,
     * "polkitd" on Slackware, not as root) */
    DBusError e;
    dbus_error_init(&e);
    char owner[256] = "";
    DBusMessage *q = dbus_message_new_method_call("org.freedesktop.DBus", "/org/freedesktop/DBus",
                                                  "org.freedesktop.DBus", "GetNameOwner");
    const char *name = PK;
    dbus_message_append_args(q, DBUS_TYPE_STRING, &name, DBUS_TYPE_INVALID);
    DBusMessage *r = dbus_connection_send_with_reply_and_block(bus, q, 2000, &e);
    dbus_message_unref(q);
    const char *o = NULL;
    if (r && dbus_message_get_args(r, NULL, DBUS_TYPE_STRING, &o, DBUS_TYPE_INVALID) && o)
        snprintf(owner, sizeof owner, "%s", o);
    if (r)
        dbus_message_unref(r);
    dbus_error_free(&e);
    const char *sender = dbus_message_get_sender(m), *member = dbus_message_get_member(m);
    if (!*owner || !sender || strcmp(sender, owner)) {
        send_and_drop(dbus_message_new_error(m, DBUS_ERROR_ACCESS_DENIED, "only polkit may ask"));
    } else if (!strcmp(member, "BeginAuthentication")) {
        begin(m);                       /* answered when it's done */
    } else if (!strcmp(member, "CancelAuthentication")) {
        const char *cookie = "";
        dbus_message_get_args(m, NULL, DBUS_TYPE_STRING, &cookie, DBUS_TYPE_INVALID);
        if (Q.win && !strcmp(cookie, Q.cookie)) {
            answer(0, "canceled by polkit");
            sx_window_close(Q.win);
        }
        send_and_drop(dbus_message_new_method_return(m));
    } else {
        send_and_drop(dbus_message_new_error(m, DBUS_ERROR_UNKNOWN_METHOD, member));
    }
    return DBUS_HANDLER_RESULT_HANDLED;
}

/* RegisterAuthenticationAgent(subject (sa{sv}) = ("unix-session", {"session-id": id}), locale,
 * object path) */
/* this login's session id; 0: none */
static int session_id(char *id, size_t n)
{
    const char *sid = getenv("XDG_SESSION_ID");
    if (sid && *sid) {
        snprintf(id, n, "%s", sid);
        return 1;
    }
    FILE *f = fopen("/proc/self/sessionid", "r");   /* the kernel's audit session id: logind's too */
    if (!f || !fgets(id, (int) n, f)) {
        if (f)
            fclose(f);
        return 0;
    }
    fclose(f);
    id[strcspn(id, "\n")] = 0;
    return 1;
}

/* the subject both calls name: unix-session {session-id: id} */
static void append_subject(DBusMessageIter *it, const char *id)
{
    DBusMessageIter st, d, e, v;
    const char *kind = "unix-session", *key = "session-id", *val = id;
    dbus_message_iter_open_container(it, DBUS_TYPE_STRUCT, NULL, &st);
    dbus_message_iter_append_basic(&st, DBUS_TYPE_STRING, &kind);
    dbus_message_iter_open_container(&st, DBUS_TYPE_ARRAY, "{sv}", &d);
    dbus_message_iter_open_container(&d, DBUS_TYPE_DICT_ENTRY, NULL, &e);
    dbus_message_iter_append_basic(&e, DBUS_TYPE_STRING, &key);
    dbus_message_iter_open_container(&e, DBUS_TYPE_VARIANT, "s", &v);
    dbus_message_iter_append_basic(&v, DBUS_TYPE_STRING, &val);
    dbus_message_iter_close_container(&e, &v);
    dbus_message_iter_close_container(&d, &e);
    dbus_message_iter_close_container(&st, &d);
    dbus_message_iter_close_container(it, &st);
}

/* polkit takes one agent per session: while the one we take over (slynx-keyring --polkit-only)
 * is still leaving, ours is refused; so a few more tries, 300 ms apart */
static int REG_TRIES;
static void do_register(void);
static void register_again(SxApp *app, void *data)
{
    (void) app; (void) data;
    do_register();
}

static void do_register(void)
{
    char id[64];
    if (!session_id(id, sizeof id)) {
        fprintf(stderr, "slynx-keyring: no login session; not polkit's agent\n");
        return;
    }
    DBusMessage *m = dbus_message_new_method_call(PK, PK_PATH, PK ".Authority", "RegisterAuthenticationAgent");
    DBusMessageIter it;
    dbus_message_iter_init_append(m, &it);
    append_subject(&it, id);
    const char *locale = getenv("LANG") ? getenv("LANG") : "C", *path = AGENT_PATH;
    dbus_message_iter_append_basic(&it, DBUS_TYPE_STRING, &locale);
    dbus_message_iter_append_basic(&it, DBUS_TYPE_STRING, &path);
    DBusError err;
    dbus_error_init(&err);
    DBusMessage *r = dbus_connection_send_with_reply_and_block(SYS, m, 3000, &err);
    dbus_message_unref(m);
    if (r) {
        dbus_message_unref(r);
        REG_TRIES = 0;
    } else if (REG_TRIES++ < 10) {
        dbus_error_free(&err);
        sx_after(A, 300, register_again, NULL);
    } else {
        fprintf(stderr, "slynx-keyring: polkit didn't take us as its agent: %s\n", err.message);
        dbus_error_free(&err);
        REG_TRIES = 0;
    }
}

/* no longer polkit's agent (slynx-keyring --polkit-only, before it leaves for the full keyring) */
void pk_agent_stop(void)
{
    char id[64];
    if (!SYS || !session_id(id, sizeof id))
        return;
    DBusMessage *m = dbus_message_new_method_call(PK, PK_PATH, PK ".Authority", "UnregisterAuthenticationAgent");
    DBusMessageIter it;
    dbus_message_iter_init_append(m, &it);
    append_subject(&it, id);
    const char *path = AGENT_PATH;
    dbus_message_iter_append_basic(&it, DBUS_TYPE_STRING, &path);
    DBusMessage *r = dbus_connection_send_with_reply_and_block(SYS, m, 3000, NULL);
    dbus_message_unref(m);
    if (r)
        dbus_message_unref(r);
}

/* polkitd started again: register again */
static DBusHandlerResult filter(DBusConnection *bus, DBusMessage *m, void *data)
{
    (void) bus; (void) data;
    const char *name, *old_owner, *new_owner;
    if (dbus_message_is_signal(m, "org.freedesktop.DBus", "NameOwnerChanged") &&
        dbus_message_get_args(m, NULL, DBUS_TYPE_STRING, &name, DBUS_TYPE_STRING, &old_owner, DBUS_TYPE_STRING,
                              &new_owner, DBUS_TYPE_INVALID) &&
        !strcmp(name, PK) && *new_owner)
        do_register();
    return DBUS_HANDLER_RESULT_NOT_YET_HANDLED;
}

/* on the system bus, as polkit's agent for this session; 0: no system bus or no window */
int pk_agent_start(SxApp *app)
{
    if (!app)
        return 0;                       /* it asks in windows: not without X */
    A = app;
    Q.to_helper = Q.from_helper = -1;
    DBusError e;
    dbus_error_init(&e);
    SYS = dbus_bus_get_private(DBUS_BUS_SYSTEM, &e);
    if (!SYS) {
        dbus_error_free(&e);
        return 0;
    }
    dbus_connection_set_exit_on_disconnect(SYS, FALSE);
    static const DBusObjectPathVTable vt = { .message_function = handle };
    dbus_connection_register_object_path(SYS, AGENT_PATH, &vt, NULL);
    dbus_bus_add_match(SYS, "type='signal',interface='org.freedesktop.DBus',member='NameOwnerChanged',arg0='"
                            PK "'", NULL);
    dbus_connection_add_filter(SYS, filter, NULL, NULL);
    do_register();
    sx_dbus_watch(A, SYS, NULL);
    return 1;
}
