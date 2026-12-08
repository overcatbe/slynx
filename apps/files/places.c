/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* millerSX's bookmarks: the GTK bookmarks file (~/.config/gtk-3.0/bookmarks), so millerX, Thunar
 * and the file dialogs show the same ones. The Bookmarks button's menu:
 *
 *   Trash                     the trash window, with how much is in it
 *   your bookmarks            a click goes there
 *   Bookmark "this" (Ctrl+D)  or Remove "this", when the folder you're in is one
 *   Remove a bookmark ▸       any of them */
#define _GNU_SOURCE
#include "files.h"
#include "ops.h"
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define MAX_MARKS 200

typedef struct {
    char path[PATH_MAX];
    char label[256];
    char line[PATH_MAX * 3 + 300];  /* as it is in the file (written back unchanged) */
} Mark;

static Mark MARKS[MAX_MARKS];
static int N_MARKS;

static void file_name(char *out, size_t n)
{
    sx_config_path("gtk-3.0/bookmarks", out, n);
}

static void path_to_uri(const char *path, char *out, size_t n)
{
    size_t o = (size_t) snprintf(out, n, "file://");
    for (const unsigned char *p = (const unsigned char *) path; *p && o + 4 < n; p++)
        o += (size_t) ((isalnum(*p) || strchr("-._~/!$&'()*+,;=:@", *p)) ? snprintf(out + o, n - o, "%c", *p)
                                                                          : snprintf(out + o, n - o, "%%%02X", *p));
}

/* an address slynx-mount connects: sftp://, smb://, rsh:// */
int net_url(const char *s)
{
    return !strncmp(s, "sftp://", 7) || !strncmp(s, "smb://", 6) || !strncmp(s, "rsh://", 6);
}

/* a folder inside a server slynx-mount connected: its address (sftp://testbox/usr/share), so the
 * bookmark connects again later; 0 for a folder of this machine */
int net_address(const char *local, char *out, size_t n)
{
    const char *run = getenv("XDG_RUNTIME_DIR");
    char net[PATH_MAX];
    snprintf(net, sizeof net, "%s/slynx/net/", run ? run : "");
    size_t nl = strlen(net);
    if (!run || !*run || strncmp(local, net, nl) || !local[nl])
        return 0;
    const char *rest = local + nl, *slash = strchr(rest, '/');
    int len = (int) (slash ? slash - rest : (long) strlen(rest));
    if (!strncmp(rest, "smb:", 4)) {    /* smb:nas:music/x → smb://nas/music/x */
        char name[400];
        snprintf(name, sizeof name, "%.*s", len - 4, rest + 4);
        char *last = strrchr(name, ':');
        if (!last)
            return 0;
        *last = 0;
        snprintf(out, n, "smb://%s/%s%s", name, last + 1, slash ? slash : "/");
        return 1;
    }
    if (!strncmp(rest, "rsh:", 4)) {    /* rsh:bob@host/x → rsh://bob@host/x */
        snprintf(out, n, "rsh://%.*s%s", len - 4, rest + 4, slash ? slash : "/");
        return 1;
    }
    snprintf(out, n, "sftp://%.*s%s", len, rest, slash ? slash : "/");
    return 1;
}

/* sftp://… in the file: spaces and such %-written, as GTK writes them; m->path holds it plain */
static void uri_encode(const char *in, char *out, size_t n)
{
    size_t o = 0;
    for (const unsigned char *p = (const unsigned char *) in; *p && o + 4 < n; p++)
        o += (size_t) ((isalnum(*p) || strchr("-._~/!$&'()*+,;=:@", *p)) ? snprintf(out + o, n - o, "%c", *p)
                                                                          : snprintf(out + o, n - o, "%%%02X", *p));
    out[o < n ? o : n - 1] = 0;
}

static void uri_decode(const char *in, char *out, size_t n)
{
    size_t o = 0;
    for (const char *p = in; *p && o + 1 < n; p++) {
        unsigned v;
        if (*p == '%' && isxdigit((unsigned char) p[1]) && isxdigit((unsigned char) p[2]) && sscanf(p + 1, "%2x", &v) == 1 && v) {
            out[o++] = (char) v;
            p += 2;
        } else {
            out[o++] = *p;
        }
    }
    out[o] = 0;
}

static void read_marks(void)
{
    N_MARKS = 0;
    char fn[PATH_MAX];
    file_name(fn, sizeof fn);
    FILE *f = fopen(fn, "r");
    if (!f)
        return;
    char l[sizeof MARKS[0].line];
    while (N_MARKS < MAX_MARKS && fgets(l, sizeof l, f)) {
        l[strcspn(l, "\r\n")] = 0;
        if (!*l)
            continue;
        Mark *m = &MARKS[N_MARKS];
        snprintf(m->line, sizeof m->line, "%s", l);
        char *sp = strchr(l, ' ');
        if (sp)
            *sp = 0;
        snprintf(m->label, sizeof m->label, "%s", sp ? sp + 1 : "");
        if (net_url(l)) {    /* a server: slynx-mount connects when it is opened */
            uri_decode(l, m->path, sizeof m->path);
            N_MARKS++;
            continue;
        }
        if (!sx_uri_path(l, m->path, sizeof m->path))
            continue;                   /* smb:// and such: kept in the file, not shown */
        N_MARKS++;
    }
    fclose(f);
}

/* the file again, with path added (add) or every line for path left out */
static void write_marks(const char *path, int add)
{
    char fn[PATH_MAX], tmp[PATH_MAX + 8], l[sizeof MARKS[0].line];
    file_name(fn, sizeof fn);
    snprintf(tmp, sizeof tmp, "%s.new", fn);
    char dir[PATH_MAX];
    snprintf(dir, sizeof dir, "%s", fn);
    *strrchr(dir, '/') = 0;
    ops_mkdirs(dir);
    FILE *in = fopen(fn, "r"), *out = fopen(tmp, "w");
    if (!out) {
        if (in)
            fclose(in);
        files_message(_("Couldn't write the bookmarks."));
        return;
    }
    while (in && fgets(l, sizeof l, in)) {
        char line[sizeof l], p[PATH_MAX];
        snprintf(line, sizeof line, "%s", l);
        line[strcspn(line, "\r\n")] = 0;
        char *sp = strchr(l, ' ');
        if (sp)
            *sp = 0;
        l[strcspn(l, "\r\n")] = 0;
        if (!add && net_url(l)) {
            uri_decode(l, p, sizeof p);
            if (!strcmp(p, path))
                continue;
        } else if (!add && sx_uri_path(l, p, sizeof p) && !strcmp(p, path)) {
            continue;
        }
        if (*line)
            fprintf(out, "%s\n", line);
    }
    if (add) {
        char uri[PATH_MAX * 3 + 16];
        if (net_url(path))
            uri_encode(path, uri, sizeof uri);
        else
            path_to_uri(path, uri, sizeof uri);
        fprintf(out, "%s\n", uri);
    }
    if (in)
        fclose(in);
    if (fclose(out) != 0 || rename(tmp, fn) != 0) {
        unlink(tmp);
        files_message(_("Couldn't write the bookmarks."));
    }
}

static int marked(const char *path)
{
    for (int i = 0; i < N_MARKS; i++)
        if (!strcmp(MARKS[i].path, path))
            return 1;
    return 0;
}

static const char *base(const char *p)
{
    const char *b = strrchr(p, '/');
    return b && b[1] ? b + 1 : p;
}

void places_add_here(void)
{
    char here[PATH_MAX], m[PATH_MAX + 64], addr[PATH_MAX];
    files_current_folder(here, sizeof here);
    if (net_address(here, addr, sizeof addr))     /* on a server: its address, not this machine's folder */
        snprintf(here, sizeof here, "%s", addr);
    read_marks();
    if (marked(here)) {
        snprintf(m, sizeof m, _("%s is a bookmark already."), base(here));
    } else {
        write_marks(here, 1);
        snprintf(m, sizeof m, _("%s is a bookmark now."), base(here));
    }
    files_message(m);
}

/* ---- the menu ---- */
static char HERE[PATH_MAX];

static void go(SxMenu *m, int item, void *d)
{
    (void) m; (void) item;
    Mark *k = d;
    if (net_url(k->path)) {     /* a server: connected first */
        files_connect(k->path);
        return;
    }
    struct stat st;
    if (stat(k->path, &st) != 0) {
        char msg[PATH_MAX + 32];
        snprintf(msg, sizeof msg, _("Not found: %s"), k->path);
        files_message(msg);
        return;
    }
    files_go(k->path);
}

static void add_here(SxMenu *m, int item, void *d)
{
    (void) m; (void) item; (void) d;
    places_add_here();
}

static void remove_here(SxMenu *m, int item, void *d)
{
    (void) m; (void) item; (void) d;
    write_marks(HERE, 0);
    char msg[PATH_MAX + 64];
    snprintf(msg, sizeof msg, _("%s isn't a bookmark any more."), base(HERE));
    files_message(msg);
}

static void remove_one(SxMenu *m, int item, void *d)
{
    (void) m; (void) item;
    Mark *k = d;
    char p[PATH_MAX], msg[PATH_MAX + 64];
    snprintf(p, sizeof p, "%s", k->path);
    write_marks(p, 0);
    snprintf(msg, sizeof msg, _("%s isn't a bookmark any more."), base(p));
    files_message(msg);
}

static void open_trash(SxMenu *m, int item, void *d)
{
    (void) m; (void) item; (void) d;
    trash_open(files_window()->app);
}

static void done(SxMenu *m, void *d)
{
    (void) d;
    sx_menu_free(m);
}

static const char *label_of(Mark *k)
{
    if (*k->label)
        return k->label;
    if (net_url(k->path)) {                   /* a server: "testbox", or "testbox: share" */
        static char l[8][300];
        static int next;
        char *out = l[next++ % 8];
        const char *host = strstr(k->path, "://") + 3, *slash = strchr(host, '/');
        int hl = (int) (slash ? slash - host : (long) strlen(host));
        if (!slash || !slash[1])
            snprintf(out, 300, "%.*s", hl, host);
        else
            snprintf(out, 300, "%.*s: %.200s", hl, host, base(k->path));   /* shown */
        return out;
    }
    return base(k->path);
}

void places_menu(SxWidget *button)
{
    SxApp *a = button->win->app;
    read_marks();
    files_current_folder(HERE, sizeof HERE);
    char addr[PATH_MAX];
    if (net_address(HERE, addr, sizeof addr))
        snprintf(HERE, sizeof HERE, "%s", addr);
    SxMenu *m = sx_menu_new(a);
    /* the trash first, with how much is in it (slynxsys → millerSX → Trash can leave it out) */
    if (SET.trash_bookmark) {
        int n = trash_count();
        char t[64];
        if (n)
            /* TRANSLATORS: a menu entry, the tab splits it into two columns: keep it */
            snprintf(t, sizeof t, ngettext("Trash\t%d item", "Trash\t%d items", (unsigned long) n), n);
        else
            /* TRANSLATORS: a menu entry, the tab splits it into two columns: keep it */
            snprintf(t, sizeof t, "%s", _("Trash\tempty"));
        sx_menu_add(m, t, open_trash, NULL);
        sx_menu_add_separator(m);
    }
    for (int i = 0; i < N_MARKS; i++)
        sx_menu_add(m, label_of(&MARKS[i]), go, &MARKS[i]);
    if (!N_MARKS) {
        sx_menu_add(m, _("No bookmarks yet"), NULL, NULL);
        sx_menu_disable(m, sx_menu_count(m) - 1);
    }
    sx_menu_add_separator(m);
    char l[300];
    if (!*HERE || !strcmp(HERE, "trash:")) {
        /* the Computer column, the trash: nothing to bookmark here */
    } else if (marked(HERE)) {
        snprintf(l, sizeof l, _("Remove “%.200s”"), base(HERE));
        sx_menu_add(m, l, remove_here, NULL);
    } else {
        /* TRANSLATORS: a menu entry; the part after the tab is its key, keep the tab and Ctrl+D */
        snprintf(l, sizeof l, _("Bookmark “%.200s”\tCtrl+D"), base(HERE));
        sx_menu_add(m, l, add_here, NULL);
    }
    if (N_MARKS) {
        SxMenu *sub = sx_menu_new(a);
        for (int i = 0; i < N_MARKS; i++)
            sx_menu_add(sub, label_of(&MARKS[i]), remove_one, &MARKS[i]);
        sx_menu_add_sub(m, _("Remove a bookmark"), sub);
    }
    sx_menu_on_done(m, done, NULL);
    Window child;
    int rx, ry;
    XTranslateCoordinates(a->dpy, button->win->win, DefaultRootWindow(a->dpy), button->x, button->y + button->h,
                          &rx, &ry, &child);
    sx_menu_popup(m, rx, ry, 0);
}
