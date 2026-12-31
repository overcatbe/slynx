/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* Desktop → Programs: the settings of slynx's own programs, one tab each (they all
 * carry the slynx name, so they sit together). Each tab is a page of its own, shown whole:
 *
 *   slynxnav       menu.c         slynxcontrol   control.c      slynxterm   terminal.c
 *   millerSX    here: ~/.config/slynx/miller (hidden, folders, columns, gallery, helpers)
 *   slynxedit      here: ~/.config/slynx/edit (tab width, spaces)
 *   slynxshot      here: ~/.config/slynx/shot (folder, the keys, what happens after)
 *   slynxlock      here: ~/.config/slynx/lock (widgets: the fortune; when it locks: Power)
 *
 * millerSX's and slynxedit's are their own settings (~/.config/slynx/miller, …/edit: what a
 * program does, not the theme's look), bound to their controls (form_setting_*); Apply writes the
 * file and the open program takes them over at once. A program's own
 * "Settings…" opens slynxsys here, on its tab (slynxsys --page desktop/programs/millersx). */
#define _GNU_SOURCE
#include "../sys.h"
#include "../keyset.h"
#include "../../edit/keys.h"
#include <math.h>
#include <time.h>
#include "../../files/tiles.h"
#include "../../files/trust.h"
#include "../actiondlg.h"
#include "layout.h"
#include <ctype.h>
#include <dirent.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

/* ---- millerSX's extras, as millerX's settings have them ---- */
static char THUMBS[1024];               /* ~/.cache/thumbnails */

static void thumbs_dir(void)
{
    const char *c = getenv("XDG_CACHE_HOME"), *h = getenv("HOME");
    if (c && *c)
        snprintf(THUMBS, sizeof THUMBS, "%s/thumbnails", c);
    else
        snprintf(THUMBS, sizeof THUMBS, "%s/.cache/thumbnails", h ? h : "/tmp");
}

/* the shared thumbnail cache: how big, and its .png files (only those, only in its size folders) */
static long long cache_walk(int remove)
{
    static const char *const DIRS[] = { "normal", "large", "x-large", "xx-large", "fail" };
    long long sum = 0;
    for (int i = 0; i < 5; i++) {
        char d[1100];
        snprintf(d, sizeof d, "%s/%s", THUMBS, DIRS[i]);
        DIR *dir = opendir(d);
        struct dirent *e;
        while (dir && (e = readdir(dir))) {
            if (e->d_name[0] == '.')
                continue;
            char p[1400];
            snprintf(p, sizeof p, "%s/%s", d, e->d_name);
            struct stat st;
            if (lstat(p, &st) != 0)
                continue;
            if (S_ISDIR(st.st_mode) && i == 4) {    /* fail/<program>/ */
                DIR *sub = opendir(p);
                struct dirent *e2;
                while (sub && (e2 = readdir(sub))) {
                    size_t l = strlen(e2->d_name);
                    char q[1700];
                    snprintf(q, sizeof q, "%s/%s", p, e2->d_name);
                    struct stat s2;
                    if (l > 4 && !strcmp(e2->d_name + l - 4, ".png") && lstat(q, &s2) == 0 && S_ISREG(s2.st_mode)) {
                        sum += s2.st_size;
                        if (remove)
                            unlink(q);
                    }
                }
                if (sub)
                    closedir(sub);
                continue;
            }
            size_t l = strlen(e->d_name);
            if (S_ISREG(st.st_mode) && l > 4 && !strcmp(e->d_name + l - 4, ".png")) {
                sum += st.st_size;
                if (remove)
                    unlink(p);
            }
        }
        if (dir)
            closedir(dir);
    }
    return sum;
}

static SxWidget *CACHE_NOW;

static void cache_show(void)
{
    char s[64];
    long long b = cache_walk(0);
    if (b >= 1000000)
        snprintf(s, sizeof s, _("Now: %.0f MB"), b / 1e6);
    else
        snprintf(s, sizeof s, _("Now: %lld KB"), b / 1000);
    sx_label_set(CACHE_NOW, s);
}

static void cache_answer(int button, void *data)
{
    (void) data;
    if (button == 1) {
        cache_walk(1);
        cache_show();
    }
}

static void on_cache_clear(SxWidget *w, void *d)
{
    (void) d;
    const char *const B[] = { _("Cancel"), _("Clear") };
    sx_ask(w->win->app, w->win, _("Clear the thumbnails"),
           _("Delete every thumbnail in ~/.cache/thumbnails? They're made again when folders are shown "
           "(Thunar, other file managers & the file dialogs use them too)."), B, 2, cache_answer, NULL);
}

/* folders sorted or shown their own way: millerSX's list (~/.config/slynx/miller-sorting.conf, a line
 * each: by <tab> reversed <tab> view <tab> folder; older lines have no view) */
static char SORT_PATHS[64][1024];
static int N_SORT;
static SxWidget *SORT_LIST, *SORT_DEL;

static void sort_file(char *out, size_t n)
{
    sx_config_path("slynx/miller-sorting.conf", out, n);
}

/* what follows "by <tab> reversed <tab>": the folder (an old view field before it, slynx 0.0.5.1: passed over) */
static const char *sort_folder(const char *rest)
{
    if (rest[0] == '/')
        return rest;
    const char *tab = strchr(rest, '\t');
    return tab ? tab + 1 : rest;
}

/* the trusted programs (millerSX's question → Trusted), each with ✕ to forget it */
static SxWidget *TRUST_LIST;
static char **TRUSTED;
static int N_TRUSTED;

static void trust_read(void)
{
    for (int i = 0; i < N_TRUSTED; i++)
        free(TRUSTED[i]);
    free(TRUSTED);
    N_TRUSTED = trust_paths(&TRUSTED);
    if (!N_TRUSTED) {
        const char *none[] = { _("Nothing trusted yet: the question's Trusted button adds one") };
        sx_list_set_items(TRUST_LIST, none, 1, -1);
        return;
    }
    sx_list_set_items(TRUST_LIST, (const char *const *) TRUSTED, N_TRUSTED, -1);
    static const char *const icon[] = { "edit-delete" }, *const tip[] = { N_("Forget") };
    for (int i = 0; i < N_TRUSTED; i++)
        sx_list_row_actions(TRUST_LIST, i, icon, tip, 1);
}

static void on_trust_action(SxWidget *w, int row, int action, void *data)
{
    (void) w; (void) action; (void) data;
    if (row < 0 || row >= N_TRUSTED)
        return;
    trust_remove(TRUSTED[row]);
    trust_read();
}

/* the servers from ~/.ssh/config kept out of millerSX's Computer column, each with Show */
static SxWidget *HIDDEN_LIST;
static char HIDDEN[64][128];
static int N_HIDDEN;

static void hidden_read(void)
{
    char names[64][128], where[64][256];
    static char rows[64][420];
    const char *r[64];
    int n = sx_ssh_servers(names, where, 64);
    N_HIDDEN = 0;
    for (int i = 0; i < n; i++)
        if (sx_server_hidden(names[i], where[i])) {
            snprintf(HIDDEN[N_HIDDEN], sizeof HIDDEN[0], "%.127s", names[i]);
            snprintf(rows[N_HIDDEN], sizeof rows[0], "%.127s\t%.255s%s", names[i], where[i],
                     sx_server_git_host(names[i], where[i]) ? _("   (git only)") : "");
            r[N_HIDDEN] = rows[N_HIDDEN];
            N_HIDDEN++;
        }
    if (!N_HIDDEN) {
        const char *none[] = { _("None: every server in ~/.ssh/config is listed") };
        sx_list_set_items(HIDDEN_LIST, none, 1, -1);
        return;
    }
    sx_list_set_items(HIDDEN_LIST, r, N_HIDDEN, -1);
    static const char *const icon[] = { "view-reveal" }, *const tip[] = { N_("Unhide") };
    for (int i = 0; i < N_HIDDEN; i++)
        sx_list_row_actions(HIDDEN_LIST, i, icon, tip, 1);
}

static void on_hidden_action(SxWidget *w, int row, int action, void *data)
{
    (void) w; (void) action; (void) data;
    if (row < 0 || row >= N_HIDDEN)
        return;
    sx_server_set_hidden(HIDDEN[row], 0);
    hidden_read();
}

/* network bookmarks (sftp://, smb://, rsh://) in the shared bookmarks file (~/.config/gtk-3.0/
 * bookmarks: millerSX's menu, millerX, Thunar), one list per kind, each with ✕; added by hand below */
enum { NK_SFTP, NK_SMB, NK_RSH, NK_N };
static const char *const NK_PREFIX[NK_N] = { "sftp://", "smb://", "rsh://" };
static SxWidget *NB_LIST[NK_N], *NB_ADDR, *NB_NAME, *NB_SAID;
static char NB_LINE[NK_N][32][1200];
static int N_NB[NK_N];

static void nb_file(char *out, size_t n)
{
    sx_config_path("gtk-3.0/bookmarks", out, n);
}

static void nb_read(void)
{
    char fn[1024], line[1200];
    nb_file(fn, sizeof fn);
    FILE *f = fopen(fn, "r");
    static char shown[NK_N][32][1300];
    const char *rows[NK_N][32];
    for (int k = 0; k < NK_N; k++)
        N_NB[k] = 0;
    while (f && fgets(line, sizeof line, f)) {
        line[strcspn(line, "\r\n")] = 0;
        for (int k = 0; k < NK_N; k++) {
            if (strncmp(line, NK_PREFIX[k], strlen(NK_PREFIX[k])) || N_NB[k] >= 32)
                continue;
            int i = N_NB[k]++;
            snprintf(NB_LINE[k][i], sizeof NB_LINE[k][i], "%s", line);
            char uri[1200], plain[1200];
            snprintf(uri, sizeof uri, "%s", line);
            char *sp = strchr(uri, ' ');
            if (sp)
                *sp++ = 0;
            sx_pct_decode(uri, plain, sizeof plain);
            snprintf(shown[k][i], sizeof shown[k][i], "%s\t%s", sp && *sp ? sp : "", plain);
            rows[k][i] = shown[k][i];
        }
    }
    if (f)
        fclose(f);
    static const char *const icon[] = { "edit-delete" }, *const tip[] = { N_("Remove the bookmark") };
    for (int k = 0; k < NK_N; k++) {
        if (!N_NB[k]) {
            const char *none[] = { _("None yet") };
            sx_list_set_items(NB_LIST[k], none, 1, -1);
            continue;
        }
        sx_list_set_items(NB_LIST[k], rows[k], N_NB[k], -1);
        for (int i = 0; i < N_NB[k]; i++)
            sx_list_row_actions(NB_LIST[k], i, icon, tip, 1);
    }
}

/* the file again: without the line drop (or with add at the end) */
static int nb_write(const char *drop, const char *add)
{
    char fn[1024], tmp[1100], line[1200];
    nb_file(fn, sizeof fn);
    snprintf(tmp, sizeof tmp, "%s.new", fn);
    sx_mkdirs_for(fn, 0755);
    FILE *in = fopen(fn, "r"), *out = fopen(tmp, "w");
    if (!out) {
        if (in)
            fclose(in);
        return 0;
    }
    while (in && fgets(line, sizeof line, in)) {
        char l[1200];
        snprintf(l, sizeof l, "%s", line);
        l[strcspn(l, "\r\n")] = 0;
        if (drop && !strcmp(l, drop))
            continue;
        fputs(line, out);
        if (!strchr(line, '\n'))
            fputc('\n', out);
    }
    if (in)
        fclose(in);
    if (add)
        fprintf(out, "%s\n", add);
    if (fclose(out) != 0 || rename(tmp, fn) != 0) {
        remove(tmp);
        return 0;
    }
    return 1;
}

static void on_nb_action(SxWidget *w, int row, int action, void *data)
{
    (void) w; (void) action;
    int k = (int) (intptr_t) data;
    if (row < 0 || row >= N_NB[k])
        return;
    nb_write(NB_LINE[k][row], NULL);
    nb_read();
}

static void on_nb_add(SxWidget *w, void *d)
{
    (void) w; (void) d;
    char addr[1000], name[200];
    snprintf(addr, sizeof addr, "%s", sx_entry_get(NB_ADDR));
    snprintf(name, sizeof name, "%s", sx_entry_get(NB_NAME));
    for (char *e = addr + strlen(addr); e > addr && isspace((unsigned char) e[-1]); )
        *--e = 0;
    int k = -1;
    for (int i = 0; i < NK_N; i++)
        if (!strncmp(addr, NK_PREFIX[i], strlen(NK_PREFIX[i])) && addr[strlen(NK_PREFIX[i])])
            k = i;
    if (k < 0 || strpbrk(addr, "\n\r")) {
        sx_label_set(NB_SAID, _("An address starting with sftp://, smb:// or rsh://, like sftp://server/folder."));
        return;
    }
    if (k == NK_SMB && !strchr(addr + 6, '/')) {
        sx_label_set(NB_SAID, _("An smb address needs the share too: smb://server/share."));
        return;
    }
    char line[1300];                    /* written as GTK writes them: spaces and such %-written */
    size_t o = 0;
    for (const unsigned char *p = (const unsigned char *) addr; *p && o + 4 < sizeof line; p++)
        o += (size_t) ((isalnum(*p) || strchr("-._~/!$&'()*+,;=:@%", *p)) ? snprintf(line + o, sizeof line - o, "%c", *p)
                                                                           : snprintf(line + o, sizeof line - o, "%%%02X", *p));
    for (char *c = name; *c; c++)
        if (*c == '\n' || *c == '\r')
            *c = ' ';
    if (*name)
        snprintf(line + o, sizeof line - o, " %s", name);
    if (!nb_write(NULL, line)) {
        sx_label_set(NB_SAID, _("Couldn't write the bookmarks."));
        return;
    }
    sx_entry_set(NB_ADDR, "");
    sx_entry_set(NB_NAME, "");
    sx_label_set(NB_SAID, _("Added: it's in millerSX's bookmarks now."));
    nb_read();
}

static void sort_read(void)
{
    N_SORT = 0;
    char f[1024], line[1200];
    sort_file(f, sizeof f);
    FILE *fp = fopen(f, "r");
    const char *rows[64];
    static char shown[64][1100];
    while (fp && fgets(line, sizeof line, fp) && N_SORT < 64) {
        line[strcspn(line, "\n")] = 0;
        if (!*line || line[0] == '#')
            continue;
        char *t1 = strchr(line, '\t'), *t2 = t1 ? strchr(t1 + 1, '\t') : NULL;
        if (!t2)
            continue;
        *t1 = 0;
        const char *folder = sort_folder(t2 + 1);
        snprintf(SORT_PATHS[N_SORT], sizeof SORT_PATHS[0], "%s", folder);
        /* TRANSLATORS: a folder sorted its own way: "<folder>\tby <name|size|…>[, reversed]"; keep the tab */
        snprintf(shown[N_SORT], sizeof shown[0], _("%s\tby %s%s"), folder, line, t1[1] == '1' ? _(", reversed") : "");
        rows[N_SORT] = shown[N_SORT];
        N_SORT++;
    }
    if (fp)
        fclose(fp);
    sx_list_set_items(SORT_LIST, rows, N_SORT, N_SORT ? 0 : -1);
    sx_widget_disable(SORT_DEL, !N_SORT);
}

static void on_sort_del(SxWidget *w, void *d)
{
    (void) w; (void) d;
    int i = sx_list_get(SORT_LIST);
    if (i < 0 || i >= N_SORT)
        return;
    char f[1024], tmp[1100], line[1200];
    sort_file(f, sizeof f);
    snprintf(tmp, sizeof tmp, "%s.new", f);
    FILE *in = fopen(f, "r"), *out = fopen(tmp, "w");
    if (!in || !out) {
        if (in)
            fclose(in);
        if (out)
            fclose(out);
        return;
    }
    while (fgets(line, sizeof line, in)) {      /* every line but that folder's */
        char *t1 = strchr(line, '\t'), *t2 = t1 ? strchr(t1 + 1, '\t') : NULL;
        char path[1100] = "";
        if (t2) {
            snprintf(path, sizeof path, "%s", sort_folder(t2 + 1));
            path[strcspn(path, "\n")] = 0;
        }
        if (line[0] != '#' && t2 && !strcmp(path, SORT_PATHS[i]))
            continue;
        fputs(line, out);
    }
    fclose(in);
    if (fclose(out) == 0)
        rename(tmp, f);
    sort_read();
}

/* a helper: there or not, said beside it */
static const char *have(const char *prog, const char *what, char *buf, size_t n)
{
    snprintf(buf, n, "%s%s", _(what), sx_in_path(prog) ? "" : _("   (not installed)"));
    return buf;
}

/* the page in folds, as millerX's Settings has its tabs ("folds, absolutely
 * folds"): one open at a time, Look first */
enum { MF_LOOK, MF_UNLEASH, MF_THUMBS, MF_FOLDERS, MF_PROGRAMS, MF_TOOLS, MF_ACTIONS, MF_NETWORK, MF_TRASH, MF_N };
#define MF_GROUP(i) (40 + (i))
static SxWidget *MF[MF_N];
static SysForm *MFORM;

static void miller_folds_show(void)
{
    for (int i = 0; i < MF_N; i++)
        if (MF[i])
            form_show_group(MFORM, MF_GROUP(i), sx_check_get(MF[i]));
}

static void on_miller_fold(SxWidget *w, void *data)
{
    int k = (int) (intptr_t) data;
    if (sx_check_get(w))                /* one open: the others close */
        for (int i = 0; i < MF_N; i++)
            if (i != k && MF[i])
                sx_check_set(MF[i], 0);
    miller_folds_show();
    sx_window_relayout(w->win);
}

static void miller_fold(SysForm *f, int i, const char *title)
{
    form_group(f, 0);
    MF[i] = sx_fold_header_new(form_window(f), _(title), i == MF_LOOK);   /* titles: N_ below */
    sx_widget_on_change(MF[i], on_miller_fold, (void *) (intptr_t) i);
    form_line_left(f, &MF[i], 1);
    form_group(f, MF_GROUP(i));
}

/* ---- Actions: commands of yours at the bottom of millerSX's right-click menu (../files/actions.c);
 * New action… and Edit open their window (../actiondlg.c), Delete asks first ---- */
static FileAction MACT[ACTION_MAX];
static int N_MACT, ACTIONS_OPEN;        /* after a change: the page anew, this part open */

static void actions_changed(void)
{
    ACTIONS_OPEN = 1;
    sys_go("desktop/programs/millersx");
}

static void on_action_new(SxWidget *w, void *data)
{
    (void) w; (void) data;
    action_window_open(NULL, actions_changed);
}

static void action_delete_answer(int button, const char *text, int ticked, void *data)
{
    (void) text; (void) ticked;
    char *id = data;
    for (int i = 0; button == 1 && i < N_MACT; i++)
        if (!strcmp(MACT[i].id, id)) {
            char s[300];
            snprintf(s, sizeof s, action_delete(&MACT[i]) ? _("\"%s\" is deleted.") : _("Couldn't delete the action."),
                     MACT[i].name);
            sys_status(s);
            actions_changed();
            break;
        }
    free(id);
}

/* a row's icons: Edit opens the window, Delete asks first (as a double click: Edit) */
static void on_action_icon(SxWidget *w, int row, int action, void *data)
{
    (void) data;
    if (row < 0 || row >= N_MACT)
        return;
    if (action == 0) {
        action_window_open(&MACT[row], actions_changed);
        return;
    }
    char q[500];
    snprintf(q, sizeof q, _("Delete \"%.200s\"? Its file (%.60s.txt) goes."), MACT[row].name, MACT[row].id);
    const char *const B[] = { _("Cancel"), _("Delete") };
    SxAskOpts o = { .danger = 1 };
    sx_ask_full(w->win->app, w->win, _("Delete"), q, B, 2, &o, action_delete_answer, strdup(MACT[row].id));
}

static void on_action_open(SxWidget *w, int row, void *data)
{
    on_action_icon(w, row, 0, data);
}

static void build_actions(SysForm *f, SxWindow *win)
{
    SxWidget *add = sx_button_new(win, _("New action…"), SX_BUTTON_ACCENT);
    sx_widget_on_change(add, on_action_new, NULL);
    form_line_left(f, &add, 1);
    form_text(f, N_("Appear in the right-click menu, your actions, your responsibility"));
    SxWidget *list = sx_list_new(win, NULL, 0, -1);
    sx_list_on_action(list, on_action_icon, NULL);
    sx_list_on_activate(list, on_action_open, NULL);
    form_tall(f, list, 75);
    N_MACT = actions_load(MACT, ACTION_MAX);
    if (!N_MACT) {
        const char *none[] = { _("No actions yet") };
        sx_list_set_items(list, none, 1, -1);
        return;
    }
    static char rows[ACTION_MAX][1500];
    const char *r[ACTION_MAX];
    for (int i = 0; i < N_MACT; i++) {
        snprintf(rows[i], sizeof rows[0], "%s\t%s · %s", MACT[i].name, *MACT[i].files ? MACT[i].files : _("every file"),
                 MACT[i].command);
        r[i] = rows[i];
    }
    sx_list_set_items(list, r, N_MACT, -1);
    static const char *const icon[] = { "document-edit", "edit-delete" }, *const tip[] = { N_("Edit"), N_("Delete") };
    for (int i = 0; i < N_MACT; i++)
        sx_list_row_actions(list, i, icon, tip, 2);
}

static void build_miller(SysForm *f)
{
    MFORM = f;
    SxWindow *win = form_window(f);

    miller_fold(f, MF_LOOK, N_("Look"));
    form_setting_check(f, N_("Hidden files at start"), "miller", "hidden", 0);
    form_setting_check(f, N_("Folders above files"), "miller", "folders-first", 1);
    form_setting_number(f, N_("Column width"), "miller", "column-width-pt", 90, 450, N_("pt"), (int) lround(sx_setting_int("miller", "column-width", 230, 120, 600) * 0.75));
    form_setting_number(f, N_("Preview at least"), "miller", "preview-min-pt", 112, 675, N_("pt wide"), (int) lround(sx_setting_int("miller", "preview-min", 280, 150, 900) * 0.75));

    miller_fold(f, MF_UNLEASH, N_("Unleash"));
    {
        static const char *const CL[] = { "touch", "classic", "unleashed" },
                                 *const CL_NAMES[] = { N_("Auto (touch mode: Classic)"),
                                                       N_("Classic: right click selects"),
                                                       N_("Unleashed: right click and drag don't select") };
        form_setting_choice(f, N_("Clicks and drags"), "miller", "clicks", CL, CL_NAMES, 3, "touch");
    }
    form_setting_check(f, N_("Restart prompt after updates"), "miller", "update-notice", 1);

    miller_fold(f, MF_THUMBS, N_("Thumbnails"));
    /* the same as Gallery | Details on top of a folder's preview in millerSX */
    static const char *const VIEW[] = { "off", "on" }, *const VIEW_NAMES[] = { N_("Gallery"), N_("Details") };
    form_setting_choice(f, N_("Folders show"), "miller", "folder-details", VIEW, VIEW_NAMES, 2, "off");
    /* random_guy (LQ): counting a huge folder's size by itself isn't always wanted. A huge one stops
     * after 2 s or 100 000 files (Count all); disks mounted inside only with Count all */
    static const char *const FSIZE[] = { "always", "local", "never" },
                             *const FSIZE_NAMES[] = { N_("Always"), N_("Not on network disks"), N_("Never (a Count button)") };
    form_setting_choice(f, N_("Folder sizes"), "miller", "folder-sizes", FSIZE, FSIZE_NAMES, 3, "local");
    static const char *const SHOW[] = { "always", "local", "never" },
                             *const SHOW_NAMES[] = { N_("Always"), N_("Not on network disks"), N_("Never") };
    form_setting_choice(f, N_("Thumbnails"), "miller", "thumbnails", SHOW, SHOW_NAMES, 3, "local");
    static const char *const SIZE[] = { "tiny", "small", "medium", "large" },
                             *const SIZE_NAMES[] = { N_("Tiny (64)"), N_("Small (100)"), N_("Medium (200)"), N_("Large (400)") };
    form_setting_choice(f, N_("Size"), "miller", "thumbnail-size", SIZE, SIZE_NAMES, 4, "medium");
    form_setting_check(f, N_("A name under each thumbnail"), "miller", "thumbnail-names", 1);
    char hb[2][200];
    form_setting_check(f, have("ffmpeg", N_("ffmpeg (videos, covers, HEIC)"), hb[0], sizeof hb[0]), "miller",
                       "use-ffmpeg", 1);
    form_setting_check(f, have("pdftoppm", N_("pdftoppm (PDF)"), hb[1], sizeof hb[1]), "miller", "use-pdftoppm", 1);
    static char bl[200];                /* Blender's helper is often in /opt/blender*: say so */
    const char *bp = sx_pic_blender_path();
    snprintf(bl, sizeof bl, "%s", bp ? _("blender-thumbnailer (.blend pictures)") : _("blender-thumbnailer (.blend): not installed"));
    form_setting_check(f, bl, "miller", "use-blender", 1);
    form_text(f, N_("Shared with Thunar & other file managers"));
    form_setting_check(f, N_("Tidy the cache once a day"), "miller", "cache-clean", 1);
    form_setting_number(f, N_("Largest"), "miller", "cache-max-mb", 50, 100000, N_("MB"), 1024);
    form_setting_number(f, N_("Unused for"), "miller", "cache-max-days", 7, 3650, N_("days, then it goes"), 180);
    thumbs_dir();
    CACHE_NOW = sx_label_new(win, "", SX_LABEL_NORMAL);
    SxWidget *clear = sx_button_new(win, _("Clear…"), SX_BUTTON_NORMAL);
    sx_widget_on_change(clear, on_cache_clear, NULL);
    SxWidget *cl[] = { CACHE_NOW, clear };
    form_line(f, N_("Its size"), cl, 2);
    cache_show();

    miller_fold(f, MF_FOLDERS, N_("Folders"));
    form_text(f, N_("Set in millerSX: right click → Sort"));
    SORT_LIST = sx_list_new(win, NULL, 0, -1);
    form_tall(f, SORT_LIST, 90);
    SORT_DEL = sx_button_new(win, _("Sort by name again"), SX_BUTTON_NORMAL);
    sx_widget_on_change(SORT_DEL, on_sort_del, NULL);
    form_row(f, NULL, SORT_DEL);
    sort_read();

    miller_fold(f, MF_PROGRAMS, N_("Programs"));
    static const char *const REC[] = { "name", "content" },
                             *const REC_NAMES[] = { N_("By name"), N_("By content too") };
    form_setting_choice(f, N_("Recognise files"), "miller", "recognise", REC, REC_NAMES, 2, "name");
    form_text(f, N_("Not a virus scanner"));
    form_setting_check(f, N_("Ask before running programs"), "miller", "ask-programs", 1);
    form_setting_check(f, N_("Trust system programs (owned by root)"), "miller", "trust-system", 1);
    form_text(f, N_("By SHA-256, changed ones ask again"));
    TRUST_LIST = sx_list_new(win, NULL, 0, -1);
    sx_list_on_action(TRUST_LIST, on_trust_action, NULL);
    form_tall(f, TRUST_LIST, 75);
    trust_read();
    char pk[200];
    form_setting_check(f, have("pkexec", N_("pkexec (Open as root)"), pk, sizeof pk), "miller", "use-pkexec", 1);

    miller_fold(f, MF_TOOLS, N_("Tools"));
    form_setting_check(f, N_("Git in the context menu"), "miller", "git", 0);
    form_setting_check(f, N_("Git colours"), "miller", "git-colours", 0);
    form_text(f, N_("New green, changed red. Not as root"));
    form_setting_check(f, N_("Automount"), "miller", "automount", 0);
    form_text(f, N_("Not for encrypted drives"));

    miller_fold(f, MF_ACTIONS, N_("Actions"));
    build_actions(f, win);

    miller_fold(f, MF_NETWORK, N_("Network"));
    form_text(f, N_("Hidden ones: sftp://name/"));
    HIDDEN_LIST = sx_list_new(win, NULL, 0, -1);
    sx_list_on_action(HIDDEN_LIST, on_hidden_action, NULL);
    form_tall(f, HIDDEN_LIST, 60);
    hidden_read();
    form_text(f, N_("Ctrl+D adds one"));
    static const char *const NK_TITLE[NK_N] = { N_("sftp (ssh)"), N_("smb (Windows, NAS)"), N_("rsh (no encryption)") };
    for (int k = 0; k < NK_N; k++) {
        form_text(f, NK_TITLE[k]);
        NB_LIST[k] = sx_list_new(win, NULL, 0, -1);
        sx_list_on_action(NB_LIST[k], on_nb_action, (void *) (intptr_t) k);
        form_tall(f, NB_LIST[k], 52.5);
    }
    NB_ADDR = sx_entry_new(win, "", _("sftp://server/folder, smb://nas/share, rsh://host"));
    NB_NAME = sx_entry_new(win, "", _("Name (or empty)"));
    SxWidget *add = sx_button_new(win, _("Add"), SX_BUTTON_NORMAL);
    sx_widget_on_change(add, on_nb_add, NULL);
    SxWidget *line[] = { NB_ADDR, NB_NAME, add };
    form_line(f, N_("Add"), line, 3);
    NB_SAID = sx_label_new(win, "", SX_LABEL_NORMAL);
    form_row(f, NULL, NB_SAID);
    nb_read();

    /* the trash: in the toolbar, in the bookmarks, a cat or the bin (brobr: one click away) */
    miller_fold(f, MF_TRASH, N_("Trash"));
    form_setting_check(f, N_("A trash button in the toolbar"), "miller", "trash-button", 1);
    form_text(f, N_("Click opens, right click empties"));
    form_setting_check(f, N_("The trash in the bookmarks"), "miller", "trash-bookmark", 1);
    {
        static const char *const TI[] = { "cat", "bin" }, *const TI_NAMES[] = { N_("A cat"), N_("A bin") };
        form_setting_choice(f, N_("Icon"), "miller", "trash-icon", TI, TI_NAMES, 2, "cat");
    }
    form_text(f, N_("Asleep: empty. Sick: full"));
    form_group(f, 0);
    if (ACTIONS_OPEN && MF[MF_ACTIONS]) {   /* back from New action… or Edit: there again */
        for (int i = 0; i < MF_N; i++)
            if (MF[i])
                sx_check_set(MF[i], i == MF_ACTIONS);
        ACTIONS_OPEN = 0;
    }
    miller_folds_show();
}

/* another thumbnail size chosen: the one from Ctrl+wheel in millerSX (thumbnail-size-pt) goes */
static int miller_apply(SysForm *f, char *msg, int len)
{
    int pt = sx_setting_int("miller", "thumbnail-size-pt", 0, 1, 1000);
    if (pt && tile_nearest(pt) != tile_named(sx_setting_get("miller", "thumbnail-size")))
        sx_setting_remove("miller", "thumbnail-size-pt");
    return form_theme_apply(f, msg, len);
}

const SysPage page_miller = {
    .area = N_("Desktop"), .name = N_("millerSX"), .id = "desktop/programs/millersx",
    .words = "millersx files file manager miller columns hidden folders first sort width thumbnails gallery "
             "size names ffmpeg pdftoppm pdf video unleash git automount network servers "
             "bookmarks sftp smb rsh trusted trash bin cat",
    .about = "The file manager: what it shows when it opens.",
    .build = build_miller, .load = form_theme_load, .apply = miller_apply,
};

/* slynxedit: two tabs, its settings and its keys (apps/edit/keys.h; the lines are System → Keys', keyset.h) */
static const SlynxKey *edit_key(int i)
{
    return &EDIT_KEYS[i].k;
}

static const KeySet EDIT_SET = { .prog = "edit", .n = EDIT_N_KEYS, .at = edit_key, .parse = edit_key_parse,
                                 .format = edit_key_format, .fixed = edit_key_fixed };
_Static_assert(EDIT_N_KEYS <= KEYS_MOST, "keyset.h: KEYS_MOST");

enum { EDIT_SETTINGS = 1, EDIT_KEYS_TAB = 2 };
static int EDIT_TAB = EDIT_SETTINGS;
static SysForm *EDIT_FORM;

static void on_edit_tab(SxWidget *w, void *data)
{
    (void) data;
    EDIT_TAB = sx_tabs_get(w) + 1;
    form_show_tab(EDIT_FORM, EDIT_TAB);
}

static void edit_load(SysForm *f)
{
    keyset_load(f, &EDIT_SET);
    form_show_tab(f, EDIT_TAB);
}

static void edit_focus(SysForm *f)
{
    keyset_focus(f, &EDIT_SET);
}

static int edit_apply(SysForm *f, char *msg, int len)
{
    return keyset_apply(f, &EDIT_SET, msg, len);
}

static void build_edit(SysForm *f)
{
    static const char *const TABS[] = { N_("Settings"), N_("Keys") };
    EDIT_FORM = f;
    EDIT_TAB = sys_page_tab_index(TABS, 2, EDIT_TAB - 1) + 1;
    SxWidget *tabs = sx_tabs_new(form_window(f), TABS, 2, EDIT_TAB - 1);
    sx_widget_on_change(tabs, on_edit_tab, NULL);
    form_header(f, tabs);
    form_tab(f, EDIT_KEYS_TAB);
    form_column(f, FORM_TOP);
    keyset_build(f, &EDIT_SET);
    form_tab(f, EDIT_SETTINGS);
    form_column(f, 0);
    form_heading(f, N_("At start"));
    {                                   /* a new document; the folder after */
        static const char *const V[] = { "new", "last" };
        static const char *const N[] = { N_("A new document"), N_("Last session") };
        form_setting_choice(f, N_("Opens with"), "edit", "start", V, N, 2, "new");
    }
    form_heading(f, N_("Tab key"));
    form_setting_number(f, N_("Width"), "edit", "tab-width", 1, 16, N_("spaces"), 4);
    form_setting_check(f, N_("Tab types spaces"), "edit", "spaces", 1);
    form_setting_check(f, N_("Indent new lines"), "edit", "auto-indent", 1);
    form_heading(f, N_("Colours"));
    {                                   /* code in the desktop theme's colours or the terminal theme's (lib/w_code.c), kept
                                         * with the terminal's: AIcoveSX's code & millerSX's Compare read it too */
        static const char *const V[] = { "off", "on" }, *const N[] = { N_("Theme"), "slynxterm" };
        form_setting_choice(f, N_("Colours from"), "terminal", "code", V, N, 2, "off");
        form_tip(f, N_("Also for code in AIcoveSX and in millerSX's Compare."));
    }
    form_column(f, 1);
    form_heading(f, N_("Spaces"));
    form_setting_check(f, N_("Show spaces and tabs"), "edit", "show-spaces", 0);
    form_setting_check(f, N_("Trim line ends on save"), "edit", "trim-trailing", 1);
    form_setting_check(f, N_("Wrap long lines"), "edit", "wrap", 1);
    form_setting_check(f, N_("Line numbers"), "edit", "line-numbers", 1);
    form_setting_check(f, N_("Show indentation lines"), "edit", "indent-lines", 0);
    form_heading(f, N_("Suggestions"));
    form_setting_toggle(f, N_("Suggestions as you type"), "edit", "suggest", 0);
    {
        static const char *const V[] = { "right", "tab" }, *const N[] = { N_("→"), N_("Tab") };
        form_setting_checks(f, N_("Accept with"), "edit", "suggest-keys", V, N, 2, "right");
    }
    form_tab(f, 0);
    form_show_tab(f, EDIT_TAB);
}

const SysPage page_edit = {
    .area = N_("Desktop"), .name = N_("slynxedit"), .id = "desktop/programs/slynxedit",
    .words = "slynxedit editor code text tab width spaces indent whitespace trailing trim show start session last time new document "
             "suggestions complete completion autocomplete words keys shortcuts keyboard find replace search go to line comment duplicate "
             "colours colors theme slynxterm terminal",
    .about = "The text editor: what the Tab key types.",
    .build = build_edit, .load = edit_load, .apply = edit_apply, .focus = edit_focus,
};


/* ---- slynxmail's tags (lib/tags.c: ~/.config/slynx/tags): yours, a row each: name, colour, ↑ ↓,
 * Delete; New tag. Saved with Apply: a new one gets its key then, a renamed one keeps its key (and its
 * old name, so contacts that say it still find it), a deleted one is retired (off every mail). Tags made
 * meanwhile in slynxmail or a contact, and any past the rows here, stay ---- */
#define TAG_ROWS 32
#define TAG_MOST 64                     /* as many as slynxmail has */
#define G_TAG 20                        /* rows 20 … 51 (a form has groups 1 … 63) */
static struct {
    SysForm *form;
    SxTag t[TAG_ROWS], was[TAG_ROWS];       /* the rows; as they were read (by key: renamed?) */
    int n, n_was;
    SxTag gone[TAG_ROWS];
    int n_gone;
    SxWidget *name[TAG_ROWS], *up[TAG_ROWS], *down[TAG_ROWS], *del[TAG_ROWS], *add;
    SxColorField *col[TAG_ROWS];
    int filling;
} TG;

static void tg_from_widgets(void)
{
    for (int i = 0; i < TG.n; i++) {
        snprintf(TG.t[i].name, sizeof TG.t[i].name, "%s", sx_entry_get(TG.name[i]));
        const char *c = sx_color_field_get(TG.col[i]);
        if (c && *c == '#' && strlen(c) == 7)
            snprintf(TG.t[i].colour, sizeof TG.t[i].colour, "%s", c);
    }
}

static void tg_show(void)
{
    TG.filling = 1;
    for (int i = 0; i < TAG_ROWS; i++) {
        int on = i < TG.n;
        form_show_group(TG.form, G_TAG + i, on);
        if (!on)
            continue;
        sx_entry_set(TG.name[i], TG.t[i].name);
        sx_color_field_set(TG.col[i], TG.t[i].colour);
        sx_widget_disable(TG.up[i], i == 0);
        sx_widget_disable(TG.down[i], i == TG.n - 1);
    }
    sx_widget_disable(TG.add, TG.n >= TAG_ROWS);
    TG.filling = 0;
    sx_window_relayout(form_window(TG.form));
}

static void tg_read(void)
{
    TG.n = TG.n_was = sx_tags(TG.t, TAG_ROWS);
    memcpy(TG.was, TG.t, sizeof TG.t);
    TG.n_gone = 0;
}

static void tg_changed(SxWidget *w, void *d)
{
    (void) d;
    if (TG.filling)
        return;
    tg_from_widgets();
    for (int i = 0; i < TG.n; i++) {
        if (w == TG.up[i] || w == TG.down[i]) {     /* the order: the first one colours a row first */
            int j = w == TG.up[i] ? i - 1 : i + 1;
            if (j < 0 || j >= TG.n)
                return;
            SxTag x = TG.t[i];
            TG.t[i] = TG.t[j], TG.t[j] = x;
            tg_show();
            break;
        }
        if (w == TG.del[i]) {               /* a saved one: retired with Apply */
            if (*TG.t[i].key && TG.n_gone < TAG_ROWS)
                TG.gone[TG.n_gone++] = TG.t[i];
            memmove(&TG.t[i], &TG.t[i + 1], sizeof *TG.t * (size_t) (TG.n - i - 1));
            TG.n--;
            tg_show();
            break;
        }
    }
    if (w == TG.add && TG.n < TAG_ROWS) {   /* a new one: named here, its key with Apply */
        memset(&TG.t[TG.n], 0, sizeof TG.t[0]);
        sx_tag_colour(form_window(TG.form)->app, TG.n, TG.t[TG.n].colour);
        TG.n++;
        tg_show();
        sx_window_focus(form_window(TG.form), TG.name[TG.n - 1]);
    }
    form_changed(TG.form);
}

static void tg_colour(SxColorField *cf, void *d)
{
    (void) cf, (void) d;
    if (!TG.filling)
        form_changed(TG.form);
}

/* made in slynxmail or a contact while this page is open: shown, unless you're changing something here
 * (Apply keeps them) */
static void tg_heard(SxApp *app, const char *prog, void *d)
{
    (void) app, (void) d;
    if (strcmp(prog, "tags") || !TG.form || form_dirty(TG.form))
        return;
    tg_read();
    tg_show();
}

static void tg_free(SysForm *f, void *d)
{
    (void) d;
    form_window(f)->app->on_settings = NULL;
    for (int i = 0; i < TAG_ROWS; i++)
        sx_color_field_free(TG.col[i]);
    memset(&TG, 0, sizeof TG);
}

static void load_mail(SysForm *f)
{
    form_theme_load(f);
    tg_read();
    tg_show();
}

/* a new tag's key: none that a tag here or in the file has */
static int made_key(SxApp *app, const SxTag *out, int n, const SxTag *now, int n_now, const char *name, SxTag *made)
{
    static SxTag all[2 * TAG_MOST];
    if (!sx_tag_make(app, out, n, name, made))
        return 0;
    memcpy(all, out, sizeof *all * (size_t) n);
    memcpy(all + n, now, sizeof *all * (size_t) n_now);
    for (int i = n; i < n + n_now; i++)     /* only their keys count: a name may be free again */
        all[i].name[0] = 0, all[i].n_aka = 0;
    return sx_tag_make(app, all, n + n_now, name, made);
}

static int apply_mail(SysForm *f, char *msg, int len)
{
    int ok = form_theme_apply(f, msg, len);
    tg_from_widgets();
    static SxTag out[TAG_MOST], now[TAG_MOST];
    int n = 0, n_now = sx_tags(now, TAG_MOST);      /* the file as it is now */
    for (int i = 0; i < TG.n; i++)
        sx_trim(TG.t[i].name);
    for (int i = 0; i < TG.n; i++) {
        const char *nm = TG.t[i].name;
        if (!*nm)
            continue;                       /* a row left without a name: not a tag */
        for (int k = 0; k < n; k++)
            if (!strcasecmp(out[k].name, nm)) {
                snprintf(msg, (size_t) len, _("Two tags are called %s."), nm);
                return 0;
            }
        SxTag t = TG.t[i];
        snprintf(t.name, sizeof t.name, "%s", nm);
        const SxTag *w = *t.key ? sx_tag_keyed(TG.was, TG.n_was, t.key) : NULL;
        if (!w || strcasecmp(w->name, t.name))      /* a new name: not one another tag had (contacts may say it) */
            for (int k = 0; k < TG.n; k++) {
                const SxTag *o = &TG.t[k], *ow = *o->key ? sx_tag_keyed(TG.was, TG.n_was, o->key) : NULL;
                int old = k != i && ow && !strcasecmp(ow->name, t.name) && strcasecmp(o->name, t.name);   /* renamed just now */
                for (int a = 0; k != i && a < o->n_aka; a++)
                    old |= !strcasecmp(o->aka[a], t.name);
                if (old && *o->name) {
                    snprintf(msg, (size_t) len, _("%s is an old name of %s: take another one."), t.name, o->name);
                    return 0;
                }
            }
        if (!*t.key) {                      /* new: its key now */
            const SxTag *had = sx_tag_named(now, n_now, t.name);
            SxTag made;
            if (had && !sx_tag_keyed(TG.t, TG.n, had->key) && !sx_tag_keyed(TG.gone, TG.n_gone, had->key)) {
                if (strcasecmp(had->name, t.name)) {
                    snprintf(msg, (size_t) len, _("%s is an old name of %s: take another one."), t.name, had->name);
                    return 0;
                }
                snprintf(made.colour, sizeof made.colour, "%s", t.colour);
                t = *had;                   /* made elsewhere meanwhile: that one, in the colour here */
                snprintf(t.colour, sizeof t.colour, "%s", made.colour);
            } else if (!made_key(form_window(f)->app, out, n, now, n_now, t.name, &made)) {
                snprintf(msg, (size_t) len, _("Two tags are called %s."), nm);
                return 0;
            } else
                snprintf(t.key, sizeof t.key, "%s", made.key);
        } else {                            /* renamed: the old name stays known (contacts that say it) */
            if (w && strcasecmp(w->name, t.name)) {
                memmove(&t.aka[1], &t.aka[0], sizeof t.aka[0] * (SX_TAG_AKA - 1));
                snprintf(t.aka[0], sizeof t.aka[0], "%s", w->name);
                t.n_aka = t.n_aka < SX_TAG_AKA ? t.n_aka + 1 : SX_TAG_AKA;
            }
        }
        out[n++] = t;
    }
    for (int i = 0; i < n_now && n < TAG_MOST; i++)     /* the file's others: made meanwhile, or past the rows */
        if (!sx_tag_keyed(TG.t, TG.n, now[i].key) && !sx_tag_keyed(TG.gone, TG.n_gone, now[i].key) &&
            !sx_tag_keyed(out, n, now[i].key)) {
            for (int k = 0; k < n; k++)
                if (!strcasecmp(out[k].name, now[i].name)) {
                    snprintf(msg, (size_t) len, _("Two tags are called %s."), now[i].name);
                    return 0;
                }
            out[n++] = now[i];
        }
    if (!sx_tags_save(form_window(f)->app, out, n, TG.gone, TG.n_gone)) {
        snprintf(msg, (size_t) len, "%s", _("Couldn't save the tags (~/.config/slynx/tags)."));
        return 0;
    }
    tg_read();
    tg_show();
    return ok;
}

/* slynxmail: ~/.config/slynx/slynxmail (its mailboxes are in its own window: Mailboxes ▾) */
static void build_mail(SysForm *f)
{
    form_heading(f, N_("HTML mails"));
    form_text(f, N_("Private: nothing remote. Full: remote images. No JavaScript, no cookies"));
    static const char *const V[] = { "firefox", "chromium" };
    static const char *const N[] = { "Firefox", "Chromium" };
    form_setting_choice(f, N_("Open in"), "slynxmail", "html-browser", V, N, 2, "firefox");
    form_heading(f, N_("Trash"));
    {
        static const char *const TI[] = { "cat", "bin" }, *const TI_NAMES[] = { N_("A cat"), N_("A bin") };
        form_setting_choice(f, N_("Icon"), "slynxmail", "trash-icon", TI, TI_NAMES, 2, "cat");
    }
    form_setting_number(f, N_("Empty every"), "slynxmail", "trash-every", 0, 365, N_("days (0: only when asked)"), 0);
    form_heading(f, N_("New mail"));
    form_setting_slider(f, N_("Check every"), "slynxmail", "check-every", 1, 120, N_("min"), 5);
    {
        static const char *const NV[] = { "off", "all", "known" },
                          *const NN[] = { N_("Off"), N_("From everyone"), N_("Only from people I wrote to") };
        form_setting_choice(f, N_("Tell me"), "slynxmail", "notify", NV, NN, 3, "off");
    }
    form_column(f, 1);
    form_heading(f, N_("Tags"));
    form_text(f, N_("The first tag sets the colour"));
    SxWindow *win = form_window(f);
    TG.form = f;
    for (int i = 0; i < TAG_ROWS; i++) {
        form_group(f, G_TAG + i);
        TG.name[i] = sx_entry_new(win, "", _("Name"));
        sx_entry_chars(TG.name[i], 14);
        TG.col[i] = sx_color_field_new(win, tg_colour, NULL);
        SxWidget **cw;
        int nc = sx_color_field_widgets(TG.col[i], &cw);
        TG.up[i] = sx_button_new(win, _("↑"), SX_BUTTON_NORMAL);
        TG.down[i] = sx_button_new(win, _("↓"), SX_BUTTON_NORMAL);
        TG.del[i] = sx_button_new(win, _("Delete"), SX_BUTTON_NORMAL);
        SxWidget *row[8];
        int k = 0;
        row[k++] = TG.name[i];
        for (int c = 0; c < nc && c < 2; c++)
            row[k++] = cw[c];
        row[k++] = TG.up[i], row[k++] = TG.down[i], row[k++] = TG.del[i];
        form_line_left(f, row, k);
        sx_entry_on_edit(TG.name[i], tg_changed, NULL);     /* every letter: Apply is there at once */
        sx_widget_on_change(TG.up[i], tg_changed, NULL);
        sx_widget_on_change(TG.down[i], tg_changed, NULL);
        sx_widget_on_change(TG.del[i], tg_changed, NULL);
    }
    form_group(f, 0);
    TG.add = sx_button_new(win, _("New tag"), SX_BUTTON_NORMAL);
    sx_widget_on_change(TG.add, tg_changed, NULL);
    form_line_left(f, &TG.add, 1);
    form_on_free(f, tg_free, NULL);
    win->app->on_settings = tg_heard;
}

const SysPage page_mail = {
    .area = N_("Desktop"), .name = N_("slynxmail"), .id = "desktop/programs/slynxmail",
    .words = "slynxmail mail email html browser firefox chromium locked sandbox links trash empty cat bin icon days new mail check interval minutes notification notify tell known people "
             "tags tag colour color label category categories groups filter",
    .about = "The mail program: which browser shows HTML mails, locked.",
    .build = build_mail, .load = load_mail, .apply = apply_mail,
};

/* slynxshot's folder: Choose… asks millerSX for one, starting where it is now (else Pictures) */
static SxWidget *SHOT_FOLDER;
static int SHOT_CHOOSING;

static void shot_chosen(SxApp *a, int code, const char *out, void *data)
{
    (void) a; (void) data;
    SHOT_CHOOSING = 0;
    char p[1024] = "";
    if (code == 0 && out)
        snprintf(p, sizeof p, "%.*s", (int) strcspn(out, "\n"), out);
    struct stat st;
    if (!*p || !SHOT_FOLDER || stat(p, &st) != 0 || !S_ISDIR(st.st_mode))
        return;
    sx_entry_set(SHOT_FOLDER, p);
    sx_widget_changed(SHOT_FOLDER);     /* as if typed: kept, and Apply knows */
}

static void shot_choose(SxWidget *w, void *data)
{
    (void) data;
    if (SHOT_CHOOSING)
        return;
    char start[1024];
    const char *now = sx_entry_get(SHOT_FOLDER), *home = getenv("HOME");
    struct stat st;
    if (*now)
        snprintf(start, sizeof start, "%s", now);
    else
        snprintf(start, sizeof start, "%s/Pictures", home ? home : "");
    if (stat(start, &st) != 0 || !S_ISDIR(st.st_mode))
        snprintf(start, sizeof start, "%s", home ? home : "/");
    char *argv[] = { "millersx", "--choose", "folder", start, NULL };
    if (sx_run_async(w->win->app, argv, NULL, NULL, SX_RUN_QUIET, shot_chosen, NULL) >= 0)
        SHOT_CHOOSING = 1;
}

static void build_shot(SysForm *f)
{
    static const char *const AREA[] = { "screen", "window", "region" },
                             *const AREA_NAMES[] = { N_("Entire screen"), N_("Active window"), N_("Select a region") };
    form_heading(f, N_("Keys"));
    form_slynx_only(f);                 /* slynx-wm takes them */
    form_setting_choice(f, N_("Snip key"), "shot", "snip", AREA, AREA_NAMES, 3, "region");
    form_setting_choice(f, N_("Print key"), "shot", "print", AREA, AREA_NAMES, 3, "screen");
    static const char *const AFTER[] = { "ask", "both", "save", "copy" },
                             *const AFTER_NAMES[] = { N_("Show it"), N_("Save + copy"),
                                                      N_("Save"), N_("Copy") };
    form_setting_choice(f, N_("After a key"), "shot", "after", AFTER, AFTER_NAMES, 4, "ask");
    form_column(f, 1);                  /* the keys left, the menu's way right */
    form_heading(f, N_("From the menu"));
    form_setting_choice(f, N_("Area"), "shot", "area", AREA, AREA_NAMES, 3, "screen");
    form_setting_number(f, N_("Delay"), "shot", "delay", 0, 60, N_("seconds"), 0);
    form_heading(f, N_("Picture"));     /* from the menu or by a key */
    form_setting_check(f, N_("Include pointer"), "shot", "pointer", 0);
    SHOT_FOLDER = form_setting_text_field(f, "shot", "folder", N_("your Pictures folder"), "");
    sx_entry_chars(SHOT_FOLDER, 18);    /* Choose… beside it, in the half the column has */
    SxWidget *choose = sx_button_new(form_window(f), _("Choose…"), SX_BUTTON_NORMAL);
    sx_widget_on_change(choose, shot_choose, NULL);
    SxWidget *line[] = { SHOT_FOLDER, choose };
    form_line(f, N_("Folder"), line, 2);
    form_setting_number(f, N_("JPG quality"), "shot", "jpg-quality", 50, 100, N_("higher: sharper, bigger"), 90);
}

const SysPage page_shot = {
    .area = N_("Desktop"), .name = N_("slynxshot"), .id = "desktop/programs/slynxshot",
    .words = "slynxshot screenshot screen shot picture snip print key region window clipboard crop pen blur",
    .about = "Pictures of the screen: what the keys take, and where they go.",
    .build = build_shot, .load = form_theme_load, .apply = form_theme_apply,
};

/* slynxmedia: where its projects go, frames a second, the preview (apps/media) */
static void build_media(SysForm *f)
{
    form_heading(f, N_("Projects"));
    form_setting_path(f, N_("Folder"), "media", "projects", "~/slynxmedia", "", 0);
    form_text(f, N_("For new projects"));
    form_heading(f, N_("Recording"));
    static const char *const FPS[] = { "30", "60" }, *const FPS_NAMES[] = { N_("30 fps"), N_("60 fps") };
    form_setting_choice(f, N_("Frames a second"), "media", "fps", FPS, FPS_NAMES, 2, "30");
    form_setting_check(f, N_("Preview on at start"), "media", "preview", 0);
    form_heading(f, N_("Replay buffer"));
    form_setting_check(f, N_("Keep the last seconds"), "media", "replay", 0);
    form_setting_number(f, N_("How many"), "media", "replay-seconds", 10, 600, N_("seconds"), 30);
    form_text(f, N_("Records all the time, costs GPU + disk"));
    form_heading(f, N_("Keys"));
    form_text(f, N_("slynxmedia --record, --pause, --replay"));
}

const SysPage page_media = {
    .area = N_("Desktop"), .name = N_("slynxmedia"), .id = "desktop/programs/slynxmedia",
    .words = "slynxmedia record recording screen video sound microphone mic projects folder fps frames preview stream "
             "replay buffer last seconds keys shortcut",
    .about = "Recording the screen: where the projects go, frames a second, the preview.",
    .build = build_media, .load = form_theme_load, .apply = form_theme_apply,
};

/* slynxkbd: the on-screen keyboard (apps/kbd), off unless switched on here */
static void build_osk(SysForm *f)
{
    form_start_yourself(f);
    form_setting_toggle(f, N_("On-screen keyboard"), "osk", "enabled", 0);
    static const char *const SZ[] = { "small", "medium", "large" },
                             *const SZ_NAMES[] = { N_("Small"), N_("Medium"), N_("Large") };
    form_setting_choice(f, N_("Size"), "osk", "size", SZ, SZ_NAMES, 3, "medium");
    form_text(f, N_("Shift, Ctrl, Alt: tap twice locks"));
}

const SysPage page_osk = {
    .area = N_("Desktop"), .name = N_("slynxkbd"), .id = "desktop/programs/slynxkbd",
    .words = "slynxkbd on-screen onscreen screen keyboard virtual touch tablet keys svkbd osk",
    .about = "The on-screen keyboard: on or off, and its size.",
    .build = build_osk, .load = form_theme_load, .apply = form_theme_apply,
};

/* slynxlock: the locked screen, what it shows besides the password line (when it locks: Power).
 * Under the line: a fortune, or the MOTD, or nothing; the fortune from the collections ticked here
 * (none: fortune's own) and only with the words given (SCerovec: "-m Twain") */
static SxWidget *LOCK_FROM, *LOCK_WORDS, *LOCK_COLL[64];
static int LOCK_N;

static void lock_grey(void)
{
    int on = sx_setting_bool("lock", "fortune", 1);
    const char *src = sx_setting_get("lock", "text");
    int fortune = on && !(src && !strcmp(src, "motd"));
    if (LOCK_FROM)
        sx_widget_disable(LOCK_FROM, !on);
    if (LOCK_WORDS)
        sx_widget_disable(LOCK_WORDS, !fortune);
    for (int i = 0; i < LOCK_N; i++)
        sx_widget_disable(LOCK_COLL[i], !fortune);
}

static void lock_on_set(SysForm *f, const char *var)
{
    (void) f;
    if (!strcmp(var, "fortune") || !strcmp(var, "text"))
        lock_grey();
}

static void lock_load(SysForm *f)
{
    form_theme_load(f);
    lock_grey();
}

static SxWidget *widget_link(SysForm *f, const char *label, const char *page);

static void build_lock(SysForm *f)
{
    static char names[64][64], labels[64][80];
    LOCK_FROM = LOCK_WORDS = NULL;
    form_theme_on_set(f, lock_on_set);
    form_heading(f, N_("Widgets"));
    form_setting_toggle(f, N_("A text under the line"), "lock", "fortune", 1);   /* off: not even run */
    static const char *const FROM[] = { "fortune", "motd" },
                             *const FROM_NAMES[] = { N_("A fortune"), N_("The MOTD (/etc/motd)") };
    form_setting_choice(f, N_("From"), "lock", "text", FROM, FROM_NAMES, 2, "fortune");
    LOCK_FROM = form_bound_widget(f);
    char fp[PATH_MAX];
    int have = sx_which("fortune", fp, sizeof fp) || access("/usr/games/fortune", X_OK) == 0;
    LOCK_N = have ? sx_fortune_collections(names, 64) : 0;
    if (!have)
        form_text(f, N_("fortune not installed (bsd-games, fortune-mod)"));
    else {
        form_text(f, N_("None: default. -o: offensive"));
        for (int i = 0; i < LOCK_N; i++) {
            char key[80];
            snprintf(labels[i], sizeof labels[i], "%.63s", names[i]);
            snprintf(key, sizeof key, "fortune-%.63s", names[i]);
            form_setting_check(f, labels[i], "lock", key, 0);
            LOCK_COLL[i] = form_bound_widget(f);
        }
        form_setting_text(f, N_("Only with the words"), "lock", "fortune-words", N_("e.g. Twain, Wilde"), "");
        LOCK_WORDS = form_bound_widget(f);
        form_text(f, N_("Comma separated"));
    }
    lock_grey();
    form_column(f, 1);
    form_heading(f, N_("Security"));
    form_setting_toggle(f, N_("Sleep from the locked screen"), "lock", "sleep", 0);
    form_setting_toggle(f, N_("Restart and shut down from the locked screen"), "lock", "shutdown", 0);
    SxWidget *link[] = { widget_link(f, N_("Lock before sleep…"), "system/power") };
    form_line_left(f, link, 1);
    form_column(f, 0);
}

const SysPage page_lock = {
    .area = N_("Desktop"), .name = N_("slynxlock"), .id = "desktop/programs/slynxlock",
    .words = "slynxlock lock screen locked password fortune cookie quote bsd-games motd collections words twain security suspend sleep restart shutdown",
    .about = "The locked screen: what it shows besides the password line.",
    .build = build_lock, .load = lock_load, .apply = form_theme_apply,
};

/* ---- slynxcal's holidays: Fetch now (only here: slynxcal never goes online). Last year, this
 * year and the next of the country (three months shown can reach into the years around), from Nager.Date (free for non-commercial use; only the country and the year
 * go out), into ~/.cache/slynx/holidays/CC-YEAR.json ---- */
static struct {
    int busy, year, step;
    char cc[4], tmp[1200], dst[1100];
} HF;

static void hol_dir(char *out, size_t n)
{
    const char *x = getenv("XDG_CACHE_HOME"), *h = getenv("HOME");
    if (x && *x == '/')
        snprintf(out, n, "%s/slynx/holidays", x);
    else
        snprintf(out, n, "%s/.cache/slynx/holidays", h ? h : "");
}

/* the country to fetch: the field, else the locale's (el_GR → GR) */
static int hol_cc(char *cc)
{
    const char *v = sx_setting_get("cal", "country");
    char loc[64] = "";
    cc[0] = 0;
    if (v && strlen(v) == 2 && isalpha((unsigned char) v[0]) && isalpha((unsigned char) v[1])) {
        cc[0] = (char) toupper((unsigned char) v[0]), cc[1] = (char) toupper((unsigned char) v[1]), cc[2] = 0;
        return 1;
    }
    sx_locale_chosen(loc, sizeof loc);
    if (!*loc) {
        const char *e = getenv("LANG");
        snprintf(loc, sizeof loc, "%s", e ? e : "");
    }
    const char *u = strchr(loc, '_');
    if (u && isupper((unsigned char) u[1]) && isupper((unsigned char) u[2])) {
        cc[0] = u[1], cc[1] = u[2], cc[2] = 0;
        return 1;
    }
    return 0;
}

static void hol_next(SxApp *a);

static void hol_got(SxApp *a, int code, const char *out, void *data)
{
    (void) out; (void) data;
    FILE *f = fopen(HF.tmp, "r");
    int c = f ? fgetc(f) : EOF;
    if (f)
        fclose(f);
    if (code != 0 || c != '[') {        /* not Nager.Date's list: nothing kept */
        unlink(HF.tmp);
        HF.busy = 0;
        sys_status(code == 127 ? _("curl isn't there.") : _("Couldn't fetch the holidays (no network, or no such country?)."));
        return;
    }
    rename(HF.tmp, HF.dst);
    HF.step++;
    hol_next(a);
}

static void hol_next(SxApp *a)
{
    if (HF.step == 3) {                 /* last year, this one and the next: done */
        HF.busy = 0;
        char msg[300];
        snprintf(msg, sizeof msg, _("Holidays for %s fetched: %d to %d. The calendar shows them from when it opens next."),
                 HF.cc, HF.year, HF.year + 2);
        sys_status(msg);
        return;
    }
    char dir[1000], url[160];
    hol_dir(dir, sizeof dir);
    snprintf(HF.dst, sizeof HF.dst, "%s/%s-%d.json", dir, HF.cc, HF.year + HF.step);
    sx_mkdirs_for(HF.dst, 0700);        /* ~/.cache/slynx/holidays, made if missing */
    snprintf(HF.tmp, sizeof HF.tmp, "%s.part", HF.dst);
    snprintf(url, sizeof url, "https://date.nager.at/api/v3/PublicHolidays/%d/%s", HF.year + HF.step, HF.cc);
    char *argv[] = { "curl", "-fsSL", "--max-time", "20", "--proto", "=https", "-A", "slynx", "-o", HF.tmp, url, NULL };
    if (sx_run_async(a, argv, NULL, NULL, SX_RUN_QUIET, hol_got, NULL) < 0)
        HF.busy = 0;
}

static void on_hol_fetch(SxWidget *w, void *data)
{
    (void) data;
    if (HF.busy)
        return;
    if (!hol_cc(HF.cc)) {
        sys_status(_("Which country? Write its two letters (GR) or choose a locale."));
        return;
    }
    time_t now = time(NULL);
    struct tm t;
    localtime_r(&now, &t);
    HF.year = t.tm_year + 1900 - 1, HF.step = 0, HF.busy = 1;
    sys_status(_("Fetching the holidays …"));
    hol_next(w->win->app);
}

/* slynxbar → Widgets → Clock: the clock, and the calendar a click on it opens (slynxcal, its own
 * small program; its settings in ~/.config/slynx/cal) */
static void clock_settings(SysForm *f)
{
    static const char *const CLOCK[] = { "time", "date" },
                             *const CLOCK_NAMES[] = { N_("Time (14:05)"), N_("Date and time (Fri 27 Nov  14:05)") };
    const char *was = sx_setting_get("bar", "clock");
    if (was && !strcmp(was, "seconds")) {       /* before the tick below: the date, with seconds */
        sx_setting_put("bar", "clock", "date");
        sx_setting_put("bar", "clock-seconds", "on");
        sx_settings_save(form_window(f)->app, "bar");
    }
    form_setting_choice(f, N_("Shows"), "bar", "clock", CLOCK, CLOCK_NAMES, 2, "date");
    form_setting_check(f, N_("Seconds"), "bar", "clock-seconds", 0);
    const char *old = sx_setting_get("cal", "hours");  /* before the switch: hours = 12 */
    form_setting_toggle(f, N_("12 hours"), "cal", "12-hours", old && !strcmp(old, "12"));
    static const char *const WEEK[] = { "auto", "monday", "sunday" },
                             *const WEEK_NAMES[] = { N_("From the locale"), N_("Monday"), N_("Sunday") };
    form_setting_choice(f, N_("The week begins on"), "cal", "weekstart", WEEK, WEEK_NAMES, 3, "auto");
    static const char *const MONTHS[] = { "1", "2", "3" },
                             *const MONTHS_NAMES[] = { N_("One"), N_("Two"), N_("Three") };
    form_setting_choice(f, N_("Months"), "cal", "months", MONTHS, MONTHS_NAMES, 3, "1");
    static const char *const APP[] = { "auto", "default", "none" },
                             *const APP_NAMES[] = { N_("slynxcal's year"), N_("The default for calendars"), N_("None") };
    form_setting_choice(f, N_("Button opens"), "cal", "app", APP, APP_NAMES, 3, "auto");
    form_setting_check(f, N_("Show public holidays"), "cal", "holidays", 0);
    SxWidget *cc = form_setting_text_field(f, "cal", "country", N_("the locale's"), "");
    sx_entry_chars(cc, 6);
    SxWidget *fetch = sx_button_new(form_window(f), _("Fetch now"), SX_BUTTON_NORMAL);
    sx_widget_on_change(fetch, on_hol_fetch, NULL);
    SxWidget *two[] = { cc, fetch };
    form_line(f, N_("Country"), two, 2);
    form_text(f, N_("Nager.Date, non-commercial use only"));
}

/* slynxbar: up to four bars, all alike (bar 1 is only the one there from the start), each at an
 * edge, each with what it shows. Settings: ~/.config/slynx/bar, bar2, bar3, bar4 (apps/bar/bar.c),
 * what each shows in its layout line (apps/bar/layout.c).
 *
 * "Bar 1 … 4" on top picks the bar: its settings above, its layout below. Left, everything that can
 * be on a bar: the widgets (menu, open windows, tray, workspaces, network, sound, clipboard, clock)
 * and every installed program; ticked = on this bar. Right, this bar as it will be: two sections
 * that never go ("Left side", "Right side"; "Top", "Bottom" for a standing bar), in them launchers,
 * widgets and drawers, in a drawer its programs (the first on its face). Drag from the left or within,
 * Alt+↑ ↓, right click: New drawer…, Add separator, Rename…, Remove. The menu stays first, the open windows
 * last on the left side. "Open windows" is on one bar only: put on
 * another, it leaves the one it was on. Apply saves all four. Nothing is set on the bar itself. */
#define MAX_BARS 4
static struct {
    SysForm *form;
    unsigned token;
    SxWidget *pick[MAX_BARS];
    int shown;                          /* the bar shown: 1 … 4 (kept while slynxsys runs) */
    LayoutEnt lay[MAX_BARS][LAYOUT_MAX];    /* each bar's layout, as the page has it now */
    int n_lay[MAX_BARS];
    SxWidget *fold, *tree, *search;
    SxProgram **apps;
    int n_apps;
    int menu_row;
} BP = { .shown = 1 };

/* the widgets, each its own address for the tree's data */
static const int WIDGETS[] = { L_MENU, L_WINDOWS, L_TRAY, L_DESKS, L_BAT, L_NET, L_BT, L_SND, L_KBD, L_LOCKS, L_MUSIC, L_CLIP, L_OSK,
                               L_TEMP, L_QUIET, L_CLOCK };
#define N_WIDGETS ((int) (sizeof WIDGETS / sizeof WIDGETS[0]))
static const char *widget_name(int kind)
{
    switch (kind) {
    case L_MENU:    return _("Menu");
    case L_WINDOWS: return _("Open windows");
    case L_TRAY:    return _("Tray");
    case L_DESKS:   return _("Workspaces");
    case L_NET:     return _("Network");
    case L_SND:     return _("Sound");
    case L_BT:      return _("Bluetooth");
    case L_KBD:     return _("Keyboard");
    case L_MUSIC:   return _("Music");
    case L_CLIP:    return _("Clipboard");
    case L_OSK:     return _("On-screen keyboard");
    case L_LOCKS:   return _("Lock keys");
    case L_TEMP:    return _("Colour temperature");
    case L_QUIET:   return _("Do not disturb");
    case L_BAT:     return _("Battery");
    case L_CLOCK:   return _("Clock");
    default:        return "";
    }
}
static int DRAWER_MARK;                 /* a drawer's data in the tree */

static const char *bar_prog(int n)
{
    static const char *const P[MAX_BARS] = { "bar", "bar2", "bar3", "bar4" };
    return P[n - 1];
}

static SxProgram *bp_app(const char *id)
{
    for (int i = 0; i < BP.n_apps; i++)
        if (!strcmp(BP.apps[i]->id, id))
            return BP.apps[i];
    return NULL;
}

static int is_widget(void *data)
{
    return data >= (void *) &WIDGETS[0] && data < (void *) &WIDGETS[N_WIDGETS];
}

/* ---- the tree ⇄ the layout ---- */
static int standing_bar(int n)
{
    const char *e = sx_setting_get(bar_prog(n), "edge");
    return e && (!strcmp(e, "left") || !strcmp(e, "right"));
}

/* the row of section k (0 the left side, 1 the right side) */
static int nth_section(int k)
{
    for (int r = 0, seen = 0; r < sx_tree_count(BP.tree); r++)
        if (sx_tree_is_fixed(BP.tree, r) && seen++ == k)
            return r;
    return -1;
}

static void fill_tree(void)
{
    int n = BP.shown;
    sx_tree_clear(BP.tree);
    sx_tree_add_section(BP.tree, standing_bar(n) ? _("Top") : _("Left side"), NULL);
    sx_tree_add_section(BP.tree, standing_bar(n) ? _("Bottom") : _("Right side"), NULL);
    for (int side = 0; side < 2; side++)
        for (int i = 0; i < BP.n_lay[n - 1]; i++) {
            LayoutEnt *e = &BP.lay[n - 1][i];
            if (e->side != side)
                continue;
            int s = nth_section(side);
            if (e->kind == L_APP) {
                SxProgram *a = bp_app(e->id);
                if (a && sx_tree_find(BP.tree, a) < 0)
                    sx_tree_add_item(BP.tree, s, a->name, a);
            } else if (e->kind == L_DRAWER) {
                int d = sx_tree_add_drawer(BP.tree, s, e->id, &DRAWER_MARK, 1);
                for (int a = 0; d >= 0 && a < e->n_apps; a++) {
                    SxProgram *p = bp_app(e->apps[a]);
                    if (p && sx_tree_find(BP.tree, p) < 0)
                        sx_tree_add_item(BP.tree, d, p->name, p);
                }
            } else if (e->kind == L_SEP) {
                sx_tree_add_rule(BP.tree, s);
            } else {
                for (int k = 0; k < N_WIDGETS; k++)
                    if (WIDGETS[k] == e->kind && sx_tree_find(BP.tree, (void *) &WIDGETS[k]) < 0)
                        sx_tree_add_item(BP.tree, s, widget_name(e->kind), (void *) &WIDGETS[k]);
            }
        }
}

/* the tree as the shown bar's layout; a widget or separator put into a drawer comes out after it */
static void tree_to_layout(void)
{
    int n = BP.shown, cnt = 0, side = -1;
    LayoutEnt *out = BP.lay[n - 1];
    LayoutEnt *drawer = NULL;
    for (int r = 0; r < sx_tree_count(BP.tree) && cnt < LAYOUT_MAX; r++) {
        if (sx_tree_is_fixed(BP.tree, r)) {
            side++;
            drawer = NULL;
            continue;
        }
        void *d = sx_tree_data(BP.tree, r);
        int depth = sx_tree_depth(BP.tree, r);
        if (depth < 2)
            drawer = NULL;
        if (sx_tree_is_group(BP.tree, r)) {
            memset(&out[cnt], 0, sizeof out[cnt]);
            out[cnt].kind = L_DRAWER;
            out[cnt].side = side > 0;
            snprintf(out[cnt].id, sizeof out[cnt].id, "%s", sx_tree_label(BP.tree, r));
            drawer = &out[cnt++];
            continue;
        }
        int rule = sx_tree_is_rule(BP.tree, r);
        if (depth == 2 && drawer && !is_widget(d) && !rule) {
            if (drawer->n_apps < DRAWER_MAX)
                snprintf(drawer->apps[drawer->n_apps++], sizeof drawer->apps[0], "%s", ((SxProgram *) d)->id);
            continue;
        }
        memset(&out[cnt], 0, sizeof out[cnt]);
        out[cnt].side = side > 0;
        if (rule) {
            out[cnt].kind = L_SEP;
        } else if (is_widget(d)) {
            out[cnt].kind = *(const int *) d;
        } else {
            out[cnt].kind = L_APP;
            snprintf(out[cnt].id, sizeof out[cnt].id, "%s", ((SxProgram *) d)->id);
        }
        cnt++;
    }
    BP.n_lay[n - 1] = cnt;
}

/* on this bar: ticked on the left */
static void ticks_follow(void)
{
    for (int i = 0; i < sx_fold_count(BP.fold); i++)
        sx_fold_set_checked(BP.fold, i, sx_tree_find(BP.tree, sx_fold_data(BP.fold, i)) >= 0);
}

/* "Open windows" is on one bar only: on this one, it leaves the others */
static void windows_here_only(void)
{
    if (sx_tree_find(BP.tree, (void *) &WIDGETS[1]) < 0)
        return;
    for (int b = 1; b <= MAX_BARS; b++) {
        if (b == BP.shown)
            continue;
        int k = 0;
        for (int i = 0; i < BP.n_lay[b - 1]; i++)
            if (BP.lay[b - 1][i].kind != L_WINDOWS)
                BP.lay[b - 1][k++] = BP.lay[b - 1][i];
        if (k != BP.n_lay[b - 1]) {
            char msg[160];
            snprintf(msg, sizeof msg, _("Open windows moved here from bar %d."), b);
            sys_status(msg);
        }
        BP.n_lay[b - 1] = k;
    }
}

/* what row r is, to find it again in a tree filled anew: its data, or which separator */
static int nth_rule(int r)
{
    int k = 0;
    for (int i = 0; i < r; i++)
        k += sx_tree_is_rule(BP.tree, i);
    return k;
}

/* after every change: a widget in a drawer comes out of it, the menu and the open windows go back to
 * their places (layout_order), the left side's ticks follow */
static void tree_changed(void)
{
    int fix = 0;
    for (int r = 0; r < sx_tree_count(BP.tree); r++)
        fix |= sx_tree_depth(BP.tree, r) == 2 && (is_widget(sx_tree_data(BP.tree, r)) || sx_tree_is_rule(BP.tree, r));
    tree_to_layout();
    fix |= layout_order(BP.lay[BP.shown - 1], BP.n_lay[BP.shown - 1]);
    if (fix) {
        int sel = sx_tree_selected(BP.tree), rule = sel >= 0 && sx_tree_is_rule(BP.tree, sel) ? nth_rule(sel) : -1;
        void *d = sel >= 0 && rule < 0 && !sx_tree_is_group(BP.tree, sel) ? sx_tree_data(BP.tree, sel) : NULL;
        fill_tree();
        if (d)
            sx_tree_select(BP.tree, sx_tree_find(BP.tree, d));
        for (int r = 0; rule >= 0 && r < sx_tree_count(BP.tree); r++)
            if (sx_tree_is_rule(BP.tree, r) && !rule--)
                sx_tree_select(BP.tree, r);
    }
    windows_here_only();
    ticks_follow();
    form_changed(BP.form);
}

static void on_tree(SxWidget *w, void *data)
{
    (void) w; (void) data;
    tree_changed();
}

/* ticked on the left: at the end of its side (the menu and the windows left, the rest right;
 * programs left); unticked: off the bar */
static void on_tick(SxWidget *w, void *data)
{
    (void) data;
    int k = sx_fold_last_changed(w);
    for (int i = 0; i < sx_fold_count(w); i++) {
        if (k >= 0 ? i != k : sx_fold_item_section(w, i) != -1 - k)
            continue;
        void *d = sx_fold_data(w, i);
        int r = sx_tree_find(BP.tree, d);
        if (sx_fold_checked(w, i) && r < 0) {
            int right = is_widget(d) && *(const int *) d != L_MENU && *(const int *) d != L_WINDOWS;
            int sec = nth_section(right);
            sx_tree_add_item(BP.tree, sec, is_widget(d) ? widget_name(*(const int *) d) : ((SxProgram *) d)->name, d);
        } else if (!sx_fold_checked(w, i) && r >= 0) {
            sx_tree_remove(BP.tree, r);
        }
    }
    tree_changed();
}

/* dragged from the left: a line shows where; let go, it goes there */
static void on_drag(SxWidget *w, int item, int wx, int wy, int drop, void *data)
{
    (void) data;
    void *d = sx_fold_data(w, item);
    const char *label = is_widget(d) ? widget_name(*(const int *) d) : ((SxProgram *) d)->name;
    if (!drop) {
        sx_tree_drop_hint(BP.tree, wx, wy, label);
        return;
    }
    int r = sx_tree_find(BP.tree, d);
    if (r >= 0)
        sx_tree_drop_move(BP.tree, r, wx, wy);
    else
        sx_tree_drop_new(BP.tree, wx, wy, label, d);
}

static void on_search(SxWidget *w, void *data)
{
    (void) data;
    sx_fold_filter(BP.fold, sx_entry_get(w));
}

/* ---- drawers: new, rename; remove ---- */
static int drawer_name_ok(char *name)   /* trimmed in place; no , ; [ ] | = (the layout line's own) */
{
    char *n = name + strspn(name, " ");
    memmove(name, n, strlen(n) + 1);
    for (char *e = name + strlen(name); e > name && e[-1] == ' ';)
        *--e = 0;
    return *name && !strpbrk(name, ",;[]|=\n\r");
}

static int section_of(int row)          /* the section a row is in (or is); the first if none */
{
    for (int r = row; r >= 0 && r < sx_tree_count(BP.tree); r--)
        if (sx_tree_is_fixed(BP.tree, r))
            return r;
    return 0;
}

static void new_drawer_answer(int button, const char *text, void *data)
{
    (void) data;
    if (button != 1 || !sys_form_is(BP.form, BP.token))
        return;
    char name[64];
    snprintf(name, sizeof name, "%s", text ? text : "");
    if (!drawer_name_ok(name)) {
        sys_status(_("A drawer's name can't be empty or have , ; [ ] | = in it."));
        return;
    }
    int d = sx_tree_add_drawer(BP.tree, section_of(BP.menu_row), name, &DRAWER_MARK, 1);
    sx_tree_select(BP.tree, d);
    tree_changed();
}

static void rename_answer(int button, const char *text, void *data)
{
    (void) data;
    if (button != 1 || !sys_form_is(BP.form, BP.token))
        return;
    char name[64];
    snprintf(name, sizeof name, "%s", text ? text : "");
    int r = BP.menu_row;
    if (r < 0 || r >= sx_tree_count(BP.tree) || !sx_tree_is_group(BP.tree, r) || sx_tree_is_fixed(BP.tree, r))
        return;
    if (!drawer_name_ok(name)) {
        sys_status(_("A drawer's name can't be empty or have , ; [ ] | = in it."));
        return;
    }
    sx_tree_set_label(BP.tree, r, name);
    tree_changed();
}

/* under the row chosen (under all of a drawer, if it's in one), else at the end of the left side */
static void add_separator(void)
{
    int r = BP.menu_row;
    if (r < 0 || r >= sx_tree_count(BP.tree))
        r = 0;
    while (r > 0 && sx_tree_depth(BP.tree, r) > 1)
        r--;
    sx_tree_select(BP.tree, sx_tree_is_fixed(BP.tree, r) ? sx_tree_add_rule(BP.tree, r) : sx_tree_insert_rule(BP.tree, r));
    tree_changed();
}

enum { BA_NEW, BA_RENAME, BA_REMOVE, BA_RULE };

static void bp_menu_free_later(SxApp *a, void *m)
{
    (void) a;
    sx_menu_free(m);
}

static void bp_menu_done(SxMenu *m, void *data)
{
    (void) data;
    sx_after(sys_app(), 0, bp_menu_free_later, m);  /* "done" comes before the action runs */
}

static void bp_menu_do(SxMenu *m, int item, void *data)
{
    (void) m; (void) item;
    if (!sys_form_is(BP.form, BP.token))
        return;
    const char *const NEW_B[] = { _("Cancel"), _("Create") }, *const REN_B[] = { _("Cancel"), _("Rename") };
    switch ((int) (long) data) {
    case BA_NEW:
        sx_ask_text(sys_app(), form_window(BP.form), _("New drawer"),
                    _("Its name (drag programs into it; the first is on its face):"), "", -1, NEW_B, 2,
                    new_drawer_answer, NULL);
        break;
    case BA_RENAME:
        sx_ask_text(sys_app(), form_window(BP.form), _("Rename drawer"), _("Its name:"),
                    sx_tree_label(BP.tree, BP.menu_row), -1, REN_B, 2, rename_answer, NULL);
        break;
    case BA_REMOVE:
        sx_tree_remove_marked(BP.tree, BP.menu_row);
        tree_changed();
        break;
    case BA_RULE:
        add_separator();
        break;
    }
}

static void on_tree_menu(SxWidget *w, void *data)
{
    (void) data;
    BP.menu_row = sx_tree_menu_at(w);
    int r = BP.menu_row;
    SxMenu *m = sx_menu_new(sys_app());
    if (r >= 0 && !sx_tree_is_fixed(w, r)) {
        if (sx_tree_is_group(w, r))
            sx_menu_add(m, _("Rename…"), bp_menu_do, (void *) BA_RENAME);
        sx_menu_add(m, sx_tree_is_group(w, r) ? _("Remove drawer") : sx_tree_is_rule(w, r) ? _("Remove separator") : _("Remove from this bar"),
                    bp_menu_do, (void *) BA_REMOVE);
        sx_menu_add_separator(m);
    }
    sx_menu_add(m, _("New drawer…"), bp_menu_do, (void *) BA_NEW);
    sx_menu_add(m, _("Add separator"), bp_menu_do, (void *) BA_RULE);
    sx_menu_on_done(m, bp_menu_done, NULL);
    sx_menu_popup_at_pointer(m, 1);
}

static void on_new_drawer(SxWidget *w, void *data)
{
    (void) w;
    BP.menu_row = sx_tree_selected(BP.tree);
    bp_menu_do(NULL, 0, (void *) BA_NEW);
    (void) data;
}

static void on_separator(SxWidget *w, void *data)
{
    (void) w; (void) data;
    BP.menu_row = sx_tree_selected(BP.tree);
    add_separator();
}

/* ---- one edge, one bar: the names say where each is, a clash sorts itself out ---- */
static const char *const EDGE[] = { "bottom", "top", "left", "right" },
                         *const EDGE_NAMES[] = { N_("Bottom"), N_("Top"), N_("Left"), N_("Right") };
static char BAR_EDGE[MAX_BARS][8];      /* each bar's edge as the page last had it: the one before a change */

static const char *bar_edge(int n)      /* as the page has it now (also not saved yet) */
{
    const char *e = sx_setting_get(bar_prog(n), "edge");
    for (int k = 0; k < 4; k++)
        if (e && !strcmp(e, EDGE[k]))
            return EDGE[k];
    return "bottom";
}

static int bar_on(int n)
{
    return sx_setting_bool(bar_prog(n), "show", n == 1);
}

static const char *edge_name(const char *e)
{
    for (int k = 0; k < 4; k++)
        if (!strcmp(e, EDGE[k]))
            return _(EDGE_NAMES[k]);
    return e;
}

/* "Bar 1 · Bottom", "Bar 3 · off": the row on top, and what each remembers as its edge */
static void bar_names(void)
{
    for (int n = 1; n <= MAX_BARS; n++) {
        char t[96];
        if (bar_on(n))
            snprintf(t, sizeof t, _("Bar %d · %s"), n, edge_name(bar_edge(n)));
        else
            snprintf(t, sizeof t, _("Bar %d · off"), n);
        sx_check_set_text(BP.pick[n - 1], t);
        snprintf(BAR_EDGE[n - 1], sizeof BAR_EDGE[0], "%s", bar_edge(n));
    }
    sx_window_relayout(form_window(BP.form));
}

/* after every change on the page. A bar that is on, moved to an edge another bar that is on has:
 * that one takes its old edge (they swap). A bar switched on where another already is: it goes to
 * the first free edge. Said in the status line; nothing is blocked, Apply always works. */
static void bar_on_set(SysForm *f, const char *var)
{
    int n = BP.shown;
    char said[160] = "";
    if (!strcmp(var, "edge") && bar_on(n)) {
        const char *now = bar_edge(n);
        for (int m = 1; m <= MAX_BARS; m++)
            if (m != n && bar_on(m) && !strcmp(bar_edge(m), now) && strcmp(BAR_EDGE[n - 1], now)) {
                sx_setting_put(bar_prog(m), "edge", BAR_EDGE[n - 1]);
                snprintf(said, sizeof said, _("Bar %d moved to %s."), m, edge_name(BAR_EDGE[n - 1]));
                form_theme_refresh(f);  /* its Edge row shows it */
                break;
            }
    } else if (!strcmp(var, "show") && bar_on(n)) {
        int taken = 0;
        for (int m = 1; m <= MAX_BARS; m++)
            taken |= m != n && bar_on(m) && !strcmp(bar_edge(m), bar_edge(n));
        for (int k = 0; taken && k < 4; k++) {
            int used = 0;
            for (int m = 1; m <= MAX_BARS; m++)
                used |= m != n && bar_on(m) && !strcmp(bar_edge(m), EDGE[k]);
            if (!used) {
                char was[16];
                snprintf(was, sizeof was, "%s", bar_edge(n));
                sx_setting_put(bar_prog(n), "edge", EDGE[k]);
                snprintf(said, sizeof said, _("Bar %d is on %s: %s has a bar already."), n, edge_name(EDGE[k]),
                         edge_name(was));
                form_theme_refresh(f);
                break;
            }
        }
    }
    bar_names();
    if (*said)
        sys_status(said);
}

/* ---- the page ---- */
static void bar_show(int n)
{
    if (BP.tree && n != BP.shown)
        tree_to_layout();               /* the one shown before keeps what was done to it */
    BP.shown = n;
    for (int i = 1; i <= MAX_BARS; i++)
        form_show_group(BP.form, i, i == n);
    if (BP.tree) {
        fill_tree();
        ticks_follow();
    }
}

static void on_bar_pick(SxWidget *w, void *data)
{
    if (sx_check_get(w))
        bar_show((int) (intptr_t) data);
}

/* one bar's settings, into group n */
static void build_one_bar(SysForm *f, int n)
{
    const char *P = bar_prog(n);
    form_group(f, n);
    form_column(f, 0);
    form_setting_check(f, N_("Show this bar"), P, "show", n == 1);
    form_setting_choice(f, N_("Edge"), P, "edge", EDGE, EDGE_NAMES, 4, "bottom");
    form_setting_number(f, N_("Size"), P, "size-pt", 0, 150, N_("pt"),
                        (int) lround(sx_setting_int(P, "size", 0, 0, 200) * 0.75 / form_window(f)->app->scale));
    form_text(f, N_("0: from the font"));
    form_setting_check(f, N_("Full length"), P, "full", n == 1);
    form_setting_slider(f, N_("Background"), P, "opacity", 0, 100, N_("%"), 100);
    form_column(f, 1);
    static const char *const HIDE[] = { "no", "smart", "yes" },
                             *const HIDE_NAMES[] = { N_("Always visible"),
                                                     N_("Dodge windows"),
                                                     N_("Auto-hide") };
    form_setting_choice(f, N_("Hiding"), P, "autohide", HIDE, HIDE_NAMES, 3, "yes");
}

/* the Widgets tab: every widget, with its settings (one for all bars, in bar 1's file), or a way to
 * the page that has them, or only its name */
static void on_widget_page(SxWidget *w, void *data)
{
    (void) w;
    sys_go(data);
}

/* each widget's icon on this page (slynx's own, the bar's where it has one) */
static const char *widget_icon(int kind)
{
    switch (kind) {
    case L_MENU:    return "slynxnav";
    case L_TRAY:    return "applications-other";
    case L_CLOCK:   return "appointment-soon";
    case L_DESKS:   return "user-desktop";
    case L_BAT:     return "slynxbar-battery-3";
    case L_NET:     return "slynxbar-wifi-4";
    case L_SND:     return "slynxbar-sound-3";
    case L_BT:      return "slynxbar-bluetooth-on";
    case L_KBD:     return "slynxsys-input";
    case L_MUSIC:   return "slynxbar-music";
    case L_CLIP:    return "slynxbar-clipboard";
    case L_OSK:     return "slynxbar-keyboard";
    case L_LOCKS:   return "slynxbar-locks-both";
    case L_TEMP:    return "slynxbar-temperature-warm";
    case L_QUIET:   return "slynxbar-bell-on";
    default:        return "slynxbar";
    }
}

/* Music's dropdowns, each saved in bar's file: what is chosen, its value; with "other", the last
 * entry (Elsewhere…, Other…) shows a field for one's own, and only then */
#define PK_MAX 48
typedef struct {
    SysForm *form;
    const char *key;
    SxWidget *dd, *field;               /* field: NULL without "other" */
    int n, other;
    int group;                          /* with "other": the field's line, shown only with it */
    int (*same)(const char *a, const char *b);
    char val[PK_MAX][128], name[PK_MAX][96];
    int busy;
} Pick;

static Pick PREF, MPDP, EDIT;           /* Preferred player, MPD, Playlist editor */

static int same_exact(const char *a, const char *b)
{
    return !strcmp(a, b);
}

/* slynxsys saves a desktop id ("org.kde.elisa"), the bar's menu the bus name's ("elisa"): the same */
static int prefer_same(const char *a, const char *b)
{
    if (!*a || !*b)
        return !*a && !*b;
    const char *da = strrchr(a, '.'), *db = strrchr(b, '.');
    return !strcasecmp(a, b) || !strcasecmp(da ? da + 1 : a, db ? db + 1 : b);
}

static void pick_add(Pick *k, const char *val, const char *name)
{
    if (k->n >= PK_MAX)
        return;
    snprintf(k->val[k->n], sizeof k->val[0], "%s", val);
    snprintf(k->name[k->n], sizeof k->name[0], "%s", name);
    k->n++;
}

static void pick_items(Pick *k, int sel)
{
    const char *items[PK_MAX];
    for (int i = 0; i < k->n; i++)
        items[i] = k->name[i];
    sx_dropdown_set_items(k->dd, items, k->n, sel);
}

static void pick_show(Pick *k)
{
    if (!k->dd)
        return;
    const char *v = sx_setting_get("bar", k->key);
    if (!v)
        v = "";
    int last = k->other ? k->n - 1 : k->n, sel = -1;
    for (int i = 0; i < last && sel < 0; i++)
        if (k->same(v, k->val[i]))
            sel = i;
    k->busy = 1;
    if (sel < 0 && k->other) {          /* one's own: the field with it */
        sel = k->n - 1;
    } else if (sel < 0) {               /* not in the list (set in the bar's menu): its name added */
        pick_add(k, v, v);
        sel = k->n - 1;
        pick_items(k, sel);
    }
    sx_dropdown_set(k->dd, sel);
    if (k->field) {
        sx_entry_set(k->field, sel == k->n - 1 ? v : "");
        form_show_group(k->form, k->group, sel == k->n - 1);
    }
    k->busy = 0;
}

static void pick_put(Pick *k)
{
    int sel = sx_dropdown_get(k->dd);
    const char *v = k->field && sel == k->n - 1 ? sx_entry_get(k->field) : sel >= 0 ? k->val[sel] : "";
    if (*v)
        sx_setting_put("bar", k->key, v);
    else
        sx_setting_remove("bar", k->key);
    form_changed(k->form);
}

static void on_pick(SxWidget *w, void *data)
{
    Pick *k = data;
    if (k->busy)
        return;
    if (k->field) {
        int own = sx_dropdown_get(w) == k->n - 1;
        form_show_group(k->form, k->group, own);
        if (own)
            sx_window_focus(form_window(k->form), k->field);
    }
    pick_put(k);
}

static void on_pick_text(SxWidget *w, void *data)
{
    (void) w;
    Pick *k = data;
    if (!k->busy && sx_dropdown_get(k->dd) == k->n - 1)
        pick_put(k);
}

/* the items are in k already (with "other": its name last) */
static void pick_row(SysForm *f, Pick *k, const char *label, const char *placeholder)
{
    SxWindow *win = form_window(f);
    k->form = f;
    const char *items[PK_MAX];
    for (int i = 0; i < k->n; i++)
        items[i] = k->name[i];
    k->dd = sx_dropdown_new(win, items, k->n, 0);
    sx_widget_on_change(k->dd, on_pick, k);
    form_line(f, label, &k->dd, 1);
    if (k->other) {                     /* its own line under it, in a group of its own */
        k->field = sx_entry_new(win, "", _(placeholder));
        sx_entry_live(k->field, 1);
        sx_entry_chars(k->field, 20);
        sx_widget_on_change(k->field, on_pick_text, k);
        form_group(f, k->group);
        form_line(f, NULL, &k->field, 1);
        form_group(f, 0);
    }
    pick_show(k);
}

static void music_rows(SysForm *f)
{
    int na = 0;
    SxProgram **all = sx_programs_load(&na);
    /* Preferred player: the last one playing, music and video players, browsers, MPD if installed */
    PREF = (Pick) { .key = "music-prefer", .same = prefer_same };
    pick_add(&PREF, "", _("The last one playing"));
    static const char *const KINDS[] = { "audio/mpeg", "video/mp4", "x-scheme-handler/https" };
    for (int t = 0; t < 3; t++) {
        SxProgram **out = NULL;
        int n = sx_programs_for(all, na, KINDS[t], &out);
        for (int i = 0; i < n; i++) {
            char id[128];
            snprintf(id, sizeof id, "%s", out[i]->id);
            char *dot = strstr(id, ".desktop");
            if (dot)
                *dot = 0;
            int seen = 0;
            for (int j = 1; j < PREF.n && !seen; j++)
                seen = !strcmp(PREF.val[j], id);
            if (!seen)
                pick_add(&PREF, id, out[i]->name);
        }
        free(out);
    }
    if (sx_in_path("mpd"))
        pick_add(&PREF, "mpd", "MPD");
    pick_row(f, &PREF, N_("Preferred player"), NULL);
    /* MPD: on this computer (if installed), off, or elsewhere (an address) */
    MPDP = (Pick) { .key = "mpd", .same = same_exact, .other = 1, .group = 20 };
    pick_add(&MPDP, "", _("On this computer"));
    pick_add(&MPDP, "off", _("Off"));
    pick_add(&MPDP, "", _("Elsewhere…"));
    pick_row(f, &MPDP, N_("MPD"), N_("host:port"));
    /* Playlist editor: MPD's clients installed (their description says MPD), the terminal ones by
     * name (they open in your terminal), or a command of one's own */
    EDIT = (Pick) { .key = "music-editor", .same = same_exact, .other = 1, .group = 21 };
    pick_add(&EDIT, "", _("None"));
    for (int i = 0; i < na; i++) {
        const SxProgram *pr = all[i];
        const char *c = pr->comment ? pr->comment : "", *nm = pr->name ? pr->name : "";
        if (strcasestr(c, "MPD") || strcasestr(c, "Music Player Daemon") || strcasestr(nm, "MPD"))
            pick_add(&EDIT, pr->id, nm);
    }
    static const char *const TERM[] = { "ncmpcpp", "ncmpc", "vimpc" };
    for (int i = 0; i < 3; i++)
        if (sx_in_path(TERM[i])) {
            char v[64];
            snprintf(v, sizeof v, "terminal:%s", TERM[i]);
            pick_add(&EDIT, v, TERM[i]);
        }
    pick_add(&EDIT, "", _("Other…"));
    pick_row(f, &EDIT, N_("Playlist editor"), N_("a command"));
    sx_programs_free(all, na);
}

/* a widget's block, like Documentation → Programs: its icon left, its name beside it, and under the
 * name what it has here (a way to its page, or a word); its settings, if any, follow under it */
static void widget_block(SysForm *f, int kind, SxWidget *beside)
{
    SxWindow *win = form_window(f);
    char name[96];
    snprintf(name, sizeof name, "%s%s", widget_name(kind), kind == L_CLOCK ? "/slynxcal" : kind == L_MENU ? "/slynxnav" : kind == L_CLIP ? "/slynxclip" : kind == L_MUSIC ? "/slynxmpw" : kind == L_OSK ? "/slynxkbd" : "");
    SxWidget *stack[2] = { sys_name_new(win, name), beside };
    form_indent(f, 0);
    form_beside(f, sys_icon_new(win, widget_icon(kind), 30), stack, beside ? 2 : 1);
    form_indent(f, 30);                 /* its settings beside the icon, as the name */
}

static SxWidget *widget_link(SysForm *f, const char *label, const char *page)
{
    SxWidget *b = sx_button_new(form_window(f), _(label), SX_BUTTON_NORMAL);
    sx_widget_on_change(b, on_widget_page, (void *) page);
    return b;
}

/* the Widgets tab, in this order (the open windows' settings are on the Bars tab, for all bars) */
static void build_widgets(SysForm *f)
{
    static const int ORDER[] = { L_MENU, L_TRAY, L_CLOCK, L_DESKS, L_CLIP, L_MUSIC, L_BAT, L_NET, L_BT, L_SND, L_KBD, L_LOCKS,
                                 L_OSK, L_TEMP, L_QUIET };
    form_column(f, 0);
    for (unsigned k = 0; k < sizeof ORDER / sizeof ORDER[0]; k++) {
        int kind = ORDER[k];
        if (k)
            form_gap(f);
        switch (kind) {
        case L_MENU:  widget_block(f, kind, widget_link(f, N_("slynxnav…"), "desktop/slynxnav")); break;
        case L_TRAY:  widget_block(f, kind, sx_label_new(form_window(f), _("Is present."), SX_LABEL_DIM)); break;
        case L_CLOCK: widget_block(f, kind, NULL); clock_settings(f); break;
        case L_DESKS:
            widget_block(f, kind, NULL);
            form_setting_toggle(f, N_("Windows on workspace hover"), "bar", "desk-flyout", 0);
            break;
        case L_BAT:   widget_block(f, kind, widget_link(f, N_("Power…"), "system/power")); break;
        case L_NET:   widget_block(f, kind, widget_link(f, N_("Network…"), "system/network")); break;
        case L_SND:   widget_block(f, kind, widget_link(f, N_("Sound…"), "system/sound")); break;
        case L_BT:    widget_block(f, kind, widget_link(f, N_("Bluetooth…"), "system/network/Bluetooth")); break;
        case L_KBD:   widget_block(f, kind, widget_link(f, N_("Input…"), "system/input")); break;
        case L_OSK:   widget_block(f, kind, widget_link(f, N_("slynxkbd…"), "desktop/programs/slynxkbd")); break;
        case L_TEMP:  widget_block(f, kind, widget_link(f, N_("Screen…"), "desktop/appearance/Screen")); break;
        case L_QUIET:
            widget_block(f, kind, NULL);
            form_setting_toggle(f, N_("Also while a window is fullscreen"), "note", "quiet-fullscreen", 0);
            break;
        case L_LOCKS: widget_block(f, kind, sx_label_new(form_window(f), _("Caps Lock and Num Lock: lit when on."),
                                                         SX_LABEL_DIM)); break;
        case L_MUSIC:                   /* with two players: this one whenever it is there (or the music menu) */
            widget_block(f, kind, widget_link(f, N_("Keys…"), "system/keys"));
            form_setting_toggle(f, N_("Buttons on the bar"), "bar", "music-buttons", 0);
            {
                static const char *const MW[] = { "icon", "narrow", "normal", "wide" },
                                         *const MW_NAMES[] = { N_("Icon only"), N_("Narrow"), N_("Normal"), N_("Wide") };
                form_setting_choice(f, N_("Title"), "bar", "music-width", MW, MW_NAMES, 4, "normal");
            }
            form_setting_toggle(f, N_("Scroll the title"), "bar", "music-scroll", 0);
            music_rows(f);
            break;
        case L_CLIP:                    /* slynxclip, the clipboard keeper: its history, off unless switched on */
            widget_block(f, kind, NULL);
            form_setting_toggle(f, N_("Remember copied texts"), "clip", "history", 0);
            form_setting_number(f, N_("Keep"), "clip", "keep", 5, 100, N_("texts"), 20);
            form_setting_toggle(f, N_("Persistent"), "clip", "history-disk", 0);
            form_text(f, N_("Only readable by you, no marked passwords"));
            break;
        default:      break;
        }
    }
    form_indent(f, 0);
}

enum { TAB_BARS = 1, TAB_WIDGETS = 2 };
static int BAR_TAB = TAB_BARS;

static void on_bar_tab(SxWidget *w, void *data)
{
    (void) data;
    BAR_TAB = sx_tabs_get(w) + 1;
    form_show_tab(BP.form, BAR_TAB);
}

static void build_bar(SysForm *f)
{
    BP.form = f;
    BP.token = form_token(f);
    BP.tree = NULL;
    BP.menu_row = -1;
    SxWindow *win = form_window(f);
    static const char *const TABS[] = { N_("Bars"), N_("Widgets") };
    BAR_TAB = sys_page_tab_index(TABS, 2, BAR_TAB - 1) + 1;
    SxWidget *tabs = sx_tabs_new(win, TABS, 2, BAR_TAB - 1);
    sx_widget_on_change(tabs, on_bar_tab, NULL);
    form_header(f, tabs);               /* the tabs stay put; what's under them scrolls */
    form_tab(f, TAB_WIDGETS);
    build_widgets(f);
    form_tab(f, TAB_BARS);
    form_start_yourself(f);
    form_column(f, FORM_TOP);
    /* for all bars, on top: the open windows' settings (in bar 1's file); a line, then each bar */
    form_heading(f, N_("All bars: open windows"));
    form_setting_toggle(f, N_("Group by program"), "bar", "group", 0);
    form_setting_toggle(f, N_("Windows of all workspaces"), "bar", "all-desks", 0);
    if (sx_setting_int("wm", "workspaces", 1, 1, 8) < 2) {     /* one workspace: nothing to show */
        sx_widget_disable(form_bound_widget(f), 1);
        form_text(f, N_("More: Appearance → Workspaces"));
    }
    form_wide(f, sx_rule_new(win));
    static const char *const NAMES[MAX_BARS] = { N_("Bar 1"), N_("Bar 2"), N_("Bar 3"), N_("Bar 4") };
    for (int i = 0; i < MAX_BARS; i++) {
        BP.pick[i] = sx_radio_new(win, _(NAMES[i]), 98, i + 1 == BP.shown);
        sx_widget_on_change(BP.pick[i], on_bar_pick, (void *) (intptr_t) (i + 1));
    }
    form_line_left(f, BP.pick, MAX_BARS);
    for (int n = 1; n <= MAX_BARS; n++)
        build_one_bar(f, n);
    form_theme_on_set(f, bar_on_set);
    /* what it shows: everything on the left, this bar on the right */
    form_group(f, 0);
    form_column(f, 0);
    form_heading(f, N_("Available"));
    BP.search = sx_entry_new(win, "", _("Find…"));
    sx_entry_search(BP.search, 1);
    sx_entry_live(BP.search, 1);
    sx_widget_on_change(BP.search, on_search, NULL);
    form_wide(f, BP.search);
    BP.fold = sx_fold_new(win);
    sx_widget_on_change(BP.fold, on_tick, NULL);
    sx_fold_on_drag(BP.fold, on_drag, NULL);
    form_fill_down(f, BP.fold, 225);
    form_column(f, 1);
    form_heading(f, N_("This bar"));
    form_text(f, N_("Drag to move, also to the other side. Menu stays first, Open windows last on the left"));
    BP.tree = sx_tree_new(win);
    sx_tree_sections(BP.tree, 1);
    sx_widget_on_change(BP.tree, on_tree, NULL);
    sx_tree_on_menu(BP.tree, on_tree_menu, NULL);
    form_fill_down(f, BP.tree, 270);
    SxWidget *nd = sx_button_new(win, _("New drawer…"), SX_BUTTON_NORMAL);
    sx_widget_on_change(nd, on_new_drawer, NULL);
    SxWidget *sep = sx_button_new(win, _("Add separator"), SX_BUTTON_NORMAL);
    sx_widget_on_change(sep, on_separator, NULL);
    SxWidget *both[] = { nd, sep };
    form_line(f, NULL, both, 2);
    form_column(f, 0);
    form_tab(f, 0);
    for (int i = 1; i <= MAX_BARS; i++)
        form_show_group(f, i, i == BP.shown);
    form_show_tab(f, BAR_TAB);
}

static void load_bar(SysForm *f)
{
    form_theme_load(f);                 /* the settings, read anew */
    pick_show(&PREF);
    pick_show(&MPDP);
    pick_show(&EDIT);
    form_show_tab(f, BAR_TAB);
    bar_names();
    if (BP.apps)
        sx_programs_free(BP.apps, BP.n_apps);
    BP.apps = sx_programs_load(&BP.n_apps);
    for (int n = 1; n <= MAX_BARS; n++)
        BP.n_lay[n - 1] = layout_read(bar_prog(n), n, BP.lay[n - 1], LAYOUT_MAX);
    /* the left side: the widgets, then the programs by category */
    sx_fold_clear(BP.fold);
    int ws = sx_fold_section(BP.fold, _("Widgets"));
    for (int k = 0; k < N_WIDGETS; k++)
        sx_fold_item(BP.fold, ws, widget_name(WIDGETS[k]), 0, (void *) &WIDGETS[k]);
    int section[64];
    for (int c = 0; c < SX_N_CATEGORIES && c < 64; c++) {
        section[c] = -1;
        for (int i = 0; i < BP.n_apps; i++)
            if (BP.apps[i]->cat == c) {
                section[c] = sx_fold_section(BP.fold, _(SX_CATEGORIES[c]));
                break;
            }
    }
    for (int i = 0; i < BP.n_apps; i++)
        if (BP.apps[i]->cat >= 0 && BP.apps[i]->cat < 64 && section[BP.apps[i]->cat] >= 0)
            sx_fold_item(BP.fold, section[BP.apps[i]->cat], BP.apps[i]->name, 0, BP.apps[i]);
    /* a bar's "Add to a bar…": that bar shown, the program at the end of its left side, to place
     * and Apply */
    int bar;
    char id[256];
    SxProgram *add = layout_add_note_take(&bar, id, sizeof id) ? bp_app(id) : NULL;
    if (add) {
        BP.shown = bar;
        sx_check_set(BP.pick[bar - 1], 1);
        for (int i = 1; i <= MAX_BARS; i++)
            form_show_group(f, i, i == bar);
    }
    fill_tree();
    if (add) {
        if (sx_tree_find(BP.tree, add) < 0)
            sx_tree_add_item(BP.tree, nth_section(0), add->name, add);
        sx_tree_select(BP.tree, sx_tree_find(BP.tree, add));
        tree_changed();
        char msg[300];
        snprintf(msg, sizeof msg, _("%s is on bar %d now, at the end of its left side: put it where you like, then Apply."),
                 add->name, bar);
        sys_status(msg);
    }
    ticks_follow();
}

/* is bar n running? each holds its selection (_SLYNXBAR_S<n>) */
static int bar_running(int n)
{
    char sel[32];
    snprintf(sel, sizeof sel, "_SLYNXBAR_S%d", n);
    Display *d = sys_app()->dpy;
    return XGetSelectionOwner(d, XInternAtom(d, sel, False)) != None;
}

/* all four saved (their layouts with them); a bar switched on is started (once); off, it goes by
 * itself */
static int apply_bar(SysForm *f, char *msg, int len)
{
    /* one edge, one bar: two bars that are on, on the same edge, aren't saved */
    for (int a = 1; a <= MAX_BARS; a++)
        for (int b = a + 1; b <= MAX_BARS; b++) {
            if (!sx_setting_bool(bar_prog(a), "show", a == 1) || !sx_setting_bool(bar_prog(b), "show", 0))
                continue;
            const char *ea = sx_setting_get(bar_prog(a), "edge"), *eb = sx_setting_get(bar_prog(b), "edge");
            if (strcmp(ea ? ea : "bottom", eb ? eb : "bottom"))
                continue;
            const char *edge = !ea || !strcmp(ea, "bottom") ? _("Bottom") : !strcmp(ea, "top") ? _("Top")
                             : !strcmp(ea, "left") ? _("Left") : _("Right");
            snprintf(msg, (size_t) len, _("Not saved: bar %d and bar %d are both on one edge (%s). One edge, one bar."),
                     a, b, edge);
            return 0;
        }
    tree_to_layout();
    for (int n = 1; n <= MAX_BARS; n++)
        layout_put(bar_prog(n), BP.lay[n - 1], BP.n_lay[n - 1]);
    int ok = form_theme_apply(f, msg, len);
    for (int n = 1; ok && n <= MAX_BARS; n++) {
        if (!sx_setting_bool(bar_prog(n), "show", n == 1) || bar_running(n))
            continue;
        if (!sx_in_path("slynxbar")) {
            snprintf(msg, (size_t) len, "%s", _("Saved, but slynxbar isn't installed."));
            break;
        }
        char num[4];
        snprintf(num, sizeof num, "%d", n);
        char *argv[] = { "slynxbar", "--bar", num, NULL };
        sys_spawn(argv);
    }
    return ok;
}

const SysPage page_bar = {
    .area = N_("Desktop"), .name = N_("slynxbar"), .id = "desktop/programs/slynxbar",
    .words = "slynxbar bar panel taskbar tray clock date time seconds slynxcal slynxclip copy paste history keep calendar month months week holidays 12 24 hours am pm workspaces network wifi vpn sound volume "
             "clipboard autohide hide bottom top left right edge size height width standing smart intelligent "
             "widgets music player keyboard layout grouping hours "
             "auto visible menu launchers windows several second",
    .about = "Up to four bars, each at an edge of the screen, each with what it shows.",
    .build = build_bar, .load = load_bar, .apply = apply_bar,
    .own_tabs = 1,
};

extern const SysPage page_menu, page_control, page_terminal, page_defaults, page_vault, page_saver, page_news;

static const SysTab PROGRAM_TABS[] = {
    { N_("Defaults"), &page_defaults, NULL },
    { "slynxnav", &page_menu, NULL },
    { "slynxcontrol", &page_control, NULL },
    { "slynxbar", &page_bar, NULL },
    { "slynxterm", &page_terminal, NULL },
    { "millerSX", &page_miller, NULL },
    { "slynxedit", &page_edit, NULL },
    { "slynxmail", &page_mail, NULL },
    { "slynxnews", &page_news, NULL },
    { "slynxshot", &page_shot, NULL },
    { "slynxmedia", &page_media, NULL },
    { "slynxlock", &page_lock, NULL },
    { "slynxsaver", &page_saver, NULL },
    { "slynxkbd", &page_osk, NULL },
#ifndef SLYNX_NO_KEYRING                /* -Dkeyring=disabled: no vault */
    { "slynxvault", &page_vault, NULL },
#endif
};

const SysPage page_programs = {
    .area = N_("Programs"), .name = N_("Programs"), .id = "desktop/programs",
    .words = "programs slynx apps menu overview terminal file manager editor",
    .about = "slynx's own programs, one tab each.",
    .tabs = PROGRAM_TABS, .n_tabs = sizeof PROGRAM_TABS / sizeof PROGRAM_TABS[0],
};

/* System → Startup: what starts by itself, and when ("logically"): at your login, when a
 * program asks for it (on demand), and the system's own services at boot */
extern const SysPage page_autostart, page_services;

static const SysTab STARTUP_TABS[] = {
    { N_("At login"), &page_autostart, "login" },
    { N_("On demand"), &page_autostart, "demand" },
    { N_("Services at boot"), &page_services, "services" },

};

const SysPage page_startup = {
    .area = N_("System"), .name = N_("Startup"), .id = "system/startup",
    .words = "startup autostart login boot services on demand d-bus daemons start",
    .about = "What starts by itself: at your login, when a program asks, and at boot.",
    .tabs = STARTUP_TABS, .n_tabs = sizeof STARTUP_TABS / sizeof STARTUP_TABS[0],
};
