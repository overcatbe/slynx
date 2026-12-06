/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* Security → Firewall: what may come in from the network (../fw.c). On: nothing comes in except
 * answers to what this machine started, what the network itself needs, and the ports allowed here.
 * Every program that listens (../ports.c) has a row: blocked, your network, or everyone; other ports
 * can be added. Apply hands it to slynx-roothelper (pkexec): kept in /etc/slynx/firewall.conf, loaded
 * as nftables table "slynx_fw". One switch: on is on now and at every boot (Slackware's rc.firewall,
 * systemd's slynx-firewall.service), off is off in both; off until switched on. */
#include "../sys.h"
#include "../fw.h"
#include "../ports.h"
#include <fcntl.h>
#include <dirent.h>
#include <stdio.h>
#include <strings.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#define ROWS 32
enum { G_ROW = 1 };                 /* G_ROW + i: row i */

static const char *const WHO[] = { N_("Blocked"), N_("Your network"), N_("Everyone") };

static struct {
    SysForm *form;
    unsigned token;             /* form_token: still this page? (sys_form_is) */
    Fw fw;
    struct {
        int tcp, port;
        char program[64], used[160];
    } row[ROWS];
    int n_rows, boot_was;
    SxWidget *state, *also, *on, *ping, *other;
    SxWidget *port_l[ROWS], *proto_l[ROWS], *prog_l[ROWS], *used_l[ROWS], *who[ROWS];
} P;

static struct {
    pid_t pid;
    int boot;                   /* after apply: at boot on (1) or off (0), as the switch; -1 leave it */
} J = { .boot = -1 };

static int boot_on(void)
{
    struct stat st;
    /* systemd with our unit: enabled = its link in multi-user.target.wants */
    if (access("/run/systemd/system", F_OK) == 0 && access("/etc/systemd/system/slynx-firewall.service", F_OK) == 0)
        return lstat("/etc/systemd/system/multi-user.target.wants/slynx-firewall.service", &st) == 0;
    FILE *f = fopen("/etc/rc.d/rc.firewall", "r");
    int ours = 0;
    if (f) {
        char l[200];
        while (fgets(l, sizeof l, f))
            ours |= !strncmp(l, "# slynx firewall", 16);
        fclose(f);
    }
    return ours && stat("/etc/rc.d/rc.firewall", &st) == 0 && (st.st_mode & 0100);
}

/* another firewall that runs too (Fedora's firewalld, Ubuntu's ufw): then what comes in must be
 * allowed in both, and the page says so. Seen without root: firewalld's process, ufw's ENABLED=yes */
static int firewalld_runs(void)
{
    DIR *d = opendir("/proc");
    struct dirent *e;
    int runs = 0;
    while (d && !runs && (e = readdir(d))) {
        if (e->d_name[0] < '1' || e->d_name[0] > '9')
            continue;
        char p[300], comm[32] = "";
        snprintf(p, sizeof p, "/proc/%s/comm", e->d_name);
        FILE *f = fopen(p, "r");
        if (f) {
            if (fgets(comm, sizeof comm, f))
                comm[strcspn(comm, "\n")] = 0;
            fclose(f);
        }
        runs = !strcmp(comm, "firewalld");
    }
    if (d)
        closedir(d);
    return runs;
}

static int ufw_on(void)
{
    FILE *f = fopen("/etc/ufw/ufw.conf", "r");
    char l[200];
    int on = 0;
    while (f && fgets(l, sizeof l, f)) {
        char *s = l + strspn(l, " \t");
        if (!strncmp(s, "ENABLED", 7)) {
            s += 7 + strspn(s + 7, " \t");
            if (*s == '=') {
                s++;
                s += strspn(s, " \t\"'");
                on = !strncasecmp(s, "yes", 3);
            }
        }
    }
    if (f)
        fclose(f);
    return on;
}

static void show_also(void)
{
    const char *t = firewalld_runs()
        ? _("firewalld runs as well, a second firewall: what comes in must be allowed there too "
            "(firewall-config, or firewall-cmd).")
        : ufw_on() ? _("ufw is switched on as well, a second firewall: what comes in must be allowed there too "
                       "(ufw allow …).")
                   : "";
    sx_para_set(P.also, t);
}

static void show_state(void)
{
    FILE *f = fopen(FW_STATE, "r");
    char w[16] = "", s[200];
    long t = 0;
    if (f) {
        if (fscanf(f, "%15s %ld", w, &t) != 2)
            w[0] = 0;
        fclose(f);
    }
    char when[32] = "";
    time_t tt = (time_t) t;
    if (t)
        strftime(when, sizeof when, "%e %b, %H:%M", localtime(&tt));
    if (!strcmp(w, "on"))
        snprintf(s, sizeof s, _("On since %s."), when);
    else if (!strcmp(w, "failed"))
        snprintf(s, sizeof s, _("The new rules weren't taken (%s): the ones from before still apply."), when);
    else if (!w[0] && P.fw.on && P.boot_was)
        /* on and on at boot, but nothing loaded it since boot (/run is new at every boot) */
        snprintf(s, sizeof s, "%s", _("Off: it should have started at boot, but didn't. Apply switches it on now."));
    else
        snprintf(s, sizeof s, "%s", _("Off: everything that listens on the network can be reached."));
    sx_para_set(P.state, s);
}

static void add_row(const Port *p)
{
    for (int i = 0; i < P.n_rows; i++)
        if (P.row[i].tcp == p->tcp && P.row[i].port == p->port)
            return;
    if (P.n_rows >= ROWS)
        return;
    int i = P.n_rows++;
    P.row[i].tcp = p->tcp;
    P.row[i].port = p->port;
    snprintf(P.row[i].program, sizeof P.row[i].program, "%s", *p->program ? p->program : p->known);
    snprintf(P.row[i].used, sizeof P.row[i].used, "%s", p->used);
}

static void fill_rows(void)
{
    P.n_rows = 0;
    /* what listens for the network now */
    static Port ports[512];
    int n = ports_read(ports, 512);
    ports_used_for(ports, n);
    for (int i = 0; i < n; i++) {
        if (ports[i].reach == REACH_LOCAL)
            continue;
        /* DHCP's answers (68, 546) always come in: the network needs them, no row for them */
        if (!ports[i].tcp && (ports[i].port == 68 || ports[i].port == 546))
            continue;
        add_row(&ports[i]);
    }
    /* and what the firewall allows, listening now or not */
    for (int i = 0; i < P.fw.n; i++) {
        Port q;
        memset(&q, 0, sizeof q);
        q.tcp = P.fw.allow[i].tcp;
        q.port = P.fw.allow[i].port;
        ports_used_for(&q, 1);          /* nothing listens: what the port is known for */
        add_row(&q);
    }
    for (int i = 0; i < ROWS; i++) {
        int shown = i < P.n_rows;
        form_show_group(P.form, G_ROW + i, shown);
        if (shown) {
            char port[16];
            snprintf(port, sizeof port, "%d", P.row[i].port);
            sx_label_set(P.port_l[i], port);
            sx_label_set(P.proto_l[i], P.row[i].tcp ? "tcp" : "udp");
            sx_label_set(P.prog_l[i], P.row[i].program);
            sx_label_set(P.used_l[i], P.row[i].used);
            sx_dropdown_set(P.who[i], fw_who(&P.fw, P.row[i].tcp, P.row[i].port));
        }
    }
    sx_window_relayout(form_window(P.form));
}

static void load(SysForm *f)
{
    (void) f;
    fw_read(&P.fw, FW_CONF);
    sx_check_set(P.on, P.fw.on);
    sx_check_set(P.ping, P.fw.ping);
    P.boot_was = boot_on();
    show_state();
    show_also();
    fill_rows();
}

static void on_change(SxWidget *w, void *d)
{
    (void) w; (void) d;
    form_changed(P.form);
}

static void on_other(SxWidget *w, void *d)
{
    (void) d;
    char proto[8];
    int port;
    if (sscanf(sx_entry_get(w), " %7s %d", proto, &port) != 2 || (strcmp(proto, "tcp") && strcmp(proto, "udp")) ||
        port < 1 || port > 65535) {
        sys_status(_("Write it as tcp 8080 or udp 5000."));
        return;
    }
    fw_set(&P.fw, !strcmp(proto, "tcp"), port, FW_LAN);
    sx_entry_set(w, "");
    fill_rows();
    form_changed(P.form);
}

/* ---- Apply: slynx-roothelper firewall apply (and boot on|off) ---- */
static void start_job(const char *a1, const char *a2, const char *in);

static void job_done(SxApp *app, int code, const char *out, void *data)
{
    (void) app; (void) data;
    J.pid = 0;
    if (code != 0) {
        char m[400];
        sys_root_said(code, out, _("Done"), _("Not done"), m, sizeof m);
        sys_status(m);
        J.boot = -1;
    } else if (J.boot >= 0) {
        int b = J.boot;
        J.boot = -1;
        start_job("boot", b ? "on" : "off", NULL);
        return;
    } else {
        sys_status(_("Done."));
    }
    if (sys_form_is(P.form, P.token))
        load(P.form);
}

static void start_job(const char *a1, const char *a2, const char *in)
{
    const char *args[] = { "firewall", a1, a2, NULL };
    J.pid = sys_root(args, in, job_done, NULL);
    if (J.pid < 0)
        J.pid = 0;
}

static int apply(SysForm *f, char *msg, int len)
{
    (void) f;
    if (J.pid) {
        snprintf(msg, (size_t) len, "%s", _("Still busy with the last one."));
        return 0;
    }
    P.fw.on = sx_check_get(P.on);
    P.fw.ping = sx_check_get(P.ping);
    P.fw.n4 = P.fw.n6 = 0;
    fw_local_nets(&P.fw);           /* "your network": the networks this machine is on now */
    for (int i = 0; i < P.n_rows; i++)
        fw_set(&P.fw, P.row[i].tcp, P.row[i].port, sx_dropdown_get(P.who[i]));
    static char text[16384];
    fw_text(&P.fw, text, sizeof text);
    J.boot = P.fw.on != P.boot_was ? P.fw.on : -1;     /* at boot as the switch says */
    start_job("apply", NULL, text);
    snprintf(msg, (size_t) len, "%s", _("Applying … (root password needed)"));
    return 1;
}

static void build(SysForm *f)
{
    SxWindow *win = form_window(f);
    memset(&P, 0, sizeof P);
    P.form = f;
    P.token = form_token(f);
    /* the whole width: what's allowed in left, the settings right */
    form_column(f, FORM_TOP);
    P.state = sx_para_new(win, "", SX_LABEL_HEADING);
    form_wide(f, P.state);
    P.also = sx_para_new(win, "", SX_LABEL_DIM);      /* firewalld, ufw: empty without them */
    form_wide(f, P.also);
    form_column(f, 1);
    form_heading(f, N_("Settings"));
    P.on = sx_check_new(win, _("On, also at every boot: only what's allowed comes in"), 0);
    P.ping = sx_check_new(win, _("Answer pings"), 1);
    SxWidget *checks[] = { P.on, P.ping };
    for (int i = 0; i < 2; i++) {
        sx_widget_on_change(checks[i], on_change, NULL);
        form_row(f, NULL, checks[i]);
    }
    form_column(f, 0);
    form_heading(f, N_("Allowed in"));
    /* a table: the names, then a row per port */
    SxWidget *hc[] = { sx_label_new(win, _("Protocol"), SX_LABEL_DIM), sx_label_new(win, _("Program"), SX_LABEL_DIM),
                       sx_label_new(win, _("Used for"), SX_LABEL_DIM), sx_label_new(win, _("Who may connect"), SX_LABEL_DIM) };
    form_table_row(f, sx_label_new(win, _("Port"), SX_LABEL_DIM), hc, 4);
    for (int i = 0; i < ROWS; i++) {
        form_group(f, G_ROW + i);
        P.port_l[i] = sx_label_new(win, "", SX_LABEL_NORMAL);
        P.proto_l[i] = sx_label_new(win, "", SX_LABEL_NORMAL);
        P.prog_l[i] = sx_label_new(win, "", SX_LABEL_NORMAL);
        P.used_l[i] = sx_label_new(win, "", SX_LABEL_NORMAL);
        P.who[i] = sx_dropdown_new(win, WHO, 3, 0);
        sx_widget_on_change(P.who[i], on_change, NULL);
        SxWidget *c[] = { P.proto_l[i], P.prog_l[i], P.used_l[i], P.who[i] };
        form_table_row(f, P.port_l[i], c, 4);
    }
    form_group(f, 0);
    P.other = sx_entry_new(win, "", _("Another port: tcp 8080 or udp 5000, then Enter"));
    sx_widget_on_change(P.other, on_other, NULL);
    form_wide(f, P.other);
}

const SysPage page_firewall = {
    .area = N_("Security"), .name = N_("Firewall"), .id = "security/firewall",
    .words = "firewall nftables iptables incoming block ports allow network",
    .about = "What may come in from the network.",

    .build = build, .load = load, .apply = apply,
    .wide = 1,                          /* the whole width, two columns */
};
