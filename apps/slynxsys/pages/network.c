/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* System → Network: the devices, Wi-Fi, and every saved connection (cable, Wi-Fi, VPN) with its
 * own buttons: connect or disconnect, its settings, forget it.
 *
 * NetworkManager does the work and keeps the saved connections (../net.c talks to it over D-Bus);
 * this page shows what it has, every few seconds anew, and passes on what you choose. No Apply:
 * it happens when you click; a connection's settings when you press Save.
 *
 * The Bluetooth tab: BlueZ, spoken to directly (../bt.c): on or off, Search (20 seconds), the
 * devices (paired first, connected or not, the battery when told), and per device Connect /
 * Disconnect, Pair (then trusted, so it comes back by itself), Forget. Pairing codes are asked in
 * a window of ours (bt.c's agent). */
#include "../sys.h"
#include "../net.h"
#include "../conndlg.h"
#include "../netsx.h"
#include <sys/stat.h>
#include <unistd.h>
#include "../bt.h"
#include "layout.h"                     /* "Show on the bar": the bars' layouts (apps/bar/layout.c) */
#include <strings.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum {
    G_NONM = 1, G_NM = 2, G_DEV = 3,                    /* G_DEV … G_DEV + NET_MAX_DEV - 1 */
    G_AP = G_DEV + NET_MAX_DEV,                         /* G_AP … G_AP + NET_MAX_AP - 1 */
    G_PASS = G_AP + NET_MAX_AP, G_HWOFF, G_NOWIFI,
    G_CONN,                                             /* G_CONN … G_CONN + NET_MAX_CONN - 1 */
    G_NOCONN = G_CONN + NET_MAX_CONN, G_HIDDEN, G_KEYRING, G_BY,
    G_BT_NONE, G_BT, G_BT_PICKED
};
enum { TAB_CONN = 1, TAB_BT };
_Static_assert(G_BT_PICKED <= 63, "slynxsys has 63 groups");

static struct {
    SysForm *form;
    unsigned token;             /* form_token: still this page? (sys_form_is) */
    Net n;
    SxWidget *by, *by_boot;         /* who runs the network */
    SxWidget *dev_name[NET_MAX_DEV], *dev_state[NET_MAX_DEV], *dev_addr[NET_MAX_DEV], *dev_off[NET_MAX_DEV];
    SxWidget *wifi, *scan, *hidden;
    SxWidget *ap_label[NET_MAX_AP], *ap_btn[NET_MAX_AP];
    SxWidget *pass_label, *pass, *pass_go, *pass_cancel;
    char pass_ssid[64];             /* the network the password is for ("" none asked) */
    SxWidget *h_name, *h_pass, *h_go, *h_cancel;
    /* the saved connections: a row each */
    SxWidget *c_label[NET_MAX_CONN], *c_up[NET_MAX_CONN], *c_set[NET_MAX_CONN], *c_forget[NET_MAX_CONN];
    char forget_uuid[64];           /* Forget pressed once on this one: the second press deletes */
    SxWidget *ovpn, *ovpn_go;
    /* Bluetooth */
    SxWidget *tabs, *bt_on, *bt_scan, *bt_vis, *bt_state, *bt_list, *bt_title, *bt_info, *bt_conn, *bt_block, *bt_forget;
    SxWidget *bt_bar, *bt_login;    /* Show on the bar, Off at login (slynx-power --login) */
    int search_now;                 /* opened as …/Bluetooth/Search (slynxbar's menu): searching at once */
    BtAdapter ad;
    BtDev dev[BT_MAX];
    int n_dev, picked_bt, busy_bt, forget_armed;
    int bt_act[BT_MAX][3];          /* what each device row's icons do (B_*) */
    char bt_text[BT_MAX][300], picked_path[128];
    const char *bt_rows[BT_MAX];
} P;
static int BY_BUSY, BY_TO;              /* the network is changing hands: to slynx-net 1, NetworkManager 0 */

static int TAB = TAB_CONN;

/* ---- Bluetooth ---- */
static const char *kind_word(const char *icon)
{
    if (strstr(icon, "audio") || strstr(icon, "head"))
        return _("headphones / speaker");
    if (strstr(icon, "keyboard"))
        return _("keyboard");
    if (strstr(icon, "mouse"))
        return _("mouse");
    if (strstr(icon, "phone"))
        return _("phone");
    if (strstr(icon, "computer"))
        return _("computer");
    if (strstr(icon, "gaming"))
        return _("game controller");
    return "";
}

enum { B_CONN, B_BLOCK, B_FORGET };

static void bt_fill(void)
{
    if (!sys_form_is(P.form, P.token))
        return;
    P.n_dev = bt_read(&P.ad, P.dev, BT_MAX);
    form_show_group(P.form, G_BT_NONE, !P.ad.present);
    form_show_group(P.form, G_BT, P.ad.present);
    sx_check_set(P.bt_on, P.ad.powered);
    sx_check_set(P.bt_vis, P.ad.visible);
    sx_widget_disable(P.bt_vis, !P.ad.powered);
    sx_widget_disable(P.bt_scan, !P.ad.powered || P.busy_bt);
    sx_button_set_text(P.bt_scan, P.ad.discovering ? _("Stop searching") : _("Search"));
    char st[200];
    int conn = 0;
    for (int i = 0; i < P.n_dev; i++)
        conn += P.dev[i].connected;
    /* TRANSLATORS: Bluetooth is off / on */
    snprintf(st, sizeof st, "%s%s", !P.ad.powered ? _("Off") : P.ad.discovering ? _("Searching …") : _("On"),
             conn ? (conn == 1 ? _("   ·   1 connected") : _("   ·   several connected")) : "");
    sx_label_set(P.bt_state, st);
    P.picked_bt = -1;
    for (int i = 0; i < P.n_dev; i++) {
        BtDev *d = &P.dev[i];
        char bat[32] = "";
        if (d->battery >= 0)
            snprintf(bat, sizeof bat, _("battery %d%%"), d->battery);
        const char *k = kind_word(d->icon);
        snprintf(P.bt_text[i], sizeof P.bt_text[0], "%s %s\t%s\t%s\t%s\t%s%s", d->connected ? "●" : " ", d->name,
                 d->blocked ? _("blocked") : d->connected ? _("connected") : d->paired ? _("paired") : _("found nearby"),
                 bat, k, d->addr, d->trusted ? _("   connects by itself") : "");
        P.bt_rows[i] = P.bt_text[i];
        if (*P.picked_path && !strcmp(d->path, P.picked_path))
            P.picked_bt = i;
    }
    sx_list_set_items(P.bt_list, P.bt_rows, P.n_dev, P.picked_bt);
    for (int i = 0; i < P.n_dev; i++) {         /* each device's icons */
        BtDev *d = &P.dev[i];
        const char *icons[3], *tips[3];
        int n = 0, *a = P.bt_act[i];
        a[n] = B_CONN;
        icons[n] = d->connected ? "network-disconnect" : "network-connect";
        tips[n++] = !d->paired ? N_("Pair") : d->connected ? N_("Disconnect") : N_("Connect");
        a[n] = B_BLOCK, icons[n] = "action-unavailable", tips[n++] = d->blocked ? N_("Unblock") : N_("Block");
        if (d->paired)
            a[n] = B_FORGET, icons[n] = "edit-delete", tips[n++] = N_("Forget");
        sx_list_row_actions(P.bt_list, i, icons, tips, n);
    }
    sx_window_relayout(form_window(P.form));
}

static int REFRESH;
static void bt_refresh_now(SxApp *a, void *d)
{
    (void) a; (void) d;
    REFRESH = 0;
    bt_fill();
}

static void bt_changed(void)            /* BlueZ said something changed: once, a moment later */
{
    if (!REFRESH)
        REFRESH = sx_after(sys_app(), 300, bt_refresh_now, NULL);
}

static void bt_done(int ok, const char *why)
{
    P.busy_bt = 0;
    char m[300];
    snprintf(m, sizeof m, ok ? _("Done.") : _("Not done: %.250s"), *why ? why : _("Bluetooth said no"));
    sys_status(m);
    bt_fill();
}

static void bt_paired(int ok, const char *why)
{
    if (ok && *P.picked_path)
        bt_trust(P.picked_path, 1, NULL);       /* so it comes back by itself */
    bt_done(ok, why);
}

static void bt_stop_scan(SysForm *f)
{
    (void) f;
    if (P.ad.discovering)
        bt_scan(0, NULL);
}

/* the Bluetooth widget on a bar: on any bar? */
static const char *const BAR_PROG[] = { "bar", "bar2", "bar3", "bar4" };

static int bt_on_a_bar(void)
{
    LayoutEnt e[LAYOUT_MAX];
    for (int b = 0; b < 4; b++) {
        int n = layout_read(BAR_PROG[b], b + 1, e, LAYOUT_MAX);
        for (int i = 0; i < n; i++)
            if (e[i].kind == L_BT)
                return 1;
    }
    return 0;
}

/* on: onto bar 1's right side, after the network (else before the sound, else before the clock,
 * else at its end); off: off every bar. Saved at once: the bars take it as they come */
static void bt_on_bar(int on)
{
    LayoutEnt e[LAYOUT_MAX];
    if (on) {
        if (bt_on_a_bar())
            return;
        int n = layout_read("bar", 1, e, LAYOUT_MAX), at = -1;
        for (int i = 0; i < n && at < 0; i++)
            if (e[i].kind == L_NET && e[i].side == 1)
                at = i + 1;
        for (int i = 0; i < n && at < 0; i++)
            if ((e[i].kind == L_SND || e[i].kind == L_CLOCK) && e[i].side == 1)
                at = i;
        if (at < 0)
            at = n;
        if (n >= LAYOUT_MAX)
            return;
        memmove(&e[at + 1], &e[at], sizeof e[0] * (size_t) (n - at));
        memset(&e[at], 0, sizeof e[at]);
        e[at].kind = L_BT;
        e[at].side = 1;
        layout_put("bar", e, n + 1);
        sx_settings_save(sys_app(), "bar");
        return;
    }
    for (int b = 0; b < 4; b++) {
        int n = layout_read(BAR_PROG[b], b + 1, e, LAYOUT_MAX), k = 0;
        for (int i = 0; i < n; i++)
            if (e[i].kind != L_BT)
                e[k++] = e[i];
        if (k != n) {
            layout_put(BAR_PROG[b], e, k);
            sx_settings_save(sys_app(), BAR_PROG[b]);
        }
    }
}

static void on_bt(SxWidget *w, void *data)
{
    (void) data;
    if (w == P.bt_on) {
        bt_power(sx_check_get(w), bt_done);
        return;
    }
    if (w == P.bt_vis) {
        bt_visible(sx_check_get(w), bt_done);
        sys_status(sx_check_get(w) ? _("Visible for 3 minutes, then by itself not.") : _("Not visible."));
        return;
    }
    if (w == P.bt_login) {
        if (sx_check_get(w))
            sx_setting_put("bluetooth", "off-at-login", "yes");
        else
            sx_setting_remove("bluetooth", "off-at-login");
        if (!sx_settings_save(sys_app(), "bluetooth"))
            sys_status(_("Couldn't write a settings file."));
        return;
    }
    if (w == P.bt_bar) {
        bt_on_bar(sx_check_get(w));
        sys_status(sx_check_get(w) ? _("On the bar, beside the network.") : _("Off every bar."));
        return;
    }
    if (w == P.bt_scan) {
        int on = !P.ad.discovering;
        bt_scan(on, bt_done);
        if (on)
            form_after(P.form, 20000, bt_stop_scan);
        return;
    }
}

/* Forget, asked first (the device's name in the question) */
static void forget_answer(int button, void *data)
{
    char *path = data;
    if (button == 1 && sys_form_is(P.form, P.token) && !P.busy_bt) {
        P.busy_bt = 1;
        bt_forget(path, bt_done);
    }
    free(path);
}

/* a device row's icons: connect (pair a new one) / disconnect, block / unblock, forget */
static void on_bt_action(SxWidget *w, int row, int act, void *data)
{
    (void) w; (void) data;
    if (row < 0 || row >= P.n_dev || act < 0 || act > 2)
        return;
    BtDev *d = &P.dev[row];
    snprintf(P.picked_path, sizeof P.picked_path, "%s", d->path);
    if (P.busy_bt) {
        sys_status(_("Bluetooth is still busy with the last one: a moment."));
        return;
    }
    switch (P.bt_act[row][act]) {
    case B_CONN:
        if (!P.ad.powered) {
            sys_status(_("Bluetooth is off."));
        } else if (d->blocked) {
            sys_status(_("It's blocked: unblock it first."));
        } else if (!d->paired) {
            P.busy_bt = 1;
            sys_status(_("Pairing … (the device may show a code)"));
            bt_pair(d->path, bt_paired);
        } else {
            P.busy_bt = 1;
            sys_status(d->connected ? _("Disconnecting …") : _("Connecting …"));
            (d->connected ? bt_disconnect : bt_connect)(d->path, bt_done);
        }
        break;
    case B_BLOCK:
        P.busy_bt = 1;
        bt_block(d->path, !d->blocked, bt_done);
        sys_status(d->blocked ? _("Unblocking …") : _("Blocking: it stays paired, but may not connect."));
        break;
    case B_FORGET: {
        const char *const B[] = { _("Cancel"), _("Forget") };
        char q[400];
        snprintf(q, sizeof q, _("Forget %.200s? To use it again it has to be paired anew."), d->name);
        sx_ask(sys_app(), form_window(P.form), _("Forget device"), q, B, 2, forget_answer, strdup(d->path));
        break;
    }
    }
    bt_fill();
}

static void on_bt_pick(SxWidget *w, void *data)
{
    (void) data;
    int i = sx_list_get(w);
    snprintf(P.picked_path, sizeof P.picked_path, "%s", i >= 0 && i < P.n_dev ? P.dev[i].path : "");
    P.forget_armed = 0;
    bt_fill();
}

/* the agent's questions: a window each */
typedef struct {
    SysDialog *d;
    int kind, answered;
    SxWidget *entry;
} Ask;

static void ask_gone(SysDialog *d, void *data)
{
    (void) d;
    Ask *a = data;
    if (!a->answered && a->kind != BT_SHOW_PIN && a->kind != BT_SHOW_PASSKEY)
        bt_answer(0, NULL);                 /* closed without an answer: no */
    free(a);
}

static void ask_yes(SxWidget *w, void *data)
{
    (void) w;
    Ask *a = sys_dialog_data(data);
    a->answered = 1;
    if (a->kind != BT_SHOW_PIN && a->kind != BT_SHOW_PASSKEY)
        bt_answer(1, a->entry ? sx_entry_get(a->entry) : NULL);
    sys_dialog_close(data);
}

static void ask_no(SxWidget *w, void *data)
{
    (void) w;
    Ask *a = sys_dialog_data(data);
    a->answered = 1;
    bt_answer(0, NULL);
    sys_dialog_close(data);
}

static void bt_ask(int kind, const char *device, const char *code)
{
    const char *name = device;
    for (int i = 0; i < P.n_dev; i++)
        if (!strcmp(P.dev[i].path, device))
            name = P.dev[i].name;
    char text[300];
    switch (kind) {
    case BT_ASK_CONFIRM:
        snprintf(text, sizeof text, _("Does %s show the code %s?"), name, code);
        break;
    case BT_ASK_PIN:
        snprintf(text, sizeof text, _("The PIN for %s (often 0000 or 1234, or what its manual says):"), name);
        break;
    case BT_ASK_PASSKEY:
        snprintf(text, sizeof text, _("The number %s shows:"), name);
        break;
    case BT_ASK_AUTHORIZE:
        snprintf(text, sizeof text, _("May %s connect?"), name);
        break;
    default:
        snprintf(text, sizeof text, _("Type %s on %s, then Enter there."), code, name);
        break;
    }
    Ask *a = calloc(1, sizeof *a);
    a->kind = kind;
    a->d = sys_dialog_new("Bluetooth", "", 345, 150, ask_gone, a);
    if (!a->d) {
        free(a);
        bt_answer(0, NULL);
        return;
    }
    SysForm *f = sys_dialog_form(a->d);
    SxWindow *win = form_window(f);
    form_text(f, text);
    if (kind == BT_ASK_PIN || kind == BT_ASK_PASSKEY) {
        a->entry = sx_entry_new(win, "", kind == BT_ASK_PIN ? _("PIN") : _("the number"));
        form_wide(f, a->entry);
    }
    if (kind == BT_SHOW_PIN || kind == BT_SHOW_PASSKEY) {
        sys_dialog_button(a->d, _("OK"), SX_BUTTON_ACCENT, ask_yes);
    } else {
        sys_dialog_button(a->d, _("No"), SX_BUTTON_NORMAL, ask_no);
        sys_dialog_button(a->d, kind == BT_ASK_AUTHORIZE ? _("Allow") : _("Yes"), SX_BUTTON_ACCENT, ask_yes);
    }
    sys_dialog_ready(a->d);
}

static void on_tab(SxWidget *w, void *data)
{
    (void) data;
    TAB = sx_tabs_get(w) + 1;
    form_show_tab(P.form, TAB);
    if (TAB == TAB_BT)
        bt_fill();
}

static void say(int ok, const char *done, const char *err)
{
    char msg[400];
    snprintf(msg, sizeof msg, "%.*s", (int) sizeof msg - 1, ok ? done : err);   /* shown */
    sys_status(msg);
}

/* ---- who runs the network: slynx-roothelper network, at once ---- */
#define NET_RC "/etc/rc.d/rc.slynx-net"
#define NET_UNIT "slynx-net.service"

static int by_boot(void)
{
    struct stat st;
    if (access("/run/systemd/system", F_OK) == 0)
        return access("/etc/systemd/system/multi-user.target.wants/" NET_UNIT, F_OK) == 0;
    return stat(NET_RC, &st) == 0 && (st.st_mode & 0111);
}

static void by_show(void)
{
    int on = netsx_on();
    form_show_group(P.form, G_BY, sx_in_path("slynx-net"));
    if (BY_BUSY) {                      /* (the page may be a new one meanwhile) */
        sx_dropdown_set(P.by, BY_TO);
        sx_widget_disable(P.by, 1);
        sx_widget_disable(P.by_boot, 1);
        return;
    }
    sx_dropdown_set(P.by, on);
    sx_check_set(P.by_boot, by_boot());
    sx_widget_disable(P.by, 0);
    sx_widget_disable(P.by_boot, !on && !by_boot());        /* first tried, then kept */
}

static void show(void)
{
    SysForm *f = P.form;
    int ok = net_read(&P.n);
    by_show();
    form_show_group(f, G_NONM, !ok);
    form_show_group(f, G_NM, ok);
    char line[400];
    for (int k = 0; k < NET_MAX_DEV; k++) {
        int on = ok && k < P.n.n_dev;
        form_show_group(f, G_DEV + k, on);
        if (!on)
            continue;
        NetDev *d = &P.n.dev[k];
        /* in columns: the device and its kind, its state, its address and connection */
        snprintf(line, sizeof line, "%s   %s", d->iface, d->type == 2 ? _("Wi-Fi") : _("Cable"));
        sx_label_set(P.dev_name[k], line);
        sx_label_set(P.dev_state[k], net_state_text(d->state));
        snprintf(line, sizeof line, "%s%s%s", d->address, *d->address && *d->connection ? "   " : "", d->connection);
        sx_label_set(P.dev_addr[k], line);
        /* a card slynx-net was told to leave alone has no saved connection to bring it back by */
        int back = netsx_mine(d->path) && d->state == 30 && d->type == 1;
        sx_button_set_text(P.dev_off[k], back ? _("Connect") : _("Disconnect"));
        sx_widget_show(P.dev_off[k], d->state == 100 || back);
    }
    sx_check_set(P.wifi, P.n.wifi_on);
    int has_wifi = *P.n.wifi_dev != 0;
    form_show_group(f, G_NOWIFI, ok && !has_wifi);
    form_show_group(f, G_HWOFF, ok && has_wifi && !P.n.wifi_hw);
    sx_widget_disable(P.wifi, !has_wifi);
    sx_widget_disable(P.scan, !has_wifi || !P.n.wifi_on);
    sx_widget_disable(P.hidden, !has_wifi || !P.n.wifi_on);
    for (int k = 0; k < NET_MAX_AP; k++) {
        int on = ok && P.n.wifi_on && k < P.n.n_ap;
        form_show_group(f, G_AP + k, on);
        if (!on)
            continue;
        NetAp *a = &P.n.ap[k];
        snprintf(line, sizeof line, "%s   %d %%   %s%s", a->ssid, a->strength, a->secured ? _("secured") : _("open"),
                 *a->known ? _("  ·  saved") : "");
        sx_label_set(P.ap_label[k], line);
        sx_button_set_text(P.ap_btn[k], a->active ? _("Disconnect") : _("Connect"));
    }
    form_show_group(f, G_PASS, ok && *P.pass_ssid);

    static const char *const STATE[] = { "", N_("connecting…"), N_("connected"), N_("disconnecting…"), "" };
    for (int k = 0; k < NET_MAX_CONN; k++) {
        int on = ok && k < P.n.n_conn;
        form_show_group(f, G_CONN + k, on);
        if (!on)
            continue;
        NetConn *c = &P.n.conn[k];
        int st = c->state >= 0 && c->state <= 4 ? c->state : 0;
        snprintf(line, sizeof line, "%s   %s%s%s", c->id, c->kind, *STATE[st] ? "   " : "", sx_tr(STATE[st]));
        sx_label_set(P.c_label[k], line);
        sx_button_set_text(P.c_up[k], st == 1 || st == 2 ? _("Disconnect") : _("Connect"));
        sx_widget_disable(P.c_set[k], netsx_mine(c->path) && !c->vpn);      /* slynx-net has none for a Wi-Fi yet */
        sx_button_set_text(P.c_forget[k], !strcmp(P.forget_uuid, c->uuid) ? _("Really forget?") : _("Forget"));
    }
    form_show_group(f, G_NOCONN, ok && P.n.n_conn == 0);
    form_show_group(f, G_KEYRING, ok && !(P.n.n_dev && netsx_mine(P.n.dev[0].path)));     /* slynx-net keeps them itself */
    sx_window_relayout(form_window(f));     /* the form keeps what's on the other tab hidden */
}

/* every few seconds: what NetworkManager has now (the timer ends with the page) */
static int bt_on_a_bar(void);

static void tick(SysForm *f)
{
    show();
    if (sys_form_is(P.form, P.token))   /* the bar's own Remove from the bar: the tick follows */
        sx_check_set(P.bt_bar, bt_on_a_bar());
    form_after(f, 4000, tick);
}

/* ---- Wi-Fi ---- */
static void connect_to(NetAp *a, const char *password)
{
    char err[300], done[200];
    snprintf(done, sizeof done, _("Connecting to %s …"), a->ssid);
    say(net_connect(&P.n, a, password, err, sizeof err), done, err);
}

static void on_ap(SxWidget *w, void *data)
{
    (void) w;
    int k = (int) (long) data;
    if (k >= P.n.n_ap)
        return;
    NetAp *a = &P.n.ap[k];
    char err[300];
    if (a->active) {
        for (int i = 0; i < P.n.n_dev; i++)
            if (!strcmp(P.n.dev[i].path, P.n.wifi_dev))
                say(net_disconnect(&P.n.dev[i], err, sizeof err), _("Disconnected."), err);
    } else if (a->secured && !*a->known) {   /* new and secured: its password first */
        snprintf(P.pass_ssid, sizeof P.pass_ssid, "%s", a->ssid);
        char l[120];
        snprintf(l, sizeof l, _("Password for %s"), a->ssid);
        sx_label_set(P.pass_label, l);
        sx_entry_set(P.pass, "");
        form_show_group(P.form, G_PASS, 1);
        sx_window_focus(form_window(P.form), P.pass);
        return;
    } else {
        connect_to(a, NULL);
    }
    show();
}

static void on_pass(SxWidget *w, void *data)
{
    (void) data;
    if (w == P.pass_go || w == P.pass) {
        for (int k = 0; k < P.n.n_ap; k++)
            if (!strcmp(P.n.ap[k].ssid, P.pass_ssid)) {
                connect_to(&P.n.ap[k], sx_entry_get(P.pass));
                break;
            }
    }
    sx_entry_set(P.pass, "");           /* the password doesn't stay here; NetworkManager keeps it */
    P.pass_ssid[0] = 0;
    show();
}

static void on_hidden(SxWidget *w, void *data)
{
    (void) data;
    if (w == P.hidden) {                /* the button: the fields */
        sx_entry_set(P.h_name, "");
        sx_entry_set(P.h_pass, "");
        form_show_group(P.form, G_HIDDEN, 1);
        sx_window_focus(form_window(P.form), P.h_name);
        return;
    }
    if (w == P.h_name) {                /* Enter in the name: on to the password */
        sx_window_focus(form_window(P.form), P.h_pass);
        return;
    }
    if (w == P.h_go || w == P.h_pass) {
        char err[300], done[200];
        snprintf(done, sizeof done, _("Connecting to %s …"), sx_entry_get(P.h_name));
        int ok = net_connect_hidden(&P.n, sx_entry_get(P.h_name), sx_entry_get(P.h_pass), err, sizeof err);
        say(ok, done, err);
        if (!ok)
            return;                     /* the fields stay, to correct */
    }
    sx_entry_set(P.h_pass, "");         /* not kept here: NetworkManager keeps it */
    form_show_group(P.form, G_HIDDEN, 0);
    show();
}

static void on_dev(SxWidget *w, void *data)
{
    (void) w;
    int k = (int) (long) data;
    char err[300];
    if (k < P.n.n_dev && P.n.dev[k].state == 100)
        say(net_disconnect(&P.n.dev[k], err, sizeof err), _("Disconnected."), err);
    else if (k < P.n.n_dev && netsx_mine(P.n.dev[k].path))
        say(netsx_card_up(&P.n.dev[k], err, sizeof err), _("Connecting …"), err);
    show();
}

static void notes_read(int button, void *data)
{
    (void) button, (void) data;
}

static void by_done(SxApp *a, int code, const char *out, void *data)
{
    (void) data;
    BY_BUSY = 0;
    if (!sys_form_is(P.form, P.token))
        return;
    char msg[500];
    sys_root_said(code, out, _("Done"), _("Not changed"), msg, sizeof msg);
    sys_status(msg);
    show();
    /* what wasn't taken over, one line each; its last two lines are the sum and who runs the network now */
    char text[1500];
    snprintf(text, sizeof text, "%s", out);
    for (int i = 0; i < 2 && !code; i++) {
        char *e = text + strlen(text);
        while (e > text && e[-1] == '\n')
            *--e = 0;
        e = strrchr(text, '\n');
        *(e ? e : text) = 0;
    }
    if (!code && *text) {
        const char *const OK[] = { _("OK") };
        sx_ask(a, form_window(P.form), _("Taken over from NetworkManager"), text, OK, 1, notes_read, NULL);
    }
}

static void by_change(const char *what)
{
    const char *args[] = { "network", what, NULL };
    if (BY_BUSY)
        return;
    if (sys_root(args, NULL, by_done, NULL) > 0) {
        BY_BUSY = 1;
        BY_TO = *what == 'b' ? netsx_on() : *what == 's';
        sx_widget_disable(P.by, 1);
        sx_widget_disable(P.by_boot, 1);
        sys_status(*what == 'b' ? _("Root password needed …") : _("Root password needed … then up to a minute without network"));
    } else
        show();
}

static void on_by(SxWidget *w, void *data)
{
    (void) data;
    by_change(sx_dropdown_get(w) ? "slynx-net" : "networkmanager");
}

static void on_by_boot(SxWidget *w, void *data)
{
    (void) data;
    by_change(sx_check_get(w) ? "boot-on" : "boot-off");
}

static void on_wifi(SxWidget *w, void *data)
{
    (void) data;
    char err[300];
    int on = sx_check_get(w);
    say(net_wifi_enable(on, err, sizeof err), on ? _("Wi-Fi is on.") : _("Wi-Fi is off."), err);
    show();
}

static void on_scan(SxWidget *w, void *data)
{
    (void) w; (void) data;
    char err[300];
    say(net_scan(&P.n, err, sizeof err), _("Looking for networks … they show up in a few seconds."), err);
}

/* ---- the saved connections ---- */
static void on_conn(SxWidget *w, void *data)
{
    int k = (int) (long) data;
    if (k >= P.n.n_conn)
        return;
    NetConn *c = &P.n.conn[k];
    char err[300], done[200];
    if (w != P.c_forget[k])
        P.forget_uuid[0] = 0;           /* anything else: Forget starts over */
    if (w == P.c_up[k]) {
        if (c->state == 1 || c->state == 2) {
            snprintf(done, sizeof done, _("%s disconnected."), c->id);
            say(net_conn_down(c, err, sizeof err), done, err);
        } else {
            /* a password it needs comes from slynx-keyring (it may ask in a window) */
            snprintf(done, sizeof done, _("Connecting %s …"), c->id);
            say(net_conn_up(c, err, sizeof err), done, err);
        }
    } else if (w == P.c_set[k]) {
        conn_dialog_open(c);
    } else if (w == P.c_forget[k]) {
        if (strcmp(P.forget_uuid, c->uuid)) {   /* first press: ask */
            snprintf(P.forget_uuid, sizeof P.forget_uuid, "%s", c->uuid);
            sys_status(_("Press \"Really forget?\" to delete it, with its saved password."));
        } else {
            snprintf(done, sizeof done, _("%s forgotten."), c->id);
            say(net_conn_forget(c, err, sizeof err), done, err);
            P.forget_uuid[0] = 0;
        }
    }
    show();
}

static void on_import(SxWidget *w, void *data)
{
    (void) w; (void) data;
    const char *file = sx_entry_get(P.ovpn);
    if (!*file)
        return;
    char msg[600];
    int ok = net_import_ovpn(file, msg, sizeof msg);
    say(ok, msg, msg);
    if (ok)
        sx_entry_set(P.ovpn, "");
    show();
}

/* ---- the page ---- */
static void build(SysForm *f)
{
    SxWindow *win = form_window(f);
    memset(&P, 0, sizeof P);
    P.form = f;
    P.token = form_token(f);
    P.picked_bt = -1;
    static const char *const TAB_NAMES[] = { N_("Connections"), N_("Bluetooth") };
    TAB = sys_page_tab_index(TAB_NAMES, 2, TAB - 1) + 1;     /* a link to one of them (the docs) */
    if (!strcasecmp(sys_page_tab(), "Bluetooth/Search")) {  /* slynxbar's Search for devices …: searching at once */
        TAB = TAB_BT;
        P.search_now = 1;
    }
    P.tabs = sx_tabs_new(win, TAB_NAMES, 2, TAB - 1);
    sx_widget_on_change(P.tabs, on_tab, NULL);
    form_header(f, P.tabs);
    form_tab(f, TAB_CONN);

    form_group(f, G_NONM);
    form_text(f, N_("NetworkManager not running (/etc/rc.d/rc.networkmanager)"));

    form_group(f, G_NM);
    form_heading(f, N_("Wi-Fi"));
    P.wifi = sx_check_new(win, _("Wi-Fi on"), 1);
    sx_widget_on_change(P.wifi, on_wifi, NULL);
    P.scan = sx_button_new(win, _("Look for networks"), SX_BUTTON_NORMAL);
    sx_widget_on_change(P.scan, on_scan, NULL);
    P.hidden = sx_button_new(win, _("Hidden network…"), SX_BUTTON_NORMAL);
    sx_widget_on_change(P.hidden, on_hidden, NULL);
    SxWidget *top[] = { P.wifi, P.scan, P.hidden };
    form_line(f, NULL, top, 3);
    form_group(f, G_HWOFF);
    form_text(f, N_("Wi-Fi is switched off by the hardware (a switch, or the airplane key)."));
    form_group(f, G_NOWIFI);
    form_text(f, N_("No Wi-Fi here."));

    form_group(f, G_HIDDEN);
    form_text(f, N_("Exact name. No password: open"));
    P.h_name = sx_entry_new(win, "", _("the network's name"));
    sx_entry_chars(P.h_name, 28);
    form_row(f, N_("Name"), P.h_name);
    P.h_pass = sx_entry_new(win, "", _("its password (Enter connects)"));
    sx_entry_chars(P.h_pass, 28);
    sx_entry_secret(P.h_pass, 1);
    form_row(f, N_("Password"), P.h_pass);
    P.h_go = sx_button_new(win, _("Connect"), SX_BUTTON_ACCENT);
    P.h_cancel = sx_button_new(win, _("Cancel"), SX_BUTTON_NORMAL);
    SxWidget *hl[] = { P.h_go, P.h_cancel };
    form_line(f, NULL, hl, 2);
    SxWidget *hw[] = { P.h_name, P.h_pass, P.h_go, P.h_cancel };
    for (int i = 0; i < 4; i++)
        sx_widget_on_change(hw[i], on_hidden, NULL);

    form_group(f, G_PASS);
    P.pass_label = sx_label_new(win, "", SX_LABEL_NORMAL);
    form_wide(f, P.pass_label);
    P.pass = sx_entry_new(win, "", _("the network's password (Enter connects)"));
    sx_entry_chars(P.pass, 28);
    sx_entry_secret(P.pass, 1);
    P.pass_go = sx_button_new(win, _("Connect"), SX_BUTTON_ACCENT);
    P.pass_cancel = sx_button_new(win, _("Cancel"), SX_BUTTON_NORMAL);
    SxWidget *pl[] = { P.pass, P.pass_go, P.pass_cancel };
    form_line(f, NULL, pl, 3);
    sx_widget_on_change(P.pass, on_pass, NULL);
    sx_widget_on_change(P.pass_go, on_pass, NULL);
    sx_widget_on_change(P.pass_cancel, on_pass, NULL);

    for (int k = 0; k < NET_MAX_AP; k++) {
        form_group(f, G_AP + k);
        P.ap_label[k] = sx_label_new(win, "", SX_LABEL_NORMAL);
        P.ap_btn[k] = sx_button_new(win, _("Connect"), SX_BUTTON_NORMAL);
        sx_widget_on_change(P.ap_btn[k], on_ap, (void *) (long) k);
        form_item(f, P.ap_label[k], &P.ap_btn[k], 1);
    }

    form_group(f, G_NM);
    form_heading(f, N_("Saved connections"));      /* one column, the whole width: Wi-Fi,
                                                * saved connections, devices */
    for (int k = 0; k < NET_MAX_CONN; k++) {
        form_group(f, G_CONN + k);
        P.c_label[k] = sx_label_new(win, "", SX_LABEL_NORMAL);
        P.c_up[k] = sx_button_new(win, _("Disconnect"), SX_BUTTON_NORMAL);
        P.c_set[k] = sx_button_new(win, _("Settings"), SX_BUTTON_NORMAL);
        P.c_forget[k] = sx_button_new(win, _("Really forget?"), SX_BUTTON_NORMAL);  /* its widest text */
        SxWidget *l[] = { P.c_up[k], P.c_set[k], P.c_forget[k] };
        for (int i = 0; i < 3; i++)
            sx_widget_on_change(l[i], on_conn, (void *) (long) k);
        form_item(f, P.c_label[k], l, 3);
    }
    form_group(f, G_NOCONN);
    form_text(f, N_("No saved connections yet."));

    form_group(f, G_NM);
    form_gap(f);
    P.ovpn = sx_entry_new(win, "", _("an .ovpn file, e.g. ~/Downloads/work.ovpn (Enter imports)"));
    sx_entry_chars(P.ovpn, 40);
    sx_entry_paths(P.ovpn, 0);
    P.ovpn_go = sx_button_new(win, _("Import OpenVPN"), SX_BUTTON_NORMAL);
    sx_widget_on_change(P.ovpn, on_import, NULL);
    sx_widget_on_change(P.ovpn_go, on_import, NULL);
    SxWidget *imp[] = { P.ovpn, P.ovpn_go };
    form_line(f, NULL, imp, 2);
    form_group(f, G_KEYRING);
    form_text(f, N_("VPN passwords: slynx-keyring"));
    form_group(f, G_NM);
    form_heading(f, N_("Devices"));
    for (int k = 0; k < NET_MAX_DEV; k++) {
        form_group(f, G_DEV + k);
        P.dev_name[k] = sx_label_new(win, "", SX_LABEL_NORMAL);
        P.dev_state[k] = sx_label_new(win, "", SX_LABEL_DIM);
        P.dev_addr[k] = sx_label_new(win, "", SX_LABEL_NORMAL);
        P.dev_off[k] = sx_button_new(win, _("Disconnect"), SX_BUTTON_NORMAL);
        sx_widget_on_change(P.dev_off[k], on_dev, (void *) (long) k);
        SxWidget *cols[] = { P.dev_state[k], P.dev_addr[k], P.dev_off[k] };
        form_item(f, P.dev_name[k], cols, 3);
    }
    form_group(f, G_BY);
    static const char *const BY[] = { "NetworkManager", "slynx-net" };
    form_heading(f, N_("Network service"));
    P.by = sx_dropdown_new(win, BY, 2, 0);
    sx_widget_on_change(P.by, on_by, NULL);
    P.by_boot = sx_check_new(win, _("Also at boot"), 0);
    sx_widget_on_change(P.by_boot, on_by_boot, NULL);
    SxWidget *bl[] = { P.by, P.by_boot };
    form_line(f, N_("Run by"), bl, 2);
    form_text(f, N_("slynx-net: until the restart, unless also at boot. No network after a minute: back to NetworkManager"));
    form_group(f, G_NM);
    form_gap(f);
    form_group(f, 0);

    form_column(f, 0);
    /* ---- Bluetooth ---- */
    form_tab(f, TAB_BT);
    form_group(f, G_BT_NONE);
    form_text(f, N_("No Bluetooth here, or bluetoothd isn't running."));
    form_group(f, G_BT);
    P.bt_on = sx_check_new(win, _("Bluetooth on"), 0);
    P.bt_scan = sx_button_new(win, _("Search"), SX_BUTTON_NORMAL);
    P.bt_vis = sx_check_new(win, _("Visible to others (3 minutes)"), 0);
    P.bt_state = sx_label_new(win, "", SX_LABEL_DIM);
    sx_widget_on_change(P.bt_on, on_bt, NULL);
    sx_widget_on_change(P.bt_scan, on_bt, NULL);
    sx_widget_on_change(P.bt_vis, on_bt, NULL);
    SxWidget *bt_top[] = { P.bt_on, P.bt_vis, P.bt_scan, P.bt_state };
    form_line(f, NULL, bt_top, 4);
    P.bt_list = sx_list_new(win, NULL, 0, -1);
    sx_widget_on_change(P.bt_list, on_bt_pick, NULL);
    sx_list_on_action(P.bt_list, on_bt_action, NULL);
    form_fill(f, P.bt_list, 150, 15);
    P.bt_bar = sx_check_new(win, _("Show on the bar"), 0);
    sx_widget_on_change(P.bt_bar, on_bt, NULL);
    form_wide(f, P.bt_bar);
    P.bt_login = sx_check_new(win, _("Off at login"), 0);
    sx_widget_tip(P.bt_login, _("A Bluetooth mouse or keyboard goes off too."));
    sx_widget_on_change(P.bt_login, on_bt, NULL);
    form_wide(f, P.bt_login);
    form_slynx_only(f);
    form_column(f, 1);                  /* the right column, as in Appearance */
    form_group(f, 0);
    form_column(f, 0);
    form_tab(f, 0);
}

static void load(SysForm *f)
{
    form_show_group(f, G_HIDDEN, 0);    /* until "Hidden network…" is pressed */
    form_show_tab(f, TAB);
    bt_on_ask(bt_ask);
    bt_init(sys_app(), bt_changed, 1);
    bt_fill();
    sx_check_set(P.bt_bar, bt_on_a_bar());
    sx_check_set(P.bt_login, sx_setting_bool("bluetooth", "off-at-login", 0));
    if (P.search_now) {
        P.search_now = 0;
        if (P.ad.present && !P.ad.powered)
            sys_status(_("Bluetooth is off: switch it on, then Search."));
        else if (P.ad.present && !P.ad.discovering) {
            bt_scan(1, bt_done);
            form_after(f, 20000, bt_stop_scan);
        }
    }
    show();
    form_after(f, 4000, tick);
}

const SysPage page_network = {
    .area = N_("System"), .name = N_("Network"), .id = "system/network",
    .words = "network wifi wi-fi wlan wireless ethernet cable internet connection networkmanager ip address "
             "vpn openvpn wireguard hidden ssid dns gateway dhcp static fixed forget bluetooth bt pair "
             "headphones headset speaker keyboard mouse",
    .about = "Your devices, Wi-Fi, and every saved connection with its settings. NetworkManager does the work.",

    .build = build, .load = load,
    .own_tabs = 1,
};
