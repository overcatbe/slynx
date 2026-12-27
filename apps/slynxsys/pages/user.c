/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* System → User: who is logged in, and what Linux knows about them.
 *
 *   your own password   full name, room, phones (chfn), shell (chsh); the password itself in a terminal (passwd)
 *   root's password     groups, when password and account expire (slynx-roothelper user-groups, user-expiry)
 *   no password         the picture: ~/.config/slynx/faces/LOGIN.png (AIchatSX) and ~/.face (login screens)
 *
 * chfn, chsh and chage are the system's own tools: what they refuse is said here in their words. */
#define _GNU_SOURCE
#include "../sys.h"
#include <ctype.h>
#include <errno.h>
#include <grp.h>
#include <pwd.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#define FACE 512                    /* px, the picture kept */
#define N_INFO 4                    /* full name, room, work phone, home phone: chfn's fields */
#define MAX_GROUPS 40
#define MAX_SHELLS 24
#define LAST 4

/* what a group is for: the usual names on Slackware, Debian, Arch and Fedora */
static const struct { const char *name, *what; } KNOWN[] = {
    { "adm", N_("may read the system's logs") },
    { "audio", N_("sound devices without a sound server") },
    { "cdrom", N_("CD & DVD drives") },
    { "dialout", N_("serial ports, modems") },
    { "disk", N_("raw access to all disks, as good as root") },
    { "docker", N_("containers, as good as root") },
    { "floppy", N_("floppy drives") },
    { "input", N_("may read keyboard & mouse of all programs") },
    { "kvm", N_("virtual machines at full speed") },
    { "libvirt", N_("may manage virtual machines") },
    { "lp", N_("printers") },
    { "lpadmin", N_("may set up printers") },
    { "netdev", N_("may change the network") },
    { "optical", N_("CD & DVD drives") },
    { "plugdev", N_("USB sticks & other plugged-in devices") },
    { "power", N_("suspend & shut down") },
    { "render", N_("computing on the graphics card") },
    { "scanner", N_("scanners") },
    { "storage", N_("removable disks") },
    { "sudo", N_("administrator: may become root") },
    { "systemd-journal", N_("may read the system's logs") },
    { "tape", N_("tape drives") },
    { "uucp", N_("serial ports, modems") },
    { "vboxusers", N_("VirtualBox: USB devices") },
    { "video", N_("graphics card, webcams") },
    { "wheel", N_("administrator: may become root") },
    { "wireshark", N_("may record network traffic") },
};

typedef struct {
    SxWidget base;
    SxImage *im;
    char letter[8];
} Face;

static struct {
    SysForm *form;
    unsigned token;
    char login[64], home[512], shell[128];
    uid_t uid;
    gid_t gid;
    char info[N_INFO][128];         /* as /etc/passwd has them */
    SxWidget *face, *f[N_INFO], *save, *sh, *size, *changed, *pw_max, *acc, *last[LAST], *g[MAX_GROUPS], *g_save;
    char group[MAX_GROUPS][40];
    int in[MAX_GROUPS], n_group;    /* in: as it is */
    char shells[MAX_SHELLS][128];
    const char *shell_name[MAX_SHELLS + 1];
    int n_shell, max_days;          /* a password's days; 99999: never */
    char account[16], last_change[16];     /* YYYY-MM-DD, "" never */
    int busy, choosing;
} P;

static pid_t DU;                    /* counting the home folder; its result stays for the next look */
static char HOME_SIZE[64];

/* ---- what the system says ---- */
static void read_user(void)
{
    struct passwd *pw = getpwuid(getuid());
    if (!pw)
        return;
    snprintf(P.login, sizeof P.login, "%s", pw->pw_name);
    snprintf(P.home, sizeof P.home, "%s", pw->pw_dir);
    snprintf(P.shell, sizeof P.shell, "%s", *pw->pw_shell ? pw->pw_shell : "/bin/sh");
    P.uid = pw->pw_uid;
    P.gid = pw->pw_gid;
    char all[600], *rest = all, *one;
    snprintf(all, sizeof all, "%s", pw->pw_gecos ? pw->pw_gecos : "");
    for (int i = 0; i < N_INFO; i++) {
        one = rest ? strsep(&rest, ",") : NULL;
        snprintf(P.info[i], sizeof P.info[0], "%.127s", one ? one : "");
    }
}

static int member(const struct group *g)
{
    for (char **m = g->gr_mem; m && *m; m++)
        if (!strcmp(*m, P.login))
            return 1;
    return 0;
}

/* the ones that say something to a person, and every other one the user is in */
static void read_groups(void)
{
    P.n_group = 0;
    setgrent();
    for (struct group *g; (g = getgrent()) && P.n_group < MAX_GROUPS;) {
        int known = 0, in = member(g), seen = 0;
        for (size_t i = 0; i < sizeof KNOWN / sizeof KNOWN[0]; i++)
            known |= !strcmp(KNOWN[i].name, g->gr_name);
        for (int i = 0; i < P.n_group; i++)
            seen |= !strcmp(P.group[i], g->gr_name);
        if (seen || g->gr_gid == P.gid || (!known && !in) || strlen(g->gr_name) >= sizeof P.group[0])
            continue;
        int at = P.n_group++;
        while (at && strcmp(P.group[at - 1], g->gr_name) > 0) {
            memcpy(P.group[at], P.group[at - 1], sizeof P.group[0]);
            P.in[at] = P.in[at - 1];
            at--;
        }
        snprintf(P.group[at], sizeof P.group[0], "%s", g->gr_name);
        P.in[at] = in;
    }
    endgrent();
}

static void read_shells(void)
{
    char l[200];
    P.n_shell = 0;
    FILE *f = fopen("/etc/shells", "re");
    while (f && fgets(l, sizeof l, f) && P.n_shell < MAX_SHELLS - 1) {
        sx_trim(l);
        int seen = *l != '/' || access(l, X_OK) != 0;
        for (int i = 0; i < P.n_shell; i++)
            seen |= !strcmp(P.shells[i], l);
        if (!seen)
            snprintf(P.shells[P.n_shell++], sizeof P.shells[0], "%.127s", l);
    }
    if (f)
        fclose(f);
    int there = 0;
    for (int i = 0; i < P.n_shell; i++)
        there |= !strcmp(P.shells[i], P.shell);
    if (!there)
        snprintf(P.shells[P.n_shell++], sizeof P.shells[0], "%s", P.shell);
    for (int i = 0; i < P.n_shell; i++)
        P.shell_name[i] = P.shells[i];
}

/* chage writes "Sep 22, 2026" with LC_ALL=C; here as 2026-09-22. 0: "never" and the like */
static int chage_day(const char *s, char out[16])
{
    struct tm t = { 0 };
    *out = 0;
    s += strspn(s, " \t");
    return strptime(s, "%b %d, %Y", &t) && strftime(out, 16, "%Y-%m-%d", &t);
}

static void read_expiry(void)
{
    char *argv[] = { "env", "LC_ALL=C", "chage", "-l", P.login, NULL }, *out = NULL, l[200];
    P.max_days = -1;
    *P.account = *P.last_change = 0;
    if (sx_run(argv, "", NULL, SX_RUN_QUIET, &out) == 0)
        for (const char *p = out; sx_next_line(&p, l, sizeof l);) {
            char *v = strchr(l, ':');
            if (!v)
                continue;
            if (!strncmp(l, "Last password change", 20))
                chage_day(v + 1, P.last_change);
            else if (!strncmp(l, "Account expires", 15))
                chage_day(v + 1, P.account);
            else if (!strncmp(l, "Maximum number of days", 22))
                P.max_days = atoi(v + 1);
        }
    sx_run_free(out);
}

/* ---- the picture ---- */
static void face_path(char *out, size_t n, const char *ext)
{
    char rel[120];
    snprintf(rel, sizeof rel, "slynx/faces/%s.%s", P.login, ext);
    sx_config_path(rel, out, n);
}

static void face_paint(SxWidget *w, SxCanvas *c)
{
    Face *f = (Face *) w;
    SxApp *a = w->win->app;
    if (f->im) {
        sx_image_draw(c, f->im, w->x, w->y, w->w, w->h);
        return;
    }
    XftFont *font = a->font_heading ? a->font_heading : a->font_bold;
    sx_rrect_border(c, &a->theme.surface, &a->theme.border, w->x, w->y, w->w, w->h, sx_line_px(a, a->theme.radius), 1);
    sx_text(c, font, &a->theme.dim, w->x + (w->w - sx_text_width(a, font, f->letter)) / 2, w->y + (w->h - sx_font_height(font)) / 2, f->letter);
}

static void face_size(SxWidget *w, int *width, int *height)
{
    *width = *height = 3 * sx_control_height(w->win->app) + 2 * sx_space(w->win->app, SX_ROW);
}

static void face_gone(SxWidget *w)
{
    sx_image_free(((Face *) w)->im);
}

static const SxClass FACE_CLASS = { .name = "face", .paint = face_paint, .size = face_size, .destroy = face_gone };

static void face_load(void)
{
    static const char *const EXT[] = { "png", "jpg" };
    Face *f = (Face *) P.face;
    char p[1100];
    int w, h;
    sx_image_free(f->im);
    f->im = NULL;
    for (int i = 0; i < 2 && !f->im; i++) {
        face_path(p, sizeof p, EXT[i]);
        if (access(p, R_OK) == 0) {
            face_size(P.face, &w, &h);
            f->im = sx_pic_load(P.face->win->app, p, w);
        }
    }
    const char *from = *P.info[0] ? P.info[0] : P.login;
    int n = 1;
    while ((from[n] & 0xc0) == 0x80 && n < 6)
        n++;
    snprintf(f->letter, sizeof f->letter, "%.*s", n, from);
    if (n == 1)
        f->letter[0] = (char) toupper((unsigned char) f->letter[0]);
    sx_widget_redraw(P.face);
}

/* the middle square of it, small, into both places */
static int face_set(const char *from)
{
    int w, h;
    uint32_t *px = sx_pic_pixels(from, 2048, &w, &h);
    if (!px)
        return 0;
    int side = w < h ? w : h, x0 = (w - side) / 2, y0 = (h - side) / 2;
    uint32_t *sq = malloc((size_t) side * (size_t) side * 4);
    for (int y = 0; sq && y < side; y++)
        memcpy(sq + (size_t) y * (size_t) side, px + (size_t) (y0 + y) * (size_t) w + x0, (size_t) side * 4);
    free(px);
    if (!sq)
        return 0;
    int sw = side, sh = side, ok = 1;
    sq = sx_pic_fit(sq, &sw, &sh, FACE);
    char at[2][1100], tmp[1200];
    face_path(at[0], sizeof at[0], "png");
    snprintf(at[1], sizeof at[1], "%s/.face", P.home);
    for (int i = 0; i < 2 && ok; i++) {
        sx_mkdirs_for(at[i], 0755);
        snprintf(tmp, sizeof tmp, "%.1099s.new-%d.png", at[i], (int) getpid());
        ok = sx_pic_save_png(tmp, sq, sw, sh, NULL, NULL, 0) && chmod(tmp, 0644) == 0 && rename(tmp, at[i]) == 0;
        if (!ok)
            unlink(tmp);
    }
    free(sq);
    return ok;
}

static int here(void) { return P.form && sys_form_is(P.form, P.token); }

static void chosen(SxApp *a, int code, const char *out, void *data)
{
    (void) a; (void) data;
    P.choosing = 0;
    char path[1100] = "", msg[1300];
    if (code == 0 && out)
        snprintf(path, sizeof path, "%.*s", (int) strcspn(out, "\n"), out);
    if (!*path || !here())
        return;
    if (face_set(path))
        snprintf(msg, sizeof msg, "%s", _("Picture saved."));
    else
        snprintf(msg, sizeof msg, _("%s can't be read as a picture."), path);
    face_load();
    sys_status(msg);
}

static void on_choose(SxWidget *w, void *data)
{
    (void) data;
    const char *h = getenv("HOME");
    char *argv[] = { "millersx", "--choose", "file", (char *) (h ? h : "/"), NULL };
    if (!P.choosing && sx_run_async(w->win->app, argv, NULL, NULL, SX_RUN_QUIET, chosen, NULL) >= 0)
        P.choosing = 1;
}

static void on_paint(SxWidget *w, void *data)
{
    (void) w; (void) data;
    if (!sx_in_path("slynxart")) {
        sys_status(_("slynxart isn't installed."));
        return;
    }
    char *argv[] = { "slynxart", NULL };
    sys_spawn(argv);
    sys_status(_("Paint & save the picture in slynxart, then Choose…"));
}

static void on_remove(SxWidget *w, void *data)
{
    (void) w; (void) data;
    char p[1100];
    static const char *const EXT[] = { "png", "jpg" };
    int any = 0;
    for (int i = 0; i < 2; i++) {
        face_path(p, sizeof p, EXT[i]);
        any |= access(p, F_OK) == 0 && sx_trash(p) == 0;
    }
    snprintf(p, sizeof p, "%s/.face", P.home);
    any |= access(p, F_OK) == 0 && sx_trash(p) == 0;
    face_load();
    sys_status(any ? _("Picture in the trash.") : _("There is no picture."));
}

/* ---- your own password: name, phones, shell ---- */
static void show(void);
enum { JOB_INFO = 1, JOB_SHELL };

/* its last line, without the prompt chfn writes before it */
static void its_words(const char *out, char *msg, size_t n)
{
    char l[300], last[300] = "";
    for (const char *p = out ? out : ""; sx_next_line(&p, l, sizeof l);)
        if (*sx_trim(l))
            snprintf(last, sizeof last, "%s", l);
    char *t = last;
    if (!strncmp(t, "Password: ", 10))
        t += 10;
    snprintf(msg, n, _("Not changed: %s"), *t ? t : _("no reason given"));
}

static void own_done(SxApp *a, int code, const char *out, void *data)
{
    (void) a;
    int job = (int) (long) data;
    char msg[400];
    P.busy = 0;
    if (code == 0)
        snprintf(msg, sizeof msg, "%s", job == JOB_SHELL ? _("Shell changed, from the next login on.") : _("Saved."));
    else
        its_words(out, msg, sizeof msg);
    if (!here())
        return;
    read_user();
    show();
    sys_status(msg);
}

/* chfn's letters: shadow's (-r room, -w work phone) or util-linux's (-o office, -p office phone) */
static const char *const *letters(void)
{
    static const char *const SHADOW[N_INFO] = { "-f", "-r", "-w", "-h" }, *const LINUX[N_INFO] = { "-f", "-o", "-p", "-h" };
    static int which;
    if (!which) {
        char *argv[] = { "chfn", "--help", NULL }, *out = NULL;
        sx_run(argv, "", NULL, SX_RUN_STDERR, &out);
        which = out && strstr(out, "--office") ? 2 : 1;
        sx_run_free(out);
    }
    return which == 2 ? LINUX : SHADOW;
}

static void own_password(int button, const char *text, int ticked, void *data)
{
    (void) ticked;
    int job = (int) (long) data, n = 0;
    if (!here())
        return;
    if (button != 1 || !text || !*text) {
        show();                         /* the shell's list back to the one there is */
        return;
    }
    char *argv[4 + 2 * N_INFO], in[300];
    static char val[N_INFO][128];
    snprintf(in, sizeof in, "%s\n", text);
    if (job == JOB_SHELL) {
        int k = sx_dropdown_get(P.sh);
        if (k < 0 || k >= P.n_shell)
            return;
        argv[n++] = "chsh", argv[n++] = "-s", argv[n++] = P.shells[k];
    } else {
        argv[n++] = "chfn";
        for (int i = 0; i < N_INFO; i++) {
            snprintf(val[i], sizeof val[0], "%.127s", sx_entry_get(P.f[i]));
            if (strcmp(val[i], P.info[i]))      /* only what changed: some systems allow only a part of them */
                argv[n++] = (char *) letters()[i], argv[n++] = val[i];
        }
    }
    argv[n] = NULL;
    if (sx_run_async(sys_app(), argv, in, NULL, SX_RUN_STDERR, own_done, data) >= 0) {
        P.busy = 1;
        sys_status(_("One moment …"));
    }
    explicit_bzero(in, sizeof in);
}

static void ask_own(int job)
{
    static const char *const B[] = { N_("Cancel"), N_("OK") };
    const char *b[] = { _(B[0]), _(B[1]) };
    SxAskOpts o = { .value = "", .secret = 1 };
    sx_ask_full(sys_app(), form_window(P.form), _("Your password"), job == JOB_SHELL ? _("To change your shell.") : _("To change your name & numbers."),
                b, 2, &o, own_password, (void *) (long) job);
}

static void on_save(SxWidget *w, void *data)
{
    (void) w; (void) data;
    int any = 0;
    for (int i = 0; i < N_INFO; i++) {
        const char *v = sx_entry_get(P.f[i]);
        any |= strcmp(v, P.info[i]) != 0;
        for (const char *c = v; *c; c++)
            if (strchr(",:=", *c) || (unsigned char) *c < ' ') {
                sys_status(_("No comma, colon or = in these fields: they separate them in /etc/passwd."));
                return;
            }
    }
    if (!any)
        sys_status(_("Nothing changed."));
    else if (!P.busy)
        ask_own(JOB_INFO);
}

static void on_shell(SxWidget *w, void *data)
{
    (void) data;
    int k = sx_dropdown_get(w);
    if (k >= 0 && k < P.n_shell && strcmp(P.shells[k], P.shell) && !P.busy)
        ask_own(JOB_SHELL);
}

static void on_password(SxWidget *w, void *data)
{
    (void) w; (void) data;
    char *argv[] = { "sh", "-c", "passwd; echo; printf '%s' \"$1\"; read _", "sh", (char *) _("Enter closes this window"), NULL };
    sx_spawn_terminal(argv, NULL);
}

/* ---- root's password: groups, expiry ---- */
static void root_done(SxApp *a, int code, const char *out, void *data)
{
    (void) a; (void) data;
    char msg[400];
    P.busy = 0;
    sys_root_said(code, code ? out ? out : "" : "", data ? _("Groups changed, from the next login on") : _("Saved"), _("Not changed"), msg, sizeof msg);
    if (!here())
        return;
    read_groups();
    read_expiry();
    show();
    if (!code && !data && P.max_days > 0 && P.max_days < 9999 && *P.last_change) {     /* older than that already? */
        struct tm t = { 0 };
        if (strptime(P.last_change, "%Y-%m-%d", &t) && mktime(&t) + (time_t) P.max_days * 86400 < time(NULL))
            snprintf(msg, sizeof msg, "%s", _("Saved. Your password is older than that: the next login asks for a new one."));
    }
    sys_status(msg);
}

static void root_job(const char *const args[], int groups)
{
    if (P.busy)
        return;
    if (sys_root(args, NULL, root_done, (void *) (long) groups) > 0) {
        P.busy = 1;
        sys_status(_("Root password needed …"));
    } else
        show();
}

static int admin(const char *g) { return !strcmp(g, "wheel") || !strcmp(g, "sudo"); }

static void groups_go(void)
{
    static char change[MAX_GROUPS][48];
    const char *args[MAX_GROUPS + 2] = { "user-groups" };
    int n = 1;
    for (int i = 0; i < P.n_group; i++) {
        int on = sx_check_get(P.g[i]);
        if (on != P.in[i]) {
            snprintf(change[n], sizeof change[0], "%c%s", on ? '+' : '-', P.group[i]);
            args[n] = change[n], n++;
        }
    }
    args[n] = NULL;
    if (n == 1)
        sys_status(_("Nothing changed."));
    else
        root_job(args, 1);
}

static void admin_answer(int button, void *data)
{
    (void) data;
    if (!here())
        return;
    if (button == 1)
        groups_go();
    else
        show();
}

static void on_groups(SxWidget *w, void *data)
{
    (void) w; (void) data;
    for (int i = 0; i < P.n_group; i++)
        if (admin(P.group[i]) && P.in[i] && !sx_check_get(P.g[i])) {
            char t[300];
            const char *b[] = { _("Cancel"), _("Leave the group") };
            snprintf(t, sizeof t, _("Without %s you may no longer become root with your own password, for example through sudo."), P.group[i]);
            sx_ask(sys_app(), form_window(P.form), _("Leave the administrators?"), t, b, 2, admin_answer, NULL);
            return;
        }
    groups_go();
}

static const int DAYS[] = { 99999, 365, 180, 90 };
static const char *const DAYS_N[] = { N_("never"), N_("after a year"), N_("after 180 days"), N_("after 90 days") };

static void on_days(SxWidget *w, void *data)
{
    (void) data;
    char d[16];
    int k = sx_dropdown_get(w);
    if (k < 0 || k > 3 || DAYS[k] == P.max_days || (!k && P.max_days >= 9999))
        return;
    snprintf(d, sizeof d, "%d", DAYS[k]);
    const char *args[] = { "user-expiry", "password", k ? d : "never", NULL };
    root_job(args, 0);
}

static void on_account(SxWidget *w, void *data)
{
    (void) data;
    char v[32];
    struct tm t = { 0 };
    snprintf(v, sizeof v, "%.31s", sx_entry_get(w));
    sx_trim(v);
    if (!strcmp(v, P.account))
        return;
    char *end = *v ? strptime(v, "%Y-%m-%d", &t) : v;
    if (!end || *end || (*v && mktime(&t) < time(NULL))) {
        sys_status(_("A day after today, as 2027-12-31; empty: never."));
        return;
    }
    const char *args[] = { "user-expiry", "account", *v ? v : "never", NULL };
    root_job(args, 0);
}

/* ---- the home folder's size, in the background ---- */
static void du_done(SxApp *a, int code, const char *out, void *data)
{
    (void) a; (void) code; (void) data;
    long long b = out ? atoll(out) : 0;
    DU = 0;
    if (b > 0)
        sys_bytes(b, HOME_SIZE, sizeof HOME_SIZE);
    if (here())
        show();
}

/* ---- the page ---- */
static void show(void)
{
    char t[700];
    for (int i = 0; i < N_INFO; i++)
        sx_entry_set(P.f[i], P.info[i]);
    for (int i = 0; i < P.n_shell; i++)
        if (!strcmp(P.shells[i], P.shell))
            sx_dropdown_set(P.sh, i);
    snprintf(t, sizeof t, "%s   ·   %s", *HOME_SIZE ? HOME_SIZE : "…", P.home);
    sx_label_set(P.size, t);
    if (*P.last_change)
        snprintf(t, sizeof t, _("changed on %s"), P.last_change);
    else
        snprintf(t, sizeof t, "%s", _("not told"));
    sx_label_set(P.changed, t);
    int at = 0;
    for (int i = 0; i < 4; i++)
        if (P.max_days == DAYS[i])
            at = i;
    static char own[40];
    const char *names[5];
    for (int i = 0; i < 4; i++)
        names[i] = _(DAYS_N[i]);
    int n = 4;
    if (!at && P.max_days > 0 && P.max_days < 9999) {       /* another number, set elsewhere */
        snprintf(own, sizeof own, _("after %d days"), P.max_days);
        names[n] = own;
        at = n++;
    }
    sx_dropdown_set_items(P.pw_max, names, n, at);
    sx_entry_set(P.acc, P.account);
    for (int i = 0; i < P.n_group; i++)
        if (P.g[i])
            sx_check_set(P.g[i], P.in[i]);
}

static void last_logins(void)
{
    char *argv[] = { "last", "-n", "5", "-w", P.login, NULL }, *out = NULL, l[300];
    int n = 0;
    if (sx_run(argv, "", NULL, SX_RUN_QUIET, &out) == 0)
        for (const char *p = out; n < LAST && sx_next_line(&p, l, sizeof l) && *sx_trim(l);) {
            const char *t = l + strcspn(l, " ");        /* without the name, one space for many */
            char s[300];
            size_t k = 0;
            for (t += strspn(t, " "); *t && k + 1 < sizeof s; t++)
                if (*t != ' ' || t[1] != ' ')
                    s[k++] = *t;
            s[k] = 0;
            sx_label_set(P.last[n++], s);
        }
    if (!n)
        sx_label_set(P.last[0], _("not told"));
    sx_run_free(out);
}

static void build(SysForm *f)
{
    SxWindow *win = form_window(f);
    static const char *const INFO[N_INFO] = { N_("Full name"), N_("Room"), N_("Work phone"), N_("Home phone") };
    memset(&P, 0, sizeof P);
    P.form = f;
    P.token = form_token(f);
    read_user();
    read_groups();
    read_shells();

    Face *face = calloc(1, sizeof *face);
    face->base.cls = &FACE_CLASS;
    face->base.visible = 1;
    sx_window_add(win, &face->base);
    P.face = &face->base;
    SxWidget *b[] = { sx_button_new(win, _("Choose…"), SX_BUTTON_NORMAL), sx_button_new(win, _("Paint…"), SX_BUTTON_NORMAL),
                      sx_button_new(win, _("Remove"), SX_BUTTON_NORMAL) };
    sx_widget_on_change(b[0], on_choose, NULL);
    sx_widget_on_change(b[1], on_paint, NULL);
    sx_widget_on_change(b[2], on_remove, NULL);
    form_heading(f, N_("Picture"));
    form_beside(f, P.face, b, 3);
    form_text(f, N_("For AIchatSX & login screens (~/.face)"));

    form_heading(f, N_("Name"));
    for (int i = 0; i < N_INFO; i++) {
        P.f[i] = sx_entry_new(win, "", NULL);
        sx_entry_chars(P.f[i], 28);
        form_row(f, INFO[i], P.f[i]);
    }
    P.save = sx_button_new(win, _("Save"), SX_BUTTON_NORMAL);
    sx_widget_on_change(P.save, on_save, NULL);
    form_row(f, NULL, P.save);
    form_text(f, N_("Readable by every program & user on this PC"));

    form_heading(f, N_("Login"));
    char t[200];
    form_row(f, N_("Login name"), sx_label_new(win, P.login, SX_LABEL_NORMAL));
    struct group *g = getgrgid(P.gid);
    snprintf(t, sizeof t, "%u   ·   %s %s", (unsigned) P.uid, _("primary group"), g ? g->gr_name : "?");
    form_row(f, N_("User ID"), sx_label_new(win, t, SX_LABEL_NORMAL));
    P.size = sx_label_new(win, "", SX_LABEL_NORMAL);
    form_row(f, N_("Home"), P.size);
    P.sh = sx_dropdown_new(win, P.shell_name, P.n_shell, 0);
    sx_widget_on_change(P.sh, on_shell, NULL);
    form_row(f, N_("Shell"), P.sh);
    P.changed = sx_label_new(win, "", SX_LABEL_DIM);
    SxWidget *change = sx_button_new(win, _("Change…"), SX_BUTTON_NORMAL);
    sx_widget_on_change(change, on_password, NULL);
    SxWidget *pl[] = { change, P.changed };
    form_line(f, N_("Password"), pl, 2);
    P.pw_max = sx_dropdown_new(win, DAYS_N, 4, 0);
    sx_widget_on_change(P.pw_max, on_days, NULL);
    form_row(f, N_("Password expires"), P.pw_max);
    P.acc = sx_entry_new(win, "", _("never (or 2027-12-31)"));
    sx_entry_chars(P.acc, 20);
    sx_widget_on_change(P.acc, on_account, NULL);
    form_row(f, N_("Account expires"), P.acc);
    form_heading(f, N_("Last logins"));
    for (int i = 0; i < LAST; i++) {
        P.last[i] = sx_label_new(win, "", SX_LABEL_NORMAL);
        form_wide(f, P.last[i]);
    }

    form_column(f, 1);
    form_heading(f, N_("Groups"));
    for (int i = 0; i < P.n_group; i++) {
        const char *what = NULL;
        for (size_t k = 0; k < sizeof KNOWN / sizeof KNOWN[0]; k++)
            if (!strcmp(KNOWN[k].name, P.group[i]))
                what = KNOWN[k].what;
        snprintf(t, sizeof t, "%s%s%s", P.group[i], what ? ": " : "", what ? sx_tr(what) : "");
        P.g[i] = sx_check_new(win, t, P.in[i]);
        form_wide(f, P.g[i]);
    }
    P.g_save = sx_button_new(win, _("Save"), SX_BUTTON_NORMAL);
    sx_widget_on_change(P.g_save, on_groups, NULL);
    form_line_left(f, &P.g_save, 1);
    form_text(f, N_("Takes effect at the next login. Groups of system services aren't listed"));
    form_column(f, 0);
}

static void load(SysForm *f)
{
    (void) f;
    read_expiry();
    face_load();
    last_logins();
    show();
    if (!DU && !*HOME_SIZE) {
        char *argv[] = { "nice", "-n", "19", "du", "-sxB1", P.home, NULL };
        DU = sx_run_async(sys_app(), argv, "", NULL, SX_RUN_QUIET, du_done, NULL);
        if (DU < 0)
            DU = 0;
    }
}

const SysPage page_user = {
    .area = N_("System"), .name = N_("User"), .id = "system/user",
    .words = "user account name login password passwd groups wheel netdev shell bash picture avatar face phone expiry home id",
    .about = "Who is logged in: picture, name, groups, password.",
    .build = build, .load = load,
};
