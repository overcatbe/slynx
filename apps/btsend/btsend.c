/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* slynx-btsend: files to a phone (or any paired device) over Bluetooth.
 *
 *   slynx-btsend [FILE …]      (slynxbar's Bluetooth: Send a file …; millerSX: right click →
 *                               Send to a device …)
 *
 * The file (none given: Choose… asks millerSX), the device (the paired ones, connected first, a phone
 * before the rest), Send: OBEX Object Push through obexd, BlueZ's own, on the session bus (D-Bus
 * starts it: org.bluez.obex.service). Client1.CreateSession(address, Target "opp"), then
 * ObjectPush1.SendFile for each file, one after the other; the transfer's PropertiesChanged
 * (Transferred, Status) move the bar. The device has to accept. Cancel: Transfer1.Cancel. Sent: a
 * notification and the window closes; a no stays in the window with its reason. obexd blocked in
 * slynxsys → System → Startup → On demand: it says so, and On demand… opens that page (nothing is
 * allowed from here).
 *
 * The devices come from BlueZ on the system bus (apps/slynxsys/bt.c, compiled in, no agent):
 * pairing stays on slynxsys's Bluetooth tab. */
#define _GNU_SOURCE
#include "slynx.h"
#include "bt.h"
#include <dbus/dbus.h>
#include <limits.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#define MAX_FILES 64

typedef struct {
    SxWidget base;
    double part;                            /* 0 … 1 */
} Bar;

enum { S_IDLE, S_CONNECTING, S_SENDING };

static struct {
    SxApp *a;
    SxWindow *win;
    SxWidget *lab_file, *file, *b_choose, *lab_to, *to, *status, *b_send, *b_cancel, *b_demand;
    Bar *bar;
    char *files[MAX_FILES];                 /* given on the command line (more than one: the entry shows how many) */
    int n_files;
    BtAdapter ad;
    BtDev dev[BT_MAX];
    int n_dev;
    int pick[BT_MAX], n_pick;               /* the dropdown's devices: indexes in dev */
    char to_addr[24], to_name[128];         /* the one sending goes to */
    const char *names[BT_MAX];
    char name_buf[BT_MAX][160];
    int picking;
    int blocked;                            /* obexd is blocked in On demand: the button to that page */
    int noted;                              /* the status says why it can't send (off, no device …) */
    /* the sending */
    DBusConnection *bus;                    /* the session bus: obexd */
    int state, cancelled;
    DBusPendingCall *wait;                  /* CreateSession or SendFile asked, no answer yet */
    char session[128], transfer[160];
    char *send[MAX_FILES];                  /* what is sent now, in order */
    int n_send, cur;
    int said;                               /* the file the status names as being sent (-1 none yet) */
    unsigned long long total, done, size_now;
} S;

static void say(const char *t)
{
    sx_label_set(S.status, t);
    sx_window_relayout(S.win);
}

static void bar_paint(SxWidget *w, SxCanvas *c)
{
    SxTheme *t = &S.a->theme;
    int r = sx_px(S.a, t->radius);
    sx_rrect(c, &t->surface, w->x, w->y, w->w, w->h, r);
    int fw = (int) (w->w * (S.bar->part < 0 ? 0 : S.bar->part > 1 ? 1 : S.bar->part));
    if (fw > 0)
        sx_rrect(c, &t->accent, w->x, w->y, fw, w->h, r);
}
static const SxClass BAR = { .name = "btsend-bar", .paint = bar_paint };

static void set_part(double p)
{
    S.bar->part = p;
    sx_widget_redraw(&S.bar->base);
}

static const char *base_name(const char *p)
{
    const char *b = strrchr(p, '/');
    return b && b[1] ? b + 1 : p;
}

/* ---- the devices: the paired ones, connected first, then a phone, then the rest ---- */
static int rank(const BtDev *d)
{
    return (d->connected ? 0 : 2) + (strstr(d->icon, "phone") ? 0 : 1);
}

static void read_devices(void)
{
    char was[24];
    int sel = sx_dropdown_get(S.to);
    snprintf(was, sizeof was, "%s", sel >= 0 && sel < S.n_pick ? S.dev[S.pick[sel]].addr : "");
    S.n_dev = bt_read(&S.ad, S.dev, BT_MAX);
    S.n_pick = 0;
    for (int r = 0; r < 4; r++)
        for (int i = 0; i < S.n_dev; i++)
            if (S.dev[i].paired && !S.dev[i].blocked && rank(&S.dev[i]) == r)
                S.pick[S.n_pick++] = i;
    int keep = 0;
    for (int k = 0; k < S.n_pick; k++) {
        const BtDev *d = &S.dev[S.pick[k]];
        snprintf(S.name_buf[k], sizeof S.name_buf[k], "%.120s%s", d->name, d->connected ? _(" · connected") : "");
        S.names[k] = S.name_buf[k];
        if (*was && !strcmp(d->addr, was))
            keep = k;
    }
    sx_dropdown_set_items(S.to, S.names, S.n_pick, S.n_pick ? keep : -1);
    if (S.state == S_IDLE) {
        int can = S.ad.present && S.ad.powered && S.n_pick;
        sx_widget_disable(S.to, !can);
        sx_widget_disable(S.b_send, !can);
        const char *why = !S.ad.present ? _("No Bluetooth here, or bluetoothd isn't running.")
                        : !S.ad.powered ? _("Bluetooth is off: switch it on (the bar's Bluetooth, or Bluetooth settings).")
                        : !S.n_pick ? _("No paired device: pair the phone in Bluetooth settings first.") : NULL;
        if (why)
            say(why);
        else if (S.noted)
            say("");                        /* it can send now: the old reason goes */
        S.noted = why != NULL;
    }
}

static int SOON;
static void read_now(SxApp *a, void *d)
{
    (void) a, (void) d;
    SOON = 0;
    read_devices();
}

static void bt_changed(void)                /* BlueZ said something changed: once, a moment later */
{
    if (!SOON)
        SOON = sx_after(S.a, 300, read_now, NULL);
}

/* ---- obexd ---- */
static void idle_again(void)
{
    S.state = S_IDLE;
    S.wait = NULL;
    S.transfer[0] = 0;
    for (int i = 0; i < S.n_send; i++)
        free(S.send[i]);
    S.n_send = 0;
    sx_widget_show(S.b_cancel, 0);
    sx_widget_show(S.b_send, 1);
    sx_widget_disable(S.b_choose, 0);
    sx_widget_disable(S.file, S.n_files > 1);
    read_devices();                         /* Send and the devices as they are now */
    sx_window_relayout(S.win);
}

static void end_session(void)
{
    if (!*S.session || !S.bus)
        return;
    const char *p = S.session;
    DBusMessage *m = dbus_message_new_method_call("org.bluez.obex", "/org/bluez/obex", "org.bluez.obex.Client1",
                                                  "RemoveSession");
    dbus_message_append_args(m, DBUS_TYPE_OBJECT_PATH, &p, DBUS_TYPE_INVALID);
    dbus_connection_send(S.bus, m, NULL);
    dbus_message_unref(m);
    dbus_connection_flush(S.bus);
    S.session[0] = 0;
}

static void failed(const char *why)
{
    end_session();
    idle_again();
    set_part(0);
    sx_widget_show(S.b_demand, S.blocked);
    say(why);
}

/* blocked by slynx: the file apps/slynxsys/guard.c puts before bluez's own, its first line says so */
static int obexd_blocked(void)
{
    const char *x = getenv("XDG_DATA_HOME"), *h = getenv("HOME");
    char p[PATH_MAX], l[200] = "";
    snprintf(p, sizeof p, "%s%s/slynx/dbus-services/org.bluez.obex.service", x && *x ? x : h ? h : "",
             x && *x ? "" : "/.local/share");
    FILE *f = fopen(p, "r");
    if (!f)
        return 0;
    int ours = fgets(l, sizeof l, f) && !strncmp(l, "# blocked by slynx", 18);
    fclose(f);
    return ours;
}

/* an error's words: ours where we know better, else obexd's own */
static void error_words(DBusMessage *r, char *out, size_t n)
{
    const char *name = dbus_message_get_error_name(r), *text = "";
    dbus_message_get_args(r, NULL, DBUS_TYPE_STRING, &text, DBUS_TYPE_INVALID);
    int gone = name && (!strcmp(name, DBUS_ERROR_SERVICE_UNKNOWN) || !strcmp(name, DBUS_ERROR_SPAWN_EXEC_FAILED));
    int no_start = name && (!strncmp(name, "org.freedesktop.DBus.Error.Spawn.", 33) || !strcmp(name, DBUS_ERROR_TIMED_OUT));
    S.blocked = (gone || no_start) && obexd_blocked();
    if (S.blocked)
        snprintf(out, n, "%s", _("obexd is blocked: allow org.bluez.obex in Startup → On demand."));
    else if (gone)
        snprintf(out, n, "%s", _("obexd isn't there to send with (it comes with bluez)."));
    else if (no_start)
        snprintf(out, n, "%s", _("obexd is there, but didn't start."));
    else if (name && !strcmp(name, DBUS_ERROR_NO_REPLY))
        snprintf(out, n, _("%.120s didn't answer."), S.to_name);
    else
        snprintf(out, n, _("Not sent: %.250s"), text && *text ? text : name ? name : _("no reason given"));
}

static void send_next(void);

static void file_sent(DBusPendingCall *pc, void *data)
{
    (void) data;
    DBusMessage *r = dbus_pending_call_steal_reply(pc);
    dbus_pending_call_unref(pc);
    S.wait = NULL;
    if (S.cancelled) {
        if (r)
            dbus_message_unref(r);
        failed(_("Cancelled."));
        return;
    }
    if (!r || dbus_message_get_type(r) == DBUS_MESSAGE_TYPE_ERROR) {
        char why[400] = "";
        if (r)
            error_words(r, why, sizeof why);
        if (r)
            dbus_message_unref(r);
        failed(*why ? why : _("Not sent."));
        return;
    }
    const char *t = "";
    DBusMessageIter it;
    if (dbus_message_iter_init(r, &it) && dbus_message_iter_get_arg_type(&it) == DBUS_TYPE_OBJECT_PATH)
        dbus_message_iter_get_basic(&it, &t);
    snprintf(S.transfer, sizeof S.transfer, "%s", t);
    dbus_message_unref(r);
    char m[400];
    snprintf(m, sizeof m, S.n_send > 1 ? _("Waiting for %.120s to take %.200s (%d of %d) …") : _("Waiting for %.120s to take %.200s …"),
             S.to_name, base_name(S.send[S.cur]), S.cur + 1, S.n_send);
    say(m);
}

static void send_next(void)
{
    if (S.cur >= S.n_send) {                /* all of them: told, and gone */
        end_session();
        char body[400];
        if (S.n_send == 1)
            snprintf(body, sizeof body, "%.300s", base_name(S.send[0]));
        else
            snprintf(body, sizeof body, ngettext("%d file", "%d files", (unsigned long) S.n_send), S.n_send);
        char sum[200];
        snprintf(sum, sizeof sum, _("Sent to %.150s"), S.to_name);
        sx_notify(_("Bluetooth"), "slynxbar-bluetooth-connected", sum, body, 5000);
        S.a->quit = 1;                      /* done: gone (a close from here would wait for an X event) */
        return;
    }
    struct stat st;
    S.size_now = stat(S.send[S.cur], &st) == 0 ? (unsigned long long) st.st_size : 0;
    const char *f = S.send[S.cur];
    DBusMessage *m = dbus_message_new_method_call("org.bluez.obex", S.session, "org.bluez.obex.ObjectPush1", "SendFile");
    dbus_message_append_args(m, DBUS_TYPE_STRING, &f, DBUS_TYPE_INVALID);
    DBusPendingCall *pc = NULL;
    if (!dbus_connection_send_with_reply(S.bus, m, &pc, 30000) || !pc) {
        dbus_message_unref(m);
        failed(_("Not sent: the session bus doesn't take it."));
        return;
    }
    dbus_message_unref(m);
    S.wait = pc;
    dbus_pending_call_set_notify(pc, file_sent, NULL, NULL);
    dbus_connection_flush(S.bus);
}

static void session_made(DBusPendingCall *pc, void *data)
{
    (void) data;
    DBusMessage *r = dbus_pending_call_steal_reply(pc);
    dbus_pending_call_unref(pc);
    S.wait = NULL;
    const char *p = "";
    int ok = r && dbus_message_get_type(r) != DBUS_MESSAGE_TYPE_ERROR &&
             dbus_message_get_args(r, NULL, DBUS_TYPE_OBJECT_PATH, &p, DBUS_TYPE_INVALID);
    if (ok)
        snprintf(S.session, sizeof S.session, "%s", p);
    if (S.cancelled) {                      /* cancelled while it connected: it goes again */
        if (r)
            dbus_message_unref(r);
        failed(_("Cancelled."));
        return;
    }
    if (!ok) {
        char why[400] = "";
        if (r)
            error_words(r, why, sizeof why);
        if (r)
            dbus_message_unref(r);
        failed(*why ? why : _("Not sent."));
        return;
    }
    dbus_message_unref(r);
    S.state = S_SENDING;
    send_next();
}

/* the transfer's news: how far, done, or failed */
static DBusHandlerResult on_signal(DBusConnection *c, DBusMessage *m, void *data)
{
    (void) c, (void) data;
    if (!dbus_message_is_signal(m, "org.freedesktop.DBus.Properties", "PropertiesChanged") || !*S.transfer ||
        strcmp(dbus_message_get_path(m) ? dbus_message_get_path(m) : "", S.transfer))
        return DBUS_HANDLER_RESULT_NOT_YET_HANDLED;
    DBusMessageIter it, props;
    const char *iface = "";
    if (!dbus_message_iter_init(m, &it) || dbus_message_iter_get_arg_type(&it) != DBUS_TYPE_STRING)
        return DBUS_HANDLER_RESULT_NOT_YET_HANDLED;
    dbus_message_iter_get_basic(&it, &iface);
    if (strcmp(iface, "org.bluez.obex.Transfer1") || !dbus_message_iter_next(&it) ||
        dbus_message_iter_get_arg_type(&it) != DBUS_TYPE_ARRAY)
        return DBUS_HANDLER_RESULT_NOT_YET_HANDLED;
    dbus_message_iter_recurse(&it, &props);
    const char *status = NULL;
    while (dbus_message_iter_get_arg_type(&props) == DBUS_TYPE_DICT_ENTRY) {
        DBusMessageIter e, v;
        const char *key;
        dbus_message_iter_recurse(&props, &e);
        dbus_message_iter_get_basic(&e, &key);
        dbus_message_iter_next(&e);
        dbus_message_iter_recurse(&e, &v);
        if (!strcmp(key, "Transferred") && dbus_message_iter_get_arg_type(&v) == DBUS_TYPE_UINT64) {
            dbus_uint64_t n;
            dbus_message_iter_get_basic(&v, &n);
            if (S.total)
                set_part((double) (S.done + n) / (double) S.total);
            if (S.said != S.cur && !S.cancelled) {   /* taken: once per file */
                char msg[400];
                snprintf(msg, sizeof msg, S.n_send > 1 ? _("Sending %.200s to %.120s (%d of %d) …") : _("Sending %.200s to %.120s …"),
                         base_name(S.send[S.cur]), S.to_name, S.cur + 1, S.n_send);
                say(msg);
                S.said = S.cur;
            }
        } else if (!strcmp(key, "Status") && dbus_message_iter_get_arg_type(&v) == DBUS_TYPE_STRING) {
            dbus_message_iter_get_basic(&v, &status);
        }
        dbus_message_iter_next(&props);
    }
    if (status && !strcmp(status, "complete")) {
        S.done += S.size_now;
        if (S.total)
            set_part((double) S.done / (double) S.total);
        S.transfer[0] = 0;
        S.cur++;
        send_next();
    } else if (status && !strcmp(status, "error")) {
        char why[300];
        snprintf(why, sizeof why, S.cancelled ? _("Cancelled.") : _("%.120s didn't take it (said no, or the connection broke)."), S.to_name);
        S.transfer[0] = 0;
        failed(why);
    }
    return DBUS_HANDLER_RESULT_NOT_YET_HANDLED;
}

static int bus_up(void)
{
    if (S.bus)
        return 1;
    S.bus = dbus_bus_get_private(DBUS_BUS_SESSION, NULL);
    if (!S.bus)
        return 0;
    dbus_connection_set_exit_on_disconnect(S.bus, FALSE);
    dbus_bus_add_match(S.bus, "type='signal',sender='org.bluez.obex',interface='org.freedesktop.DBus.Properties',"
                              "member='PropertiesChanged'", NULL);
    dbus_connection_add_filter(S.bus, on_signal, NULL, NULL);
    sx_dbus_watch(S.a, S.bus, NULL);
    return 1;
}

/* ---- the window ---- */
static void on_send(SxWidget *w, void *d)
{
    (void) w, (void) d;
    if (S.state != S_IDLE)
        return;
    int sel = sx_dropdown_get(S.to);
    if (sel < 0 || sel >= S.n_pick) {
        say(_("Pick the device first."));
        return;
    }
    S.n_send = 0;
    if (S.n_files > 1) {
        for (int i = 0; i < S.n_files; i++)
            S.send[S.n_send++] = strdup(S.files[i]);
    } else if (*sx_entry_get(S.file)) {
        S.send[S.n_send++] = strdup(sx_entry_get(S.file));
    }
    if (!S.n_send) {
        say(_("Choose the file first."));
        return;
    }
    S.total = S.done = 0;
    for (int i = 0; i < S.n_send; i++) {    /* only real files: a folder can't be sent this way */
        struct stat st;
        if (stat(S.send[i], &st) != 0 || !S_ISREG(st.st_mode)) {
            char m[400];
            snprintf(m, sizeof m, _("Not a file it can send: %.300s"), S.send[i]);
            for (int k = 0; k < S.n_send; k++)
                free(S.send[k]);
            S.n_send = 0;
            say(m);
            return;
        }
        S.total += (unsigned long long) st.st_size;
        char cwd[PATH_MAX], *full = NULL;   /* obexd is in another folder: the whole path */
        if (*S.send[i] != '/' && getcwd(cwd, sizeof cwd) && asprintf(&full, "%s/%s", cwd, S.send[i]) >= 0) {
            free(S.send[i]);
            S.send[i] = full;
        }
    }
    const BtDev *dv = &S.dev[S.pick[sel]];
    snprintf(S.to_addr, sizeof S.to_addr, "%s", dv->addr);
    snprintf(S.to_name, sizeof S.to_name, "%s", dv->name);
    if (!bus_up()) {
        failed(_("No session bus: obexd can't be reached."));
        return;
    }
    /* CreateSession(address, {"Target": "opp"}): obexd connects to it (the device may ask first) */
    DBusMessage *m = dbus_message_new_method_call("org.bluez.obex", "/org/bluez/obex", "org.bluez.obex.Client1",
                                                  "CreateSession");
    DBusMessageIter it, dict, e, v;
    const char *addr = S.to_addr, *key = "Target", *opp = "opp";
    dbus_message_iter_init_append(m, &it);
    dbus_message_iter_append_basic(&it, DBUS_TYPE_STRING, &addr);
    dbus_message_iter_open_container(&it, DBUS_TYPE_ARRAY, "{sv}", &dict);
    dbus_message_iter_open_container(&dict, DBUS_TYPE_DICT_ENTRY, NULL, &e);
    dbus_message_iter_append_basic(&e, DBUS_TYPE_STRING, &key);
    dbus_message_iter_open_container(&e, DBUS_TYPE_VARIANT, "s", &v);
    dbus_message_iter_append_basic(&v, DBUS_TYPE_STRING, &opp);
    dbus_message_iter_close_container(&e, &v);
    dbus_message_iter_close_container(&dict, &e);
    dbus_message_iter_close_container(&it, &dict);
    DBusPendingCall *pc = NULL;
    if (!dbus_connection_send_with_reply(S.bus, m, &pc, 60000) || !pc) {
        dbus_message_unref(m);
        failed(_("Not sent: the session bus doesn't take it."));
        return;
    }
    dbus_message_unref(m);
    S.wait = pc;
    dbus_pending_call_set_notify(pc, session_made, NULL, NULL);
    dbus_connection_flush(S.bus);
    S.state = S_CONNECTING;
    S.cancelled = 0;
    S.cur = 0;
    S.said = -1;
    set_part(0);
    S.blocked = 0;
    sx_widget_show(S.b_demand, 0);
    sx_widget_show(S.b_send, 0);
    sx_widget_show(S.b_cancel, 1);
    sx_widget_disable(S.b_choose, 1);
    sx_widget_disable(S.file, 1);
    sx_widget_disable(S.to, 1);
    char msg[300];
    snprintf(msg, sizeof msg, _("Connecting to %.120s …"), S.to_name);
    say(msg);
}

static void on_cancel(SxWidget *w, void *d)
{
    (void) w, (void) d;
    if (S.state == S_IDLE || S.cancelled)
        return;
    S.cancelled = 1;
    say(_("Cancelling …"));
    if (*S.transfer) {                      /* the transfer's Status "error" comes back: then it ends */
        DBusMessage *m = dbus_message_new_method_call("org.bluez.obex", S.transfer, "org.bluez.obex.Transfer1", "Cancel");
        dbus_connection_send(S.bus, m, NULL);
        dbus_message_unref(m);
        dbus_connection_flush(S.bus);
    }                                       /* else: the answer still to come ends it (session_made, file_sent) */
}

static void on_demand(SxWidget *w, void *d)
{
    (void) w, (void) d;
    char *argv[] = { "slynxsys", "--page", "system/startup/On demand", NULL };
    sx_spawn(argv, NULL);
}

static void show_files(void)
{
    if (S.n_files > 1) {
        char t[400];
        snprintf(t, sizeof t, ngettext("%d file: %.200s …", "%d files: %.200s …", (unsigned long) S.n_files), S.n_files,
                 base_name(S.files[0]));
        sx_entry_set(S.file, t);
    } else {
        sx_entry_set(S.file, S.n_files ? S.files[0] : "");
    }
    sx_widget_disable(S.file, S.n_files > 1);
}

static void chosen(SxApp *a, int code, const char *out, void *d)
{
    (void) a, (void) code, (void) d;
    S.picking = 0;
    char p[PATH_MAX];
    snprintf(p, sizeof p, "%.*s", (int) strcspn(out ? out : "", "\n"), out ? out : "");
    if (!*p)
        return;
    for (int i = 0; i < S.n_files; i++)
        free(S.files[i]);
    S.files[0] = strdup(p);
    S.n_files = 1;
    show_files();
    say("");
}

static void on_choose(SxWidget *w, void *d)
{
    (void) w, (void) d;
    if (S.picking || S.state != S_IDLE)
        return;
    const char *h = getenv("HOME");
    char *argv[] = { "millersx", "--choose", "file", (char *) (h && *h ? h : "/"), NULL };
    if (sx_run_async(S.a, argv, NULL, NULL, SX_RUN_QUIET, chosen, NULL) >= 0)
        S.picking = 1;
    else
        say(_("millerSX isn't there to choose a file: give the file's path."));
}

static void paint(SxWindow *w, SxCanvas *c, void *d)
{
    (void) d;
    sx_fill(c, &w->app->theme.bg, 0, 0, w->w, w->h);
}

static void layout(SxWindow *w, void *d)
{
    (void) d;
    SxApp *a = w->app;
    int pad = sx_px(a, 12), ch = sx_control_height(a), lw = 0, bw, bh, y = pad;
    SxWidget *labs[] = { S.lab_file, S.lab_to };
    for (int i = 0; i < 2; i++) {
        sx_widget_size(labs[i], &bw, &bh);
        lw = bw > lw ? bw : lw;
    }
    int fx = pad + lw + pad, fw = w->w - fx - pad;
    sx_widget_size(S.lab_file, &bw, &bh);
    sx_widget_place(S.lab_file, pad, y + (ch - bh) / 2, bw, bh);
    sx_widget_size(S.b_choose, &bw, &bh);
    sx_widget_place(S.b_choose, w->w - pad - bw, y, bw, ch);
    sx_widget_place(S.file, fx, y, fw - bw - pad / 2, ch);
    y += ch + pad / 2;
    sx_widget_size(S.lab_to, &bw, &bh);
    sx_widget_place(S.lab_to, pad, y + (ch - bh) / 2, bw, bh);
    sx_widget_place(S.to, fx, y, fw, ch);
    y += ch + pad;
    sx_widget_place(&S.bar->base, fx, y, fw, sx_px(a, 8));
    y += sx_px(a, 8) + pad / 2;
    int sh;
    sx_widget_size(S.status, &bw, &sh);
    sx_widget_place(S.status, fx, y, fw, sh);
    int by = w->h - pad - ch;
    SxWidget *b = S.state == S_IDLE ? S.b_send : S.b_cancel;
    sx_widget_size(b, &bw, &bh);
    sx_widget_place(b, w->w - pad - bw, by, bw, ch);
    int rx = w->w - pad - bw - pad / 2;
    sx_widget_size(S.b_demand, &bw, &bh);
    sx_widget_place(S.b_demand, rx - bw, by, bw, ch);
}

static void gone(SxWindow *w, void *d)
{
    (void) w, (void) d;
    if (*S.transfer && S.bus) {             /* closed while sending: it stops */
        DBusMessage *m = dbus_message_new_method_call("org.bluez.obex", S.transfer, "org.bluez.obex.Transfer1", "Cancel");
        dbus_connection_send(S.bus, m, NULL);
        dbus_message_unref(m);
    }
    end_session();
    S.a->quit = 1;
}

int main(int argc, char **argv)
{
    if (argc > 1 && (!strcmp(argv[1], "-h") || !strcmp(argv[1], "--help"))) {
        printf("usage: slynx-btsend [FILE …]   files to a paired phone (or any device) over Bluetooth\n");
        return 0;
    }
    S.a = sx_open();
    if (!S.a)
        return 1;
    for (int i = 1; i < argc && S.n_files < MAX_FILES; i++) {
        const char *f = argv[i];
        if (!strncmp(f, "file://", 7))
            f += 7;
        if (*f)
            S.files[S.n_files++] = strdup(f);
    }
    S.win = sx_window_new(S.a, _("Send by Bluetooth"), sx_px(S.a, 560), sx_px(S.a, 230), sx_px(S.a, 440),
                          sx_px(S.a, 210), paint, NULL, NULL);
    if (!S.win)
        return 1;
    sx_window_main(S.win);
    S.win->on_destroy = gone;
    S.lab_file = sx_label_new(S.win, _("File"), SX_LABEL_NORMAL);
    S.file = sx_entry_new(S.win, "", _("the file to send"));
    S.b_choose = sx_button_new(S.win, _("Choose…"), SX_BUTTON_NORMAL);
    sx_widget_on_change(S.b_choose, on_choose, NULL);
    S.lab_to = sx_label_new(S.win, _("To"), SX_LABEL_NORMAL);
    S.to = sx_dropdown_new(S.win, NULL, 0, -1);
    S.bar = calloc(1, sizeof *S.bar);
    S.bar->base.cls = &BAR;
    S.bar->base.visible = 1;
    sx_window_add(S.win, &S.bar->base);
    S.status = sx_label_new(S.win, "", SX_LABEL_DIM);
    S.b_send = sx_button_new(S.win, _("Send"), SX_BUTTON_ACCENT);
    sx_widget_on_change(S.b_send, on_send, NULL);
    S.b_cancel = sx_button_new(S.win, _("Cancel"), SX_BUTTON_NORMAL);
    sx_widget_on_change(S.b_cancel, on_cancel, NULL);
    sx_widget_show(S.b_cancel, 0);
    S.b_demand = sx_button_new(S.win, _("On demand…"), SX_BUTTON_NORMAL);
    sx_widget_on_change(S.b_demand, on_demand, NULL);
    sx_widget_show(S.b_demand, 0);
    show_files();
    bt_init(S.a, bt_changed, 0);            /* no agent: pairing is slynxsys's */
    read_devices();
    S.win->layout = layout;
    sx_window_relayout(S.win);
    sx_main(S.a);
    return 0;
}
