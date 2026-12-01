/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* millerSX: Properties (Alt+Return, right click). One window for one item or for several, as in
 * millerX: what it is, how big (folders counted with everything in them, in the background),
 * where, when last changed, whose, the free space on its disk, and the permissions as ticks.
 *
 * A tick is on when every item has that permission; when only some have it, its text says
 * "(some)". A click sets it for all of them at once (chmod), right away.
 *
 * Under the ticks the number as chmod knows it (755, 4755), to type: Enter or closing the window
 * applies it to every item. Not when the field loses focus: switching windows halfway through
 * "4755" must not apply "475". Several items with different modes: the field is empty ("mixed"). */
#define _GNU_SOURCE
#include "files.h"
#include "ops.h"
#include <errno.h>
#include <ftw.h>
#include <grp.h>
#include <pthread.h>
#include <pwd.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/statvfs.h>
#include <time.h>
#include <fcntl.h>
#include <mntent.h>
#include <sys/stat.h>
#include <unistd.h>

enum { ROWS = 9 };

typedef struct {
    SxWindow *win;
    char **paths;
    int n;
    SxWidget *key[ROWS], *val[ROWS];
    SxWidget *who[3], *perm[3][3];      /* owner, group, others × read, write, run */
    SxWidget *octal, *letters;          /* the number to type (755) and "rwxr-xr-x" beside it */
    char shown[8];                      /* the number the field got from the files ("" = mixed) */
    int mine;                           /* all of them yours (or we're root): the ticks can change */
    SxWidget *close;
    /* the size count, done by a thread; the window asks it now and then */
    pthread_t th;
    volatile int done, alive;
    volatile long long bytes;
    volatile long files, dirs;
    int timer;
} Props;

static const mode_t BITS[3][3] = { { S_IRUSR, S_IWUSR, S_IXUSR }, { S_IRGRP, S_IWGRP, S_IXGRP },
                                   { S_IROTH, S_IWOTH, S_IXOTH } };

/* ---- the size count ---- */
static __thread Props *COUNTING;

static int count_one(const char *p, const struct stat *st, int flag, struct FTW *f)
{
    (void) p; (void) f;
    Props *pr = COUNTING;
    if (!pr->alive)
        return 1;                       /* the window closed: stop */
    if (flag == FTW_F || flag == FTW_SL)
        pr->bytes += st->st_size, pr->files++;
    else if (flag == FTW_D)
        pr->dirs++;
    return 0;
}

static void *count_thread(void *d)
{
    Props *pr = d;
    COUNTING = pr;
    for (int i = 0; i < pr->n && pr->alive; i++)
        nftw(pr->paths[i], count_one, 32, FTW_PHYS);
    pr->done = 1;
    return NULL;
}

static void show_size(Props *p)
{
    char s[64], t[200];
    human_size(s, sizeof s, p->bytes);
    long files = p->files, folders = p->dirs;
    snprintf(t, sizeof t, ngettext("%s (%lld bytes) · %ld file", "%s (%lld bytes) · %ld files", (unsigned long) files),
             s, (long long) p->bytes, files);
    if (folders)
        snprintf(t + strlen(t), sizeof t - strlen(t), ngettext(", %ld folder", ", %ld folders", (unsigned long) folders),
                 folders);
    if (!p->done)
        snprintf(t + strlen(t), sizeof t - strlen(t), "%s", _("… counting"));
    sx_label_set(p->val[2], t);
}

static void tick(SxApp *a, void *d)
{
    Props *p = d;
    p->timer = 0;
    show_size(p);
    if (!p->done)
        p->timer = sx_after(a, 250, tick, p);
}

/* ---- the permissions ---- */
static void read_perms(Props *p);

/* "755", "4755": a number chmod knows (3 or 4 digits, 0 to 7) */
static int parse_octal(const char *t, mode_t *m)
{
    size_t n = strlen(t);
    if ((n != 3 && n != 4) || strspn(t, "01234567") != n)
        return 0;
    *m = (mode_t) strtoul(t, NULL, 8);
    return 1;
}

/* the field and the letters beside it, from the files: the number (as ls and chmod say it: four
 * digits only with setuid, setgid or sticky) when all have the same mode, else empty ("mixed").
 * note: a line to show instead of the letters (a number that wasn't taken), or NULL */
static void show_number(Props *p, const char *note)
{
    if (!p->octal)
        return;
    int same = 1, any = 0;
    mode_t mode = 0;
    for (int i = 0; i < p->n; i++) {
        struct stat st;
        if (stat(p->paths[i], &st) != 0)
            continue;
        if (any && (st.st_mode & 07777) != mode)
            same = 0;
        mode = st.st_mode & 07777, any = 1;
    }
    char t[300];
    if (any && same) {
        snprintf(p->shown, sizeof p->shown, (mode & 07000) ? "%04o" : "%03o", (unsigned) mode);
        char m[10] = "---------";
        const char *rwx = "rwxrwxrwx";
        for (int i = 0; i < 9; i++)
            if (mode & (1 << (8 - i)))
                m[i] = rwx[i];
        if (mode & S_ISUID)
            m[2] = m[2] == 'x' ? 's' : 'S';
        if (mode & S_ISGID)
            m[5] = m[5] == 'x' ? 's' : 'S';
        if (mode & S_ISVTX)
            m[8] = m[8] == 'x' ? 't' : 'T';
        snprintf(t, sizeof t, "%s", m);
    } else {
        p->shown[0] = 0;
        /* TRANSLATORS: Properties of several items whose permissions differ */
        snprintf(t, sizeof t, "%s", _("they differ"));
    }
    if (!p->mine)
        snprintf(t + strlen(t), sizeof t - strlen(t), "%s", _("   (not yours: read only)"));
    sx_entry_set(p->octal, p->shown);
    sx_widget_disable(p->octal, !p->mine);
    sx_label_set(p->letters, note ? note : t);
}

/* Enter, or the window closing: a valid number goes to every item. quiet: the window is going,
 * a number that isn't one is simply dropped. 1: something was chmodded */
static int apply_number(Props *p, int quiet)
{
    const char *t = sx_entry_get(p->octal);
    if (!p->mine || !*t || !strcmp(t, p->shown))
        return 0;
    mode_t mode;
    if (!parse_octal(t, &mode)) {
        if (!quiet) {
            char note[200];
            /* TRANSLATORS: %s is what was typed into the permissions number field */
            snprintf(note, sizeof note, _("%s isn't a permission number (3 or 4 digits, 0 to 7)"), t);
            show_number(p, note);
        }
        return 0;
    }
    int failed = 0, why = 0, changed = 0;
    for (int i = 0; i < p->n; i++) {
        struct stat st;
        if (stat(p->paths[i], &st) != 0 || (st.st_mode & 07777) == mode)
            continue;
        if (chmod(p->paths[i], mode) == 0)
            changed = 1;
        else
            failed++, why = errno;
    }
    if (failed) {
        char msg[300];
        snprintf(msg, sizeof msg, ngettext("%d item wasn't changed: %s", "%d items weren't changed: %s",
                                           (unsigned long) failed), failed, strerror(why));
        files_message(msg);
    }
    if (!quiet) {
        read_perms(p);
        files_reload_all();
    }
    return changed;
}

static void on_number(SxWidget *w, void *d)
{
    (void) w;
    apply_number(d, 0);
}

static void read_perms(Props *p)
{
    int dirs = 0, files = 0;
    for (int r = 0; r < 3; r++)
        for (int c = 0; c < 3; c++) {
            int have = 0;
            for (int i = 0; i < p->n; i++) {
                struct stat st;
                if (stat(p->paths[i], &st) == 0) {
                    have += (st.st_mode & BITS[r][c]) != 0;
                    if (r == 0 && c == 0)
                        S_ISDIR(st.st_mode) ? dirs++ : files++;
                }
            }
            static const char *WHAT[3] = { N_("Read"), N_("Write"), "" };
            const char *run = dirs && files ? _("Run / enter") : dirs ? _("Enter") : _("Run");
            char t[64];
            snprintf(t, sizeof t, "%s%s", c == 2 ? run : _(WHAT[c]), have && have < p->n ? _(" (some)") : "");
            sx_check_set_text(p->perm[r][c], t);
            sx_check_set(p->perm[r][c], have == p->n);
            sx_widget_disable(p->perm[r][c], !p->mine);
        }
    show_number(p, NULL);
}

static void on_perm(SxWidget *w, void *d)
{
    Props *p = d;
    int on = sx_check_get(w);
    for (int r = 0; r < 3; r++)
        for (int c = 0; c < 3; c++)
            if (p->perm[r][c] == w)
                for (int i = 0; i < p->n; i++) {
                    struct stat st;
                    if (stat(p->paths[i], &st) != 0)
                        continue;
                    mode_t m = st.st_mode & 07777;
                    m = on ? (m | BITS[r][c]) : (m & ~BITS[r][c]);
                    if (chmod(p->paths[i], m) != 0) {
                        char msg[PATH_MAX + 64];
                        snprintf(msg, sizeof msg, _("Couldn't change %s (not yours?)."), p->paths[i]);
                        files_message(msg);
                    }
                }
    read_perms(p);
    files_reload_all();
}

/* ---- the window ---- */
static void layout(SxWindow *w, void *d)
{
    Props *p = d;
    if (!p->close)                      /* sx_window_new lays out before the widgets exist */
        return;
    SxApp *a = w->app;
    int pad = sx_px(a, 16), lh = sx_control_height(a), kw = sx_px(a, 110), y = pad;
    for (int i = 0; i < ROWS; i++) {
        sx_widget_place(p->key[i], pad, y, kw, lh);
        sx_widget_place(p->val[i], pad + kw, y, w->w - 2 * pad - kw, lh);
        y += lh;
    }
    y += sx_px(a, 10);
    int cw = (w->w - 2 * pad - kw) / 3;
    for (int r = 0; r < 3; r++) {
        sx_widget_place(p->who[r], pad, y, kw, lh);
        for (int c = 0; c < 3; c++)
            sx_widget_place(p->perm[r][c], pad + kw + c * cw, y, cw, lh);
        y += lh + sx_px(a, 4);
    }
    int ow = sx_px(a, 80), gap = sx_px(a, 12);
    sx_widget_place(p->octal, pad + kw, y, ow, lh);
    sx_widget_place(p->letters, pad + kw + ow + gap, y, w->w - 2 * pad - kw - ow - gap, lh);
    int bw, bh;
    sx_widget_size(p->close, &bw, &bh);
    sx_widget_place(p->close, w->w - pad - bw, w->h - pad - lh, bw, lh);
}

static void on_close(SxWidget *w, void *d)
{
    (void) d;
    sx_window_close(w->win);
}

static int on_key(SxWindow *w, KeySym ks, unsigned state, void *d)
{
    (void) state; (void) d;
    if (ks == XK_Escape) {
        sx_window_close(w);
        return 1;
    }
    return 0;
}

static void gone(SxWindow *w, void *d)
{
    (void) w;
    Props *p = d;
    /* a number typed but not applied yet: closing applies it (not when the whole app is quitting) */
    if (!w->app->quit && apply_number(p, 1))
        files_reload_all();
    p->alive = 0;
    if (p->timer)
        sx_after_cancel(w->app, p->timer);
    pthread_join(p->th, NULL);
    files_free_paths(p->paths, p->n);
    free(p);
}

void props_open(SxApp *a, char **paths, int n)
{
    Props *p = calloc(1, sizeof *p);
    p->paths = paths, p->n = n, p->alive = 1;
    p->win = sx_window_new(a, _("Properties"), 640, 520, 520, 480, NULL, layout, p);
    XSetTransientForHint(a->dpy, p->win->win, files_window()->win);
    /* TRANSLATORS: row names in the Properties window (Size: how big; Where: the folder it's in; Free: room on its disk) */
    static const char *KEYS[ROWS] = { N_("Name"), N_("Kind"), N_("Size"), N_("Where"), N_("Modified"), N_("Accessed"),
                                      N_("Created"), N_("Owner"), N_("Free") };
    for (int i = 0; i < ROWS; i++) {
        p->key[i] = sx_label_new(p->win, _(KEYS[i]), SX_LABEL_DIM);
        p->val[i] = sx_label_new(p->win, "", SX_LABEL_NORMAL);
    }
    struct stat st, ls;
    const char *first = paths[0], *base = strrchr(first, '/');
    char t[PATH_MAX + 64];
    int ok = stat(first, &st) == 0, link = lstat(first, &ls) == 0 && S_ISLNK(ls.st_mode);
    if (n == 1) {
        sx_label_set(p->val[0], base && base[1] ? base + 1 : first);
        if (link) {
            char to[PATH_MAX] = "";
            ssize_t k = readlink(first, to, sizeof to - 1);
            to[k > 0 ? k : 0] = 0;
            snprintf(t, sizeof t, _("a link to %s"), to);
        } else if (ok && S_ISDIR(st.st_mode)) {
            snprintf(t, sizeof t, "%s", _("folder"));
        } else {                        /* "PNG image (image/png)" */
            char mime[128], desc[200];
            sx_mime_type(first, mime, sizeof mime);
            mime_describe(mime, desc, sizeof desc);
            if (strcmp(desc, mime))
                snprintf(t, sizeof t, "%s (%s)", desc, mime);
            else
                snprintf(t, sizeof t, "%s", *mime ? mime : _("file"));
        }
        sx_label_set(p->val[1], t);
    } else {
        snprintf(t, sizeof t, _("%d items"), n);
        sx_label_set(p->val[0], t);
        int d = 0;
        for (int i = 0; i < n; i++) {
            struct stat s2;
            d += stat(paths[i], &s2) == 0 && S_ISDIR(s2.st_mode);
        }
        char fs[60], ds[60];           /* each its own plural (ngettext) */
        snprintf(fs, sizeof fs, ngettext("%d file", "%d files", (unsigned long) (n - d)), n - d);
        snprintf(ds, sizeof ds, ngettext("%d folder", "%d folders", (unsigned long) d), d);
        /* TRANSLATORS: "3 files, 2 folders": the two counts, each already in its plural */
        snprintf(t, sizeof t, _("%s, %s"), fs, ds);
        sx_label_set(p->val[1], t);
    }
    snprintf(t, sizeof t, "%s", first);         /* the folder it's in */
    char *slash = strrchr(t, '/');
    if (slash == t)
        t[1] = 0;
    else if (slash)
        *slash = 0;
    sx_label_set(p->val[3], t);
    if (ok) {
        char when[64];
        strftime(when, sizeof when, "%Y-%m-%d %H:%M", localtime(&st.st_mtime));
        sx_label_set(p->val[4], n == 1 ? when : "");
        strftime(when, sizeof when, "%Y-%m-%d %H:%M", localtime(&st.st_atime));
        sx_label_set(p->val[5], n == 1 ? when : "");
        struct statx sx;                /* when it was made: only statx knows (and not every disk) */
        if (n == 1 && statx(AT_FDCWD, first, 0, STATX_BTIME, &sx) == 0 && (sx.stx_mask & STATX_BTIME)) {
            time_t bt = (time_t) sx.stx_btime.tv_sec;
            strftime(when, sizeof when, "%Y-%m-%d %H:%M", localtime(&bt));
            sx_label_set(p->val[6], when);
        } else {
            sx_label_set(p->val[6], n == 1 ? _("not known (this disk doesn't keep it)") : "");
        }
        struct passwd *pw = getpwuid(st.st_uid);
        struct group *gr = getgrgid(st.st_gid);
        char uid[24], gid[24];          /* no name for an id (NFS, a stick from elsewhere): its number */
        snprintf(uid, sizeof uid, "%u", (unsigned) st.st_uid);
        snprintf(gid, sizeof gid, "%u", (unsigned) st.st_gid);
        snprintf(t, sizeof t, _("%s, group %s"), pw ? pw->pw_name : uid, gr ? gr->gr_name : gid);
        sx_label_set(p->val[7], t);
    }
    p->mine = 1;                        /* the ticks change only what's yours (root: anything) */
    for (int i = 0; i < n && geteuid() != 0; i++) {
        struct stat s2;
        if (stat(paths[i], &s2) == 0 && s2.st_uid != geteuid())
            p->mine = 0;
    }
    struct statvfs vf;
    if (statvfs(first, &vf) == 0) {
        char fr[32], tot[32], fs[40] = "";
        human_size(fr, sizeof fr, (long long) vf.f_bavail * (long long) vf.f_frsize);
        human_size(tot, sizeof tot, (long long) vf.f_blocks * (long long) vf.f_frsize);
        FILE *mt = setmntent("/proc/self/mounts", "r");     /* its disk's file system: the deepest mount */
        struct mntent *e;
        size_t best = 0;
        while (mt && (e = getmntent(mt))) {
            size_t l = strlen(e->mnt_dir);
            if ((l == 1 || (!strncmp(first, e->mnt_dir, l) && (first[l] == '/' || !first[l]))) && l >= best) {
                best = l;
                snprintf(fs, sizeof fs, ", %s", e->mnt_type);
            }
        }
        if (mt)
            endmntent(mt);
        snprintf(t, sizeof t, _("%s of %s on this disk%s"), fr, tot, fs);
        sx_label_set(p->val[8], t);
    }
    static const char *WHO[3] = { N_("Owner may"), N_("Group may"), N_("Others may") };
    for (int r = 0; r < 3; r++) {
        p->who[r] = sx_label_new(p->win, _(WHO[r]), SX_LABEL_DIM);
        for (int c = 0; c < 3; c++) {
            p->perm[r][c] = sx_check_new(p->win, "", 0);
            sx_widget_on_change(p->perm[r][c], on_perm, p);
        }
    }
    p->octal = sx_entry_new(p->win, "", _("mixed"));
    sx_entry_digits(p->octal, 1);
    sx_widget_on_change(p->octal, on_number, p);        /* not live: on_change is Enter */
    p->letters = sx_label_new(p->win, "", SX_LABEL_DIM);
    read_perms(p);
    p->close = sx_button_new(p->win, _("Close"), SX_BUTTON_ACCENT);
    sx_widget_on_change(p->close, on_close, p);
    p->win->on_key = on_key;
    p->win->on_destroy = gone;
    sx_window_relayout(p->win);
    sx_window_focus(p->win, p->close);
    pthread_create(&p->th, NULL, count_thread, p);
    tick(a, p);
}
