/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* AI → AIchatSX: settings for the multi-agent and persona room (~/.config/slynx/aichat). "On the phone" is
 * slynxdroid's (apps/droid): the switch and the network are settings, the phones and the code are asked of
 * slynxdroid itself (--json), so the keys are read and written in one place only. */
#define _GNU_SOURCE
#include "../sys.h"
#include "../remote.h"
#include "../llama.h"
#include <dirent.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

static void open_aichat(SxWidget *w, void *d)
{
    (void) w, (void) d;
    char *argv[] = { "aichatsx", NULL };
    sys_spawn(argv);
}

/* the models of this machine by their names; the default first. One chosen that isn't here any more stays in the list */
static char ID[66][160], NAME[66][200];
static const char *V[66], *N[66];
static int models(void)
{
    static Launcher l[64];
    int n = 0, nl = llama_launchers_load(l, 64), there = 0;
    const char *now = sx_setting_get("aichat", "model");
    *ID[0] = 0;
    snprintf(NAME[n++], sizeof NAME[0], "%s", _("Default"));
    for (int i = 0; i < nl; i++) {
        if (*l[i].host)
            continue;
        there |= now && !strcmp(now, l[i].id);
        snprintf(ID[n], sizeof ID[0], "%.95s", l[i].id);
        snprintf(NAME[n++], sizeof NAME[0], "%.127s", *l[i].name ? l[i].name : l[i].id);
    }
    if (now && *now && !there) {
        snprintf(ID[n], sizeof ID[0], "%s", now);
        snprintf(NAME[n++], sizeof NAME[0], _("%.100s (not here now)"), now);
    }
    for (int i = 0; i < n; i++)
        V[i] = ID[i], N[i] = NAME[i];
    return n;
}

/* ---- on the phone ---- */
#define MOST_PHONES 16                  /* as slynxdroid's (keys.c) */
#define G_NOBODY 1
#define G_PHONE 2                       /* and the ones after it: one row each */

typedef struct { char id[12], name[64]; long long paired, seen; } Phone;

static struct {
    SysForm *form;
    unsigned token;
    SxWidget *what[MOST_PHONES];
    Phone p[MOST_PHONES];
    int n;
} P;

static struct {
    SysDialog *d;
    SxWidget *left;                     /* the time left */
    long long until;                    /* 0: used, or over */
    int timer, asking;
    char before[MOST_PHONES][12];       /* the phones there were: another one is the new one */
    int n_before;
} W;

static long long now_s(void)
{
    struct timespec t;
    clock_gettime(CLOCK_BOOTTIME, &t);
    return t.tv_sec;
}

/* slynxdroid beside slynxsys: the build's own while it is tried out, else the installed one */
static char *droid(void)
{
    static char path[PATH_MAX];
    ssize_t k = readlink("/proc/self/exe", path, sizeof path - 1);
    if (k > 0) {
        path[k] = 0;
        char *slash = strrchr(path, '/');
        if (slash && (size_t) (slash - path) + sizeof "/slynxdroid" <= sizeof path) {
            strcpy(slash, "/slynxdroid");
            if (access(path, X_OK) == 0)
                return path;
        }
    }
    return SLYNX_BINDIR "/slynxdroid";
}

static int phones_from(const char *json, Phone *p)
{
    SxJson *all = json ? sx_json_parse(json, (size_t) -1, NULL) : NULL;
    int n = 0;
    for (size_t i = 0; i < sx_json_len(all) && n < MOST_PHONES; i++, n++) {
        const SxJson *o = sx_json_at(all, i);
        snprintf(p[n].id, sizeof p[n].id, "%s", sx_json_str_or(sx_json_get(o, "id"), ""));
        snprintf(p[n].name, sizeof p[n].name, "%s", sx_json_str_or(sx_json_get(o, "name"), ""));
        p[n].paired = sx_json_int(sx_json_get(o, "paired"), 0);
        p[n].seen = sx_json_int(sx_json_get(o, "seen"), 0);
    }
    sx_json_free(all);
    return n;
}

static void when(long long at, char *out, size_t n)
{
    char day[40], fmt[64];
    time_t t = (time_t) at;
    struct tm tm;
    sx_date_format(day, sizeof day, SX_DATE_SHORT);
    snprintf(fmt, sizeof fmt, "%s, %s", day, sx_hours12() ? "%I:%M %p" : "%H:%M");
    if (!localtime_r(&t, &tm) || !sx_strftime(out, n, fmt, &tm))
        *out = 0;
}

static void phones_show(void)
{
    char *argv[] = { droid(), "--phones", "--json", NULL }, *out = NULL;
    P.n = sx_run(argv, NULL, NULL, SX_RUN_QUIET, &out) == 0 ? phones_from(out, P.p) : 0;
    sx_run_free(out);
    for (int i = 0; i < MOST_PHONES; i++) {
        if (i < P.n) {
            char t[200], at[80];
            when(P.p[i].seen ? P.p[i].seen : P.p[i].paired, at, sizeof at);
            snprintf(t, sizeof t, P.p[i].seen ? _("%s   ·   last seen %s") : _("%s   ·   paired %s"), P.p[i].name, at);
            sx_label_set(P.what[i], t);
        }
        form_show_group(P.form, G_PHONE + i, i < P.n);
    }
    form_show_group(P.form, G_NOBODY, !P.n);
}

static void remove_answer(int button, const char *text, int ticked, void *data)
{
    (void) text, (void) ticked;
    char *argv[] = { droid(), "--remove", data, NULL };
    if (button == 1) {
        int bad = sx_run(argv, NULL, NULL, SX_RUN_QUIET, NULL);
        sys_status(bad ? _("The phone could not be removed.") : _("Removed. That phone has no access any more."));
        if (sys_form_is(P.form, P.token))
            phones_show();
    }
    free(data);
}

static void on_remove(SxWidget *w, void *data)
{
    (void) w;
    int i = (int) (intptr_t) data;
    if (i >= P.n)
        return;
    char q[300];
    snprintf(q, sizeof q, _("Remove %s? The phone loses access to AIchatSX until the next pairing."), P.p[i].name);
    const char *const B[] = { _("Cancel"), _("Remove") };
    SxAskOpts o = { .danger = 1 };
    SxWindow *win = form_window(P.form);
    sx_ask_full(win->app, win, _("Remove"), q, B, 2, &o, remove_answer, strdup(P.p[i].id));
}

/* -- the window with the code -- */
static void pair_gone(SysDialog *d, void *data)
{
    (void) d, (void) data;
    if (W.timer)
        sx_after_cancel(sys_app(), W.timer);
    if (W.until) {                      /* closed before a phone used it: void at once */
        char *argv[] = { droid(), "--cancel", NULL };
        sx_run(argv, NULL, NULL, SX_RUN_QUIET, NULL);
    }
    W.d = NULL, W.left = NULL, W.timer = 0, W.until = 0;
}

static void looked(SxApp *a, int code, const char *out, void *data)
{
    (void) a, (void) data;
    Phone p[MOST_PHONES];
    W.asking = 0;
    int n = W.d && code == 0 ? phones_from(out, p) : 0;
    for (int i = 0; i < n; i++) {
        int old = 0;
        for (int k = 0; k < W.n_before; k++)
            old |= !strcmp(p[i].id, W.before[k]);
        if (old)
            continue;
        char t[160];
        snprintf(t, sizeof t, _("Paired: %s"), p[i].name);
        sys_status(t);
        W.until = 0;                    /* the code is used up */
        sys_dialog_close(W.d);
        if (sys_form_is(P.form, P.token))
            phones_show();
        return;
    }
}

static void tick(SxApp *a, void *data)
{
    (void) data;
    W.timer = 0;
    if (!W.d)
        return;
    long long left = W.until - now_s();
    char t[120];
    if (left <= 0) {
        W.until = 0;
        sx_label_set(W.left, _("The code is no longer valid. New code makes another one."));
        return;
    }
    snprintf(t, sizeof t, _("Valid for one phone, %lld:%02lld left"), left / 60, left % 60);
    sx_label_set(W.left, t);
    if (!W.asking) {
        char *argv[] = { droid(), "--phones", "--json", NULL };
        W.asking = sx_run_async(a, argv, NULL, NULL, SX_RUN_QUIET, looked, NULL) > 0;
    }
    W.timer = sx_after(a, 1000, tick, NULL);
}

static void on_pair(SxWidget *w, void *data);

static void on_again(SxWidget *w, void *data)
{
    sys_dialog_close(data);
    on_pair(w, NULL);
}

static void on_close(SxWidget *w, void *data)
{
    (void) w;
    sys_dialog_close(data);
}

static void on_pair(SxWidget *w, void *data)
{
    (void) w, (void) data;
    if (W.d) {
        sys_dialog_raise(W.d);
        return;
    }
    if (sys_form_is(P.form, P.token) && form_dirty(P.form)) {
        sys_status(_("Apply the changes first."));
        return;
    }
    if (!sx_setting_bool("aichat", "droid", 0)) {
        sys_status(_("Switch on “AIchatSX on the phone” first."));
        return;
    }
    const char *on = sx_setting_get("aichat", "droid-on");
    char where[200], *argv[3 + 2 * 8 + 1] = { droid(), "--pair", "--json" }, *save = NULL, *out = NULL;
    int na = 3;
    snprintf(where, sizeof where, "%s", on ? on : "");
    for (char *w1 = strtok_r(where, " ,\t", &save); w1 && na < 3 + 2 * 8; w1 = strtok_r(NULL, " ,\t", &save))
        argv[na++] = "--on", argv[na++] = w1;       /* several by hand, as AIchatSX takes them (droid.c) */
    int bad = sx_run(argv, NULL, NULL, SX_RUN_QUIET, &out);
    SxJson *j = out ? sx_json_parse(out, (size_t) -1, NULL) : NULL;
    sx_run_free(out);
    const SxJson *at = sx_json_get(j, "at");
    if (bad || !sx_json_len(at)) {
        sys_status(j ? _("No WireGuard connection is up. Connect one in slynxsys → Network.") : _("No code could be made."));
        sx_json_free(j);
        return;
    }
    W.d = sys_dialog_new(_("Pair phone"), NULL, 420, 500, pair_gone, NULL);
    if (!W.d) {
        sx_json_free(j);
        return;
    }
    W.until = now_s() + sx_json_int(sx_json_get(j, "seconds"), 0);
    W.n_before = 0;
    Phone p[MOST_PHONES];
    char *ask[] = { droid(), "--phones", "--json", NULL };
    out = NULL;
    if (sx_run(ask, NULL, NULL, SX_RUN_QUIET, &out) == 0)
        for (int i = 0, n = phones_from(out, p); i < n; i++)
            memcpy(W.before[W.n_before++], p[i].id, sizeof p[i].id);
    sx_run_free(out);
    SysForm *f = sys_dialog_form(W.d);
    SxWindow *win = form_window(f);
    form_text(f, _("Scan the QR code with the phone's camera. WireGuard has to be on, on the phone too."));
    if (!sx_json_bool(sx_json_get(j, "served"), 0))
        form_text(f, _("AIchatSX is not open on this PC. The phone can pair only while the window is open."));
    for (size_t i = 0; i < sx_json_len(at); i++) {      /* one for each network */
        const SxJson *o = sx_json_at(at, i);
        const char *iface = sx_json_str_or(sx_json_get(o, "iface"), "");
        if (sx_json_len(at) > 1 && *iface)
            form_heading(f, iface);
        SxWidget *qr = sys_qr_new(win, sx_json_str_or(sx_json_get(o, "url"), ""));
        if (qr)
            form_tall(f, qr, 0);
        form_wide(f, sx_label_new(win, sx_json_str_or(sx_json_get(o, "address"), ""), SX_LABEL_NORMAL));
    }
    W.left = sx_label_new(win, "", SX_LABEL_NORMAL);
    form_wide(f, W.left);
    const char *fp = sx_json_str_or(sx_json_get(j, "fingerprint"), "");
    if (*fp) {
        form_heading(f, N_("Fingerprint"));
        form_text(f, _("The certificate is this PC's own, so the browser warns. Compare the SHA-256 fingerprint:"));
        char half[2][64];               /* 16 bytes a line, as browsers show it */
        snprintf(half[0], sizeof half[0], "%.47s", fp);
        snprintf(half[1], sizeof half[1], "%.63s", strlen(fp) > 48 ? fp + 48 : "");
        for (int i = 0; i < 2; i++)
            form_wide(f, sx_label_new(win, half[i], SX_LABEL_NORMAL));
    }
    sys_dialog_button(W.d, _("New code"), SX_BUTTON_NORMAL, on_again);
    sys_dialog_button(W.d, _("Close"), SX_BUTTON_ACCENT, on_close);
    sx_json_free(j);
    sys_dialog_ready(W.d);
    tick(sys_app(), NULL);
}

/* the WireGuard connections up now; one chosen that isn't stays in the list */
static char IFACE[10][64], IFACE_NAME[10][100];
static const char *IV[10], *IN[10];
static int networks(void)
{
    const char *now = sx_setting_get("aichat", "droid-on");
    int n = 0, there = 0;
    *IFACE[0] = 0;
    snprintf(IFACE_NAME[n++], sizeof IFACE_NAME[0], "%s", _("Every WireGuard connection"));
    DIR *d = opendir("/sys/class/net");
    for (struct dirent *e; d && n < 9 && (e = readdir(d)); ) {
        char path[400], l[100];
        int is = 0;
        snprintf(path, sizeof path, "/sys/class/net/%s/uevent", e->d_name);
        FILE *f = *e->d_name != '.' ? fopen(path, "re") : NULL;
        while (f && fgets(l, sizeof l, f))
            is |= !strcmp(l, "DEVTYPE=wireguard\n");
        if (f)
            fclose(f);
        if (!is)
            continue;
        there |= now && !strcmp(now, e->d_name);
        snprintf(IFACE[n], sizeof IFACE[0], "%.63s", e->d_name);
        snprintf(IFACE_NAME[n++], sizeof IFACE_NAME[0], "%.63s", e->d_name);
    }
    if (d)
        closedir(d);
    if (now && *now && !there) {
        snprintf(IFACE[n], sizeof IFACE[0], "%s", now);
        snprintf(IFACE_NAME[n++], sizeof IFACE_NAME[0], _("%.60s (not connected)"), now);
    }
    for (int i = 0; i < n; i++)
        IV[i] = IFACE[i], IN[i] = IFACE_NAME[i];
    return n;
}

static void build_phone(SysForm *f)
{
    SxWindow *win = form_window(f);
    P.form = f, P.token = form_token(f);
    form_heading(f, N_("On the phone"));
    form_setting_toggle(f, N_("AIchatSX on the phone"), "aichat", "droid", 0);
    form_text(f, N_("The chat as a web page for paired phones, through WireGuard only, while AIchatSX is open on this PC."));
    form_setting_dropdown(f, N_("Network"), "aichat", "droid-on", IV, IN, networks(), "");
    SxWidget *pair = sx_button_new(win, _("Pair phone…"), SX_BUTTON_NORMAL);
    sx_widget_on_change(pair, on_pair, NULL);
    form_line_left(f, &pair, 1);
    form_heading(f, N_("Paired phones"));
    form_group(f, G_NOBODY);
    form_text(f, N_("None."));
    for (int i = 0; i < MOST_PHONES; i++) {
        form_group(f, G_PHONE + i);
        P.what[i] = sx_label_new(win, "", SX_LABEL_NORMAL);
        SxWidget *b = sx_button_new(win, _("Remove"), SX_BUTTON_NORMAL);
        sx_widget_on_change(b, on_remove, (void *) (intptr_t) i);
        form_item(f, P.what[i], &b, 1);
    }
    form_group(f, 0);
    phones_show();
}

static void focus(SysForm *f)
{
    if (sys_form_is(f, P.token))        /* a phone may have connected meanwhile */
        phones_show();
}

static void build(SysForm *f)
{
    SxWindow *win = form_window(f);
    form_heading(f, N_("Room"));
    form_setting_text(f, N_("Display name"), "aichat", "name", N_("empty: your login name"), "");
    form_setting_number(f, N_("Auto-pause after"), "aichat", "pause-after", 5, 500, N_("lines"), 50);
    form_text(f, N_("Pauses agent delivery after this many lines without your input."));
    form_setting_check(f, N_("Wake only when called"), "aichat", "wake-on-call", 0);
    form_text(f, N_("Agents get new lines only when you write or a line has their @name. The lines in between come along then."));
    form_setting_check(f, N_("Link other machines"), "aichat", "link", 1);
    form_text(f, N_("Connects AIchatSX windows on machines listed under AI → Machines over SSH."));

    form_heading(f, N_("Personas"));
    form_setting_text(f, N_("Excluded personas"), "aichat", "excluded-personas", N_("folder names, comma-separated"), "");
    form_setting_dropdown(f, N_("Model to start"), "aichat", "model", V, N, models(), "");
    form_text(f, N_("Started automatically when @name calls a persona and no chat model runs."));

    build_phone(f);
    form_gap(f);
    SxWidget *btn = sx_button_new(win, _("Open AIchatSX"), SX_BUTTON_ACCENT);
    sx_widget_on_change(btn, open_aichat, NULL);
    form_line_left(f, &btn, 1);
}

const SysPage page_aichat = {
    .area = N_("AI"), .name = N_("AIchatSX"), .id = "ai/aichat",
    .words = "aichat aichatsx room agents personas pause link machines order phone pair qr code droid slynxdroid wireguard mobile",
    .about = N_("Shared chat for CLI agents & AIcoveSX personas."),
    .build = build, .load = form_theme_load, .apply = form_theme_apply, .focus = focus,
};
