/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* System → Frame rate limit: slynxcap, the frame rate limit's Xorg module (apps/framecap). The limit
 * per window is set in Appearance → Screen; without the module it does nothing.
 *
 * Not there for the Xorg that runs: what it is and how to build it (an extra: it only loads into
 * the Xorg it was built for). There: one switch, off until switched on. On: Xorg loads it at every
 * login, from the next one (slynx-roothelper framecap on|off: /etc/X11/xorg.conf.d/50-slynxcap.conf).
 *
 * Seen without root: the running Xorg's program (/proc/N/cmdline), its log (Xorg.N.log of this
 * display, the newest of ~/.local/state/xorg, ~/.local/share/xorg, /var/log): the module folder
 * ("ModulePath set to") and whether it's loaded ("slynxcap: ready"). */
#include "../sys.h"
#include <dirent.h>
#include <glob.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#define CONF "/etc/X11/xorg.conf.d/50-slynxcap.conf"

static struct {
    SysForm *form;
    unsigned token;
    SxWidget *state, *how, *on;
    int was_on;
    pid_t pid;
} P;

typedef struct {
    int running;                /* an Xorg found */
    char prefix[256];           /* where it lives: /usr, /opt/xorg-26 */
    char moddir[512];           /* its module folder */
    int lib64;                  /* the module folder under lib64 (for PKG_CONFIG_PATH) */
    int installed, loaded;
} Xorg;

/* the running Xorg's program: /opt/xorg-26/libexec/Xorg → prefix /opt/xorg-26 */
static int xorg_prefix(char *out, size_t n)
{
    DIR *d = opendir("/proc");
    struct dirent *e;
    int found = 0;
    while (d && !found && (e = readdir(d))) {
        if (e->d_name[0] < '1' || e->d_name[0] > '9')
            continue;
        char p[300], comm[32] = "";
        snprintf(p, sizeof p, "/proc/%s/comm", e->d_name);
        FILE *f = fopen(p, "r");
        if (!f)
            continue;
        if (fgets(comm, sizeof comm, f))
            comm[strcspn(comm, "\n")] = 0;
        fclose(f);
        if (strcmp(comm, "Xorg") && strcmp(comm, "X"))
            continue;
        char arg0[256] = "";
        snprintf(p, sizeof p, "/proc/%s/cmdline", e->d_name);
        f = fopen(p, "r");
        if (f) {
            size_t k = fread(arg0, 1, sizeof arg0 - 1, f);
            arg0[k] = 0;                /* the first argument ends at its NUL */
            fclose(f);
        }
        found = 1;
        snprintf(out, n, "/usr");
        char *s = strrchr(arg0, '/');
        if (s && s != arg0) {
            *s = 0;                     /* …/libexec or …/bin */
            s = strrchr(arg0, '/');
            if (s && s != arg0) {
                *s = 0;
                snprintf(out, n, "%s", arg0);
            }
        }
    }
    if (d)
        closedir(d);
    return found;
}

/* this display's log, the newest of the usual places */
static void xorg_log(char *out, size_t n)
{
    const char *disp = getenv("DISPLAY"), *home = getenv("HOME"), *state = getenv("XDG_STATE_HOME");
    int num = 0;
    if (disp && (disp = strchr(disp, ':')))
        num = atoi(disp + 1);
    char cand[3][600];
    if (state && *state)
        snprintf(cand[0], sizeof cand[0], "%s/xorg/Xorg.%d.log", state, num);
    else
        snprintf(cand[0], sizeof cand[0], "%s/.local/state/xorg/Xorg.%d.log", home ? home : "", num);
    snprintf(cand[1], sizeof cand[1], "%s/.local/share/xorg/Xorg.%d.log", home ? home : "", num);
    snprintf(cand[2], sizeof cand[2], "/var/log/Xorg.%d.log", num);
    time_t best = 0;
    *out = 0;
    for (int i = 0; i < 3; i++) {
        struct stat st;
        if (stat(cand[i], &st) == 0 && st.st_mtime > best && sx_fitsn(out, n, "%s", cand[i]))
            best = st.st_mtime;             /* only a path that fits whole */
    }
}

static int has_module(const char *dir)
{
    char p[700];
    snprintf(p, sizeof p, "%s/extensions/libslynxcap.so", dir);
    if (access(p, F_OK) == 0)
        return 1;
    snprintf(p, sizeof p, "%s/libslynxcap.so", dir);
    return access(p, F_OK) == 0;
}

static void look(Xorg *x)
{
    memset(x, 0, sizeof *x);
    x->running = xorg_prefix(x->prefix, sizeof x->prefix);
    if (!x->running)
        return;
    char log[600], l[1024];
    xorg_log(log, sizeof log);
    FILE *f = *log ? fopen(log, "r") : NULL;
    while (f && fgets(l, sizeof l, f)) {
        char *m = strstr(l, "ModulePath set to \"");
        if (m && !*x->moddir) {
            m += strlen("ModulePath set to \"");
            m[strcspn(m, "\"")] = 0;
            /* a list (a,b): the one that has the module, else the first */
            char *save = NULL;
            for (char *t = strtok_r(m, ",", &save); t; t = strtok_r(NULL, ",", &save))
                if (!*x->moddir || has_module(t))
                    snprintf(x->moddir, sizeof x->moddir, "%s", t);
        }
        if (strstr(l, "slynxcap: ready"))
            x->loaded = 1;
    }
    if (f)
        fclose(f);
    if (!*x->moddir) {                  /* no log: where Xorg keeps its modules */
        snprintf(x->moddir, sizeof x->moddir, "%s/lib64/xorg/modules", x->prefix);
        if (access(x->moddir, F_OK) != 0)
            snprintf(x->moddir, sizeof x->moddir, "%s/lib/xorg/modules", x->prefix);
    }
    x->lib64 = strstr(x->moddir, "/lib64/") != NULL;
    x->installed = has_module(x->moddir);
}

/* where its source is: the package's docs, else slynx's source */
static void source_dir(char *out, size_t n)
{
    glob_t g;
    snprintf(out, n, "%s", _("apps/framecap in slynx's source"));
    if (glob("/usr/doc/slynx-*/framecap", 0, NULL, &g) == 0 ||
        glob("/usr/share/doc/slynx*/framecap", 0, NULL, &g) == 0) {
        snprintf(out, n, "%s", g.gl_pathv[g.gl_pathc - 1]);
        globfree(&g);
    }
}

static void show(void)
{
    Xorg x;
    look(&x);
    int on = access(CONF, F_OK) == 0;
    char s[600], how[1600];
    if (!x.running)
        snprintf(s, sizeof s, "%s", _("No Xorg runs here: the frame rate limit needs one."));
    else if (!x.installed)
        snprintf(s, sizeof s, _("Not installed for the Xorg that runs (%s)."), x.prefix);
    else if (on)
        snprintf(s, sizeof s, "%s", x.loaded ? _("On: Xorg has it loaded, the limit in Appearance → Screen works.")
                                             : _("On: Xorg loads it from your next login."));
    else
        snprintf(s, sizeof s, "%s", x.loaded ? _("Off: Xorg still has it until your next login.")
                                             : _("Off: the limit in Appearance → Screen does nothing."));
    sx_para_set(P.state, s);
    *how = 0;
    if (x.running && !x.installed) {
        char src[400], pkg[400] = "";
        source_dir(src, sizeof src);
        if (strcmp(x.prefix, "/usr"))
            snprintf(pkg, sizeof pkg, "PKG_CONFIG_PATH=%s/%s/pkgconfig ", x.prefix, x.lib64 ? "lib64" : "lib");
        snprintf(how, sizeof how,
                 _("slynxcap holds back a frame a program draws too early, so the limit set in Appearance → "
                   "Screen can work.\n\nXorg only loads a module built against itself: 21.1, 26 and XLibre each "
                   "need their own. So slynx brings its source, not a finished module, and you build it once "
                   "for the Xorg you run (again after an Xorg update that changes its modules). It needs "
                   "Xorg's SDK (pkg-config xorg-server; Slackware has it).\n\nIn %s, as root:\n\n"
                   "    %smake\n    %smake install\n\nThen switch it on here and log in again."),
                 src, pkg, pkg);
    }
    sx_para_set(P.how, how);
    sx_check_set(P.on, on);
    P.was_on = on;
    /* nothing to switch on without the module; a switch that is on can always go off */
    sx_widget_disable(P.on, !on && !(x.running && x.installed));
    sx_window_relayout(form_window(P.form));
}

static void load(SysForm *f)
{
    (void) f;
    show();
}

static void on_change(SxWidget *w, void *d)
{
    (void) w; (void) d;
    form_changed(P.form);
}

static void job_done(SxApp *app, int code, const char *out, void *data)
{
    (void) app; (void) data;
    P.pid = 0;
    char m[400];
    sys_root_said(code, out, _("Done"), _("Not done"), m, sizeof m);
    sys_status(m);
    if (sys_form_is(P.form, P.token))
        show();
}

static int apply(SysForm *f, char *msg, int len)
{
    (void) f;
    if (P.pid) {
        snprintf(msg, (size_t) len, "%s", _("Still busy with the last one."));
        return 0;
    }
    int on = sx_check_get(P.on);
    if (on == P.was_on) {
        snprintf(msg, (size_t) len, "%s", _("Nothing changed."));
        return 1;
    }
    const char *args[] = { "framecap", on ? "on" : "off", NULL };
    P.pid = sys_root(args, NULL, job_done, NULL);
    if (P.pid < 0) {
        P.pid = 0;
        snprintf(msg, (size_t) len, "%s", _("Couldn't ask for the root password."));
        return 0;
    }
    snprintf(msg, (size_t) len, "%s", _("Applying … (root password needed)"));
    return 1;
}

static void build(SysForm *f)
{
    SxWindow *win = form_window(f);
    memset(&P, 0, sizeof P);
    P.form = f;
    P.token = form_token(f);
    form_slynx_only(f);
    P.state = sx_para_new(win, "", SX_LABEL_HEADING);
    form_wide(f, P.state);
    P.on = sx_check_new(win, _("On, at every login"), 0);
    sx_widget_on_change(P.on, on_change, NULL);
    form_row(f, NULL, P.on);
    form_text(f, N_("Highly experimental: build it and use it at your own risk."));
    P.how = sx_para_new(win, "", SX_LABEL_NORMAL);     /* how to build it: empty once it's there */
    form_wide(f, P.how);
}

const SysPage page_framecap = {
    .area = N_("System"), .name = N_("Frame rate limit"), .id = "system/framecap",
    .words = "frame rate limit fps slynxcap xorg module gpu igpu power cap",
    .about = "slynxcap, the Xorg module the frame rate limit needs: how to build it, and on or off.",

    .build = build, .load = load, .apply = apply,
};
