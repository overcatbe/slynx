/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* Server → WireGuard: your tunnels. Their configs are in /etc/wireguard (root's alone): "Find
 * tunnels" asks slynx-roothelper for their names once and keeps them in ~/.config/slynx/wireguard.
 * Whether one is up needs no root (the kernel's /sys/class/net). Up / Down (wg-quick) and Details
 * (wg show: when it last heard the other side, how much went through) go through pkexec.
 *
 * None known: "such empty", what the page is for, Find tunnels and Create new. Create new makes the
 * key pair here (wg genkey, no root), slynx-roothelper writes /etc/wireguard/NAME.conf (checked, never
 * over one), and the new public key is shown to give the other side. */
#include "../sys.h"
#include <dirent.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

#define MAXT 32
enum { G_PICKED = 1, G_NONE, G_LIST };

static struct {
    SysForm *form;
    unsigned token;             /* form_token: still this page? (sys_form_is) */
    char name[MAXT][16];
    int up[MAXT], n, picked;
    char text[MAXT][120];
    const char *rows[MAXT];
    SxWidget *head, *find, *list, *title, *toggle, *details, *out, *find2, *create, *create2;
} P;

static struct {
    pid_t pid;
    char what[8];
    char name[64];                  /* the tunnel it is about (the details window's title) */
} J;

static void conf_path(char *p, size_t n)
{
    sx_config_path("slynx/wireguard", p, n);
}

static void read_names(void)
{
    P.n = 0;
    char p[600];
    conf_path(p, sizeof p);
    FILE *f = fopen(p, "r");
    if (!f)
        return;
    char l[64];
    while (P.n < MAXT && fgets(l, sizeof l, f)) {
        l[strcspn(l, " \t\r\n#")] = 0;
        if (*l)
            snprintf(P.name[P.n++], sizeof P.name[0], "%.15s", l);
    }
    fclose(f);
}

static void save_names(const char *list)
{
    char p[600];
    conf_path(p, sizeof p);
    char dir[600];
    snprintf(dir, sizeof dir, "%s", p);
    *strrchr(dir, '/') = 0;
    mkdir(dir, 0755);
    FILE *f = fopen(p, "w");
    if (!f)
        return;
    fprintf(f, "# your WireGuard tunnels (names of /etc/wireguard/*.conf), found by slynxsys → server → wireguard\n%s",
            list);
    fclose(f);
}

static int is_up(const char *name)
{
    char p[128];
    snprintf(p, sizeof p, "/sys/class/net/%s", name);
    return access(p, F_OK) == 0;
}

static void fill(void)
{
    int up = 0;
    for (int i = 0; i < P.n; i++) {
        P.up[i] = is_up(P.name[i]);
        up += P.up[i];
        /* TRANSLATORS: a tunnel is up (running) or down */
        snprintf(P.text[i], sizeof P.text[0], "%s\t%s", P.name[i], P.up[i] ? _("up") : _("down"));
        P.rows[i] = P.text[i];
    }
    sx_list_set_items(P.list, P.rows, P.n, P.picked < P.n ? P.picked : -1);
    for (int i = 0; i < P.n; i++) {     /* each tunnel's icons: up / down, details */
        const char *icons[2] = { P.up[i] ? "media-playback-stop" : "media-playback-start", "dialog-information" };
        /* TRANSLATORS: take the tunnel down / bring it up */
        const char *tips[2] = { P.up[i] ? N_("Down") : N_("Up"), N_("Details (wg show)") };
        sx_list_row_actions(P.list, i, icons, tips, 2);
    }
    form_show_group(P.form, G_NONE, P.n == 0);
    form_show_group(P.form, G_LIST, P.n > 0);
    char h[120];
    if (P.n)
        snprintf(h, sizeof h, ngettext("%d tunnel   ·   %d up", "%d tunnels   ·   %d up", (unsigned long) P.n), P.n, up);
    else
        snprintf(h, sizeof h, "%s", _("No tunnels known yet"));
    sx_label_set(P.head, h);
    sx_widget_disable(P.find, J.pid != 0);
    sx_widget_disable(P.find2, J.pid != 0);
    sx_window_relayout(form_window(P.form));
}

/* ---- slynx-roothelper wireguard …, in the background ---- */
static void job_done(SxApp *app, int code, const char *out, void *data)
{
    (void) app; (void) data;
    J.pid = 0;
    int here = sys_form_is(P.form, P.token);
    if (code == 126 || code == 127) {
        sys_status(_("Not done: no permission (the password window was closed)."));
    } else if (!strcmp(J.what, "list")) {
        save_names(out);
        sys_status(*out ? _("Found.") : _("No tunnels in /etc/wireguard."));
        if (here)
            read_names();
    } else if (!strcmp(J.what, "show")) {
        if (here && !code)
            sys_info_window(J.name, out);     /* by the row it came from */
        sys_status(code ? _("wg couldn't show it.") : "");
    } else {
        char m[400];
        sys_root_said(code, out, _("Done"), _("Not done"), m, sizeof m);
        sys_status(m);
    }
    if (here)
        fill();
}

static void run(const char *what, const char *name)
{
    if (J.pid)
        return;
    const char *args[] = { "wireguard", what, name, NULL };
    J.pid = sys_root(args, NULL, job_done, NULL);
    if (J.pid < 0) {
        J.pid = 0;
        return;
    }
    snprintf(J.what, sizeof J.what, "%s", what);
    snprintf(J.name, sizeof J.name, "%s", name ? name : "");
    sys_status(_("Asking … (the administrator's password may be asked)"));
    fill();
}

/* ---- Create new: a tunnel ---- */
typedef struct {
    SysDialog *d;
    SxWidget *name, *addr, *port, *peer, *endpoint, *allowed, *keepalive, *pub, *copy;
    char pubkey[64];
    pid_t pid;
} New;

static void new_gone(SysDialog *d, void *data)
{
    (void) d;
    New *n = data;
    if (n->pid) {
        n->d = NULL;                    /* still writing: freed when it's done (new_done) */
        return;
    }
    free(n);
}

static void new_close(SxWidget *w, void *data)
{
    (void) w;
    sys_dialog_close(data);
}

/* wg genkey / wg pubkey: what a key comes out as (44 characters), "" when it didn't */
static void wg_key(const char *in, char *out, size_t n)
{
    char *argv[] = { "wg", in ? "pubkey" : "genkey", NULL }, *said = NULL;
    *out = 0;
    if (sx_run(argv, in, NULL, 0, &said) == 0)
        snprintf(out, n, "%.*s", (int) strcspn(said, "\n"), said);
    sx_run_free(said);
}

static int key_ok(const char *k)
{
    if (strlen(k) != 44 || k[43] != '=')
        return 0;
    for (const char *c = k; *c; c++)
        if (!((*c >= 'a' && *c <= 'z') || (*c >= 'A' && *c <= 'Z') || (*c >= '0' && *c <= '9') || strchr("+/=", *c)))
            return 0;
    return 1;
}

static int chars_ok(const char *s, const char *extra)
{
    for (; *s; s++)
        if (!((*s >= 'a' && *s <= 'z') || (*s >= 'A' && *s <= 'Z') || (*s >= '0' && *s <= '9') || strchr(extra, *s)))
            return 0;
    return 1;
}

static void new_done(SxApp *app, int code, const char *out, void *data)
{
    (void) app; (void) out;
    New *n = data;
    n->pid = 0;
    if (!n->d) {                        /* the window was closed meanwhile */
        free(n);
        return;
    }
    if (code == 0) {
        char t[200];
        snprintf(t, sizeof t, _("Made. Your public key, for the other side: %s"), n->pubkey);
        sx_para_set(n->pub, t);
        sx_widget_show(n->copy, 1);
        sys_dialog_status(n->d, _("The tunnel is there; Up starts it."));
        /* the page knows it now */
        char p[600];
        conf_path(p, sizeof p);
        FILE *f = fopen(p, "a");
        if (f) {
            fprintf(f, "%s\n", sx_entry_get(n->name));
            fclose(f);
        }
        if (sys_form_is(P.form, P.token)) {
            read_names();
            fill();
        }
    } else {
        sys_dialog_status(n->d, code == 126 || code == 127 ? _("Not made: no permission (the password window was closed).")
                                                           : _("Not made: a tunnel of that name is there already, or wg refused."));
    }
}

static void new_make(SxWidget *w, void *data)
{
    (void) w;
    New *n = sys_dialog_data(data);
    if (n->pid)
        return;
    const char *name = sx_entry_get(n->name), *addr = sx_entry_get(n->addr), *port = sx_entry_get(n->port),
               *peer = sx_entry_get(n->peer), *end = sx_entry_get(n->endpoint), *allowed = sx_entry_get(n->allowed);
    if (!*name || strlen(name) > 15 || !chars_ok(name, "_=+.-")) {
        sys_dialog_status(n->d, _("A name: up to 15 letters, digits, _ = + . - (like wg0 or home)."));
        return;
    }
    if (!*addr || !strchr(addr, '/') || !chars_ok(addr, ".:/")) {
        sys_dialog_status(n->d, _("Your address in the tunnel, with its size: like 10.0.0.2/24."));
        return;
    }
    if (*port && (!chars_ok(port, "") || atoi(port) < 1 || atoi(port) > 65535)) {
        sys_dialog_status(n->d, _("The port to listen on: a number, or empty."));
        return;
    }
    if (*peer && !key_ok(peer)) {
        sys_dialog_status(n->d, _("The other side's public key: 44 characters, ending in =."));
        return;
    }
    if (*end && !chars_ok(end, ".:-[]")) {
        sys_dialog_status(n->d, _("The other side's address: host:port, like vpn.example.org:51820."));
        return;
    }
    if (*allowed && !chars_ok(allowed, ".:/, ")) {
        sys_dialog_status(n->d, _("Allowed IPs: networks like 10.0.0.0/24, separated by commas."));
        return;
    }
    char priv[64];
    wg_key(NULL, priv, sizeof priv);
    wg_key(priv, n->pubkey, sizeof n->pubkey);
    if (!key_ok(priv) || !key_ok(n->pubkey)) {
        sys_dialog_status(n->d, _("wg couldn't make a key (is wireguard-tools there?)."));
        return;
    }
    static char conf[2048];
    size_t k = (size_t) snprintf(conf, sizeof conf, "[Interface]\nPrivateKey = %s\nAddress = %s\n", priv, addr);
    if (*port)
        k += (size_t) snprintf(conf + k, sizeof conf - k, "ListenPort = %s\n", port);
    if (*peer) {
        k += (size_t) snprintf(conf + k, sizeof conf - k, "[Peer]\nPublicKey = %s\n", peer);
        if (*end)
            k += (size_t) snprintf(conf + k, sizeof conf - k, "Endpoint = %s\n", end);
        k += (size_t) snprintf(conf + k, sizeof conf - k, "AllowedIPs = %s\n", *allowed ? allowed : addr);
        if (sx_check_get(n->keepalive))
            snprintf(conf + k, sizeof conf - k, "PersistentKeepalive = 25\n");
    }
    explicit_bzero(priv, sizeof priv);
    const char *args[] = { "wireguard", "create", name, NULL };
    n->pid = sys_root(args, conf, new_done, n);
    explicit_bzero(conf, sizeof conf);
    if (n->pid < 0) {
        n->pid = 0;
        return;
    }
    sys_dialog_status(n->d, _("Making it … (the administrator's password may be asked)"));
}

static void new_copy(SxWidget *w, void *data)
{
    (void) w;
    New *n = sys_dialog_data(data);
    sx_clip_set(sys_app(), n->pubkey, 0);
    sys_dialog_status(n->d, _("Your public key is on the clipboard."));
}

static void open_new(void)
{
    New *n = calloc(1, sizeof *n);
    n->d = sys_dialog_new(_("New tunnel"), "", 640, 520, new_gone, n);
    if (!n->d) {
        free(n);
        return;
    }
    SysForm *f = sys_dialog_form(n->d);
    SxWindow *win = form_window(f);
    n->name = sx_entry_new(win, "", _("wg0, home, office …"));
    n->addr = sx_entry_new(win, "", _("your address in the tunnel: 10.0.0.2/24"));
    n->port = sx_entry_new(win, "", _("empty, or 51820 if the others connect to you"));
    n->peer = sx_entry_new(win, "", _("the other side's public key (44 characters)"));
    n->endpoint = sx_entry_new(win, "", _("the other side's address: vpn.example.org:51820"));
    n->allowed = sx_entry_new(win, "", _("what goes through it: 10.0.0.0/24 (empty: your address)"));
    SxWidget *e[] = { n->name, n->addr, n->port, n->peer, n->endpoint, n->allowed };
    for (int i = 0; i < 6; i++)
        sx_entry_chars(e[i], 44);
    n->keepalive = sx_check_new(win, _("Keep it alive (for this side behind a router)"), 1);
    form_row(f, N_("Name"), n->name);
    form_row(f, N_("Address"), n->addr);
    form_row(f, N_("Listen port"), n->port);
    form_heading(f, N_("The other side"));
    form_row(f, N_("Public key"), n->peer);
    form_row(f, N_("Address"), n->endpoint);
    form_row(f, N_("Allowed IPs"), n->allowed);
    form_row(f, NULL, n->keepalive);
    n->pub = sx_para_new(win, "", SX_LABEL_NORMAL);
    form_wide(f, n->pub);
    sys_dialog_button(n->d, _("Close"), SX_BUTTON_NORMAL, new_close);
    sys_dialog_button(n->d, _("Make it"), SX_BUTTON_ACCENT, new_make);
    n->copy = sys_dialog_button(n->d, _("Copy public key"), SX_BUTTON_NORMAL, new_copy);
    sx_widget_show(n->copy, 0);
    sys_dialog_ready(n->d);
}

static void on_button(SxWidget *w, void *d)
{
    (void) d;
    if (w == P.create || w == P.create2) {
        open_new();
        return;
    }
    if (w == P.find || w == P.find2) {
        run("list", NULL);
        return;
    }
}

static void on_action(SxWidget *w, int row, int act, void *d)
{
    (void) w; (void) d;
    if (row < 0 || row >= P.n)
        return;
    P.picked = row;
    if (J.pid)
        sys_status(_("Still busy with the last one: a moment."));
    else if (act == 0)
        run(P.up[row] ? "down" : "up", P.name[row]);
    else if (!P.up[row])
        sys_status(_("It's down: wg only shows a tunnel that is up."));
    else
        run("show", P.name[row]);
}

static void on_pick(SxWidget *w, void *d)
{
    (void) d;
    P.picked = sx_list_get(w);
    fill();
}

static void load(SysForm *f)
{
    (void) f;
    read_names();
    fill();
}

static void build(SysForm *f)
{
    SxWindow *win = form_window(f);
    memset(&P, 0, sizeof P);
    P.form = f;
    P.token = form_token(f);
    P.picked = -1;
    form_full_width(f);
    form_group(f, G_NONE);
    form_heading(f, N_("such empty"));
    form_text(f, N_("Tunnels to your other machines, with WireGuard. Their settings are in /etc/wireguard, which "
                 "only root may read: Find tunnels looks there once (the password is asked) and remembers "
                 "their names. Create new makes a tunnel, keys and all."));
    P.find2 = sx_button_new(win, _("Find tunnels"), SX_BUTTON_NORMAL);
    P.create = sx_button_new(win, _("Create new"), SX_BUTTON_ACCENT);
    sx_widget_on_change(P.find2, on_button, NULL);
    sx_widget_on_change(P.create, on_button, NULL);
    SxWidget *eb[] = { P.create, P.find2 };
    form_line(f, NULL, eb, 2);
    form_group(f, G_LIST);
    P.head = sx_label_new(win, "", SX_LABEL_HEADING);
    P.find = sx_button_new(win, _("Find tunnels"), SX_BUTTON_NORMAL);
    sx_widget_on_change(P.find, on_button, NULL);
    P.create2 = sx_button_new(win, _("Create new"), SX_BUTTON_NORMAL);     /* always there, not only when empty */
    sx_widget_on_change(P.create2, on_button, NULL);
    SxWidget *top[] = { P.create2, P.find };
    form_item(f, P.head, top, 2);
    P.list = sx_list_new(win, NULL, 0, -1);
    sx_widget_on_change(P.list, on_pick, NULL);
    sx_list_on_action(P.list, on_action, NULL);
    form_fill(f, P.list, 160, 0);
    form_group(f, 0);
}

const SysPage page_wireguard = {
    .area = N_("Server"), .name = N_("WireGuard"), .id = "server/wireguard",
    .words = "wireguard vpn tunnel wg wg-quick",
    .about = "Tunnels to your other machines.",

    .build = build, .load = load,
    .wide = 1,                          /* the whole width: the heading and its two buttons fit */
};
