/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* Security → Updates: what `slackpkg upgrade-all` would bring (../upd.c reads slackpkg's own files),
 * security fixes first, then the rest, then what your blacklist holds back. Choosing one shows its
 * ChangeLog entry. Refresh fetches the list anew (slackpkg update, through slynx-roothelper and
 * pkexec); installing stays yours (slackpkg in your root shell), the page only looks.
 *
 * On another system (/etc/os-release: not Slackware) slynx doesn't look for updates itself (just
 * the distro's normal update window): the page names the system and opens
 * its own updater (GNOME Software, Discover, Update Manager, Pamac …), or, with none installed, a
 * terminal with its usual command (apt, dnf, pacman, zypper …), which asks for the password there. */
#define _GNU_SOURCE                     /* strverscmp */
#include "../sys.h"
#include "../upd.h"
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

enum { G_PICKED = 1, G_NONE, G_SLACK, G_OTHER };

static struct {
    SysForm *form;
    unsigned token;             /* form_token: still this page? (sys_form_is) */
    Upd *all;
    int n, picked;
    int idx[UPD_MAX], n_shown;
    char (*text)[700];
    const char *rows[UPD_MAX];
    SxWidget *head, *search, *refresh, *list, *name, *what, *log;
    long long stamp;            /* upd_stamp when read: back in the window, read again if it moved */
} P;

static pid_t JOB;                       /* the refresh running (its group), 0 none */

/* ---- another system: its own updater ---- */
static struct {
    char id[64], like[128], pretty[128];
    int slackware;
    const char *gui, *gui_name;         /* a graphical updater found, NULL none */
    const char *const *gui_argv;
    const char *cmd;                    /* else: the usual command, in a terminal */
    SxWidget *open;
} OS;

static void os_read(void)
{
    memset(&OS, 0, sizeof OS);
    FILE *f = fopen("/etc/os-release", "r");
    char l[300];
    while (f && fgets(l, sizeof l, f)) {
        l[strcspn(l, "\n")] = 0;
        char *v = strchr(l, '=');
        if (!v)
            continue;
        *v++ = 0;
        if (*v == '"') {
            v++;
            v[strcspn(v, "\"")] = 0;
        }
        if (!strcmp(l, "ID"))
            snprintf(OS.id, sizeof OS.id, "%s", v);
        else if (!strcmp(l, "ID_LIKE"))
            snprintf(OS.like, sizeof OS.like, "%s", v);
        else if (!strcmp(l, "PRETTY_NAME"))
            snprintf(OS.pretty, sizeof OS.pretty, "%s", v);
    }
    if (f)
        fclose(f);
    OS.slackware = !strcmp(OS.id, "slackware") || (!*OS.id && access("/usr/sbin/slackpkg", X_OK) == 0);
    if (OS.slackware)
        return;
    static const char *const GNOME[] = { "gnome-software", "--mode=updates", NULL };
    static const char *const DISCOVER[] = { "plasma-discover", "--mode", "update", NULL };
    static const char *const MINT[] = { "mintupdate", NULL };
    static const char *const UBUNTU[] = { "update-manager", NULL };
    static const char *const PAMAC[] = { "pamac-manager", "--updates", NULL };
    static const char *const DNFD[] = { "dnfdragora", NULL };
    static const char *const GPK[] = { "gpk-update-viewer", NULL };
    static const struct { const char *const *argv; const char *name; } GUI[] = {
        { MINT, "Update Manager" }, { UBUNTU, "Software Updater" }, { PAMAC, "Pamac" }, { DISCOVER, "Discover" },
        { GNOME, "GNOME Software" }, { DNFD, "dnfdragora" }, { GPK, "Package Updater" },
    };
    for (size_t i = 0; i < sizeof GUI / sizeof GUI[0] && !OS.gui; i++)
        if (sx_in_path(GUI[i].argv[0])) {
            OS.gui = GUI[i].argv[0];
            OS.gui_name = GUI[i].name;
            OS.gui_argv = GUI[i].argv;
        }
    static const struct { const char *family, *cmd; } CMD[] = {
        { "debian", "sudo apt update && sudo apt upgrade" }, { "ubuntu", "sudo apt update && sudo apt upgrade" },
        { "fedora", "sudo dnf upgrade" }, { "rhel", "sudo dnf upgrade" }, { "centos", "sudo dnf upgrade" },
        { "arch", "sudo pacman -Syu" }, { "suse", "sudo zypper update" }, { "opensuse", "sudo zypper update" },
        { "void", "sudo xbps-install -Su" }, { "alpine", "sudo apk upgrade" },
        { "gentoo", "sudo emerge --ask --update --deep --newuse @world" },
    };
    for (size_t i = 0; i < sizeof CMD / sizeof CMD[0] && !OS.cmd; i++)
        if (!strcmp(OS.id, CMD[i].family) || strstr(OS.like, CMD[i].family))
            OS.cmd = CMD[i].cmd;
}

static void on_open_updater(SxWidget *w, void *d)
{
    (void) w; (void) d;
    if (OS.gui) {
        sys_spawn((char **) OS.gui_argv);
    } else if (OS.cmd) {
        char *argv[] = { "slynxterm", "--hold", "-e", "sh", "-c", (char *) OS.cmd, NULL };
        sys_spawn(argv);
    }
}

/* security fixes, then the rest, then the held ones; by name within */
static int order(const void *a, const void *b)
{
    const Upd *x = a, *y = b;
    /* new ones first, your SlackBuilds (newer ones first), the blacklisted (yours to do), security
     * fixes, the rest */
    int kx = x->isnew ? 0 : x->sbo ? x->sbo : x->held ? 4 : x->security ? 5 : 6;
    int ky = y->isnew ? 0 : y->sbo ? y->sbo : y->held ? 4 : y->security ? 5 : 6;
    return kx != ky ? kx - ky : strcmp(x->name, y->name);
}

/* sorted by a column's name (the list's names row): 0 as above, else name, version, source, words */
static int SORT_COL, SORT_DESC;

static void version_of(const char *full, const char *name, char *out, size_t n);

static int by_column(const void *a, const void *b)
{
    const Upd *x = a, *y = b;
    int r = 0;
    if (SORT_COL == 1)
        r = strcasecmp(x->name, y->name);
    else if (SORT_COL == 2) {
        char vx[96], vy[96];
        version_of(x->have, x->name, vx, sizeof vx);
        version_of(y->have, y->name, vy, sizeof vy);
        r = strverscmp(vx, vy);
    } else if (SORT_COL == 3)
        r = strcmp(x->repo, y->repo);
    else if (SORT_COL == 4)
        r = strcasecmp(x->desc, y->desc);
    if (SORT_DESC)
        r = -r;                         /* the other way: that column only */
    return r ? r : order(a, b);
}

/* "openssl-3.5.2-x86_64-1" → "3.5.2" */
static void version_of(const char *full, const char *name, char *out, size_t n)
{
    const char *v = full + strlen(name);
    if (*v == '-')
        v++;
    snprintf(out, n, "%s", v);
    char *d = strrchr(out, '-');
    if (d) {
        *d = 0;                     /* build */
        d = strrchr(out, '-');
        if (d)
            *d = 0;                 /* arch */
    }
}

static void filter(void)
{
    const char *q = sx_entry_get(P.search);
    P.n_shown = 0;
    int sel = -1;
    for (int i = 0; i < P.n; i++) {
        Upd *u = &P.all[i];
        if (*q && !sx_fold_contains(u->name, q) && !sx_fold_contains(u->repo, q))
            continue;
        char a[96], b[96];
        if (u->isnew)
            a[0] = 0;                   /* nothing installed */
        else
            version_of(u->have, u->name, a, sizeof a);
        version_of(u->get, u->name, b, sizeof b);
        char vers[220];
        if (u->sbo == 2)
            snprintf(vers, sizeof vers, "%s", a);           /* as it is there */
        else if (u->sbo == 3)
            snprintf(vers, sizeof vers, _("%s · not in %s"), a, u->repo);
        else
            snprintf(vers, sizeof vers, "%s → %s", a, b);
        /* the description's start: its first 30 characters */
        char d[160];
        size_t at = 0;
        for (int chars = 0; u->desc[at] && chars < 30; chars++)
            for (at++; (u->desc[at] & 0xC0) == 0x80; at++)
                ;
        snprintf(d, sizeof d, "%.*s%s", (int) at, u->desc, u->desc[at] ? "…" : "");
        snprintf(P.text[P.n_shown], sizeof P.text[0], "%s\t%s\t%s\t%s%s\t%s",
                 u->isnew ? _("new") : u->sbo ? "SBo" : u->security ? "   " : "",     /* a security fix: the sign */
                 u->name, vers, u->sbo == 3 ? "" : u->repo, u->held ? _(" · blacklisted") : "", d);
        P.rows[P.n_shown] = P.text[P.n_shown];
        P.idx[P.n_shown] = i;
        if (i == P.picked)
            sel = P.n_shown;
        P.n_shown++;
    }
    sx_list_set_items(P.list, P.rows, P.n_shown, sel);
    /* ⓘ: the ChangeLog in a window by the row; a blacklisted one also ⤓: its file into Downloads */
    /* ⓘ always last, so it's one column; ⤓ or › before it */
    static const char *const ICON[] = { "dialog-information" }, *const TIP[] = { N_("Its ChangeLog") };
    static const char *const DICON[] = { "folder-download", "dialog-information" },
                             *const DTIP[] = { N_("Download it into Downloads"), N_("Its ChangeLog") };
    static const char *const SICON[] = { "dialog-information" }, *const STIP[] = { N_("Its README") };
    static const char *const UICON[] = { "media-playback-start", "dialog-information" },
                             *const UTIP[] = { N_("Update (sbopkg -i)"), N_("Its README") },
                             *const TTIP[] = { N_("Update (sboupgrade)"), N_("Its README") };
    for (int k = 0; k < P.n_shown; k++) {
        Upd *u = &P.all[P.idx[k]];
        if (u->sbo == 3)
            ;                           /* not in the repository: nothing to show */
        else if (u->sbo == 1)
            sx_list_row_actions(P.list, k, UICON, u->sbo_tool == UPD_SBOTOOLS ? TTIP : UTIP, 2);
        else if (u->sbo)
            sx_list_row_actions(P.list, k, SICON, STIP, 1);
        else if (u->held)
            sx_list_row_actions(P.list, k, DICON, DTIP, 2);
        else
            sx_list_row_actions(P.list, k, ICON, TIP, 1);
        if (P.all[P.idx[k]].security && !P.all[P.idx[k]].isnew)
            sx_list_row_mark(P.list, k, SX_MARK_WARN);
    }
}

/* ---- Download: a blacklisted package's file from slackpkg's mirror into Downloads, checked
 * against slackpkg's CHECKSUMS.md5; one after the other. Installing stays yours (upgradepkg) ---- */
static struct {
    struct {
        char file[200], url[800], md5[40];
    } q[64];
    int n, at, ok;
    pid_t pid;
    char dir[1100], part[1400];
} DL;

static void downloads_dir(char *out, size_t n)
{
    const char *h = getenv("HOME");
    snprintf(out, n, "%s/Downloads", h ? h : ".");
    char p[700], l[500];
    const char *x = getenv("XDG_CONFIG_HOME");
    snprintf(p, sizeof p, "%s/user-dirs.dirs", x && *x ? x : "");
    if (!x || !*x)
        snprintf(p, sizeof p, "%s/.config/user-dirs.dirs", h ? h : ".");
    FILE *f = fopen(p, "r");
    while (f && fgets(l, sizeof l, f)) {    /* XDG_DOWNLOAD_DIR="$HOME/Downloads" */
        if (strncmp(l, "XDG_DOWNLOAD_DIR=\"", 18))
            continue;
        char *v = l + 18;
        v[strcspn(v, "\"")] = 0;
        if (!strncmp(v, "$HOME", 5))
            snprintf(out, n, "%s%s", h ? h : "", v + 5);
        else if (*v == '/')
            snprintf(out, n, "%s", v);
        break;
    }
    if (f)
        fclose(f);
}

static void dl_next(void);

static void dl_done(SxApp *app, int code, const char *out, void *data)
{
    (void) app; (void) data;
    DL.pid = 0;
    char msg[500], final[1400];
    const char *file = DL.q[DL.at].file;
    snprintf(final, sizeof final, "%s/%s", DL.dir, file);
    char got[40] = "";
    if (code == 0 && out)
        sscanf(out, "%32s", got);
    if (code != 0) {
        unlink(DL.part);
        snprintf(msg, sizeof msg, _("Couldn't download %s."), file);
    } else if (*DL.q[DL.at].md5 && strcmp(got, DL.q[DL.at].md5)) {
        unlink(DL.part);
        snprintf(msg, sizeof msg, _("%s: the checksum doesn't match, not kept."), file);
    } else if (rename(DL.part, final) != 0) {
        unlink(DL.part);
        snprintf(msg, sizeof msg, _("Couldn't put %s into %s."), file, DL.dir);
    } else {
        DL.ok++;
        snprintf(msg, sizeof msg, *DL.q[DL.at].md5 ? _("%s in Downloads, checksum OK.") : _("%s in Downloads (no checksum listed)."),
                 file);
    }
    DL.at++;
    if (DL.at < DL.n) {
        dl_next();
        return;
    }
    if (DL.n > 1)
        snprintf(msg, sizeof msg, _("%d of %d in Downloads, checksums OK."), DL.ok, DL.n);
    sys_status(msg);
    DL.n = 0;
}

static void dl_next(void)
{
    char msg[300];
    snprintf(DL.part, sizeof DL.part, "%s/%s.part", DL.dir, DL.q[DL.at].file);
    char *argv[] = { "sh", "-c", "curl -fsSL --proto =https,http,ftp -A slynx -o \"$1\" \"$2\" && md5sum \"$1\"", "sh",
                     DL.part, DL.q[DL.at].url, NULL };
    DL.pid = sx_run_async(sys_app(), argv, NULL, NULL, SX_RUN_STDERR, dl_done, NULL);
    if (DL.pid < 0) {
        DL.pid = 0;
        sys_status(_("curl isn't there."));
        DL.n = 0;
        return;
    }
    if (DL.n > 1)
        snprintf(msg, sizeof msg, _("Downloading %d of %d: %s …"), DL.at + 1, DL.n, DL.q[DL.at].file);
    else
        snprintf(msg, sizeof msg, _("Downloading %s …"), DL.q[DL.at].file);
    sys_status(msg);
}

/* these packages (P.all's), queued and started */
static void dl_start(const int *which, int n)
{
    if (DL.n) {
        sys_status(_("Still downloading: a moment."));
        return;
    }
    downloads_dir(DL.dir, sizeof DL.dir);
    DL.at = DL.ok = 0;
    for (int i = 0; i < n && DL.n < 64; i++) {
        Upd *u = &P.all[which[i]];
        char file[200];
        snprintf(file, sizeof file, "%s.%s", u->get, u->ext);
        int twice = 0;                  /* two kernels installed, one new one: fetched once */
        for (int k = 0; k < DL.n; k++)
            twice |= !strcmp(DL.q[k].file, file);
        if (twice || !upd_url(u, DL.q[DL.n].url, sizeof DL.q[0].url))
            continue;
        snprintf(DL.q[DL.n].file, sizeof DL.q[0].file, "%s", file);
        upd_md5(u, DL.q[DL.n].md5, sizeof DL.q[0].md5);
        DL.n++;
    }
    if (!DL.n) {
        sys_status(_("No mirror to download from (slackpkg's is local, or not set)."));
        return;
    }
    dl_next();
}


/* the chosen one's ChangeLog, in a window by its row */
static void show_picked(void)
{
    if (P.picked < 0 || P.picked >= P.n)
        return;
    Upd *u = &P.all[P.picked];
    static char log[4096], text[5000];
    if (u->sbo) {
        upd_sbo_readme(u, log, sizeof log);
        snprintf(text, sizeof text, "%s  →  %s   (%s, %s)\n\n%s", u->have, u->get, u->repo, u->path,
                 *log ? log : _("No README."));
        sys_info_window(u->name, text);
        return;
    }
    upd_changelog(u->get, log, sizeof log);
    snprintf(text, sizeof text, "%s  →  %s   (%s)%s%s\n\n%s", u->have, u->get, u->repo,
             u->security ? _("   ·   a security fix") : "", u->held ? _("   ·   blacklisted") : "",
             *log ? log : _("No ChangeLog entry for it here (packages from other repositories have their own)."));
    sys_info_window(u->name, text);
}

static void on_action(SxWidget *w, int row, int act, void *d)
{
    (void) w; (void) d;
    if (row < 0 || row >= P.n_shown)
        return;
    P.picked = P.idx[row];
    Upd *u = &P.all[P.picked];
    int first_of_two = act == 0 && (u->held || u->sbo == 1);   /* ⤓ or ›; ⓘ is the last */
    if (first_of_two && u->sbo == 1) {  /* sbopkg or sbotools updates it, as root, where you see it */
        for (const char *c = u->name; *c; c++)
            if (!((*c >= 'a' && *c <= 'z') || (*c >= 'A' && *c <= 'Z') || (*c >= '0' && *c <= '9') || strchr("._+-", *c)))
                return;
        char cmd[200];
        snprintf(cmd, sizeof cmd, u->sbo_tool == UPD_SBOTOOLS ? "sboupgrade %s" : "sbopkg -i %s", u->name);
        char *argv[] = { "slynxterm", "--hold", "-e", "su", "-c", cmd, NULL };
        sys_spawn(argv);
    } else if (first_of_two) {
        dl_start(&P.picked, 1);
    } else {
        show_picked();
    }
}

static void reload(void)
{
    form_show_group(P.form, G_SLACK, OS.slackware);
    form_show_group(P.form, G_OTHER, !OS.slackware);
    if (!OS.slackware) {
        form_show_group(P.form, G_NONE, 0);
        return;
    }
    if (!P.all)
        P.all = calloc(UPD_MAX, sizeof *P.all);
    time_t t = 0;
    int ok = upd_list(P.all, UPD_MAX, &P.n, &t);
    char sbo_about[200] = "";
    /* the SlackBuilds on their own too: someone with sbopkg or sbotools and no slackpkg list (brobr) */
    int sbo = upd_sbo(P.all, UPD_MAX, &P.n, sbo_about, sizeof sbo_about);
    P.stamp = upd_stamp();
    form_show_group(P.form, G_NONE, !ok && !sbo);
    qsort(P.all, (size_t) P.n, sizeof *P.all, SORT_COL > 0 || SORT_DESC ? by_column : order);
    int sec = 0, held = 0, fresh = 0, sbo_kept = 0;
    for (int i = 0; i < P.n; i++) {
        sec += P.all[i].security && !P.all[i].held;
        held += P.all[i].held;
        fresh += P.all[i].isnew && !P.all[i].held;
        sbo_kept += P.all[i].sbo >= 2;  /* shown, not an update */
    }
    int ups = P.n - held - fresh - sbo_kept;
    char when[64] = "", head[600], more[120] = "";
    if (t)
        strftime(when, sizeof when, "%e %b %Y, %H:%M", localtime(&t));
    if (fresh)
        snprintf(more, sizeof more, ngettext(", %d new package", ", %d new packages", (unsigned long) fresh), fresh);
    if (!ok && !sbo)
        snprintf(head, sizeof head, "%s", _("slackpkg has no list here."));
    else if (!ok && ups)                /* only the SlackBuilds */
        snprintf(head, sizeof head, ngettext("%d SlackBuild to update.", "%d SlackBuilds to update.",
                                             (unsigned long) ups), ups);
    else if (!ok && sbo == 1)
        snprintf(head, sizeof head, "%s", _("Your SlackBuilds are up to date."));
    else if (!ok)                       /* a copy that's empty: nothing compared, the line under it says so */
        snprintf(head, sizeof head, "%s", _("slackpkg has no list here."));
    else if (!ups && !fresh)
        snprintf(head, sizeof head, _("Up to date%s.   List from %s"), held ? _(" (but for the blacklisted)") : "",
                 when);
    else
        snprintf(head, sizeof head, ngettext("%d update, %d of them security fixes%s%s.   List from %s",
                                             "%d updates, %d of them security fixes%s%s.   List from %s",
                                             (unsigned long) ups), ups,
                 sec, more, held ? _(", plus the blacklisted") : "", when);
    if (*sbo_about) {                   /* what the SlackBuilds are compared with */
        size_t hl = strlen(head);
        snprintf(head + hl, sizeof head - hl, _("\nSlackBuilds: %s."), sbo_about);
    }
    sx_para_set(P.head, head);
    P.picked = -1;
    filter();
}

/* ---- Refresh: slynx-roothelper updates refresh ---- */
static void job_done(SxApp *app, int code, const char *out, void *data)
{
    (void) app; (void) out; (void) data;
    JOB = 0;
    if (code == 0)
        sys_status(_("The list is fresh."));
    else if (code == 126 || code == 127)
        sys_status(_("Not refreshed: no permission (the password window was closed, or pkexec is missing)."));
    else
        sys_status(_("Not refreshed: slackpkg couldn't fetch the list (the mirror, or the network)."));
    if (sys_form_is(P.form, P.token)) {
        sx_widget_disable(P.refresh, 0);
        reload();
    }
}

static void on_refresh(SxWidget *w, void *d)
{
    (void) w; (void) d;
    if (JOB)
        return;
    const char *args[] = { "updates", "refresh", NULL };
    JOB = sys_root(args, NULL, job_done, NULL);
    if (JOB < 0) {
        JOB = 0;
        return;
    }
    sx_widget_disable(P.refresh, 1);
    sys_status(_("Fetching the list from the mirror … (root password needed)"));
}

static void on_pick(SxWidget *w, void *d)
{
    (void) d;
    int i = sx_list_get(w);
    if (i < 0 || i >= P.n_shown)
        return;
    P.picked = P.idx[i];
}

static void on_search(SxWidget *w, void *d)
{
    (void) w; (void) d;
    filter();
}

static void load(SysForm *f)
{
    (void) f;
    reload();
}

/* ---- Edit: slackpkg's, sbopkg's and sbotools' own files, in a window; Save through slynx-roothelper ---- */
static const struct {
    const char *path, *label;
} FILES[] = {
    { "/etc/slackpkg/mirrors", "mirrors" },
    { "/etc/slackpkg/blacklist", "blacklist" },
    { "/etc/slackpkg/greylist", "greylist" },               /* slackpkg+: shown, but not ticked */
    { "/etc/slackpkg/slackpkgplus.conf", "slackpkgplus.conf" },
    { "/etc/sbopkg/sbopkg.conf", "sbopkg.conf" },
    { "/etc/sbopkg/blacklist", "sbopkg blacklist" },
    { "/etc/sbotools/sbotools.conf", "sbotools.conf" },
};
#define N_FILES ((int) (sizeof FILES / sizeof FILES[0]))

static struct {
    SysDialog *d;
    int which;
    SxWidget *text, *only;
    char *full;                 /* "only active lines" shown: the whole text meanwhile */
    pid_t job;
    char *was;                  /* the whole text as it opened */
} ED = { .which = -1 };

static void ed_gone(SysDialog *d, void *data)
{
    (void) d; (void) data;
    ED.d = NULL;
    ED.text = ED.only = NULL;
    free(ED.full);
    free(ED.was);
    ED.full = ED.was = NULL;
}

/* only active lines: the ones that aren't # comments or empty, to look at (not changed meanwhile) */
static void ed_only(SxWidget *w, void *data)
{
    (void) data;
    if (sx_check_get(w) && !ED.full) {
        ED.full = sx_code_get(ED.text);
        size_t n = strlen(ED.full);
        char *shown = malloc(n + 1), *o = shown;
        for (const char *l = ED.full; *l;) {
            const char *e = strchr(l, '\n'), *k = l;
            size_t len = e ? (size_t) (e - l + 1) : strlen(l);
            while (*k == ' ' || *k == '\t')
                k++;
            if (*k && *k != '#' && *k != '\n') {
                memcpy(o, l, len);
                o += len;
            }
            l += len;
        }
        *o = 0;
        sx_code_set(ED.text, shown);
        free(shown);
        sx_code_readonly(ED.text, 1);
    } else if (!sx_check_get(w) && ED.full) {
        sx_code_set(ED.text, ED.full);
        free(ED.full);
        ED.full = NULL;
        sx_code_readonly(ED.text, 0);
    }
}

/* the whole text, whichever view is shown */
static int ed_changed(void *data)
{
    (void) data;
    char *now = ED.full ? NULL : sx_code_get(ED.text);
    int c = ED.was && strcmp(ED.full ? ED.full : now, ED.was);
    free(now);
    return c;
}

static void ed_close(SxWidget *w, void *data)
{
    (void) w;
    sys_dialog_leave(data);
}

static void ed_saved(SxApp *app, int code, const char *out, void *data)
{
    (void) app; (void) data;
    ED.job = 0;
    char msg[400];
    sys_root_said(code, out, "Saved.", "Not saved", msg, sizeof msg);
    if (code != 0) {
        if (ED.d)
            sys_dialog_status(ED.d, msg);
        return;
    }
    snprintf(msg, sizeof msg, _("%s saved."), FILES[ED.which].path);
    sys_status(msg);
    if (ED.d)
        sys_dialog_close(ED.d);
    if (sys_form_is(P.form, P.token))
        reload();                       /* a blacklist changed: the list too */
}

static void ed_save(SxWidget *w, void *data)
{
    (void) w; (void) data;
    if (ED.job || !ED.text)
        return;
    char *all = ED.full ? NULL : sx_code_get(ED.text);  /* only active lines shown: the whole text kept */
    char bytes[24];
    snprintf(bytes, sizeof bytes, "%zu", strlen(ED.full ? ED.full : all));
    const char *args[] = { "updates", "write", FILES[ED.which].path, bytes, NULL };
    ED.job = sys_root(args, ED.full ? ED.full : all, ed_saved, NULL);
    free(all);
    if (ED.job < 0)
        ED.job = 0;
    else if (ED.d)
        sys_dialog_status(ED.d, _("Saving … (root password needed)"));
}

static void on_edit(SxWidget *w, void *data)
{
    (void) w;
    int k = (int) (long) data;
    if (ED.d) {
        sys_dialog_raise(ED.d);
        return;
    }
    FILE *f = fopen(FILES[k].path, "r");
    if (!f) {
        sys_status(_("Can't read it."));
        return;
    }
    static char text[256 * 1024];
    size_t got = fread(text, 1, sizeof text - 1, f);
    text[got] = 0;
    fclose(f);
    ED.which = k;
    ED.d = sys_dialog_new(FILES[k].path, "", 675, 540, ed_gone, NULL);
    if (!ED.d)
        return;
    SysForm *df = sys_dialog_form(ED.d);
    form_full_width(df);
    ED.only = sx_toggle_new(form_window(df), _("Only active lines"), 1);
    sx_widget_on_change(ED.only, ed_only, NULL);
    form_line_left(df, &ED.only, 1);
    ED.text = sx_code_new(form_window(df));
    sx_code_set(ED.text, text);
    sx_code_settings(ED.text);          /* lines in use in the accent, comments quiet */
    form_grow(df, ED.text, 150);
    free(ED.was);
    ED.was = sx_code_get(ED.text);
    ed_only(ED.only, NULL);             /* as it opens: only the active lines */
    sys_dialog_button(ED.d, _("Close"), SX_BUTTON_NORMAL, ed_close);
    sys_dialog_button(ED.d, _("Save"), SX_BUTTON_ACCENT, ed_save);
    sys_dialog_ready(ED.d);
    sys_dialog_asks(ED.d, ed_changed);
}

/* back in the window: a package installed meanwhile (sbopkg, upgradepkg), a refresh: shown now */
static void focus(SysForm *f)
{
    (void) f;
    if (OS.slackware && upd_stamp() != P.stamp)
        reload();
}

static void on_sort(SxWidget *w, int col, int desc, void *data)
{
    (void) w; (void) data;
    SORT_COL = col;
    SORT_DESC = desc;
    qsort(P.all, (size_t) P.n, sizeof *P.all, SORT_COL > 0 || SORT_DESC ? by_column : order);
    P.picked = -1;
    filter();
}

static void build(SysForm *f)
{
    SxWindow *win = form_window(f);
    free(P.all);
    free(P.text);
    memset(&P, 0, sizeof P);
    P.form = f;
    P.token = form_token(f);
    P.picked = -1;
    P.text = calloc(UPD_MAX, sizeof *P.text);
    form_full_width(f);
    os_read();
    /* another system: its name, and its own updater */
    form_group(f, G_OTHER);
    char t[400];
    snprintf(t, sizeof t, "%s", *OS.pretty ? OS.pretty : _("This system"));
    form_heading(f, t);
    if (OS.gui)
        snprintf(t, sizeof t, _("Its own updater installs the updates: %s."), OS.gui_name);
    else if (OS.cmd)
        snprintf(t, sizeof t, _("No graphical updater here: a terminal runs %s (it asks for your password "
                 "there)."), OS.cmd);
    else
        snprintf(t, sizeof t, "%s", _("slynx doesn't know how this system updates: its own tools do it."));
    form_text(f, t);
    if (OS.gui || OS.cmd) {
        char b[80];
        snprintf(b, sizeof b, OS.gui ? _("Open %s") : _("Update in a terminal"), OS.gui_name);
        OS.open = sx_button_new(win, b, SX_BUTTON_ACCENT);
        sx_widget_on_change(OS.open, on_open_updater, NULL);
        form_row(f, NULL, OS.open);
    }
    /* Slackware: what slackpkg would bring */
    form_group(f, G_SLACK);
    P.head = sx_para_new(win, "", SX_LABEL_NORMAL);
    form_wide(f, P.head);
    SxWidget *eb[N_FILES];
    int ne = 0;
    for (int k = 0; k < N_FILES; k++)
        if (access(FILES[k].path, R_OK) == 0) {   /* only the ones there */
            eb[ne] = sx_button_new(win, FILES[k].label, SX_BUTTON_NORMAL);
            sx_widget_on_change(eb[ne++], on_edit, (void *) (long) k);
        }
    if (ne)
        form_line(f, N_("Edit"), eb, ne);
    form_group(f, G_NONE);
    form_text(f, N_("Run slackpkg update first, or Refresh"));
    form_group(f, G_SLACK);
    P.search = sx_entry_new(win, "", _("Find… (a package, a repository)"));
    sx_entry_search(P.search, 1);
    sx_entry_live(P.search, 1);
    sx_widget_on_change(P.search, on_search, NULL);
    P.refresh = sx_button_new(win, _("Refresh"), SX_BUTTON_NORMAL);
    sx_widget_on_change(P.refresh, on_refresh, NULL);
    sx_widget_disable(P.refresh, JOB != 0);
    SxWidget *top[] = { P.refresh };
    form_item(f, P.search, top, 1);
    P.list = sx_list_new(win, NULL, 0, -1);
    static const char *const HEAD[] = { "", N_("Name"), N_("Version"), N_("Source"), N_("Description") };
    sx_list_headers(P.list, HEAD, 5);
    sx_list_on_sort(P.list, on_sort, NULL);
    sx_widget_on_change(P.list, on_pick, NULL);
    sx_list_on_action(P.list, on_action, NULL);
    form_fill(f, P.list, 150, 15);
    form_group(f, 0);
}

const SysPage page_updates = {
    .area = N_("Security"), .name = N_("Updates"), .id = "security/updates",
    .words = "updates upgrade slackpkg packages security fixes patches changelog",
    .about = "What would be updated: on Slackware slackpkg's list, security fixes first; elsewhere the "
                "system's own updater.",

    .build = build, .load = load, .focus = focus,
    .wide = 1,                          /* the whole width: the descriptions have room */
};
